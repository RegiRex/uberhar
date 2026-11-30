#!/usr/bin/env python3
"""CodexAstraUlt-2: Restore the pinned release or historical development identity."""

import argparse
import base64
import binascii
import hashlib
import hmac
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import tempfile


# CodexAstraUlt-2: Bound untrusted secret/cache input before invoking Java; this
# accepts ordinary JKS and PKCS12 development keystores without accepting blobs.
SECRET_NAME = "UBERHAR_SIGNING_KEYSTORE_B64"
# CodexAstraUlt-2: Permanent releases have separate durable inputs; never apply
# their key or password to historical comparison builds that retain the old pin.
RELEASE_SECRET_NAME = "UBERHAR_RELEASE_KEYSTORE_B64"
RELEASE_PASSWORD_NAME = "UBERHAR_RELEASE_KEYSTORE_PASSWORD"
KEYTOOL_PASSWORD_NAME = "UBERHAR_KEYTOOL_PASSWORD"
MIN_KEYSTORE_BYTES = 32
MAX_KEYSTORE_BYTES = 64 * 1024
MAX_BASE64_CHARS = 4 * ((MAX_KEYSTORE_BYTES + 2) // 3)


class SigningKeyError(Exception):
    """CodexAstraUlt-2: Deliberately public errors never include keytool output."""


def read_certificate_pin(path: Path) -> str:
    # CodexAstraUlt-2: Require exactly one SHA-256 certificate digest, retaining
    # the existing checked-in identity as the only authority for acceptance.
    try:
        with path.open("rb") as source:
            contents = source.read(130)
        pin = contents.decode("ascii").strip()
    except (OSError, UnicodeError):
        raise SigningKeyError("Cannot read the approved certificate pin.") from None
    if len(contents) > 129 or re.fullmatch(r"[0-9a-fA-F]{64}", pin) is None:
        raise SigningKeyError("The approved certificate pin must be one SHA-256 digest.")
    return pin.lower()


def decode_secret(secret: str, secret_name: str = SECRET_NAME) -> bytes:
    # CodexAstraUlt-2: A supplied secret is authoritative. Reject whitespace,
    # noncanonical padding and oversized input instead of falling back to cache.
    if len(secret) > MAX_BASE64_CHARS:
        raise SigningKeyError(f"{secret_name} exceeds the signing-key size limit.")
    try:
        encoded = secret.encode("ascii")
        candidate = base64.b64decode(encoded, validate=True)
    except (ValueError, UnicodeError, binascii.Error):
        raise SigningKeyError(f"{secret_name} must be canonical single-line base64.") from None
    if base64.b64encode(candidate) != encoded:
        raise SigningKeyError(f"{secret_name} must be canonical single-line base64.")
    if not MIN_KEYSTORE_BYTES <= len(candidate) <= MAX_KEYSTORE_BYTES:
        raise SigningKeyError(f"{secret_name} is outside the signing-key size limits.")
    return candidate


def keytool_output(keytool: str, candidate: Path, operation: str,
                   certificate_request: bytes = b"", *,
                   alias: str = "androiddebugkey", password: str = "android") -> bytes:
    # CodexAstraUlt-2: Capture both streams and prevent prompts or child access to
    # the encoded secret. Only fixed, public diagnostics may reach workflow logs.
    environment = os.environ.copy()
    for name in (SECRET_NAME, RELEASE_SECRET_NAME, RELEASE_PASSWORD_NAME,
                 KEYTOOL_PASSWORD_NAME):
        environment.pop(name, None)
    command = [keytool, operation]
    # CodexAstraUlt-2: Password values stay out of process arguments. Only the
    # key-access operations receive the selected password in their environment.
    if operation != "-printcertreq":
        environment[KEYTOOL_PASSWORD_NAME] = password
        command += ["-keystore", str(candidate), "-storepass:env", KEYTOOL_PASSWORD_NAME,
                    "-alias", alias]
    if operation == "-certreq":
        command += ["-keypass:env", KEYTOOL_PASSWORD_NAME]
    try:
        result = subprocess.run(command, input=certificate_request, capture_output=True,
                                env=environment, timeout=30, check=False)
    except (OSError, subprocess.TimeoutExpired):
        raise SigningKeyError("Java keytool could not validate the signing keystore.") from None
    if result.returncode != 0 or not result.stdout:
        if operation == "-printcertreq":
            raise SigningKeyError("Signing private key does not match the approved certificate.")
        if operation == "-certreq":
            raise SigningKeyError(
                f"Signing keystore must contain a usable {alias} private key "
                "with the configured key password.")
        raise SigningKeyError(
            f"Signing keystore is unreadable or lacks {alias} with the configured store password.")
    return result.stdout


def prepare_signing_key(keystore: Path, certificate_pin: Path, keytool: str,
                        secret: str | None = None, *, release: bool = False,
                        password: str | None = None) -> str:
    # CodexAstraUlt-2: Never manufacture a new identity after a cache miss. An
    # undefined GitHub secret arrives as an empty string and permits cache use.
    # CodexAstraUlt-2: Main releases require durable secret provisioning even if
    # a runner happens to contain a matching old key. Cache is legacy-only.
    secret_name = RELEASE_SECRET_NAME if release else SECRET_NAME
    alias = "uberharrelease" if release else "androiddebugkey"
    if release:
        if not secret or not password:
            raise SigningKeyError(
                f"Permanent signing requires both {RELEASE_SECRET_NAME} and "
                f"{RELEASE_PASSWORD_NAME}. No cache fallback or key generation is allowed.")
    else:
        password = "android"
    expected_digest = read_certificate_pin(certificate_pin)
    if keystore.is_symlink() or (keystore.exists() and not keystore.is_file()):
        raise SigningKeyError("Signing keystore destination must be a regular file.")
    if secret:
        candidate_bytes = decode_secret(secret, secret_name)
        source_name = "repository secret"
    else:
        if not keystore.exists():
            raise SigningKeyError(
                "Approved signing key is missing. Recover the approved keystore into the "
                f"repository Actions secret {SECRET_NAME}, or restore the approved signing-key "
                "cache. No replacement key was generated.")
        try:
            with keystore.open("rb") as source:
                candidate_bytes = source.read(MAX_KEYSTORE_BYTES + 1)
        except OSError:
            raise SigningKeyError("Cannot read the cached signing keystore.") from None
        if not MIN_KEYSTORE_BYTES <= len(candidate_bytes) <= MAX_KEYSTORE_BYTES:
            raise SigningKeyError("Cached signing keystore is outside the signing-key size limits.")
        source_name = "existing cache"

    # CodexAstraUlt-2: Validate a private snapshot before atomic replacement. A
    # failed secret/cache check leaves the existing destination bytes untouched;
    # temporary keystores are removed on success and Python exception paths.
    temporary_path = None
    try:
        keystore.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(prefix=".uberhar-signing-", suffix=".keystore",
                                         dir=keystore.parent, delete=False) as temporary:
            temporary_path = Path(temporary.name)
            os.fchmod(temporary.fileno(), stat.S_IRUSR | stat.S_IWUSR)
            temporary.write(candidate_bytes)
            temporary.flush()
            os.fsync(temporary.fileno())
        certificate = keytool_output(keytool, temporary_path, "-exportcert",
                                     alias=alias, password=password)
        actual_digest = hashlib.sha256(certificate).hexdigest()
        if not hmac.compare_digest(actual_digest, expected_digest):
            raise SigningKeyError(
                "Signing certificate does not match the approved certificate pin. "
                "Supply the key matching the selected pinned identity.")
        # CodexAstraUlt-2: Certificate-only stores pass export. A generated CSR
        # proves private-key access; parsing it verifies its signature against
        # the certificate's public key and rejects mismatched JKS key entries.
        certificate_request = keytool_output(keytool, temporary_path, "-certreq",
                                             alias=alias, password=password)
        keytool_output(keytool, temporary_path, "-printcertreq", certificate_request,
                       alias=alias, password=password)
        os.replace(temporary_path, keystore)
        temporary_path = None
    except OSError:
        raise SigningKeyError("Cannot securely prepare the approved signing keystore.") from None
    finally:
        if temporary_path is not None:
            temporary_path.unlink(missing_ok=True)
    return source_name


def main() -> int:
    # CodexAstraUlt-2: Keep the workflow interface small and never accept secret
    # material on the command line, where shell tracing would disclose it.
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--keystore", required=True, type=Path)
    parser.add_argument("--certificate-pin", required=True, type=Path)
    parser.add_argument("--keytool", required=True)
    # CodexAstraUlt-2: This explicit identity selection never infers a release
    # from available secret values or falls back to development credentials.
    parser.add_argument("--release", action="store_true",
                        help="Require the permanent release key and password secrets")
    arguments = parser.parse_args()
    try:
        secret_name = RELEASE_SECRET_NAME if arguments.release else SECRET_NAME
        source_name = prepare_signing_key(
            arguments.keystore, arguments.certificate_pin, arguments.keytool,
            os.environ.get(secret_name), release=arguments.release,
            password=os.environ.get(RELEASE_PASSWORD_NAME) if arguments.release else None)
    except SigningKeyError as error:
        print(f"Signing preflight failed: {error}", file=sys.stderr)
        return 1
    identity = "permanent release" if arguments.release else "historical development"
    print(f"Validated approved {identity} signing key from {source_name}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
