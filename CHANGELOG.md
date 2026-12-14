# Changelog

All notable changes to this project are documented in this file. The
format is [Keep a Changelog](https://keepachangelog.com/en/2.0.0/).

## [Unreleased]

## [0.1.0] - 2026-12-14

First release: awardpack packs a payload together with an
existing Award BIOS 4.5x chain member's identity into a fresh,
`-lh5-` compressed member blob, and expands or verifies members
standing alone.

### Added

- **`awardpack`, a Linux command-line packer for Award BIOS 4.5x
  firmware images:** it packs a payload together with an existing BIOS
  chain member's identity into a fresh, Award-compatible `-lh5-` member
  blob. Three verbs — `rebuild`, `verify`, `expand` — with exit codes
  0/1/2/3 (OK, usage, parse/verify failure, refusal) and the summary
  line on stderr; every build self-verifies (expand + byte-compare +
  CRC) before it is written or emitted.
- **The LZH engine, vendored byte-identical from the Award BIOS
  Editor's Codeberg mirror at commit `8159a66a076d`, carries two
  corrections:** the decoder's zero-fill loops are restored to their
  original iteration counts, and decoder input counts are clamped
  against the arrays they index.
- **Releases ship a static Linux x86_64 binary** built with musl, plus
  a `SHA256SUMS` checksums file.

[Unreleased]: https://github.com/nradchenko/awardpack/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/nradchenko/awardpack/releases/tag/v0.1.0
