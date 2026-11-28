# Binary crash QR reports (experimental)

Enable with CMake `-DGINT_CRASH_QR=ON` when building gint. The default panic
handler displays a QR rather than its usual text when encoding succeeds. Existing
EXIT/MENU/reset handling is unchanged. With the option off the legacy screen
remains. This is an opt-in diagnostic feature, not a guaranteed crash-safe path.

Capture is inspired by the [HollyHock 3 breakpoint utility](https://github.com/ClasspadDev/hollyhock-3/tree/master/demos/breakpoint_util).
Unlike a breakpoint stub, gint must also handle recoverable exceptions and TRAPA
syscalls. A private 96-byte stack frame preserves the registers before the
catcher; only an unhandled exception commits it to the report. No extra frame is
allocated for the TRAPA #31 syscall path.

## Decode

Take a photo of the screen (or save the scanner's raw bytes). Ordinary phone QR
apps may not expose binary content; use a binary-capable scanner or a photo:

    python -m pip install zxing-cpp pillow
    python tools/decode_crash.py photo.png
    python tools/decode_crash.py --raw report.bin

Run decoder unit tests with `python -m unittest discover -s tools -p test_decode_crash.py`.

## GCR1 wire format

All values are unsigned 32-bit big-endian words. No compression or text
encoding: the maximum report is 156 bytes. QR Reed-Solomon provides error
correction. No heap allocation is used by the encoder. The two version-9 buffers
use 706 bytes in total (plus context and encoder stack).

| Word | Meaning |
| --- | --- |
| 0 | ASCII GCR1 |
| 1 | Flags: bit 0 context present; bit 1 original R0-R7 valid; bit 2 DMA extension |
| 2 | GINT_HASH (library build, not unique add-in build ID) |
| 3 | HWCALC |
| 4 | HWMPU |
| 5 | Exception/panic code |
| 6–29 | Optional context: R0–R15, GBR, PR, MACH, MACL, SPC, SSR, TEA, TRA |
| next 9 | Optional DMA: SAR0, DAR0, TCR0, CHCR0, SAR1, DAR1, TCR1, CHCR1, DMAOR |

Software panics contain the header and applicable DMA fields, not stale
exception registers. TEA and TRA are raw hardware values, meaningful only for
the appropriate exception. Bank-1 exceptions omit original R0–R7 (already
clobbered by dispatcher); existing panic bank-switch assumptions still apply.
Stack contents are intentionally not dereferenced. Reports may contain sensitive
register values; only share them intentionally.

## Limitations / validation required

- Requires a usable stack, memory mappings, initialized VRAM and working display
  update. The existing weak update can invoke DMA or application hooks.
- RGB uses integer scaling; mono uses one-pixel modules for larger reports.
  Physical LCD scan reliability is unverified.
- No emergency stack, unique application build identifier, or floating-point
  snapshot. The library hash alone cannot identify the exact linked ELF.
- The existing text fallback is retained, including its legacy exception
  handling limitations.
- Before enabling in production, cross-build all supported targets, check the
  copied VBR handler size (exception vector must fit before offset 0x400),
  and test unhandled/handled exceptions, TRAPA #31, TLB forwarding, banked
  registers, explicit panic and DMA errors on hardware.

The vendored QR encoder is unmodified [Nayuki QR Code generator v1.8.0](https://github.com/nayuki/QR-Code-generator/tree/v1.8.0/c),
MIT license retained in both source files.
