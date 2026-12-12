# borrowed crypto

these are the small public-domain implementations by [Brad Conte](https://github.com/B-Con/crypto-algorithms), not a new crypto library. the upstream readme explicitly dedicates the code to the public domain. see `LICENSE` for the upstream statement. the rest of wmadecrypt retains its existing licenses.

upstream: https://github.com/B-Con/crypto-algorithms

original git blob IDs (before local adaptation):

| file | upstream blob |
| --- | --- |
| sha1.c | `2f9622d437954a77cf82059c4607289ff0a3cbcb` |
| sha1.h | `f32bb7c04de1850bed8858efa48825ca9c045897` |
| sha256.c | `eb9c5c0733e7a6234998e1dff49300c4b58e7d71` |
| sha256.h | `7123a30dd49628d6ca15345c33968c50ca328cb7` |
| des.c | `d20db6f137c61df5ddde85c1702b7a95e50a6a14` |
| des.h | `1503772a2b5906b469f318d86d41742e090dfc7d` |
| README.md (license statement) | `64eafd26b051bb2d40b10bdbf4f0e7da0bd2da99` |

local changes: fixed-width types, shared type header and corrected header guards; unsigned casts before shifts in the digest and DES code to avoid signed-shift undefined behavior; size_t for the sha256 update loop; standard string.h; private internal helpers; removed unused triple-DES functions and decorative section comments. the actual compression rounds, tables, permutations and key schedule are the upstream implementations. `crypto.c` and `crypto.h` are the tiny local glue and known-answer tests. there is no upstream build system or dependency to install.

upstream warns that the implementations are not hardened against side channels. that is fine for this offline recovery utility, where the key is derived from public inputs and the recovered seed; do not use this code for new security systems. DES and SHA-1 are here because the old format is, well, old.
