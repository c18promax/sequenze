#include "Access.h"
#include <cstring>
extern "C" {
#include <monocypher.h>
}

namespace permit
{
static const char* const mark = "SEQ1.";

static juce::String toText (const juce::MemoryBlock& b)
{
    return juce::Base64::toBase64 (b.getData(), b.getSize()).replaceCharacter ('+', '-').replaceCharacter ('/', '_').trimCharactersAtEnd ("=");
}
static bool fromText (juce::String t, juce::MemoryBlock& out)
{
    t = t.replaceCharacter ('-', '+').replaceCharacter ('_', '/');
    while (t.length() % 4 != 0) t << "=";
    juce::MemoryOutputStream o (out, false);
    return juce::Base64::convertFromBase64 (o, t);
}

int today() { return (int) (juce::Time::getCurrentTime().toMilliseconds() / 86400000); }

void newKeys (juce::MemoryBlock& secret, juce::MemoryBlock& publicKey)
{
    uint8_t seed[32];
    auto r = juce::Random::getSystemRandom();
    // the system's own random numbers where there are any; the rest is only a fallback mixed in
    juce::MemoryBlock pool;
    { juce::FileInputStream u (juce::File ("/dev/urandom")); if (u.openedOk()) { char b[64]; if (u.read (b, 64) == 64) pool.append (b, 64); } }
    for (int i = 0; i < 4; ++i) { const auto u = juce::Uuid(); pool.append (u.getRawData(), 16); }
    const auto t = juce::Time::getHighResolutionTicks(); pool.append (&t, sizeof (t));
    const auto x = r.nextInt64(); pool.append (&x, sizeof (x));
    crypto_blake2b (seed, 32, (const uint8_t*) pool.getData(), pool.getSize());
    secret.setSize (64); publicKey.setSize (32);
    crypto_eddsa_key_pair ((uint8_t*) secret.getData(), (uint8_t*) publicKey.getData(), seed);
}

juce::String write (const Code& c, const juce::MemoryBlock& secret)
{
    jassert (secret.getSize() == 64);
    auto* o = new juce::DynamicObject();
    const juce::var v (o);
    o->setProperty ("i", c.id); o->setProperty ("n", c.name); o->setProperty ("d", c.days);
    o->setProperty ("b", c.startBy); o->setProperty ("e", c.lastDay);
    if (c.cloud()) { o->setProperty ("k", c.keyId); o->setProperty ("s", c.key); o->setProperty ("g", c.gigabytes); }
    const auto json = juce::JSON::toString (v, true);
    juce::MemoryBlock all (json.toRawUTF8(), json.getNumBytesAsUTF8());
    uint8_t signature[64];
    crypto_eddsa_sign (signature, (const uint8_t*) secret.getData(), (const uint8_t*) all.getData(), all.getSize());
    all.append (signature, 64);
    return mark + toText (all);
}

std::optional<Code> read (const juce::String& given, const juce::MemoryBlock& publicKey)
{
    const auto t = given.removeCharacters (" \t\r\n\"<>*"); // chats break long lines
    const int at = t.indexOf (mark);
    juce::MemoryBlock all;
    if (at < 0 || publicKey.getSize() != 32 || t.length() > 4000 || ! fromText (t.substring (at + 5), all) || all.getSize() <= 64) return {};
    const auto n = all.getSize() - 64;
    const auto* bytes = (const uint8_t*) all.getData();
    if (crypto_eddsa_check (bytes + n, (const uint8_t*) publicKey.getData(), bytes, n) != 0) return {};
    const auto v = juce::JSON::parse (juce::String::fromUTF8 ((const char*) bytes, (int) n));
    if (! v.isObject()) return {};
    Code c;
    c.id = v["i"].toString(); c.name = v["n"].toString(); c.days = (int) v["d"];
    c.startBy = (int) v["b"]; c.lastDay = (int) v["e"];
    c.keyId = v["k"].toString(); c.key = v["s"].toString(); c.gigabytes = (double) v["g"];
    return c;
}

Pass::Pass (juce::File store, juce::MemoryBlock publicKey) : file (std::move (store)), key (std::move (publicKey)) {}

void Pass::load (int d)
{
    const auto v = juce::JSON::parse (file);
    text = v["codice"].toString();
    started = (int) v["inizio"];
    blocked = (bool) v["bloccato"];
    day = juce::jmax (d, (int) v["visto"]); // a clock put back does not give days
    work();
    if (now != None) save();
}

juce::String Pass::enter (const juce::String& given, int d)
{
    const auto c = read (given, key);
    if (! c) return "Codice non valido";
    d = juce::jmax (d, day);
    if (d > c->lastDay) return "Codice scaduto";
    const bool same = now != None && c->id == current.id;
    if (! same && d > c->startBy) return "Codice scaduto";
    text = given.removeCharacters (" \t\r\n\"<>*");
    if (! same) { started = d; blocked = false; }
    day = d;
    work();
    save();
    return {};
}

void Pass::setBlocked (bool b)
{
    if (blocked == b || now == None) return;
    blocked = b;
    if (! b) work(); // taken away while it is in use: nobody is stopped in the middle of a service
    save();
}

void Pass::work()
{
    const auto c = read (text, key);
    if (! c) { now = None; current = {}; end = 0; return; }
    current = *c;
    if (started <= 0 || started > day) started = day;
    end = juce::jmin (started + c->days - 1, c->lastDay);
    now = blocked ? Blocked : day > end ? Expired : Valid;
}

void Pass::save() const
{
    auto* o = new juce::DynamicObject();
    const juce::var v (o);
    o->setProperty ("codice", text); o->setProperty ("inizio", started); o->setProperty ("visto", day); o->setProperty ("bloccato", blocked);
    file.getParentDirectory().createDirectory();
    file.replaceWithText (juce::JSON::toString (v));
}
} // namespace permit
