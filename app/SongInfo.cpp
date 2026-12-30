#include "SongInfo.h"

namespace songinfo
{
// ---------------------------------------------------------------------------------------------
// Covers
// ---------------------------------------------------------------------------------------------
juce::File coversFolder (const Library& l) { return l.rootFolder().getChildFile ("Copertine"); }

static juce::MemoryBlock jpeg (const juce::Image& image)
{
    juce::MemoryBlock block;
    if (image.isNull()) return block;
    const float scale = juce::jmin (1.0f, 500.0f / (float) juce::jmax (image.getWidth(), image.getHeight()));
    const int w = juce::jmax (1, juce::roundToInt ((float) image.getWidth() * scale)), h = juce::jmax (1, juce::roundToInt ((float) image.getHeight() * scale));
    juce::Image flat (juce::Image::RGB, w, h, true);
    {
        juce::Graphics g (flat);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (image, flat.getBounds().toFloat());
    }
    juce::JPEGImageFormat format;
    format.setQuality (0.85f);
    juce::MemoryOutputStream out (block, false);
    format.writeImageToStream (flat, out);
    out.flush();
    return block;
}

static std::string storeCover (const Library& l, const juce::MemoryBlock& data)
{
    if (data.getSize() < 100) return {};
    // named after its content: the songs of an album share one file
    juce::uint64 hash = 14695981039346656037ull;
    for (size_t i = 0; i < data.getSize(); ++i) hash = (hash ^ (juce::uint8) data[i]) * 1099511628211ull;
    const auto name = juce::String::toHexString ((juce::int64) hash) + ".jpg";
    const auto f = coversFolder (l).getChildFile (name);
    if (! f.existsAsFile())
    {
        f.getParentDirectory().createDirectory();
        if (! f.replaceWithData (data.getData(), data.getSize())) return {};
    }
    return name.toStdString();
}

std::string saveCover (const Library& l, const juce::Image& image) { return image.isNull() ? std::string() : storeCover (l, jpeg (image)); }

juce::Image cover (const Library& l, const std::string& name)
{
    if (name.empty()) return {};
    const auto n = juce::File::createLegalFileName (juce::String (name));
    return juce::ImageCache::getFromFile (coversFolder (l).getChildFile (n));
}

// ---------------------------------------------------------------------------------------------
// Tags
// ---------------------------------------------------------------------------------------------
static pbc::Tags tagsOf (const juce::File& f)
{
    juce::FileInputStream in (f);
    if (! in.openedOk()) return {};
    juce::uint8 head[12] {};
    if (in.read (head, 12) != 12) return {};
    juce::int64 at = 0, size = 0;
    if (std::memcmp (head, "ID3", 3) == 0)
        size = juce::jmin (in.getTotalLength(), (juce::int64) 16 * 1024 * 1024);
    else if (std::memcmp (head, "RIFF", 4) == 0 || std::memcmp (head, "FORM", 4) == 0)
    {
        const bool big = head[0] == 'F';
        while (! in.isExhausted()) // chunk after chunk, up to "id3 "
        {
            char id[4];
            if (in.read (id, 4) != 4) break;
            const auto n = (juce::int64) (juce::uint32) (big ? in.readIntBigEndian() : in.readInt());
            if (std::memcmp (id, "id3 ", 4) == 0 || std::memcmp (id, "ID3 ", 4) == 0) { at = in.getPosition(); size = juce::jmin (n, (juce::int64) 16 * 1024 * 1024); break; }
            if (! in.setPosition (in.getPosition() + n + (n & 1))) break;
        }
    }
    if (size <= 0) return {};
    in.setPosition (at);
    juce::MemoryBlock b;
    // the tag says how long it is: the audio after it is not read
    juce::uint8 h[10] {};
    in.read (h, 10);
    if (std::memcmp (h, "ID3", 3) != 0) return {};
    size = juce::jmin (size, (juce::int64) ((h[6] & 127) << 21 | (h[7] & 127) << 14 | (h[8] & 127) << 7 | (h[9] & 127)) + 10);
    in.setPosition (at);
    in.readIntoMemoryBlock (b, (std::ptrdiff_t) size);
    return pbc::readId3 (static_cast<const uint8_t*> (b.getData()), b.getSize());
}

Found lookInFiles (const juce::Array<juce::File>& files)
{
    Found r;
    for (int i = 0; i < juce::jmin (24, files.size()); ++i)
    {
        const auto t = tagsOf (files[i]);
        auto take = [] (juce::String& into, const std::string& s) { if (into.isEmpty()) into = juce::String::fromUTF8 (s.c_str()).trim(); };
        take (r.artist, t.artist);
        take (r.album, t.album);
        take (r.bpm, t.bpm);
        take (r.key, t.key);
        if (r.cover.isNull() && ! t.picture.empty())
            r.cover = juce::ImageFileFormat::loadFrom (t.picture.data(), t.picture.size());
        if (r.artist.isNotEmpty() && r.album.isNotEmpty() && r.cover.isValid()) break;
    }
    if (r.cover.isNull() && ! files.isEmpty())
    {
        auto pictures = files[0].getParentDirectory().findChildFiles (juce::File::findFiles | juce::File::ignoreHiddenFiles, false, "*.jpg;*.jpeg;*.png");
        for (const auto& p : pictures) // the only one, or the one that says so
            if (pictures.size() == 1 || p.getFileName().containsIgnoreCase ("cover") || p.getFileName().containsIgnoreCase ("copertina") || p.getFileName().containsIgnoreCase ("folder"))
                if (p.getSize() < 30 * 1024 * 1024)
                {
                    r.cover = juce::ImageFileFormat::loadFrom (p);
                    if (r.cover.isValid()) break;
                }
    }
    if (r.bpm.getDoubleValue() < 30.0) r.bpm.clear();
    return r;
}

// ---------------------------------------------------------------------------------------------
// The .sequenza file
// ---------------------------------------------------------------------------------------------
static constexpr const char* kind = "sequenza-brano";

juce::File folderOf (const pbc::Song& s)
{
    for (const auto& t : s.tracks)
        if (juce::File::isAbsolutePath (juce::String (t.file)))
            return juce::File (juce::String (t.file)).getParentDirectory();
    return {};
}

juce::String toSidecar (const Library& l, const pbc::Song& song, const juce::File& folder, juce::int64 stamp) { return toSidecar (coversFolder (l), song, folder, stamp); }

juce::String toSidecar (const juce::File& covers, const pbc::Song& song, const juce::File& folder, juce::int64 stamp)
{
    auto s = song;
    // versions the app rendered stay on this computer: they are prepared again elsewhere
    if (s.activeVersion >= 0 && (size_t) s.activeVersion < s.versions.size() && s.versions[(size_t) s.activeVersion].generated) s.activeVersion = -1;
    for (int i = (int) s.versions.size(); --i >= 0;)
        if (s.versions[(size_t) i].generated)
        {
            s.versions.erase (s.versions.begin() + i);
            if (s.activeVersion > i) --s.activeVersion;
        }
    s.relinkFiles ([&folder] (const std::string& p) -> std::string
    {
        if (! juce::File::isAbsolutePath (juce::String (p))) return {};
        const juce::File f { juce::String (p) };
        if (! f.isAChildOf (folder)) return {};
        return f.getRelativePathFrom (folder).replaceCharacter ('\\', '/').toStdString();
    });
    auto v = Library::songToVar (s);
    auto* o = v.getDynamicObject();
    o->setProperty ("file", kind);
    o->setProperty ("stamp", stamp);
    if (! song.cover.empty())
    {
        juce::MemoryBlock b;
        if (covers.getChildFile (juce::File::createLegalFileName (juce::String (song.cover))).loadFileAsData (b))
            o->setProperty ("coverData", juce::Base64::toBase64 (b.getData(), b.getSize()));
    }
    return juce::JSON::toString (v, false);
}

static juce::var parsed (const juce::File& f)
{
    if (! f.existsAsFile() || f.getSize() > 20 * 1024 * 1024) return {};
    auto v = juce::JSON::parse (f);
    return v.isObject() && v["file"].toString() == kind ? v : juce::var();
}

juce::int64 stampOf (const juce::File& f) { const auto v = parsed (f); return v.isObject() ? (juce::int64) v["stamp"] : 0; }

std::optional<pbc::Song> fromSidecar (const Library& l, const juce::File& f)
{
    const auto v = parsed (f);
    if (! v.isObject()) return std::nullopt;
    auto s = Library::songFromVar (v);
    const auto folder = f.getParentDirectory();
    s.relinkFiles ([&folder] (const std::string& p) -> std::string
    {
        const juce::String path = juce::String (p).replaceCharacter ('\\', '/');
        if (juce::File::isAbsolutePath (juce::String (p)) && juce::File (juce::String (p)).existsAsFile()) return {};
        const auto here = path.startsWithChar ('/') || path.containsChar (':') ? folder.getChildFile (path.fromLastOccurrenceOf ("/", false, false)) : folder.getChildFile (path);
        // relative names always become this folder's; an absolute one from another computer only if it is here
        return here.existsAsFile() || ! juce::File::isAbsolutePath (juce::String (p)) ? here.getFullPathName().toStdString() : std::string();
    });
    s.cover.clear();
    juce::MemoryOutputStream data;
    if (juce::Base64::convertFromBase64 (data, v["coverData"].toString()) && data.getDataSize() > 0
        && juce::ImageFileFormat::loadFrom (data.getData(), data.getDataSize()).isValid())
        s.cover = storeCover (l, data.getMemoryBlock());
    return s;
}

juce::File sidecarFor (const juce::Array<juce::File>& files)
{
    if (files.isEmpty()) return {};
    const auto folder = files[0].getParentDirectory();
    juce::StringArray given;
    for (const auto& f : files) given.addIfNotAlreadyThere (f.getFileName().toLowerCase());
    juce::File best;
    for (const auto& f : folder.findChildFiles (juce::File::findFiles | juce::File::ignoreHiddenFiles, false, juce::String ("*.") + extension))
    {
        const auto v = parsed (f);
        const auto* tracks = v["tracks"].getArray();
        if (tracks == nullptr || tracks->isEmpty()) continue;
        bool all = true; // every track of the saved work is among the files (a track taken out of the song may be left over)
        for (const auto& t : *tracks) all = all && given.contains (t["file"].toString().replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false).toLowerCase());
        if (! all) continue;
        const bool old = f.getFileNameWithoutExtension().contains (" (precedente");
        const bool bestOld = best.getFileNameWithoutExtension().contains (" (precedente");
        if (best == juce::File() || (bestOld && ! old) || (bestOld == old && f.getLastModificationTime() > best.getLastModificationTime())) best = f;
    }
    return best;
}

// ---------------------------------------------------------------------------------------------
// Writing them
// ---------------------------------------------------------------------------------------------
static juce::File linksFile (const Library& l) { return l.rootFolder().getChildFile ("collegamenti.json"); }

void Writer::load()
{
    links.clear();
    const auto v = juce::JSON::parse (linksFile (library));
    if (auto* o = v.getDynamicObject())
        for (const auto& p : o->getProperties())
            links[p.name.toString()] = { p.value["path"].toString(), (juce::int64) p.value["stamp"] };
    // the work done before these files existed
    for (const auto& s : library.songs())
        if (! s.song.isEmpty() && s.song.analysed && links.count (s.id) == 0)
            waiting[s.id] = juce::Time::getMillisecondCounter();
}

void Writer::saveLinks() const
{
    auto* o = new juce::DynamicObject();
    for (const auto& [id, l] : links)
    {
        auto* e = new juce::DynamicObject();
        e->setProperty ("path", l.path);
        e->setProperty ("stamp", l.stamp);
        o->setProperty (juce::Identifier (id), juce::var (e));
    }
    linksFile (library).replaceWithText (juce::JSON::toString (juce::var (o), false));
}

void Writer::changed (const juce::String& id) { if (id.isNotEmpty()) waiting[id] = juce::Time::getMillisecondCounter(); }
void Writer::adopt (const juce::String& id, const juce::File& f) { links[id] = { f.getFullPathName(), stampOf (f) }; saveLinks(); }
void Writer::removed (const juce::String& id) { waiting.erase (id); if (links.erase (id) > 0) saveLinks(); } // the file stays: the work is not lost
juce::File Writer::fileFor (const juce::String& id) const { const auto it = links.find (id); return it != links.end() ? juce::File (it->second.path) : juce::File(); }

void Writer::tick()
{
    finish();
    if (working) return; // one at a time
    const auto now = juce::Time::getMillisecondCounter();
    for (const auto& [id, when] : waiting)
        if (now - when > 3000)
        {
            Job job;
            const juce::String which (id); // (a copy: the entry goes away)
            if (! prepare (which, job)) return;
            working = true;
            pool.addJob ([this, job = std::move (job)]
            {
                Link made;
                if (perform (job, made))
                {
                    const std::lock_guard<std::mutex> l (resultLock);
                    results.push_back ({ job.id, made });
                }
                working = false;
            });
            return;
        }
}

void Writer::finish()
{
    std::vector<std::pair<juce::String, Link>> done;
    {
        const std::lock_guard<std::mutex> l (resultLock);
        done.swap (results);
    }
    for (const auto& [id, l] : done) if (library.findSong (id) != nullptr) links[id] = l;
    if (! done.empty()) saveLinks();
}

void Writer::flush()
{
    pool.removeAllJobs (false, 20000); // the one being written ends
    working = false;
    finish();
    std::vector<juce::String> ids;
    for (const auto& w : waiting) ids.push_back (w.first);
    for (const auto& id : ids) write (id);
}

bool Writer::write (const juce::String& id)
{
    while (working) juce::Thread::sleep (2);
    finish();
    Job job;
    Link made;
    if (! prepare (id, job) || ! perform (job, made)) return false;
    links[id] = made;
    saveLinks();
    return true;
}

bool Writer::prepare (const juce::String& id, Job& job)
{
    waiting.erase (id);
    if (! writes) return false;
    auto* ls = library.findSong (id);
    if (ls == nullptr || ls->song.isEmpty() || ! ls->song.analysed) return false;
    job.id = id;
    job.song = ls->song;
    job.covers = coversFolder (library);
    job.folder = folderOf (ls->song);
    const auto title = juce::File::createLegalFileName (juce::String (ls->song.title)).trim();
    job.base = title.isEmpty() ? juce::String ("Brano") : title;
    for (const auto& [other, l] : links)
        if (other != id && library.findSong (other) != nullptr) job.taken.push_back (l.path);
    if (links.count (id) > 0) job.old = links[id];
    return job.folder != juce::File();
}

bool Writer::perform (const Job& job, Link& made)
{
    const auto& folder = job.folder;
    const auto& base = job.base;
    const auto& old = job.old;
    if (! folder.isDirectory() || ! folder.hasWriteAccess()) return false; // a disk that is not here

    // its name: the title, unless another song of the library already uses it
    juce::File target;
    for (int n = 1; n < 100; ++n)
    {
        target = folder.getChildFile (base + (n > 1 ? " " + juce::String (n) : juce::String()) + "." + extension);
        if (std::find (job.taken.begin(), job.taken.end(), target.getFullPathName()) == job.taken.end()) break;
    }

    const auto there = parsed (target);
    if (target.existsAsFile())
    {
        const auto stamp = there.isObject() ? (juce::int64) there["stamp"] : 0;
        if (stamp != old.stamp || old.path != target.getFullPathName()) // written by another computer, or by a song that was here before
        {
            // the same work under another name of ours needs no copy
            const auto ours = juce::JSON::parse (toSidecar (job.covers, job.song, folder, stamp));
            if (juce::JSON::toString (ours, true) != juce::JSON::toString (there, true)
                && ! target.moveFileTo (target.getSiblingFile (base + " (precedente)." + extension).getNonexistentSibling()))
                return false;
        }
        else if (juce::JSON::toString (juce::JSON::parse (toSidecar (job.covers, job.song, folder, stamp)), true) == juce::JSON::toString (there, true))
        {
            made = old;
            return true; // nothing new
        }
    }
    const auto stamp = juce::Time::currentTimeMillis();
    {
        juce::TemporaryFile tmp (target);
        if (! tmp.getFile().replaceWithText (toSidecar (job.covers, job.song, folder, stamp), false, false, "\n") || ! tmp.overwriteTargetFileWithTemporary())
            return false;
    }
    if (old.path.isNotEmpty() && old.path != target.getFullPathName()) // the title changed: the file under the old one goes
        if (const juce::File before (old.path); before.getParentDirectory() == folder && stampOf (before) == old.stamp && old.stamp != 0)
            before.deleteFile();
    made.path = target.getFullPathName();
    made.stamp = stamp;
    return true;
}

// ---------------------------------------------------------------------------------------------
// The square
// ---------------------------------------------------------------------------------------------
void CoverWell::paint (juce::Graphics& g)
{
    const auto square = getLocalBounds().removeFromLeft (getHeight()).toFloat().reduced (1.0f);
    const float round = ui::corner (8.0f);
    g.setColour (ui::solid (ui::col::panelHi));
    g.fillRoundedRectangle (square, round);
    if (image.isValid())
    {
        juce::Path p;
        p.addRoundedRectangle (square, round);
        const juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (p);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (image, square, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
    }
    else
    {
        g.setColour (ui::col::textDim);
        g.setFont (ui::font (26.0f));
        g.drawText ("+", square, juce::Justification::centred);
    }
    if (over)
    {
        g.setColour (ui::col::accent);
        g.drawRoundedRectangle (square, round, 2.0f);
    }
    g.setColour (ui::col::text);
    g.setFont (ui::font (14.0f));
    auto r = getLocalBounds().withTrimmedLeft (getHeight() + 12);
    g.drawText ("Copertina", r.removeFromTop (r.getHeight() / 2), juce::Justification::bottomLeft);
    g.setColour (ui::col::textDim);
    g.setFont (ui::font (13.0f));
    g.drawText (image.isValid() ? "Clicca per cambiarla" : "Clicca o trascina un'immagine", r, juce::Justification::topLeft);
}

void CoverWell::take (const juce::File& f)
{
    if (auto i = juce::ImageFileFormat::loadFrom (f); i.isValid())
    {
        image = std::move (i);
        if (onChange) onChange();
    }
    repaint();
}

void CoverWell::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition())) return;
    juce::Component::SafePointer<CoverWell> safe (this);
    auto choose = [safe]
    {
        if (safe == nullptr) return;
        safe->chooser = std::make_unique<juce::FileChooser> ("Scegli la copertina", juce::File::getSpecialLocation (juce::File::userPicturesDirectory), "*.jpg;*.jpeg;*.png");
        safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& c)
        {
            if (safe != nullptr && c.getResult().existsAsFile()) safe->take (c.getResult());
        });
    };
    if (! e.mods.isPopupMenu() || image.isNull()) { choose(); return; }
    juce::PopupMenu m;
    m.addItem ("Cambia...", choose);
    m.addItem ("Togli", [safe] { if (safe != nullptr) { safe->image = {}; safe->repaint(); if (safe->onChange) safe->onChange(); } });
    m.showMenuAsync (juce::PopupMenu::Options());
}
} // namespace songinfo
