//
// awardpack - Award chain-member packer (wrapper + CLI)
//
// Turns a payload plus an existing chain member's identity into a fresh,
// Award-compatible -lh5- member blob, using the LZH engine vendored from
// the Award BIOS Editor (lzh/ - see README.md for provenance).
//
// SPDX-License-Identifier: GPL-2.0-or-later
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of the GNU General Public License as published by the Free
// Software Foundation; either version 2 of the License, or (at your option)
// any later version. See the file headers under lzh/ for the full notice.
//

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "lzh/lzh.h"
#include "lzh/lzhEngine/lzhEngine.h"  // extern bool unpackable

static std::string hex16(uint16_t v) {
    char b[8];
    snprintf(b, sizeof b, "0x%04x", v);
    return b;
}

namespace awardpack {

// Refusal: the engine cannot produce a valid member for this input
// (payload size wrong, payload incompressible, packed >= payload).
// Mapped to exit code 3; everything else that throws maps to 2.
struct Refusal : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct MemberIdentity {          // everything rebuild preserves
    std::string name;            // e.g. "original.tmp"
    uint32_t    dword15;         // bytes [15..18]: load addr / ext-ID
    uint32_t    originalSize;    // rebuild refuses a size change
};

struct VerifyResult {
    MemberIdentity identity;
    uint32_t       packedSize;
    uint16_t       crc16;        // stored == computed field
};

static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint16_t rd16(const uint8_t* p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

// Header geometry: hsize = 25 + nameLen, header occupies
// hsize+2 bytes, stream at hsize+2.  [0] hsize, [1] headerSum over
// [2, 2+hsize), [2..6] method, [7..10] packedSize, [11..14] originalSize,
// [15..18] identity dword, [19] 0x20, [20] 0x01, [21] nameLen, name,
// CRC-16/ARC, 0x20, 16-bit extended-header size (0x0000).
static const size_t OFF_METHOD      = 2;
static const size_t OFF_PACKED      = 7;
static const size_t OFF_ORIG        = 11;
static const size_t OFF_IDENT       = 15;
static const size_t OFF_NAMELEN     = 21;
static const size_t OFF_NAME        = 22;

// Validate an existing member blob: hsize/name/method/headerSum/size fields
// must all agree. Throws std::runtime_error on any mismatch.
MemberIdentity parse(const uint8_t* member, size_t len) {
    if (len < OFF_NAMELEN + 1)
        throw std::runtime_error("member too short for a level-1 header");

    const uint8_t hsize = member[0];
    const uint8_t nameLen = member[OFF_NAMELEN];

    if (nameLen == 0)
        throw std::runtime_error("empty member name");
    if ((size_t)hsize != 25u + nameLen)
        throw std::runtime_error("hsize " + std::to_string(hsize) +
                                 " != 25 + nameLen " + std::to_string(nameLen));

    // header spans hsize+2 bytes: through the 16-bit extended-header size
    const size_t headerLen = (size_t)hsize + 2;
    if (len < headerLen)
        throw std::runtime_error("member shorter than its " +
                                 std::to_string(headerLen) + "-byte header");

    // method must be in the engine's decode set (lzh.cpp:113); anything
    // else is reported as unsupported so gates can record it as skipped
    if (memcmp(member + OFF_METHOD, "-lh", 3) != 0 || member[6] != '-' ||
        (member[5] != '0' && member[5] != '4' && member[5] != '5')) {
        char m[6] = {0};
        memcpy(m, member + OFF_METHOD, 5);
        throw std::runtime_error("unsupported method '" + std::string(m) +
                                 "' (engine decode set: -lh0-/-lh4-/-lh5-)");
    }

    // headerSum = sum8 over [2, 2+hsize) - includes the identity dword
    if (lzhCalcSum(const_cast<uint8_t*>(member + 2), hsize) != member[1])
        throw std::runtime_error("headerSum mismatch");

    const uint32_t packedSize = rd32(member + OFF_PACKED);
    const uint32_t originalSize = rd32(member + OFF_ORIG);

    // exact-length input contract: hsize+2+packedSize, no trailing
    // container EOF/CB bytes, no truncation
    const size_t expect = headerLen + packedSize;
    if (len != expect)
        throw std::runtime_error("member length " + std::to_string(len) +
                                 " != hsize+2+packedSize = " + std::to_string(expect));

    // stored members (-lh0-) must be size-matched: lzhExpand's store path
    // memcpys min(DICSIZ, remaining) bytes straight from the stream with
    // no stream bound, so originalSize > packedSize would over-read
    if (member[OFF_METHOD + 3] == '0' && originalSize != packedSize)
        throw std::runtime_error("-lh0- member with originalSize " +
                                 std::to_string(originalSize) + " != packedSize " +
                                 std::to_string(packedSize) + " (store over-read)");

    // sanity cap before the exact-originalSize verify allocation: a
    // header-controlled 4 GiB vector is not acceptable
    if (originalSize > 16u * 1024 * 1024)
        throw std::runtime_error("originalSize " + std::to_string(originalSize) +
                                 " exceeds the 16 MiB sanity cap");

    MemberIdentity id;
    id.name.assign(reinterpret_cast<const char*>(member + OFF_NAME), nameLen);
    id.dword15 = rd32(member + OFF_IDENT);
    id.originalSize = originalSize;
    return id;
}

// Pack payload and rebuild the member with the given identity.
// `payload` must point at identity.originalSize bytes (the CLI enforces
// the file size and maps a mismatch to a refusal before calling).
// Throws Refusal on: engine sets `unpackable`; packedSize >= payloadSize.
// Throws std::runtime_error if the internal round-trip check fails.
// Before returning, the output is expanded again and byte-compared +
// CRC-checked.
std::vector<uint8_t> rebuild(const MemberIdentity& id, const uint8_t* payload) {
    if (id.name.empty() || id.name.size() > 230)
        throw std::runtime_error("name length " + std::to_string(id.name.size()) +
                                 " out of bounds (hsize = 25 + nameLen <= 255)");
    if (id.originalSize == 0)
        throw Refusal("originalSize is 0: an empty member has nothing to pack");

    const size_t hsize = 25 + id.name.size();
    const size_t headerLen = hsize + 2;

    // Buffer sizing is the wrapper's job: putbits caps packed bytes at the
    // INPUT size and ignores outbufsize for encoding, so the stream area
    // must hold a full payloadSize worst case.
    std::vector<uint8_t> out(headerLen + id.originalSize);

    uint32_t usedsize = 0;
    lzhErr r = lzhCompress(id.name.data(), (uint32_t)id.name.size(),
                           const_cast<uint8_t*>(payload), id.originalSize,
                           out.data(), id.originalSize, &usedsize);
    if (r != LZHERR_OK)  // lzhCompress has no error path today; stay safe
        throw std::runtime_error("lzhCompress failed");

    // refusal gates - the engine silently truncates instead of failing
    if (unpackable)
        throw Refusal("payload incompressible: engine set unpackable "
                      "(store fallback disabled - output would truncate)");
    const uint32_t packedSize = rd32(out.data() + OFF_PACKED);
    if (packedSize >= id.originalSize)
        throw Refusal("packedSize " + std::to_string(packedSize) +
                      " >= payloadSize " + std::to_string(id.originalSize));

    // identity dword first, headerSum after: the sum region [2, 2+hsize)
    // includes the identity dword
    out[OFF_IDENT]     = (uint8_t)(id.dword15);
    out[OFF_IDENT + 1] = (uint8_t)(id.dword15 >> 8);
    out[OFF_IDENT + 2] = (uint8_t)(id.dword15 >> 16);
    out[OFF_IDENT + 3] = (uint8_t)(id.dword15 >> 24);
    out[1] = lzhCalcSum(out.data() + 2, (uint32_t)hsize);

    if (usedsize != headerLen + packedSize)
        throw std::runtime_error("engine usedsize " + std::to_string(usedsize) +
                                 " != hsize+2+packedSize " +
                                 std::to_string(headerLen + packedSize));

    // self-verification: expand our own output into an exact-size buffer
    // and byte-compare + CRC-check it
    std::vector<uint8_t> check(id.originalSize);
    uint16_t retcrc = 0;
    lzhErr e = lzhExpand(reinterpret_cast<lzhHeader*>(out.data()),
                         check.data(), id.originalSize, &retcrc);
    if (e != LZHERR_OK)
        throw std::runtime_error("self-check expand failed (" + std::to_string(e) + ")");
    if (memcmp(check.data(), payload, id.originalSize) != 0)
        throw std::runtime_error("self-check byte compare failed");
    const uint16_t stored = rd16(out.data() + OFF_NAME + id.name.size());
    if (retcrc != stored)
        throw std::runtime_error("self-check CRC mismatch");

    out.resize(usedsize);
    return out;
}

// expand = parse (headerSum and all header fields) + expand into an exact
// originalSize buffer (lzhExpand clamps silently on overflow - any
// shortfall comes out as wrong bytes) + compare the engine's retcrc
// against the stored CRC field (lzhExpand computes it but never compares).
// Returns the payload; optionally fills the VerifyResult. verify() is a
// thin wrapper over this, so the decode path has exactly one owner.
std::vector<uint8_t> expand(const uint8_t* member, size_t len,
                            VerifyResult* vr = nullptr) {
    MemberIdentity id = parse(member, len);
    const uint32_t packedSize = rd32(member + OFF_PACKED);

    std::vector<uint8_t> out(id.originalSize);
    uint16_t retcrc = 0;
    lzhErr e = lzhExpand(reinterpret_cast<lzhHeader*>(const_cast<uint8_t*>(member)),
                         out.data(), id.originalSize, &retcrc);
    if (e != LZHERR_OK)
        throw std::runtime_error("expand failed (" + std::to_string(e) + ")");

    const uint16_t stored = rd16(member + OFF_NAME + id.name.size());
    if (retcrc != stored)
        throw std::runtime_error("CRC mismatch: stored " + hex16(stored) +
                                 ", computed " + hex16(retcrc));

    if (vr) {
        vr->identity = id;
        vr->packedSize = packedSize;
        vr->crc16 = stored;
    }
    return out;
}

VerifyResult verify(const uint8_t* member, size_t len) {
    VerifyResult v;
    expand(member, len, &v);
    return v;
}

} // namespace awardpack

// ---------------------------------------------------------------- CLI ----

static std::vector<uint8_t> readFile(const char* path) {
    std::ifstream f(path, std::ios::binary);
    if (!f)
        throw std::runtime_error(std::string("cannot open ") + path);
    f.seekg(0, std::ios::end);
    std::streamoff n = f.tellg();
    f.seekg(0);
    if (n < 0)
        throw std::runtime_error(std::string("cannot size ") + path);
    std::vector<uint8_t> buf((size_t)n);
    if (n > 0)
        f.read(reinterpret_cast<char*>(buf.data()), n);
    if (!f && !f.eof())
        throw std::runtime_error(std::string("read error on ") + path);
    return buf;
}

static void writeFile(const char* path, const std::vector<uint8_t>& data) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f)
        throw std::runtime_error(std::string("cannot create ") + path);
    f.write(reinterpret_cast<const char*>(data.data()), (std::streamsize)data.size());
    if (!f)
        throw std::runtime_error(std::string("write error on ") + path);
}

static int usage() {
    std::cerr <<
        "usage: awardpack rebuild OLD_MEMBER PAYLOAD [-o OUT]\n"
        "       awardpack verify MEMBER\n"
        "       awardpack expand MEMBER [-o OUT]\n"
        "\n"
        "  rebuild  pack PAYLOAD into a fresh member preserving OLD_MEMBER's\n"
        "           identity (name, dword@15, originalSize); summary line on\n"
        "           stderr; output to OUT or stdout\n"
        "  verify   parse + expand + CRC-check an existing member blob\n"
        "  expand   verify's checks plus the expanded payload, to OUT or\n"
        "           stdout (summary on stderr)\n"
        "\n"
        "exit codes: 0 OK, 1 usage, 2 parse/verify failure, 3 refusal\n";
    return 1;
}

static std::string hex8(uint8_t v) {
    char b[8];
    snprintf(b, sizeof b, "0x%02x", v);
    return b;
}

// Member names are raw bytes: Award's packer pads short names to 12 bytes
// with junk (e.g. "FOX1.BMP" + 00 e5 5d cb). Escape non-printables so the
// summary line stays readable in audit logs.
static std::string esc(const std::string& s) {
    std::string o;
    char b[8];
    for (unsigned char c : s) {
        if (c >= 0x20 && c < 0x7f) o += (char)c;
        else { snprintf(b, sizeof b, "\\x%02x", c); o += b; }
    }
    return o;
}

int main(int argc, char** argv) {
    if (argc < 2)
        return usage();
    const std::string cmd = argv[1];

    try {
        lzhInit();  // CRC table, once

        if (cmd == "verify") {
            if (argc != 3)
                return usage();
            std::vector<uint8_t> member = readFile(argv[2]);
            awardpack::VerifyResult v = awardpack::verify(member.data(), member.size());
            std::cerr << "verify OK " << esc(v.identity.name)
                      << ": orig=" << v.identity.originalSize
                      << " packed=" << v.packedSize
                      << " crc16=" << hex16(v.crc16)
                      << " headerSum=" << hex8(member[1])
                      << std::endl;
            return 0;
        }

        if (cmd == "expand") {
            // awardpack expand MEMBER [-o OUT]
            const char* outPath = nullptr;
            if (argc == 5 && strcmp(argv[3], "-o") == 0)
                outPath = argv[4];
            else if (argc != 3)
                return usage();

            std::vector<uint8_t> member = readFile(argv[2]);
            awardpack::VerifyResult v;
            std::vector<uint8_t> payload =
                awardpack::expand(member.data(), member.size(), &v);
            // summary on stderr: stdout carries only the payload
            std::cerr << "expanded " << esc(v.identity.name)
                      << ": orig=" << v.identity.originalSize
                      << " packed=" << v.packedSize
                      << " crc16=" << hex16(v.crc16)
                      << " headerSum=" << hex8(member[1])
                      << std::endl;

            if (outPath)
                writeFile(outPath, payload);
            else if (fwrite(payload.data(), 1, payload.size(), stdout) != payload.size())
                throw std::runtime_error("write error on stdout");
            return 0;
        }

        if (cmd == "rebuild") {
            // awardpack rebuild OLD_MEMBER PAYLOAD [-o OUT]
            const char* outPath = nullptr;
            if (argc == 6 && strcmp(argv[4], "-o") == 0)
                outPath = argv[5];
            else if (argc != 4)
                return usage();

            std::vector<uint8_t> member = readFile(argv[2]);
            awardpack::MemberIdentity id = awardpack::parse(member.data(), member.size());

            std::vector<uint8_t> payload = readFile(argv[3]);
            if (payload.size() != id.originalSize) {
                std::cerr << "awardpack: refusal: payload size "
                          << payload.size() << " != originalSize "
                          << id.originalSize << std::endl;
                return 3;
            }

            std::vector<uint8_t> out = awardpack::rebuild(id, payload.data());

            const uint16_t crc = awardpack::rd16(out.data() + 22 + id.name.size());
            // summary line goes to stderr: stdout carries only the blob
            std::cerr << "rebuilt " << esc(id.name)
                      << ": orig=" << id.originalSize
                      << " packed=" << awardpack::rd32(out.data() + 7)
                      << " crc16=" << hex16(crc)
                      << " headerSum=" << hex8(out[1])
                      << " member=" << out.size() << std::endl;

            if (outPath)
                writeFile(outPath, out);
            else if (fwrite(out.data(), 1, out.size(), stdout) != out.size())
                throw std::runtime_error("write error on stdout");
            return 0;
        }

        return usage();
    } catch (awardpack::Refusal& e) {
        std::cerr << "awardpack: refusal: " << e.what() << std::endl;
        return 3;
    } catch (std::exception& e) {
        std::cerr << "awardpack: " << e.what() << std::endl;
        return 2;
    }
}
