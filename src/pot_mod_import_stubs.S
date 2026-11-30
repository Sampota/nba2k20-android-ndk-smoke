.text
.p2align 2

// The clean main ELF resolves these imports through existing GLOB_DAT slots.
// These tiny stubs reuse those loader-populated GOT entries without adding new
// dynamic symbols or relocations to the original ELF.
.global PotMod_import_calloc
.type PotMod_import_calloc, %function
.hidden PotMod_import_calloc
PotMod_import_calloc:
    movz x16, #0xd308
    movk x16, #0x25ed, lsl #16
    ldr x16, [x16]
    br x16
.size PotMod_import_calloc, .-PotMod_import_calloc

.p2align 2
.global PotMod_import_free
.type PotMod_import_free, %function
.hidden PotMod_import_free
PotMod_import_free:
    movz x16, #0x0fc0
    movk x16, #0x25f0, lsl #16
    ldr x16, [x16]
    br x16
.size PotMod_import_free, .-PotMod_import_free
