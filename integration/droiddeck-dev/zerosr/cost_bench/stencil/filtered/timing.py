"""Reproduce the equal-endpoint timing counterexample on CPU Vulkan."""
import argparse
import csv
import hashlib
import io
import os
from pathlib import Path
import subprocess
import sys

REFERENCE = 'bcc1cc6d4ba0c3b8fdcd23626b489c8a72871af751891e9ca674a8f3bef7374f'
PIXELS = 1280 * 720 * 4


def run(exe, truth):
    if not os.getenv('VK_DRIVER_FILES', '').endswith('/lvp_icd.json'):
        raise ValueError('Set VK_DRIVER_FILES to the local Lavapipe ICD')
    with truth.open('rb') as f:
        if hashlib.file_digest(f, 'sha256').hexdigest() != REFERENCE:
            raise ValueError('Unexpected aceapproach background')
    with truth.open('rb') as f:
        f.seek(2 * PIXELS)
        frames = f.read(5 * PIXELS)
    result = subprocess.run([exe, '--timing'], input=frames, stdout=subprocess.PIPE, check=True)
    return result.stdout.decode('ascii')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('exe', type=Path)
    parser.add_argument('truth', type=Path)
    args = parser.parse_args()
    trial = run(args.exe.resolve(), args.truth)
    baseline = Path(__file__).with_name('timing.csv')
    if list(csv.DictReader(io.StringIO(trial))) != list(csv.DictReader(baseline.read_text().splitlines())):
        raise ValueError('The timing replay differs from the recorded CPU results')
    sys.stdout.write(trial)
