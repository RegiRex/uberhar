#!/usr/bin/env python3
"""CodexAstraUlt-2: Exercise fail-closed signing recovery with disposable Java keys."""

import base64
import hashlib
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import prepare_signing_key as preflight


class SigningPreflightTest(unittest.TestCase):
    # CodexAstraUlt-2: Key generation belongs only to this disposable fixture.
    # Production preflight must recover the existing approved signing identity.
    @classmethod
    def setUpClass(cls):
        cls.keytool = shutil.which("keytool")
        if cls.keytool is None:
            raise RuntimeError("Java keytool is required for signing preflight regressions")
        cls.fixture_directory = tempfile.TemporaryDirectory(prefix="uberhar-signing-test-")
        cls.addClassCleanup(cls.fixture_directory.cleanup)
        cls.fixtures = Path(cls.fixture_directory.name)
        cls.script = Path(preflight.__file__).resolve()
        cls.approved = cls.make_key("approved", "JKS")
        cls.unapproved = cls.make_key("unapproved", "JKS")
        cls.pkcs12 = cls.make_key("approved-pkcs12", "PKCS12")
        # CodexAstraUlt-2: A distinct release alias/password proves the new path
        # does not accidentally reuse Android's historical debug credentials.
        cls.release_password = "disposable-release-fixture-password"
        cls.release_key = cls.make_key("release", "PKCS12", alias="uberharrelease",
                                        password=cls.release_password)
        cls.release_certificate = cls.run_keytool(
            "-exportcert", "-keystore", str(cls.release_key), "-storepass",
            cls.release_password, "-alias", "uberharrelease")
        cls.release_digest = hashlib.sha256(cls.release_certificate).hexdigest()
        cls.encoded_release = base64.b64encode(cls.release_key.read_bytes()).decode("ascii")
        cls.certificate = cls.run_keytool("-exportcert", "-keystore", str(cls.approved),
                                         "-storepass", "android", "-alias", "androiddebugkey")
        cls.digest = hashlib.sha256(cls.certificate).hexdigest()
        cls.encoded_approved = base64.b64encode(cls.approved.read_bytes()).decode("ascii")

        cls.wrong_store_password = cls.fixtures / "wrong-store-password.jks"
        shutil.copyfile(cls.approved, cls.wrong_store_password)
        cls.run_keytool("-storepasswd", "-keystore", str(cls.wrong_store_password),
                        "-storepass", "android", "-new", "different")
        cls.wrong_key_password = cls.fixtures / "wrong-key-password.jks"
        shutil.copyfile(cls.approved, cls.wrong_key_password)
        cls.run_keytool("-keypasswd", "-keystore", str(cls.wrong_key_password),
                        "-storepass", "android", "-alias", "androiddebugkey",
                        "-keypass", "android", "-new", "different")
        cls.wrong_alias = cls.fixtures / "wrong-alias.jks"
        shutil.copyfile(cls.approved, cls.wrong_alias)
        cls.run_keytool("-changealias", "-keystore", str(cls.wrong_alias),
                        "-storepass", "android", "-alias", "androiddebugkey",
                        "-keypass", "android", "-destalias", "different")
        cls.certificate_only = cls.fixtures / "certificate-only.jks"
        certificate_path = cls.fixtures / "approved.der"
        certificate_path.write_bytes(cls.certificate)
        cls.run_keytool("-importcert", "-noprompt", "-storetype", "JKS", "-keystore",
                        str(cls.certificate_only), "-storepass", "android",
                        "-alias", "androiddebugkey", "-file", str(certificate_path))

        # CodexAstraUlt-2: JKS permits attaching a pinned certificate to a
        # different private key. Real Java constructs that otherwise hidden case.
        cls.mismatched_key = cls.fixtures / "mismatched-private-key.jks"
        fixture_source = cls.fixtures / "MismatchedKey.java"
        fixture_source.write_text("""
import java.io.*;
import java.security.*;
class MismatchedKey {
    public static void main(String[] args) throws Exception {
        char[] password = "android".toCharArray();
        KeyStore approved = KeyStore.getInstance("JKS");
        KeyStore unrelated = KeyStore.getInstance("JKS");
        try (InputStream input = new FileInputStream(args[0])) { approved.load(input, password); }
        try (InputStream input = new FileInputStream(args[1])) { unrelated.load(input, password); }
        KeyStore mismatched = KeyStore.getInstance("JKS");
        mismatched.load(null, password);
        mismatched.setKeyEntry("androiddebugkey", unrelated.getKey("androiddebugkey", password),
            password, approved.getCertificateChain("androiddebugkey"));
        try (OutputStream output = new FileOutputStream(args[2])) {
            mismatched.store(output, password);
        }
    }
}
""", encoding="ascii")
        java = Path(cls.keytool).resolve().with_name("java")
        result = subprocess.run(
            [str(java), str(fixture_source), str(cls.approved), str(cls.unapproved),
             str(cls.mismatched_key)], stdin=subprocess.DEVNULL, capture_output=True,
            timeout=30, check=False)
        if result.returncode != 0:
            raise RuntimeError("Synthetic mismatched signing fixture creation failed")

    @classmethod
    def run_keytool(cls, *arguments):
        result = subprocess.run([cls.keytool, *arguments], stdin=subprocess.DEVNULL,
                                capture_output=True, timeout=30, check=False)
        if result.returncode != 0:
            raise RuntimeError("Synthetic signing fixture keytool command failed")
        return result.stdout

    @classmethod
    def make_key(cls, name, store_type, alias="androiddebugkey", password="android"):
        path = cls.fixtures / (name + ".keystore")
        cls.run_keytool("-genkeypair", "-noprompt", "-storetype", store_type,
                        "-keystore", str(path), "-storepass", password, "-keypass",
                        password, "-alias", alias, "-keyalg", "RSA",
                        "-keysize", "2048", "-validity", "1", "-dname", "CN=" + name)
        return path

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix="uberhar-signing-case-")
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.keystore = self.root / "android" / "debug.keystore"
        self.pin = self.root / "certificate.sha256"
        self.pin.write_text(self.digest + "\n", encoding="ascii")

    # CodexAstraUlt-2: Exercise the exact workflow CLI and inspect all public
    # output and filesystem effects, including absence of replacement keys.
    def invoke(self, secret=None, keytool=None, *, release=False, password=None,
               legacy_secret=None):
        environment = os.environ.copy()
        for name in (preflight.SECRET_NAME, preflight.RELEASE_SECRET_NAME,
                     preflight.RELEASE_PASSWORD_NAME, preflight.KEYTOOL_PASSWORD_NAME):
            environment.pop(name, None)
        if secret is not None:
            environment[preflight.RELEASE_SECRET_NAME if release else preflight.SECRET_NAME] = secret
        if password is not None:
            environment[preflight.RELEASE_PASSWORD_NAME] = password
        if legacy_secret is not None:
            environment[preflight.SECRET_NAME] = legacy_secret
        release_args = ["--release"] if release else []
        result = subprocess.run(
            [sys.executable, str(self.script), "--keystore", str(self.keystore),
             "--certificate-pin", str(self.pin), "--keytool", keytool or self.keytool,
             *release_args],
            env=environment, capture_output=True, text=True, timeout=40, check=False)
        output = result.stdout + result.stderr
        self.assertNotIn(self.encoded_approved, output)
        self.assertNotIn(self.encoded_release, output)
        self.assertNotIn(self.release_password, output)
        self.assertNotIn("BEGIN NEW CERTIFICATE REQUEST", output)
        self.assertNotIn("Traceback", output)
        self.assertEqual(list(self.root.rglob(".uberhar-signing-*")), [])
        return result

    def install_cache(self, contents):
        self.keystore.parent.mkdir(parents=True, exist_ok=True)
        self.keystore.write_bytes(contents)
        return self.keystore.stat().st_ino

    def assert_failure_without_key(self, result):
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, "")
        self.assertFalse(self.keystore.exists())
        self.assertEqual([path for path in self.root.rglob("*") if path.is_file()], [self.pin])

    def test_missing_secret_and_cache_fails_without_generating_key(self):
        result = self.invoke()
        self.assert_failure_without_key(result)
        self.assertIn(preflight.SECRET_NAME, result.stderr)
        self.assertIn("No replacement key was generated", result.stderr)

    def test_empty_github_secret_is_absent(self):
        self.assert_failure_without_key(self.invoke(""))

    def test_secret_restores_exact_approved_key_with_private_permissions(self):
        result = self.invoke(self.encoded_approved)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("repository secret", result.stdout)
        self.assertEqual(self.keystore.read_bytes(), self.approved.read_bytes())
        self.assertEqual(stat.S_IMODE(self.keystore.stat().st_mode), 0o600)
        self.assertEqual(stat.S_IMODE(self.keystore.parent.stat().st_mode), 0o700)

    def test_cache_is_accepted_and_permissions_are_restricted(self):
        self.install_cache(self.approved.read_bytes())
        self.keystore.chmod(0o644)
        result = self.invoke("")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("existing cache", result.stdout)
        self.assertEqual(self.keystore.read_bytes(), self.approved.read_bytes())
        self.assertEqual(stat.S_IMODE(self.keystore.stat().st_mode), 0o600)

    def test_valid_pkcs12_private_key_is_accepted(self):
        certificate = self.run_keytool("-exportcert", "-keystore", str(self.pkcs12),
                                       "-storepass", "android", "-alias", "androiddebugkey")
        self.pin.write_text(hashlib.sha256(certificate).hexdigest(), encoding="ascii")
        result = self.invoke(base64.b64encode(self.pkcs12.read_bytes()).decode("ascii"))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.keystore.read_bytes(), self.pkcs12.read_bytes())

    # CodexAstraUlt-2: Permanent signing requires both durable inputs and its
    # own pinned identity even when the legacy cache/secret could otherwise work.
    def test_release_secret_restores_distinct_alias_and_password(self):
        self.pin.write_text(self.release_digest, encoding="ascii")
        result = self.invoke(self.encoded_release, release=True, password=self.release_password,
                             legacy_secret=self.encoded_approved)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("permanent release", result.stdout)
        self.assertEqual(self.keystore.read_bytes(), self.release_key.read_bytes())
        self.assertEqual(stat.S_IMODE(self.keystore.stat().st_mode), 0o600)

    def test_release_requires_both_secrets_without_cache_or_legacy_fallback(self):
        self.pin.write_text(self.release_digest, encoding="ascii")
        for secret, password in [(None, self.release_password), ("", self.release_password),
                                 (self.encoded_release, None), (self.encoded_release, ""),
                                 (None, None)]:
            with self.subTest(has_secret=bool(secret), has_password=bool(password)):
                inode = self.install_cache(self.release_key.read_bytes())
                result = self.invoke(secret, release=True, password=password,
                                     legacy_secret=self.encoded_approved)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Permanent signing requires both", result.stderr)
                self.assertEqual(self.keystore.read_bytes(), self.release_key.read_bytes())
                self.assertEqual(self.keystore.stat().st_ino, inode)

    def test_release_wrong_password_does_not_replace_or_fall_back(self):
        self.pin.write_text(self.release_digest, encoding="ascii")
        inode = self.install_cache(self.release_key.read_bytes())
        result = self.invoke(self.encoded_release, release=True, password="wrong-password",
                             legacy_secret=self.encoded_approved)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("unreadable", result.stderr)
        self.assertEqual(self.keystore.read_bytes(), self.release_key.read_bytes())
        self.assertEqual(self.keystore.stat().st_ino, inode)

    def test_release_refuses_legacy_alias_even_with_its_certificate_pin(self):
        result = self.invoke(self.encoded_approved, release=True, password="android")
        self.assert_failure_without_key(result)
        self.assertIn("uberharrelease", result.stderr)

    def test_release_malformed_secret_never_falls_back_to_matching_cache(self):
        self.pin.write_text(self.release_digest, encoding="ascii")
        inode = self.install_cache(self.release_key.read_bytes())
        result = self.invoke("malformed!", release=True, password=self.release_password)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(preflight.RELEASE_SECRET_NAME, result.stderr)
        self.assertEqual(self.keystore.stat().st_ino, inode)
        self.assertEqual(self.keystore.read_bytes(), self.release_key.read_bytes())

    def test_approved_secret_replaces_unapproved_cache(self):
        self.install_cache(self.unapproved.read_bytes())
        result = self.invoke(self.encoded_approved)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.keystore.read_bytes(), self.approved.read_bytes())

    def test_malformed_secrets_fail_without_creating_keys(self):
        for secret in ["not base64!", "AA=A", "a", "é", self.encoded_approved + "\n",
                       " " + self.encoded_approved, self.encoded_approved + "===="]:
            with self.subTest(kind=secret[:12]):
                result = self.invoke(secret)
                self.assert_failure_without_key(result)
                self.assertIn("canonical single-line base64", result.stderr)

    def test_size_bounds_fail_before_keytool_or_file_creation(self):
        for size in [1, preflight.MIN_KEYSTORE_BYTES - 1,
                     preflight.MAX_KEYSTORE_BYTES + 1, preflight.MAX_KEYSTORE_BYTES + 4]:
            with self.subTest(size=size):
                secret = base64.b64encode(b"X" * size).decode("ascii")
                self.assert_failure_without_key(self.invoke(secret, keytool="/missing/keytool"))

    def test_noncanonical_padding_bits_are_rejected(self):
        canonical = base64.b64encode(b"X" * 32).decode("ascii")
        alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
        index = alphabet.index(canonical[-2])
        noncanonical = canonical[:-2] + alphabet[index + 1] + "="
        self.assertEqual(base64.b64decode(noncanonical), base64.b64decode(canonical))
        result = self.invoke(noncanonical)
        self.assert_failure_without_key(result)
        self.assertIn("canonical single-line base64", result.stderr)

    def test_malformed_secret_does_not_fall_back_or_overwrite_valid_cache(self):
        inode = self.install_cache(self.approved.read_bytes())
        result = self.invoke("definitely-not-a-valid-secret")
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(self.keystore.read_bytes(), self.approved.read_bytes())
        self.assertEqual(self.keystore.stat().st_ino, inode)

    def test_wrong_certificate_secret_preserves_valid_cache(self):
        inode = self.install_cache(self.approved.read_bytes())
        result = self.invoke(base64.b64encode(self.unapproved.read_bytes()).decode("ascii"))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("does not match", result.stderr)
        self.assertEqual(self.keystore.read_bytes(), self.approved.read_bytes())
        self.assertEqual(self.keystore.stat().st_ino, inode)

    def test_missing_or_wrong_private_key_and_alias_fail_closed(self):
        for fixture in [self.wrong_store_password, self.wrong_key_password,
                        self.certificate_only, self.wrong_alias]:
            with self.subTest(fixture=fixture.name):
                result = self.invoke(base64.b64encode(fixture.read_bytes()).decode("ascii"))
                self.assert_failure_without_key(result)

    def test_certificate_only_store_cannot_replace_valid_cache(self):
        inode = self.install_cache(self.approved.read_bytes())
        secret = base64.b64encode(self.certificate_only.read_bytes()).decode("ascii")
        result = self.invoke(secret)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("usable androiddebugkey private key", result.stderr)
        self.assertEqual(self.keystore.read_bytes(), self.approved.read_bytes())
        self.assertEqual(self.keystore.stat().st_ino, inode)

    def test_pinned_certificate_with_different_private_key_fails_csr_verification(self):
        exported = self.run_keytool("-exportcert", "-keystore", str(self.mismatched_key),
                                    "-storepass", "android", "-alias", "androiddebugkey")
        self.assertEqual(hashlib.sha256(exported).hexdigest(), self.digest)
        inode = self.install_cache(self.approved.read_bytes())
        result = self.invoke(base64.b64encode(self.mismatched_key.read_bytes()).decode("ascii"))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("private key does not match", result.stderr)
        self.assertEqual(self.keystore.read_bytes(), self.approved.read_bytes())
        self.assertEqual(self.keystore.stat().st_ino, inode)

        self.install_cache(self.mismatched_key.read_bytes())
        result = self.invoke()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("private key does not match", result.stderr)
        self.assertEqual(self.keystore.read_bytes(), self.mismatched_key.read_bytes())

    def test_arbitrary_decoded_bytes_are_not_a_keystore(self):
        result = self.invoke(base64.b64encode(b"Not a Java keystore!" * 20).decode("ascii"))
        self.assert_failure_without_key(result)
        self.assertIn("unreadable", result.stderr)

    def test_unapproved_and_corrupt_caches_are_not_replaced(self):
        for contents in [self.unapproved.read_bytes(), b"bad cache" * 30, b"", b"X" * 65537]:
            with self.subTest(size=len(contents)):
                inode = self.install_cache(contents)
                result = self.invoke()
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(self.keystore.read_bytes(), contents)
                self.assertEqual(self.keystore.stat().st_ino, inode)

    def test_pin_checks_every_digest_character(self):
        replacement = "0" if self.digest[-1] != "0" else "1"
        self.pin.write_text(self.digest[:-1] + replacement, encoding="ascii")
        result = self.invoke(self.encoded_approved)
        self.assert_failure_without_key(result)
        self.assertIn("does not match", result.stderr)

    def test_missing_and_malformed_pins_fail_before_restore(self):
        self.pin.unlink()
        result = self.invoke(self.encoded_approved)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.keystore.exists())
        for contents in ["", "g" * 64, self.digest + "\n" + self.digest, "a" * 500]:
            with self.subTest(size=len(contents)):
                self.pin.write_text(contents, encoding="ascii")
                self.assert_failure_without_key(self.invoke(self.encoded_approved))

    def test_missing_keytool_cleans_temporary_key(self):
        self.assert_failure_without_key(self.invoke(self.encoded_approved, "/missing/keytool"))

    def test_symlink_destination_cannot_change_another_file(self):
        target = self.root / "retained.keystore"
        target.write_bytes(self.approved.read_bytes())
        self.keystore.parent.mkdir()
        self.keystore.symlink_to(target)
        result = self.invoke(self.encoded_approved)
        self.assertNotEqual(result.returncode, 0)
        self.assertTrue(self.keystore.is_symlink())
        self.assertEqual(target.read_bytes(), self.approved.read_bytes())

    # CodexAstraUlt-2: Inspect the private snapshot while real Java validation
    # executes, then inject an installation failure to prove rollback/cleanup.
    def test_temporary_key_is_private_before_real_validation(self):
        original = preflight.keytool_output
        seen_operations = []

        def inspect_snapshot(keytool, candidate, operation, certificate_request=b"", **identity):
            self.assertEqual(stat.S_IMODE(candidate.stat().st_mode), 0o600)
            self.assertFalse(self.keystore.exists())
            seen_operations.append(operation)
            return original(keytool, candidate, operation, certificate_request, **identity)

        with mock.patch.object(preflight, "keytool_output", side_effect=inspect_snapshot):
            preflight.prepare_signing_key(self.keystore, self.pin, self.keytool,
                                          self.encoded_approved)
        self.assertEqual(seen_operations, ["-exportcert", "-certreq", "-printcertreq"])
        self.assertEqual(list(self.root.rglob(".uberhar-signing-*")), [])

    def test_atomic_replace_failure_preserves_previous_key_and_cleans_snapshot(self):
        inode = self.install_cache(self.approved.read_bytes())
        with mock.patch.object(preflight.os, "replace", side_effect=OSError("denied")):
            with self.assertRaises(preflight.SigningKeyError):
                preflight.prepare_signing_key(self.keystore, self.pin, self.keytool,
                                              self.encoded_approved)
        self.assertEqual(self.keystore.read_bytes(), self.approved.read_bytes())
        self.assertEqual(self.keystore.stat().st_ino, inode)
        self.assertEqual(list(self.root.rglob(".uberhar-signing-*")), [])

    def test_keytool_error_diagnostics_and_environment_cannot_disclose_secret(self):
        executable = self.root / "failing-keytool"
        environment_record = self.root / "child-secret-presence.txt"
        executable.write_text(
            "#!/usr/bin/env python3\nimport os, sys\nfrom pathlib import Path\n"
            f"Path({str(environment_record)!r}).write_text("
            f"str({preflight.SECRET_NAME!r} in os.environ))\n"
            "print('PRIVATE-OUTPUT-MARKER', file=sys.stderr)\nsys.exit(1)\n",
            encoding="ascii")
        executable.chmod(0o700)
        result = self.invoke(self.encoded_approved, str(executable))
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(environment_record.read_text(), "False")
        self.assertNotIn("PRIVATE-OUTPUT-MARKER", result.stderr + result.stdout)
        self.assertFalse(self.keystore.exists())

    # CodexAstraUlt-2: Inspect real Java calls, including the CSR verifier, so
    # only key-access operations receive the password and no argv contains it.
    def test_release_password_is_scoped_to_key_access_environment_only(self):
        self.pin.write_text(self.release_digest, encoding="ascii")
        original_run = subprocess.run
        seen_operations = []

        def inspect_run(command, **arguments):
            operation = command[1]
            seen_operations.append(operation)
            self.assertNotIn(self.release_password, command)
            child_environment = arguments["env"]
            for name in (preflight.SECRET_NAME, preflight.RELEASE_SECRET_NAME,
                         preflight.RELEASE_PASSWORD_NAME):
                self.assertNotIn(name, child_environment)
            if operation == "-printcertreq":
                self.assertNotIn(preflight.KEYTOOL_PASSWORD_NAME, child_environment)
            else:
                self.assertEqual(child_environment[preflight.KEYTOOL_PASSWORD_NAME],
                                 self.release_password)
                self.assertIn("-storepass:env", command)
            if operation == "-certreq":
                self.assertIn("-keypass:env", command)
            return original_run(command, **arguments)

        with mock.patch.dict(os.environ, {
            preflight.SECRET_NAME: self.encoded_approved,
            preflight.RELEASE_SECRET_NAME: self.encoded_release,
            preflight.RELEASE_PASSWORD_NAME: self.release_password,
        }), mock.patch.object(preflight.subprocess, "run", side_effect=inspect_run):
            preflight.prepare_signing_key(self.keystore, self.pin, self.keytool,
                                          self.encoded_release, release=True,
                                          password=self.release_password)
        self.assertEqual(seen_operations, ["-exportcert", "-certreq", "-printcertreq"])


if __name__ == "__main__":
    unittest.main()
