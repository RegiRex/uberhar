#!/usr/bin/env python3
"""CodexAstraUlt-2: Upload the already signed 0.1.59-a build to its fixed draft."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

REPOSITORY = 'RegiRex/uberhar'
SOURCE = 'e0fb1b457faeec4322ef2f2d4ae3f16b0b28b28e'
RUN_ID = 47265006802
RELEASE_ID = 468721865
VERSION = '0.1.59-a'
CERTIFICATE = 'dd280f8502cda5f76f77f0db0e15028779af3fa83d6e9da0fa3f1634c3af7bc8'
UNSIGNED_SHA256 = '1868ad90596cbe5ab27de0296558769094c985772d4734fd4d51d062f2796f8b'
UNSIGNED_SIZE = 29756227
NOTES_SHA256 = 'a11f8be188956dbd79fc3e27ed164f3cf2765e6e3c1a2fa45278fc2f949946e2'
APK = 'uberhar-0.1.59-a-arm64.apk'
SYMBOLS = 'uberhar-0.1.59-a-native-symbols.zip'
ASSETS = {
    APK: {'size': 29858074, 'sha256': '46bf9faaac168140f758f72b5238b329dc9527b185696f1db0c0fca6a22f30ce'},
    'apk-sha256.txt': {'size': 93, 'sha256': '2b75c6e4435c28679334881a7760f4a7993453f10262b6e14ecec9a7283e4f4c'},
    'uberhar-0.1.59-a-validation.zip': {'size': 1226084, 'sha256': '4f5d5cefd111691e1d68a05994416260b041f776fb2c13fe64b05a628d91d427'},
    SYMBOLS: {'size': 16873196, 'sha256': 'a49234cf3fc551afdbd642cb124f95c41b07a555e68c5dd38e988f0bc28ae4c9'},
}


def require(condition, message):
    # CodexAstraUlt-2: Every failed gate leaves the known release unpublished.
    if not condition:
        raise ValueError(message)


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_file(path, expected):
    require(path.is_file() and not path.is_symlink(), f'Missing or unsafe file: {path.name}')
    require(path.stat().st_size == expected['size'] and sha256(path) == expected['sha256'],
            f'Asset size or digest differs: {path.name}')


def command(argv, **kwargs):
    # CodexAstraUlt-2: Arguments are never shell-evaluated and no signing key is used.
    return subprocess.run(argv, check=True, timeout=900, capture_output=True, **kwargs).stdout


class GitHub:
    def api(self, endpoint):
        return json.loads(command(['gh', 'api', '--hostname', 'github.com', endpoint]))

    def upload(self, path):
        command(['gh', 'release', 'upload', VERSION, str(path), '--repo', REPOSITORY])

    def download(self, asset_id, path):
        with path.open('wb') as output:
            subprocess.run(['gh', 'api', '--hostname', 'github.com',
                            f'repos/{REPOSITORY}/releases/assets/{asset_id}',
                            '-H', 'Accept: application/octet-stream'],
                           stdout=output, stderr=subprocess.PIPE, check=True, timeout=900)


def verify_run(github):
    # CodexAstraUlt-2: Fixed run identity and successful original gates are required
    # again after artifact acquisition, protecting against a replacement rerun.
    run = github.api(f'repos/{REPOSITORY}/actions/runs/{RUN_ID}')
    fields = {'id': RUN_ID, 'head_sha': SOURCE, 'head_branch': 'uberhar/hybrid-shaders',
              'run_attempt': 1, 'event': 'workflow_dispatch', 'status': 'completed',
              'conclusion': 'success', 'path': '.github/workflows/uberhar-alpha.yml'}
    require(all(run.get(k) == v for k, v in fields.items()) and
            run.get('repository', {}).get('full_name') == REPOSITORY,
            'The original successful CI run changed.')
    response = github.api(f'repos/{REPOSITORY}/actions/runs/{RUN_ID}/attempts/1/jobs?per_page=100')
    jobs = response.get('jobs', [])
    expected = {144813376881: 'android', 144813377357: 'shaders / shaders', 144837275022: 'handoff'}
    require(response.get('total_count') == len(jobs) and len(jobs) <= 100,
            'The original CI job list is incomplete.')
    for job_id, name in expected.items():
        matching = [j for j in jobs if j.get('id') == job_id and j.get('name') == name]
        require(len(matching) == 1 and matching[0].get('conclusion') == 'success' and
                matching[0].get('status') == 'completed', f'Original CI gate did not pass: {name}')


def inspect_draft(github):
    # CodexAstraUlt-2: A paginated tag lookup and immutable release ID must agree.
    matches = []
    for page in range(1, 101):
        releases = github.api(f'repos/{REPOSITORY}/releases?per_page=100&page={page}')
        require(isinstance(releases, list), 'Release listing is malformed.')
        matches.extend(r for r in releases if r.get('tag_name') == VERSION)
        if len(releases) < 100:
            break
    else:
        raise ValueError('Release listing exceeded its bounded pagination.')
    require(len(matches) == 1 and matches[0].get('id') == RELEASE_ID,
            'The release tag no longer selects the known draft.')
    draft = github.api(f'repos/{REPOSITORY}/releases/{RELEASE_ID}')
    expected = {'id': RELEASE_ID, 'tag_name': VERSION, 'name': 'Uberhar ' + VERSION,
                'target_commitish': SOURCE, 'draft': True, 'prerelease': True, 'published_at': None}
    require(all(draft.get(k) == v for k, v in expected.items()), 'Draft identity or state differs.')
    body = draft.get('body')
    require(isinstance(body, str) and
            hashlib.sha256(body.replace('\r\n', '\n').encode()).hexdigest() == NOTES_SHA256,
            'Draft release notes differ.')
    assets = draft.get('assets')
    require(isinstance(assets, list) and all(isinstance(a, dict) for a in assets),
            'Draft assets are malformed.')
    names = [a.get('name') for a in assets]
    require(all(isinstance(name, str) for name in names) and len(set(names)) == len(names) and
            set(names) <= set(ASSETS), 'Draft has unexpected or duplicate assets.')
    indexed = {a['name']: a for a in assets}
    ids = set()
    for name, asset in indexed.items():
        expected_asset = ASSETS[name]
        require(type(asset.get('id')) is int and asset['id'] > 0 and asset['id'] not in ids,
                'Draft asset identifier is invalid or duplicated.')
        ids.add(asset['id'])
        require(asset.get('state') == 'uploaded' and asset.get('size') == expected_asset['size'],
                f'Draft asset state or size differs: {name}')
        if asset.get('digest') is not None:
            require(asset['digest'] == 'sha256:' + expected_asset['sha256'],
                    f'Draft asset digest differs: {name}')
        else:
            with tempfile.TemporaryDirectory() as temporary:
                downloaded = Path(temporary) / name
                github.download(asset['id'], downloaded)
                check_file(downloaded, expected_asset)
    return indexed


def prepare_assets(source, transfer, output, build_tools):
    # CodexAstraUlt-2: Only public signatures/alignment bytes cross into CI; the
    # already signed APK must reconstruct to its previously verified exact hash.
    manifest = json.loads((transfer / 'transfer-manifest.json').read_text())
    unsigned = source / 'uberhar-0.1.59-a-unsigned-arm64.apk'
    check_file(unsigned, {'size': UNSIGNED_SIZE, 'sha256': UNSIGNED_SHA256})
    handoff = json.loads((source / 'unsigned-handoff.json').read_text())
    expected = {'schema': 1, 'repository': REPOSITORY, 'commit': SOURCE, 'version': VERSION,
                'run_id': str(RUN_ID), 'run_attempt': '1', 'unsigned_apk_sha256': UNSIGNED_SHA256,
                'required_certificate_sha256': CERTIFICATE, 'signature_verified': False,
                'certificate_pin_verified': False, 'status': 'unsigned_pending_local_signing',
                'ref': 'refs/heads/uberhar/hybrid-shaders', 'event': 'workflow_dispatch',
                'apk': unsigned.name}
    require(all(handoff.get(k) == v for k, v in expected.items()), 'Unsigned handoff identity differs.')
    require(manifest.get('schema') == 1 and manifest.get('assets') == ASSETS and
            manifest.get('repository') == REPOSITORY and manifest.get('version') == VERSION and
            manifest.get('certificate_sha256') == CERTIFICATE and manifest.get('notes_sha256') == NOTES_SHA256 and
            manifest.get('commit') == SOURCE and manifest.get('run_id') == RUN_ID and
            manifest.get('run_attempt') == 1 and manifest.get('release_id') == RELEASE_ID and
            manifest.get('unsigned_apk') == {'name': unsigned.name, 'size': UNSIGNED_SIZE, 'sha256': UNSIGNED_SHA256},
            'Public transfer manifest differs from the verified build.')
    patch = transfer / 'signed-apk.patch.zst'
    patch_info = manifest.get('patch', {})
    require(patch_info == {'name': patch.name, 'size': 147051,
                          'sha256': '89e3d86a810e154e7edd67d88bc5744843ee88e1e63c75938692d7db6ecc8895'},
            'Public patch metadata is invalid.')
    check_file(patch, patch_info)
    output.mkdir(parents=True, exist_ok=False)
    command(['zstd', '--decompress', '--patch-from=' + str(unsigned), str(patch), '-o', str(output / APK)])
    for name in ASSETS:
        if name != APK:
            shutil.copyfile((source if name == SYMBOLS else transfer) / name, output / name)
        check_file(output / name, ASSETS[name])
    signature = command([str(build_tools / 'apksigner'), 'verify', '--verbose', '--print-certs',
                         str(output / APK)]).decode()
    signers = re.findall(r'^Signer #(\d+) certificate SHA-256 digest: ([0-9a-fA-F]+)$', signature, re.M)
    require(signers == [('1', CERTIFICATE)], 'Reconstructed APK permanent signer differs.')
    package = command([str(build_tools / 'aapt'), 'dump', 'badging', str(output / APK)]).decode()
    identity = re.search(r"^package: name='org\.uberhar\.uberhar_emu' versionCode='([0-9]+)' versionName='0\.1\.59-a'", package, re.M)
    require(identity and int(identity.group(1)) > 34441416,
            'Reconstructed APK package or version differs.')
    command([str(build_tools / 'zipalign'), '-c', '-P', '16', '4', str(output / APK)])
    return output


def upload_missing(github, output):
    # CodexAstraUlt-2: Recovery accepts matching existing assets but never replaces
    # or deletes one. Every upload is followed by immutable-ID and digest checks.
    for name, expected in ASSETS.items():
        check_file(output / name, expected)
    existing = inspect_draft(github)
    for name in ASSETS:
        if name in existing:
            continue
        current = inspect_draft(github)
        require({n: a['id'] for n, a in current.items()} == {n: a['id'] for n, a in existing.items()},
                'Draft assets changed before upload.')
        github.upload(output / name)
        after = inspect_draft(github)
        require(set(after) == set(existing) | {name} and
                all(after[n]['id'] == a['id'] for n, a in existing.items()),
                'Upload did not add exactly the intended asset.')
        existing = after
        print(f'Verified uploaded asset: {name}', flush=True)
    final = inspect_draft(github)
    require(set(final) == set(ASSETS) and
            {n: a['id'] for n, a in final.items()} == {n: a['id'] for n, a in existing.items()},
            'Final private draft asset set differs.')
    print(json.dumps({'status': 'verified_assets_uploaded_draft_unpublished', 'release_id': RELEASE_ID,
                      'asset_ids': {n: a['id'] for n, a in final.items()}}, indent=2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--verify-run-only', action='store_true')
    parser.add_argument('--source', type=Path, default=Path('unsigned-handoff'))
    parser.add_argument('--transfer', type=Path, default=Path('tools/uberhar/release-transfer-059a'))
    parser.add_argument('--output', type=Path, default=Path('verified-release-assets'))
    parser.add_argument('--build-tools', type=Path)
    args = parser.parse_args()
    github = GitHub()
    verify_run(github)
    if args.verify_run_only:
        print('Original build identity, attempt and required CI gates verified.')
        return
    require(args.build_tools is not None, 'Android build-tools path is required.')
    prepare_assets(args.source, args.transfer, args.output, args.build_tools)
    verify_run(github)
    upload_missing(github, args.output)


if __name__ == '__main__':
    # CodexAstraUlt-2: Preserve bounded tool diagnostics for any remaining delivery
    # failure; command arguments contain no credentials or signing material.
    try:
        main()
    except subprocess.CalledProcessError as error:
        for output in (error.stdout, error.stderr):
            if output:
                print(output.decode(errors='replace')[-16000:] if isinstance(output, bytes)
                      else output[-16000:], file=sys.stderr)
        print(f'Draft upload stopped: tool exited with status {error.returncode}.', file=sys.stderr)
        sys.exit(1)
