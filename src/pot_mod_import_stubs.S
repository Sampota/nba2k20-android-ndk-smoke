.text
.p2align 2

// The clean game ELF imports calloc/free through GLOB_DAT slots rather than
// PLT entries. ADRP+LDR keeps the address load-relative under ASLR.
.global PotMod_import_calloc
.type PotMod_import_calloc, %function
.hidden PotMod_import_calloc
PotMod_import_calloc:
    adrp x16, :pg_hi21:PotMod_got_calloc
    ldr x16, [x16, :lo12:PotMod_got_calloc]
    br x16
.size PotMod_import_calloc, .-PotMod_import_calloc

.p2align 2
.global PotMod_import_free
.type PotMod_import_free, %function
.hidden PotMod_import_free
PotMod_import_free:
    adrp x16, :pg_hi21:PotMod_got_free
    ldr x16, [x16, :lo12:PotMod_got_free]
    br x16
.size PotMod_import_free, .-PotMod_import_free
