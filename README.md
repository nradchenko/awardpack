# awardpack

awardpack is a Linux command-line packer for Award BIOS 4.5x firmware images:
it packs a payload together with an existing BIOS chain member's identity
into a fresh, Award-compatible `-lh5-` compressed member blob. It exists so
the decompressed contents of Award BIOS images (the `original.tmp` runtime
and its siblings) can be edited and repacked on Linux, without the original
DOS/Windows tooling.

## Building

    make

C++11, no external dependencies; g++/make only. The binary lands in
`build/awardpack`. The test suite additionally needs python3 (`make test`).

## Usage

    awardpack rebuild OLD_MEMBER PAYLOAD [-o OUT]
    awardpack verify MEMBER
    awardpack expand MEMBER [-o OUT]

- Exit codes: 0 OK · 1 usage · 2 parse/verify failure · 3 refusal.
- The summary line goes to stderr; stdout carries only member/payload bytes.
- A member argument is a raw member blob: exactly `hsize + 2 + packedSize`
  bytes sliced at the member's offset in the image, with none of the
  surrounding container's trailing bytes (over- and under-length are both
  rejected). `hsize` is the member's first byte and equals 25 + nameLen;
  the header spans `hsize + 2` bytes; `packedSize` is the dword at offset
  7. `PAYLOAD` must be exactly the old member's `originalSize` bytes.
- `rebuild` preserves the member identity (name; dword@15, the load
  address or extension ID; originalSize), self-verifies every build
  (expand + byte-compare + CRC), and refuses incompressible payloads.
- `verify` = header parse + checksums + full expand + CRC-16/ARC check;
  works standalone on factory members (`-lh0-`/`-lh4-`/`-lh5-`).
- `expand` = `verify` plus the expanded payload written to OUT or stdout.

The verbs, exit codes and the stderr-summary contract are frozen: a
downstream tool drives this CLI as a subprocess.

### Example

Say you need to edit what your ROM's `original.tmp` runtime does: take
the member out of the image, unpack it, edit it, and pack it back.

    dd if=image.bin of=original.tmp.lzh bs=1 skip=$((0x20000)) count=74550
    awardpack expand original.tmp.lzh -o original.tmp
    # edit original.tmp
    awardpack rebuild original.tmp.lzh original.tmp -o original.tmp.new.lzh
    awardpack verify original.tmp.new.lzh

`dd` takes the member's offset and exact length from your walk of the
image; the rebuilt member's length will usually differ — putting it
back into the image is another tool's job.

## Provenance

The LZH engine is vendored from the Award BIOS Editor (Copyright 2002–2004
Michael Tedder; the engine itself was adapted from Haruhiko Okumura's "ar"
archiver), imported from the
[Codeberg git mirror](https://codeberg.org/KOLANICH-mirrors/awdbedit) at
commit `8159a66a076dde22aff00278c0a0410979cdc424`
([original project](https://sourceforge.net/projects/awdbedit/)). The
import is byte-identical to that commit; the functional changes this tree
carries on top are recorded in the git history and the
[changelog](CHANGELOG.md), one commit each.

A known limitation is documented rather than patched: the encoder's
malloc-retry failure path can dereference null under extreme memory
pressure — unreachable in normal one-shot CLI use.

Image-level work (container EOF byte, trailer checksum, compensators) is
out of scope by design: awardpack packs members; other tools place them.

## Tests

The synthetic suite (round-trip, determinism, refusal of incompressible
input) runs via `make test` and in CI. The factory-member corpus gates run
locally in the maintainer's environment; the corpus is vendor firmware and
is not redistributed.

## License

Copyright © 2026 Nikita Radchenko for this repository's own files; the
vendored LZH engine is Copyright 2002–2004 Michael Tedder, adapted from
Haruhiko Okumura's "ar" archiver (see [Provenance](#provenance)).

GPL-2.0-or-later — see [LICENSE](LICENSE). The vendored engine files keep
their original headers verbatim; files new to this repository carry SPDX
identifiers.
