<!-- CodexAstraUlt-2: Preserve all publication gates when CI cannot read the owner's permanent signing key. -->
# Unsigned build handoff and local signing

The normal release workflow uses encrypted Actions signing secrets. When the
GitHub integration cannot manage those secrets, a maintainer may dispatch
`uberhar-alpha.yml` on `uberhar/hybrid-shaders` with `offline_signing=true`.
This explicit mode is accepted only for the trusted repository and main branch.
It never receives a private signing key or password.

The same shader, ARM64 contract, Kotlin, Android unit, native-library, application
identity, manifest and alignment checks run. Gradle explicitly produces an
unsigned release APK. A distinct `uberhar-VERSION-unsigned-handoff-arm64` artifact
contains the unsigned APK, checksum, symbols and validation evidence. Its
`unsigned-handoff.json` binds the repository, source commit, run/attempt, version,
unsigned APK hash and required public certificate. Signature and certificate-pin
verification remain false and explicitly pending. The automatic publisher cannot
run in this mode; a successful handoff is not a published or installable release.

## Local completion requirements

<!-- CodexAstraUlt-2: Signing is a separate required gate, never inferred from unsigned CI success. -->
Before signing, verify the Actions run is the expected manual main run, with the
exact source SHA/attempt and successful Android and shader jobs. Verify artifact
identity/digest and the unsigned manifest/checksum. Preserve the input artifact.
Use the protected permanent keystore and password outside Git; never pass private
values as command arguments or publish them in logs/artifacts.

`tools/uberhar/finalize_unsigned_apk.py` enforces this boundary. Supply raw REST
run and attempt-specific jobs JSON, the expected commit's Git commit and recursive
tree JSON, and the expected run/attempt/commit/version. It verifies local validator
and pin files against the published source, uses the private password through an
environment variable, and creates a new output directory atomically only after
all validation passes. Its CLI help lists the explicit input/tool paths.

Sign a separate output using Android build-tools 35.0.0 and the permanent
`uberharrelease` alias. Confirm all original APK payload entries are unchanged.
Re-run native/ABI/dependency, package/version/label/test-only, merged-manifest,
alignment, APK-signature and exact release-certificate-pin checks. Create fresh
signed checksums and a validation archive containing actual signature evidence,
the source/run/attempt identity and unsigned-to-signed hashes. Keep matching native
symbols and Android mapping. An unsigned/pending validation archive is never the
final release validation archive.

Only after every gate passes, create a draft release using the existing immutable
version/tag rules, upload the signed APK and its matching evidence, then publish
the draft. Preserve previous assets. This route keeps the key local; it does not
claim to have provisioned GitHub Actions secrets. A protected independent owner
backup remains necessary. The [permanent signing guide](UBERHAR_SIGNING_RECOVERY.md)
documents the key's fingerprint and installation transition.
