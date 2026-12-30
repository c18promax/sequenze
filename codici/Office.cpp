#include "Office.h"
#if ! JUCE_WINDOWS
 #include <sys/stat.h>
#endif

static juce::var object (std::initializer_list<std::pair<const char*, juce::var>> all)
{
    auto* o = new juce::DynamicObject();
    for (const auto& [k, v] : all) o->setProperty (k, v);
    return juce::var (o);
}

Office::Office (juce::File store, juce::String s) : file (std::move (store)), server (std::move (s))
{
    const auto v = juce::JSON::parse (file);
    secret.fromBase64Encoding (v["firma"].toString());
    pub.fromBase64Encoding (v["pubblica"].toString());
    masterId = v["keyId"].toString(); masterKey = v["key"].toString(); bucketId = v["secchio"].toString();
    if (const auto* a = v["persone"].getArray())
        for (const auto& x : *a)
        {
            Person p;
            p.id = x["id"].toString(); p.name = x["nome"].toString(); p.keyId = x["keyId"].toString(); p.text = x["codice"].toString(); p.folder = x["cartella"].toString();
            p.made = (int) x["fatto"]; p.days = (int) x["giorni"]; p.lastDay = (int) x["fine"]; p.gigabytes = (double) x["gb"]; p.blocked = (bool) x["bloccato"];
            all.push_back (p);
        }
    if (secret.getSize() != 64 || pub.getSize() != 32)
    {
        if (file.existsAsFile()) file.copyFileTo (file.getSiblingFile (file.getFileName() + ".vecchio")); // never lost: with it go all the codes given
        permit::newKeys (secret, pub);
        save();
    }
}

bool Office::save() const
{
    juce::Array<juce::var> list;
    for (const auto& p : all)
        list.add (object ({ { "id", p.id }, { "nome", p.name }, { "keyId", p.keyId }, { "codice", p.text }, { "cartella", p.folder }, { "fatto", p.made }, { "giorni", p.days }, { "fine", p.lastDay }, { "gb", p.gigabytes }, { "bloccato", p.blocked } }));
    const auto v = object ({ { "firma", secret.toBase64Encoding() }, { "pubblica", pub.toBase64Encoding() }, { "keyId", masterId }, { "key", masterKey }, { "secchio", bucketId }, { "persone", list } });
    file.getParentDirectory().createDirectory();
    juce::TemporaryFile t (file);
    if (! t.getFile().replaceWithText (juce::JSON::toString (v))) return false;
   #if ! JUCE_WINDOWS
    chmod (t.getFile().getFullPathName().toRawUTF8(), 0600); // the other users of the computer cannot read it
   #endif
    return t.overwriteTargetFileWithTemporary();
}

Person* Office::find (const juce::String& id)
{
    for (auto& p : all) if (p.id == id) return &p;
    return nullptr;
}

juce::String Office::authorize()
{
    int status = 0;
    auto in = juce::URL (server + "/b2api/v3/b2_authorize_account").createInputStream (
        juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress).withExtraHeaders ("Authorization: Basic " + juce::Base64::toBase64 (masterId + ":" + masterKey))
            .withConnectionTimeoutMs (15000).withStatusCode (&status));
    if (status == 401) return "Backblaze non riconosce la chiave";
    if (in == nullptr || status != 200) return "Backblaze non risponde";
    const auto v = juce::JSON::parse (in->readEntireStreamAsString());
    const auto s = v["apiInfo"]["storageApi"];
    if (const auto* c = s["capabilities"].getArray(); c == nullptr || ! c->contains ("writeKeys") || ! c->contains ("deleteKeys") || ! c->contains ("writeBuckets"))
        return "Serve la Master Application Key";
    account = v["accountId"].toString(); token = v["authorizationToken"].toString(); api = s["apiUrl"].toString();
    return {};
}

juce::String Office::ask (const juce::String& what, const juce::var& with, juce::var& body)
{
    for (int turn = 0;; ++turn)
    {
        if (token.isEmpty())
            if (const auto e = authorize(); e.isNotEmpty()) return e;
        with.getDynamicObject()->setProperty ("accountId", account);
        int status = 0;
        auto in = juce::URL (api + "/b2api/v3/" + what).withPOSTData (juce::JSON::toString (with, true)).createInputStream (
            juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData).withExtraHeaders ("Authorization: " + token + "\r\nContent-Type: application/json")
                .withConnectionTimeoutMs (20000).withStatusCode (&status));
        body = in != nullptr ? juce::JSON::parse (in->readEntireStreamAsString()) : juce::var();
        if (status == 200) return {};
        if (status == 401 && turn == 0) { token.clear(); continue; }
        if (status == 0) return "Backblaze non risponde";
        return "Backblaze: " + (body["message"].toString().isNotEmpty() ? body["message"].toString() : body["code"].toString() + " " + juce::String (status));
    }
}

juce::String Office::link (const juce::String& id, const juce::String& key)
{
    const auto oldId = masterId, oldKey = masterKey, oldBucket = bucketId;
    masterId = id.trim(); masterKey = key.trim(); token.clear();
    auto undo = [&] (const juce::String& e) { masterId = oldId; masterKey = oldKey; bucketId = oldBucket; token.clear(); return e; };
    juce::var b;
    if (const auto e = ask ("b2_list_buckets", object ({}), b); e.isNotEmpty()) return undo (e);
    bucketId.clear();
    if (const auto* a = b["buckets"].getArray())
        for (const auto& x : *a)
            if (x["bucketName"].toString().startsWith ("sequenze-libreria-") && x["bucketType"].toString() == "allPrivate") bucketId = x["bucketId"].toString();
    if (bucketId.isEmpty()) // its name has to be the only one in the world
    {
        const auto name = "sequenze-libreria-" + juce::Uuid().toString().substring (0, 12);
        if (const auto e = ask ("b2_create_bucket", object ({ { "bucketName", name }, { "bucketType", "allPrivate" } }), b); e.isNotEmpty()) return undo (e);
        bucketId = b["bucketId"].toString();
    }
    return save() ? juce::String() : juce::String ("Il disco e' pieno");
}

juce::String Office::takeKey (Person& p)
{
    if (p.keyId.isEmpty()) return {};
    juce::var b;
    const auto e = ask ("b2_delete_key", object ({ { "applicationKeyId", p.keyId } }), b);
    if (e.isNotEmpty() && b["code"].toString() != "bad_request") return e; // (bad_request: it is gone already)
    p.keyId.clear();
    return {};
}

juce::String Office::give (Person& p, int days)
{
    const int now = permit::today();
    permit::Code c;
    c.id = juce::Uuid().toString().substring (0, 10);
    c.name = p.name; c.days = days; c.startBy = now + daysToStart; c.lastDay = now + daysToStart + days - 1; c.gigabytes = p.gigabytes;
    juce::Array<juce::var> can { "listFiles", "readFiles", "writeFiles", "deleteFiles" };
    juce::var b;
    if (const auto e = ask ("b2_create_key", object ({ { "capabilities", can }, { "keyName", "sequenze-" + p.folder }, { "bucketId", bucketId }, { "namePrefix", p.folder + "/" },
                                                       { "validDurationInSeconds", (juce::int64) (daysToStart + days + daysAfter) * 86400 } }), b); e.isNotEmpty()) return e;
    c.keyId = b["applicationKeyId"].toString(); c.key = b["applicationKey"].toString();
    if (! c.cloud()) return "Backblaze non ha dato la chiave";
    p.keyId = c.keyId; p.made = now; p.days = days; p.lastDay = c.lastDay; p.blocked = false;
    p.text = permit::write (c, secret);
    return {};
}

juce::String Office::add (const juce::String& name, int days, double gigabytes)
{
    if (name.trim().isEmpty()) return "Scrivi il nome";
    Person p;
    p.id = juce::Uuid().toString().substring (0, 8); p.name = name.trim(); p.gigabytes = gigabytes;
    p.folder = "p" + p.id;
    if (const auto e = give (p, days); e.isNotEmpty()) return e;
    all.push_back (p);
    return save() ? juce::String() : juce::String ("Il disco e' pieno");
}

juce::String Office::renew (const juce::String& id, int days)
{
    auto* p = find (id);
    if (p == nullptr) return "Non c'e' piu'";
    auto fresh = *p;
    const auto e = give (fresh, days); // first the new key, then the old one goes: never without
    if (e.isNotEmpty()) return e;
    auto old = *p;
    *p = fresh;
    if (! save()) return "Il disco e' pieno";
    takeKey (old);
    return {};
}

juce::String Office::block (const juce::String& id)
{
    auto* p = find (id);
    if (p == nullptr) return "Non c'e' piu'";
    if (const auto e = takeKey (*p); e.isNotEmpty()) return e;
    p->blocked = true; p->text.clear();
    return save() ? juce::String() : juce::String ("Il disco e' pieno");
}
