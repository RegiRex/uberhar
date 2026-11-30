# Retired main-branch signing cache action

<!-- CodexAstraUlt-2: Preserve the retired cache step and its attribution outside executable workflow inputs. -->

Origin: `c5e207289ef65a2b90f6860bae2f93e52eef8f29`,
`.github/workflows/uberhar-alpha.yml`. The seven-line
`reuse-development-signing-key.yml.txt` contains the exact removed action step,
extracted from matching local HEAD `464416ee66f435b2d59b33cb7732c86d303b4463`.
Its SHA-256 is
`e4017db3bdb72a25a45b1e9393eef76b6718d3b38a8ef047b0d80ed3c2f343b6`.
Original attribution and GPLv2-or-later terms remain applicable; the existing
[license copy](../signing-cache-key-generation/license.txt) is retained unchanged.

The owner authorized a new permanent release identity after loss of the original
cached signing key. Main now requires durable encrypted repository secrets and
never restores or saves a signing cache. Historical comparison builds retain the
separate restore-only legacy cache, old credentials and certificate pin.

The retired step depended on `actions/cache@v5`, the main branch guard,
`uberhar-development-signing-v1`, `~/.android/debug.keystore` and the old signing
identity. Any restoration would require reviewing secret selection, Gradle
credentials, branch routing and final APK certificate validation together. This
archive is not a runnable workflow. Do not restore cache-only key dependence or
silently select the legacy key for new permanent releases.
