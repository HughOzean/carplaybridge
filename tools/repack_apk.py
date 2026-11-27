"""Recompress an APK using standard DEFLATE, preserving every entry's bytes.

The result must be zipaligned and signed again. Stored resources stay stored.
"""
import argparse
import binascii
import importlib.metadata
from pathlib import Path
import struct
import sys
import zipfile
import zlib

parser = argparse.ArgumentParser()
parser.add_argument("source", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--tools", required=True)
args = parser.parse_args()
sys.path.insert(0, args.tools)
if importlib.metadata.version("zopfli") != "0.4.1":
    raise RuntimeError("Expected pinned zopfli 0.4.1")
import zopfli.zlib

source = args.source.read_bytes()
directory = bytearray()
expected = {}
with zipfile.ZipFile(args.source) as archive, args.output.open("wb") as output:
    for entry in archive.infolist():
        data = archive.read(entry)
        name = entry.filename.encode("utf-8")
        if entry.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            raise RuntimeError("Unsupported APK compression method")
        name_len, extra_len = struct.unpack_from("<HH", source, entry.header_offset + 26)
        start = entry.header_offset + 30 + name_len + extra_len
        packed = source[start:start + entry.compress_size]
        if entry.compress_type == zipfile.ZIP_DEFLATED:
            encoder = zlib.compressobj(9, zlib.DEFLATED, -15)
            normal = encoder.compress(data) + encoder.flush()
            smallest = zopfli.zlib.compress(data, numiterations=100)[2:-4]
            packed = min((packed, normal, smallest), key=len)
        crc = binascii.crc32(data) & 0xffffffff
        offset = output.tell()
        flags, dos_time, dos_date = 0x800, 0, 33  # UTF-8, 1980-01-01
        output.write(struct.pack("<I5H3I2H", 0x04034b50, 20, flags,
                                 entry.compress_type, dos_time, dos_date,
                                 crc, len(packed), len(data), len(name), 0))
        output.write(name)
        output.write(packed)
        directory.extend(struct.pack("<I6H3I5H2I", 0x02014b50, 20, 20, flags,
                                     entry.compress_type, dos_time, dos_date,
                                     crc, len(packed), len(data), len(name),
                                     0, 0, 0, 0, entry.external_attr, offset))
        directory.extend(name)
        expected[entry.filename] = data
    start = output.tell()
    output.write(directory)
    output.write(struct.pack("<I4H2IH", 0x06054b50, 0, 0, len(expected),
                             len(expected), len(directory), start, 0))
with zipfile.ZipFile(args.output) as archive:
    if set(archive.namelist()) != set(expected) or archive.testzip() is not None:
        raise RuntimeError("Repacked APK structure or CRC mismatch")
    for name, data in expected.items():
        if archive.read(name) != data:
            raise RuntimeError("Repacked APK entry changed: " + name)
print("Verified maximum-DEFLATE APK: all entry bytes preserved")
