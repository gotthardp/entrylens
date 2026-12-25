#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Releases of the app: index.json, which the app reads (DESIGN.md Section 2), and the APK it names.

  app_release.py publish APK DIR --apksigner APKSIGNER [--test]
      publishes the signed APK in DIR as entrylens-<version>.apk, with index.json and the link
      entrylens.apk to it, and deletes the previous release's APK. The version is that in Gradle's
      output-metadata.json beside the APK. Refuses an APK signed with another key than the
      previous release, as phones would, a lower version, and unless --test the same version.
  app_release.py install DIR TARGET [--test]
      copies the release in DIR into TARGET, in the server's package, after a check of its sha256.

Both refuse an APK that is not signed with a release key, unless --test (for tests only).
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys

# In an APK with a v2 or later signature, and the name in the debug key's certificate
APK_SIGNED = b"APK Sig Block 42"
APK_DEBUG_KEY = b"Android Debug"


def read_file(path):
    with open(path, "rb") as f:
        return f.read()


def write_file(path, data):
    with open(path, "wb") as f:
        f.write(data)


def check_release_key(name, apk):
    if APK_SIGNED not in apk or APK_DEBUG_KEY in apk:
        raise ValueError(f"{name} is not signed with a release key")


def read_release(directory):
    """(index.json, version, APK's name, APK) of the release in directory, after checking it."""
    index_json = read_file(os.path.join(directory, "index.json"))
    index = json.loads(index_json)
    name = index["file"]
    if os.path.basename(name) != name:
        raise ValueError(f"{name} is not a file name")
    apk = read_file(os.path.join(directory, name))
    if hashlib.sha256(apk).hexdigest() != index["sha256"]:
        raise ValueError(f"{name} does not match index.json")
    return index_json, index["version"], name, apk


def write_release(directory, index_json, name, apk):
    """The index last, so that a reader never sees it without its APK."""
    os.umask(0o022)
    os.makedirs(directory, exist_ok=True)
    write_file(os.path.join(directory, name), apk)
    link = os.path.join(directory, "entrylens.apk")
    if os.path.lexists(link):
        os.remove(link)
    os.symlink(name, link)
    write_file(os.path.join(directory, "index.json"), index_json)


def signers(apksigner, path):
    """The SHA-256 of the certificates that path is signed with, after checking its signature."""
    run = subprocess.run([apksigner, "verify", "--print-certs", path], capture_output=True,
                         text=True, check=False)
    found = set(re.findall(r"certificate SHA-256 digest: ([0-9a-f]{64})", run.stdout))
    if run.returncode != 0 or not found:
        raise ValueError(f"{path} is not signed: {(run.stderr or run.stdout).strip()}")
    return found


def numbers(version):
    """1.2.3 as [1, 2, 3], to compare versions."""
    if not re.fullmatch(r"\d+(\.\d+)*", version):
        raise ValueError(f"version {version} is not numbers separated by dots")
    return [int(part) for part in version.split(".")]


def publish(path, directory, apksigner, test):
    """Publishes the APK at path in directory; returns the lines to print."""
    metadata = json.loads(read_file(os.path.join(os.path.dirname(path), "output-metadata.json")))
    [element] = metadata["elements"]
    version = element["versionName"]
    apk = read_file(path)
    if not test:
        check_release_key(path, apk)
    signer = signers(apksigner, path)
    lines = [f"published app {version} into {directory}"]

    if os.path.exists(os.path.join(directory, "index.json")):
        _, previous, name, _ = read_release(directory)
        if signers(apksigner, os.path.join(directory, name)) != signer:
            raise ValueError(f"the release {previous} in {directory} is signed with another key: "
                             "phones that have it would refuse this one")
        if numbers(version) < numbers(previous):
            raise ValueError(f"version {version} is lower than the released {previous}")
        if numbers(version) == numbers(previous):
            if not test:
                raise ValueError(f"{version} is already published in {directory}: raise "
                                 "versionName in app/build.gradle.kts")
            lines.append("  the version is the same as before, so the app does not offer this "
                         "update: install it from the web interface")

    name = f"entrylens-{version}.apk"
    index = {"version": version, "file": name, "sha256": hashlib.sha256(apk).hexdigest()}
    write_release(directory, (json.dumps(index, indent=2) + "\n").encode("utf-8"), name, apk)
    for old in sorted(os.listdir(directory)):
        if re.fullmatch(r"entrylens-.*\.apk", old) and old != name:
            os.remove(os.path.join(directory, old))
            lines.append(f"  removed {old}")
    return lines


def install(directory, target, test):
    """Copies the release in directory into target; returns the lines to print."""
    index_json, version, name, apk = read_release(directory)
    if not test:
        check_release_key(name, apk)
    write_release(target, index_json, name, apk)
    return [f"app {version}"]


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("publish")
    p.add_argument("apk")
    p.add_argument("directory")
    p.add_argument("--apksigner", required=True)
    p.add_argument("--test", action="store_true")
    p = sub.add_parser("install")
    p.add_argument("directory")
    p.add_argument("target")
    p.add_argument("--test", action="store_true")
    args = parser.parse_args()
    try:
        if args.command == "publish":
            lines = publish(args.apk, args.directory, args.apksigner, args.test)
        else:
            lines = install(args.directory, args.target, args.test)
    except KeyError as e:
        sys.exit(f"app_release.py {args.command}: {e} is missing in the JSON file")
    except (OSError, ValueError) as e:
        sys.exit(f"app_release.py {args.command}: {e}")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
