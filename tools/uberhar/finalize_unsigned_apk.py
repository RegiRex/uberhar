#!/usr/bin/env python3
"""CodexAstraUlt-2: Complete local signing gates for a verified Actions handoff.

This command never publishes, downloads, installs, or generates signing keys.
The caller supplies raw GitHub API evidence acquired from the expected run.
"""

import argparse
import base64
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import zipfile

import prepare_signing_key


ROOT = Path(__file__).resolve().parents[2]
REPOSITORY = "RegiRex/uberhar"
BRANCH = "uberhar/hybrid-shaders"
PASSWORD_ENV = "UBERHAR_RELEASE_KEYSTORE_PASSWORD"
SIGNER_PASSWORD_ENV = "UBERHAR_APKSIGNER_PASSWORD"
MAX_APK_BYTES = 512 * 1024 * 1024
SOURCE_FILES = (
    "UBERHAR_VERSION", "tools/uberhar/validate_apk.py",
    "tools/uberhar/validate_manifest.py", "tools/uberhar/prepare_signing_key.py",
    "tools/uberhar/finalize_unsigned_apk.py", "tools/uberhar/release-certificate.sha256",
)


class FinalizationError(Exception):
    """CodexAstraUlt-2: Public failures describe gates, never private tool output."""


def require(condition, message):
    if not condition:
        raise FinalizationError(message)


def regular_file(path: Path, *, maximum=MAX_APK_BYTES) -> Path:
    # CodexAstraUlt-2: Refuse links/special files rather than following artifact paths.
    require(not path.is_symlink() and path.is_file(), "Required input is not a regular file.")
    require(0 < path.stat().st_size <= maximum, "Required input has an invalid size.")
    return path


def digest(path: Path) -> str:
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def read_json(path: Path):
    # CodexAstraUlt-2: Duplicate keys must not disguise the evidence inspected by an operator.
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError("duplicate key")
            result[key] = value
        return result
    try:
        document = json.loads(regular_file(path, maximum=16 * 1024 * 1024).read_text(),
                              object_pairs_hook=unique)
        require(isinstance(document, dict), "JSON evidence must be an object.")
        return document
    except (ValueError, UnicodeError):
        raise FinalizationError("Invalid JSON evidence.") from None


def verify_source(args):
    # CodexAstraUlt-2: A hydrated checkout has different local history. Bind the
    # actual validators/pin to the reviewed remote commit's complete Git tree.
    commit = read_json(args.commit_json)
    tree = read_json(args.source_tree_json)
    require(commit.get("sha") == args.expected_commit and
            commit.get("tree", {}).get("sha") == tree.get("sha") and
            tree.get("truncated") is False, "Source commit/tree evidence does not match.")
    entries = tree.get("tree")
    require(isinstance(entries, list) and all(isinstance(entry, dict) for entry in entries),
            "Source tree entries are missing or invalid.")
    indexed = {entry.get("path"): entry for entry in entries}
    require(len(indexed) == len(entries), "Source tree has duplicate paths.")
    hashes = {}
    for relative in SOURCE_FILES:
        path = args.certificate_pin if relative.endswith("release-certificate.sha256") else ROOT / relative
        data = regular_file(path, maximum=2 * 1024 * 1024).read_bytes()
        blob = hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()
        entry = indexed.get(relative, {})
        require(entry.get("sha") == blob and entry.get("type") == "blob" and
                entry.get("mode") in {"100644", "100755"},
                "Local release validator or certificate pin differs from the reviewed source.")
        hashes[relative] = {"git_blob": blob, "sha256": hashlib.sha256(data).hexdigest()}
    require((ROOT / "UBERHAR_VERSION").read_text().strip() == args.version,
            "Version differs from the reviewed source.")
    return hashes


def verify_actions(args):
    # CodexAstraUlt-2: Overall success does not prove signing, and a comparison
    # shader job cannot substitute for this exact main-branch shader gate.
    run, document = read_json(args.run_json), read_json(args.jobs_json)
    require(type(run.get("id")) is int and type(run.get("run_attempt")) is int and
            run.get("id") == args.run_id and run.get("run_attempt") == args.run_attempt and
            run.get("repository", {}).get("full_name") == REPOSITORY and
            run.get("head_sha") == args.expected_commit and run.get("head_branch") == BRANCH and
            run.get("event") == "workflow_dispatch" and run.get("status") == "completed" and
            run.get("conclusion") == "success", "Actions run identity or completion gate failed.")
    if "path" in run:
        require(run["path"].split("@", 1)[0] == ".github/workflows/uberhar-alpha.yml",
                "Unexpected Actions workflow.")
    jobs = document.get("jobs")
    require(isinstance(jobs, list) and all(isinstance(job, dict) for job in jobs) and
            type(document.get("total_count")) is int and
            document["total_count"] == len(jobs), "Actions jobs evidence is incomplete.")
    by_name = {job.get("name"): job for job in jobs}
    require(len(by_name) == len(jobs), "Actions jobs have duplicate names.")
    for job in jobs:
        require(type(job.get("run_id")) is int and type(job.get("run_attempt")) is int and
                job.get("run_id") == args.run_id and job.get("run_attempt") == args.run_attempt and
                job.get("head_sha") == args.expected_commit and job.get("status") == "completed" and
                job.get("conclusion") in {"success", "skipped"},
                "Actions job provenance or completion gate failed.")
    for name in ("android", "shaders / shaders"):
        require(by_name.get(name, {}).get("conclusion") == "success",
                "Required Android or shader job did not succeed.")
    require(by_name.get("publish", {}).get("conclusion") == "skipped",
            "Unsigned handoff publisher was not excluded.")
    return run, document


def payload(path: Path, *, unsigned=False):
    # CodexAstraUlt-2: Hash every uncompressed entry except exact JAR signature
    # metadata. Never exclude all META-INF or hide class/resource/native changes.
    def signature(name):
        upper = name.upper()
        return upper == "META-INF/MANIFEST.MF" or (
            upper.startswith("META-INF/") and upper.endswith((".SF", ".RSA", ".DSA", ".EC")))
    result = {}
    with zipfile.ZipFile(path) as source:
        names = source.namelist()
        require(len(names) == len(set(names)), "APK has duplicate ZIP entries.")
        require(len(names) <= 200000, "APK has too many entries.")
        total = 0
        for entry in source.infolist():
            name = entry.filename
            pure = PurePosixPath(name)
            require(not pure.is_absolute() and ".." not in pure.parts and "\\" not in name and
                    "\x00" not in name, "APK has an invalid entry path.")
            if signature(name):
                require(not unsigned, "Unsigned candidate contains JAR signing metadata.")
                continue
            total += entry.file_size
            require(total <= 1024 * 1024 * 1024, "APK payload exceeds the validation bound.")
            with source.open(entry) as data:
                result[name] = (entry.file_size, hashlib.file_digest(data, "sha256").hexdigest())
    if unsigned:
        # CodexAstraUlt-2: Signature-verifier failure alone could mean corruption;
        # inspect the APK v2/v3 footer at its actual central-directory boundary.
        with path.open("rb") as data:
            data.seek(0, 2)
            length = data.tell()
            tail_size = min(length, 65557)
            data.seek(length - tail_size)
            tail = data.read()
            end = len(tail)
            while True:
                end = tail.rfind(b"PK\x05\x06", 0, end)
                require(end >= 0, "APK lacks a valid ZIP end record.")
                if end + 22 <= len(tail) and end + 22 + struct.unpack_from("<H", tail, end + 20)[0] == len(tail):
                    break
            size, offset = struct.unpack_from("<II", tail, end + 12)
            require(offset + size == length - tail_size + end,
                    "APK has an unsupported ZIP directory layout.")
            if offset >= 16:
                data.seek(offset - 16)
                require(data.read(16) != b"APK Sig Block 42", "Unsigned candidate has an APK signing block.")
    return result


def finalize(args):
    require(re.fullmatch(r"[0-9a-f]{40}", args.expected_commit) is not None,
            "Expected a complete source commit SHA.")
    # CodexAstraUlt-2: Keep a maintenance revision bound to the source, handoff,
    # APK metadata and final asset names throughout the existing signing gates.
    require(re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+(?:-[a-z])?", args.version) is not None and
            args.run_id > 0 and args.run_attempt > 0, "Invalid release identity arguments.")
    require(not args.output_dir.exists() and not args.output_dir.is_symlink(),
            "Output directory already exists; prior results are never overwritten.")
    require(args.handoff_dir.is_dir() and not args.handoff_dir.is_symlink(),
            "Handoff directory is missing or linked.")
    for path in args.handoff_dir.rglob("*"):
        require(not path.is_symlink() and (path.is_dir() or stat.S_ISREG(path.stat().st_mode)),
                "Handoff contains a linked or special file.")
    source_hashes = verify_source(args)
    verify_actions(args)
    pin = prepare_signing_key.read_certificate_pin(args.certificate_pin)
    handoff = read_json(args.handoff_dir / "unsigned-handoff.json")
    expected_name = f"uberhar-{args.version}-unsigned-arm64.apk"
    expected = {"schema": 1, "status": "unsigned_pending_local_signing", "repository": REPOSITORY,
                "ref": "refs/heads/" + BRANCH, "event": "workflow_dispatch",
                "commit": args.expected_commit, "run_id": str(args.run_id),
                "run_attempt": str(args.run_attempt), "version": args.version, "apk": expected_name,
                "required_certificate_sha256": pin, "signature_verified": False,
                "certificate_pin_verified": False,
                "shader_validation": "verify_successful_shader_job_for_this_run"}
    for key, value in expected.items():
        require(handoff.get(key) == value and type(handoff.get(key)) is type(value),
                "Unsigned handoff identity or pending-signature contract failed.")
    unsigned_apk = regular_file(args.handoff_dir / expected_name)
    unsigned_hash = digest(unsigned_apk)
    require(handoff.get("unsigned_apk_sha256") == unsigned_hash,
            "Unsigned APK hash differs from the handoff.")
    require(regular_file(args.handoff_dir / "unsigned-apk-sha256.txt").read_text().strip() ==
            f"{unsigned_hash}  {expected_name}", "Unsigned checksum record differs.")
    require(regular_file(args.handoff_dir / "uberhar-commit.txt").read_text().strip() ==
            args.expected_commit, "Artifact source revision differs.")
    original_payload = payload(unsigned_apk, unsigned=True)
    password = os.environ.get(PASSWORD_ENV)
    require(bool(password), "Permanent signing password environment variable is missing.")
    key_bytes = regular_file(args.keystore, maximum=prepare_signing_key.MAX_KEYSTORE_BYTES).read_bytes()

    # CodexAstraUlt-2: Each public report is staged away from the private snapshot;
    # failures remove staging, and only a complete validated directory is installed.
    args.output_dir.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".uberhar-finalize-", dir=args.output_dir.parent) as temporary:
        work = Path(temporary)
        output = work / "release"
        output.mkdir(mode=0o700)
        prepared = work / "signing.keystore"
        prepare_signing_key.prepare_signing_key(
            prepared, args.certificate_pin, args.keytool,
            base64.b64encode(key_bytes).decode("ascii"), release=True, password=password)
        environment = os.environ.copy()
        for key in (PASSWORD_ENV, SIGNER_PASSWORD_ENV, "UBERHAR_RELEASE_KEYSTORE_B64",
                    "UBERHAR_SIGNING_KEYSTORE_B64", "UBERHAR_KEYTOOL_PASSWORD", "GH_DEBUG"):
            environment.pop(key, None)

        def run(command, gate, *, signing=False):
            child_environment = environment.copy()
            if signing:
                child_environment[SIGNER_PASSWORD_ENV] = password
            try:
                result = subprocess.run([str(x) for x in command], stdin=subprocess.DEVNULL,
                                        capture_output=True, env=child_environment, timeout=180)
            except (OSError, subprocess.TimeoutExpired):
                raise FinalizationError(gate + " could not complete.") from None
            require(result.returncode == 0, gate + " failed; private diagnostic streams suppressed.")
            return result.stdout

        signed_dir = work / "signed"
        signed_dir.mkdir()
        signed_apk = signed_dir / f"uberhar-{args.version}-arm64.apk"
        run([args.build_tools / "zipalign", "-c", "-P", "16", "-v", "4", unsigned_apk],
            "Unsigned APK alignment")
        run([args.build_tools / "apksigner", "sign", "--ks", prepared, "--ks-key-alias",
             "uberharrelease", "--ks-pass", "env:" + SIGNER_PASSWORD_ENV, "--key-pass",
             "env:" + SIGNER_PASSWORD_ENV, "--v4-signing-enabled", "false", "--out",
             signed_apk, unsigned_apk], "APK signing", signing=True)
        regular_file(signed_apk)
        require(payload(signed_apk) == original_payload, "Signing changed APK payload entries.")
        (output / "native-validation.txt").write_bytes(run(
            [sys.executable, ROOT / "tools/uberhar/validate_apk.py", signed_dir, output],
            "Native APK validation"))
        apk = output / signed_apk.name
        badging = run([args.build_tools / "aapt", "dump", "badging", apk], "Package metadata")
        package_text = badging.decode("utf-8")
        package_line = next((line for line in package_text.splitlines() if line.startswith("package: ")), "")
        require("name='org.uberhar.uberhar_emu'" in package_line and
                f"versionName='{args.version}'" in package_line and
                "application-label:'Uberhar Beta'" in package_text.splitlines() and
                not any(line.startswith("testOnly=") for line in package_text.splitlines()),
                "Package identity, version, label or installability gate failed.")
        (output / "package.txt").write_bytes(badging)
        (output / "AndroidManifest.xml").write_bytes(run(
            [args.apkanalyzer, "manifest", "print", apk], "Merged manifest extraction"))
        (output / "install-validation.txt").write_bytes(run(
            [sys.executable, ROOT / "tools/uberhar/validate_manifest.py",
             output / "AndroidManifest.xml", args.version, "--require-shell-profiling"],
            "Merged manifest validation"))
        (output / "alignment.txt").write_bytes(run(
            [args.build_tools / "zipalign", "-c", "-P", "16", "-v", "4", apk],
            "Signed APK alignment"))
        signature = run([args.build_tools / "apksigner", "verify", "--verbose", "--print-certs", apk],
                        "APK signature verification")
        fingerprints = re.findall(rb"(?m)^Signer #[0-9]+ certificate SHA-256 digest: ([0-9a-fA-F]{64})$", signature)
        require([value.decode().lower() for value in fingerprints] == [pin],
                "Final APK certificate does not match the one approved signer.")
        (output / "signature.txt").write_bytes(signature)

        # CodexAstraUlt-2: Keep exact-build symbols/source proof, never copy the
        # unsigned checksum, pending report, unsigned APK or unsigned validation ZIP.
        copied = ["uberhar-commit.txt", "submodules.txt", "UBERHAR.md", "android-mapping.txt",
                  "release-notes.md", f"uberhar-{args.version}-native-symbols.zip"]
        for name in copied:
            shutil.copyfile(regular_file(args.handoff_dir / name), output / name)
        with zipfile.ZipFile(output / copied[-1]) as symbols:
            require(bool(symbols.namelist()) and symbols.testzip() is None,
                    "Native symbols archive is invalid.")
        signed_hash = digest(apk)
        require((output / "apk-sha256.txt").read_text().strip() ==
                f"{signed_hash}  {apk.name}", "Final APK checksum differs from validated package.")
        proof = {"schema": 1, "status": "signed_and_verified", "repository": REPOSITORY,
                 "run_id": args.run_id, "run_attempt": args.run_attempt,
                 "commit": args.expected_commit, "version": args.version,
                 "unsigned_apk_sha256": unsigned_hash, "signed_apk_sha256": signed_hash,
                 "certificate_sha256": pin, "signature_verified": True,
                 "certificate_pin_verified": True, "apk_payload_unchanged": True,
                 "android_job_verified": True, "shader_job_verified": True,
                 "source_validators": source_hashes}
        (output / "finalization.json").write_text(json.dumps(proof, indent=2) + "\n")
        shutil.copyfile(args.run_json, output / "actions-run.json")
        shutil.copyfile(args.jobs_json, output / "actions-jobs.json")
        reports = ["package.txt", "AndroidManifest.xml", "install-validation.txt", "native-validation.txt",
                   "alignment.txt", "signature.txt", "uberhar-commit.txt", "submodules.txt", "UBERHAR.md",
                   "android-mapping.txt", "finalization.json", "actions-run.json", "actions-jobs.json"]
        with zipfile.ZipFile(output / f"uberhar-{args.version}-validation.zip", "w", zipfile.ZIP_DEFLATED) as archive:
            for name in reports:
                archive.write(output / name, name)
        require(digest(unsigned_apk) == unsigned_hash, "Input artifact changed during finalization.")
        require(not args.output_dir.exists() and not args.output_dir.is_symlink(),
                "Output destination appeared during finalization.")
        output.rename(args.output_dir)
    return proof


def main():
    # CodexAstraUlt-2: Private passwords are accepted only from the named environment input.
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("handoff-dir", "output-dir", "run-json", "jobs-json", "commit-json", "source-tree-json",
                 "build-tools", "apkanalyzer", "keystore"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--expected-commit", required=True)
    parser.add_argument("--run-id", type=int, required=True)
    parser.add_argument("--run-attempt", type=int, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--keytool", default="keytool")
    parser.add_argument("--certificate-pin", type=Path,
                        default=ROOT / "tools/uberhar/release-certificate.sha256")
    args = parser.parse_args()
    try:
        proof = finalize(args)
    except (FinalizationError, prepare_signing_key.SigningKeyError) as error:
        print("Local finalization failed: " + str(error), file=sys.stderr)
        return 1
    except (OSError, ValueError, KeyError, TypeError, zipfile.BadZipFile):
        print("Local finalization failed: invalid input or unavailable local file/tool.", file=sys.stderr)
        return 1
    print(json.dumps({"status": proof["status"], "commit": proof["commit"],
                      "signed_apk_sha256": proof["signed_apk_sha256"],
                      "certificate_sha256": proof["certificate_sha256"]}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
