# Retired signing-cache replacement-key generation

<!-- CodexAstraUlt-2: Preserve the exact retired workflow step and its historical attribution outside executable/build/package inputs. -->

Origin: `d5cce31a4af56dcc58e19204f4b3298298b19a9d`, `.github/workflows/uberhar-alpha.yml`. `prepare-development-signing-key.yml.txt` preserves the entire removed `Prepare development signing key` step, including its original comments. It was extracted verbatim from the matching block in local HEAD `fc15f0620e65601b72159264827083d13baf04c3` and checked against the removed workflow diff. Its SHA-256 is `436b25a1d197d457bda45ce1f6b39feaf3f0545148407869db7da42e649f6ce3`. Original repository contributors' copyright and GPLv2-or-later terms remain applicable; `license.txt` preserves the repository license text.

The old main-branch path generated an unrelated private key whenever the Actions signing cache was missing. That replacement cannot match the approved certificate or update an installation signed by the original key, so the retained final APK certificate gate correctly rejected publication. The replacement preflight recovers the approved key from the encrypted repository secret or existing cache, verifies its pinned certificate and matching usable private key, and never generates a production replacement.

Historical dependencies were the `uberhar-development-signing-v1` Actions cache, `$HOME/.android/debug.keystore`, `$JAVA_HOME_17_X64/bin/keytool`, `$GITHUB_REF`, alias `androiddebugkey`, store/key password `android`, `tools/uberhar/development-certificate.sha256`, and the final APK signature gate. Restoring any historical integration would require reviewing those workflow, Gradle signing and certificate dependencies together with current regression tests. This text archive is for inspection and is not a runnable workflow.

Do not restore random key generation or the branch-specific gap in certificate validation. A missing cache requires recovery of the existing approved private key, now through the repository Actions secret `UBERHAR_SIGNING_KEYSTORE_B64` or the approved cache. Preserve the approved certificate pin, application identity and final APK signature gate.
