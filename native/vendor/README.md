# Cryptography and QR encoding dependencies

Upstream sources are preserved without local modifications. These libraries
provide standard primitives; mnOS's authentication flow, storage integration,
account policy and GUI are original C/C++ code.

| Component | Version | Upstream | License |
| --- | --- | --- | --- |
| Monocypher | 4.0.3 | https://github.com/LoupVaillant/Monocypher/releases/tag/4.0.3 | Dual BSD-2-Clause / CC0; see `monocypher/LICENCE.md` |
| QR Code Generator | 1.8.0 | https://github.com/nayuki/QR-Code-generator/tree/v1.8.0/c | MIT, embedded in source/header |

The Monocypher 4.0.3 release archive has SHA-256
`8cc9bc341a66249016db9bd70e9142d8d0aef9945973744b1ac05dbc55d8ee66`.
Its release notes cover a timing leak in EdDSA and Ed25519 signing. The native
authentication code uses ChaCha20, authenticated encryption and secure erasure.
It does not sign messages. The kernel linker discards unreferenced algorithms.

Run `sh native/vendor/verify.sh` from the source repository to check the five
files in `native/vendor/SHA256SUMS`. The installer also includes this list as
`licenses/THIRD_PARTY.sha256` for comparison with the source distribution.
