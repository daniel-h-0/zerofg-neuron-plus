"""Write the synthetic 720p stream for publish_test.sh: ten RGBA8 frames, no game picture.

Consecutive frames give a still pair, two sideways shifts (12 and 11
pixels), three changes of scene, a rotation, its reverse and a pitch turn.
"""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pair import frame

STREAM = (("still", False), ("still", True), ("scroll", True), ("uneven", True), ("cut", True),
          ("roll", False), ("roll", True), ("roll", False), ("pitch", False), ("pitch", True))

if __name__ == "__main__":
    made = {}
    with open(sys.argv[1], "xb") as out:
        for key in STREAM:
            if key not in made:
                made[key] = frame(*key)
            out.write(made[key])
