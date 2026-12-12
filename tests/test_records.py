from io import BytesIO
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from vbc import HEADER, MAX_FRAME, records

AU = b"\0\0\0\1\x40\1"
FIRST = HEADER.pack(b"VBC1", 0, 0, len(AU)) + AU


class TestReader(unittest.TestCase):
    def test_hold(self):
        stream = FIRST + HEADER.pack(b"VBC1", 1, 2, 0)
        self.assertEqual(list(records(BytesIO(stream))), [(0, AU), (2, b"")])

    def test_corruption(self):
        for data in [b"", FIRST[:14], FIRST[:-1], FIRST + FIRST, b"AVC1" + FIRST[4:],
                     HEADER.pack(b"VBC1", 0, 1, len(AU)) + AU,
                     HEADER.pack(b"VBC1", 0, 2, 0),
                     HEADER.pack(b"VBC1", 0, 0, MAX_FRAME + 1),
                     HEADER.pack(b"VBC1", 0, 0, 3) + b"xyz",
                     FIRST + HEADER.pack(b"VBC1", 1, 3, 0),
                     FIRST + HEADER.pack(b"VBC1", 1, 2, len(AU)) + AU,
                     FIRST + HEADER.pack(b"VBC1", 2, 2, 0)]:
            with self.subTest(data=data), self.assertRaises(ValueError):
                list(records(BytesIO(data)))
