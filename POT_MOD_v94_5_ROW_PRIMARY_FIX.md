# POT MOD v94.5 — SHOTMETER row-primary input fix

## What changed

The v94.4 diagnostic showed that the row hit hook was receiving hits while the middle-value tap count remained zero. Inspection of the preserved clean ARM64 game ELF identified a bad assumption in the earlier cell hook: `OPTIONS_TOGGLE_CELL::MousePrimary` reads its object field at `+0x10` as a model/handle pointer, not as an owning `OPTIONS_ROW*`. Treating that field as a row pointer meant the CRC test could never reliably identify the SHOTMETER row.

v94.5 moves the authoritative decision to `OPTIONS_ROW::MousePrimary`:

- Match the row by its menu-item name CRC.
- Read the value cell from the row's `+0x10` field (confirmed by the row dispatch disassembly).
- Preserve the game's original arrow-button behavior.
- Open customization for a non-arrow tap on the SHOTMETER row.
- Keep the stock row-primary handler for non-target rows and arrow taps.

The new row-primary hook is guarded by an eight-instruction ARM64 fingerprint from the preserved clean library at VA `0x00F4EFCC`. A mismatch disables this route instead of patching an unverified function.

## New on-screen diagnostics

- `ROWPRI`: row-primary hook status.
- `ROWPRI CALLS`: all row-primary dispatch calls observed.
- `ROWPRI MATCH`: calls for the SHOTMETER row inside its bounds.
- `TAPS`: non-arrow SHOTMETER row-primary taps that requested customization.
- `CELLPRI CALLS`: calls reaching the toggle-cell primary handler (normally arrow handling when the row proxy consumes a centre tap).

Expected successful middle-value tap: `ROWPRI` reports `OK`, `ROWPRI MATCH` increases, `TAPS` increases, and the GUI-open diagnostic changes from `CLOSED / -999` to `OPEN / 0`.

## Scope and verification

This is a native source/plugin build change only. No user APK was opened, patched, or modified. The new ARM64 artifact still requires a device test; successful CI compilation and ELF inspection do not establish that the GUI opens on the phone.
