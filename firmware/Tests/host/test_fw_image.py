# SPDX-License-Identifier: MPL-2.0
"""Tests of fw_image.py publish; skipped without the packages of tools/requirements.txt (run with
external/venv/bin/python)."""
import hashlib
import json
import os
import random
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "tools"))
import fw_image  # noqa: E402  pylint: disable=wrong-import-position

try:
    import detools  # noqa: F401  pylint: disable=unused-import
    from cryptography.hazmat.primitives.asymmetric import ed25519
    PACKAGES = True
except ImportError:
    PACKAGES = False


def unsigned_image(version, seed, note=b"", key=b""):
    """An unsigned image of code-like bytes holding key, the public key it checks updates with;
    images of nearby seeds share most of them."""
    rng = random.Random(1)
    words = [rng.getrandbits(32).to_bytes(4, "little") for _ in range(64)]
    binary = bytearray(b"".join(rng.choice(words) for _ in range(6000)))
    binary[1000 + seed * 16:1000 + seed * 16 + 16] = bytes([seed]) * 16
    binary += key + b"Entrylens" + note
    return fw_image.build_header(bytes(binary), version) + bytes(binary)


@unittest.skipUnless(PACKAGES, "needs detools and cryptography")
class ReleaseTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()  # pylint: disable=consider-using-with
        self.dir = os.path.join(self.tmp.name, "firmware")
        self.key = ed25519.Ed25519PrivateKey.generate()
        self.public = self.key.public_key()

    def tearDown(self):
        self.tmp.cleanup()

    def image(self, version, seed, note=b""):
        return unsigned_image(version, seed, note, fw_image.public_bytes(self.public))

    def publish(self, image, key=None, test=False):
        return fw_image.publish(image, self.dir, key or self.key, self.public, test)

    def development_key(self):
        """While in use, the test's key is the development key."""
        dev = os.path.join(self.tmp.name, "dev.pub")
        with open(dev, "w", encoding="ascii") as f:
            f.write(fw_image.public_bytes(self.public).hex() + "\n")
        return mock.patch.object(fw_image, "DEV_PUBLIC_KEY", dev)

    def index(self):
        with open(os.path.join(self.dir, "index.json"), encoding="utf-8") as f:
            return json.load(f)

    def read(self, name):
        return fw_image.read_file(os.path.join(self.dir, name))

    def check_entry(self, entry):
        data = self.read(entry["file"])
        self.assertEqual((entry["size"], entry["sha256"]),
                         (len(data), hashlib.sha256(data).hexdigest()))
        return data

    def test_first_and_next_release(self):
        self.publish(self.image("1.0.0", 1))
        index = self.index()
        self.assertEqual((index["version"], index["patches"]), ("1.0.0", []))
        signed = self.read("entrylens-1.0.0.bin")
        fw_image.check_signature(signed, self.public)
        self.assertEqual(fw_image.apply_patch(b"", self.check_entry(index["full"])), signed)

        self.publish(self.image("1.1.0", 2))
        index = self.index()
        self.assertEqual(index["version"], "1.1.0")
        self.assertEqual(index["full"]["file"], "entrylens-1.1.0.update")
        new = self.read("entrylens-1.1.0.bin")
        self.assertEqual(fw_image.apply_patch(b"", self.check_entry(index["full"])), new)
        [patch] = index["patches"]
        self.assertEqual((patch["from"], patch["file"]), ("1.0.0", "entrylens-1.0.0-1.1.0.update"))
        delta = self.check_entry(patch)
        self.assertEqual(fw_image.apply_patch(signed, delta), new)
        self.assertLess(len(delta), index["full"]["size"] // 4)
        # The previous release's files are gone; the index lists the rest
        self.assertEqual(sorted(os.listdir(self.dir)),
                         ["entrylens-1.0.0-1.1.0.update", "entrylens-1.1.0.bin",
                          "entrylens-1.1.0.update", "index.json"])

        self.publish(self.image("1.2.0", 3))
        self.assertEqual(self.index()["patches"][0]["from"], "1.1.0")
        self.assertNotIn("entrylens-1.0.0-1.1.0.update", os.listdir(self.dir))

    def test_refuses_development_versions_and_builds(self):
        for version in ("1.0.0-dirty", "1.0.0-2-g1a2b3c4"):
            with self.assertRaisesRegex(ValueError, "not a release"):
                self.publish(self.image(version, 1))
        for note in (b" (development build)", b" (development build) (test build: inject HANG)"):
            with self.assertRaisesRegex(ValueError, "development build"):
                self.publish(self.image("1.0.0", 1, note))
        with self.assertRaisesRegex(ValueError, "test build"):
            self.publish(self.image("1.0.0", 1, b" (test build: inject HANG)"))
        self.assertFalse(os.path.exists(self.dir))
        self.publish(self.image("1.0.0-dirty", 1, b" (development build)"), test=True)
        self.assertEqual(self.index()["version"], "1.0.0-dirty")

    def test_signs_injected_faults_only_with_the_development_key(self):
        image = self.image("1.0.0-dirty", 1, b" (test build: inject NO_CONFIG)")
        with self.assertRaisesRegex(ValueError, "injected fault"):
            self.publish(image, test=True)
        with self.assertRaisesRegex(ValueError, "injected fault"):
            fw_image.sign_image(image, self.key)
        self.assertFalse(os.path.exists(self.dir))
        with self.development_key():
            self.publish(image, test=True)
        self.assertEqual(self.index()["version"], "1.0.0-dirty")

    def test_refuses_a_released_version(self):
        self.publish(self.image("1.0.0", 1))
        with self.assertRaisesRegex(ValueError, "already published"):
            self.publish(self.image("1.0.0", 2))

    def test_refuses_a_key_other_than_the_public_key(self):
        with self.assertRaisesRegex(ValueError, "does not match the public key"):
            self.publish(self.image("1.0.0", 1), key=ed25519.Ed25519PrivateKey.generate())
        self.assertFalse(os.path.exists(self.dir))

    def test_refuses_a_previous_release_with_another_key(self):
        self.publish(self.image("1.0.0", 1))
        self.key = ed25519.Ed25519PrivateKey.generate()
        self.public = self.key.public_key()
        with self.assertRaisesRegex(ValueError, "signed with another key"):
            self.publish(self.image("1.1.0", 2))
        self.assertEqual(self.index()["version"], "1.0.0")

    def test_refuses_an_image_built_with_another_key(self):
        other = ed25519.Ed25519PrivateKey.generate().public_key()
        for test in (False, True):
            with self.assertRaisesRegex(ValueError, "checks updates with another key"):
                self.publish(unsigned_image("1.0.0", 1, key=fw_image.public_bytes(other)),
                             test=test)
        self.assertFalse(os.path.exists(self.dir))

    def test_refuses_the_development_key(self):
        with self.development_key():
            with self.assertRaisesRegex(ValueError, "development key"):
                self.publish(self.image("1.0.0", 1))
            self.publish(self.image("1.0.0", 1), test=True)

    def test_refuses_a_changed_download(self):
        self.publish(self.image("1.0.0", 1))
        with open(os.path.join(self.dir, "entrylens-1.0.0.update"), "ab") as f:
            f.write(b"\0")
        with self.assertRaisesRegex(ValueError, "does not match index.json"):
            self.publish(self.image("1.1.0", 2))


if __name__ == "__main__":
    unittest.main()
