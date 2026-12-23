#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Writes the firmware update test data of the host tests into Tests/data (run from the firmware
folder, with the packages of tools/requirements.txt):

  fw_a.bin, fw_b.bin  two signed test images, B a changed A
  fw_full.patch       full transfer of B (from an empty image)
  fw_delta.patch      patch from A to B
  fw_unsigned.patch   full transfer of B unsigned
  fw_other_key.patch  full transfer of B signed with another key

The images are signed with the test key from seed 00 01 .. 1F, which the host tests derive with
Monocypher; it is for tests only.
"""
import os
import random
import sys

from cryptography.hazmat.primitives.asymmetric import ed25519

sys.path.insert(0, os.path.join(os.getcwd(), "tools"))
import fw_image  # noqa: E402  pylint: disable=wrong-import-position

TEST_SEED = bytes(range(32))
OUT = "Tests/data"


def code_like(rng, size):
    """Bytes with repeats, so the patch compresses as code does."""
    words = [rng.getrandbits(32).to_bytes(4, "little") for _ in range(64)]
    return b"".join(rng.choice(words) for _ in range(size // 4))


def main():
    rng = random.Random(1)
    key = ed25519.Ed25519PrivateKey.from_private_bytes(TEST_SEED)
    other = ed25519.Ed25519PrivateKey.from_private_bytes(bytes(32))
    binary_a = code_like(rng, 6000)
    binary_b = binary_a[:2000] + code_like(rng, 400) + binary_a[2000:]
    unsigned_b = fw_image.build_header(binary_b, "1.1.0") + binary_b
    image_a = fw_image.sign_image(fw_image.build_header(binary_a, "1.0.0") + binary_a, key)
    image_b = fw_image.sign_image(unsigned_b, key)
    files = {
        "fw_a.bin": image_a,
        "fw_b.bin": image_b,
        "fw_full.patch": fw_image.make_patch(b"", image_b),
        "fw_delta.patch": fw_image.make_patch(image_a, image_b),
        "fw_unsigned.patch": fw_image.make_patch(b"", unsigned_b),
        "fw_other_key.patch": fw_image.make_patch(b"", fw_image.sign_image(unsigned_b, other)),
    }
    for name, data in files.items():
        fw_image.write_file(os.path.join(OUT, name), data)
        print(f"{name}: {len(data)} B")


if __name__ == "__main__":
    main()
