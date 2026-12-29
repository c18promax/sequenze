#include "Disk.h"
#include <algorithm>
#include <cmath>
#include <list>
#if JUCE_MAC || JUCE_LINUX
 #include <fcntl.h>
 #include <pthread.h>
 #include <unistd.h>
#endif
#include <set>

namespace disk
{
// ---------------------------------------------------------------------------------------------
// BulkInput
// ---------------------------------------------------------------------------------------------
BulkInput::BulkInput (const juce::File& f, int windowBytes) : in (f), window (juce::jmax (4096, windowBytes))
{
    if (in.openedOk()) length = in.getTotalLength();
}

std::atomic<juce::int64> BulkInput::total { 0 };
std::atomic<int> BulkInput::pieces { 0 };

void BulkInput::forget()
{
    data.free();
    room = have = 0;
}

int BulkInput::read (void* dest, int bytes)
{
    bytes = (int) juce::jmin ((juce::int64) bytes, length - pos);
    if (whole != nullptr)
    {
        if (bytes <= 0) return 0;
        std::memcpy (dest, whole->data + pos, (size_t) bytes);
        pos += bytes;
        return bytes;
    }
    int done = 0;
    while (done < bytes)
    {
        if (pos >= start && pos < start + have)
        {
            const int n = (int) juce::jmin ((juce::int64) (bytes - done), start + have - pos);
            std::memcpy (static_cast<char*> (dest) + done, data + (pos - start), (size_t) n);
            pos += n;
            done += n;
            continue;
        }
        const int n = (int) juce::jmin ((juce::int64) window, length - pos);
        if (n > room) { data.malloc ((size_t) n); room = n; }
        have = 0;
        start = pos;
        if (! in.setPosition (pos)) break;
        have = juce::jmax (0, in.read (data, n));
        if (have == 0) break; // the disk is gone
        total += have;
        ++pieces;
    }
    return done;
}

// ---------------------------------------------------------------------------------------------
// WholeFile
// ---------------------------------------------------------------------------------------------
std::atomic<juce::int64> WholeFile::kept { 0 };

std::shared_ptr<const WholeFile> WholeFile::get (const juce::File& f, bool onlyIfThere)
{
    struct Known { std::weak_ptr<const WholeFile> file; juce::int64 size = 0, stamp = 0; };
    static std::mutex lock;
    static std::map<juce::String, Known> table;
    static const juce::int64 most = juce::jlimit ((juce::int64) 256, (juce::int64) 1536, (juce::int64) juce::SystemStats::getMemorySizeInMegabytes() / 8) << 20;
    const auto path = f.getFullPathName();
    const auto size = f.getSize(), stamp = f.getLastModificationTime().toMilliseconds();
    {
        const std::lock_guard<std::mutex> l (lock);
        if (const auto it = table.find (path); it != table.end() && it->second.size == size && it->second.stamp == stamp)
            if (auto there = it->second.file.lock())
                return there;
    }
    if (onlyIfThere || size <= 0 || size > (64 << 20) || kept.load() + size > most) return {};
    auto w = std::make_shared<WholeFile>();
    w->data.malloc ((size_t) size);
    w->size = size;
    kept += size;
    BulkInput in (f, 4 << 20);
    if (! in.ok()) return {};
    for (juce::int64 p = 0; p < size;)
    {
        const int n = in.read (w->data + p, (int) juce::jmin ((juce::int64) (4 << 20), size - p));
        if (n <= 0) return {}; // the disk is gone
        p += n;
    }
    const std::lock_guard<std::mutex> l (lock);
    for (auto it = table.begin(); it != table.end();) it = it->second.file.expired() ? table.erase (it) : std::next (it);
    table[path] = { w, size, stamp };
    return w;
}

// ---------------------------------------------------------------------------------------------
// Opening
// ---------------------------------------------------------------------------------------------
static juce::AudioFormatManager& formats()
{
    static juce::AudioFormatManager m;
    static const bool once = [] { m.registerBasicFormats(); return true; }();
    juce::ignoreUnused (once);
    return m;
}

static bool isCompressed (const juce::File& f) { return ! f.hasFileExtension ("wav;aif;aiff;bwf;w64;rf64"); }

// macOS reads all of an MP3 (twice) before it says how long it is; JUCE's reader only at the first long jump
#if JUCE_MAC
static constexpr bool systemWalks = true;
#else
static constexpr bool systemWalks = false;
#endif

static std::unique_ptr<juce::AudioFormatReader> readerFor (const juce::File& f, int windowBytes, BulkInput** input)
{
    auto& m = formats();
    for (int i = 0; i < m.getNumKnownFormats(); ++i)
    {
        auto* format = m.getKnownFormat (i);
        if (! format->canHandleFile (f)) continue;
        auto in = std::make_unique<BulkInput> (f, isCompressed (f) ? 256 * 1024 : 65536); // opening reads here and there
        if (! in->ok()) return {};
        if (f.hasFileExtension ("mp3;aac")) in->keep (WholeFile::get (f, ! systemWalks));
        auto* raw = in.get();
        if (std::unique_ptr<juce::AudioFormatReader> r { format->createReaderFor (in.release(), true) })
        {
            raw->setWindow (windowBytes);
            raw->forget();
            if (input != nullptr) *input = raw;
            return r;
        }
    }
    return {};
}

std::unique_ptr<juce::AudioFormatReader> openReader (const juce::File& original, int windowBytes, BulkInput** input)
{
    return readerFor (Copies::get().readable (original), windowBytes, input);
}

std::shared_ptr<AudioFile> AudioFile::open (const juce::File& original)
{
    static std::mutex tableLock;
    static std::map<juce::String, std::weak_ptr<AudioFile>> table;
    const auto source = Copies::get().readable (original);
    const auto key = original.getFullPathName();
    {
        const std::lock_guard<std::mutex> l (tableLock);
        if (const auto it = table.find (key); it != table.end())
            if (auto f = it->second.lock(); f != nullptr && f->source == source)
                if (source.getSize() == f->size && source.getLastModificationTime().toMilliseconds() == f->stamp) // not replaced meanwhile
                    return f;
    }
    auto f = std::make_shared<AudioFile>();
    f->original = original;
    f->source = source;
    f->compressed = isCompressed (source);
    f->reader = readerFor (source, 256 * 1024, &f->input);
    if (f->reader == nullptr || f->reader->numChannels < 1 || f->reader->lengthInSamples <= 0)
        return {};
    f->slowSeek = f->reader->getFormatName().containsIgnoreCase ("MP3 file");
    f->channels = juce::jlimit (1, 2, (int) f->reader->numChannels);
    f->size = source.getSize();
    f->stamp = source.getLastModificationTime().toMilliseconds();
    const std::lock_guard<std::mutex> l (tableLock);
    for (auto it = table.begin(); it != table.end();) it = it->second.expired() ? table.erase (it) : std::next (it);
    table[key] = f;
    return f;
}

// ---------------------------------------------------------------------------------------------
// The reader threads
// ---------------------------------------------------------------------------------------------
class Readers
{
public:
    static Readers& get() { static Readers r; return r; }

    void add (DiskStream* s) { const std::lock_guard<std::mutex> l (lock); streams.push_back (s); }
    void remove (DiskStream* s)
    {
        std::unique_lock<std::mutex> l (lock);
        served.wait (l, [s] { return ! s->busy; });
        streams.erase (std::remove (streams.begin(), streams.end(), s), streams.end());
    }
    void nudge()
    {
        ++nudges;
        { const std::lock_guard<std::mutex> l (lock); } // (one that is about to wait has either seen it or is waiting)
        wake.notify_all();
    }
    std::atomic<bool> pressed { false }; // someone who plays, or is about to, has little ahead

    ~Readers()
    {
        quit = true;
        wake.notify_all();
        for (auto& t : threads) t.join();
    }

private:
    // Two: while one decodes, the other reads. Every piece is one movement of the head either way.
    Readers() { for (int i = 0; i < 2; ++i) threads.emplace_back ([this, i] { run (i); }); }

    void run (int index)
    {
        juce::Thread::setCurrentThreadName ("Sequenze disk " + juce::String (index + 1));
       #if JUCE_MAC
        pthread_set_qos_class_self_np (QOS_CLASS_USER_INITIATED, 0); // the disk must keep up even with MainStage busy
       #endif
        std::unique_lock<std::mutex> l (lock);
        while (! quit)
        {
            const int seen = nudges.load();
            bool anySounding = false, press = false;
            DiskStream* best = nullptr;
            double bestScore = 1.0e9;
            for (auto* s : streams)
            {
                const auto use = s->use();
                if (use <= DiskStream::resting)
                {
                    if (use == DiskStream::parked && ! s->busy && s->ring.load() != nullptr) { best = s; bestScore = -1.0; break; } // its memory goes
                    continue;
                }
                const double b = s->buffered();
                anySounding |= use == DiskStream::sounding;
                press |= s->hungry() && b < (use == DiskStream::sounding ? 3.5 : use == DiskStream::wanted ? 2.0 : 0.6);
                if (s->busy || ! s->hungry()) continue;
                // who plays first, then who is waited for, then the rest: always the one with least ahead, in steps
                // so that those side by side on the disk are read one after the other
                const double score = std::floor (b * 4.0) * 0.25 + (use == DiskStream::sounding ? 0.0 : use == DiskStream::wanted ? 0.3 : 3.0);
                if (score < bestScore) { best = s; bestScore = score; }
            }
            pressed = press;
            if (best == nullptr)
            {
                if (index == 0 && ! press && prepareSeeks (l)) continue; // (the other thread goes on serving)
                if (index == 0) keepAwake (l);
                wake.wait_for (l, std::chrono::milliseconds (anySounding ? 20 : 250), [&] { return quit || nudges.load() != seen; });
                continue;
            }
            best->busy = true;
            l.unlock();
            best->fill();
            l.lock();
            best->busy = false;
            lastRead = juce::Time::getMillisecondCounter();
            served.notify_all();
        }
    }

    // MP3 where the system does not read them (Windows): the first long jump is slow, so it is made before it is needed
    bool prepareSeeks (std::unique_lock<std::mutex>& l)
    {
        for (auto* s : streams)
        {
            if (s->busy || s->file == nullptr || ! s->file->slowSeek || s->file->seekReady) continue;
            auto file = s->file;
            l.unlock();
            {
                const std::lock_guard<std::mutex> f (file->lock);
                file->input->keep (WholeFile::get (file->source));
                juce::AudioBuffer<float> one (2, 64);
                file->reader->read (&one, 0, 64, juce::jmax ((juce::int64) 0, file->reader->lengthInSamples - 4096), true, true);
                file->seekReady = true;
            }
            l.lock();
            return true;
        }
        return false;
    }

    // An external disk goes to sleep after some minutes (a sermon) and takes seconds to start again: while a song
    // that lives there is loaded, something never read before is read from it now and then.
    void keepAwake (std::unique_lock<std::mutex>& l)
    {
       #if JUCE_MAC || JUCE_LINUX
        const auto now = juce::Time::getMillisecondCounter();
        if (now - lastRead < 40000) return;
        for (auto* s : streams)
        {
            if (s->file == nullptr || ! isExternal (s->file->source)) continue;
            const auto path = s->file->source.getFullPathName();
            const auto size = s->file->size;
            l.unlock();
            if (const int fd = ::open (path.toRawUTF8(), O_RDONLY); fd >= 0)
            {
               #if JUCE_MAC
                fcntl (fd, F_NOCACHE, 1);
               #endif
                juce::HeapBlock<char> b (4096);
                const auto at = (juce::Random::getSystemRandom().nextInt64() & 0x7fffffffffffLL) % juce::jmax ((juce::int64) 1, size - 4096);
                juce::ignoreUnused (::pread (fd, b, 4096, (off_t) (at & ~4095LL)));
                ::close (fd);
            }
            l.lock();
            break;
        }
        lastRead = now;
       #else
        juce::ignoreUnused (l);
       #endif
    }

    std::mutex lock;
    std::condition_variable wake, served;
    std::vector<DiskStream*> streams;
    std::vector<std::thread> threads;
    std::atomic<int> nudges { 0 };
    std::atomic<bool> quit { false };
    juce::uint32 lastRead = 0;
};

void letGo (std::shared_ptr<void> streams)
{
    Readers::get(); // (made before the pool, so gone after it)
    static juce::ThreadPool pool { juce::ThreadPoolOptions{}.withThreadName ("Sequenze close").withNumberOfThreads (1) };
    pool.addJob ([s = std::move (streams)]() mutable { s.reset(); });
}

void giveWay (const std::function<bool()>& stop)
{
    while (Readers::get().pressed.load() && ! stop())
        juce::Thread::sleep (15);
}

// ---------------------------------------------------------------------------------------------
// DiskStream
// ---------------------------------------------------------------------------------------------
std::atomic<int> DiskStream::missed { 0 };

DiskStream::DiskStream (std::shared_ptr<AudioFile> f, int ch) : file (std::move (f)), channels (juce::jlimit (1, 2, ch))
{
    if (file != nullptr) Readers::get().add (this);
}

DiskStream::~DiskStream()
{
    if (file != nullptr) Readers::get().remove (this);
}

void DiskStream::prepare (double deviceRate, double secondsAhead)
{
    if (file == nullptr) return;
    Readers::get().remove (this); // nobody reads while it changes
    rate = deviceRate;
    ahead = secondsAhead;
    source = std::make_unique<ResamplingSource> (std::shared_ptr<juce::AudioFormatReader> (file, file->reader.get()), channels);
    source->prepareToPlay (0, deviceRate);
    length = source->getTotalLength();
    capacity = (int) ((ahead + 0.5) * rate);
    from = to = 0;
    quiet();
    ring = nullptr;
    quiet();
    memory.free();
    Readers::get().add (this);
    Readers::get().nudge();
}

void DiskStream::seek (juce::int64 sample)
{
    next = juce::jmax ((juce::int64) 0, sample);
    if (file != nullptr) Readers::get().nudge();
}

void DiskStream::setUse (Use u)
{
    if (wantedUse.exchange (u) != u && u != sounding) // (from the audio thread only `sounding` and `resting`: no system calls there)
        if (u != resting && file != nullptr) Readers::get().nudge();
}

double DiskStream::buffered() const
{
    const auto p = next.load(), a = from.load(), b = to.load();
    if (p >= length) return 1.0e6;
    return p < a || p >= b ? 0.0 : (double) (b - p) / rate;
}

bool DiskStream::hungry() const
{
    const auto p = next.load(), b = to.load();
    if (p >= length) return false;
    const double have = buffered();
    if (have > 0.0 && b >= length) return false;
    const double want = use() == wanted ? juce::jmin (3.0, ahead) : ahead;
    return have <= 0.0 || have + (have < 0.5 ? 0.6 : have < 2.0 ? 0.8 : 1.6) <= want;
}

bool DiskStream::ready (int samples) const
{
    if (file == nullptr) return true;
    const auto p = next.load();
    if (p >= length) return true;
    return p >= from.load() && juce::jmin (p + samples, length) <= to.load();
}

void DiskStream::quiet()
{
    while (inside.load() != 0) std::this_thread::yield();
}

void DiskStream::fill()
{
    if (use() == parked)
    {
        from = to = 0;
        ring = nullptr;
        quiet();
        memory.free();
        return;
    }
    if (ring.load() == nullptr)
    {
        memory.calloc ((size_t) capacity * (size_t) channels); // (pages never written cost nothing)
        ring = memory.get();
    }
    const auto p = next.load();
    auto a = from.load(), b = to.load();
    if (p < a || p > b || (p == b && a == b)) // somewhere else: from the start of the ring
    {
        to = a; // empty for the audio thread...
        from = to.load();
        quiet();
        origin = p;
        from = p;
        to = p;
        a = b = p;
    }
    const double have = (double) (b - p) / rate;
    const double seconds = have < 0.5 ? 0.6 : have < 2.0 ? 0.8 : 1.6;
    const int n = (int) juce::jmin ((juce::int64) (seconds * rate), length - b, (juce::int64) capacity - (b - p));
    if (n <= 0) return;
    if (b + n - a > capacity) // what was already played makes room
    {
        from = b + n - capacity;
        quiet();
    }

    juce::AudioBuffer<float> piece (channels, n);
    {
        const std::lock_guard<std::mutex> l (file->lock);
        if (file->slowSeek && ! file->seekReady && b > (juce::int64) (10.0 * rate)) file->input->keep (WholeFile::get (file->source));
        if (! file->compressed)
            file->input->setWindow (juce::jlimit (65536, 4 << 20, (int) ((double) n * file->reader->sampleRate / rate) * (int) file->reader->numChannels * (int) file->reader->bitsPerSample / 8 + 4096));
        source->setNextReadPosition (b);
        source->getNextAudioBlock (juce::AudioSourceChannelInfo (&piece, 0, n));
        if (! file->compressed) file->input->forget();
    }
    auto* out = memory.get();
    const int at = (int) ((b - origin) % capacity), first = juce::jmin (n, capacity - at);
    for (int ch = 0; ch < channels; ++ch)
    {
        auto* d = out + (size_t) ch * (size_t) capacity;
        juce::FloatVectorOperations::copy (d + at, piece.getReadPointer (ch), first);
        if (first < n) juce::FloatVectorOperations::copy (d, piece.getReadPointer (ch, first), n - first);
    }
    to = b + n;
}

void DiskStream::read (juce::AudioBuffer<float>& dest, int n)
{
    dest.clear (0, n);
    const auto p = next.load();
    if (file != nullptr && p < length)
    {
        ++inside;
        const auto* data = ring.load();
        const auto a = juce::jmax (p, from.load()), b = juce::jmin (p + n, to.load());
        if (data != nullptr && b > a)
        {
            const int m = (int) (b - a), offset = (int) (a - p);
            const int at = (int) ((a - origin) % capacity), first = juce::jmin (m, capacity - at);
            for (int ch = 0; ch < juce::jmin (channels, dest.getNumChannels()); ++ch)
            {
                const auto* s = data + (size_t) ch * (size_t) capacity;
                juce::FloatVectorOperations::copy (dest.getWritePointer (ch, offset), s + at, first);
                if (first < m) juce::FloatVectorOperations::copy (dest.getWritePointer (ch, offset + first), s, m - first);
            }
        }
        if (b - a < juce::jmin ((juce::int64) n, length - p)) ++missed;
        --inside;
    }
    juce::int64 expected = p;
    next.compare_exchange_strong (expected, p + n); // (moved meanwhile by a seek: that one wins)
}

// ---------------------------------------------------------------------------------------------
// Copies
// ---------------------------------------------------------------------------------------------
bool isExternal (const juce::File& f)
{
    const auto path = f.getFullPathName();
   #if JUCE_MAC
    return path.startsWith ("/Volumes/");
   #elif JUCE_WINDOWS
    static const auto home = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getFullPathName().substring (0, 2);
    return ! path.startsWithIgnoreCase (home);
   #else
    return path.startsWith ("/media/") || path.startsWith ("/mnt/") || path.contains ("/hdd/");
   #endif
}

Copies& Copies::get() { static Copies c; return c; }

Copies::~Copies()
{
    quit = true;
    wake.notify_all();
    if (worker.joinable()) worker.join();
    if (folder != juce::File() && ! entries.empty()) save(); // when each was used
}

void Copies::open (const juce::File& f)
{
    const std::lock_guard<std::mutex> l (lock);
    folder = f;
    entries.clear();
    if (const auto v = juce::JSON::parse (folder.getChildFile ("elenco.json")); v.getDynamicObject() != nullptr)
        for (const auto& p : v.getDynamicObject()->getProperties())
        {
            Entry e;
            e.size = (juce::int64) p.value["size"];
            e.stamp = (juce::int64) p.value["stamp"];
            e.bytes = (juce::int64) p.value["bytes"];
            e.used = (juce::int64) p.value["used"];
            e.name = p.value["name"].toString();
            if (e.name.isNotEmpty() && folder.getChildFile (e.name).getSize() == e.bytes) entries[p.name.toString()] = e;
        }
}

void Copies::save() // under the lock
{
    auto* o = new juce::DynamicObject();
    for (const auto& [path, e] : entries)
    {
        auto* x = new juce::DynamicObject();
        x->setProperty ("size", e.size);
        x->setProperty ("stamp", e.stamp);
        x->setProperty ("bytes", e.bytes);
        x->setProperty ("used", e.used);
        x->setProperty ("name", e.name);
        o->setProperty (juce::Identifier (path), juce::var (x));
    }
    folder.getChildFile ("elenco.json").replaceWithText (juce::JSON::toString (juce::var (o), false));
}

juce::File Copies::readable (const juce::File& original)
{
    juce::File copy;
    Entry e;
    {
        const std::lock_guard<std::mutex> l (lock);
        const auto it = entries.find (original.getFullPathName());
        if (it == entries.end()) return original;
        e = it->second;
        copy = folder.getChildFile (e.name);
        it->second.used = juce::Time::currentTimeMillis();
    }
    if (! copy.existsAsFile()) return original;
    const auto size = original.getSize(); // 0 if it is not there: the disk left at home
    if (size > 0 && (size != e.size || original.getLastModificationTime().toMilliseconds() != e.stamp)) return original; // changed since
    return copy;
}

bool Copies::available (const juce::File& original)
{
    {
        const std::lock_guard<std::mutex> l (lock);
        if (const auto it = entries.find (original.getFullPathName()); it != entries.end() && folder.getChildFile (it->second.name).existsAsFile()) return true;
    }
    return original.existsAsFile();
}

bool Copies::identity (const juce::File& original, juce::int64& size, juce::int64& stamp)
{
    size = original.getSize();
    if (size > 0 || original.existsAsFile())
    {
        stamp = original.getLastModificationTime().toMilliseconds();
        return true;
    }
    const std::lock_guard<std::mutex> l (lock);
    const auto it = entries.find (original.getFullPathName());
    if (it == entries.end()) return false;
    size = it->second.size;
    stamp = it->second.stamp;
    return true;
}

void Copies::want (const std::vector<juce::File>& originals)
{
    const std::lock_guard<std::mutex> l (lock);
    if (folder == juce::File() || wanted == originals) return;
    wanted = originals;
    changed = true;
    if (! worker.joinable() && ! wanted.empty()) worker = std::thread ([this] { run(); });
    wake.notify_all();
}

void Copies::clear()
{
    const std::lock_guard<std::mutex> l (lock);
    wanted.clear();
    changed = true;
    for (const auto& [path, e] : entries) folder.getChildFile (e.name).deleteFile(); // (one that is playing stays until it is closed)
    entries.clear();
    save();
}

Copies::State Copies::state()
{
    const std::lock_guard<std::mutex> l (lock);
    State s;
    for (const auto& f : wanted)
    {
        ++s.files;
        s.done += (int) entries.count (f.getFullPathName());
    }
    for (const auto& [path, e] : entries) s.bytes += e.bytes;
    s.full = full && s.done < s.files;
    return s;
}

// under the lock: the copies nobody asked for lately go first
bool Copies::makeRoom (juce::int64 bytes)
{
    auto total = [this] { juce::int64 t = 0; for (const auto& [p, e] : entries) t += e.bytes; return t; };
    for (;;)
    {
        if (total() + bytes <= maxBytes && folder.getBytesFreeOnVolume() - bytes >= keepFree) return true;
        auto oldest = entries.end();
        for (auto it = entries.begin(); it != entries.end(); ++it)
        {
            const bool asked = std::any_of (wanted.begin(), wanted.end(), [&] (const juce::File& f) { return f.getFullPathName() == it->first; });
            if (! asked && (oldest == entries.end() || it->second.used < oldest->second.used)) oldest = it;
        }
        if (oldest == entries.end()) return false;
        folder.getChildFile (oldest->second.name).deleteFile();
        entries.erase (oldest);
        save();
    }
}

bool Copies::copyFile (const juce::File& original, const juce::File& to, const juce::String& name, juce::File& made, const std::function<bool()>& stop)
{
    to.createDirectory();
    if (! isCompressed (original))
    {
        BulkInput* in = nullptr;
        if (auto r = readerFor (original, 2 << 20, &in); r != nullptr && ! r->usesFloatingPointData && (r->bitsPerSample == 16 || r->bitsPerSample == 24) && r->numChannels <= 2)
        {
            made = to.getChildFile (name + ".flac");
            const juce::File temp (made.getFullPathName() + ".tmp");
            temp.deleteFile();
            constexpr int block = 65536;
            const int ch = (int) r->numChannels;
            juce::HeapBlock<int> data ((size_t) block * 2);
            int* ptr[3] = { data, ch > 1 ? data + block : nullptr, nullptr };
            juce::uint64 written = 1469598103934665603ULL;
            auto sum = [&] (juce::uint64& h, int n) { for (int c = 0; c < ch; ++c) for (int i = 0; i < n; ++i) h = (h ^ (juce::uint32) ptr[c][i]) * 1099511628211ULL; };
            {
                juce::FlacAudioFormat flac;
                auto out = std::make_unique<juce::FileOutputStream> (temp);
                if (out->failedToOpen()) return false;
                std::unique_ptr<juce::AudioFormatWriter> w (flac.createWriterFor (out.get(), r->sampleRate, (unsigned int) ch, (int) r->bitsPerSample, {}, 4));
                if (w == nullptr) return false;
                out.release();
                for (juce::int64 pos = 0; pos < r->lengthInSamples; pos += block)
                {
                    giveWay (stop);
                    if (stop()) { w.reset(); temp.deleteFile(); return false; }
                    const int n = (int) juce::jmin ((juce::int64) block, r->lengthInSamples - pos);
                    if (! r->read (ptr, ch, pos, n, false)) { w.reset(); temp.deleteFile(); return false; }
                    sum (written, n);
                    if (! w->write (const_cast<const int**> (ptr), n)) { w.reset(); temp.deleteFile(); return false; }
                }
            }
            // read again and compared: a copy is only used if it is the same, sample by sample
            juce::uint64 readBack = 1469598103934665603ULL;
            {
                juce::FlacAudioFormat flac;
                std::unique_ptr<juce::AudioFormatReader> back (flac.createReaderFor (new BulkInput (temp, 1 << 20), true));
                if (back == nullptr || back->lengthInSamples != r->lengthInSamples || (int) back->numChannels != ch) { back.reset(); temp.deleteFile(); return false; }
                for (juce::int64 pos = 0; pos < back->lengthInSamples; pos += block)
                {
                    giveWay (stop);
                    if (stop()) { back.reset(); temp.deleteFile(); return false; }
                    const int n = (int) juce::jmin ((juce::int64) block, back->lengthInSamples - pos);
                    back->read (ptr, ch, pos, n, false);
                    sum (readBack, n);
                }
            }
            if (readBack != written) { temp.deleteFile(); return false; }
            return temp.moveFileTo (made);
        }
    }
    made = to.getChildFile (name + original.getFileExtension());
    const juce::File temp (made.getFullPathName() + ".tmp");
    temp.deleteFile();
    {
        BulkInput in (original, 2 << 20);
        juce::FileOutputStream out (temp);
        if (! in.ok() || out.failedToOpen()) return false;
        juce::HeapBlock<char> b (1 << 20);
        while (! in.isExhausted())
        {
            giveWay (stop);
            const int n = stop() ? 0 : in.read (b, 1 << 20);
            if (n <= 0 || ! out.write (b, (size_t) n)) { out.flush(); break; }
        }
        out.flush();
        if (out.getPosition() != in.getTotalLength() || out.getStatus().failed()) { temp.deleteFile(); return false; }
    }
    return temp.moveFileTo (made);
}

void Copies::run()
{
    juce::Thread::setCurrentThreadName ("Sequenze copies");
   #if JUCE_MAC
    pthread_set_qos_class_self_np (QOS_CLASS_UTILITY, 0);
   #endif
    std::map<juce::String, juce::uint32> failed; // tried again after a while
    std::set<juce::String> checked;              // these are the same as the original: not asked again and again
    std::unique_lock<std::mutex> l (lock);
    while (! quit)
    {
        if (changed.exchange (false)) checked.clear();
        juce::File next;
        const auto list = wanted;
        if (! held)
            for (const auto& f : list)
            {
                const auto path = f.getFullPathName();
                if (const auto it = failed.find (path); it != failed.end() && juce::Time::getMillisecondCounter() - it->second < 60000) continue;
                if (checked.count (path) > 0) continue;
                const bool copied = entries.count (path) > 0;
                l.unlock();
                const bool fine = copied ? readable (f) != f || ! f.existsAsFile() : ! f.existsAsFile();
                l.lock();
                if (fine)
                {
                    if (copied) checked.insert (path);
                    else failed[path] = juce::Time::getMillisecondCounter(); // the disk is not here
                    continue;
                }
                next = f;
                break;
            }
        if (next == juce::File())
        {
            wake.wait_for (l, std::chrono::seconds (held ? 2 : 20), [this] { return quit || changed; });
            continue;
        }
        const auto dir = folder;
        l.unlock();
        Entry e;
        e.size = next.getSize();
        e.stamp = next.getLastModificationTime().toMilliseconds();
        bool ok = e.size > 0;
        if (ok)
        {
            l.lock();
            ok = makeRoom (isCompressed (next) ? e.size : e.size * 7 / 10);
            full = ! ok;
            l.unlock();
        }
        const auto path = next.getFullPathName();
        juce::File made;
        const juce::String name = juce::String::toHexString ((path + "|" + juce::String (e.size) + "|" + juce::String (e.stamp)).hashCode64());
        if (ok) ok = copyFile (next, dir, name, made, [this] { return quit.load() || held.load(); });
        l.lock();
        if (ok && dir == folder)
        {
            if (const auto it = entries.find (path); it != entries.end() && it->second.name != made.getFileName()) folder.getChildFile (it->second.name).deleteFile();
            e.name = made.getFileName();
            e.bytes = made.getSize();
            e.used = juce::Time::currentTimeMillis();
            entries[path] = e;
            failed.erase (path);
            save();
        }
        else if (! held && ! quit) failed[path] = juce::Time::getMillisecondCounter();
    }
}
} // namespace disk
