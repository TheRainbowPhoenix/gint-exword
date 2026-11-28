#!/usr/bin/env python3
"""Host regression tests for the version-1 QR crash wire format."""
import struct
import unittest
from decode_crash import decode


def report(flags, extra=b"", code=0x040):
    return b"GCR1" + struct.pack(">5I", flags, 0x1234567, 1, 2, code) + extra


class CrashQRDecoderTest(unittest.TestCase):
    def test_software_panic_has_no_registers(self):
        data=decode(report(0))
        self.assertEqual(data["exception"],"0x00000040")
        self.assertEqual(data["gint_hash"],"1234567")
        self.assertIsNone(data["registers"])

    def test_exception_frame_preserves_registers(self):
        raw=report(3,struct.pack(">24I",*range(24)))
        data=decode(raw)
        self.assertEqual(data["registers"]["r0"],"0x00000000")
        self.assertEqual(data["registers"]["spc"],"0x00000014")
        self.assertEqual(data["registers"]["tea"],"0x00000016")
        self.assertEqual(data["registers"]["tra"],"0x00000017")

    def test_bank1_masks_low_regs_and_decodes_dma(self):
        values=struct.pack(">24I",*range(24))
        dma=struct.pack(">9I",*range(100,109))
        data=decode(report(5,values+dma,code=0x1020))
        self.assertIsNone(data["registers"]["r0"])
        self.assertEqual(data["registers"]["r8"],"0x00000008")
        self.assertEqual(data["dma"]["sar0"],"0x00000064")
        self.assertEqual(data["dma"]["dmaor"],"0x0000006c")

    def test_rejects_invalid_frames(self):
        for bad in (b"",b"NOTGCR1",report(0)+b"x",report(3),
                    report(2),report(8),report(1,bytes(95))):
            with self.subTest(data=bad[:8]):
                with self.assertRaises(ValueError):
                    decode(bad)


if __name__ == "__main__":
    unittest.main()
