# Supplemental dependency notices

These upstream license texts supplement crates whose published archives
omit their workspace-level notices. Revisions come from the pinned crates'
.cargo_vcs_info.json files. Cargo.lock pins the crate versions and checksums. Trailing blank lines in
the copied license texts are normalized.

The builder also copies notices present in each crate, font license files,
FreeBSD /COPYRIGHT, native package license catalogs, and Rust stdlib attribution.
For hexf-parse 0.2.1, its pinned Cargo.toml declares CC0-1.0; that declaration
is retained in the bundle.

- accesskit-0.24.1: https://github.com/AccessKit/accesskit/tree/a55d3e1a18bb9ef0e4bccc9083fb13c3e0ad8969
- accesskit_atspi_common-0.18.1, accesskit_consumer-0.36.0, accesskit_unix-0.21.1: https://github.com/AccessKit/accesskit/tree/f40dfc01a0c0e76de535969f82fb35e19513737d
- accesskit_winit-0.32.2: https://github.com/AccessKit/accesskit/tree/1bbcf100942bac96c2c3a4a91cb67b0b20201a24
- ecolor-0.34.3, eframe-0.34.3, egui-0.34.3, egui-wgpu-0.34.3, egui-winit-0.34.3, egui_glow-0.34.3, emath-0.34.3, epaint-0.34.3: https://github.com/emilk/egui/tree/65cb282a198d2dd72b6ca2346cc73eba45b7a830
- gl_generator-0.14.0: https://github.com/rust-windowing/gl-rs/tree/ea503e8d5fb6d73c6030e6191ce738cd3bf3433e
- khronos_api-3.1.0: https://github.com/rust-windowing/gl-rs/tree/f150967b1c44ae888e6676f93f639ebc82771bdc
- profiling-1.0.18: https://github.com/aclysma/profiling/tree/8271551172eb6fa4cba47369aedd93790c623df9

- `freebsd-96841ea08dcf/OpenSSL-LICENSE.txt`: Apache-2.0, exact FreeBSD
  15.1 source revision `96841ea08dcf`,
  https://github.com/freebsd/freebsd-src/blob/96841ea08dcf/crypto/openssl/LICENSE.txt.
  Applies to the base libssl/libcrypto used by the sample's bundled fetch client.
- `freebsd-96841ea08dcf/fetch-LICENSE.txt` and `libfetch-LICENSE.txt`: unchanged
  BSD-3-Clause headers from `usr.bin/fetch/fetch.c` and `lib/libfetch/common.c`
  at the same exact FreeBSD source revision. Certificate roots come from the
  build host's FreeBSD base trust store, derived from Mozilla NSS; see
  https://github.com/freebsd/freebsd-src/blob/96841ea08dcf/secure/caroot/README.
- `freebsd-96841ea08dcf/Mozilla-MPL-2.0.txt`: Mozilla certificate-root license,
  unmodified MPL-2.0 text from SPDX license-list-data v3.27.0,
  https://github.com/spdx/license-list-data/blob/v3.27.0/text/MPL-2.0.txt.
