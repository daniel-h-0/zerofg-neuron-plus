"""Rebuild this folder's offline viewer."""
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from midpoint_viewer import main

main(HERE)
