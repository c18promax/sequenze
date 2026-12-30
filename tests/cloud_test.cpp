// The personal code and the personal space: cloud_test http://127.0.0.1:<port of fake_b2.py>
#include "Access.h"
#include "Cloud.h"
#include "Office.h"
#include <cstdio>
static int bad = 0;
#define CHECK(x) do { if (! (x)) { ++bad; std::printf ("FAIL line %d: %s\n", __LINE__, #x); } } while (false)

int main (int argc, char** argv)
{
    const auto dir = juce::File::createTempFile ("prova"); dir.createDirectory();
    // ---- the code
    juce::MemoryBlock secret, pub, secret2, pub2;
    permit::newKeys (secret, pub); permit::newKeys (secret2, pub2);
    CHECK (secret != secret2);
    permit::Code c; c.id = "7"; c.name = juce::String::fromUTF8 ("Niccol\xc3\xb2"); c.days = 92; c.startBy = 1030; c.lastDay = 1121; c.keyId = "K"; c.key = "S"; c.gigabytes = 2;
    const auto text = permit::write (c, secret);
    std::printf ("codice: %d caratteri\n", text.length());
    const auto r = permit::read ("Ecco il codice:\n" + text.substring (0, 60) + "\n " + text.substring (60) + "\n", pub);
    CHECK (r && r->name == c.name && r->days == 92 && r->key == "S" && r->gigabytes == 2.0);
    CHECK (! permit::read (text, pub2)); // signed by somebody else
    int wrong = 0;
    for (int i = 5; i < text.length(); ++i) // any character changed
    {
        auto t = text.substring (0, i) + (text[i] == 'A' ? "B" : "A") + text.substring (i + 1);
        if (const auto x = permit::read (t, pub); x && (x->days != c.days || x->lastDay != c.lastDay)) ++wrong;
    }
    CHECK (wrong == 0);
    CHECK (! permit::read ("", pub) && ! permit::read ("SEQ1.", pub) && ! permit::read ("SEQ1.AAAA", pub));

    const auto store = dir.getChildFile ("accesso.json");
    { permit::Pass p (store, pub); p.load (1000); CHECK (p.state() == permit::Pass::None && ! p.canPlay());
      CHECK (p.enter ("SEQ1.no", 1000).isNotEmpty()); CHECK (p.enter (text, 1010).isEmpty()); CHECK (p.canPlay() && p.daysLeft() == 92 && p.lastDay() == 1101); }
    { permit::Pass p (store, pub); p.load (1101); CHECK (p.canPlay() && p.daysLeft() == 1); }
    { permit::Pass p (store, pub); p.load (1050); CHECK (p.daysLeft() == 1); }            // the clock put back
    { permit::Pass p (store, pub); p.load (1102); CHECK (p.state() == permit::Pass::Expired && ! p.canPlay()); CHECK (p.enter (text, 1102).isEmpty()); CHECK (! p.canPlay()); } // the same code again gives nothing
    { auto d = c; d.id = "8"; d.startBy = 1140; d.lastDay = 1231; permit::Pass p (store, pub); p.load (1110); CHECK (p.enter (permit::write (d, secret), 1110).isEmpty()); CHECK (p.canPlay() && p.daysLeft() == 92);
      p.setBlocked (true); CHECK (p.canPlay()); permit::Pass q (store, pub); q.load (1111); CHECK (q.state() == permit::Pass::Blocked); q.setBlocked (false); CHECK (q.canPlay()); }
    { permit::Pass p (dir.getChildFile ("altro.json"), pub); p.load (1031); CHECK (p.enter (text, 1031).isNotEmpty()); } // put in too late

    // ---- the space
    CHECK (cloud::sha1 ("abc", 3) == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK (cloud::sha1 ("", 0) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    if (argc > 1)
    {
        const juce::String at (argv[1]);
        auto tell = [&] (const juce::String& w) { juce::URL (at + "/_/" + w).readEntireTextStream(); };
        using S = cloud::Space;
        S space ("K", "S", 3000000, at);
        std::vector<cloud::Item> all;
        CHECK (space.connect() == S::Ok && space.list (all) == S::Ok && all.empty());
        juce::StringArray names { "Gloria/01 Click.ogg", juce::String::fromUTF8 ("Gloria/02 Perch\xc3\xa9 & co #1.ogg"), "Gloria/brano.sequenza", "Santo/01.ogg", "Santo/brano.sequenza" };
        juce::Random rnd (3);
        std::vector<juce::MemoryBlock> data;
        for (int i = 0; i < names.size(); ++i)
        {
            juce::MemoryBlock b ((size_t) (i == 1 ? 1500000 : 1000 + i * 63)); rnd.fillBitsRandomly (b.getData(), b.getSize()); data.push_back (b);
            const auto f = dir.getChildFile ("su" + juce::String (i)); f.replaceWithData (b.getData(), b.getSize());
            if (i == 2) tell ("fail=2");       // the first two tries go wrong
            if (i == 3) tell ("token=2");      // the permission of the day ran out
            CHECK (space.upload (f, names[i]) == S::Ok);
        }
        CHECK (space.list (all) == S::Ok && all.size() == 5);
        const auto sum = space.used();
        CHECK (sum > 1500000 && sum < 1510000);
        tell ("cut=1"); // a download that breaks off
        for (const auto& i : all)
        {
            const auto to = dir.getChildFile ("giu").getChildFile (i.name.replaceCharacter ('/', '_'));
            CHECK (space.download (i, to) == S::Ok);
            juce::MemoryBlock b; to.loadFileAsData (b);
            CHECK (names.indexOf (i.name) >= 0 && b == data[(size_t) names.indexOf (i.name)]);
        }
        std::vector<cloud::Item> one; CHECK (space.list (one, "Santo/") == S::Ok && one.size() == 2 && space.used() == sum);
        CHECK (space.upload (dir.getChildFile ("su1"), "Altro/x.ogg") == S::Full);
        CHECK (space.download (all[1], dir.getChildFile ("fermo"), [] (juce::int64) { return false; }) == S::Stopped && ! dir.getChildFile ("fermo").exists());
        CHECK (space.remove (all[0]) == S::Ok && space.list (all) == S::Ok && all.size() == 4);
        tell ("key=false"); tell ("token=3"); // taken away by who gave it
        CHECK (space.list (all) == S::Refused);
        // ---- the codes, given and taken
        tell ("key=true"); tell ("admin=true");
        const auto book = dir.getChildFile ("codici.json");
        juce::String text1, pk;
        {
            Office o (book, at);
            pk = o.publicKey();
            CHECK (! o.linked() && o.link ("K", "sbagliata").isNotEmpty() && ! o.linked());
            CHECK (o.link ("K", "S").isEmpty() && o.linked());
            CHECK (o.add ("  ", 92, 2).isNotEmpty() && o.people().empty());
            CHECK (o.add ("Anna", 92, 2).isEmpty() && o.add ("Luca", 92, 5).isEmpty() && o.people().size() == 2);
            text1 = o.people()[0].text;
        }
        auto keys = [&] { return juce::JSON::parse (juce::URL (at + "/_/keys").readEntireTextStream()); };
        {
            Office o (book, at); // opened again: the same key signs
            CHECK (o.linked() && o.publicKey() == pk && o.people().size() == 2);
            juce::MemoryBlock pub; pub.fromBase64Encoding (pk);
            const auto a = permit::read (text1, pub);
            CHECK (a && a->name == "Anna" && a->days == 92 && a->cloud() && a->gigabytes == 2.0);
            const auto k = keys()[juce::Identifier (a->keyId)];
            CHECK (k["namePrefix"].toString() == o.people()[0].folder + "/" && k["capabilities"].size() == 4 && (int) k["valid"] == 152 * 86400);
            CHECK (o.people()[0].folder != o.people()[1].folder);
            const auto id = o.people()[0].id;
            CHECK (o.renew (id, 92).isEmpty() && o.people()[0].text != text1);
            CHECK (! keys().hasProperty (juce::Identifier (a->keyId)) && keys().getDynamicObject()->getProperties().size() == 2);
            CHECK (o.block (id).isEmpty() && o.people()[0].blocked && keys().getDynamicObject()->getProperties().size() == 1);
            CHECK (o.renew (id, 92).isEmpty() && ! o.people()[0].blocked);
            CHECK (o.link ("K", "S").isEmpty()); // linked again: the same bucket, not another
            CHECK (keys()[juce::Identifier (permit::read (o.people()[0].text, pub)->keyId)]["bucketId"].toString() == "B0");
        }
        S nobody ("K", "S", 1000, "http://127.0.0.1:9"); CHECK (nobody.connect() == S::NoInternet);
    }
    dir.deleteRecursively();
    std::printf (bad == 0 ? "Access and cloud tests passed.\n" : "%d failed.\n", bad);
    return bad == 0 ? 0 : 1;
}
