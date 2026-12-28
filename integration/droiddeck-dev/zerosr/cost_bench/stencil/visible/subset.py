"""Repack eight complete lossless clips for the Android cost screen."""
import argparse
import gzip
import hashlib
from pathlib import Path

IDS = (0, 2, 3, 4, 5, 6, 7, 10)
PACKET = '6a8fb6d0c0c89183ae263c9359127398d7dbecb0bb61dde6d89c870f971acfd2'


def subset(src, out):
    with src.open('rb') as f:
        if hashlib.file_digest(f, 'sha256').hexdigest() != PACKET:
            raise ValueError('unrecognized nine-frame inputs')
    size = 1280 * 720 * 3 * 9
    with gzip.open(src, 'rb') as reader, out.open('xb') as dest:
        with gzip.GzipFile(filename='', fileobj=dest, mode='wb', compresslevel=3, mtime=0) as stream:
            for index in range(20):
                data = reader.read(size)
                if len(data) != size:
                    raise ValueError('missing source')
                if index in IDS:
                    stream.write(data)
            if reader.read(1):
                raise ValueError('unexpected source')

    with out.open('rb') as f:
        if hashlib.file_digest(f, 'sha256').hexdigest() != 'a94a865a91fa61b15c1acdb3b7720e4a44a0750f6025d51c6daef126f0fbde50':
            raise ValueError('unexpected repack')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    subset(args.source, args.output)
