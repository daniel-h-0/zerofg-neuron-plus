"""Use an argument probe to exercise the actual exported renderer build script."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent


@unittest.skipIf(os.name == "nt", "requires POSIX shell")
class Readback(unittest.TestCase):
    def test_cached_download_is_explicit_and_desktop_only(self):
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder)
            for name in ("waylandcomp/src", "waylandcomp/generated", "shaders"):
                (src / name).mkdir(parents=True)
            for setting, driver, expected in (
                (None, 0, 0),
                ("0", 1, 0),
                ("1", 0, 0),
                ("1", 1, 2),
                ("2", 0, 2),
            ):
                env = {
                    **os.environ,
                    "REPLAY_DRIVER": str(driver),
                    "CC": "echo",
                    "ZERO_POST_MOTION": "0",
                }
                env.pop("ZERO_REPLAY_CACHED", None)
                if setting is not None:
                    env["ZERO_REPLAY_CACHED"] = setting
                with self.subTest(setting=setting, driver=driver):
                    p = subprocess.run(
                        ["sh", HERE / "build_chain.sh", src, src / "replay"],
                        env=env,
                        check=False,
                        text=True,
                        capture_output=True,
                    )
                    self.assertEqual(p.returncode, expected, p.stderr)
                    self.assertEqual(
                        "-DZERO_REPLAY_CACHED=1" in p.stdout.split(),
                        setting == "1" and not driver,
                    )
