#include "Shelf.h"
#include "Disk.h"
#include "SongInfo.h"

using R = cloud::Space::Result;

static juce::String cloudServer() { return juce::SystemStats::getEnvironmentVariable ("SEQUENZE_B2", "https://api.backblazeb2.com"); }

Shelf::Shelf (juce::String keyId, juce::String key, double gb, juce::File c, juce::File l)
    : juce::Thread ("Sequenze cloud"), space (std::move (keyId), std::move (key), (juce::int64) (gb * 1.0e9), cloudServer()), covers (std::move (c)), local (std::move (l))
{
    now.room = space.room();
    startThread (Priority::low); // never in the way of the audio
}

Shelf::~Shelf()
{
    alive.reset();
    stop = true;
    signalThreadShouldExit();
    notify();
    stopThread (30000);
}

template <typename F> void Shelf::tell (F&& f)
{
    juce::MessageManager::callAsync ([w = std::weak_ptr<int> (alive), f = std::forward<F> (f)] { if (w.lock() != nullptr) f(); });
}

Shelf::State Shelf::state() const { const std::lock_guard<std::mutex> l (lock); auto s = now; s.waiting = (int) jobs.size(); return s; }

void Shelf::add (Job j)
{
    { const std::lock_guard<std::mutex> l (lock); if (jobs.empty()) stop = false; jobs.push_back (std::move (j)); now.error.clear(); }
    notify();
}

void Shelf::cancel()
{
    const std::lock_guard<std::mutex> l (lock);
    jobs.clear();
    stop = true;
}

bool Shelf::go (float p)
{
    if (stop || threadShouldExit()) return false;
    const std::lock_guard<std::mutex> l (lock);
    now.progress = juce::jlimit (0.0f, 1.0f, p);
    return true;
}

void Shelf::run()
{
    while (! threadShouldExit())
    {
        Job j;
        {
            const std::lock_guard<std::mutex> l (lock);
            if (! jobs.empty()) { j = std::move (jobs.front()); jobs.erase (jobs.begin()); now.doing = j.what; now.progress = 0.0f; stop = false; }
        }
        if (j.work == nullptr) { wait (-1); continue; }
        const auto r = j.work();
        {
            const std::lock_guard<std::mutex> l (lock);
            now.doing.clear();
            if (r != R::Ok && r != R::Stopped) now.error = cloud::Space::text (r);
        }
        if (r == R::Ok || r == R::Refused) tell ([this, ok = r == R::Ok] { if (onAccess) onAccess (ok); });
    }
}

R Shelf::readAll()
{
    std::vector<cloud::Item> all;
    if (const auto r = space.list (all); r != R::Ok) return r;
    std::map<juce::String, Entry> songs;
    std::vector<Entry> lists;
    for (auto& i : all)
    {
        if (i.name.startsWith (listFolder)) { lists.push_back ({ i.name.fromFirstOccurrenceOf ("/", false, false).upToLastOccurrenceOf (".", false, false), i.size, { i } }); continue; }
        auto& e = songs[i.name.upToFirstOccurrenceOf ("/", false, false)];
        e.title = i.name.upToFirstOccurrenceOf ("/", false, false);
        e.bytes += i.size;
        e.items.push_back (std::move (i));
    }
    const std::lock_guard<std::mutex> l (lock);
    now.songs.clear();
    for (auto& [t, e] : songs) now.songs.push_back (std::move (e));
    std::sort (now.songs.begin(), now.songs.end(), [] (const Entry& a, const Entry& b) { return a.title.compareNatural (b.title) < 0; });
    now.setlists = std::move (lists);
    now.used = space.used();
    now.known = true;
    return R::Ok;
}

std::optional<Shelf::Entry> Shelf::entry (const juce::String& title) const
{
    const std::lock_guard<std::mutex> l (lock);
    for (const auto& e : now.songs) if (e.title == title) return e;
    return {};
}

juce::String Shelf::nameFor (const pbc::Song& s)
{
    const auto t = juce::File::createLegalFileName (juce::String (s.title)).replaceCharacters ("/\\", "--").trimCharactersAtStart ("~. ").trim();
    return t.isEmpty() ? juce::String ("Brano") : t;
}

bool Shelf::toOgg (const juce::File& in, const juce::File& out, const std::function<bool (float)>& progress)
{
    auto reader = disk::openReader (in, 2 << 20);
    if (reader == nullptr || reader->lengthInSamples <= 0) return false;
    juce::OggVorbisAudioFormat ogg;
    const auto options = ogg.getQualityOptions();
    int quality = 0;
    for (int i = 0; i < options.size(); ++i) if (options[i].getIntValue() <= 192) quality = i;
    const int ch = juce::jlimit (1, 2, (int) reader->numChannels);
    out.deleteFile();
    auto stream = std::make_unique<juce::FileOutputStream> (out);
    if (! stream->openedOk()) return false;
    std::unique_ptr<juce::AudioFormatWriter> w (ogg.createWriterFor (stream.get(), reader->sampleRate, (unsigned) ch, 16, {}, quality));
    if (w == nullptr) return false;
    stream.release();
    juce::AudioBuffer<float> b (2, 65536);
    for (juce::int64 p = 0; p < reader->lengthInSamples; p += b.getNumSamples())
    {
        const int n = (int) juce::jmin ((juce::int64) b.getNumSamples(), reader->lengthInSamples - p);
        reader->read (&b, 0, n, p, true, ch > 1);
        if (! w->writeFromAudioSampleBuffer (b, 0, n)) return false;
        if (progress && ! progress ((float) (p + n) / (float) reader->lengthInSamples)) return false;
    }
    return true;
}

R Shelf::put (pbc::Song song, const juce::String& title)
{
    const auto work = juce::File::createTempFile ("sequenze-cloud");
    if (! work.createDirectory()) return R::Failed;
    struct Clean { juce::File f; ~Clean() { f.deleteRecursively(); } } clean { work };

    // the keys given as files and the pads stay on this computer: here goes the song itself
    song.versions.clear();
    song.activeVersion = -1;
    song.pads.clear();

    // each file once, small: OGG, unless it is small already
    std::map<std::string, juce::File> made;
    int k = 0;
    const int count = juce::jmax (1, (int) song.tracks.size());
    for (auto& t : song.tracks)
    {
        const float from = (float) k / (float) count * 0.4f;
        ++k;
        if (t.file.empty()) continue;
        auto& out = made[t.file];
        if (out == juce::File())
        {
            const juce::File in { juce::String (t.file) };
            const auto name = juce::String (k).paddedLeft ('0', 2) + " " + juce::File::createLegalFileName (juce::String (t.name)).replaceCharacters ("/\\", "--");
            const bool small = in.hasFileExtension ("mp3;ogg");
            out = work.getChildFile (name + (small ? in.getFileExtension().toLowerCase() : juce::String (".ogg")));
            if (small ? ! in.copyFileTo (out) : ! toOgg (in, out, [&] (float p) { return go (from + p * 0.4f / (float) count); }))
                return stop || threadShouldExit() ? R::Stopped : R::Failed;
        }
        t.file = out.getFullPathName().toStdString();
    }
    const auto side = work.getChildFile (songFile);
    if (! side.replaceWithText (songinfo::toSidecar (covers, song, work, juce::Time::currentTimeMillis()), false, false, "\n")) return R::Failed;

    juce::int64 total = side.getSize(), done = 0;
    for (const auto& [f, out] : made) total += out.getSize();
    if (const auto r = readAll(); r != R::Ok) return r;
    const auto old = entry (title);
    if (space.used() - (old ? old->bytes : 0) + total > space.room()) return R::Full;
    if (old) for (const auto& i : old->items) if (const auto r = space.remove (i); r != R::Ok) return r; // the versions of before would take room

    auto one = [&] (const juce::File& f)
    {
        const auto r = space.upload (f, title + "/" + f.getFileName(), [&] (juce::int64 sent) { return go (0.4f + 0.6f * (float) (done + sent) / (float) total); });
        done += f.getSize();
        return r;
    };
    for (const auto& [f, out] : made) if (const auto r = one (out); r != R::Ok) return r;
    if (const auto r = one (side); r != R::Ok) return r; // last: with it the song is whole
    return readAll();
}

R Shelf::get (const juce::String& title)
{
    const auto e = entry (title);
    if (! e) return R::Failed;
    const auto folder = local.getChildFile (title);
    juce::int64 done = 0;
    cloud::Item side;
    auto one = [&] (const cloud::Item& i)
    {
        const auto to = folder.getChildFile (i.name.fromFirstOccurrenceOf ("/", false, false));
        if (! to.isAChildOf (folder)) return R::Failed;
        const auto r = space.download (i, to, [&] (juce::int64 n) { return go ((float) (done + n) / (float) juce::jmax ((juce::int64) 1, e->bytes)); });
        done += i.size;
        return r;
    };
    for (const auto& i : e->items)
    {
        if (i.name.endsWith (songFile)) { side = i; continue; }
        if (const auto r = one (i); r != R::Ok) return r;
    }
    if (side.name.isEmpty()) return R::Failed; // an upload that never ended
    if (const auto r = one (side); r != R::Ok) return r;
    tell ([this, f = folder.getChildFile (songFile)] { if (onSong) onSong (f); });
    return R::Ok;
}

void Shelf::look() { add ({ "Leggo il cloud", [this] { return readAll(); } }); }
void Shelf::send (const pbc::Song& s) { const auto t = nameFor (s); add ({ "Carico " + t, [this, s, t] { return put (s, t); } }); }
void Shelf::fetch (const juce::String& t) { add ({ "Scarico " + t, [this, t] { return get (t); } }); }

void Shelf::remove (const juce::String& t, bool setlist)
{
    add ({ "Elimino " + t, [this, t, setlist]
    {
        std::vector<Entry> all;
        { const std::lock_guard<std::mutex> l (lock); all = setlist ? now.setlists : now.songs; }
        for (const auto& e : all)
            if (e.title == t)
                for (const auto& i : e.items) if (const auto r = space.remove (i); r != R::Ok) return r;
        return readAll();
    } });
}

void Shelf::sendSetlist (const juce::String& name, const juce::String& json)
{
    const auto n = juce::File::createLegalFileName (name).replaceCharacters ("/\\", "--");
    add ({ "Carico la scaletta", [this, n, json]
    {
        juce::TemporaryFile t (".json");
        if (! t.getFile().replaceWithText (json)) return R::Failed;
        std::vector<Entry> before;
        { const std::lock_guard<std::mutex> l (lock); before = now.setlists; }
        if (const auto r = space.upload (t.getFile(), listFolder + n + ".json"); r != R::Ok) return r;
        for (const auto& e : before) if (e.title == n) for (const auto& i : e.items) space.remove (i);
        return readAll();
    } });
}

void Shelf::fetchSetlist (const juce::String& name)
{
    add ({ "Scarico la scaletta", [this, name]
    {
        std::vector<Entry> all;
        { const std::lock_guard<std::mutex> l (lock); all = now.setlists; }
        for (const auto& e : all)
            if (e.title == name && ! e.items.empty())
            {
                juce::TemporaryFile t (".json");
                if (const auto r = space.download (e.items[0], t.getFile()); r != R::Ok) return r;
                const auto v = juce::JSON::parse (t.getFile());
                if (const auto* s = v["songs"].getArray())
                    for (const auto& x : *s)
                    {
                        const auto title = x["title"].toString();
                        if (here (title) || ! entry (title)) continue;
                        { const std::lock_guard<std::mutex> l (lock); now.doing = "Scarico " + title; }
                        if (const auto r = get (title); r != R::Ok) return r;
                    }
                tell ([this, name, v] { if (onSetlist) onSetlist (name, v); });
                return R::Ok;
            }
        return R::Failed;
    } });
}
