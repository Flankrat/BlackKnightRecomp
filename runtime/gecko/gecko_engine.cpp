// Gecko code parsing and the per-frame code engine (see gecko_engine.h).
#include "gecko_engine.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <set>
#include <sstream>

namespace
{
std::string Trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) a++;
    while (b > a && isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}

std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)tolower(c); });
    return s;
}

// "XXXXXXXX YYYYYYYY" -> true and the 64-bit line
bool HexLine(const std::string& line, uint64_t& out)
{
    std::istringstream in(line);
    std::string a, b, extra;
    if (!(in >> a >> b) || (in >> extra) || a.size() != 8 || b.size() != 8) return false;
    auto hex = [](const std::string& s, uint32_t& v) {
        v = 0;
        for (char ch : s)
        {
            int d = isdigit((unsigned char)ch) ? ch - '0' : (tolower((unsigned char)ch) >= 'a' && tolower((unsigned char)ch) <= 'f') ? tolower((unsigned char)ch) - 'a' + 10 : -1;
            if (d < 0) return false;
            v = v << 4 | (uint32_t)d;
        }
        return true;
    };
    uint32_t hi, lo;
    if (!hex(a, hi) || !hex(b, lo)) return false;
    out = (uint64_t)hi << 32 | lo;
    return true;
}

constexpr uint32_t kDefault = 0x80000000;   // base address and pointer at the start of a frame
}   // namespace

std::vector<GeckoCode> Gecko_ParseText(const std::string& text)
{
    std::vector<GeckoCode> codes;
    std::set<std::string> enabled;
    bool hasSections = false, hasEnabled = false;
    std::string section;
    GeckoCode* cur = nullptr;
    std::istringstream in(text);
    std::string raw;
    while (std::getline(in, raw))
    {
        std::string line = Trim(raw);
        if (line.empty() || line[0] == '*' || line[0] == '#' || line[0] == ';') continue;   // notes
        if (line.front() == '[' && line.back() == ']')
        {
            hasSections = true;
            section = Lower(Trim(line.substr(1, line.size() - 2)));
            if (section == "gecko_enabled") hasEnabled = true;
            cur = nullptr;
            continue;
        }
        if (hasSections && section == "gecko_enabled")
        {
            if (line[0] == '$') enabled.insert(Trim(line.substr(1)));
            continue;
        }
        if (hasSections && section != "gecko") continue;   // [OnFrame], [ActionReplay], ...
        if (line[0] == '$')
        {
            codes.emplace_back();
            codes.back().name = Trim(line.substr(1));
            cur = &codes.back();
            continue;
        }
        uint64_t l;
        if (cur && HexLine(line, l)) cur->lines.push_back(l);
    }
    if (hasSections)
    {
        // like Dolphin: only the codes named in [Gecko_Enabled]
        std::vector<GeckoCode> on;
        for (auto& c : codes)
            if (hasEnabled && enabled.count(c.name)) on.push_back(std::move(c));
        return on;
    }
    return codes;
}

std::vector<GeckoCode> Gecko_ParseGct(const std::vector<uint8_t>& d, const std::string& name)
{
    static const uint8_t magic[8] = { 0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE };
    if (d.size() < 8 || !std::equal(magic, magic + 8, d.begin())) return {};
    GeckoCode c;
    c.name = name;
    for (size_t o = 8; o + 8 <= d.size(); o += 8)
    {
        uint64_t l = 0;
        for (int k = 0; k < 8; k++) l = l << 8 | d[o + k];
        if ((l >> 32) == 0xF0000000) break;   // end of the code list
        c.lines.push_back(l);
    }
    return { c };
}

bool Gecko_ValidAddress(uint32_t a, uint32_t size)
{
    if (size == 0) return false;
    uint64_t end = (uint64_t)a + size;   // one past the last byte
    auto in = [&](uint32_t lo, uint32_t len) { return a >= lo && end <= (uint64_t)lo + len; };
    return in(0x80000000, 0x01800000) || in(0xC0000000, 0x01800000) ||   // MEM1 cached/uncached
           in(0x90000000, 0x04000000) || in(0xD0000000, 0x04000000);     // MEM2 cached/uncached
}

bool GeckoEngine::Active() const
{
    return std::all_of(m_ifs.begin(), m_ifs.end(), [](bool b) { return b; });
}

void GeckoEngine::PushIf(bool cond) { m_ifs.push_back(Active() && cond); }

void GeckoEngine::PopIfs(int n)
{
    while (n-- > 0 && !m_ifs.empty()) m_ifs.pop_back();
}

void GeckoEngine::Report(GeckoCode& c, const std::string& what, std::vector<std::string>& out)
{
    if (c.problem == what) return;   // each problem once per code
    c.problem = what;
    out.push_back(c.name + ": " + what);
}

void GeckoEngine::Write(GeckoCode& c, uint32_t addr, const uint8_t* data, uint32_t size, std::vector<std::string>& out)
{
    if (!Gecko_ValidAddress(addr, size))
    {
        Report(c, std::format("write to {:08X} is outside the console's memory, skipped", addr), out);
        return;
    }
    if (m_mem.isCode && (m_mem.isCode(addr) || m_mem.isCode(addr + size - 1)))
    {
        Report(c, std::format("writes the game's code at {:08X}: the recompiled code doesn't see that; "
                              "bake the code in when building the game (tools/stage.py --gecko)", addr), out);
        return;
    }
    // aligned 16/32-bit writes keep the access size the game would see; anything else bytewise
    if (size == 4 && !(addr & 3)) m_mem.write32(addr, (uint32_t)data[0] << 24 | data[1] << 16 | data[2] << 8 | data[3]);
    else if (size == 2 && !(addr & 1)) m_mem.write16(addr, (uint16_t)(data[0] << 8 | data[1]));
    else
        for (uint32_t k = 0; k < size; k++) m_mem.write8(addr + k, data[k]);
}

std::vector<std::string> GeckoEngine::RunFrame()
{
    std::vector<std::string> out;
    // a real handler starts every pass with the default base address and pointer
    m_ba = m_po = kDefault;
    m_ifs.clear();
    for (auto& c : m_codes)
    {
        if (!c.enabled) continue;
        auto& L = c.lines;
        auto unsupported = [&](const std::string& what) {
            c.enabled = false;
            Report(c, what + "; code turned off", out);
            m_ifs.clear();               // don't let a half-run code affect the next ones
            m_ba = m_po = kDefault;
        };
        size_t i = 0;
        while (i < L.size() && c.enabled)
        {
            uint32_t hi = (uint32_t)(L[i] >> 32), lo = (uint32_t)L[i];
            uint32_t ct = hi >> 24;
            bool po = ct < 0x40 && (ct & 0x10);
            uint32_t off = hi & 0x01FFFFFF;   // the low bit of the first byte is address bit 24
            uint32_t op = ct & 0xEE;           // code type without the po and address bits
            if (ct < 0x20 && (op == 0x00 || op == 0x02 || op == 0x04))
            {
                if (Active())
                {
                    uint32_t addr = (po ? m_po : m_ba) + off;
                    if (op == 0x04)
                    {
                        uint8_t b[4] = { (uint8_t)(lo >> 24), (uint8_t)(lo >> 16), (uint8_t)(lo >> 8), (uint8_t)lo };
                        Write(c, addr, b, 4, out);
                    }
                    else
                    {
                        // 00: byte lo & 0xFF, 02: halfword lo & 0xFFFF; (lo >> 16) + 1 times
                        uint32_t n = (lo >> 16) + 1, w = op == 0x00 ? 1 : 2;
                        std::vector<uint8_t> b(n * w);
                        for (uint32_t k = 0; k < n; k++)
                        {
                            if (w == 1) b[k] = (uint8_t)lo;
                            else { b[2 * k] = (uint8_t)(lo >> 8); b[2 * k + 1] = (uint8_t)lo; }
                        }
                        Write(c, addr, b.data(), (uint32_t)b.size(), out);
                    }
                }
                i++;
            }
            else if (ct < 0x20 && op == 0x06)
            {
                // string write: lo bytes in the following lines
                size_t n = (lo + 7) / 8;
                if (i + 1 + n > L.size()) { unsupported("string write runs past the end of the code"); break; }
                if (Active() && lo)
                {
                    std::vector<uint8_t> b;
                    for (size_t k = 0; k < n; k++)
                        for (int s = 56; s >= 0; s -= 8) b.push_back((uint8_t)(L[i + 1 + k] >> s));
                    Write(c, (po ? m_po : m_ba) + off, b.data(), lo, out);
                }
                i += 1 + n;
            }
            else if (ct < 0x20 && op == 0x08)
            {
                // serial write: 08XXXXXX YYYYYYYY / TNNNZZZZ VVVVVVVV: value Y, NNN + 1 times,
                // address += ZZZZ and value += V each time; T: 0 byte, 1 halfword, 2 word
                if (i + 1 >= L.size()) { unsupported("serial write runs past the end of the code"); break; }
                uint32_t h2 = (uint32_t)(L[i + 1] >> 32), step = (uint32_t)L[i + 1];
                uint32_t t = h2 >> 28, count = ((h2 >> 16) & 0xFFF) + 1, astep = h2 & 0xFFFF;
                if (t > 2) { unsupported(std::format("serial write size {} is not 0, 1 or 2", t)); break; }
                if (Active())
                {
                    uint32_t addr = (po ? m_po : m_ba) + off, v = lo, w = 1u << t;
                    for (uint32_t k = 0; k < count; k++, addr += astep, v += step)
                    {
                        uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
                        Write(c, addr, b + 4 - w, w, out);
                    }
                }
                i += 2;
            }
            else if (ct >= 0x20 && ct < 0x40)
            {
                if (off & 1) PopIfs(1);   // "endif, then if"
                uint32_t addr = (po ? m_po : m_ba) + (off & ~1u);
                bool cond = false;
                if (Active())
                {
                    bool word = op < 0x28;   // 20-26: 32-bit, 28-2E: 16-bit masked
                    if (Gecko_ValidAddress(addr, word ? 4 : 2))
                    {
                        uint32_t v, y;
                        if (word) { v = m_mem.read32(addr); y = lo; }
                        else { v = m_mem.read16(addr) & ~(lo >> 16) & 0xFFFF; y = lo & 0xFFFF; }
                        switch (op & 0x06)
                        {
                        case 0x00: cond = v == y; break;
                        case 0x02: cond = v != y; break;
                        case 0x04: cond = v > y; break;
                        default:   cond = v < y; break;
                        }
                    }
                    else Report(c, std::format("if reads {:08X}, outside the console's memory (false)", addr), out);
                }
                PushIf(cond);
                i++;
            }
            else if ((ct & 0xFE) == 0xDE)
            {
                if (off & 1) PopIfs(1);
                PushIf(m_po >= (lo & 0xFFFF0000) && m_po < (lo << 16));   // "pointer is valid"
                i++;
            }
            else if (ct == 0x40 || ct == 0x42 || ct == 0x48 || ct == 0x4A || hi == 0x58010000)
            {
                if (ct != 0x58 && (hi & 0x00FFFFFF))
                {
                    unsupported(std::format("code type {:08X} (base address/pointer with options)", hi));
                    break;
                }
                if (Active())
                {
                    uint32_t src = ct == 0x58 ? m_po + lo : lo;
                    bool load = ct == 0x40 || ct == 0x48 || ct == 0x58;
                    uint32_t v = lo;
                    if (load)
                    {
                        if (!Gecko_ValidAddress(src, 4))
                        {
                            Report(c, std::format("loads from {:08X}, outside the console's memory (pointer unchanged)", src), out);
                            i++;
                            continue;
                        }
                        v = m_mem.read32(src);
                    }
                    if (ct == 0x40 || ct == 0x42) m_ba = v;
                    else m_po = v;
                }
                i++;
            }
            else if (ct == 0xE0 || ct == 0xE2)
            {
                if (ct == 0xE0) m_ifs.clear();
                else
                {
                    if ((hi >> 20) & 0xF) { unsupported("else (E2 with T = 1)"); break; }
                    PopIfs(std::max(1u, hi & 0xFF));
                }
                if (lo >> 16) m_ba = lo & 0xFFFF0000;
                if (lo & 0xFFFF) m_po = lo << 16;
                i++;
            }
            else if (ct == 0xF0) break;   // end of the code list
            else if ((ct & 0xFE) == 0xC0 || (ct & 0xFE) == 0xC2)
            {
                unsupported(std::format("{} assembly ({:02X}) needs the injected PowerPC recompiled (not supported yet)",
                                        (ct & 0xFE) == 0xC0 ? "execute" : "insert", ct));
                break;
            }
            else
            {
                unsupported(std::format("code type {:02X} is not supported", ct));
                break;
            }
        }
    }
    return out;
}
