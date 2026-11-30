<!-- CodexAstraUlt-2: Owner-authorized permanent release identity replaces the unavailable development key. -->
# Permanent Uberhar release signing

The owner authorized a new permanent key after the original development key was
unavailable for the .59 build. Main releases now require two encrypted repository
Actions secrets and do not use a signing-key cache:

- `UBERHAR_RELEASE_KEYSTORE_B64`: canonical single-line base64 of the release keystore.
- `UBERHAR_RELEASE_KEYSTORE_PASSWORD`: the same private password for the store and key.

The release alias is `uberharrelease`. The generated key is RSA-4096 with a
100-year certificate. Its pinned public SHA-256 fingerprint is:

```text
dd280f8502cda5f76f77f0db0e15028779af3fa83d6e9da0fa3f1634c3af7bc8
```

Private files, passwords and backups must never be committed or uploaded as
public build artifacts. Keep a protected owner backup independently of GitHub.
Certificate validity does not guarantee durability: the private key and its
password must survive cloud-workspace deletion and repository changes.

## Installation transition

<!-- CodexAstraUlt-2: A new certificate cannot authenticate an update to the old app; do not imply automatic data preservation. -->
The main package remains `org.uberhar.uberhar_emu`. Android will reject a direct
update from old-signed .58 or earlier to the new-signed .59. It also cannot install
alongside that old main app under the same package. Back up and verify saves and
user data before any owner-chosen reinstall. Uninstalling can delete app-private
data. No automatic migration, uninstall or device operation is part of this
change. Earlier release assets are preserved. Uberhar Precompiled remains a
separate app/branch and is not re-signed here.

## Provision once, reuse for every future build

<!-- CodexAstraUlt-2: Feed prepared secrets directly into the GitHub CLI without displaying them or embedding values in arguments. -->
The private provisioning bundle contains `github-actions-secrets.env`, the
password-protected `uberhar-release.p12`, its password file and public certificate.
With an authenticated GitHub CLI authorized to manage this repository's Actions
secrets, run from the trusted directory holding the bundle:

```bash
set +x
set -euo pipefail
gh secret set --repo RegiRex/uberhar --env-file github-actions-secrets.env
gh workflow run uberhar-alpha.yml --repo RegiRex/uberhar --ref uberhar/hybrid-shaders
```

Alternatively, add the two named secrets through [Actions secrets settings](https://github.com/RegiRex/uberhar/settings/secrets/actions),
then dispatch **Uberhar ARM64 prerelease** on `uberhar/hybrid-shaders`.
Keep the secret file private; do not paste its contents into chat or an issue.
A successful CLI upload establishes provisioning; source publication alone does
not. Confirm the hosted build's preflight and final APK certificate gate succeed
before treating a release as delivered.

<!-- CodexAstraUlt-2: A confirmed integration permission limit can use a private local signer without weakening final validation. -->
If repository-secrets access is unavailable, the explicit
[unsigned build handoff](UBERHAR_OFFLINE_SIGNING.md) runs the compilation and
unsigned-content gates in Actions. A local signer must then complete signature,
certificate, package and provenance validation before draft-first publication.
That handoff never stores the key in public workflow inputs or artifacts.

Main preflight requires both release secrets even when a local cached keystore
exists. It verifies the exact release pin and a usable matching private key before
atomic mode-0600 installation. Invalid secrets fail closed, with no regeneration
or cache fallback. Gradle receives the same alias/password used by preflight;
final APK verification checks the signature and release pin again. Existing
Android, shader, package and publication gates remain mandatory.

Historical trusted comparison PRs keep `UBERHAR_SIGNING_KEYSTORE_B64`, the
`androiddebugkey` alias, the original development pin and restore-only legacy cache.
Their helper scripts come from the immutable trusted base, while their application
source and certificate pin remain those of the exact comparison head. The new
release secrets do not re-sign those branches.

## Original .59 failure

<!-- CodexAstraUlt-2: Retain the observed cause as history; old-key recovery is no longer the owner's chosen release path. -->
[Run 46226053633](https://github.com/RegiRex/uberhar/actions/runs/46226053633),
source `d5cce31a4af56dcc58e19204f4b3298298b19a9d`, compiled Android ARM64 and passed
the shader job. The signing cache reported a miss. The old workflow generated a
random replacement key, and the final approved-certificate check correctly
rejected it. APK upload and release publication were skipped. Cache eviction is
possible, but the cause of the missing entry was not established.

The old development certificate fingerprint remains in its historical pin file:
`078cba1dd4b9f194d2f34b687a0440f7a706eeb7df294444e40315be1f65207c`.
An APK or public certificate cannot reconstruct its private key. The owner chose
the new permanent key rather than waiting for recovery. The retired automatic
key-generation block is preserved in [the signing archive](reference/retired/signing-cache-key-generation/README.md).
