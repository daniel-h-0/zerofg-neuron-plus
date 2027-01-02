"""Verify the architecture guard without a Hexagon SDK."""
import runpy
from pathlib import Path
import unittest


check_workers = runpy.run_path(str(Path(__file__).with_name("package.py")))["check_workers"]


def worker(arch):
    data = bytearray(52)
    data[:7] = b"\x7fELF\x01\x01\x01"
    data[16:20] = b"\x03\0\xa4\0"
    data[36] = arch
    return bytes(data)


class AndroidWorkers(unittest.TestCase):
    def test_requires_two_matching_workers(self):
        for arch in (0x73, 0x75, 0x79, 0x81):
            first, second = "720/libresident_skel.so", "1080/libresident_skel.so"
            entries = {"ARCH.txt": f"v{arch:x}\n".encode(), first: worker(arch), second: worker(arch)}
            check_workers(entries)
            mixed = [(h, worker(other)) for h in (first, second)
                     for other in (0x68, 0x73, 0x75, 0x79, 0x81) if other != arch]
            for name, bad in (("ARCH.txt", b"v68\n"), ("ARCH.txt", b"v99\n"), *mixed,
                              (second, worker(arch)[:40]), (second, b"x" * 52)):
                with self.subTest(arch=arch, name=name), self.assertRaises(ValueError):
                    check_workers({**entries, name: bad})


if __name__ == "__main__":
    unittest.main()
