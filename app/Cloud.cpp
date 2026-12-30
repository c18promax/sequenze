#include "Cloud.h"
#include <cstring>

namespace cloud
{
juce::String sha1 (const void* data, size_t bytes)
{
    uint32_t h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    auto rol = [] (uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
    auto block = [&] (const uint8_t* p)
    {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) w[i] = (uint32_t) p[i * 4] << 24 | (uint32_t) p[i * 4 + 1] << 16 | (uint32_t) p[i * 4 + 2] << 8 | p[i * 4 + 3];
        for (int i = 16; i < 80; ++i) w[i] = rol (w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i)
        {
            const uint32_t f = i < 20 ? ((b & c) | (~b & d)) : i < 40 ? (b ^ c ^ d) : i < 60 ? ((b & c) | (b & d) | (c & d)) : (b ^ c ^ d);
            const uint32_t k = i < 20 ? 0x5A827999u : i < 40 ? 0x6ED9EBA1u : i < 60 ? 0x8F1BBCDCu : 0xCA62C1D6u;
            const uint32_t t = rol (a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol (b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    };
    const auto* p = (const uint8_t*) data;
    size_t left = bytes;
    for (; left >= 64; left -= 64, p += 64) block (p);
    uint8_t tail[128] = {};
    std::memcpy (tail, p, left);
    tail[left] = 0x80;
    const size_t n = left < 56 ? 64 : 128;
    const uint64_t bits = (uint64_t) bytes * 8;
    for (int i = 0; i < 8; ++i) tail[n - 1 - (size_t) i] = (uint8_t) (bits >> (8 * i));
    block (tail);
    if (n == 128) block (tail + 64);
    juce::String s;
    for (auto x : h) s << juce::String::toHexString ((juce::int64) x).paddedLeft ('0', 8);
    return s;
}

static juce::String escaped (const juce::String& name) // the slashes stay
{
    juce::String s;
    for (const auto* p = name.toRawUTF8(); *p != 0; ++p)
    {
        const auto c = (unsigned char) *p;
        if (std::isalnum (c) || std::strchr ("-_.~/", c) != nullptr) s << (juce::juce_wchar) c;
        else s << "%" << juce::String::toHexString ((int) c).paddedLeft ('0', 2).toUpperCase();
    }
    return s;
}

static juce::var object (std::initializer_list<std::pair<const char*, juce::var>> all)
{
    auto* o = new juce::DynamicObject();
    for (const auto& [k, v] : all) o->setProperty (k, v);
    return juce::var (o);
}

Space::Space (juce::String i, juce::String k, juce::int64 r, juce::String s)
    : keyId (std::move (i)), key (std::move (k)), server (std::move (s)), roomBytes (r) {}

juce::String Space::text (Result r)
{
    switch (r)
    {
        case Ok:         return {};
        case NoInternet: return "Internet non risponde";
        case Refused:    return "Accesso al cloud non attivo";
        case Full:       return "Lo spazio nel cloud e' finito";
        case Stopped:    return "Annullato";
        case Failed:     break;
    }
    return "Il cloud ha risposto con un errore";
}

Space::Result Space::resultOf (const Answer& a) const
{
    if (a.status == 200) return Ok;
    if (a.status == 0) return NoInternet;
    if (a.status == 401) return Refused;
    if (a.status == 403 && a.body["code"].toString().contains ("cap_exceeded")) return Full;
    return Failed;
}

Space::Result Space::connect()
{
    int status = 0;
    const auto who = juce::Base64::toBase64 (keyId + ":" + key);
    auto in = juce::URL (server + "/b2api/v3/b2_authorize_account").createInputStream (
        juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress).withExtraHeaders ("Authorization: Basic " + who)
            .withConnectionTimeoutMs (15000).withStatusCode (&status));
    if (in == nullptr) return status == 401 ? Refused : NoInternet;
    const Answer a { status, juce::JSON::parse (in->readEntireStreamAsString()) };
    if (const auto r = resultOf (a); r != Ok) return r;
    const auto s = a.body["apiInfo"]["storageApi"];
    token = a.body["authorizationToken"].toString();
    api = s["apiUrl"].toString();
    files = s["downloadUrl"].toString();
    bucketId = s["bucketId"].toString();
    bucketName = s["bucketName"].toString();
    prefix = s["namePrefix"].toString();
    return token.isNotEmpty() && api.isNotEmpty() && bucketId.isNotEmpty() ? Ok : Failed;
}

Space::Answer Space::ask (const juce::String& what, const juce::var& with)
{
    for (int turn = 0;; ++turn)
    {
        if (token.isEmpty())
            if (const auto r = connect(); r != Ok) return { r == NoInternet ? 0 : r == Refused ? 401 : 500, {} };
        Answer a;
        auto in = juce::URL (api + "/b2api/v3/" + what).withPOSTData (juce::JSON::toString (with, true)).createInputStream (
            juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                .withExtraHeaders ("Authorization: " + token + "\r\nContent-Type: application/json").withConnectionTimeoutMs (20000).withStatusCode (&a.status));
        if (in != nullptr) a.body = juce::JSON::parse (in->readEntireStreamAsString());
        if (turn >= 2 || ! (a.status == 401 || a.status == 0 || a.status == 408 || a.status == 429 || a.status >= 500)) return a;
        if (a.status == 401) token.clear(); // it lasts one day: a new one, or a clear no
        else juce::Thread::sleep (400 * (turn + 1));
    }
}

Space::Result Space::list (std::vector<Item>& out, const juce::String& under)
{
    out.clear();
    if (token.isEmpty())
        if (const auto r = connect(); r != Ok) return r;
    juce::String from;
    juce::int64 sum = 0;
    for (;;)
    {
        auto with = object ({ { "bucketId", bucketId }, { "prefix", prefix + under }, { "maxFileCount", 1000 } });
        if (from.isNotEmpty()) with.getDynamicObject()->setProperty ("startFileName", from);
        const auto a = ask ("b2_list_file_names", with);
        if (const auto r = resultOf (a); r != Ok) return r;
        if (const auto* all = a.body["files"].getArray())
            for (const auto& f : *all)
            {
                Item i { f["fileName"].toString().substring (prefix.length()), f["fileId"].toString(), (juce::int64) f["contentLength"] };
                sum += i.size;
                out.push_back (std::move (i));
            }
        from = a.body["nextFileName"].toString();
        if (from.isEmpty()) break;
    }
    if (under.isEmpty()) usedBytes = sum;
    return Ok;
}

Space::Result Space::upload (const juce::File& f, const juce::String& name, const Progress& progress)
{
    juce::MemoryBlock data;
    if (! f.loadFileAsData (data)) return Failed;
    const auto size = (juce::int64) data.getSize();
    if (usedBytes + size > roomBytes) return Full;
    const auto sum = sha1 (data.getData(), data.getSize());
    Result last = Failed;
    for (int turn = 0; turn < 4; ++turn) // Backblaze asks for a new address after an error
    {
        const auto where = ask ("b2_get_upload_url", object ({ { "bucketId", bucketId } }));
        if (last = resultOf (where); last != Ok) return last;
        int status = 0;
        bool stopped = false;
        auto in = juce::URL (where.body["uploadUrl"].toString()).withPOSTData (data).createInputStream (
            juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                .withExtraHeaders ("Authorization: " + where.body["authorizationToken"].toString() + "\r\nX-Bz-File-Name: " + escaped (prefix + name)
                                   + "\r\nContent-Type: application/octet-stream\r\nX-Bz-Content-Sha1: " + sum)
                .withConnectionTimeoutMs (30000).withStatusCode (&status)
                .withProgressCallback ([&] (int sent, int) { if (progress && ! progress (juce::jmin (size, (juce::int64) sent))) { stopped = true; return false; } return true; }));
        if (stopped) return Stopped;
        const Answer a { status, in != nullptr ? juce::JSON::parse (in->readEntireStreamAsString()) : juce::var() };
        last = resultOf (a);
        if (last == Ok) { usedBytes += size; return Ok; }
        if (last == Full) return Full;
        juce::Thread::sleep (300 << turn);
    }
    return last;
}

Space::Result Space::download (const Item& item, const juce::File& to, const Progress& progress)
{
    juce::TemporaryFile temp (to);
    to.getParentDirectory().createDirectory();
    Result last = NoInternet;
    for (int turn = 0; turn < 4; ++turn)
    {
        if (token.isEmpty())
            if (last = connect(); last != Ok) return last;
        int status = 0;
        auto in = juce::URL (files + "/file/" + bucketName + "/" + escaped (prefix + item.name)).createInputStream (
            juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress).withExtraHeaders ("Authorization: " + token)
                .withConnectionTimeoutMs (20000).withStatusCode (&status));
        if (status == 401) { token.clear(); last = Refused; continue; }
        if (in != nullptr && status == 200)
        {
            temp.getFile().deleteFile();
            juce::FileOutputStream out (temp.getFile());
            if (! out.openedOk()) return Failed;
            juce::HeapBlock<char> piece (1 << 16);
            juce::int64 done = 0;
            for (;;)
            {
                const int n = in->read (piece, 1 << 16);
                if (n <= 0) break;
                if (! out.write (piece, (size_t) n)) return Failed; // the disk is full
                done += n;
                if (progress && ! progress (done)) return Stopped;
            }
            out.flush();
            if (done == item.size && out.getStatus().wasOk()) return temp.overwriteTargetFileWithTemporary() ? Ok : Failed;
            last = NoInternet; // it broke off half way
        }
        else last = status == 0 ? NoInternet : Failed;
        juce::Thread::sleep (300 << turn);
    }
    return last;
}

Space::Result Space::remove (const Item& item)
{
    const auto a = ask ("b2_delete_file_version", object ({ { "fileName", prefix + item.name }, { "fileId", item.id } }));
    const auto r = resultOf (a);
    if (r == Ok) usedBytes = juce::jmax ((juce::int64) 0, usedBytes - item.size);
    return r;
}
} // namespace cloud
