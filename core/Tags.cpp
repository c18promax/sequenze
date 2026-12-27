#include "Tags.h"
#include <algorithm>
#include <cstring>

namespace pbc
{
namespace
{
void utf8 (std::string& out, uint32_t c)
{
    if (c < 0x80) out += (char) c;
    else if (c < 0x800) { out += (char) (0xc0 | (c >> 6)); out += (char) (0x80 | (c & 63)); }
    else if (c < 0x10000) { out += (char) (0xe0 | (c >> 12)); out += (char) (0x80 | ((c >> 6) & 63)); out += (char) (0x80 | (c & 63)); }
    else { out += (char) (0xf0 | (c >> 18)); out += (char) (0x80 | ((c >> 12) & 63)); out += (char) (0x80 | ((c >> 6) & 63)); out += (char) (0x80 | (c & 63)); }
}

// a text of the given encoding (0 Latin-1, 1 UTF-16 with mark, 2 UTF-16 BE, 3 UTF-8), up to its zero
std::string text (const uint8_t* p, size_t n, int encoding)
{
    std::string out;
    if (encoding == 0) { for (size_t i = 0; i < n && p[i] != 0; ++i) utf8 (out, p[i]); }
    else if (encoding == 3) { for (size_t i = 0; i < n && p[i] != 0; ++i) out += (char) p[i]; }
    else
    {
        bool big = encoding == 2;
        size_t i = 0;
        if (n >= 2 && p[0] == 0xff && p[1] == 0xfe) { big = false; i = 2; }
        else if (n >= 2 && p[0] == 0xfe && p[1] == 0xff) { big = true; i = 2; }
        auto unit = [&] (size_t at) { return (uint32_t) (big ? (p[at] << 8 | p[at + 1]) : (p[at + 1] << 8 | p[at])); };
        for (; i + 1 < n; i += 2)
        {
            uint32_t c = unit (i);
            if (c == 0) break;
            if (c >= 0xd800 && c < 0xdc00 && i + 3 < n) { c = 0x10000 + ((c - 0xd800) << 10) + (unit (i + 2) - 0xdc00); i += 2; }
            utf8 (out, c);
        }
    }
    while (! out.empty() && (out.back() == ' ' || out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}
} // namespace

Tags readId3 (const uint8_t* d, size_t size)
{
    Tags t;
    if (size < 10 || std::memcmp (d, "ID3", 3) != 0 || d[3] < 2 || d[3] > 4)
        return t;
    const int version = d[3];
    auto safe = [&] (size_t at) { return (size_t) (d[at] & 127) << 21 | (size_t) (d[at + 1] & 127) << 14 | (size_t) (d[at + 2] & 127) << 7 | (size_t) (d[at + 3] & 127); };
    auto plain = [&] (size_t at) { return (size_t) d[at] << 24 | (size_t) d[at + 1] << 16 | (size_t) d[at + 2] << 8 | (size_t) d[at + 3]; };
    size_t end = std::min (size, safe (6) + 10);

    std::vector<uint8_t> clean;
    if ((d[5] & 0x80) != 0 && version < 4) // the whole tag "unsynchronised": FF 00 stands for FF
    {
        clean.assign (d, d + 10);
        for (size_t i = 10; i < end; ++i)
        {
            clean.push_back (d[i]);
            if (d[i] == 0xff && i + 1 < end && d[i + 1] == 0) ++i;
        }
        d = clean.data();
        end = clean.size();
    }
    size_t at = 10;
    if ((d[5] & 0x40) != 0 && version >= 3 && at + 4 <= end) // extended header
        at += version == 4 ? safe (at) : plain (at) + 4;

    const size_t head = version == 2 ? 6 : 10;
    while (at + head <= end && d[at] != 0)
    {
        const std::string id ((const char*) d + at, version == 2 ? 3 : 4);
        const size_t n = version == 2 ? ((size_t) d[at + 3] << 16 | (size_t) d[at + 4] << 8 | (size_t) d[at + 5]) : version == 3 ? plain (at + 4) : safe (at + 4);
        const uint8_t* p = d + at + head;
        if (n > end - at - head) break;
        at += head + n;
        if (n < 2) continue;
        auto is = [&] (const char* now, const char* old) { return id == (version == 2 ? old : now); };
        std::string* into = is ("TIT2", "TT2") ? &t.title : is ("TPE1", "TP1") ? &t.artist : is ("TALB", "TAL") ? &t.album
                          : is ("TBPM", "TBP") ? &t.bpm : is ("TKEY", "TKE") ? &t.key : nullptr;
        if (into != nullptr)
            *into = text (p + 1, n - 1, p[0]);
        else if (is ("APIC", "PIC") && t.picture.empty())
        {
            // encoding, type of file, kind, description, picture: the picture is found by its first bytes
            for (size_t i = 1; i + 4 < n && i < 600; ++i)
                if ((p[i] == 0xff && p[i + 1] == 0xd8 && p[i + 2] == 0xff) || (p[i] == 0x89 && p[i + 1] == 'P' && p[i + 2] == 'N' && p[i + 3] == 'G'))
                {
                    t.picture.assign (p + i, p + n);
                    break;
                }
        }
    }
    return t;
}
} // namespace pbc
