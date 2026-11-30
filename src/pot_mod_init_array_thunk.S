.text
.p2align 2
.global PotMod_InitArrayThunk
.type PotMod_InitArrayThunk, %function
.hidden PotMod_InitArrayThunk
PotMod_InitArrayThunk:
    stp x29, x30, [sp, #-16]!
    mov x29, sp

    // Preserve the original final game initializer before starting POT MOD.
    bl PotMod_OriginalInitArrayEntry
    bl PotMod_MainLibraryStartup

    ldp x29, x30, [sp], #16
    ret
.size PotMod_InitArrayThunk, .-PotMod_InitArrayThunk
