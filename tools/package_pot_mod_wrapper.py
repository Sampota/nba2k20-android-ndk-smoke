#!/usr/bin/env python3
"""Package the POT MOD wrapper and API-v1 shotmeter into a v73-style APK.

The base APK already carries the original game core as libnba_orig.so and the
existing libc++_shared.so. This script replaces only the manifest-selected
wrapper and shotmeter plugin, and removes invalidated v1 signature metadata.
The result is unsigned and must be signed with MT Manager before installing.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import re
import struct
import zipfile

MAIN_ENTRY = "lib/arm64-v8a/libnba2k20_clean_opt.so"
ORIGINAL_ENTRY = "lib/arm64-v8a/libnba_orig.so"
SHOTMETER_ENTRY = "lib/arm64-v8a/libshotmeter.so"
CXX_ENTRY = "lib/arm64-v8a/libc++_shared.so"
SIGNATURE_RE = re.compile(r"^META-INF/[^/]+\.(?:RSA|DSA|EC|SF)$", re.I)


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def elf_dynamic(path: str) -> tuple[str | None, list[str]]:
    data = open(path, "rb").read()
    if len(data) < 64 or data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        raise SystemExit(f"Not an ELF64 little-endian shared object: {path}")
    machine = struct.unpack_from("<H", data, 18)[0]
    if machine != 183:
        raise SystemExit(f"Not an AArch64 ELF (e_machine={machine}): {path}")

    phoff = struct.unpack_from("<Q", data, 32)[0]
    phentsize = struct.unpack_from("<H", data, 54)[0]
    phnum = struct.unpack_from("<H", data, 56)[0]
    loads: list[tuple[int, int, int]] = []
    dynamic_range: tuple[int, int] | None = None
    for i in range(phnum):
        off = phoff + i * phentsize
        p_type = struct.unpack_from("<I", data, off)[0]
        p_offset = struct.unpack_from("<Q", data, off + 8)[0]
        p_vaddr = struct.unpack_from("<Q", data, off + 16)[0]
        p_filesz = struct.unpack_from("<Q", data, off + 32)[0]
        if p_type == 1:
            loads.append((p_vaddr, p_offset, p_filesz))
        elif p_type == 2:
            dynamic_range = (p_offset, p_filesz)
    if dynamic_range is None:
        raise SystemExit(f"ELF has no PT_DYNAMIC: {path}")

    dyn_off, dyn_size = dynamic_range
    tags: dict[int, int] = {}
    for off in range(dyn_off, dyn_off + dyn_size, 16):
        tag, val = struct.unpack_from("<qQ", data, off)
        if tag == 0:
            break
        tags[tag] = val

    strtab_va = tags.get(5)
    strtab_size = tags.get(10)
    if strtab_va is None or strtab_size is None:
        raise SystemExit(f"ELF has no dynamic string table: {path}")
    strtab_off = None
    for vaddr, fileoff, filesz in loads:
        if vaddr <= strtab_va < vaddr + filesz:
            strtab_off = fileoff + (strtab_va - vaddr)
            break
    if strtab_off is None:
        raise SystemExit(f"Cannot map dynamic string table: {path}")
    strings = data[strtab_off:strtab_off + strtab_size]

    def get_string(index: int) -> str:
        if index < 0 or index >= len(strings):
            return ""
        end = strings.find(b"\0", index)
        if end < 0:
            return ""
        return strings[index:end].decode("utf-8", "replace")

    soname = get_string(tags[14]) if 14 in tags else None
    needed = [get_string(v) for t, v in _dynamic_pairs(data, dyn_off, dyn_size) if t == 1]
    return soname, needed


def _dynamic_pairs(data: bytes, offset: int, size: int):
    for off in range(offset, offset + size, 16):
        tag, val = struct.unpack_from("<qQ", data, off)
        if tag == 0:
            break
        yield tag, val


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("base_apk")
    parser.add_argument("wrapper_so")
    parser.add_argument("shotmeter_so")
    parser.add_argument("output_apk")
    args = parser.parse_args()

    for path in (args.base_apk, args.wrapper_so, args.shotmeter_so):
        if not os.path.isfile(path):
            parser.error("input file not found: " + path)

    wrapper_soname, wrapper_needed = elf_dynamic(args.wrapper_so)
    if wrapper_soname != "libnba_clean_opt.so":
        raise SystemExit(f"Wrong wrapper SONAME: {wrapper_soname}")
    for dependency in ("libnba_orig.so", "libshotmeter.so", "libc++_shared.so"):
        if dependency not in wrapper_needed:
            raise SystemExit(f"Wrapper is missing DT_NEEDED {dependency}")

    shotmeter_soname, _ = elf_dynamic(args.shotmeter_so)
    if shotmeter_soname != "libshotmeter.so":
        raise SystemExit(f"Wrong shotmeter SONAME: {shotmeter_soname}")
    plugin_data = open(args.shotmeter_so, "rb").read()
    if b"Shotmeter_GetApi" not in plugin_data:
        raise SystemExit("Shotmeter plugin is missing the API-v1 entrypoint")

    os.makedirs(os.path.dirname(os.path.abspath(args.output_apk)), exist_ok=True)
    with zipfile.ZipFile(args.base_apk, "r") as zin:
        names = zin.namelist()
        for required in (MAIN_ENTRY, ORIGINAL_ENTRY, SHOTMETER_ENTRY, CXX_ENTRY):
            if names.count(required) != 1:
                raise SystemExit(
                    f"Expected exactly one {required}; found {names.count(required)}"
                )

        original_data = zin.read(ORIGINAL_ENTRY)
        with open(args.wrapper_so, "rb") as f:
            wrapper_data = f.read()
        with open(args.shotmeter_so, "rb") as f:
            replacement_plugin = f.read()

        original_tmp = os.path.join(
            os.path.dirname(os.path.abspath(args.output_apk)), ".potmod_original_check.so"
        )
        with open(original_tmp, "wb") as f:
            f.write(original_data)
        try:
            original_soname, original_needed = elf_dynamic(original_tmp)
        finally:
            os.remove(original_tmp)
        if original_soname != "libnba_orig.so":
            raise SystemExit(f"Base original-core SONAME mismatch: {original_soname}")
        if len(original_data) < 40_000_000:
            raise SystemExit("Base libnba_orig.so does not look like the full game core")
        if CXX_ENTRY not in names:
            raise SystemExit("Base APK is missing libc++_shared.so")

        with zipfile.ZipFile(args.output_apk, "w") as zout:
            zout.comment = zin.comment
            for info in zin.infolist():
                upper = info.filename.upper()
                if upper.startswith("META-INF/") and (
                    SIGNATURE_RE.match(info.filename) or upper == "META-INF/MANIFEST.MF"
                ):
                    continue
                if info.filename == MAIN_ENTRY:
                    zout.writestr(info, wrapper_data)
                elif info.filename == SHOTMETER_ENTRY:
                    zout.writestr(info, replacement_plugin)
                else:
                    zout.writestr(info, zin.read(info.filename))

    with zipfile.ZipFile(args.output_apk, "r") as check:
        bad = check.testzip()
        if bad:
            raise SystemExit("ZIP CRC verification failed at " + bad)
        output_names = check.namelist()
        if output_names.count(MAIN_ENTRY) != 1 or output_names.count(ORIGINAL_ENTRY) != 1:
            raise SystemExit("Output native library inventory is invalid")
        if output_names.count(SHOTMETER_ENTRY) != 1 or CXX_ENTRY not in output_names:
            raise SystemExit("Output plugin/runtime inventory is invalid")
        if check.read(ORIGINAL_ENTRY) != original_data:
            raise SystemExit("Original game core was modified")
        if check.read(CXX_ENTRY) != zin.read(CXX_ENTRY):
            raise SystemExit("libc++_shared.so was modified")

    output_size = os.path.getsize(args.output_apk)
    output_hash = sha256(open(args.output_apk, "rb").read())
    print("POT MOD wrapper APK created (unsigned)")
    print("  output:", args.output_apk)
    print("  size:", output_size)
    print("  SHA-256:", output_hash)
    print("  replaced:", MAIN_ENTRY, SHOTMETER_ENTRY)
    print("  preserved:", ORIGINAL_ENTRY, CXX_ENTRY)
    print("  status: sign with MT Manager before installation")


if __name__ == "__main__":
    main()
