#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Operational firmware images (DESIGN.md Section 4.7): a 512-byte header, then the binary.

  fw_image.py header BINARY VERSION_H IMAGE     unsigned image from the build's binary; the
                                                version from fw_version.h (standard library only)
  fw_image.py sign IMAGE PRIVATE_KEY SIGNED     signs the header (Ed25519, bytes 0-107)
  fw_image.py patch [--from IMAGE] IMAGE PATCH  detools patch from an image, or from an empty
                                                image for a full transfer
  fw_image.py check IMAGE [--public PUBLIC_KEY] checks the hash, and the signature with a key
  fw_image.py keygen PRIVATE_KEY PUBLIC_KEY     new key pair: private key PEM (mode 0600),
                                                public key as 64 hex digits
  fw_image.py publish IMAGE DIR --key PRIVATE_KEY --public PUBLIC_KEY [--test]
      publishes the unsigned Release image as a release in DIR, a copy of the server's firmware/
      folder (android/DESIGN.md Section 4.1): signs it, checks the signature with the public key
      the bootloaders are built with, writes the signed image entrylens-<v>.bin (for production
      over SWD), the full transfer entrylens-<v>.update and the patch from the previous release
      entrylens-<prev>-<v>.update, then index.json, and deletes the previous release's files.
      Refuses an image that would check the next update with another key, a previous release
      signed with another key, and unless --test (a release for tests only) a development
      or test build, a version that is not a release (DESIGN.md Section 4.3) and the development
      key.
  fw_image.py install DIR TARGET [--test]
      copies the release in DIR for download into TARGET, in the server's package: index.json and
      the patches it lists, after a check of their sha256 (standard library only). Refuses a
      version that is not a release, unless --test.

sign and publish refuse a test build with an injected fault (APP_INJECT) with any key but the
development key, also with --test.

sign, patch, check with a key, keygen and publish need `pip install -r tools/requirements.txt`.
"""
import argparse
import hashlib
import json
import os
import re
import struct
import sys

HEADER_SIZE = 512
MAGIC = b"ELFW"
FORMAT_VERSION = 1
VERSION_LEN = 32
SIGNED_LEN = 108
SLOT_SIZE = 212 * 1024
# The patch format the C decoder is built for (cmake/external.cmake, DESIGN.md Section 4.7.2)
HEATSHRINK_WINDOW_SZ2 = 8
HEATSHRINK_LOOKAHEAD_SZ2 = 7
DETOOLS_VERSION = "0.53.1"  # the C decoder's release (cmake/external.cmake), as requirements.txt
# Without "-dirty" or a commit suffix (cmake/version.cmake)
RELEASE_VERSION = r"[0-9A-Za-z.]+"
FIRMWARE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEV_PUBLIC_KEY = os.path.join(FIRMWARE_DIR, "dev.pub")


def build_header(binary, version):
    """Unsigned header for binary."""
    encoded = version.encode("ascii")
    if not encoded or len(encoded) > VERSION_LEN:
        raise ValueError(f"version {version!r} must have 1 to {VERSION_LEN} characters")
    if not binary or len(binary) > SLOT_SIZE - HEADER_SIZE:
        raise ValueError(f"binary of {len(binary)} B does not fit the {SLOT_SIZE} B slot")
    header = MAGIC + struct.pack("<HHI", FORMAT_VERSION, 0, len(binary))
    header += encoded.ljust(VERSION_LEN, b"\0") + hashlib.sha512(binary).digest()
    return header.ljust(HEADER_SIZE, b"\0")


def parse_image(image):
    """(version, binary) of an image; raises ValueError if the header or hash is wrong."""
    if len(image) < HEADER_SIZE or image[:4] != MAGIC:
        raise ValueError("no image header")
    fmt, _, size = struct.unpack_from("<HHI", image, 4)
    if fmt != FORMAT_VERSION or size == 0 or len(image) != HEADER_SIZE + size:
        raise ValueError("wrong header format or size")
    binary = image[HEADER_SIZE:]
    if hashlib.sha512(binary).digest() != image[44:108]:
        raise ValueError("wrong hash")
    return image[12:44].rstrip(b"\0").decode("ascii"), binary


def read_version(version_h):
    """FW_VERSION from the build's fw_version.h."""
    with open(version_h, encoding="ascii") as f:
        match = re.search(r'#define\s+FW_VERSION\s+"([^"]*)"', f.read())
    if not match:
        raise ValueError(f"no FW_VERSION in {version_h}")
    return match.group(1)


def load_private_key(path):
    from cryptography.hazmat.primitives import serialization
    with open(path, "rb") as f:
        return serialization.load_pem_private_key(f.read(), password=None)


def load_public_key(path):
    from cryptography.hazmat.primitives.asymmetric import ed25519
    with open(path, encoding="ascii") as f:
        return ed25519.Ed25519PublicKey.from_public_bytes(bytes.fromhex(f.read().strip()))


def is_development_key(public_key):
    return (os.path.exists(DEV_PUBLIC_KEY) and
            public_bytes(public_key) == public_bytes(load_public_key(DEV_PUBLIC_KEY)))


def sign_image(image, private_key):
    """image with its header signed. An image with an injected fault only with the development key:
    every sensor would install one signed with the release key, and some need SWD after it."""
    _, binary = parse_image(image)
    if FAULT_MARK in binary and not is_development_key(private_key.public_key()):
        raise ValueError("the image is a test build with an injected fault: sign it only with the "
                         "development key, or build with no APP_INJECT")
    signature = private_key.sign(image[:SIGNED_LEN])
    return image[:SIGNED_LEN] + signature + image[SIGNED_LEN + 64:]


def make_patch(old, new):
    """detools sequential patch from old (b"" for a full transfer) to new."""
    import io
    import detools
    patch = io.BytesIO()
    detools.create_patch(io.BytesIO(old), io.BytesIO(new), patch, compression="heatshrink",
                         heatshrink_window_sz2=HEATSHRINK_WINDOW_SZ2,
                         heatshrink_lookahead_sz2=HEATSHRINK_LOOKAHEAD_SZ2)
    return patch.getvalue()


def apply_patch(old, patch):
    """The image a detools patch gives from old."""
    import io
    import detools
    new = io.BytesIO()
    detools.apply_patch(io.BytesIO(old), io.BytesIO(patch), new)
    return new.getvalue()


def check_signature(image, public_key):
    """Raises ValueError unless image is signed with public_key's private key."""
    from cryptography.exceptions import InvalidSignature
    try:
        public_key.verify(image[SIGNED_LEN:SIGNED_LEN + 64], image[:SIGNED_LEN])
    except InvalidSignature:
        raise ValueError("signature does not match the public key") from None


def file_entry(name, data):
    return {"file": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}


# Strings only a development or test build of the operational firmware contains (App/app.c)
FAULT_MARK = b"(test build"  # with APP_INJECT
DEVELOPMENT_MARKS = (b"(development build)", FAULT_MARK)


def public_bytes(public_key):
    from cryptography.hazmat.primitives import serialization
    return public_key.public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)


def publish(unsigned, directory, private_key, public_key, test=False):
    """Writes the release of the unsigned image into directory; returns the lines to print."""
    import detools
    if detools.__version__ != DETOOLS_VERSION:
        raise ValueError(f"detools {detools.__version__} instead of {DETOOLS_VERSION}, the "
                         "sensors' decoder: pip install -r tools/requirements.txt")
    version, binary = parse_image(unsigned)
    # The firmware checks the next update with the key it was built with (FW_SIGNING_KEY)
    if public_bytes(public_key) not in binary:
        raise ValueError("the image checks updates with another key than the public key: build "
                         "it with -DFW_SIGNING_KEY=<the public key>")
    if not test:
        if is_development_key(public_key):
            raise ValueError("the development key is for tests only: use the release key")
        if not re.fullmatch(RELEASE_VERSION, version):
            raise ValueError(f"version {version} is not a release: commit a changed VERSION and "
                             "build from that commit, without other changes")
        for mark in DEVELOPMENT_MARKS:
            if mark in binary:
                raise ValueError(f"the image is a {mark.decode()[1:]}: build with "
                                 "DEVELOPMENT=OFF and no APP_INJECT")

    signed = sign_image(unsigned, private_key)
    check_signature(signed, public_key)

    index_path = os.path.join(directory, "index.json")
    previous = None
    if os.path.exists(index_path):
        with open(index_path, encoding="utf-8") as f:
            previous = json.load(f)
        if previous["version"] == version:
            raise ValueError(f"{version} is already published in {directory}")
        # The previous image, from its full transfer: a patch from an empty image
        full = read_file(os.path.join(directory, previous["full"]["file"]))
        if hashlib.sha256(full).hexdigest() != previous["full"]["sha256"]:
            raise ValueError(f"{previous['full']['file']} does not match index.json")
        previous_image = apply_patch(b"", full)
        if parse_image(previous_image)[0] != previous["version"]:
            raise ValueError(f"{previous['full']['file']} is not version {previous['version']}")
        try:
            check_signature(previous_image, public_key)
        except ValueError:
            raise ValueError(f"release {previous['version']} is signed with another key: the "
                             "sensors would refuse this release") from None

    files = {f"entrylens-{version}.bin": signed}
    full_name = f"entrylens-{version}.update"
    files[full_name] = make_patch(b"", signed)
    index = {"version": version, "full": file_entry(full_name, files[full_name]), "patches": []}
    if previous is not None:
        name = f"entrylens-{previous['version']}-{version}.update"
        files[name] = make_patch(previous_image, signed)
        if apply_patch(previous_image, files[name]) != signed:
            raise ValueError("the patch from the previous release does not give the image")
        index["patches"].append({"from": previous["version"], **file_entry(name, files[name])})
    if apply_patch(b"", files[full_name]) != signed:
        raise ValueError("the full transfer does not give the image")

    # The files first and the index last, so a reader never sees an index without its files
    os.makedirs(directory, exist_ok=True)
    for name, data in files.items():
        write_file(os.path.join(directory, name), data)
    write_file(index_path, (json.dumps(index, indent=2) + "\n").encode("utf-8"))
    removed = []
    for name in sorted(os.listdir(directory)):
        if re.fullmatch(r"entrylens-.*\.(bin|update)", name) and name not in files:
            os.remove(os.path.join(directory, name))
            removed.append(name)

    lines = [f"published {version} into {directory}"]
    lines += [f"  {name}: {len(data)} B" for name, data in files.items()]
    lines += [f"  removed {name}" for name in removed]
    return lines


def install(directory, target, test=False):
    """Copies the release in directory into target; returns the lines to print."""
    index_json = read_file(os.path.join(directory, "index.json"))
    index = json.loads(index_json)
    if not test and not re.fullmatch(RELEASE_VERSION, index["version"]):
        raise ValueError(f"version {index['version']} is not a release")
    files = {}
    for entry in [index["full"], *index["patches"]]:
        name = entry["file"]
        if os.path.basename(name) != name:
            raise ValueError(f"{name} is not a file name")
        files[name] = read_file(os.path.join(directory, name))
        if hashlib.sha256(files[name]).hexdigest() != entry["sha256"]:
            raise ValueError(f"{name} does not match index.json")
    os.umask(0o022)
    os.makedirs(target, exist_ok=True)
    for name, data in files.items():
        write_file(os.path.join(target, name), data)
    write_file(os.path.join(target, "index.json"), index_json)
    return [f"firmware {index['version']}"]


def write_file(path, data, mode=0o644):
    tmp = path + ".tmp"
    with open(os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, mode), "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def read_file(path):
    with open(path, "rb") as f:
        return f.read()


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("header")
    p.add_argument("binary")
    p.add_argument("version_h")
    p.add_argument("image")
    p = sub.add_parser("sign")
    p.add_argument("image")
    p.add_argument("private_key")
    p.add_argument("signed")
    p = sub.add_parser("patch")
    p.add_argument("--from", dest="base")
    p.add_argument("image")
    p.add_argument("patch")
    p = sub.add_parser("check")
    p.add_argument("image")
    p.add_argument("--public")
    p = sub.add_parser("keygen")
    p.add_argument("private_key")
    p.add_argument("public_key")
    p = sub.add_parser("publish")
    p.add_argument("image")
    p.add_argument("directory")
    p.add_argument("--key", required=True)
    p.add_argument("--public", required=True)
    p.add_argument("--test", action="store_true")
    p = sub.add_parser("install")
    p.add_argument("directory")
    p.add_argument("target")
    p.add_argument("--test", action="store_true")
    args = parser.parse_args()

    try:
        if args.command == "header":
            binary = read_file(args.binary)
            write_file(args.image, build_header(binary, read_version(args.version_h)) + binary)
        elif args.command == "sign":
            write_file(args.signed, sign_image(read_file(args.image),
                                               load_private_key(args.private_key)))
        elif args.command == "patch":
            new = read_file(args.image)
            parse_image(new)
            old = read_file(args.base) if args.base else b""
            write_file(args.patch, make_patch(old, new))
        elif args.command == "check":
            image = read_file(args.image)
            version, binary = parse_image(image)
            signed = any(image[SIGNED_LEN:SIGNED_LEN + 64])
            if args.public:
                check_signature(image, load_public_key(args.public))
            print(f"{version}, {len(binary)} B, hash ok, "
                  + ("signature ok" if args.public else
                     "signed (not checked)" if signed else "unsigned"))
        elif args.command == "keygen":
            from cryptography.hazmat.primitives import serialization
            from cryptography.hazmat.primitives.asymmetric import ed25519
            if os.path.exists(args.private_key):
                raise ValueError(f"{args.private_key} exists; not overwritten")
            key = ed25519.Ed25519PrivateKey.generate()
            pem = key.private_bytes(serialization.Encoding.PEM,
                                    serialization.PrivateFormat.PKCS8,
                                    serialization.NoEncryption())
            public = key.public_key().public_bytes(serialization.Encoding.Raw,
                                                   serialization.PublicFormat.Raw)
            write_file(args.private_key, pem, 0o600)
            write_file(args.public_key, (public.hex() + "\n").encode("ascii"))
        elif args.command == "publish":
            for line in publish(read_file(args.image), args.directory,
                                load_private_key(args.key), load_public_key(args.public),
                                args.test):
                print(line)
        elif args.command == "install":
            for line in install(args.directory, args.target, args.test):
                print(line)
    except Exception as e:  # pylint: disable=broad-except
        print(f"fw_image.py {args.command}: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
