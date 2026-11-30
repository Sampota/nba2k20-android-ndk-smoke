#!/usr/bin/env python3
"""Inject the POT MOD host into the original ARM64 game ELF (no wrapper ELF).

The host is linked at fixed, non-overlapping virtual addresses. Its libc/Bionic
calls reuse the original library's existing PLT/GOT entries. A two-entry
PT_PHDR/PT_LOAD pair maps the appended executable segment, while the original
writable PT_LOAD is extended for the host's zero-initialized state. The final
initializer entry is wrapped so the stock initializer still runs first.
"""
from __future__ import annotations

import argparse
import os
import struct
import subprocess
import tempfile
from pathlib import Path

PT_LOAD = 1
PT_DYNAMIC = 2
PT_PHDR = 6
PF_R, PF_W, PF_X = 4, 2, 1
SHT_PROGBITS, SHT_NOBITS, SHT_SYMTAB, SHT_DYNSYM, SHT_RELA = 1, 8, 2, 11, 4
SHF_ALLOC = 2
DT_NULL, DT_NEEDED, DT_STRTAB, DT_STRSZ = 0, 1, 5, 10
DT_SONAME, DT_INIT_ARRAY, DT_INIT_ARRAYSZ = 14, 25, 27
DT_RELA, DT_RELASZ, DT_RELAENT = 7, 8, 9
R_AARCH64_GLOB_DAT, R_AARCH64_JUMP_SLOT, R_AARCH64_RELATIVE = 1025, 1026, 1027

BSS_VA = 0x4480000
INJECT_VA = 0x4490000
CODE_VA = INJECT_VA + 0x1000
PAGE_ALIGN = 0x10000

def align_up(n: int, a: int) -> int:
    return (n + a - 1) & ~(a - 1)

class Elf64:
    def __init__(self, data: bytes | bytearray, label: str):
        self.data = data
        if len(data) < 64 or data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
            raise SystemExit(f"{label}: expected ELF64 little-endian")
        if struct.unpack_from("<H", data, 18)[0] != 183:
            raise SystemExit(f"{label}: expected AArch64 (EM_AARCH64)")
        self.phoff = struct.unpack_from("<Q", data, 32)[0]
        self.shoff = struct.unpack_from("<Q", data, 40)[0]
        self.phentsize, self.phnum = struct.unpack_from("<HH", data, 54)
        self.shentsize, self.shnum, self.shstrndx = struct.unpack_from("<HHH", data, 58)
        if (self.phnum and self.phentsize != 56) or (self.shnum and self.shentsize != 64):
            raise SystemExit(f"{label}: unexpected ELF header entry sizes")
        self.phdrs = []
        for i in range(self.phnum):
            o = self.phoff + i * self.phentsize
            vals = struct.unpack_from("<IIQQQQQQ", data, o)
            self.phdrs.append(dict(type=vals[0], flags=vals[1], offset=vals[2],
                                   vaddr=vals[3], paddr=vals[4], filesz=vals[5],
                                   memsz=vals[6], align=vals[7]))
        self.sections = self._read_sections()
        self.tags = self._read_dynamic() if any(p["type"] == PT_DYNAMIC for p in self.phdrs) else {}

    def _read_sections(self):
        raw = []
        for i in range(self.shnum):
            o = self.shoff + i * self.shentsize
            vals = struct.unpack_from("<IIQQQQIIQQ", self.data, o)
            raw.append(dict(nameoff=vals[0], type=vals[1], flags=vals[2],
                            addr=vals[3], offset=vals[4], size=vals[5],
                            link=vals[6], info=vals[7], align=vals[8],
                            entsize=vals[9]))
        if self.shstrndx >= len(raw):
            raise SystemExit("invalid section-name string-table index")
        shstr = raw[self.shstrndx]
        names = self.data[shstr["offset"]:shstr["offset"] + shstr["size"]]
        for sec in raw:
            sec["name"] = cstr(names, sec["nameoff"])
        return raw

    def _read_dynamic(self):
        dynamic = next((p for p in self.phdrs if p["type"] == PT_DYNAMIC), None)
        if dynamic is None:
            raise SystemExit("ELF has no PT_DYNAMIC")
        tags = {}
        for o in range(dynamic["offset"], dynamic["offset"] + dynamic["filesz"], 16):
            tag, val = struct.unpack_from("<qQ", self.data, o)
            if tag == DT_NULL:
                break
            tags.setdefault(tag, []).append(val)
        return tags

    def va_to_off(self, va: int, length: int = 1) -> int:
        for p in self.phdrs:
            if p["type"] == PT_LOAD and p["vaddr"] <= va and va + length <= p["vaddr"] + p["filesz"]:
                return p["offset"] + va - p["vaddr"]
        raise SystemExit(f"cannot map ELF VA 0x{va:x} to file offset")

    def section(self, name: str):
        return next((s for s in self.sections if s["name"] == name), None)

def cstr(buf: bytes | bytearray, off: int) -> str:
    if off < 0 or off >= len(buf):
        return ""
    end = buf.find(b"\0", off)
    if end < 0:
        return ""
    return bytes(buf[off:end]).decode("utf-8", "replace")

def dynstr_location(elf: Elf64):
    if not elf.tags.get(DT_STRTAB) or not elf.tags.get(DT_STRSZ):
        raise SystemExit("ELF dynamic string table metadata is missing")
    va = elf.tags[DT_STRTAB][0]
    size = elf.tags[DT_STRSZ][0]
    return elf.va_to_off(va, size), size

def restore_identity(main: bytearray, reference: bytes):
    source_elf = Elf64(main, "input main ELF")
    ref_elf = Elf64(reference, "clean identity reference")
    source_off, source_size = dynstr_location(source_elf)
    ref_off, ref_size = dynstr_location(ref_elf)
    if source_size != ref_size:
        raise SystemExit("main/reference dynamic string table sizes differ")
    replacements = []
    for val in source_elf.tags.get(DT_NEEDED, []):
        old_name = cstr(main, source_off + val)
        if old_name == "libshotmeter.so":
            ref_name = cstr(reference, ref_off + val)
            if ref_name != "libc++_shared.so":
                raise SystemExit("cannot restore original libc++_shared.so dependency name")
            replacements.append((val, ref_name))
    soname_vals = source_elf.tags.get(DT_SONAME, [])
    if len(soname_vals) != 1:
        raise SystemExit("main ELF must have exactly one DT_SONAME")
    soname_off = soname_vals[0]
    old_soname = cstr(main, source_off + soname_off)
    new_soname = cstr(reference, ref_off + soname_off)
    if old_soname == "libnba_orig.so":
        if new_soname != "libnba_clean_opt.so":
            raise SystemExit("clean identity reference has unexpected SONAME")
        replacements.append((soname_off, new_soname))
    elif old_soname != "libnba_clean_opt.so":
        raise SystemExit(f"unexpected input SONAME: {old_soname}")

    for string_index, expected in replacements:
        old_end = main.find(b"\0", source_off + string_index)
        ref_end = reference.find(b"\0", ref_off + string_index)
        if old_end < 0 or ref_end < 0:
            raise SystemExit("invalid dynamic string")
        old_len = old_end - (source_off + string_index) + 1
        new_bytes = reference[ref_off + string_index:ref_end + 1]
        if len(new_bytes) > old_len:
            padding = main[source_off + string_index + old_len:
                           source_off + string_index + len(new_bytes)]
            if any(padding):
                raise SystemExit(f"not enough reserved string padding for {expected}")
        main[source_off + string_index:source_off + string_index + len(new_bytes)] = new_bytes
    check = Elf64(main, "restored main ELF")
    str_off, _ = dynstr_location(check)
    needed = [cstr(main, str_off + v) for v in check.tags.get(DT_NEEDED, [])]
    soname = cstr(main, str_off + check.tags[DT_SONAME][0])
    if soname != "libnba_clean_opt.so" or "libc++_shared.so" not in needed or "libshotmeter.so" in needed:
        raise SystemExit(f"identity restoration failed: SONAME={soname}, NEEDED={needed}")
    return main

def object_undefined_symbols(path: str):
    data = Path(path).read_bytes()
    elf = Elf64(data, path)
    symtab = elf.section(".symtab")
    if symtab is None:
        raise SystemExit(f"{path}: no .symtab")
    strtab = elf.sections[symtab["link"]]
    strings = data[strtab["offset"]:strtab["offset"] + strtab["size"]]
    undefined = set()
    for off in range(symtab["offset"], symtab["offset"] + symtab["size"], symtab["entsize"]):
        st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from("<IBBHQQ", data, off)
        if st_shndx == 0 and st_name:
            name = cstr(strings, st_name)
            if name:
                undefined.add(name)
    return undefined

def symbol_table_names(elf: Elf64, section_name: str):
    sec = elf.section(section_name)
    if sec is None:
        raise SystemExit(f"ELF missing {section_name}")
    strtab = elf.sections[sec["link"]]
    strings = elf.data[strtab["offset"]:strtab["offset"] + strtab["size"]]
    names = []
    for off in range(sec["offset"], sec["offset"] + sec["size"], sec["entsize"]):
        st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from("<IBBHQQ", elf.data, off)
        names.append(cstr(strings, st_name) if st_name else "")
    return names

def external_import_map(elf: Elf64, required: set[str]):
    dynsym_names = symbol_table_names(elf, ".dynsym")
    plt, rela_plt = elf.section(".plt"), elf.section(".rela.plt")
    if plt is None or rela_plt is None:
        raise SystemExit("original ELF lacks .plt/.rela.plt")
    count = rela_plt["size"] // rela_plt["entsize"]
    reserved = plt["size"] - count * 16
    if rela_plt["entsize"] != 24 or reserved not in (16, 32):
        raise SystemExit(f"unexpected AArch64 PLT layout: reserved={reserved:#x}")
    mapped = {}
    for i in range(count):
        o = rela_plt["offset"] + i * rela_plt["entsize"]
        r_offset, r_info, r_addend = struct.unpack_from("<QQq", elf.data, o)
        sym, typ = r_info >> 32, r_info & 0xffffffff
        if typ == R_AARCH64_JUMP_SLOT and sym < len(dynsym_names):
            name = dynsym_names[sym].split("@", 1)[0]
            mapped[name] = plt["addr"] + reserved + i * 16

    got = {}
    rela = elf.tags.get(DT_RELA, [None])[0]
    relasz = elf.tags.get(DT_RELASZ, [None])[0]
    relaent = elf.tags.get(DT_RELAENT, [24])[0]
    if rela is None or relasz is None or relaent != 24:
        raise SystemExit("original ELF has unexpected DT_RELA metadata")
    rela_off = elf.va_to_off(rela, relasz)
    for i in range(relasz // relaent):
        o = rela_off + i * relaent
        r_offset, r_info, r_addend = struct.unpack_from("<QQq", elf.data, o)
        sym, typ = r_info >> 32, r_info & 0xffffffff
        if typ == R_AARCH64_GLOB_DAT and sym < len(dynsym_names):
            name = dynsym_names[sym].split("@", 1)[0]
            got[name] = r_offset

    special = {
        "calloc": ("PotMod_import_calloc", "PotMod_got_calloc"),
        "free": ("PotMod_import_free", "PotMod_got_free"),
    }
    script_defs = []
    for name in sorted(required):
        if name in ("PotMod_MainLibraryStartup", "PotMod_OriginalInitArrayEntry"):
            continue
        if name in special:
            if name not in got:
                raise SystemExit(f"main ELF has no GLOB_DAT slot for {name}")
            stub, got_symbol = special[name]
            script_defs.append(f"  PROVIDE({name} = {stub});")
            script_defs.append(f"  PROVIDE({got_symbol} = 0x{got[name]:x});")
        elif name in mapped:
            script_defs.append(f"  PROVIDE({name} = 0x{mapped[name]:x});")
        elif name in got:
            raise SystemExit(f"{name} is GLOB_DAT but has no approved call-through stub")
        else:
            raise SystemExit(f"no existing main-ELF PLT/GOT import for host symbol: {name}")
    return "\n".join(script_defs)

def find_init_thunk_target(main_elf: Elf64):
    init_va = main_elf.tags.get(DT_INIT_ARRAY, [None])[0]
    init_size = main_elf.tags.get(DT_INIT_ARRAYSZ, [None])[0]
    rela_va = main_elf.tags.get(DT_RELA, [None])[0]
    rela_size = main_elf.tags.get(DT_RELASZ, [None])[0]
    rela_ent = main_elf.tags.get(DT_RELAENT, [24])[0]
    if None in (init_va, init_size, rela_va, rela_size) or rela_ent != 24:
        raise SystemExit("missing/invalid init-array or RELA metadata")
    init_off = main_elf.va_to_off(init_va, init_size)
    rela_off = main_elf.va_to_off(rela_va, rela_size)
    candidates = []
    for i in range(rela_size // rela_ent):
        o = rela_off + i * rela_ent
        r_offset, r_info, r_addend = struct.unpack_from("<QQq", main_elf.data, o)
        if init_va <= r_offset < init_va + init_size and (r_info & 0xffffffff) == R_AARCH64_RELATIVE:
            raw = struct.unpack_from("<Q", main_elf.data, init_off + (r_offset - init_va))[0]
            if r_addend and raw:
                candidates.append((r_offset, o, r_addend, raw))
    if not candidates:
        raise SystemExit("no non-null R_AARCH64_RELATIVE init-array entry found")
    target = max(candidates, key=lambda x: x[0])
    slot_index = (target[0] - init_va) // 8
    if target[2] != target[3]:
        raise SystemExit("last init-array addend/raw slot mismatch; refusing to patch")
    return init_va, init_off, target[0], target[1], target[2], slot_index

def linked_sections(path: str):
    data = Path(path).read_bytes()
    elf = Elf64(data, path)
    bss = elf.section(".bss")
    if bss is None or bss["type"] != SHT_NOBITS:
        raise SystemExit("linked host output is missing its NOBITS .bss")
    bss_end = bss["addr"] + bss["size"]
    sections = []
    for s in elf.sections:
        if not (s["flags"] & SHF_ALLOC) or s["size"] == 0:
            continue
        if s["type"] == SHT_NOBITS:
            continue
        if s["type"] != SHT_PROGBITS or s["name"] not in (".text", ".rodata"):
            raise SystemExit(f"unexpected allocated host section: {s['name']} type={s['type']}")
        sections.append(s)
    if not sections:
        raise SystemExit("linked host code contains no allocated PROGBITS sections")
    end_va = max(s["addr"] + s["size"] for s in sections)
    blob = bytearray(end_va - INJECT_VA)
    for s in sections:
        if s["addr"] < CODE_VA:
            raise SystemExit(f"host section overlaps PHDR page: {s['name']}")
        start = s["addr"] - INJECT_VA
        blob[start:start + s["size"]] = data[s["offset"]:s["offset"] + s["size"]]
    # Locate the startup trampoline in .symtab.
    syms = elf.section(".symtab")
    if syms is None:
        raise SystemExit("linked host ELF lacks .symtab")
    strings_sec = elf.sections[syms["link"]]
    strings = data[strings_sec["offset"]:strings_sec["offset"] + strings_sec["size"]]
    thunk = None
    for off in range(syms["offset"], syms["offset"] + syms["size"], syms["entsize"]):
        st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from("<IBBHQQ", data, off)
        if st_name and cstr(strings, st_name) == "PotMod_InitArrayThunk":
            thunk = st_value
            break
    if thunk is None or not (CODE_VA <= thunk < INJECT_VA + len(blob)):
        raise SystemExit("PotMod_InitArrayThunk not found in linked executable segment")
    if bss["addr"] != BSS_VA:
        raise SystemExit(f"linked host BSS moved unexpectedly: {bss['addr']:#x}")
    return blob, bss_end, thunk

def inject(main_data: bytearray, linker: str, objects: list[str], temp_dir: str):
    elf = Elf64(main_data, "main ELF before injection")
    rw_segments = [p for p in elf.phdrs if p["type"] == PT_LOAD and (p["flags"] & PF_W)]
    if len(rw_segments) != 1:
        raise SystemExit(f"expected one writable PT_LOAD; found {len(rw_segments)}")
    rw = rw_segments[0]
    rw_end = rw["vaddr"] + rw["memsz"]
    if rw_end > BSS_VA:
        raise SystemExit(f"reserved host BSS overlaps original mapped data: {rw_end:#x} > {BSS_VA:#x}")
    if INJECT_VA <= rw_end:
        raise SystemExit("injection executable segment overlaps original mapped image")

    init_va, init_off, init_slot_va, init_rela_off, old_init_target, slot_index = find_init_thunk_target(elf)
    required = set()
    defined = set()
    for obj in objects:
        obj_elf = Elf64(Path(obj).read_bytes(), obj)
        required |= object_undefined_symbols(obj)
        symtab = obj_elf.section(".symtab")
        strs = obj_elf.sections[symtab["link"]]
        string_data = obj_elf.data[strs["offset"]:strs["offset"] + strs["size"]]
        for off in range(symtab["offset"], symtab["offset"] + symtab["size"], symtab["entsize"]):
            st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from("<IBBHQQ", obj_elf.data, off)
            if st_name and st_shndx != 0:
                defined.add(cstr(string_data, st_name))
    required -= defined
    required.discard("PotMod_OriginalInitArrayEntry")
    if "PotMod_MainLibraryStartup" not in defined or "PotMod_InitArrayThunk" not in defined:
        raise SystemExit("host objects lack required startup symbols")
    imports = external_import_map(elf, required)

    script = f"""
ENTRY(PotMod_InitArrayThunk)
PHDRS {{ inject PT_LOAD FLAGS(5); }}
SECTIONS {{
  .bss 0x{BSS_VA:x} (NOLOAD) : {{ *(.bss .bss.*) *(COMMON) }} :NONE
  . = 0x{CODE_VA:x};
  .text : ALIGN(16) {{ *(.text .text.*) }} :inject
  .rodata : ALIGN(16) {{ *(.rodata .rodata.*) }} :inject
  /DISCARD/ : {{ *(.data .data.*) *(.init_array*) *(.fini_array*) *(.eh_frame*) *(.debug*) *(.comment*) *(.note*) }}
}}
{imports}
PROVIDE(PotMod_OriginalInitArrayEntry = 0x{old_init_target:x});
"""
    script_path = os.path.join(temp_dir, "potmod-inject.ld")
    linked_path = os.path.join(temp_dir, "potmod-host-linked.elf")
    Path(script_path).write_text(script)
    cmd = [linker, "-m", "aarch64elf", "--no-undefined", "--build-id=none",
           "-T", script_path, "-o", linked_path, *objects]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise SystemExit("host static link failed:\n" + proc.stdout + proc.stderr)
    code_blob, bss_end, thunk_va = linked_sections(linked_path)
    if bss_end < BSS_VA or bss_end >= INJECT_VA:
        raise SystemExit(f"host BSS does not fit reserved gap: end={bss_end:#x}")

    new_phnum = elf.phnum + 2
    phdr_size = new_phnum * elf.phentsize
    file_off = align_up(len(main_data), PAGE_ALIGN)
    if file_off % PAGE_ALIGN != INJECT_VA % PAGE_ALIGN:
        raise SystemExit("new PT_LOAD file/virtual alignment mismatch")
    segment_blob = code_blob

    # Extend the original RW segment only by the host's zero-initialized state.
    rw_index = elf.phdrs.index(rw)
    old_rw_end = rw["vaddr"] + rw["memsz"]
    rw["memsz"] = max(rw["memsz"], bss_end - rw["vaddr"])
    if bss_end <= old_rw_end:
        raise SystemExit("host BSS did not extend the main writable segment")

    # Keep the original program headers, then map the relocated PHDR table and
    # the new RX load segment. PT_PHDR makes the appended table discoverable by
    # dladdr/dl_iterate_phdr while the separate PT_LOAD maps it at INJECT_VA.
    phdr_record = dict(type=PT_PHDR, flags=PF_R, offset=file_off,
                       vaddr=INJECT_VA, paddr=INJECT_VA,
                       filesz=phdr_size, memsz=phdr_size, align=8)
    load_record = dict(type=PT_LOAD, flags=PF_R | PF_X, offset=file_off,
                       vaddr=INJECT_VA, paddr=INJECT_VA,
                       filesz=len(segment_blob), memsz=len(segment_blob),
                       align=PAGE_ALIGN)
    new_phdrs = elf.phdrs + [phdr_record, load_record]
    table = b"".join(struct.pack("<IIQQQQQQ", p["type"], p["flags"],
                                 p["offset"], p["vaddr"], p["paddr"],
                                 p["filesz"], p["memsz"], p["align"])
                    for p in new_phdrs)
    if len(table) != phdr_size:
        raise SystemExit("internal program-header size mismatch")

    # Patch the already-relocated constructor slot by changing its existing
    # R_AARCH64_RELATIVE addend. The thunk calls the displaced game initializer.
    struct.pack_into("<q", main_data, init_rela_off + 16, thunk_va)
    struct.pack_into("<Q", main_data, init_off + (init_slot_va - init_va), thunk_va)

    # Rewrite the ELF header to point at its relocated, mapped PHDR table.
    struct.pack_into("<Q", main_data, 32, file_off)
    struct.pack_into("<H", main_data, 56, new_phnum)
    main_data.extend(b"\0" * (file_off - len(main_data)))
    main_data.extend(table)
    main_data.extend(b"\0" * (0x1000 - len(table)))
    main_data.extend(code_blob[0x1000:])

    # The table contains the resized original RW segment as well as new loads.
    table_offset = file_off
    for i, p in enumerate(new_phdrs):
        struct.pack_into("<IIQQQQQQ", main_data,
                         table_offset + i * elf.phentsize,
                         p["type"], p["flags"], p["offset"], p["vaddr"],
                         p["paddr"], p["filesz"], p["memsz"], p["align"])

    # Reparse final file and enforce the required two-load architecture.
    final = Elf64(main_data, "injected main ELF")
    if final.phnum != new_phnum or not any(
        p["type"] == PT_PHDR and p["offset"] == file_off and p["vaddr"] == INJECT_VA
        for p in final.phdrs
    ):
        raise SystemExit("final PT_PHDR mapping check failed")
    if not any(p["type"] == PT_LOAD and p["offset"] == file_off and
               p["vaddr"] == INJECT_VA and p["filesz"] == len(segment_blob)
               for p in final.phdrs):
        raise SystemExit("final injected RX PT_LOAD check failed")
    final_rw = next(p for p in final.phdrs if p["type"] == PT_LOAD and (p["flags"] & PF_W))
    if final_rw["vaddr"] + final_rw["memsz"] < bss_end:
        raise SystemExit("final RW PT_LOAD does not cover injected host BSS")
    final_init_off = final.va_to_off(init_slot_va, 8)
    if struct.unpack_from("<Q", main_data, final_init_off)[0] != thunk_va:
        raise SystemExit("final init-array thunk pointer mismatch")
    return main_data, dict(
        old_initializer_va=old_init_target,
        initializer_slot_index=slot_index,
        initializer_slot_va=init_slot_va,
        init_thunk_va=thunk_va,
        host_bss_start=BSS_VA,
        host_bss_end=bss_end,
        injected_rx_va=INJECT_VA,
        injected_rx_file_offset=file_off,
        injected_rx_bytes=len(segment_blob),
        program_header_count=new_phnum,
        linked_imports=sorted(required),
    )

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base-elf", required=True, help="full-size game ELF (e.g. libnba_orig.so from v73 APK)")
    ap.add_argument("--identity-reference", required=True, help="clean full-size ELF used to restore SONAME/DT_NEEDED")
    ap.add_argument("--linker", required=True, help="AArch64 NDK ld.lld")
    ap.add_argument("--host-menu-object", required=True)
    ap.add_argument("--host-loader-object", required=True)
    ap.add_argument("--init-thunk-object", required=True)
    ap.add_argument("--import-stubs-object", required=True)
    ap.add_argument("--output", required=True)
    args = ap.parse_args()

    for p in (args.base_elf, args.identity_reference, args.linker,
              args.host_menu_object, args.host_loader_object,
              args.init_thunk_object, args.import_stubs_object):
        if not os.path.isfile(p):
            ap.error("input not found: " + p)

    base = bytearray(Path(args.base_elf).read_bytes())
    ref = Path(args.identity_reference).read_bytes()
    base = restore_identity(base, ref)

    with tempfile.TemporaryDirectory(prefix="potmod-inject-") as td:
        result, report = inject(
            base, args.linker,
            [args.host_menu_object, args.host_loader_object,
             args.init_thunk_object, args.import_stubs_object], td)
    Path(args.output).parent.mkdir(parents=True, exist_ok=True)
    Path(args.output).write_bytes(result)
    import hashlib, json
    report.update({
        "output": args.output,
        "size": len(result),
        "sha256": hashlib.sha256(result).hexdigest(),
        "soname": "libnba_clean_opt.so",
        "architecture": "AArch64",
        "implementation": "in-place full game ELF; no wrapper; no libnba_orig",
    })
    print(json.dumps(report, indent=2))

if __name__ == "__main__":
    main()
