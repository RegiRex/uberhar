<!-- CodexAstraUlt-2: Explain the actual .59 publication failure and recovery without rotating app identity. -->
# Recovering the Uberhar development signing key

## Why 0.1.59 was not published

[Run 46226053633](https://github.com/RegiRex/uberhar/actions/runs/46226053633),
for source `d5cce31a4af56dcc58e19204f4b3298298b19a9d`, compiled the Android ARM64
app and passed the shader job. The Android job passed the ARM64 contracts,
log-export tests and package checks, then failed the **approved signing
certificate** check. APK upload and release publication did not run.

The signing cache restore reported `Cache not found for input keys:
uberhar-development-signing-v1`. The old workflow generated a replacement key,
which could not match the approved certificate. The final gate correctly
prevented publishing an APK that could not update the existing installation.
Cache eviction is possible, but the available evidence does not establish why
the entry disappeared or rule out a surviving copy in another cache scope.

The public certificate pin remains:

```text
078cba1dd4b9f194d2f34b687a0440f7a706eeb7df294444e40315be1f65207c
```

No original private key was found in the accessible cloud workspace, and
inspected artifact metadata and upload configuration identified no key backup.
An APK and its public certificate cannot reconstruct
the private key. This repair does not itself recover that key or produce an APK.

## Repair behavior

<!-- CodexAstraUlt-2: Separate validated input handling from the still-required secret provisioning. -->
`prepare_signing_key.py` accepts `UBERHAR_SIGNING_KEYSTORE_B64` from an encrypted
repository Actions secret. If it is absent or empty, the existing signing cache
is the fallback. A nonempty invalid secret stops the job; it never falls back
silently or generates another identity. The helper checks the exact certificate
pin, private-key access and certificate-request signature before atomically
installing a private, mode-0600 keystore. Keytool output and encoded key material
are not printed. Invalid input leaves existing keystore bytes intact.

Preflight runs before Kotlin/NDK setup and compilation. Same-repository branch
trust checks, comparison cache restore-only behavior, shader checks and final
APK signature/certificate gates remain in place. Main retains its existing cache
save behavior. Trusted comparison PRs load the two new signing scripts from their
immutable base commit in a separate sparse checkout; the historical application
head and its certificate pin remain the build inputs. Missing base scripts fail
without falling back to the comparison head. Rendering, package identity and the
certificate pin are unchanged.

Validation: 23 tests using real disposable JKS/PKCS12 keystores passed locally on
Java 21, including a pinned certificate paired with an unrelated private key.
The 16 existing offline publication cases also passed. The production workflow
continues to use Java 17; the repaired workflow has not completed a hosted build
with the original key. Source compilation success above applies to the original
.59 run, not to a newly published APK.

## Supplying a recovered original key

<!-- CodexAstraUlt-2: Provision the existing identity directly into GitHub secrets without exposing it in chat or Git. -->
Recover the original `debug.keystore` from a trusted backup or surviving original
Actions cache. The existing workflow expects alias `androiddebugkey` and store
and key passwords `android`. A newly generated key, a certificate-only file or an
APK is not a substitute.

From the trusted computer holding that key, an authorized repository maintainer
can send canonical single-line base64 directly to the encrypted Actions secret:

```bash
set +x
set -euo pipefail
original_keystore=/path/to/original/debug.keystore
test -r "$original_keystore"
test -s "$original_keystore"
signing_key_b64="$(base64 < "$original_keystore" | tr -d '\r\n')"
test -n "$signing_key_b64"
printf '%s' "$signing_key_b64" |
  gh secret set UBERHAR_SIGNING_KEYSTORE_B64 --repo RegiRex/uberhar
unset signing_key_b64
```

Alternatively, use the repository's [Actions secrets settings](https://github.com/RegiRex/uberhar/settings/secrets/actions).
Do not commit the key, place it in build artifacts, or paste it into chat. Keep a
separate protected backup: Actions caches are disposable, and the encrypted
secret is a build input, not the only recovery copy.

Once the original secret is provisioned and this workflow repair is on
`uberhar/hybrid-shaders`, dispatch the existing **Uberhar ARM64 prerelease**
workflow. All existing validation must pass before a .59 download is published.
Rerunning the old failed workflow revision does not use this repair.

If no copy of the original private key survives, a compatible update under the
current identity cannot be signed. A separate application identity and explicit
data-migration plan would be a new decision. Do not change the pin, bypass the
signature gate or uninstall the working app as part of this repair.

The retired cache-miss generation block is preserved in
[the signing archive](reference/retired/signing-cache-key-generation/README.md).
