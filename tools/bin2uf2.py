#!/usr/bin/env python3
# Minimal firmware.bin -> firmware.uf2 converter for SAMD21 (QT Py M0).
# App flash base is 0x2000 (above the bootloader); family id is SAMD21's.
import struct, sys

UF2_MAGIC_START0 = 0x0A324655
UF2_MAGIC_START1 = 0x9E5D5157
UF2_MAGIC_END    = 0x0AB16F30
FLAG_FAMILY_ID   = 0x00002000
FAMILY_SAMD21    = 0x68ED2B88
BASE_ADDR        = 0x2000
PAYLOAD          = 256

def main(src, dst, base=BASE_ADDR):
    with open(src, "rb") as f:
        data = f.read()
    numblocks = (len(data) + PAYLOAD - 1) // PAYLOAD
    out = bytearray()
    for i in range(numblocks):
        chunk = data[i * PAYLOAD:(i + 1) * PAYLOAD]
        hd = struct.pack("<IIIIIIII",
                         UF2_MAGIC_START0, UF2_MAGIC_START1, FLAG_FAMILY_ID,
                         base + i * PAYLOAD, len(chunk), i, numblocks,
                         FAMILY_SAMD21)
        block = hd + chunk + b"\x00" * (476 - len(chunk))
        block += struct.pack("<I", UF2_MAGIC_END)
        assert len(block) == 512
        out += block
    with open(dst, "wb") as f:
        f.write(out)
    print(f"wrote {dst}: {numblocks} blocks, {len(data)} bytes @ 0x{base:04X}")

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
