// Binary patches for game files (see patch_apply.h).
#include "patch_apply.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>

// xdelta3 (https://github.com/jmacd/xdelta, Apache-2.0), built by cmake/mod_deps.cmake with
// a 64-bit window size type, so its usize_t is 64 bits on every platform we build for
extern "C" int xd3_decode_memory(const uint8_t* input, uint64_t input_size, const uint8_t* source, uint64_t source_size,
                                 uint8_t* output, uint64_t* output_size, uint64_t avail_output, int flags);
extern "C" int xd3_encode_memory(const uint8_t* input, uint64_t input_size, const uint8_t* source, uint64_t source_size,
                                 uint8_t* output, uint64_t* output_size, uint64_t avail_output, int flags);

namespace
{
// xdelta3.h's flags and errors used here
constexpr int XD3_SEC_DJW = 1 << 5, XD3_SEC_FGK = 1 << 6, XD3_SEC_LZMA = 1 << 24;
constexpr int XD3_INVALID_INPUT = -17712, XD3_INTERNAL = -17710;

std::string Lower(std::string s)
{
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// BPS/UPS number: 7 bits per byte, the high bit ends it, and each continuation adds one
// more "step" so every value has a single encoding
bool Varint(const std::vector<uint8_t>& p, size_t& pos, size_t end, uint64_t& v)
{
    uint64_t data = 0, shift = 1;
    for (int n = 0; n < 10; n++)
    {
        if (pos >= end) return false;
        uint8_t x = p[pos++];
        data += (uint64_t)(x & 0x7F) * shift;
        if (x & 0x80)
        {
            v = data;
            return true;
        }
        shift <<= 7;
        data += shift;
    }
    return false;
}

uint32_t Le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

// The three CRC32s at the end of a BPS/UPS patch: source, target, the patch before them
bool Footer(const std::vector<uint8_t>& patch, uint32_t& src, uint32_t& dst, std::string& error)
{
    size_t n = patch.size();
    if (Patch_Crc32(patch.data(), n - 4) != Le32(&patch[n - 4]))
    {
        error = "the patch is damaged (its own checksum does not match)";
        return false;
    }
    src = Le32(&patch[n - 12]);
    dst = Le32(&patch[n - 8]);
    return true;
}

std::string WrongSource(uint64_t size, uint32_t crc, const std::vector<uint8_t>& source)
{
    char b[160];
    snprintf(b, sizeof(b), "made for another file (expects %llu bytes, CRC32 %08X; this one has %zu bytes, CRC32 %08X)",
             (unsigned long long)size, crc, source.size(), Patch_Crc32(source.data(), source.size()));
    return b;
}

bool ApplyBps(const std::vector<uint8_t>& patch, const std::vector<uint8_t>& source, std::vector<uint8_t>& out,
              std::string& error)
{
    if (patch.size() < 4 + 3 + 12 || memcmp(patch.data(), "BPS1", 4) != 0)
    {
        error = "not a BPS patch (no BPS1 header)";
        return false;
    }
    uint32_t srcCrc, dstCrc;
    if (!Footer(patch, srcCrc, dstCrc, error)) return false;
    size_t pos = 4, end = patch.size() - 12;
    uint64_t srcSize, dstSize, meta;
    if (!Varint(patch, pos, end, srcSize) || !Varint(patch, pos, end, dstSize) || !Varint(patch, pos, end, meta))
    {
        error = "the BPS header is damaged";
        return false;
    }
    if (source.size() != srcSize || Patch_Crc32(source.data(), source.size()) != srcCrc)
    {
        error = WrongSource(srcSize, srcCrc, source);
        return false;
    }
    pos += meta;   // metadata (text about the patch): not needed
    out.clear();
    out.reserve(dstSize);
    int64_t srcRel = 0, dstRel = 0;   // SourceCopy / TargetCopy positions
    while (pos < end)
    {
        uint64_t data;
        if (!Varint(patch, pos, end, data)) break;
        uint64_t action = data & 3, length = (data >> 2) + 1;
        if (out.size() + length > dstSize) break;
        if (action == 0)   // SourceRead: the source at the output position
        {
            size_t o = out.size();
            if (o + length > source.size()) break;
            out.insert(out.end(), source.begin() + o, source.begin() + o + length);
        }
        else if (action == 1)   // TargetRead: bytes from the patch
        {
            if (pos + length > end) break;
            out.insert(out.end(), patch.begin() + pos, patch.begin() + pos + length);
            pos += length;
        }
        else
        {
            uint64_t d;
            if (!Varint(patch, pos, end, d)) break;
            int64_t delta = (d & 1) ? -(int64_t)(d >> 1) : (int64_t)(d >> 1);
            if (action == 2)   // SourceCopy: from anywhere in the source
            {
                srcRel += delta;
                if (srcRel < 0 || (uint64_t)srcRel + length > source.size()) break;
                out.insert(out.end(), source.begin() + srcRel, source.begin() + srcRel + length);
                srcRel += length;
            }
            else   // TargetCopy: from earlier output, byte by byte (it may overlap itself)
            {
                dstRel += delta;
                if (dstRel < 0) break;
                for (uint64_t k = 0; k < length; k++)
                {
                    if ((size_t)dstRel >= out.size()) break;
                    out.push_back(out[dstRel++]);
                }
            }
        }
    }
    if (out.size() != dstSize || Patch_Crc32(out.data(), out.size()) != dstCrc)
    {
        error = "the patched file does not match the patch's checksum (damaged patch)";
        return false;
    }
    return true;
}

bool ApplyUps(const std::vector<uint8_t>& patch, const std::vector<uint8_t>& source, std::vector<uint8_t>& out,
              std::string& error)
{
    if (patch.size() < 4 + 2 + 12 || memcmp(patch.data(), "UPS1", 4) != 0)
    {
        error = "not a UPS patch (no UPS1 header)";
        return false;
    }
    uint32_t srcCrc, dstCrc;
    if (!Footer(patch, srcCrc, dstCrc, error)) return false;
    size_t pos = 4, end = patch.size() - 12;
    uint64_t srcSize, dstSize;
    if (!Varint(patch, pos, end, srcSize) || !Varint(patch, pos, end, dstSize))
    {
        error = "the UPS header is damaged";
        return false;
    }
    if (source.size() != srcSize || Patch_Crc32(source.data(), source.size()) != srcCrc)
    {
        error = WrongSource(srcSize, srcCrc, source);
        return false;
    }
    // the target starts as the source (cut or padded with zeros to its size); each block
    // skips some bytes, then XORs patch bytes in until a 0 byte, which stands for one
    // unchanged byte
    out.assign(dstSize, 0);
    std::copy_n(source.begin(), std::min<size_t>(source.size(), dstSize), out.begin());
    uint64_t o = 0;
    while (pos < end)
    {
        uint64_t skip;
        if (!Varint(patch, pos, end, skip)) break;
        o += skip;
        while (pos < end)
        {
            uint8_t x = patch[pos++];
            if (o < dstSize) out[o] ^= x;
            o++;
            if (!x) break;
        }
    }
    if (Patch_Crc32(out.data(), out.size()) != dstCrc)
    {
        error = "the patched file does not match the patch's checksum (damaged patch)";
        return false;
    }
    return true;
}

bool ApplyIps(const std::vector<uint8_t>& patch, const std::vector<uint8_t>& source, std::vector<uint8_t>& out,
              std::string& error)
{
    if (patch.size() < 8 || memcmp(patch.data(), "PATCH", 5) != 0)
    {
        error = "not an IPS patch (no PATCH header)";
        return false;
    }
    out = source;
    size_t pos = 5;
    for (;;)
    {
        if (pos + 3 > patch.size())
        {
            error = "the IPS patch ends without EOF";
            return false;
        }
        if (memcmp(&patch[pos], "EOF", 3) == 0)
        {
            pos += 3;
            break;
        }
        if (pos + 5 > patch.size())
        {
            error = "the IPS patch ends inside a record";
            return false;
        }
        uint32_t off = (patch[pos] << 16) | (patch[pos + 1] << 8) | patch[pos + 2];
        uint32_t size = (patch[pos + 3] << 8) | patch[pos + 4];
        pos += 5;
        if (size)
        {
            if (pos + size > patch.size()) break;
            if (off + size > out.size()) out.resize(off + size);
            std::copy_n(patch.begin() + pos, size, out.begin() + off);
            pos += size;
        }
        else   // a run: 2-byte count, 1 byte value
        {
            if (pos + 3 > patch.size()) break;
            uint32_t count = (patch[pos] << 8) | patch[pos + 1];
            if (off + count > out.size()) out.resize(off + count);
            std::fill_n(out.begin() + off, count, patch[pos + 2]);
            pos += 3;
        }
    }
    if (pos + 3 <= patch.size())   // the truncation extension: the file's new size
        out.resize((patch[pos] << 16) | (patch[pos + 1] << 8) | patch[pos + 2]);
    return true;
}

bool ApplyVcdiff(const std::vector<uint8_t>& patch, const std::vector<uint8_t>& source, std::vector<uint8_t>& out,
                 std::string& error)
{
    if (patch.size() < 4 || patch[0] != 0xD6 || patch[1] != 0xC3 || patch[2] != 0xC4)
    {
        error = "not an xdelta/VCDIFF patch";
        return false;
    }
    // the target's size isn't in the header: start with room for the bigger of the two
    // and grow when xdelta3 says the output doesn't fit
    uint64_t cap = std::max<uint64_t>({ source.size() + source.size() / 4, patch.size() * 4, 1 << 20 });
    for (;;)
    {
        out.resize(cap);
        uint64_t got = 0;
        // no source at all (a patch that only adds data) is passed as none
        int r = xd3_decode_memory(patch.data(), patch.size(), source.empty() ? nullptr : source.data(), source.size(),
                                  out.data(), &got, cap, 0);
        if (r == 0)
        {
            out.resize(got);
            return true;
        }
        if (r == ENOSPC && cap < (1ull << 33))
        {
            cap *= 2;
            continue;
        }
        out.clear();
        error = r == XD3_INVALID_INPUT ? "the xdelta patch doesn't fit this file or is damaged"
              : r == XD3_INTERNAL      ? "the xdelta patch uses a feature this program can't read"
                                       : "the xdelta patch could not be applied (error " + std::to_string(r) + ")";
        return false;
    }
}
}   // namespace

uint32_t Patch_Crc32(const uint8_t* data, size_t size)
{
    static uint32_t table[256];
    static bool init = false;
    if (!init)
    {
        for (uint32_t i = 0; i < 256; i++)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; i++) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

PatchFormat Patch_FormatOf(const std::string& fileName)
{
    std::string l = Lower(fileName);
    auto ends = [&](const char* e) { size_t n = strlen(e); return l.size() > n && l.compare(l.size() - n, n, e) == 0; };
    if (ends(".bps")) return PatchFormat::Bps;
    if (ends(".ups")) return PatchFormat::Ups;
    if (ends(".ips")) return PatchFormat::Ips;
    if (ends(".xdelta") || ends(".xdelta3") || ends(".vcdiff")) return PatchFormat::Vcdiff;
    return PatchFormat::None;
}

std::string Patch_TargetName(const std::string& fileName)
{
    if (Patch_FormatOf(fileName) == PatchFormat::None) return "";
    return fileName.substr(0, fileName.rfind('.'));
}

bool Patch_Apply(PatchFormat format, const std::vector<uint8_t>& patch, const std::vector<uint8_t>& source,
                 std::vector<uint8_t>& out, std::string& error)
{
    switch (format)
    {
    case PatchFormat::Bps: return ApplyBps(patch, source, out, error);
    case PatchFormat::Ups: return ApplyUps(patch, source, out, error);
    case PatchFormat::Ips: return ApplyIps(patch, source, out, error);
    case PatchFormat::Vcdiff: return ApplyVcdiff(patch, source, out, error);
    default: error = "not a patch format this program reads"; return false;
    }
}

bool Patch_MakeVcdiff(const std::vector<uint8_t>& source, const std::vector<uint8_t>& target,
                      const std::string& secondary, std::vector<uint8_t>& out, std::string& error)
{
    int flags = secondary == "djw" ? XD3_SEC_DJW : secondary == "fgk" ? XD3_SEC_FGK : secondary == "lzma" ? XD3_SEC_LZMA : 0;
    uint64_t cap = target.size() * 2 + 1024;
    static const uint8_t empty = 0;
    out.resize(cap);
    uint64_t got = 0;
    int r = xd3_encode_memory(target.empty() ? &empty : target.data(), target.size(),
                              source.empty() ? nullptr : source.data(), source.size(), out.data(), &got, cap, flags);
    if (r)
    {
        error = "xdelta3 could not make the patch (error " + std::to_string(r) + ")";
        out.clear();
        return false;
    }
    out.resize(got);
    return true;
}
