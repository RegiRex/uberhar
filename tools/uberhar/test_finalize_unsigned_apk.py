#!/usr/bin/env python3
"""CodexAstraUlt-2: Exercise local finalization gates with disposable keys and tools.

The actual finalizer, keystore verification, native-package validator and manifest
validator run. Android tool execution is modeled; no fixture is an installable APK.
No network, production signing key or release publication is used.
"""

import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import warnings
import zipfile


ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / 'tools/uberhar/finalize_unsigned_apk.py'
VERSION = (ROOT / 'UBERHAR_VERSION').read_text().strip()
COMMIT = 'a' * 40
PASSWORD = 'synthetic-finalizer-password-never-print'


# CodexAstraUlt-2: Preserve complete validator requirements so failures in the
# real manifest gate remain meaningful instead of replacing the gate itself.
MANIFEST = '''<manifest xmlns:android="http://schemas.android.com/apk/res/android"
 package="org.uberhar.uberhar_emu" android:versionName="VERSION" android:versionCode="123">
 <uses-sdk android:minSdkVersion="29" android:targetSdkVersion="37"/>
 <uses-permission android:name="android.permission.INTERNET"/>
 <application android:name="org.citra.citra_emu.CitraApplication"
  android:debuggable="false" android:testOnly="false" android:extractNativeLibs="true">
  <profileable android:shell="true"/>
  <activity android:name="org.citra.citra_emu.ui.main.MainActivity" android:exported="true"/>
  <provider android:name="org.citra.citra_emu.utils.LogFileProvider"
   android:authorities="org.uberhar.uberhar_emu.logexports" android:exported="false"
   android:grantUriPermissions="true">
   <meta-data android:name="android.support.FILE_PROVIDER_PATHS" android:resource="@xml/log_export_paths"/>
  </provider>
 </application>
</manifest>'''.replace('VERSION', VERSION)


# CodexAstraUlt-2: External tools record only arguments, never secret values.
# Actual ZIP bytes and the genuine package/manifest Python validators are used.
PLATFORM = r'''#!/usr/bin/env python3
import json, os, shutil, sys, zipfile
from pathlib import Path
tool = Path(sys.argv[0]).name
args = sys.argv[1:]
mode = os.environ.get('FINALIZER_FIXTURE_MODE', '')
with Path(os.environ['FINALIZER_FIXTURE_CALLS']).open('a') as out:
    out.write(json.dumps({'tool': tool, 'args': args}) + '\n')
if tool == 'readelf':
    print(' 0x0000000000000001 (NEEDED) Shared library: [libc.so]')
elif tool == 'zipalign':
    if mode == 'alignment_failure':
        sys.exit(1)
    if '-c' not in args:
        shutil.copyfile(args[-2], args[-1])
    print('Verification successful')
elif tool == 'aapt':
    package = 'wrong.package' if mode == 'wrong_package' else 'org.uberhar.uberhar_emu'
    print("package: name='" + package + "' versionCode='123' versionName='" + os.environ['FINALIZER_FIXTURE_VERSION'] + "'")
    print("application-label:'Uberhar Beta'")
    if mode == 'test_only':
        print("testOnly='true'")
elif tool == 'apkanalyzer':
    text = Path(os.environ['FINALIZER_FIXTURE_MANIFEST']).read_text()
    if mode == 'bad_manifest':
        text = text.replace('android:debuggable="false"', 'android:debuggable="true"')
    print(text)
elif tool == 'apksigner':
    if args[0] == 'sign':
        if mode == 'sign_failure':
            sys.exit(1)
        assert args[args.index('--ks-key-alias') + 1] == 'uberharrelease'
        for flag in ['--ks-pass', '--key-pass']:
            selector = args[args.index(flag) + 1]
            assert selector.startswith('env:')
            assert os.environ.get(selector[4:]) == os.environ['FINALIZER_FIXTURE_EXPECT_PASSWORD']
        source = Path(args[-1])
        target = Path(args[args.index('--out') + 1])
        with zipfile.ZipFile(source) as unsigned:
            entries = [(info, unsigned.read(info.filename)) for info in unsigned.infolist()]
        with zipfile.ZipFile(target, 'w') as signed:
            for info, data in entries:
                if mode == 'payload_change' and info.filename == 'classes.dex':
                    data = b'altered classes after the CI gates'
                signed.writestr(info, data)
            signed.writestr('META-INF/CERT.SF', b'synthetic fixture signature marker')
    elif args[0] == 'verify':
        with zipfile.ZipFile(args[-1]) as apk:
            signed = 'META-INF/CERT.SF' in apk.namelist()
        if not signed or mode == 'verify_failure':
            sys.exit(1)
        digest = '0' * 64 if mode == 'wrong_signature' else os.environ['FINALIZER_FIXTURE_PIN']
        print('Verifies')
        print('Number of signers: 1')
        print('Signer #1 certificate SHA-256 digest: ' + digest)
    else:
        sys.exit(98)
else:
    sys.exit(99)
'''


class FinalizerTest(unittest.TestCase):
    # CodexAstraUlt-2: Only this disposable fixture generates a private key.
    # Production finalization must retain the already established release key.
    @classmethod
    def setUpClass(cls):
        cls.keytool = shutil.which('keytool')
        if not cls.keytool:
            raise RuntimeError('Java keytool is required for finalizer fixtures')
        cls.fixture_directory = tempfile.TemporaryDirectory(prefix='uberhar-finalizer-keys-')
        cls.addClassCleanup(cls.fixture_directory.cleanup)
        cls.fixture = Path(cls.fixture_directory.name)
        cls.key = cls.fixture / 'synthetic.p12'
        env = {**os.environ, 'FINALIZER_TEST_KEY_PASSWORD': PASSWORD}
        result = subprocess.run([
            cls.keytool, '-genkeypair', '-noprompt', '-storetype', 'PKCS12',
            '-keystore', str(cls.key), '-storepass:env', 'FINALIZER_TEST_KEY_PASSWORD',
            '-keypass:env', 'FINALIZER_TEST_KEY_PASSWORD', '-alias', 'uberharrelease',
            '-keyalg', 'RSA', '-keysize', '2048', '-validity', '1', '-dname', 'CN=Fixture'
        ], env=env, stdin=subprocess.DEVNULL, capture_output=True, timeout=30)
        if result.returncode:
            raise RuntimeError('Disposable finalizer key creation failed')
        result = subprocess.run([
            cls.keytool, '-exportcert', '-keystore', str(cls.key),
            '-storepass:env', 'FINALIZER_TEST_KEY_PASSWORD', '-alias', 'uberharrelease'
        ], env=env, stdin=subprocess.DEVNULL, capture_output=True, timeout=30)
        if result.returncode:
            raise RuntimeError('Disposable finalizer certificate extraction failed')
        cls.pin = hashlib.sha256(result.stdout).hexdigest()

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='uberhar-finalizer-case-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.handoff = self.root / 'input'
        self.handoff.mkdir()
        self.output = self.root / 'release'
        self.bin = self.root / 'tools with spaces'
        self.bin.mkdir()
        for name in ['apksigner', 'aapt', 'apkanalyzer', 'zipalign', 'readelf']:
            executable = self.bin / name
            executable.write_text(PLATFORM)
            executable.chmod(0o700)
        self.calls = self.root / 'calls.jsonl'
        self.fixture_manifest = self.root / 'manifest.xml'
        self.fixture_manifest.write_text(MANIFEST)
        self.pin_file = self.root / 'release.sha256'
        self.pin_file.write_text(self.pin + '\n')

        # CodexAstraUlt-2: Real native-header/ABI/size checks see a synthetic
        # AArch64 ELF. readelf only models its dynamic dependency list.
        elf = bytearray(1_000_064)
        elf[:6] = b'\x7fELF\x02\x01'
        struct.pack_into('<H', elf, 18, 183)
        self.apk = self.handoff / f'uberhar-{VERSION}-unsigned-arm64.apk'
        with zipfile.ZipFile(self.apk, 'w', compression=zipfile.ZIP_DEFLATED) as apk:
            apk.writestr('lib/arm64-v8a/libcitra-android.so', elf)
            apk.writestr('AndroidManifest.xml', MANIFEST)
            apk.writestr('classes.dex', b'original fixture classes')
        self.digest = hashlib.sha256(self.apk.read_bytes()).hexdigest()
        self.handoff_data = {
            'schema': 1, 'status': 'unsigned_pending_local_signing',
            'repository': 'RegiRex/uberhar', 'ref': 'refs/heads/uberhar/hybrid-shaders',
            'event': 'workflow_dispatch', 'commit': COMMIT, 'run_id': '123',
            'run_attempt': '1', 'version': VERSION, 'apk': self.apk.name,
            'unsigned_apk_sha256': self.digest, 'required_certificate_sha256': self.pin,
            'signature_verified': False, 'certificate_pin_verified': False,
            'shader_validation': 'verify_successful_shader_job_for_this_run',
        }
        self.write_handoff()
        files = {
            'uberhar-commit.txt': COMMIT + '\n',
            'release-notes.md': '# Synthetic finalizer fixture\n',
            'submodules.txt': ' ' + 'b' * 40 + ' externals/example\n',
            'UBERHAR.md': 'Synthetic source documentation\n',
            'android-mapping.txt': 'example.Class -> a:\n',
            'signing-pending.txt': 'UNSIGNED HANDOFF: PENDING local signing\n',
            'unsigned-apk-sha256.txt': self.digest + '  ' + self.apk.name + '\n',
            'AndroidManifest.xml': MANIFEST,
            'package.txt': 'Synthetic prior package proof\n',
            'install-validation.txt': 'Synthetic prior manifest proof\n',
            'native-validation.txt': 'Synthetic prior native proof\n',
            'alignment.txt': 'Synthetic prior alignment proof\n',
            'unsigned-signature-probe.txt': 'DOES NOT VERIFY\n',
        }
        for name, data in files.items():
            (self.handoff / name).write_text(data)
        with zipfile.ZipFile(self.handoff / f'uberhar-{VERSION}-native-symbols.zip', 'w') as z:
            z.writestr('arm64-v8a/libcitra-android.so.sym', b'synthetic exact-build symbols')
        with zipfile.ZipFile(self.handoff / f'uberhar-{VERSION}-unsigned-validation.zip', 'w') as z:
            z.writestr('signing-pending.txt', files['signing-pending.txt'])
        self.run_data = {
            'id': 123, 'run_attempt': 1, 'head_sha': COMMIT,
            'head_branch': 'uberhar/hybrid-shaders', 'event': 'workflow_dispatch',
            'status': 'completed', 'conclusion': 'success',
            'repository': {'full_name': 'RegiRex/uberhar'},
            'path': '.github/workflows/uberhar-alpha.yml',
            'html_url': 'https://github.com/RegiRex/uberhar/actions/runs/123',
        }
        self.jobs_data = {
            'total_count': 3,
            'jobs': [
                {'id': index, 'name': name, 'run_id': 123, 'run_attempt': 1,
                 'head_sha': COMMIT, 'status': 'completed', 'conclusion': conclusion}
                for index, (name, conclusion) in enumerate([
                    ('android', 'success'), ('shaders / shaders', 'success'), ('publish', 'skipped')
                ], start=1)
            ],
        }
        self.run_json = self.root / 'run.json'
        self.jobs_json = self.root / 'jobs.json'
        # CodexAstraUlt-2: Bind the actual local validators to the API tree
        # evidence; a synthetic pin is explicit only within this fixture.
        self.commit_json = self.root / 'commit.json'
        self.source_tree_json = self.root / 'tree.json'
        tree_sha = 'c' * 40
        self.commit_json.write_text(json.dumps({'sha': COMMIT, 'tree': {'sha': tree_sha}}))
        tree = []
        for name in ['finalize_unsigned_apk.py', 'prepare_signing_key.py',
                     'validate_apk.py', 'validate_manifest.py']:
            relative = 'tools/uberhar/' + name
            data = (ROOT / relative).read_bytes()
            tree.append({'path': relative, 'type': 'blob', 'mode': '100644',
                         'sha': self.git_blob(data)})
        for relative, data in [('UBERHAR_VERSION', (ROOT / 'UBERHAR_VERSION').read_bytes()),
                               ('tools/uberhar/release-certificate.sha256', self.pin_file.read_bytes())]:
            tree.append({'path': relative, 'type': 'blob', 'mode': '100644',
                         'sha': self.git_blob(data)})
        self.source_tree_data = {'sha': tree_sha, 'truncated': False, 'tree': tree}
        self.source_tree_json.write_text(json.dumps(self.source_tree_data))
        self.write_evidence()
        self.environment = {
            **os.environ, 'PATH': str(self.bin) + os.pathsep + os.environ.get('PATH', ''),
            'UBERHAR_RELEASE_KEYSTORE_PASSWORD': PASSWORD,
            'FINALIZER_FIXTURE_EXPECT_PASSWORD': PASSWORD,
            'FINALIZER_FIXTURE_CALLS': str(self.calls),
            'FINALIZER_FIXTURE_VERSION': VERSION,
            'FINALIZER_FIXTURE_MANIFEST': str(self.fixture_manifest),
            'FINALIZER_FIXTURE_PIN': self.pin,
        }

    def write_handoff(self):
        (self.handoff / 'unsigned-handoff.json').write_text(json.dumps(self.handoff_data))

    def write_evidence(self):
        self.run_json.write_text(json.dumps(self.run_data))
        self.jobs_json.write_text(json.dumps(self.jobs_data))

    @staticmethod
    def git_blob(data):
        return hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()

    def invoke(self, mode='', *, expect_success=False):
        # CodexAstraUlt-2: Exercise the public CLI, including its secret-safe
        # failure handling and atomic publication-directory boundary.
        result = subprocess.run([
            sys.executable, str(SCRIPT), '--handoff-dir', str(self.handoff),
            '--output-dir', str(self.output), '--run-json', str(self.run_json),
            '--jobs-json', str(self.jobs_json), '--expected-commit', COMMIT,
            '--commit-json', str(self.commit_json), '--source-tree-json', str(self.source_tree_json),
            '--run-id', '123', '--run-attempt', '1', '--version', VERSION,
            '--build-tools', str(self.bin), '--apkanalyzer', str(self.bin / 'apkanalyzer'),
            '--keystore', str(self.key), '--keytool', self.keytool,
            '--certificate-pin', str(self.pin_file),
        ], env={**self.environment, 'FINALIZER_FIXTURE_MODE': mode},
            capture_output=True, text=True, timeout=60)
        self.assertNotIn(PASSWORD, result.stdout + result.stderr)
        if self.calls.exists():
            self.assertNotIn(PASSWORD, self.calls.read_text())
        if expect_success:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertFalse(self.output.exists(), 'Failed finalization exposed an output directory')
        return result

    def test_success_preserves_input_and_outputs_verified_proofs(self):
        before = {p.name: p.read_bytes() for p in self.handoff.iterdir()}
        self.invoke(expect_success=True)
        self.assertEqual(before, {p.name: p.read_bytes() for p in self.handoff.iterdir()})
        apk = self.output / f'uberhar-{VERSION}-arm64.apk'
        self.assertTrue(apk.is_file())
        self.assertEqual((self.output / 'apk-sha256.txt').read_text().split()[0],
                         hashlib.sha256(apk.read_bytes()).hexdigest())
        self.assertIn(self.pin, (self.output / 'signature.txt').read_text())
        proof = json.loads((self.output / 'finalization.json').read_text())
        self.assertEqual(proof['status'], 'signed_and_verified')
        self.assertEqual(proof['commit'], COMMIT)
        self.assertEqual(proof['unsigned_apk_sha256'], self.digest)
        self.assertEqual(proof['signed_apk_sha256'], hashlib.sha256(apk.read_bytes()).hexdigest())
        self.assertEqual(proof['certificate_sha256'], self.pin)
        for gate in ['signature_verified', 'certificate_pin_verified',
                     'apk_payload_unchanged', 'android_job_verified', 'shader_job_verified']:
            self.assertIs(proof[gate], True)
        self.assertFalse((self.output / 'signing-pending.txt').exists())
        self.assertFalse((self.output / f'uberhar-{VERSION}-unsigned-validation.zip').exists())
        with zipfile.ZipFile(self.output / f'uberhar-{VERSION}-validation.zip') as z:
            names = {Path(n).name for n in z.namelist()}
            self.assertIn('signature.txt', names)
            self.assertIn('finalization.json', names)
            self.assertNotIn('signing-pending.txt', names)

    def test_wrong_run_head_is_rejected(self):
        self.run_data['head_sha'] = 'b' * 40
        self.write_evidence()
        self.invoke()

    def test_local_validator_must_match_committed_blob(self):
        self.source_tree_data['tree'][0]['sha'] = '0' * 40
        self.source_tree_json.write_text(json.dumps(self.source_tree_data))
        self.invoke()

    def test_truncated_source_tree_is_rejected(self):
        self.source_tree_data['truncated'] = True
        self.source_tree_json.write_text(json.dumps(self.source_tree_data))
        self.invoke()

    def test_failed_shader_job_is_rejected(self):
        self.jobs_data['jobs'][1]['conclusion'] = 'failure'
        self.write_evidence()
        self.invoke()

    def test_unskipped_publisher_is_rejected(self):
        self.jobs_data['jobs'][2]['conclusion'] = 'success'
        self.write_evidence()
        self.invoke()

    def test_incomplete_job_listing_is_rejected(self):
        self.jobs_data['total_count'] += 1
        self.write_evidence()
        self.invoke()

    def test_wrong_job_attempt_is_rejected(self):
        self.jobs_data['jobs'][0]['run_attempt'] = 2
        self.write_evidence()
        self.invoke()

    def test_wrong_handoff_pin_is_rejected(self):
        self.handoff_data['required_certificate_sha256'] = '0' * 64
        self.write_handoff()
        self.invoke()

    def test_changed_apk_hash_is_rejected(self):
        self.apk.write_bytes(self.apk.read_bytes() + b'changed after CI')
        self.invoke()

    def test_handoff_cannot_claim_completed_signature(self):
        self.handoff_data['signature_verified'] = True
        self.write_handoff()
        self.invoke()

    def test_path_escape_is_rejected(self):
        self.handoff_data['apk'] = '../outside.apk'
        self.write_handoff()
        self.invoke()

    def test_symlink_input_is_rejected(self):
        original = self.apk.read_bytes()
        self.apk.unlink()
        outside = self.root / 'outside.apk'
        outside.write_bytes(original)
        self.apk.symlink_to(outside)
        self.invoke()

    def test_duplicate_zip_entry_is_rejected(self):
        with warnings.catch_warnings():
            warnings.simplefilter('ignore', UserWarning)
            with zipfile.ZipFile(self.apk, 'a') as apk:
                apk.writestr('classes.dex', b'duplicate hidden payload')
        self.handoff_data['unsigned_apk_sha256'] = hashlib.sha256(self.apk.read_bytes()).hexdigest()
        self.write_handoff()
        (self.handoff / 'unsigned-apk-sha256.txt').write_text(
            self.handoff_data['unsigned_apk_sha256'] + '  ' + self.apk.name + '\n')
        self.invoke()

    def test_missing_password_is_rejected(self):
        self.environment.pop('UBERHAR_RELEASE_KEYSTORE_PASSWORD')
        self.invoke()

    def test_wrong_password_is_rejected(self):
        self.environment['UBERHAR_RELEASE_KEYSTORE_PASSWORD'] = 'wrong-fixture-password'
        self.invoke()

    def test_existing_output_is_not_overwritten(self):
        self.output.mkdir()
        marker = self.output / 'keep.txt'
        marker.write_text('preserve owner data')
        # CodexAstraUlt-2: Existing output is an intentional exception to the
        # absent-output assertion; failure must preserve its exact content.
        result = subprocess.run([
            sys.executable, str(SCRIPT), '--handoff-dir', str(self.handoff),
            '--output-dir', str(self.output), '--run-json', str(self.run_json),
            '--jobs-json', str(self.jobs_json), '--expected-commit', COMMIT,
            '--commit-json', str(self.commit_json), '--source-tree-json', str(self.source_tree_json),
            '--run-id', '123', '--run-attempt', '1', '--version', VERSION,
            '--build-tools', str(self.bin), '--apkanalyzer', str(self.bin / 'apkanalyzer'),
            '--keystore', str(self.key), '--keytool', self.keytool,
            '--certificate-pin', str(self.pin_file),
        ], env=self.environment, capture_output=True, text=True, timeout=60)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(marker.read_text(), 'preserve owner data')
        self.assertEqual(list(self.output.iterdir()), [marker])

    def test_wrong_signed_certificate_is_rejected(self):
        self.invoke('wrong_signature')

    def test_changed_signed_payload_is_rejected(self):
        self.invoke('payload_change')

    def test_apk_signature_failure_is_rejected(self):
        self.invoke('verify_failure')

    def test_signer_failure_is_rejected(self):
        self.invoke('sign_failure')

    def test_alignment_failure_is_rejected(self):
        self.invoke('alignment_failure')

    def test_manifest_failure_is_rejected(self):
        self.invoke('bad_manifest')

    def test_wrong_package_is_rejected(self):
        self.invoke('wrong_package')

    def test_test_only_package_is_rejected(self):
        self.invoke('test_only')


if __name__ == '__main__':
    unittest.main()
