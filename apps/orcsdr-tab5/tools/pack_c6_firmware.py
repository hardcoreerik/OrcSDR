"""Compress the ESP-Hosted C6 image for embedding. Prints "<raw bytes>;<crc32>" for CMake."""
import sys
import zlib

source, packed = sys.argv[1], sys.argv[2]
with open(source, "rb") as handle:
    raw = handle.read()
if not raw:
    sys.exit("C6 firmware image is empty")
data = zlib.compress(raw, 9)
try:
    with open(packed, "rb") as handle:
        unchanged = handle.read() == data
except OSError:
    unchanged = False
if not unchanged:
    with open(packed, "wb") as handle:
        handle.write(data)
print(f"{len(raw)};{zlib.crc32(raw)}")
