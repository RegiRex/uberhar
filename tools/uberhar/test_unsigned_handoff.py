#!/usr/bin/env python3
"""CodexAstraUlt-2: Execute unsigned/signed workflow routes without keys or network."""

import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import textwrap
import unittest
import zipfile


ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = ROOT / '.github/workflows/uberhar-alpha.yml'
MAIN = 'refs/heads/uberhar/hybrid-shaders'
COMPARISON = 'refs/pull/123/merge'
RELEASE_PIN = '1' * 64
LEGACY_PIN = '2' * 64
PASSWORD = 'synthetic-secret-do-not-log'


def step_body(name):
    # CodexAstraUlt-2: Execute the actual production shell, including its inline
    # unsigned ZIP inspection, instead of restating those decisions in the test.
    source = WORKFLOW.read_text()
    step = re.search(r'(?m)^      - name: ' + re.escape(name) + r'\s*$', source)
    if step is None:
        raise AssertionError('Workflow step missing: ' + name)
    body = re.search(r'(?m)^        run: \|\n((?:          [^\n]*\n|\n)+)',
                     source[step.end():])
    if body is None:
        raise AssertionError('Workflow run body missing: ' + name)
    return textwrap.dedent(body.group(1))


# CodexAstraUlt-2: Platform binaries only record their calls and return specified
# synthetic outcomes; real ZIP/checksum/archive commands continue to execute.
FAKE_PLATFORM = r'''#!/usr/bin/env python3
import json, os, sys
from pathlib import Path
name = Path(sys.argv[0]).name
with Path(os.environ['HANDOFF_CALLS']).open('a') as output:
    output.write(json.dumps({'tool': name, 'args': sys.argv[1:]}) + '\n')
if name == 'ccache':
    sys.exit(0)
if name == 'git':
    if sys.argv[1:3] == ['rev-parse', 'HEAD']:
        print('a' * 40)
    elif sys.argv[1:3] == ['submodule', 'status']:
        print(' bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb externals/example')
    else:
        sys.exit(99)
elif name == 'aapt':
    print("package: name='org.uberhar.uberhar_emu' versionName='" + os.environ['UBERHAR_VERSION'] + "'")
    print("application-label:'Uberhar Beta'")
elif name == 'apkanalyzer':
    print('<manifest package="org.uberhar.uberhar_emu"/>')
elif name == 'zipalign':
    print('Synthetic alignment fixture passed')
elif name == 'apksigner':
    if os.environ['HANDOFF_SIGNATURE_MODE'] == 'unsigned':
        print('DOES NOT VERIFY')
        sys.exit(1)
    print('Signer #1 certificate SHA-256 digest: ' + os.environ['HANDOFF_SIGNATURE_PIN'])
else:
    sys.exit(99)
'''


class HandoffTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='uberhar-handoff-test-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.bin = self.root / 'bin'
        self.bin.mkdir()
        self.sdk = self.root / 'Android SDK'
        for relative in ('build-tools/35.0.0', 'cmdline-tools/latest/bin'):
            (self.sdk / relative).mkdir(parents=True)
        for tool in ('aapt', 'apksigner', 'zipalign'):
            self.write_executable(self.sdk / 'build-tools/35.0.0' / tool, FAKE_PLATFORM)
        self.write_executable(self.sdk / 'cmdline-tools/latest/bin/apkanalyzer', FAKE_PLATFORM)
        for tool in ('git', 'ccache'):
            self.write_executable(self.bin / tool, FAKE_PLATFORM)
        self.tools = self.root / 'tools/uberhar'
        self.tools.mkdir(parents=True)
        (self.tools / 'release-certificate.sha256').write_text(RELEASE_PIN + '\n')
        (self.tools / 'development-certificate.sha256').write_text(LEGACY_PIN + '\n')
        self.env = {name: os.environ[name] for name in ('PATH', 'HOME', 'LANG') if name in os.environ}
        self.env.update({
            'PATH': str(self.bin) + os.pathsep + self.env.get('PATH', ''),
            'GITHUB_EVENT_NAME': 'workflow_dispatch', 'GITHUB_REPOSITORY': 'RegiRex/uberhar',
            'GITHUB_REF': MAIN, 'GITHUB_SHA': 'a' * 40, 'GITHUB_RUN_ID': '12345',
            'GITHUB_RUN_ATTEMPT': '2', 'GITHUB_WORKSPACE': str(self.root),
            'JAVA_HOME_17_X64': str(self.root / 'Java with spaces'),
            'ANDROID_SDK_ROOT': str(self.sdk), 'UBERHAR_VERSION': '0.1.59',
            'UBERHAR_OFFLINE_SIGNING': 'false', 'UBERHAR_RELEASE_KEYSTORE_PASSWORD': PASSWORD,
            'HANDOFF_CALLS': str(self.root / 'calls.jsonl'),
            'HANDOFF_SIGNATURE_MODE': 'signed', 'HANDOFF_SIGNATURE_PIN': RELEASE_PIN,
        })

    @staticmethod
    def write_executable(path, contents):
        path.write_text(contents)
        path.chmod(0o700)

    def run_step(self, name, expected=True, cwd=None):
        result = subprocess.run(['bash', '--noprofile', '--norc', '-e', '-o', 'pipefail',
                                 '-c', step_body(name)], cwd=cwd or self.root,
                                env=self.env, capture_output=True, text=True, timeout=15)
        self.assertEqual(result.returncode == 0, expected,
                         (name, result.returncode, result.stdout, result.stderr))
        self.assertNotIn(PASSWORD, result.stdout + result.stderr)
        return result

    def fixture_apk(self, signature=None):
        # CodexAstraUlt-2: These are synthetic ZIPs, never installable APKs.
        # Invalid signer controls exercise the actual unsigned-content rejection.
        apk = self.root / 'fixture.apk'
        with zipfile.ZipFile(apk, 'w') as archive:
            archive.writestr('AndroidManifest.xml', 'fixture')
            archive.writestr('classes.dex', 'fixture')
            if signature == 'v1':
                archive.writestr('META-INF/CERT.RSA', 'fixture signature')
            if signature == 'comment':
                archive.comment = b'Ordinary ZIP comment'
            if signature == 'ambiguous-comment':
                archive.comment = b'Comment with a misleading PK\x05\x06 marker'
        if signature == 'block':
            data = apk.read_bytes()
            end = data.rfind(b'PK\x05\x06')
            directory = struct.unpack_from('<I', data, end + 16)[0]
            block = b'\0' * 16 + b'APK Sig Block 42'
            changed = bytearray(data[:directory] + block + data[directory:])
            struct.pack_into('<I', changed, end + len(block) + 16, directory + len(block))
            apk.write_bytes(changed)
        if signature == 'layout':
            data = bytearray(apk.read_bytes())
            end = data.rfind(b'PK\x05\x06')
            directory = struct.unpack_from('<I', data, end + 16)[0]
            struct.pack_into('<I', data, end + 16, directory + 1)
            apk.write_bytes(data)
        return apk

    def prepare_validation(self, signature=None):
        self.fixture_apk(signature)
        # CodexAstraUlt-2: Native/manifest validators are unchanged and tested
        # elsewhere; their stubs make this fixture inspect workflow routing only.
        (self.tools / 'validate_apk.py').write_text("""
import hashlib, os, shutil
from pathlib import Path
destination = Path('artifacts') / ('uberhar-' + os.environ['UBERHAR_VERSION'] + '-arm64.apk')
shutil.copyfile('fixture.apk', destination)
Path('artifacts/apk-sha256.txt').write_text(hashlib.sha256(destination.read_bytes()).hexdigest() + '  ' + destination.name + '\\n')
print('Synthetic native-validation fixture passed')
""")
        (self.tools / 'validate_manifest.py').write_text("print('Synthetic manifest fixture passed')\n")
        for relative in ('src/android/app/build/outputs/native-debug-symbols/uberharRelease',
                         'src/android/app/build/outputs/mapping/uberharRelease', 'docs/releases'):
            (self.root / relative).mkdir(parents=True)
        (self.root / 'src/android/app/build/outputs/native-debug-symbols/uberharRelease/native-debug-symbols.zip').write_bytes(b'symbol fixture')
        (self.root / 'src/android/app/build/outputs/mapping/uberharRelease/mapping.txt').write_text('mapping fixture')
        (self.root / 'docs/releases' / (self.env['UBERHAR_VERSION'] + '.md')).write_text('Release fixture')
        (self.root / 'UBERHAR.md').write_text('Documentation fixture')

    def prepare_gradle(self):
        app = self.root / 'src/android'
        app.mkdir(parents=True, exist_ok=True)
        (app / 'gradlew').write_text("""#!/bin/bash
python3 - "$@" <<'PY'
import json, os, sys
from pathlib import Path
record = {'args': sys.argv[1:], 'alias': os.environ.get('ANDROID_KEY_ALIAS'),
          'has_key_file': 'ANDROID_KEYSTORE_FILE' in os.environ,
          'has_password': 'ANDROID_KEYSTORE_PASS' in os.environ,
          'release_password_matches': os.environ.get('ANDROID_KEYSTORE_PASS') == 'synthetic-secret-do-not-log',
          'legacy_password_matches': os.environ.get('ANDROID_KEYSTORE_PASS') == 'android'}
Path(os.environ['GITHUB_WORKSPACE'], 'gradle.json').write_text(json.dumps(record))
print('Synthetic Gradle invocation')
PY
""")
        return app

    def test_explicit_handoff_guard(self):
        self.env['UBERHAR_OFFLINE_SIGNING'] = 'true'
        self.run_step('Validate signing handoff request')
        for name, value in [('GITHUB_EVENT_NAME', 'push'), ('GITHUB_REPOSITORY', 'other/fork'),
                            ('GITHUB_REF', 'refs/heads/uberhar/cpu-only-048-comparison')]:
            original = self.env[name]
            self.env[name] = value
            self.run_step('Validate signing handoff request', expected=False)
            self.env[name] = original
        self.env['UBERHAR_OFFLINE_SIGNING'] = 'malformed'
        self.run_step('Validate signing handoff request', expected=False)
        self.env['UBERHAR_OFFLINE_SIGNING'] = 'false'
        self.env['GITHUB_REF'] = COMPARISON
        self.run_step('Validate signing handoff request')

    # CodexAstraUlt-2: Execute the production read gate against valid maintenance
    # versions and unsupported variants before any signing/build operation.
    def test_release_version_gate_accepts_only_numeric_or_single_letter_revision(self):
        (self.tools / 'test_manifest.py').write_text("print('Manifest gate fixture')\n")
        notes = self.root / 'docs/releases'
        notes.mkdir(parents=True)
        self.env['GITHUB_OUTPUT'] = str(self.root / 'outputs')
        self.env['GITHUB_ENV'] = str(self.root / 'environment')
        for version, valid in [('0.1.59', True), ('0.1.59-a', True), ('0.2.0-a', True),
                               ('0.1.59-z', True), ('0.1.59-A', False), ('0.1.59-aa', False),
                               ('0.1.59-r1', False), ('0.1.59-', False), ('0.1', False)]:
            with self.subTest(version=version):
                (self.root / 'UBERHAR_VERSION').write_text(version + '\n')
                (notes / (version + '.md')).write_text('Release fixture')
                self.run_step('Read release version', expected=valid)
                if valid:
                    self.assertIn('value=' + version + '\n', (self.root / 'outputs').read_text())

    def test_maintenance_revision_survives_unsigned_artifact_handoff(self):
        self.env.update(UBERHAR_VERSION='0.1.59-a', UBERHAR_OFFLINE_SIGNING='true',
                        HANDOFF_SIGNATURE_MODE='unsigned')
        self.prepare_validation()
        self.run_step('Validate package and record provenance')
        artifacts = self.root / 'artifacts'
        manifest = json.loads((artifacts / 'unsigned-handoff.json').read_text())
        self.assertEqual(manifest['version'], '0.1.59-a')
        self.assertEqual(manifest['apk'], 'uberhar-0.1.59-a-unsigned-arm64.apk')
        self.assertTrue((artifacts / manifest['apk']).is_file())
        self.assertTrue((artifacts / 'uberhar-0.1.59-a-unsigned-validation.zip').is_file())

    def test_offline_build_and_unit_flags(self):
        app = self.prepare_gradle()
        self.env.update(UBERHAR_OFFLINE_SIGNING='true', ANDROID_KEYSTORE_FILE='must-not-survive',
                        ANDROID_KEYSTORE_PASS='must-not-survive', ANDROID_KEY_ALIAS='must-not-survive')
        self.run_step('Build Android ARM64', cwd=app)
        record = json.loads((self.root / 'gradle.json').read_text())
        self.assertIn('-PuberharUnsigned=true', record['args'])
        self.assertFalse(record['has_key_file'] or record['has_password'])
        self.assertIsNone(record['alias'])
        self.run_step('Test Android log export names', cwd=app)
        record = json.loads((self.root / 'gradle.json').read_text())
        self.assertIn('-PuberharUnsigned=true', record['args'])
        self.assertIn('testUberharReleaseUnitTest', record['args'])
        self.assertFalse(record['has_key_file'] or record['has_password'])
        self.assertIsNone(record['alias'])

    def test_signed_build_routes(self):
        app = self.prepare_gradle()
        self.run_step('Build Android ARM64', cwd=app)
        record = json.loads((self.root / 'gradle.json').read_text())
        self.assertNotIn('-PuberharUnsigned=true', record['args'])
        self.assertEqual(record['alias'], 'uberharrelease')
        self.assertTrue(record['release_password_matches'])
        self.env['UBERHAR_RELEASE_KEYSTORE_PASSWORD'] = ''
        (self.root / 'gradle.json').unlink()
        self.run_step('Build Android ARM64', expected=False, cwd=app)
        self.assertFalse((self.root / 'gradle.json').exists())
        self.env['GITHUB_REF'] = COMPARISON
        self.run_step('Build Android ARM64', cwd=app)
        record = json.loads((self.root / 'gradle.json').read_text())
        self.assertEqual(record['alias'], 'androiddebugkey')
        self.assertTrue(record['legacy_password_matches'])

    def test_unsigned_artifact_is_pending_and_bound(self):
        self.prepare_validation()
        self.env.update(UBERHAR_OFFLINE_SIGNING='true', HANDOFF_SIGNATURE_MODE='unsigned')
        self.run_step('Validate package and record provenance')
        artifacts = self.root / 'artifacts'
        manifest = json.loads((artifacts / 'unsigned-handoff.json').read_text())
        self.assertEqual(manifest['status'], 'unsigned_pending_local_signing')
        self.assertEqual(manifest['repository'], 'RegiRex/uberhar')
        self.assertEqual(manifest['commit'], 'a' * 40)
        self.assertEqual((manifest['run_id'], manifest['run_attempt']), ('12345', '2'))
        self.assertEqual(manifest['required_certificate_sha256'], RELEASE_PIN)
        self.assertFalse(manifest['signature_verified'] or manifest['certificate_pin_verified'])
        apk = artifacts / manifest['apk']
        self.assertEqual(manifest['unsigned_apk_sha256'], hashlib.sha256(apk.read_bytes()).hexdigest())
        self.assertTrue((artifacts / 'unsigned-apk-sha256.txt').is_file())
        self.assertFalse((artifacts / 'apk-sha256.txt').exists())
        self.assertFalse((artifacts / 'signature.txt').exists())
        self.assertFalse((artifacts / 'uberhar-0.1.59-arm64.apk').exists())
        self.assertIn('PENDING', (artifacts / 'signing-pending.txt').read_text())
        with zipfile.ZipFile(artifacts / 'uberhar-0.1.59-unsigned-validation.zip') as archive:
            self.assertIn('signing-pending.txt', archive.namelist())
            self.assertIn('unsigned-handoff.json', archive.namelist())
            self.assertNotIn('signature.txt', archive.namelist())

    def test_unsigned_mode_rejects_verified_signature(self):
        self.prepare_validation()
        self.env['UBERHAR_OFFLINE_SIGNING'] = 'true'
        self.run_step('Validate package and record provenance', expected=False)
        self.assertFalse((self.root / 'artifacts/unsigned-handoff.json').exists())

    def test_unsigned_mode_rejects_v1_entries_even_after_verify_failure(self):
        self.prepare_validation('v1')
        self.env.update(UBERHAR_OFFLINE_SIGNING='true', HANDOFF_SIGNATURE_MODE='unsigned')
        self.run_step('Validate package and record provenance', expected=False)

    def test_unsigned_mode_rejects_apk_block_even_after_verify_failure(self):
        self.prepare_validation('block')
        self.env.update(UBERHAR_OFFLINE_SIGNING='true', HANDOFF_SIGNATURE_MODE='unsigned')
        self.run_step('Validate package and record provenance', expected=False)

    def test_unsigned_mode_rejects_malformed_directory(self):
        self.prepare_validation('layout')
        self.env.update(UBERHAR_OFFLINE_SIGNING='true', HANDOFF_SIGNATURE_MODE='unsigned')
        self.run_step('Validate package and record provenance', expected=False)

    def test_unsigned_mode_accepts_ordinary_zip_comment(self):
        self.prepare_validation('comment')
        self.env.update(UBERHAR_OFFLINE_SIGNING='true', HANDOFF_SIGNATURE_MODE='unsigned')
        self.run_step('Validate package and record provenance')

    def test_unsigned_mode_rejects_ambiguous_end_marker_comment(self):
        # CodexAstraUlt-2: Python's ZIP parser (also used by the existing native
        # validator) rejects this ambiguous layout; do not relax that boundary.
        self.prepare_validation('ambiguous-comment')
        self.env.update(UBERHAR_OFFLINE_SIGNING='true', HANDOFF_SIGNATURE_MODE='unsigned')
        self.run_step('Validate package and record provenance', expected=False)

    def test_normal_signature_and_pin_still_required(self):
        self.prepare_validation()
        self.run_step('Validate package and record provenance')
        artifacts = self.root / 'artifacts'
        self.assertTrue((artifacts / 'signature.txt').is_file())
        self.assertTrue((artifacts / 'uberhar-0.1.59-validation.zip').is_file())
        self.assertTrue((artifacts / 'apk-sha256.txt').is_file())
        self.assertFalse((artifacts / 'unsigned-handoff.json').exists())

    def test_normal_wrong_pin_rejected(self):
        self.prepare_validation()
        self.env['HANDOFF_SIGNATURE_PIN'] = LEGACY_PIN
        self.run_step('Validate package and record provenance', expected=False)

    def test_normal_unsigned_apk_rejected(self):
        self.prepare_validation()
        self.env['HANDOFF_SIGNATURE_MODE'] = 'unsigned'
        self.run_step('Validate package and record provenance', expected=False)

    def test_comparison_uses_legacy_pin(self):
        self.prepare_validation()
        self.env.update(GITHUB_REF=COMPARISON, HANDOFF_SIGNATURE_PIN=LEGACY_PIN)
        self.run_step('Validate package and record provenance')
        self.assertTrue((self.root / 'artifacts/signature.txt').is_file())

    def test_workflow_wiring_and_gradle_opt_in(self):
        # CodexAstraUlt-2: Structural controls complement shell execution: only
        # manual main can request mode; standard artifact lookup/publisher reject it.
        source = WORKFLOW.read_text()
        self.assertIn('offline_signing:\n', source)
        self.assertIn('        type: boolean\n        required: false\n        default: false', source)
        self.assertIn("UBERHAR_OFFLINE_SIGNING: ${{ github.event_name == 'workflow_dispatch' && inputs.offline_signing && 'true' || 'false' }}", source)
        publish = source[source.index('  publish:\n'):]
        self.assertIn("if: github.ref == 'refs/heads/uberhar/hybrid-shaders' && !(github.event_name == 'workflow_dispatch' && inputs.offline_signing)", publish)
        self.assertIn('needs: [android, shaders]', publish)
        self.assertIn('--name "uberhar-$UBERHAR_VERSION-arm64"', publish)
        self.assertIn("env.UBERHAR_OFFLINE_SIGNING == 'true' && '-unsigned-handoff'", source)
        self.assertIn("if: github.ref == 'refs/heads/uberhar/hybrid-shaders' && env.UBERHAR_OFFLINE_SIGNING != 'true'", source)
        gradle = (ROOT / 'src/android/app/build.gradle.kts').read_text()
        self.assertIn('val uberharUnsigned = providers.gradleProperty("uberharUnsigned").orNull == "true"', gradle)
        self.assertRegex(gradle, r'signingConfig = if \(uberharUnsigned\) \{\s+null\s+\} else if \(keystoreFile != null\)')


# CodexAstraUlt-2: Only the network boundary is synthetic; execute the relay's
# real shell, identity checks and ZIP packaging without keys or remote writes.
FAKE_RELAY_GH = r'''#!/usr/bin/env python3
import json, os, sys
from pathlib import Path
args = sys.argv[1:]
with Path('relay-calls.jsonl').open('a') as output:
    output.write(json.dumps(args) + '\n')
mode = os.environ.get('RELAY_MODE', '')
tag = 'uberhar-handoff-' + os.environ['GITHUB_RUN_ID'] + '-' + os.environ['GITHUB_RUN_ATTEMPT']
if args[0] == 'api':
    if mode == 'api_failure':
        sys.exit(1)
    if '--jq' in args:
        if mode == 'existing_draft':
            print(tag)
    else:
        release = json.loads(Path('relay-created.json').read_text())
        if mode == 'bad_readback':
            release['target_commitish'] = 'b' * 40
        print(json.dumps([[release]]))
elif args[:2] == ['release', 'create']:
    if mode == 'create_failure':
        sys.exit(1)
    archive = Path(args[-1])
    Path('relay-created.json').write_text(json.dumps({
        'tag_name': args[2], 'draft': '--draft' in args and '--draft=false' not in args,
        'target_commitish': args[args.index('--target') + 1],
        'assets': [{'name': archive.name, 'state': 'uploaded', 'size': archive.stat().st_size}],
    }))
else:
    sys.exit(99)
'''


class DeliveryRelayTest(unittest.TestCase):
    # CodexAstraUlt-2: Keep fixture inputs separate from every existing signing test.
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix='uberhar-relay-test-')
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.bin = self.root / 'bin'
        self.bin.mkdir()
        HandoffTest.write_executable(self.bin / 'gh', FAKE_RELAY_GH)
        self.env = {name: os.environ[name] for name in ('PATH', 'HOME', 'LANG') if name in os.environ}
        self.env.update(PATH=str(self.bin) + os.pathsep + self.env.get('PATH', ''),
                        GITHUB_REPOSITORY='RegiRex/uberhar', GITHUB_REF=MAIN,
                        GITHUB_EVENT_NAME='workflow_dispatch', UBERHAR_OFFLINE_SIGNING='true',
                        GITHUB_RUN_ID='12345', GITHUB_RUN_ATTEMPT='2', GITHUB_SHA='a' * 40,
                        UBERHAR_VERSION='0.1.59-a')
        self.source = self.root / 'unsigned-handoff'
        self.source.mkdir()
        apk = 'uberhar-0.1.59-a-unsigned-arm64.apk'
        data = b'Unsigned relay fixture, not an installable APK'
        digest = hashlib.sha256(data).hexdigest()
        (self.source / apk).write_bytes(data)
        (self.source / 'unsigned-apk-sha256.txt').write_text(f'{digest}  {apk}\n')
        (self.source / 'uberhar-commit.txt').write_text('a' * 40 + '\n')
        (self.source / 'signing-pending.txt').write_text('PENDING local signing\n')
        (self.source / 'nested').mkdir()
        (self.source / 'nested/.hidden-proof').write_text('Preserve all original artifact files\n')
        self.manifest = {
            'status': 'unsigned_pending_local_signing', 'repository': 'RegiRex/uberhar',
            'ref': MAIN, 'event': 'workflow_dispatch', 'commit': 'a' * 40,
            'run_id': '12345', 'run_attempt': '2', 'version': '0.1.59-a', 'apk': apk,
            'unsigned_apk_sha256': digest, 'signature_verified': False,
            'certificate_pin_verified': False,
        }
        self.write_manifest()

    def write_manifest(self):
        (self.source / 'unsigned-handoff.json').write_text(json.dumps(self.manifest))

    def run_step(self, name, expected=True):
        result = subprocess.run(['bash', '--noprofile', '--norc', '-e', '-o', 'pipefail',
                                 '-c', step_body(name)], cwd=self.root, env=self.env,
                                capture_output=True, text=True, timeout=15)
        self.assertEqual(result.returncode == 0, expected, result.stdout + result.stderr)

    def calls(self):
        path = self.root / 'relay-calls.jsonl'
        return [json.loads(line) for line in path.read_text().splitlines()] if path.exists() else []

    def test_trusted_request_and_exact_archive_stay_draft_only(self):
        self.run_step('Validate unsigned delivery request')
        self.run_step('Create private unsigned delivery draft')
        with zipfile.ZipFile(self.root / 'uberhar-handoff-12345-2.zip') as archive:
            files = {path.relative_to(self.source).as_posix(): path.read_bytes()
                     for path in self.source.rglob('*') if path.is_file()}
            self.assertEqual(set(archive.namelist()), set(files))
            self.assertEqual({name: archive.read(name) for name in archive.namelist()}, files)
        calls = self.calls()
        self.assertEqual([call[:2] for call in calls],
                         [['api', '--paginate'], ['release', 'create'], ['api', '--paginate']])
        self.assertIn('--draft', calls[1])
        self.assertIn('--latest=false', calls[1])
        self.assertNotIn('--draft=false', calls[1])
        self.assertEqual(calls[1][2], 'uberhar-handoff-12345-2')

    def test_untrusted_contexts_are_rejected(self):
        for name, invalid in [('GITHUB_REPOSITORY', 'fork/uberhar'), ('GITHUB_REF', COMPARISON),
                              ('GITHUB_EVENT_NAME', 'push'), ('UBERHAR_OFFLINE_SIGNING', 'false'),
                              ('GITHUB_RUN_ATTEMPT', '2/other'), ('UBERHAR_VERSION', '0.1.59-a/x')]:
            with self.subTest(name=name):
                saved = self.env[name]
                self.env[name] = invalid
                self.run_step('Validate unsigned delivery request', expected=False)
                self.env[name] = saved
        self.assertEqual(self.calls(), [])

    def test_stale_attempt_or_changed_payload_never_reaches_github(self):
        for name, invalid in [('run_attempt', '1'), ('commit', 'b' * 40),
                              ('unsigned_apk_sha256', '0' * 64), ('signature_verified', 'false')]:
            with self.subTest(name=name):
                saved = self.manifest[name]
                self.manifest[name] = invalid
                self.write_manifest()
                self.run_step('Create private unsigned delivery draft', expected=False)
                self.manifest[name] = saved
        self.assertEqual(self.calls(), [])

    def test_linked_artifact_never_reaches_github(self):
        (self.source / 'linked-proof').symlink_to(self.source / 'signing-pending.txt')
        self.run_step('Create private unsigned delivery draft', expected=False)
        self.assertEqual(self.calls(), [])

    def test_existing_draft_and_api_failure_do_not_create_or_overwrite(self):
        for mode in ('existing_draft', 'api_failure'):
            with self.subTest(mode=mode):
                self.env['RELAY_MODE'] = mode
                self.run_step('Create private unsigned delivery draft', expected=False)
                self.assertFalse(any(call[:2] == ['release', 'create'] for call in self.calls()))
                (self.root / 'uberhar-handoff-12345-2.zip').unlink()

    def test_failed_create_is_not_retried(self):
        self.env['RELAY_MODE'] = 'create_failure'
        self.run_step('Create private unsigned delivery draft', expected=False)
        self.assertEqual(sum(call[:2] == ['release', 'create'] for call in self.calls()), 1)
        self.assertFalse((self.root / 'relay-created.json').exists())

    def test_changed_draft_readback_fails_without_publication(self):
        self.env['RELAY_MODE'] = 'bad_readback'
        self.run_step('Create private unsigned delivery draft', expected=False)
        self.assertFalse(any(call[:2] == ['release', 'edit'] for call in self.calls()))

    def test_relay_job_requires_both_gates_and_exact_current_artifact(self):
        source = WORKFLOW.read_text()
        relay = source[source.index('  handoff:\n'):source.index('  publish:\n')]
        for guard in ("github.repository == 'RegiRex/uberhar'",
                      "github.ref == 'refs/heads/uberhar/hybrid-shaders'",
                      "github.event_name == 'workflow_dispatch' && inputs.offline_signing",
                      'needs: [android, shaders]', 'contents: write', 'actions: read'):
            self.assertIn(guard, relay)
        self.assertIn('uses: actions/download-artifact@v8', relay)
        self.assertIn('name: uberhar-${{ needs.android.outputs.version }}-unsigned-handoff-arm64', relay)
        self.assertLess(relay.index('Validate unsigned delivery request'),
                        relay.index('Download exact unsigned handoff'))
        self.assertNotIn('secrets.', relay)
        self.assertNotIn('--draft=false', relay)
        self.assertNotIn('gh release edit', relay)


if __name__ == '__main__':
    unittest.main()
