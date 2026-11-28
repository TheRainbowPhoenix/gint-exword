import struct
import unittest
from decode_crash import decode


class CrashFormatTest(unittest.TestCase):
    def packet(self, flags, words=()):
        return b"GCR1" + struct.pack(">5I", flags, 0x1234567, 8, 2, 0xe0) + (
            struct.pack(f">{len(words)}I", *words))

    def test_software(self):
        self.assertIsNone(decode(self.packet(0))["registers"])

    def test_context(self):
        result = decode(self.packet(3, range(24)))
        self.assertEqual(result["registers"]["r15"], "0x0000000f")
        self.assertEqual(result["registers"]["spc"], "0x00000014")
        self.assertEqual(result["gint_hash"], "1234567")

    def test_bank1(self):
        result = decode(self.packet(1, range(24)))
        self.assertIsNone(result["registers"]["r0"])
        self.assertEqual(result["registers"]["r8"], "0x00000008")

    def test_dma(self):
        self.assertEqual(decode(self.packet(7, range(33)))["dma"]["dmaor"], "0x00000020")

    def test_invalid(self):
        for packet in (b"", self.packet(2), self.packet(3), self.packet(8)):
            with self.assertRaises(ValueError):
                decode(packet)


if __name__ == "__main__":
    unittest.main()
