#include "Library.h"
#include "Ltc.h"
#include "Keys.h"
#include "Parts.h"

namespace
{
juce::var obj() { return juce::var (new juce::DynamicObject()); }
void set (juce::var& o, const char* k, const juce::var& v) { o.getDynamicObject()->setProperty (k, v); }
juce::String str (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
std::string std8 (const juce::var& v) { return v.toString().toStdString(); }
double num (const juce::var& o, const char* k, double def) { const auto& v = o[k]; return v.isVoid() ? def : (double) v; }
int inum (const juce::var& o, const char* k, int def) { const auto& v = o[k]; return v.isVoid() ? def : (int) v; }
bool bval (const juce::var& o, const char* k, bool def) { const auto& v = o[k]; return v.isVoid() ? def : (bool) v; }
} // namespace

Library::Library (juce::File rootFolder) : root (std::move (rootFolder)) {}

[[maybe_unused]] static juce::File withOldNameMoved (const juce::File& parent)
{
    const auto now = parent.getChildFile ("Sequenze");
    const auto old = parent.getChildFile ("PlaybackCustom");
    if (! now.exists() && old.isDirectory())
        old.moveFileTo (now); // the app was called "Playback Custom": keep the user's songs and settings
    return now;
}

#if PBC_FREE_PITCH
// The first time: a copy of the songs, setlists and settings of Sequenze, which is only read. The keys that it had
// prepared stay there: here they are made again, with this engine.
bool Library::copyFrom (const juce::File& from, const juce::File& to)
{
    if (to.exists() || ! from.getChildFile ("Canzoni").isDirectory()) return false;
    const auto half = to.getSiblingFile (to.getFileName() + " (copia)"); // whole, or not at all
    half.deleteRecursively();
    bool ok = half.getChildFile ("Canzoni").createDirectory().wasOk() && half.getChildFile ("Scalette").createDirectory().wasOk();
    for (const auto& f : from.getChildFile ("Canzoni").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        auto v = juce::JSON::parse (f);
        auto* o = v.getDynamicObject();
        if (o == nullptr) continue;
        juce::Array<juce::var> kept;
        int active = -1;
        if (const auto* a = v["versions"].getArray())
            for (int i = 0; i < a->size(); ++i)
                if (! (bool) a->getReference (i)["generata"])
                {
                    if (i == (int) v["activeVersion"]) active = kept.size();
                    kept.add (a->getReference (i));
                }
        o->setProperty ("versions", kept);
        o->setProperty ("activeVersion", active);
        ok = ok && writeAtomically (half.getChildFile ("Canzoni").getChildFile (f.getFileName()), juce::JSON::toString (v));
    }
    for (const auto& f : from.getChildFile ("Scalette").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        ok = ok && f.copyFileTo (half.getChildFile ("Scalette").getChildFile (f.getFileName())); // with the keys chosen
    }
    if (const auto covers = from.getChildFile ("Copertine"); covers.isDirectory()) ok = covers.copyDirectoryTo (half.getChildFile ("Copertine")) && ok;
    if (auto v = juce::JSON::parse (from.getChildFile ("impostazioni.json")); v.getDynamicObject() != nullptr)
    {
        v.getDynamicObject()->setProperty ("localCopies", false); // not the same setlist twice on this disk
        ok = ok && writeAtomically (half.getChildFile ("impostazioni.json"), juce::JSON::toString (v));
    }
    if (ok && half.moveFileTo (to)) return true;
    half.deleteRecursively();
    return false;
}

juce::File Library::defaultFolder()
{
    static const auto f = []
    {
        const auto documents = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        copyFrom (documents.getChildFile ("Sequenze"), documents.getChildFile (PBC_APP_NAME));
        return documents.getChildFile (PBC_APP_NAME);
    }();
    return f;
}

juce::File Library::appDataFolder()
{
    static const auto f = []
    {
        const auto data = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
        const auto ours = data.getChildFile (PBC_APP_NAME), theirs = data.getChildFile ("Sequenze");
        if (! ours.exists() && ours.createDirectory())
            theirs.getChildFile ("audio.xml").copyFileTo (ours.getChildFile ("audio.xml"));
        return ours;
    }();
    return f;
}
#else
juce::File Library::defaultFolder()
{
    static const auto f = withOldNameMoved (juce::File::getSpecialLocation (juce::File::userDocumentsDirectory));
    return f;
}

juce::File Library::appDataFolder()
{
    static const auto f = withOldNameMoved (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory));
    return f;
}
#endif

juce::String Library::newId()
{
    return juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S-") + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()).substring (0, 6);
}

bool Library::writeAtomically (const juce::File& f, const juce::String& text)
{
    f.getParentDirectory().createDirectory();
    juce::TemporaryFile tmp (f);
    if (! tmp.getFile().replaceWithText (text, false, false, "\n"))
        return false;
    return tmp.overwriteTargetFileWithTemporary();
}

// ---- JSON --------------------------------------------------------------------------------------------

juce::var Library::songToVar (const pbc::Song& s)
{
    auto o = obj();
    set (o, "format", 1);
    set (o, "title", str (s.title));
    set (o, "key", str (s.key));
    if (! s.artist.empty()) set (o, "artist", str (s.artist));
    if (! s.album.empty()) set (o, "album", str (s.album));
    if (! s.cover.empty()) set (o, "cover", str (s.cover));
    if (s.manualOutputs) set (o, "manualOutputs", true);
    set (o, "lengthSeconds", s.lengthSeconds);
    set (o, "analysed", s.analysed);
    set (o, "userEditedStructure", s.userEditedStructure);
    if (s.meterChosen) { set (o, "meterChosen", true); set (o, "chartBpm", s.chartBpm); }
    if (! s.ltcStart.empty()) set (o, "ltcStart", str (s.ltcStart));
    set (o, "activeVersion", s.activeVersion);

    auto tempo = obj();
    set (tempo, "bpm", s.tempo.initialBpm());
    set (tempo, "numerator", s.tempo.timeSignature().numerator);
    set (tempo, "denominator", s.tempo.timeSignature().denominator);
    if (s.tempo.timeSignature().slow) set (tempo, "slow", true);
    set (tempo, "firstBarSeconds", s.tempo.firstBarSeconds());
    juce::Array<juce::var> changes;
    for (const auto& c : s.tempo.tempoChanges())
    {
        auto ch = obj();
        set (ch, "beat", c.beat);
        set (ch, "bpm", c.bpm);
        changes.add (ch);
    }
    set (tempo, "changes", changes);
    set (o, "tempo", tempo);

    juce::Array<juce::var> tracks;
    for (const auto& t : s.tracks)
    {
        auto v = obj();
        set (v, "name", str (t.name));
        set (v, "file", str (t.file));
        set (v, "active", t.active);
        set (v, "stereo", t.stereo);
        set (v, "outputPair", t.outputPair);
        set (v, "monoOutput", t.monoOutput);
        set (v, "gainDb", t.gainDb);
        if (t.muted) set (v, "muted", true);
        set (v, "pan", t.pan);
        set (v, "role", t.role);
        set (v, "lufs", t.measuredLufs);
        set (v, "truePeak", t.measuredTruePeak);
        tracks.add (v);
    }
    set (o, "tracks", tracks);

    juce::Array<juce::var> sections;
    for (const auto& sc : s.sections)
    {
        auto v = obj();
        set (v, "name", str (sc.name));
        set (v, "shortName", str (sc.shortName));
        set (v, "colour", (juce::int64) sc.colour);
        set (v, "startBar", sc.startBar);
        set (v, "lengthBars", sc.lengthBars);
        set (v, "loop", sc.loop);
        set (v, "part", sc.part);
        set (v, "id", sc.id);
        set (v, "loopMask", (juce::int64) sc.loopMask);
        if (sc.appClick >= 0) set (v, "appClick", sc.appClick);
        sections.add (v);
    }
    set (o, "sections", sections);

    juce::Array<juce::var> pads;
    for (const auto& p : s.pads)
    {
        auto v = obj();
        set (v, "key", str (p.key));
        set (v, "file", str (p.file));
        set (v, "gainDb", p.gainDb);
        pads.add (v);
    }
    set (o, "pads", pads);

    juce::Array<juce::var> versions;
    for (const auto& kv : s.versions)
    {
        auto v = obj();
        set (v, "key", str (kv.key));
        set (v, "semitones", kv.semitones);
        set (v, "generata", kv.generated);
        set (v, "cacheFolder", str (kv.cacheFolder));
        juce::Array<juce::var> files;
        for (const auto& f : kv.files) files.add (str (f));
        set (v, "files", files);
        versions.add (v);
    }
    set (o, "versions", versions);

    juce::Array<juce::var> arrs;
    for (const auto& a : s.arrangements)
    {
        auto v = obj();
        set (v, "name", str (a.name));
        juce::Array<juce::var> ids;
        for (int id : a.blocks) ids.add (id);
        set (v, "blocks", ids);
        arrs.add (v);
    }
    set (o, "arrangements", arrs);
    set (o, "activeArrangement", s.activeArrangement);
    set (o, "nextSectionId", s.nextSectionId);
    set (o, "generatedGuide", s.generatedGuide);
    set (o, "guideInArrangements", juce::String (s.originalGuideInArrangements ? "base" : "generata"));
    set (o, "clickGainDb", s.clickGainDb);
    set (o, "clickOn", s.clickOn);
    set (o, "guideGainDb", s.guideGainDb);
    set (o, "guideMuted", s.guideMuted);
    set (o, "padGainDb", s.padGainDb);
    set (o, "padMuted", s.padMuted);
    set (o, "padSound", s.padSound);
    set (o, "padFile", juce::String (s.padFile));
    set (o, "padKey", juce::String (s.padKey));
    set (o, "padCutoffHz", s.padCutoffHz);
    juce::Array<juce::var> lanes;
    for (const auto& l : s.loopLanes)
    {
        auto v = obj();
        set (v, "name", str (l.name));
        set (v, "file", str (l.file));
        set (v, "gainDb", l.gainDb);
        if (l.muted) set (v, "muted", true);
        set (v, "monoOutput", l.monoOutput);
        set (v, "outputPair", l.outputPair);
        set (v, "sourceBpm", l.sourceBpm);
        lanes.add (v);
    }
    set (o, "loopLanes", lanes);
    return o;
}

pbc::Song Library::songFromVar (const juce::var& o)
{
    pbc::Song s;
    s.title = std8 (o["title"]);
    s.key = std8 (o["key"]);
    s.artist = std8 (o["artist"]);
    s.album = std8 (o["album"]);
    s.cover = std8 (o["cover"]);
    s.manualOutputs = bval (o, "manualOutputs", false);
    s.lengthSeconds = num (o, "lengthSeconds", 0.0);
    s.analysed = bval (o, "analysed", false);
    s.meterChosen = bval (o, "meterChosen", false);
    s.chartBpm = num (o, "chartBpm", 0.0);
    s.userEditedStructure = bval (o, "userEditedStructure", false);
    if (pbc::Timecode tc; pbc::parseTimecode (std8 (o["ltcStart"]), tc)) s.ltcStart = pbc::timecodeText (tc);

    const auto& t = o["tempo"];
    s.tempo = pbc::TempoMap (num (t, "bpm", 120.0), { inum (t, "numerator", 4), inum (t, "denominator", 4), bval (t, "slow", false) },
                             num (t, "firstBarSeconds", 0.0));
    if (auto* changes = t["changes"].getArray())
        for (const auto& c : *changes)
            s.tempo.addTempoChange (num (c, "beat", 0.0), num (c, "bpm", 120.0));

    if (auto* a = o["tracks"].getArray())
        for (const auto& v : *a)
        {
            pbc::Track tr;
            tr.name = std8 (v["name"]);
            tr.file = std8 (v["file"]);
            tr.active = bval (v, "active", true);
            tr.stereo = bval (v, "stereo", true);
            tr.outputPair = inum (v, "outputPair", 0);
            tr.monoOutput = inum (v, "monoOutput", -1);
            tr.gainDb = (float) num (v, "gainDb", 0.0);
            tr.muted = (bool) v["muted"];
            tr.pan = (float) num (v, "pan", 0.0);
            tr.role = inum (v, "role", 0);
            tr.measuredLufs = (float) num (v, "lufs", -100.0);
            tr.measuredTruePeak = (float) num (v, "truePeak", -100.0);
            s.tracks.push_back (tr);
        }

    if (auto* a = o["sections"].getArray())
        for (const auto& v : *a)
        {
            pbc::Section sc;
            sc.name = std8 (v["name"]);
            sc.shortName = std8 (v["shortName"]);
            sc.colour = (uint32_t) (juce::int64) v["colour"];
            sc.startBar = inum (v, "startBar", 0);
            sc.lengthBars = juce::jmax (1, inum (v, "lengthBars", 1));
            sc.loop = bval (v, "loop", false);
            sc.part = inum (v, "part", -1);
            sc.id = inum (v, "id", 0);
            sc.loopMask = (uint32_t) (juce::int64) num (v, "loopMask", 0.0);
            sc.appClick = inum (v, "appClick", -1);
            s.sections.push_back (sc);
        }

    if (auto* a = o["pads"].getArray())
        for (const auto& v : *a)
            s.pads.push_back ({ std8 (v["key"]), std8 (v["file"]), (float) num (v, "gainDb", 0.0) });

    if (auto* a = o["versions"].getArray())
        for (const auto& v : *a)
        {
            pbc::KeyVersion kv;
            kv.key = std8 (v["key"]);
            kv.semitones = inum (v, "semitones", 0);
            kv.generated = bval (v, "generata", false);
            auto moved = [] (std::string path) // folders renamed from "PlaybackCustom" to "Sequenze"
            {
                const std::string from = "/PlaybackCustom/", to = "/Sequenze/";
                const auto at = path.find (from);
                if (at != std::string::npos && ! juce::File (juce::String (path)).exists())
                    path.replace (at, from.size(), to);
                return path;
            };
            kv.cacheFolder = moved (std8 (v["cacheFolder"]));
            if (auto* files = v["files"].getArray())
                for (const auto& f : *files) kv.files.push_back (moved (std8 (f)));
            // a prepared version whose cache was deleted is dropped
            if (kv.generated && ! juce::File (juce::String (kv.cacheFolder)).isDirectory())
                continue;
            s.versions.push_back (kv);
        }
    if (auto* a = o["arrangements"].getArray())
        for (const auto& v : *a)
        {
            pbc::Arrangement arr;
            arr.name = std8 (v["name"]);
            if (auto* ids = v["blocks"].getArray())
                for (const auto& id : *ids) arr.blocks.push_back ((int) id);
            s.arrangements.push_back (arr);
        }
    s.activeArrangement = inum (o, "activeArrangement", -1);
    s.nextSectionId = inum (o, "nextSectionId", 1);
    s.generatedGuide = bval (o, "generatedGuide", false);
    // the song's own guide unless the generated one was chosen (the old key defaulted to the generated
    // guide without asking: it is not read any more)
    s.originalGuideInArrangements = o["guideInArrangements"].toString() != "generata";
    s.clickGainDb = (float) num (o, "clickGainDb", 0.0);
    s.clickOn = inum (o, "clickOn", -1);
    s.guideGainDb = (float) num (o, "guideGainDb", 0.0);
    s.guideMuted = bval (o, "guideMuted", false);
    s.padGainDb = (float) num (o, "padGainDb", -3.0);
    s.padMuted = bval (o, "padMuted", false);
    s.padSound = inum (o, "padSound", 0);
    s.padFile = std8 (o["padFile"]);
    s.padKey = std8 (o["padKey"]);
    s.padCutoffHz = (float) num (o, "padCutoffHz", 20000.0);
    if (auto* a = o["loopLanes"].getArray())
        for (const auto& v : *a)
        {
            pbc::LoopLane l;
            l.name = std8 (v["name"]);
            l.file = std8 (v["file"]);
            l.gainDb = (float) num (v, "gainDb", 0.0);
            l.muted = (bool) v["muted"];
            l.monoOutput = inum (v, "monoOutput", -1);
            l.outputPair = inum (v, "outputPair", 0);
            l.sourceBpm = num (v, "sourceBpm", 0.0);
            s.loopLanes.push_back (l);
        }
    s.syncArrangements(); // gives ids to songs saved before arrangements existed
    pbc::renumberParts (s); // names follow the current part names (e.g. "Coro" instead of "Ritornello")
    s.activeVersion = inum (o, "activeVersion", -1);
    if (s.activeVersion >= (int) s.versions.size())
        s.activeVersion = -1;
    return s;
}

juce::String Library::songToJson (const pbc::Song& s)
{
    return juce::JSON::toString (songToVar (s), false);
}

// ---- files -------------------------------------------------------------------------------------------

void Library::loadAll()
{
    songList.clear();
    setlistList.clear();
    savedJson.clear();

    for (const auto& f : root.getChildFile ("Canzoni").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        const auto v = juce::JSON::parse (f);
        if (! v.isObject())
            continue;
        LibrarySong ls { f.getFileNameWithoutExtension(), songFromVar (v) };
        savedJson[ls.id] = songToJson (ls.song);
        songList.push_back (std::move (ls));
    }
    std::sort (songList.begin(), songList.end(), [] (const LibrarySong& a, const LibrarySong& b)
               { return juce::String (a.song.title).compareNatural (juce::String (b.song.title)) < 0; });

    // every song has its own timecode: those that have one first, then the new ones
    for (size_t i = 0; i < songList.size(); ++i)
        if (const auto own = songList[i].song.ltcStart; ! own.empty())
            for (size_t j = 0; j < i; ++j)
                if (songList[j].song.ltcStart == own) { songList[i].song.ltcStart.clear(); break; }
    for (auto& ls : songList)
        if (ls.song.ltcStart.empty())
        {
            auto s = ls.song;
            s.ltcStart = freeLtcStart (ls.id);
            updateSong (ls.id, s);
        }

    for (const auto& f : root.getChildFile ("Scalette").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        const auto v = juce::JSON::parse (f);
        if (! v.isObject())
            continue;
        Setlist s;
        s.id = f.getFileNameWithoutExtension();
        s.name = v["name"].toString();
        if (auto* a = v["songs"].getArray())
            for (const auto& id : *a)
                if (findSong (id.toString()) != nullptr)
                    s.songIds.add (id.toString());
        if (auto* k = v["keys"].getDynamicObject())
            for (const auto& p : k->getProperties())
                s.keys[p.name.toString()] = p.value.toString();
        if (auto* t = v["transitions"].getDynamicObject())
            for (const auto& p : t->getProperties())
            {
                Transition tr;
                tr.mode = (TransitionMode) juce::jlimit (0, 4, (int) p.value["mode"]);
                tr.continuePad = p.value.hasProperty ("continuePad") ? (bool) p.value["continuePad"] : true;
                s.transitions[p.name.toString()] = tr;
            }
        setlistList.push_back (s);
    }
    std::sort (setlistList.begin(), setlistList.end(), [] (const Setlist& a, const Setlist& b) { return a.id < b.id; });
}

const char* transitionName (TransitionMode m)
{
    switch (m)
    {
        case TransitionMode::CueNext:   return "Prepara la prossima";
        case TransitionMode::Stay:      return "Resta";
        case TransitionMode::AutoLink:  return "AutoLink";
        case TransitionMode::Overlap:   return "Sovrapponi";
        case TransitionMode::Crossfade: return "Dissolvenza";
    }
    return "";
}

LibrarySong* Library::findSong (const juce::String& id)
{
    for (auto& s : songList)
        if (s.id == id) return &s;
    return nullptr;
}

const LibrarySong* Library::songWithLtcStart (const std::string& start, const juce::String& except) const
{
    for (const auto& s : songList)
        if (s.id != except && s.song.ltcStart == start) return &s;
    return nullptr;
}

std::string Library::freeLtcStart (const juce::String& id) const
{
    std::vector<pbc::LtcSpan> used;
    for (const auto& s : songList)
        if (pbc::Timecode tc; s.id != id && pbc::parseTimecode (s.song.ltcStart, tc))
            used.push_back ({ tc.hours * 3600.0 + tc.minutes * 60.0 + tc.seconds + tc.frames / 30.0, s.song.lengthSeconds });
    return pbc::nextLtcStart (used);
}

juce::String Library::addSong (const pbc::Song& song)
{
    LibrarySong ls { newId(), song };
    if (ls.song.ltcStart.empty() || songWithLtcStart (ls.song.ltcStart, {}) != nullptr) ls.song.ltcStart = freeLtcStart ({});
    songList.push_back (ls);
    savedJson.erase (ls.id);
    updateSong (ls.id, ls.song);
    return ls.id;
}

bool Library::updateSong (const juce::String& id, const pbc::Song& song)
{
    auto* ls = findSong (id);
    if (ls == nullptr)
        return false;
    const auto start = ls->song.ltcStart;
    ls->song = song;
    if (ls->song.ltcStart.empty()) ls->song.ltcStart = start; // (never lost on the way)
    const auto json = songToJson (ls->song);
    if (savedJson[id] == json)
        return false;
    if (writeAtomically (songFile (id), juce::JSON::toString (songToVar (ls->song), false)))
        savedJson[id] = json;
    if (onSongSaved) onSongSaved (id);
    return true;
}

void Library::removeSong (const juce::String& id)
{
    songList.erase (std::remove_if (songList.begin(), songList.end(), [&] (const LibrarySong& s) { return s.id == id; }), songList.end());
    songFile (id).deleteFile();
    savedJson.erase (id);
    for (auto& sl : setlistList)
        if (sl.songIds.contains (id))
        {
            sl.songIds.removeString (id);
            saveSetlist (sl);
        }
}

Setlist* Library::findSetlist (const juce::String& id)
{
    for (auto& s : setlistList)
        if (s.id == id) return &s;
    return nullptr;
}

juce::String Library::addSetlist (const juce::String& name)
{
    Setlist s;
    s.id = newId();
    s.name = name;
    setlistList.push_back (s);
    saveSetlist (s);
    return s.id;
}

void Library::saveSetlist (const Setlist& s)
{
    auto o = obj();
    set (o, "format", 1);
    set (o, "name", s.name);
    juce::Array<juce::var> ids;
    for (const auto& id : s.songIds) ids.add (id);
    set (o, "songs", ids);
    auto ks = obj();
    for (const auto& [id, code] : s.keys)
        if (s.songIds.contains (id)) ks.getDynamicObject()->setProperty (juce::Identifier (id), code);
    set (o, "keys", ks);
    auto tr = obj();
    for (const auto& [id, t] : s.transitions)
        if (s.songIds.contains (id) && (t.mode != TransitionMode::CueNext || ! t.continuePad))
        {
            auto e = obj();
            set (e, "mode", (int) t.mode);
            set (e, "continuePad", t.continuePad);
            tr.getDynamicObject()->setProperty (juce::Identifier (id), e);
        }
    set (o, "transitions", tr);
    writeAtomically (setlistFile (s.id), juce::JSON::toString (o, false));
}

void Library::keepKeys (const juce::String& songId)
{
    const auto* ls = findSong (songId);
    if (ls == nullptr) return;
    const juce::String now (pbc::keyCode (ls->song, ls->song.activeVersion));
    for (auto& sl : setlistList)
        if (sl.songIds.contains (songId) && sl.keyOf (songId).isEmpty())
        {
            sl.keys[songId] = now;
            saveSetlist (sl);
        }
}

void Library::setKeyIn (const juce::String& setlistId, const juce::String& songId, const juce::String& code)
{
    keepKeys (songId);
    if (auto* sl = findSetlist (setlistId); sl != nullptr && sl->songIds.contains (songId) && sl->keyOf (songId) != code)
    {
        sl->keys[songId] = code;
        saveSetlist (*sl);
    }
}

void Library::replaceSong (const juce::String& gone, const juce::String& now, const std::function<juce::String (const juce::String&)>& newCode)
{
    keepKeys (gone);
    keepKeys (now);
    for (auto& sl : setlistList)
    {
        const int at = sl.songIds.indexOf (gone);
        if (at < 0) continue;
        if (sl.songIds.contains (now))
            sl.songIds.remove (at); // both were there: one row, with the key of the song that stays
        else
        {
            sl.songIds.set (at, now);
            sl.keys[now] = newCode (sl.keyOf (gone));
            if (const auto t = sl.transitions.find (gone); t != sl.transitions.end()) sl.transitions[now] = t->second;
        }
        sl.keys.erase (gone);
        sl.transitions.erase (gone);
        saveSetlist (sl);
    }
}

juce::File Library::backUp (const juce::String& songId) const
{
    const auto to = root.getChildFile ("Unite").getChildFile (songId + ".json");
    to.getParentDirectory().createDirectory();
    return songFile (songId).copyFileTo (to) ? to : juce::File();
}

void Library::removeSetlist (const juce::String& id)
{
    setlistList.erase (std::remove_if (setlistList.begin(), setlistList.end(), [&] (const Setlist& s) { return s.id == id; }), setlistList.end());
    setlistFile (id).deleteFile();
}

juce::var Library::loadSettings() const
{
    return juce::JSON::parse (root.getChildFile ("impostazioni.json"));
}

void Library::saveSettings (const juce::var& v) const
{
    writeAtomically (root.getChildFile ("impostazioni.json"), juce::JSON::toString (v, false));
}
