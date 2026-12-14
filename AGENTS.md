# AGENTS.md

Guidance for coding agents working in this repository.

## What this is

awardpack is a Linux CLI that packs a payload together with an existing
Award BIOS 4.5x chain member's identity into a fresh `-lh5-` member blob,
and verifies or expands members standing alone. Two layers: `awardpack.cpp`
(wrapper + CLI) around `lzh/` (LZH engine vendored from the Award BIOS
Editor). The README is the front door; read it first.

## Commands

    make            # build/awardpack (g++ -std=c++11 -O2 -Wall)
    make test       # python3 -m unittest discover -s tests -v
    make clean

A single test:

    python3 -m unittest tests.test_synthetic.TestSynthetic.test_refusal -v

`AWARDPACK_BIN` points the suite at a specific binary (default
`build/awardpack`). The static musl build, as the release workflow does it:

    docker build -t awardpack-musl .
    docker run --rm -v "$PWD:/src" -w /src awardpack-musl sh -c \
      'make CXXFLAGS="-std=c++11 -O2 -static -Wall" && strip build/awardpack'

## The vendored engine is near-frozen

`lzh/` is byte-identical to upstream commit `8159a66a076d` except exactly
two functional commits — the restored decode loop conditions and the
decoder input clamps. That is this repo's provenance story, told by the
history and the README. Any further edit to `lzh/` is a third patch: it
needs a full re-run of the verification corpus (maintainer-local; the
corpus is vendor firmware and is never committed here), plus README
Provenance and CHANGELOG updates. The engine's compiler warnings (the
MSVC pragma, `flags` maybe-uninitialized, the maketbl sequence point) are
upstream's and stay.

## The CLI contract is frozen

Verbs (`rebuild`/`verify`/`expand`), exit codes 0/1/2/3, summary line on
stderr with member/payload bytes on stdout — downstream tools drive this
CLI as a subprocess. Any change needs a version bump and a README note.

## Engine facts the wrapper depends on

Non-obvious engine behaviors that shaped the wrapper; each one is silent
failure if ignored:

- `putbits` caps packed bytes at the INPUT size and ignores `outbufsize`
  (io.cpp) — the rebuild output buffer must be `headerLen + originalSize`
  bytes; a smaller buffer is an out-of-bounds write, not a refusal.
- `lzhExpand` computes the CRC but never compares it (lzh.cpp) — the
  wrapper compares its retcrc against the stored field.
- The store fallback is disabled; the engine truncates silently instead of
  failing — hence the refusal gates on `unpackable` and
  `packedSize >= payloadSize`.
- The engine clamps silently on expand overflow and encode truncation —
  the exact-size verify buffer and the build self-verification (expand +
  byte-compare + CRC) exist to catch exactly that. Never call the engine
  raw; go through the wrapper's functions, which self-verify every build
  before it is written or emitted.

Member geometry: `hsize = 25 + nameLen`, the header spans `hsize + 2`
bytes, and a member argument must be exactly `hsize + 2 + packedSize`
bytes — over- and under-length are both rejected.

## Tests and releases

The in-repo suite is synthetic only: generated data, no vendor firmware
ever. The factory-member corpus gates run in the maintainer's environment.

Releases: a pushed `vX.Y.Z` tag fires `.github/workflows/release.yml`,
which builds the static musl binary in the Alpine environment defined by
the root `Dockerfile`, gates on `ldd` reporting no dynamic interpreter,
runs the suite against that exact binary, and attaches it with
`SHA256SUMS`. The container runs as root, so `build/` and its artifacts
are root-owned — produce release artifacts inside the container; host
steps only read them. CHANGELOG.md follows Keep a Changelog; the version
heading is cut at tag time.
