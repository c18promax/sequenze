#include "AudioEngine.h"
#include "BasePad.h"
#include "Parts.h"
#include "ResamplingSource.h"
#include "Transposer.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <thread>

namespace
{
inline void keepMax (std::atomic<float>& target, float value)
{
    if (value > target.load (std::memory_order_relaxed))
        target.store (value, std::memory_order_relaxed);
}

inline float peakOf (const float* data, int n)
{
    const auto r = juce::FloatVectorOperations::findMinAndMax (data, n);
    return juce::jmax (std::abs (r.getStart()), std::abs (r.getEnd()));
}
} // namespace

std::atomic<juce::uint64> AudioEngine::deviceBlock { 0 };
juce::File AudioEngine::cacheFolder;
static constexpr double startMargin = 0.45; // seconds every track must have before it starts or a jump is armed

AudioEngine::AudioEngine (juce::AudioDeviceManager& dm) : deviceManager (dm)
{
    for (int i = 0; i < pbc::maxLoopLanes; ++i)
    {
        loopGain[i] = 1.0f;
        loopMuteFlags[i] = false;
        loopMono[i] = -1;
        loopPair[i] = 0;
        loopPeak[i] = 0.0f;
    }
    formatManager.registerBasicFormats(); // WAV, AIFF, FLAC, MP3 (CoreAudio on Mac), ...
}

AudioEngine::~AudioEngine()
{
    stopTimer();
    ++announceRequest;
    if (announcePool != nullptr)
        announcePool->removeAllJobs (true, 10000);
    ++clickMaskRequest;
    if (padPool != nullptr)
        padPool->removeAllJobs (true, 10000);
    deviceManager.removeAudioCallback (this);
    disk::letGo (std::make_shared<decltype (stems)> (std::move (stems)));
}

// ---------------------------------------------------------------------------------------
// Message thread: loading
// ---------------------------------------------------------------------------------------

AudioEngine::LoadResult AudioEngine::loadSong (const pbc::Song& newSong, const juce::File& baseFolder)
{
    stopTimer();
    starting = false;
    // the files first, while the old song is still in place: those already open are not opened again
    std::vector<std::shared_ptr<disk::AudioFile>> files (newSong.tracks.size());
    auto fileOf = [&] (size_t i)
    {
        const juce::String path (newSong.fileForTrack (i)); // the selected key version
        return juce::File::isAbsolutePath (path) ? juce::File (path) : baseFolder.getChildFile (path);
    };
    for (size_t i = 0; i < newSong.tracks.size(); ++i)
        if (newSong.tracks[i].active)
            files[i] = disk::AudioFile::open (fileOf (i));

    const juce::SpinLock::ScopedLockType lock (songLock); // the audio thread renders only the pad meanwhile
    playing = false;
    disarmStart();
    forcedStop = -1;
    ltcMuted = false;
    jumpState = 0;
    fadeTarget = 1.0f;
    stopWhenFaded = false;
    fadeDone = false;
    fadeGain = 1.0f;
    disk::letGo (std::make_shared<decltype (stems)> (std::move (stems)));
    stems.clear();
    prepared = false;
    songLoaded = false;

    prerollOn = false;
    prerollArm = false;
    song = newSong;
    refreshLtcStart();

    if (auto* device = deviceManager.getCurrentAudioDevice())
        sampleRate = device->getCurrentSampleRate();
    rebuildBlocks();

    juce::StringArray missing;

    for (size_t trackIndex = 0; trackIndex < song.tracks.size(); ++trackIndex)
    {
        const auto& track = song.tracks[trackIndex];
        if (! track.active)
            continue;

        const juce::File file = fileOf (trackIndex);
        const auto& open = files[trackIndex];
        auto stem = std::make_unique<Stem>();
        if (open == nullptr)
        {
            // one file missing must not stop the service: that track is silent, the others play
            missing.add (file.getFileName());
            stem->missing = true;
        }

        stem->name = juce::String (track.name);
        stem->numChannels = open != nullptr ? open->channels : 1;
        stem->outputPair = track.outputPair;
        stem->monoOutput = track.monoOutput;
        stem->gain = track.gainDb <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (track.gainDb);
        stem->pan = track.pan;
        stem->mute = track.muted;
        stem->fileSampleRate = open != nullptr ? open->reader->sampleRate : sampleRate;
        stem->trackIndex = (int) trackIndex;
        stem->file = file;
        stem->role = track.role;

        // positions are in device-rate samples: the stream converts the file's rate on the fly
        for (auto& st : stem->stream)
            st = std::make_unique<disk::DiskStream> (open, stem->numChannels);
        stems.push_back (std::move (stem));
    }
    if (! stems.empty() && missing.size() == (int) stems.size()) // nothing to play at all
    {
        stems.clear();
        if (! registered) { registered = true; deviceManager.addAudioCallback (this); }
        return { false, "Impossibile aprire: " + missing[0], missing.size() };
    }

    applyLeveller();
    song.syncArrangements();
    loopFlags.clear();
    guideWords = std::make_shared<GuideWords>();
    lastAnnounceKey = "-";
    rebuildBlocks();
    for (auto& g : loopApplied) g = 0.0f;
    prepareLoops();
    arrCursor = 0;
    positionSamples = arrangementStart();
    activeBank = 0;
    xfadeRemaining = 0;
    anySolo = false;
    status = {};
    songLoaded = true; // also true for empty songs (click + pad only)
    loadedRate = sampleRate;

    if (! registered)
    {
        registered = true;
        deviceManager.addAudioCallback (this); // calls audioDeviceAboutToStart if a device is running
    }
    else if (mixA.getNumSamples() >= maxBlock) // prepared for a device before
    {
        // already on the device: get the new streams ready like audioDeviceAboutToStart() does
        prepareStreams();
        appliedMaster = -1.0f;
        prepared = true;
    }
    songBaseFolder = baseFolder;
    analyseSongClick(); // which beats already have the song's own click (background)
    return { true, stems.empty() ? juce::String ("canzone vuota (click e pad)")
                   : missing.isEmpty() ? juce::String ((int) stems.size()) + " tracce caricate"
                   : missing.size() == 1 ? "Manca " + missing[0]
                                         : "Mancano " + juce::String (missing.size()) + " tracce",
             missing.size() };
}

int AudioEngine::getNumOutputChannels() const
{
    if (auto* d = deviceManager.getCurrentAudioDevice())
        return juce::jmax (2, d->getActiveOutputChannels().getHighestBit() + 1);
    return 2;
}

juce::String AudioEngine::deviceDescription() const
{
    if (auto* d = deviceManager.getCurrentAudioDevice())
        return d->getName() + "  -  " + juce::String (d->getActiveOutputChannels().countNumberOfSetBits())
               + " out  -  " + juce::String (d->getCurrentSampleRate() / 1000.0, 1) + " kHz";
    return "Nessuna scheda audio";
}

void AudioEngine::seekAllBanks (int64_t samplePosition)
{
    const int bank = activeBank.load();
    setBankUse (1 - bank, disk::DiskStream::parked); // the other one is filled when a jump asks for it
    for (auto& s : stems)
        s->stream[bank]->seek (samplePosition);
    setBankUse (bank, disk::DiskStream::idle);
}

void AudioEngine::setBankUse (int bank, disk::DiskStream::Use use)
{
    for (auto& s : stems)
        s->stream[bank]->setUse (use);
}

bool AudioEngine::bankReady (int bank, double seconds) const
{
    const int n = (int) (seconds * sampleRate);
    for (const auto& s : stems)
        if (! s->stream[bank]->ready (n))
            return false;
    return true;
}

// ---------------------------------------------------------------------------------------
// Transport
// ---------------------------------------------------------------------------------------

void AudioEngine::play()
{
    if (! songLoaded || playing.load() || starting)
        return;

    // Every track must have its first half second: usually it has been there since the song was loaded. If the disk
    // is still busy (or waking up) the start waits for it, not the window.
    const int bank = activeBank.load();
    if (prepared && ! bankReady (bank, startMargin))
    {
        setBankUse (bank, disk::DiskStream::wanted);
        for (int i = 0; i < 12 && ! bankReady (bank, startMargin); ++i)
            juce::Thread::sleep (2);
        if (! bankReady (bank, startMargin))
        {
            starting = true;
            startAskedMs = juce::Time::getMillisecondCounter();
            startTimerHz (200);
            return;
        }
    }
    begin();
}

void AudioEngine::begin()
{
    starting = false;
    fadeTarget = 1.0f;
    stopWhenFaded = false;
    fadeGain = 1.0f;
    setBankUse (activeBank.load(), disk::DiskStream::sounding);
    ltcLocatePending = true;
    ltcMuted = false;
    playing = true;
}

void AudioEngine::pause()
{
    starting = false;
    playing = false;
    setBankUse (activeBank.load(), disk::DiskStream::idle);
}

void AudioEngine::stop()
{
    starting = false;
    playing = false;
    fadeTarget = 1.0f;
    stopWhenFaded = false;
    fadeGain = 1.0f;
    stopTimer();
    jumpState = 0;
    xfadeRemaining = 0;
    arrCursor = 0;
    resetVoices = true;
    stopAtSample = -1; // loops stay set (e.g. an intro prepared to vamp before starting)
    positionSamples = arrangementStart();
    activeBank = 0;
    seekAllBanks (positionSamples.load());
}

void AudioEngine::fadeOutAndStop (double seconds)
{
    if (! playing.load() || stopWhenFaded.load())
        return;
    fadeStep = (float) (1.0 / juce::jmax (1.0, seconds * sampleRate));
    stopWhenFaded = true;
    fadeTarget = 0.0f;
}

void AudioEngine::fadeOutSequence (double seconds)
{
    if (! playing.load() || stopWhenFaded.load())
        return;
    fadeStep = (float) (1.0 / juce::jmax (1.0, seconds * sampleRate));
    fadeTarget = 0.0f;
}

void AudioEngine::fadeInSequence (double seconds)
{
    if (stopWhenFaded.load())
        return;
    fadeStep = (float) (1.0 / juce::jmax (1.0, seconds * sampleRate));
    fadeTarget = 1.0f;
}

void AudioEngine::locate (int64_t samplePosition)
{
    if (playing.load())
        return;

    const bool wasStarting = starting; // Play, then somewhere else before it could start: it starts there
    jumpState = 0;
    xfadeRemaining = 0;
    activeBank = 0;
    positionSamples = juce::jmax ((int64_t) 0, samplePosition);
    seekAllBanks (positionSamples.load());
    if (wasStarting) setBankUse (0, disk::DiskStream::wanted);
}

void AudioEngine::notifyStructureChanged()
{
    jumpState = 0; // section indexes may have changed: drop any pending jump
    arrangementChanged (0);
    retuneClickFirst();
}

void AudioEngine::locateBlock (int blockIndex)
{
    if (playing.load() || blockIndex < 0 || blockIndex >= (int) blocks.size())
        return;
    locate (blocks[(size_t) blockIndex].start);
    arrCursor = blockIndex;
}

void AudioEngine::publishTempo()
{
    auto t = std::make_shared<pbc::TempoMap> (song.tempo);
    if (songHasClick.load())
        analyseSongClick(); // the beats moved: find the song's click on the new grid
    if (audioTempo != nullptr) oldTempos.push_back (audioTempo);
    if (oldTempos.size() > 16) oldTempos.erase (oldTempos.begin()); // long out of use by the audio thread
    audioTempo = t;
    if (playing.load())
        pendingTempoPtr = t.get(); // taken at the start of the next audio block
    else
    {
        pendingTempoPtr = nullptr;
        audioTempoPtr = t.get();
    }
}

bool AudioEngine::setSongBpm (double bpm, bool refitLoops)
{
    if (! songLoaded || ! song.isEmpty())
        return false;
    bpm = juce::jlimit (30.0, 300.0, bpm);
    const double old = song.tempo.initialBpm();
    if (std::abs (bpm - old) < 0.005)
    {
        if (refitLoops && ! song.loopLanes.empty() && loopAudio != nullptr && std::abs (loopAudio->bpm - bpm) > 1e-6)
            prepareLoops();
        return false;
    }

    // same bar under the playhead, same bars before bar 1 (the count-in)
    const double bar = song.tempo.secondsToBar ((double) positionSamples.load() / sampleRate);
    const double barSecOld = 60.0 * song.tempo.beatsPerBar() / old;
    const double barSecNew = 60.0 * song.tempo.beatsPerBar() / bpm;
    const double firstBars = song.tempo.firstBarSeconds() / barSecOld;
    song.tempo.setInitialBpm (bpm);
    song.tempo.setFirstBarSeconds (firstBars * barSecNew);
    const int64_t newPos = juce::jmax ((int64_t) 0, (int64_t) std::llround (song.tempo.barToSeconds (bar) * sampleRate));

    if (playing.load())
    {
        stopAtSample = -1;     // planned again by arrangementTick() in the new positions
        jumpState = 0;
        pendingRelocate = newPos; // before the tempo: the audio thread takes both together
    }
    else
        locate (newPos);

    positionOverride = newPos;
    notifyStructureChanged(); // blocks, announcements, the click's tempo
    positionOverride = -1;
    lastEventKey = "-";
    updateGuideEvents();
    lastLoopMapKey = "-";
    updateLoopMap();
    if (refitLoops && ! song.loopLanes.empty())
        prepareLoops();
    return true;
}

void AudioEngine::rebuildBlocks()
{
    publishTempo();
    blocks = pbc::buildPlayBlocks (song, sampleRate);
    loopFlags.resize (blocks.size(), 0);
    rebuildAnnouncements();
    publishTakeover();
}

void AudioEngine::publishTakeover()
{
    auto t = std::make_shared<Takeover>();
    if (song.hasClickTrack())
        for (const auto& s : song.sections)
            if (pbc::usesAppClick (s))
            {
                const auto a = song.tempo.barToSample (s.startBar, sampleRate), b = song.tempo.barToSample (s.endBar(), sampleRate);
                if (! t->ranges.empty() && t->ranges.back().second == a) t->ranges.back().second = b;
                else t->ranges.push_back ({ a, b });
            }
    if (! takeovers.empty() && takeovers.back()->ranges == t->ranges) return;
    if (takeovers.size() > 16) takeovers.erase (takeovers.begin());
    takeovers.push_back (t);
    takeoverPtr = t.get();
}

// ---------------------------------------------------------------------------------------------
// Generated guide
// ---------------------------------------------------------------------------------------------

AudioEngine::LoadResult AudioEngine::loadGuideKit (const juce::File& folder)
{
    if (! folder.isDirectory())
        return { false, "Cartella non trovata" };

    auto kit = std::make_shared<GuideKitData>();
    kit->rate = sampleRate;
    auto files = folder.findChildFiles (juce::File::findFiles, false);
    files.sort();
    for (const auto& f : files)
    {
        const auto info = pbc::parseCueFileName (f.getFileName().toStdString());
        if (! info.valid())
            continue;
        std::unique_ptr<juce::AudioFormatReader> r (formatManager.createReaderFor (f));
        if (r == nullptr || r->lengthInSamples <= 0 || (double) r->lengthInSamples / r->sampleRate > 10.0)
            continue;

        const int n = (int) r->lengthInSamples;
        const int ch = juce::jmin (2, (int) r->numChannels);
        juce::AudioBuffer<float> tmp (ch, n);
        r->read (&tmp, 0, n, 0, true, ch > 1);
        std::vector<float> mono ((size_t) n);
        for (int i = 0; i < n; ++i)
            mono[(size_t) i] = ch > 1 ? 0.5f * (tmp.getSample (0, i) + tmp.getSample (1, i)) : tmp.getSample (0, i);

        // to the device rate
        std::vector<float> out;
        if (std::abs (r->sampleRate - sampleRate) < 0.5)
            out = std::move (mono);
        else
        {
            pbc::SincResampler rs (r->sampleRate / sampleRate);
            out.resize ((size_t) std::floor ((double) n / rs.ratio()));
            rs.process (mono.data(), 0, n, 0, (int) out.size(), out.data());
        }

        // leading silence removed (the cue must start on the beat), 3 ms kept
        {
            float pk0 = 0.0f;
            for (float v : out) pk0 = juce::jmax (pk0, std::abs (v));
            size_t first = 0;
            while (first < out.size() && std::abs (out[first]) < pk0 * 0.02f) ++first;
            first = first > (size_t) (0.003 * sampleRate) ? first - (size_t) (0.003 * sampleRate) : 0;
            out.erase (out.begin(), out.begin() + (long) first);
        }

        // same level for every cue: RMS of the voiced part to -20 dBFS, peaks under -1 dBFS
        float peak = 0.0f;
        double sum = 0.0;
        int voiced = 0;
        for (float v : out) peak = juce::jmax (peak, std::abs (v));
        for (float v : out) if (std::abs (v) > peak * 0.05f) { sum += (double) v * v; ++voiced; }
        if (peak < 1.0e-4f || voiced == 0)
            continue;
        const double rms = std::sqrt (sum / voiced);
        const float g = (float) juce::jmin (0.1 / rms, 0.891 / peak);
        for (auto& v : out) v *= g;

        kit->info.push_back (info);
        kit->audio.push_back (std::move (out));
        kit->names.add (f.getFileNameWithoutExtension());
    }
    if (kit->audio.empty())
        return { false, "Nessun file riconosciuto (nomi tipo Intro, Strofa, Coro, Bridge, 1, 2, 3, 4)" };

    retire (guideKit);
    guideKit = kit;
    guideKitPtr = kit.get();
    guideKitDir = folder;
    lastEventKey = "-";
    updateGuideEvents();
    updateLoopMap();
    if (loopAudio != nullptr && ! song.loopLanes.empty() && ! playing.load()
        && (std::abs (loopAudio->bpm - song.tempo.initialBpm()) > 1e-6 || std::abs (loopAudio->rate - sampleRate) > 0.5))
        prepareLoops(); // the song tempo or the device rate changed
    return { true, juce::String ((int) kit->audio.size()) + " annunci caricati" };
}

juce::StringArray AudioEngine::guideKitCues() const
{
    return guideKit != nullptr ? guideKit->names : juce::StringArray();
}

void AudioEngine::setGeneratedGuide (bool on)
{
    song.generatedGuide = on;
    lastEventKey = "-";
    updateGuideEvents();
}

void AudioEngine::setOriginalGuideInArrangements (bool on)
{
    song.originalGuideInArrangements = on;
    lastEventKey = "-";
    updateGuideEvents();
}

float AudioEngine::takeGuidePeak()
{
    return guidePeak.exchange (0.0f);
}

void AudioEngine::updateGuideEvents()
{
    const bool on = generatedGuideActive();
    if (on != genGuideOn.load())
    {
        genGuideOn = on;          // the original guide track is muted while the generated one plays
        lastAnnounceKey = "-";
        rebuildAnnouncements();
    }
    std::vector<pbc::GuideEvent> all;
    if (generatedGuideActive() && ! blocks.empty())
    {
        auto nextOf = [this] (int b) { return isBlockLooped (b) ? b : (b + 1 < (int) blocks.size() ? b + 1 : -1); };
        const int k = juce::jlimit (0, (int) blocks.size() - 1, arrCursor.load());
        const int n = nextOf (k);
        all = pbc::guideEventsForBlock (song, blocks, k, n, guideKit->info, sampleRate);
        // also the block after (it may start before this list is refreshed again)
        if (n >= 0 && blocks[(size_t) n].section != blocks[(size_t) k].section)
            for (const auto& e : pbc::guideEventsForBlock (song, blocks, n, nextOf (n), guideKit->info, sampleRate))
                all.push_back (e);
    }

    juce::String key;
    for (const auto& e : all) key << (juce::int64) e.sample << ":" << e.cue << ",";
    if (key == lastEventKey)
        return;
    lastEventKey = key;

    const int spare = 1 - activeEvents.load();
    auto& set = eventSets[spare];
    set.count = (int) juce::jmin ((size_t) 32, all.size());
    for (int i = 0; i < set.count; ++i)
        set.ev[i] = all[(size_t) i];
    activeEvents = spare;
}

void AudioEngine::renderGuideVoice (int64_t pos, int chunk, juce::AudioBuffer<float>& mix, int mixChannels)
{
    const auto* kit = guideKitPtr.load();
    if (kit == nullptr || (int) guideScratch.size() < chunk)
        return;
    if (resetVoices.exchange (false))
        for (auto& v : voices) v = Voice();

    // new cues in this chunk
    const auto& set = eventSets[activeEvents.load()];
    for (int i = 0; i < set.count; ++i)
    {
        const auto& e = set.ev[i];
        if (e.sample < pos || e.sample >= pos + chunk || e.cue < 0 || e.cue >= (int) kit->audio.size())
            continue;
        int slot = 0;
        for (int v = 0; v < 4; ++v)
            if (voices[v].data == nullptr) { slot = v; break; }
        voices[slot] = { kit->audio[(size_t) e.cue].data(), (int) kit->audio[(size_t) e.cue].size(), 0, (int) (e.sample - pos) };
    }

    bool any = false;
    for (auto& v : voices) any |= v.data != nullptr;
    if (! any)
        return;

    juce::FloatVectorOperations::clear (guideScratch.data(), chunk);
    for (auto& v : voices)
    {
        if (v.data == nullptr) continue;
        const int n = juce::jmin (chunk - v.delay, v.length - v.pos);
        if (n > 0)
            juce::FloatVectorOperations::add (guideScratch.data() + v.delay, v.data + v.pos, n);
        v.pos += juce::jmax (0, n);
        v.delay = 0;
        if (v.pos >= v.length) v = Voice();
    }
    if (guideMuted.load())
        return;
    juce::FloatVectorOperations::multiply (guideScratch.data(), guideGain.load(), chunk);
    float pk = 0.0f;
    for (int i = 0; i < chunk; ++i) pk = juce::jmax (pk, std::abs (guideScratch[(size_t) i]));
    float old = guidePeak.load();
    while (pk > old && ! guidePeak.compare_exchange_weak (old, pk)) {}
    const int ch = guideChannel.load();
    if (ch >= 0 && ch < mixChannels)
        juce::FloatVectorOperations::add (mix.getWritePointer (ch), guideScratch.data(), chunk);
}

namespace
{
// [start, start + n) of an open guide, at the card's rate
juce::AudioBuffer<float> pieceOf (ResamplingSource& src, int channels, int64_t start, int n)
{
    juce::AudioBuffer<float> buf (channels, n);
    src.setNextReadPosition (start);
    src.getNextAudioBlock (juce::AudioSourceChannelInfo (&buf, 0, n));
    return buf;
}

// length of the spoken cue that ends at `at`: going back until a pause longer than 4 s
// (the word and its count belong together; the previous part's cue is further away)
int64_t speechBefore (ResamplingSource& src, int channels, double sampleRate, int64_t at, int64_t maxLength)
{
    const int64_t start = juce::jmax<int64_t> (0, at - maxLength);
    const int n = (int) (at - start);
    if (n <= 0)
        return 0;
    const auto buf = pieceOf (src, channels, start, n);

    const int frame = juce::jmax (1, (int) (0.02 * sampleRate));
    const int frames = n / frame;
    std::vector<float> rms ((size_t) frames, 0.0f);
    float maxRms = 0.0f;
    for (int f = 0; f < frames; ++f)
    {
        double sum = 0.0;
        for (int ch = 0; ch < channels; ++ch)
        {
            const float* v = buf.getReadPointer (ch, f * frame);
            for (int i = 0; i < frame; ++i) sum += (double) v[i] * v[i];
        }
        rms[(size_t) f] = (float) std::sqrt (sum / (frame * channels));
        maxRms = juce::jmax (maxRms, rms[(size_t) f]);
    }
    if (maxRms < 0.003f)
        return 0;
    const float thr = juce::jmax (0.003f, maxRms * 0.08f);
    const int gapFrames = (int) std::ceil (4.0 / 0.02);
    int earliestVoiced = -1, silent = 0;
    for (int f = frames - 1; f >= 0; --f)
    {
        if (rms[(size_t) f] >= thr) { earliestVoiced = f; silent = 0; }
        else if (earliestVoiced >= 0 && ++silent >= gapFrames) break;
    }
    return earliestVoiced < 0 ? 0 : (int64_t) (n - earliestVoiced * frame);
}
} // namespace

// ---------------------------------------------------------------------------------------------
// Loop lanes
// ---------------------------------------------------------------------------------------------

void AudioEngine::applyLoopSettingsFromSong()
{
    for (int i = 0; i < pbc::maxLoopLanes; ++i)
    {
        const bool has = i < (int) song.loopLanes.size();
        const float db = has ? song.loopLanes[(size_t) i].gainDb : 0.0f;
        loopGain[i] = db <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (db);
        loopMono[i] = has ? song.loopLanes[(size_t) i].monoOutput : -1;
        loopPair[i] = has ? song.loopLanes[(size_t) i].outputPair : 0;
        loopMuteFlags[i] = has && song.loopLanes[(size_t) i].muted;
    }
}

void AudioEngine::prepareLoops()
{
    applyLoopSettingsFromSong();
    auto la = std::make_shared<LoopAudio>();
    la->bpm = song.tempo.initialBpm();
    la->rate = sampleRate;
    const double beatsPerBar = song.tempo.beatsPerBar(); // in quarters (6/8 = 3)
    const double barSeconds = 60.0 * song.tempo.beatsPerBar() / la->bpm;

    for (auto& lane : song.loopLanes)
    {
        juce::AudioBuffer<float> fitted;
        juce::String info = "file non trovato";
        const juce::File f (juce::String (lane.file));
        if (auto* reader = formatManager.createReaderFor (f))
        {
            const double seconds = (double) reader->lengthInSamples / reader->sampleRate;
            int bars = 1;
            const double srcBpm = lane.sourceBpm > 0.0 ? lane.sourceBpm
                                                       : pbc::guessLoopBpm (seconds, la->bpm, f.getFileName().toStdString(), beatsPerBar, bars);
            if (lane.sourceBpm > 0.0)
                bars = juce::jmax (1, (int) std::lround (seconds * srcBpm / (60.0 * beatsPerBar)));

            // at the device rate, then to exactly `bars` bars of the song
            const int ch = juce::jmin (2, (int) reader->numChannels);
            ResamplingSource src (reader, ch);
            src.prepareToPlay (8192, sampleRate);
            juce::AudioBuffer<float> raw (ch, (int) src.getTotalLength());
            juce::AudioSourceChannelInfo ci (&raw, 0, raw.getNumSamples());
            src.getNextAudioBlock (ci);

            const int outLen = (int) std::lround (bars * barSeconds * sampleRate);
            if (Transposer::stretchLoop (raw, sampleRate, outLen, fitted))
                info = juce::String (bars) + " bt a " + juce::String (srcBpm, 1) + " BPM";
        }
        la->lanes.push_back (std::move (fitted));
        la->info.push_back (info);
    }
    retire (loopAudio);
    loopAudio = la;
    loopAudioPtr = la.get();
    lastLoopMapKey = "-";
    updateLoopMap();
}

AudioEngine::LoadResult AudioEngine::addLoopLane (const juce::File& file)
{
    if ((int) song.loopLanes.size() >= pbc::maxLoopLanes)
        return { false, "Massimo " + juce::String (pbc::maxLoopLanes) + " loop" };
    std::unique_ptr<juce::AudioFormatReader> r (formatManager.createReaderFor (file));
    if (r == nullptr)
        return { false, "Impossibile aprire " + file.getFileName() };
    if ((double) r->lengthInSamples / r->sampleRate > 60.0)
        return { false, file.getFileName() + ": troppo lungo per un loop (max 60 s)" };
    pbc::LoopLane lane;
    lane.name = file.getFileNameWithoutExtension().toStdString();
    lane.file = file.getFullPathName().toStdString();
    lane.monoOutput = -1;
    song.loopLanes.push_back (lane);
    prepareLoops();
    return { true, loopLaneInfo ((int) song.loopLanes.size() - 1) };
}

void AudioEngine::removeLoopLane (int lane)
{
    song.removeLoopLane (lane);
    prepareLoops();
}

juce::String AudioEngine::loopLaneName (int lane) const
{
    return lane >= 0 && lane < (int) song.loopLanes.size() ? juce::String (song.loopLanes[(size_t) lane].name) : juce::String();
}

juce::String AudioEngine::loopLaneInfo (int lane) const
{
    if (loopAudio == nullptr || lane < 0 || lane >= (int) loopAudio->info.size())
        return {};
    return loopAudio->info[(size_t) lane];
}

void AudioEngine::toggleLoopCell (int sectionIndex, int lane)
{
    if (sectionIndex < 0 || sectionIndex >= (int) song.sections.size() || lane < 0 || lane >= pbc::maxLoopLanes)
        return;
    song.sections[(size_t) sectionIndex].loopMask ^= (1u << lane);
    updateLoopMap();
}

void AudioEngine::setLoopGainDb (int lane, float db)
{
    if (lane < 0 || lane >= (int) song.loopLanes.size()) return;
    song.loopLanes[(size_t) lane].gainDb = db;
    loopGain[lane] = db <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (db);
}

void AudioEngine::setLoopMuted (int lane, bool m)
{
    if (lane >= 0 && lane < pbc::maxLoopLanes) loopMuteFlags[lane] = m;
    if (lane >= 0 && lane < (int) song.loopLanes.size()) song.loopLanes[(size_t) lane].muted = m;
}

void AudioEngine::setLoopOutput (int lane, int monoChannel, int pair)
{
    if (lane < 0 || lane >= (int) song.loopLanes.size()) return;
    song.loopLanes[(size_t) lane].monoOutput = monoChannel;
    song.loopLanes[(size_t) lane].outputPair = juce::jmax (0, pair);
    loopMono[lane] = monoChannel;
    loopPair[lane] = juce::jmax (0, pair);
}

float AudioEngine::takeLoopPeak (int lane)
{
    return lane >= 0 && lane < pbc::maxLoopLanes ? loopPeak[lane].exchange (0.0f) : 0.0f;
}

void AudioEngine::updateLoopMap()
{
    juce::String key;
    std::vector<LoopMap::R> rs;
    for (const auto& sct : song.sections)
    {
        if (sct.loopMask == 0) continue;
        rs.push_back ({ song.tempo.barToSample (sct.startBar, sampleRate), song.tempo.barToSample (sct.endBar(), sampleRate), sct.loopMask });
        key << (juce::int64) rs.back().start << "-" << (juce::int64) rs.back().end << ":" << (juce::int64) sct.loopMask << ",";
    }
    const int64_t bar0 = song.tempo.barToSample (0, sampleRate);
    key << "b" << (juce::int64) bar0;
    if (key == lastLoopMapKey)
        return;
    lastLoopMapKey = key;
    const int spare = 1 - activeLoopMap.load();
    auto& m = loopMaps[spare];
    m.count = (int) juce::jmin ((size_t) 64, rs.size());
    for (int i = 0; i < m.count; ++i) m.r[i] = rs[(size_t) i];
    m.bar0 = bar0;
    activeLoopMap = spare;
}

void AudioEngine::renderLoops (int64_t pos, int chunk, juce::AudioBuffer<float>& mix, int mixChannels)
{
    const auto* la = loopAudioPtr.load();
    if (la == nullptr || la->lanes.empty())
        return;
    const auto& map = loopMaps[activeLoopMap.load()];

    for (int lane = 0; lane < (int) la->lanes.size() && lane < pbc::maxLoopLanes; ++lane)
    {
        const auto& audio = la->lanes[(size_t) lane];
        const int len = audio.getNumSamples();
        if (len <= 0) { loopApplied[lane] = 0.0f; continue; }
        const float base = loopMuteFlags[lane].load() ? 0.0f : loopGain[lane].load();
        const int mono = loopMono[lane].load();
        const int left = mono >= 0 ? mono : loopPair[lane].load() * 2;
        float pk = 0.0f;

        int done = 0;
        while (done < chunk)
        {
            // the section (map entry) at this position decides whether the lane plays
            const int64_t p = pos + done;
            int64_t segEnd = pos + chunk;
            bool on = false;
            for (int i = 0; i < map.count; ++i)
            {
                const auto& r = map.r[i];
                if (p >= r.start && p < r.end) { on = (r.mask >> lane) & 1u; segEnd = juce::jmin (segEnd, r.end); }
                else if (r.start > p) segEnd = juce::jmin (segEnd, r.start);
            }
            const int n = (int) (segEnd - p);
            const float target = on ? base : 0.0f;
            const float g0 = loopApplied[lane];
            // 5 ms ramps when a section switches the lane on or off
            const float maxStep = (float) n / (float) (0.005 * sampleRate);
            const float g1 = std::abs (target - g0) <= maxStep ? target : g0 + (target > g0 ? maxStep : -maxStep) * juce::jmax (target, g0);

            if (g0 > 0.0f || g1 > 0.0f)
            {
                int k = 0;
                while (k < n)
                {
                    const int64_t rel = p + k - map.bar0;
                    const int idx = (int) (((rel % len) + len) % len);
                    const int m = juce::jmin (n - k, len - idx);
                    const float ga = g0 + (g1 - g0) * (float) k / (float) n;
                    const float gb = g0 + (g1 - g0) * (float) (k + m) / (float) n;
                    for (int c = 0; c < 2; ++c)
                    {
                        const int srcCh = juce::jmin (c, audio.getNumChannels() - 1);
                        if (mono >= 0)
                        {
                            if (mono < mixChannels)
                                mix.addFromWithRamp (mono, done + k, audio.getReadPointer (srcCh, idx), m,
                                                     ga * (audio.getNumChannels() > 1 ? 0.5f : (c == 0 ? 1.0f : 0.0f)),
                                                     gb * (audio.getNumChannels() > 1 ? 0.5f : (c == 0 ? 1.0f : 0.0f)));
                        }
                        else if (left + c < mixChannels)
                            mix.addFromWithRamp (left + c, done + k, audio.getReadPointer (srcCh, idx), m, ga, gb);
                    }
                    for (int i = 0; i < m; ++i) pk = juce::jmax (pk, std::abs (audio.getSample (0, idx + i)) * juce::jmax (ga, gb));
                    k += m;
                }
            }
            loopApplied[lane] = g1;
            done += n;
        }
        float old = loopPeak[lane].load();
        while (pk > old && ! loopPeak[lane].compare_exchange_weak (old, pk)) {}
    }
}

void AudioEngine::rebuildAnnouncements()
{
    // what each block is followed by, where that is not the natural continuation of the file
    std::vector<std::pair<int, int>> junctions; // block, target block
    for (int k = 0; k < (int) blocks.size(); ++k)
    {
        const bool looped = k < (int) loopFlags.size() && loopFlags[(size_t) k] != 0;
        const int t = looped ? k : k + 1;
        if (t < (int) blocks.size() && blocks[(size_t) t].start != blocks[(size_t) k].end)
            junctions.push_back ({ k, t });
    }

    std::vector<int> guides;
    if (! genGuideOn.load())
        for (int i = 0; i < (int) stems.size(); ++i)
            if (stems[(size_t) i]->role == (int) pbc::TrackRole::Guide)
                guides.push_back (i);

    juce::String key;
    for (auto& j : junctions) key << j.first << ">" << j.second << ",";
    for (int g : guides) key << "g" << g;
    if (key == lastAnnounceKey)
        return;
    lastAnnounceKey = key;

    const int request = ++announceRequest;
    if (guides.empty() || junctions.empty() || sampleRate <= 0.0 || guideWords == nullptr)
    {
        publishPlan (std::make_unique<AnnouncePlan>());
        return;
    }
    // what is needed, without the song: the message thread may change it meanwhile
    struct Place { int block; int64_t end, start, target, oneBar, lookBack; };
    struct Guide { int stem, channels; juce::File file; };
    std::vector<Place> places;
    std::vector<Guide> from;
    for (int g : guides)
        if (! stems[(size_t) g]->missing)
            from.push_back ({ g, stems[(size_t) g]->numChannels, stems[(size_t) g]->file });
    for (auto [k, t] : junctions)
    {
        const auto& a = blocks[(size_t) k];
        const auto& sec = song.sections[(size_t) a.section];
        // at least the last bar; more if the spoken cue (here or before the target) starts earlier.
        // Guides often say the word two bars ahead and count "1 2 3 4" in the last bar, with pauses
        // in between: look back up to ~10 s (never past the block) and keep the pauses inside the cue.
        const int64_t oneBar = a.end - song.tempo.barToSample (sec.endBar() - 1, sampleRate);
        const int64_t twoBars = a.end - song.tempo.barToSample (sec.endBar() - 2, sampleRate);
        places.push_back ({ k, a.end, a.start, blocks[(size_t) t].start, oneBar, juce::jmin (a.end - a.start, juce::jmax (twoBars, (int64_t) (10.0 * sampleRate))) });
    }

    if (announcePool == nullptr)
        announcePool = std::make_unique<juce::ThreadPool> (juce::ThreadPoolOptions{}.withThreadName ("Sequenze guide").withNumberOfThreads (1));
    announcePool->addJob ([this, request, places, from, words = guideWords, rate = sampleRate]
    {
        auto old = [this, request] { return announceRequest.load() != request; };
        std::vector<int64_t> want (places.size());
        for (size_t p = 0; p < places.size(); ++p) want[p] = places[p].oneBar;
        std::vector<std::vector<std::shared_ptr<juce::AudioBuffer<float>>>> audio (places.size());

        for (int gi = 0; gi < (int) from.size(); ++gi)
        {
            std::unique_ptr<ResamplingSource> src; // opened only if something is missing
            auto open = [&]() -> ResamplingSource*
            {
                if (src == nullptr)
                    if (auto r = disk::openReader (from[(size_t) gi].file, 512 * 1024))
                    {
                        src = std::make_unique<ResamplingSource> (r.release(), from[(size_t) gi].channels);
                        src->prepareToPlay (0, rate);
                    }
                return src.get();
            };
            // in the order of the file: the head of the disk moves one way only
            struct Look { int64_t at, back; size_t place; };
            std::vector<Look> looks;
            for (size_t p = 0; p < places.size(); ++p)
            {
                looks.push_back ({ places[p].end, places[p].lookBack, p });    // the cue we hide
                looks.push_back ({ places[p].target, places[p].lookBack, p }); // the cue we play
            }
            std::sort (looks.begin(), looks.end(), [] (const Look& a, const Look& b) { return a.at < b.at; });
            for (const auto& l : looks)
            {
                if (old()) return;
                const std::pair<int, std::pair<int64_t, int64_t>> key { gi, { l.at, l.back } };
                int64_t length = -1;
                {
                    const std::lock_guard<std::mutex> g (words->lock);
                    if (const auto it = words->speech.find (key); it != words->speech.end()) length = it->second;
                }
                if (length < 0)
                {
                    disk::giveWay (old);
                    auto* s = open();
                    if (s == nullptr) break;
                    length = speechBefore (*s, from[(size_t) gi].channels, rate, l.at, l.back);
                    const std::lock_guard<std::mutex> g (words->lock);
                    words->speech[key] = length;
                }
                want[l.place] = juce::jmax (want[l.place], length);
            }
        }

        std::vector<size_t> order (places.size());
        for (size_t p = 0; p < order.size(); ++p) order[p] = p;
        std::sort (order.begin(), order.end(), [&] (size_t a, size_t b) { return places[a].target < places[b].target; });
        for (int gi = 0; gi < (int) from.size(); ++gi)
        {
            std::unique_ptr<ResamplingSource> src;
            for (size_t p : order)
            {
                if (old()) return;
                const auto& pl = places[p];
                const int length = (int) juce::jmin<int64_t> (juce::jmin (want[p], pl.lookBack), pl.end - pl.start);
                if (length <= 0) continue;
                const int64_t start = pl.target - length;
                const std::pair<int, std::pair<int64_t, int>> key { gi, { start, length } };
                std::shared_ptr<juce::AudioBuffer<float>> piece;
                {
                    const std::lock_guard<std::mutex> g (words->lock);
                    if (const auto it = words->audio.find (key); it != words->audio.end()) piece = it->second;
                }
                if (piece == nullptr)
                {
                    piece = std::make_shared<juce::AudioBuffer<float>> (from[(size_t) gi].channels, length);
                    piece->clear();
                    if (start >= 0) // before the top of the file there is nothing to announce with: silence
                    {
                        disk::giveWay (old);
                        if (src == nullptr)
                            if (auto r = disk::openReader (from[(size_t) gi].file, 512 * 1024))
                            {
                                src = std::make_unique<ResamplingSource> (r.release(), from[(size_t) gi].channels);
                                src->prepareToPlay (0, rate);
                            }
                        if (src != nullptr) *piece = pieceOf (*src, from[(size_t) gi].channels, start, length);
                    }
                    const std::lock_guard<std::mutex> g (words->lock);
                    words->audio[key] = piece;
                }
                audio[p].push_back (piece);
            }
        }

        auto plan = std::make_unique<AnnouncePlan>();
        for (size_t p = 0; p < places.size(); ++p)
        {
            if (audio[p].size() != from.size() || audio[p].empty()) continue;
            Announce a;
            a.block = places[p].block;
            a.length = audio[p][0]->getNumSamples();
            a.start = places[p].end - a.length; // aligned to the end: the announcement leads into the target
            for (size_t gi = 0; gi < from.size(); ++gi) a.stems.push_back ({ from[gi].stem, audio[p][gi] });
            plan->entries.push_back (std::move (a));
        }
        {
            const std::lock_guard<std::mutex> g (readyPlanLock);
            if (old()) return;
            readyPlan = std::move (plan);
            readyPlanRequest = request;
        }
        planDone.signal();
    });
    // The numbers of the blocks may have changed: until the new plan is ready the guide says what is in the file.
    // Usually it is a matter of milliseconds.
    for (int i = 0; i < 4 && ! planReady (request); ++i)
        planDone.wait (6);
    installAnnouncements();
    if (planInstalled != request) publishPlan (std::make_unique<AnnouncePlan>());
}

bool AudioEngine::planReady (int request)
{
    const std::lock_guard<std::mutex> g (readyPlanLock);
    return readyPlan != nullptr && readyPlanRequest == request;
}

void AudioEngine::installAnnouncements()
{
    std::unique_ptr<AnnouncePlan> plan;
    {
        const std::lock_guard<std::mutex> g (readyPlanLock);
        if (readyPlan == nullptr) return;
        plan = std::move (readyPlan);
        if (readyPlanRequest != announceRequest.load()) return; // about blocks that are no longer those
    }
    planInstalled = announceRequest.load();
    publishPlan (std::move (plan));
}

void AudioEngine::publishPlan (std::unique_ptr<AnnouncePlan> plan)
{
    // hand over to the audio thread; the old plan is freed a few seconds later
    announcePlan = plan.get();
    if (announceOwned != nullptr)
        announceGraveyard.push_back ({ juce::Time::getMillisecondCounter(), std::move (announceOwned) });
    announceOwned = std::move (plan);
}

int64_t AudioEngine::arrangementStart() const
{
    // "Originale" starts at the top of the file (count-in included); an arrangement at its first block
    if (song.activeArrangement >= 0 && ! blocks.empty())
        return blocks.front().start;
    return 0;
}

void AudioEngine::startJump (int64_t target, int sectionIndex, int arrIndex, int64_t fixedBoundary)
{
    if (target < 0)
        return;

    // Start filling the standby bank at the target right now.
    const int standby = 1 - activeBank.load();
    for (auto& s : stems)
        s->stream[standby]->seek (target);
    setBankUse (standby, disk::DiskStream::wanted);

    jumpSection = sectionIndex;
    jumpTargetStart = target;
    jumpArrIndex = arrIndex;
    jumpFixedBoundary = fixedBoundary;
    jumpRequestedAtMs = juce::Time::getMillisecondCounter();
    jumpState = 1;
    startTimerHz (100);
}

void AudioEngine::requestJump (int sectionIndex)
{
    // a section: the next block that plays it (after the current one), else its first block
    int best = -1;
    const int cur = arrCursor.load();
    for (int k = 0; k < (int) blocks.size(); ++k)
        if (blocks[(size_t) k].section == sectionIndex)
        {
            if (best < 0) best = k;
            if (k > cur) { best = k; break; }
        }
    if (best >= 0)
        requestBlockJump (best);
}

void AudioEngine::requestBlockJump (int blockIndex)
{
    if (! playing.load() || blockIndex < 0 || blockIndex >= (int) blocks.size())
        return;
    if (jumpState.load() != 0)
    {
        if (jumpFixedBoundary.load() < 0)
            return;      // a manual jump is already pending
        jumpState = 0;   // a manual jump replaces the automatic one
    }
    startJump (blocks[(size_t) blockIndex].start, blocks[(size_t) blockIndex].section, blockIndex, -1);
}

int AudioEngine::pendingJumpBlock() const
{
    return jumpState.load() == 0 ? -1 : jumpArrIndex.load();
}

void AudioEngine::arrangementChanged (int cursorShift)
{
    rebuildBlocks();
    // keep the cursor on the block being played (the same section may appear more than once)
    const int64_t pos = positionOverride >= 0 ? positionOverride : positionSamples.load();
    const int wanted = arrCursor.load() + cursorShift;
    int best = -1;
    for (int k = 0; k < (int) blocks.size(); ++k)
        if (pos >= blocks[(size_t) k].start && pos < blocks[(size_t) k].end
            && (best < 0 || std::abs (k - wanted) < std::abs (best - wanted)))
            best = k;
    arrCursor = best >= 0 ? best : juce::jlimit (0, juce::jmax (0, (int) blocks.size() - 1), wanted);
    if (jumpState.load() != 0 && jumpFixedBoundary.load() >= 0)
        jumpState = 0; // the automatic jump is planned again by arrangementTick()
}

double AudioEngine::remainingSeconds() const
{
    return pbc::arrangedRemainingSeconds (blocks, arrCursor.load(), positionSamples.load(), sampleRate);
}

void AudioEngine::toggleBlockLoop (int k)
{
    if (k < 0 || k >= (int) blocks.size())
        return;
    if (loopFlags.size() < blocks.size())
        loopFlags.resize (blocks.size(), 0);
    loopFlags[(size_t) k] = loopFlags[(size_t) k] ? 0 : 1;
    rebuildAnnouncements();
    // an automatic jump already planned for this block end is planned again with the new choice
    if (k == arrCursor.load() && jumpState.load() != 0 && jumpFixedBoundary.load() >= 0)
        jumpState = 0;
    arrangementTick();
}

bool AudioEngine::isBlockLooped (int k) const
{
    return k >= 0 && (size_t) k < loopFlags.size() && loopFlags[(size_t) k] != 0;
}

void AudioEngine::arrangementTick()
{
    if (blocks.empty())
        return;

    // a repeat is over once it has happened (one more pass only), or when the music has gone to another part before it
    auto loopOver = [this] (int b)
    {
        if (! isBlockLooped (b)) return;
        loopFlags[(size_t) b] = 0;
        rebuildAnnouncements();
    };
    if (swapCounter.load() != seenSwaps)
    {
        seenSwaps = swapCounter.load();
        loopOver (swapFrom.load());
    }
    const int64_t pos = positionSamples.load();
    int k = juce::jlimit (0, (int) blocks.size() - 1, arrCursor.load());

    if (jumpState.load() == 0)
    {
        // moved on by itself into the next adjacent block?
        while (k + 1 < (int) blocks.size() && pos >= blocks[(size_t) k].end && blocks[(size_t) k + 1].start == blocks[(size_t) k].end)
            ++k;
        const bool atArrangementEnd = song.activeArrangement >= 0 && k == (int) blocks.size() - 1 && pos >= blocks[(size_t) k].end;
        if (! atArrangementEnd && (pos < blocks[(size_t) k].start || pos >= blocks[(size_t) k].end))
        {
            // somewhere else (locate, scrub): the nearest block containing the position
            int best = -1;
            for (int j = 0; j < (int) blocks.size(); ++j)
                if (pos >= blocks[(size_t) j].start && pos < blocks[(size_t) j].end && (best < 0 || std::abs (j - k) < std::abs (best - k)))
                    best = j;
            if (best >= 0) k = best;
        }
        if (const int left = arrCursor.load(); playing.load() && k != left) loopOver (left);
        arrCursor = k;
    }

    const bool looped = isBlockLooped (k);

    // last block of an arrangement: stop exactly at its end (unless it is looping)
    const bool arranged = song.activeArrangement >= 0 || song.isEmpty(); // empty songs end with their last block
    const bool last = k == (int) blocks.size() - 1 && ! looped && ! isSequenceFaded();
    if (arranged)
        stopAtSample = last ? blocks[(size_t) k].end : -1;
    else // "Originale": at the end of the audio (the tail after the last part included)
        stopAtSample = last && song.lengthSeconds > 0.0 ? songEndSample() : -1;

    // what comes after this block: itself again (loop) or the next block if it is not adjacent in the file
    int target = -1;
    if (looped)
        target = k;
    else if (k + 1 < (int) blocks.size() && blocks[(size_t) k + 1].start != blocks[(size_t) k].end)
        target = k + 1;

    if (target >= 0 && playing.load() && jumpState.load() == 0
        && pos < blocks[(size_t) k].end && blocks[(size_t) k].end - pos < (int64_t) (3.0 * sampleRate))
        startJump (blocks[(size_t) target].start, blocks[(size_t) target].section, target, blocks[(size_t) k].end);
}

void AudioEngine::timerCallback()
{
    if (starting)
    {
        if (playing.load() || ! songLoaded) starting = false;
        else if (bankReady (activeBank.load(), startMargin) || juce::Time::getMillisecondCounter() - startAskedMs > 15000) // (a disk that wakes up takes seconds)
        {
            stopTimer();
            begin();
        }
        return;
    }
    if (jumpState.load() != 1)
    {
        stopTimer();
        return;
    }

    if (! playing.load() || juce::Time::getMillisecondCounter() - jumpRequestedAtMs > 8000)
    {
        jumpState = 0; // gave up: disk too slow or playback stopped
        status = "Salto annullato: i dati non erano pronti";
        stopTimer();
        return;
    }

    const int standby = 1 - activeBank.load();
    if (! bankReady (standby, startMargin))
        return; // not buffered yet, check again on the next tick

    // Everything is buffered. Automatic jump: exactly at the end of the block (if there is still time).
    const int64_t fixed = jumpFixedBoundary.load();
    if (fixed >= 0 && fixed > positionSamples.load() + safetyMarginSamples)
    {
        jumpBoundary = fixed;
        jumpState = 2;
        stopTimer();
        return;
    }
    // Manual jump (or a late automatic one): the next bar line, with a small safety margin.
    auto plan = pbc::planJump (song, jumpSection.load(), positionSamples.load(), sampleRate, safetyMarginSamples);
    plan.targetStartSample = jumpTargetStart.load();
    if (! plan.valid)
    {
        jumpState = 0;
        stopTimer();
        return;
    }

    jumpBoundary = plan.boundarySample;
    jumpTargetStart = plan.targetStartSample;
    jumpState = 2; // armed
    stopTimer();
}

double AudioEngine::positionSeconds() const
{
    return (double) positionSamples.load() / sampleRate;
}

int64_t AudioEngine::positionSmooth() const
{
    const int64_t now = positionSamples.load();
    if (! playing.load())
        return now;
    // the block being heard started at blockStartPos: move on with the clock, never past the next block
    const int64_t start = blockStartPos.load();
    const double elapsed = (juce::Time::getMillisecondCounterHiRes() - blockStartMs.load()) * 0.001 * sampleRate;
    const int64_t est = start + (int64_t) juce::jlimit (0.0, (double) (2 * blockSize), elapsed);
    return (est < start || std::abs (now - start) > 4 * (int64_t) blockSize) ? now : est; // after a jump: the real one
}

double AudioEngine::positionSecondsSmooth() const
{
    return (double) positionSmooth() / sampleRate;
}

int AudioEngine::currentSectionIndex() const
{
    return song.sectionIndexAtSample (positionSamples.load(), sampleRate);
}

int AudioEngine::pendingJumpSection() const
{
    return jumpState.load() == 0 ? -1 : jumpSection.load();
}

double AudioEngine::pendingJumpBeatsRemaining() const
{
    if (jumpState.load() != 2)
        return -1.0;

    const double nowBeat = song.tempo.secondsToBeat ((double) positionSamples.load() / sampleRate);
    const double atBeat = song.tempo.secondsToBeat ((double) jumpBoundary.load() / sampleRate);
    return juce::jmax (0.0, atBeat - nowBeat);
}

void AudioEngine::housekeeping()
{
    pad.collectGarbage();
    installAnnouncements();
    refreshLtcStart(); // changed by hand
    const auto now = juce::Time::getMillisecondCounter();
    if (swapCounter.load() != parkedSwaps) // a jump: the bank it left gives its memory back, once its last block is out
    {
        parkedSwaps = swapCounter.load();
        restingSinceMs = now;
    }
    if (const auto u = playing.load() ? disk::DiskStream::sounding : disk::DiskStream::idle; true) // stopped or started by the audio thread
        for (auto& s : stems)
            if (auto& st = *s->stream[activeBank.load()]; (st.use() == disk::DiskStream::sounding) != (u == disk::DiskStream::sounding))
                if (u == disk::DiskStream::sounding || st.use() == disk::DiskStream::sounding) st.setUse (u);
    if (restingSinceMs != 0 && now - restingSinceMs > 500)
    {
        restingSinceMs = 0;
        if (jumpState.load() == 0) setBankUse (1 - activeBank.load(), disk::DiskStream::parked);
    }
    announceGraveyard.erase (std::remove_if (announceGraveyard.begin(), announceGraveyard.end(),
                                             [now] (const auto& e) { return now - e.first > 3000; }),
                             announceGraveyard.end());
    retired.erase (std::remove_if (retired.begin(), retired.end(),
                                   [now] (const auto& r) { return now - r.first > 30000; }), // longer than any spoken cue
                   retired.end());

    if (fadeDone.exchange (false))
        stop(); // the audio thread already paused; rewind and restore the level
    if (endReached.exchange (false))
    {
        ++naturalEnds; // the song ended by itself (for the transition to the next one)
        stop();        // end of the arrangement
    }
    arrangementTick();
    if (guideKit != nullptr && std::abs (guideKit->rate - sampleRate) > 0.5 && ! playing.load())
        loadGuideKit (guideKitDir); // the device rate changed
    updateGuideEvents();
}

// ---------------------------------------------------------------------------------------
// Mixer
// ---------------------------------------------------------------------------------------

void AudioEngine::setStemName (int i, const juce::String& name)
{
    if (i < 0 || i >= (int) stems.size() || name.trim().isEmpty())
        return;
    stems[(size_t) i]->name = name.trim();
    song.tracks[(size_t) stems[(size_t) i]->trackIndex].name = name.trim().toStdString();
}

juce::String AudioEngine::stemName (int i) const
{
    return (i >= 0 && i < (int) stems.size()) ? stems[(size_t) i]->name : juce::String();
}

void AudioEngine::setStemGainDb (int i, float db)
{
    if (i >= 0 && i < (int) stems.size())
    {
        stems[(size_t) i]->gain = db <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (db);
        song.tracks[(size_t) stems[(size_t) i]->trackIndex].gainDb = db; // kept when switching key version
    }
}

void AudioEngine::reapplyMixFromSong()
{
    for (auto& st : stems)
    {
        const auto& t = song.tracks[(size_t) st->trackIndex];
        st->gain = t.gainDb <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (t.gainDb);
        st->outputPair = juce::jmax (0, t.outputPair);
        st->monoOutput = t.monoOutput;
        st->mute = t.muted;
        st->role = t.role;
    }
    applyLeveller();
    applyLoopSettingsFromSong();
}

float AudioEngine::stemGainDb (int i) const
{
    return (i >= 0 && i < (int) stems.size()) ? song.tracks[(size_t) stems[(size_t) i]->trackIndex].gainDb : 0.0f;
}

int AudioEngine::stemRole (int i) const
{
    return (i >= 0 && i < (int) stems.size()) ? stems[(size_t) i]->role : 0;
}

void AudioEngine::setLeveller (bool on, float targetLufs, float ceilingDbtp)
{
    levellerOn = on;
    levellerTarget = targetLufs;
    levellerCeiling = ceilingDbtp;
    applyLeveller();
}

void AudioEngine::setTrackLoudness (int trackIndex, float lufs, float truePeak)
{
    if (trackIndex < 0 || trackIndex >= (int) song.tracks.size())
        return;
    song.tracks[(size_t) trackIndex].measuredLufs = lufs;
    song.tracks[(size_t) trackIndex].measuredTruePeak = truePeak;
    applyLeveller();
}

void AudioEngine::setTrackRole (int stemIndex, int role)
{
    if (stemIndex < 0 || stemIndex >= (int) stems.size())
        return;
    stems[(size_t) stemIndex]->role = role;
    song.tracks[(size_t) stems[(size_t) stemIndex]->trackIndex].role = role;
    applyLeveller();
    rebuildAnnouncements();
}

float AudioEngine::stemLevellerDb (int i) const
{
    return (i >= 0 && i < (int) stems.size()) ? stems[(size_t) i]->levellerDb : 0.0f;
}

bool AudioEngine::stemLevellerPending (int i) const
{
    if (i < 0 || i >= (int) stems.size() || ! levellerOn || ! pbc::roleIsLevelled ((pbc::TrackRole) stems[(size_t) i]->role))
        return false;
    return song.tracks[(size_t) stems[(size_t) i]->trackIndex].measuredLufs <= -99.0f;
}

void AudioEngine::applyLeveller()
{
    for (auto& st : stems)
    {
        const auto& t = song.tracks[(size_t) st->trackIndex];
        float db = 0.0f;
        if (levellerOn && pbc::roleIsLevelled ((pbc::TrackRole) st->role))
            db = pbc::levellerGainDb (t.measuredLufs, t.measuredTruePeak, levellerTarget, levellerCeiling);
        st->levellerDb = db;
        st->trim = juce::Decibels::decibelsToGain (db); // the audio thread ramps to it
    }
}

void AudioEngine::setStemMute (int i, bool mute)
{
    if (i >= 0 && i < (int) stems.size())
    {
        stems[(size_t) i]->mute = mute;
        song.tracks[(size_t) stems[(size_t) i]->trackIndex].muted = mute; // saved with the song
    }
}

void AudioEngine::setStemSolo (int i, bool solo)
{
    if (i < 0 || i >= (int) stems.size())
        return;

    stems[(size_t) i]->solo = solo;
    bool any = false;
    for (const auto& s : stems)
        any = any || s->solo.load();
    anySolo = any;
}

void AudioEngine::setStemOutputPair (int i, int pair)
{
    if (i >= 0 && i < (int) stems.size())
        song.tracks[(size_t) stems[(size_t) i]->trackIndex].outputPair = pair;
    if (i >= 0 && i < (int) stems.size())
        stems[(size_t) i]->outputPair = juce::jmax (0, pair);
}

void AudioEngine::setStemMonoOutput (int i, int channel)
{
    if (i < 0 || i >= (int) stems.size())
        return;
    song.tracks[(size_t) stems[(size_t) i]->trackIndex].monoOutput = channel;
    stems[(size_t) i]->monoOutput = channel;
}

int AudioEngine::stemMonoOutput (int i) const
{
    return (i >= 0 && i < (int) stems.size()) ? stems[(size_t) i]->monoOutput.load() : -1;
}

int AudioEngine::stemOutputPair (int i) const
{
    return (i >= 0 && i < (int) stems.size()) ? stems[(size_t) i]->outputPair.load() : 0;
}

float AudioEngine::takeStemPeak (int i)
{
    return (i >= 0 && i < (int) stems.size()) ? stems[(size_t) i]->peak.exchange (0.0f) : 0.0f;
}

bool AudioEngine::isStemMuted (int i) const
{
    return i >= 0 && i < (int) stems.size() && stems[(size_t) i]->mute.load();
}

bool AudioEngine::isStemSolo (int i) const
{
    return i >= 0 && i < (int) stems.size() && stems[(size_t) i]->solo.load();
}

bool AudioEngine::isStemAudible (int i) const
{
    if (i < 0 || i >= (int) stems.size())
        return false;
    const auto& s = *stems[(size_t) i];
    return ! s.mute.load() && (! anySolo.load() || s.solo.load());
}

void AudioEngine::setMasterGainDb (float db)
{
    masterGain = db <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (db);
}

float AudioEngine::takeMasterPeak() { return masterPeak.exchange (0.0f); }
float AudioEngine::takeClickPeak() { return clickPeak.exchange (0.0f); }
float AudioEngine::takePadPeak() { return padPeak.exchange (0.0f); }

// ---------------------------------------------------------------------------------------
// Click, pad, LTC
// ---------------------------------------------------------------------------------------

void AudioEngine::setClick (bool enabled, float accent, float quarter, float eighth, float sixteenth, int outputChannel)
{
    clickAccent = accent;
    clickQuarter = quarter;
    clickEighth = eighth;
    clickSixteenth = sixteenth;
    clickChannel = juce::jmax (0, outputChannel);
    clickOn = enabled;
}

juce::File AudioEngine::basePad (int pitchClass)
{
    static const char* const names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile (juce::String (names[juce::jlimit (0, 11, pitchClass)]) + ".sequenze-pad");
}

std::shared_ptr<pbc::PadBuffer> AudioEngine::buildPadBuffer (const juce::File& file, double rate, juce::String& error)
{
    if (isBasePad (file)) // the app's own: calculated, there is no file
    {
        auto made = std::make_shared<pbc::PadBuffer>();
        bool minor = false;
        if (! pbc::renderBasePad (pbc::keyPitchClass (file.getFileNameWithoutExtension().toStdString(), minor), rate, made->left, made->right))
            return nullptr;
        return made;
    }
    auto reader = disk::openReader (file);
    if (reader == nullptr || rate <= 0.0)
    {
        error = "Impossibile aprire il pad: " + file.getFileName();
        return nullptr;
    }
    if ((double) reader->lengthInSamples / reader->sampleRate > 1800.0 || reader->lengthInSamples < reader->sampleRate * 4.0)
    {
        error = "Pad troppo corto o troppo lungo";
        return nullptr;
    }

    // the loop keeps at most 90 s of the steady part: reading the first 150 s is enough (and keeps RAM low)
    const int n = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 150.0));
    const int channels = juce::jmin (2, (int) reader->numChannels);
    juce::AudioBuffer<float> tmp (channels, n);
    reader->read (&tmp, 0, n, 0, true, channels > 1);

    const double ratio = reader->sampleRate / rate; // linear resampling, adequate for pads
    const int outLength = juce::jmax (1, (int) std::floor ((double) n / ratio));
    auto buffer = std::make_shared<pbc::PadBuffer>();
    buffer->left.resize ((size_t) outLength);
    buffer->right.resize ((size_t) outLength);

    const float* l = tmp.getReadPointer (0);
    const float* r = tmp.getReadPointer (channels > 1 ? 1 : 0);
    for (int i = 0; i < outLength; ++i)
    {
        const double src = (double) i * ratio;
        const int i0 = juce::jmin (n - 1, (int) src);
        const int i1 = (i0 + 1 < n) ? i0 + 1 : 0; // wraps: it is a loop
        const float f = (float) (src - (double) i0);
        buffer->left[(size_t) i] = l[i0] * (1.0f - f) + l[i1] * f;
        buffer->right[(size_t) i] = r[i0] * (1.0f - f) + r[i1] * f;
    }

    // an endless loop with no audible seam: the steady part, its end blended into its start
    pbc::makeSeamlessLoop (buffer->left, buffer->right, rate);
    return buffer;
}

AudioEngine::LoadResult AudioEngine::loadPad (const juce::File& file)
{
    juce::String error;
    auto buffer = buildPadBuffer (file, sampleRate, error);
    if (buffer == nullptr)
        return { false, error };
    padDone = padRequest.load(); // a direct load wins over older background loads
    {
        const std::lock_guard<std::mutex> l (readyPadLock);
        readyPad = nullptr;
    }
    padBuffer = buffer;
    padFile = file;
    padBufferRate = sampleRate;
    if (padWanted)
        pad.play (padBuffer);
    return { true, "Pad caricato: " + file.getFileName() };
}

juce::ThreadPool& AudioEngine::backgroundPool()
{
    if (padPool == nullptr)
        padPool = std::make_unique<juce::ThreadPool> (juce::ThreadPoolOptions{}.withThreadName ("Sequenze background").withNumberOfThreads (1));
    return *padPool;
}

namespace
{
// The level of a click track every 5 ms. Remembered for the last songs (both engines): the file is read once,
// not at every song change, transition and tempo edit.
struct ClickLevels
{
    std::vector<float> peaks;
    double frameSeconds = 0.005;
};

std::shared_ptr<const ClickLevels> readClickLevels (const juce::File& file, const std::function<bool()>& cancelled)
{
    static std::mutex lock;
    static std::map<juce::String, std::pair<juce::uint32, std::shared_ptr<const ClickLevels>>> known;
    juce::int64 size = 0, stamp = 0;
    disk::Copies::get().identity (file, size, stamp);
    const juce::String key = file.getFullPathName() + "|" + juce::String (size) + "|" + juce::String (stamp);
    {
        const std::lock_guard<std::mutex> l (lock);
        if (const auto it = known.find (key); it != known.end())
        {
            it->second.first = juce::Time::getMillisecondCounter();
            return it->second.second;
        }
    }

    auto levels = std::make_shared<ClickLevels>();
    auto remember = [&]
    {
        const std::lock_guard<std::mutex> l (lock);
        if (known.size() >= 16) // the one not used for the longest time
            known.erase (std::min_element (known.begin(), known.end(), [] (const auto& x, const auto& y) { return x.second.first < y.second.first; }));
        known[key] = { juce::Time::getMillisecondCounter(), levels };
        return levels;
    };
    // and kept on this computer from one day to the next
    const auto kept = AudioEngine::cacheFolder != juce::File() ? AudioEngine::cacheFolder.getChildFile (juce::String::toHexString (key.hashCode64()) + ".battiti") : juce::File();
    if (kept.existsAsFile())
    {
        juce::FileInputStream in (kept);
        if (in.openedOk() && in.readInt() == 0x31544250) // "PBT1"
        {
            levels->frameSeconds = in.readDouble();
            const int count = in.readInt();
            if (count >= 0 && in.getNumBytesRemaining() == (juce::int64) count * (juce::int64) sizeof (float) && levels->frameSeconds > 0.0)
            {
                levels->peaks.resize ((size_t) count);
                if (in.read (levels->peaks.data(), count * (int) sizeof (float)) == count * (int) sizeof (float))
                    return remember();
            }
        }
        levels->peaks.clear();
    }

    auto reader = disk::openReader (file);
    if (reader == nullptr || reader->sampleRate < 1000.0)
        return {};
    const int frame = juce::jmax (1, (int) std::lround (reader->sampleRate * 0.005));
    levels->frameSeconds = (double) frame / reader->sampleRate;
    levels->peaks.reserve ((size_t) (reader->lengthInSamples / frame + 1));
    const int channels = juce::jmin (2, (int) reader->numChannels);
    juce::AudioBuffer<float> buf (channels, frame * 100);
    for (juce::int64 pos = 0; pos < reader->lengthInSamples; pos += buf.getNumSamples())
    {
        disk::giveWay (cancelled);
        if (cancelled())
            return {};
        const int n = (int) juce::jmin ((juce::int64) buf.getNumSamples(), reader->lengthInSamples - pos);
        reader->read (&buf, 0, n, pos, true, channels > 1);
        for (int f = 0; f < n; f += frame)
        {
            float pk = 0.0f;
            for (int ch = 0; ch < channels; ++ch)
                pk = juce::jmax (pk, buf.getMagnitude (ch, f, juce::jmin (frame, n - f)));
            levels->peaks.push_back (pk);
        }
    }

    if (kept != juce::File() && kept.getParentDirectory().createDirectory())
    {
        juce::TemporaryFile temp (kept);
        bool ok = false;
        {
            juce::FileOutputStream out (temp.getFile());
            ok = out.openedOk() && out.writeInt (0x31544250) && out.writeDouble (levels->frameSeconds) && out.writeInt ((int) levels->peaks.size())
                 && out.write (levels->peaks.data(), levels->peaks.size() * sizeof (float));
        }
        if (ok) temp.overwriteTargetFileWithTemporary();
    }
    return remember();
}
} // namespace

void AudioEngine::analyseSongClick()
{
    // message thread: which beats have a click on the song's Click track (read in the background)
    const int request = ++clickMaskRequest;
    clickMaskPtr = nullptr;
    songHasClick = false;
    juce::File file;
    for (const auto& t : song.tracks)
        if (t.role == (int) pbc::TrackRole::Click && t.active)
        {
            const juce::String p (t.file);
            file = juce::File::isAbsolutePath (p) ? juce::File (p) : songBaseFolder.getChildFile (p);
            break;
        }
    if (! disk::Copies::get().available (file))
        return;
    songHasClick = true;
    const pbc::TempoMap tempo = song.tempo;
    backgroundPool().addJob ([this, file, tempo, request]
    {
        const auto levels = readClickLevels (file, [this, request] { return clickMaskRequest.load() != request; });
        if (clickMaskRequest.load() != request)
            return; // another song meanwhile
        if (levels == nullptr)
        {
            songHasClick = false; // not readable: the app's own click plays
            return;
        }
        auto mask = std::make_shared<pbc::ClickMask> (pbc::detectClickBeats (levels->peaks, levels->frameSeconds, tempo));
        const std::lock_guard<std::mutex> l (clickMaskLock);
        if (clickMaskRequest.load() != request)
            return;
        if (clickMasks.size() > 6)
            clickMasks.erase (clickMasks.begin(), clickMasks.end() - 3);
        clickMasks.push_back (mask);
        clickMaskPtr = mask.get();
    });
}

void AudioEngine::loadPadAsync (const juce::File& file)
{
    const int request = ++padRequest;
    const double rate = sampleRate;
    backgroundPool().addJob ([this, file, request, rate]
    {
        if (padRequest.load() != request)
            return; // a newer request is queued
        juce::String error;
        auto buffer = buildPadBuffer (file, rate, error);
        const std::lock_guard<std::mutex> l (readyPadLock);
        if (padRequest.load() != request)
            return;
        readyPad = buffer;
        readyPadFile = file;
        readyPadRate = rate;
        readyPadRequest = request;
    });
}

bool AudioEngine::installReadyPad()
{
    std::shared_ptr<const pbc::PadBuffer> buffer;
    juce::File file;
    double rate = 0.0;
    {
        const std::lock_guard<std::mutex> l (readyPadLock);
        if (readyPadRequest == 0 || readyPadRequest != padRequest.load())
            return false;
        buffer = std::move (readyPad);
        file = readyPadFile;
        rate = readyPadRate;
        readyPad = nullptr;
        readyPadRequest = 0;
    }
    padDone = padRequest.load();
    if (buffer == nullptr)
        return false; // could not be read: keep the previous pad
    if (std::abs (rate - sampleRate) > 1.0)
        return loadPad (file).ok; // the device rate changed meanwhile
    padBuffer = buffer;
    padFile = file;
    padBufferRate = rate;
    if (padWanted)
        pad.play (padBuffer);
    pad.collectGarbage();
    return true;
}

void AudioEngine::clearPad()
{
    padDone = ++padRequest; // drops background loads
    padWanted = false;
    pad.stop();
    padBuffer = nullptr;
    padFile = juce::File();
}

void AudioEngine::setPadPlaying (bool shouldPlay)
{
    padWanted = shouldPlay;
    if (shouldPlay && padBuffer != nullptr)
        pad.play (padBuffer);
    else
        pad.stop();
}

void AudioEngine::setLtc (int outputChannel, pbc::LtcRate rate, float amplitude)
{
    ltc.setAmplitude (amplitude);
    ltcRate = rate;
    if (outputChannel >= 0 && ltcChannel.load() < 0)
    {
        // LTC switched on while running: start from the current song position
        ltcLocatePending = true;
    }
    ltcChannel = outputChannel;
}

void AudioEngine::refreshLtcStart()
{
    pbc::Timecode tc;
    pbc::parseTimecode (song.ltcStart, tc);
    const int packed = tc.hours << 24 | tc.minutes << 16 | tc.seconds << 8 | tc.frames;
    if (ltcStart.exchange (packed) != packed) ltcLocatePending = true;
}

void AudioEngine::ltcFollow (int64_t samplePosition)
{
    if (const auto rate = ltcRate.load(); ltc.rate() != rate) ltc.prepare (sampleRate, rate);
    const int p = ltcStart.load();
    ltc.locate ((double) pbc::startFrames ({ p >> 24, p >> 16 & 255, p >> 8 & 255, p & 255, false }, ltc.rate()) + (double) samplePosition / sampleRate * ltc.fps());
}

void AudioEngine::prepareStreams()
{
    const double ahead = stems.size() > 24 ? 6.0 : 8.0; // seconds kept in memory for each track that plays
    for (auto& s : stems)
        for (auto& st : s->stream)
            st->prepare (sampleRate, ahead);
    seekAllBanks (positionSamples.load());
}

// ---------------------------------------------------------------------------------------
// Device callbacks
// ---------------------------------------------------------------------------------------

void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    sampleRate = device->getCurrentSampleRate();
    blockSize = juce::jmax (64, device->getCurrentBufferSizeSamples());
    if (songLoaded && loadedRate > 0.0 && std::abs (sampleRate - loadedRate) > 1.0)
        rateChanged = true; // positions, cues and the kit were made for the old rate

    const int numOut = juce::jmax (2, device->getActiveOutputChannels().getHighestBit() + 1);
    stemScratch.setSize (2, maxBlock);
    mixA.setSize (numOut, maxBlock);
    mixB.setSize (numOut, maxBlock);
    ltcScratch.assign ((size_t) maxBlock, 0.0f);
    clickScratch.assign ((size_t) maxBlock, 0.0f);
    guideScratch.assign ((size_t) maxBlock, 0.0f);
    padL.assign ((size_t) maxBlock, 0.0f);
    padR.assign ((size_t) maxBlock, 0.0f);

    pad.prepare (sampleRate, 2.0);
    if ((isBasePad (padFile) || padFile.existsAsFile()) && std::abs (padBufferRate - sampleRate) > 1.0)
        loadPad (padFile); // device rate changed: rebuild the pad at the new rate
    else if (padWanted && padBuffer != nullptr)
        pad.play (padBuffer);

    ltc.prepare (sampleRate, ltcRate);
    prepareStreams();
    appliedMaster = -1.0f;
    for (auto& s : stems)
        s->appliedGain = -1.0f;
    prepared = true;
}

void AudioEngine::audioDeviceStopped()
{
    playing = false;
    starting = false;
    prepared = false;
}

void AudioEngine::mixStem (Stem& stem, const juce::AudioBuffer<float>& src,
                           juce::AudioBuffer<float>& dest, int n, bool anySoloNow)
{
    const bool replacedGuide = genGuideOn.load() && stem.role == (int) pbc::TrackRole::Guide;
    const bool silent = stem.mute.load() || (anySoloNow && ! stem.solo.load()) || replacedGuide;
    const float target = silent ? 0.0f : stem.gain.load() * stem.trim.load();
    const float start = stem.appliedGain < 0.0f ? target : stem.appliedGain;
    stem.appliedGain = target;

    // post-fader peak for the meter
    float p = 0.0f;
    for (int ch = 0; ch < src.getNumChannels(); ++ch)
        p = juce::jmax (p, peakOf (src.getReadPointer (ch), n));
    keepMax (stem.peak, p * juce::jmax (start, target));

    const int mono = stem.monoOutput.load();
    if (mono >= 0)
    {
        // mono output: L and R summed (-6 dB each, so a centred stereo stem keeps its level)
        if (mono >= dest.getNumChannels())
            return;
        const float k = stem.numChannels == 1 ? 1.0f : 0.5f;
        for (int ch = 0; ch < stem.numChannels; ++ch)
            dest.addFromWithRamp (mono, 0, src.getReadPointer (ch), n, start * k, target * k);
        return;
    }

    const int left = stem.outputPair.load() * 2;
    const int right = left + 1;
    if (left >= dest.getNumChannels())
        return;

    float pl, pr;
    if (stem.numChannels == 1)
    {
        const float angle = (stem.pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f; // constant power
        pl = std::cos (angle);
        pr = std::sin (angle);
    }
    else
    {
        pl = stem.pan > 0.0f ? 1.0f - stem.pan : 1.0f;
        pr = stem.pan < 0.0f ? 1.0f + stem.pan : 1.0f;
    }

    dest.addFromWithRamp (left, 0, src.getReadPointer (0), n, start * pl, target * pl);
    if (right < dest.getNumChannels())
        dest.addFromWithRamp (right, 0, src.getReadPointer (stem.numChannels == 1 ? 0 : 1), n, start * pr, target * pr);
}

void AudioEngine::renderBank (int bank, juce::AudioBuffer<float>& dest, int n, int64_t pos)
{
    dest.clear (0, n);
    const bool soloNow = anySolo.load();

    // a junction announcement for the block being played?
    const Announce* ann = nullptr;
    if (pos >= 0)
        if (auto* plan = announcePlan.load())
        {
            const int cursor = arrCursor.load();
            for (const auto& a : plan->entries)
                if (a.block == cursor && pos < a.start + a.length && pos + n > a.start)
                    ann = &a;
        }

    for (int si = 0; si < (int) stems.size(); ++si)
    {
        auto& s = stems[(size_t) si];
        juce::AudioBuffer<float> view (stemScratch.getArrayOfWritePointers(), s->numChannels, n);
        s->stream[bank]->read (view, n);

        if (ann != nullptr)
            for (const auto& [index, audio] : ann->stems)
                if (index == si)
                {
                    const int from = (int) juce::jmax<int64_t> (0, ann->start - pos);        // inside this chunk
                    const int to = (int) juce::jmin<int64_t> (n, ann->start + ann->length - pos);
                    const int srcOffset = (int) (pos + from - ann->start);
                    for (int ch = 0; ch < s->numChannels; ++ch)
                        juce::FloatVectorOperations::copy (view.getWritePointer (ch, from),
                                                           audio->getReadPointer (juce::jmin (ch, audio->getNumChannels() - 1), srcOffset),
                                                           to - from);
                }
        // the song's click gives way to the app's (a little before the bar line: a live click may be early)
        if (pos >= 0 && s->role == (int) pbc::TrackRole::Click && appClickAudible())
            if (const auto* t = takeoverPtr.load())
            {
                const auto early = (int64_t) (0.06 * sampleRate);
                for (const auto& [a, b] : t->ranges)
                {
                    const auto from = juce::jlimit<int64_t> (0, n, a - early - pos), to = juce::jlimit<int64_t> (0, n, b - early - pos);
                    if (to > from)
                        for (int ch = 0; ch < s->numChannels; ++ch)
                            juce::FloatVectorOperations::clear (view.getWritePointer (ch, (int) from), (int) (to - from));
                }
            }
        mixStem (*s, view, dest, n, soloNow);
    }
}

void AudioEngine::performSwap (int offset)
{
    swapOffset = offset;
    swapBlockId = deviceBlock.load();
    const int previous = activeBank.load();
    oldBank = previous;
    activeBank = 1 - previous;
    xfadeRemaining = crossfadeSamples;
    setBankUse (1 - previous, disk::DiskStream::sounding);
    setBankUse (previous, disk::DiskStream::resting);

    const int64_t target = jumpTargetStart.load();
    positionSamples = target;
    if (jumpFixedBoundary.load() < 0 && fadeTarget.load() < 1.0f && ! stopWhenFaded.load())
    {
        fadeGain = 1.0f;     // a block chosen while faded: the sequence comes back on the bar line
        fadeTarget = 1.0f;
        appliedMaster = -1.0f;
    }
    swapFrom = arrCursor.load();
    if (jumpArrIndex.load() >= 0)
        arrCursor = jumpArrIndex.load();
    swapTo = arrCursor.load();
    ++swapCounter;
    ltcFollow (target); // LTC jumps together with the audio
    jumpState = 0;
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const*, int,
                                                    float* const* out, int numOut, int numSamples,
                                                    const juce::AudioIODeviceCallbackContext&)
{
    for (int ch = 0; ch < numOut; ++ch)
        juce::FloatVectorOperations::clear (out[ch], numSamples);

    // where this block starts, for an engine that follows this one (song transitions)
    blockStartPos = positionSamples.load();
    blockStartPlaying = playing.load();
    blockStartMs = juce::Time::getMillisecondCounterHiRes();
    lastBlockId = deviceBlock.load();

    if (mixA.getNumSamples() < maxBlock)
        return; // not prepared yet

    const juce::SpinLock::ScopedTryLockType songLocked (songLock);
    if (! songLocked.isLocked()) // a song is being loaded: only the pad
    {
        renderPad (out, numOut, numSamples);
        return;
    }

    // armed to start with another engine: begin on the exact sample it reaches the agreed position
    if (! playing.load() && songLoaded && startAt.load() >= 0)
        if (auto* leader = startLeader.load())
        {
            if (const int from = leaderReaches (*leader, startAt.load(), startLeaderBlock.load(), startAllowPrev.load(), numSamples); from >= 0)
            {
                startAt = -1;
                startLeader = nullptr;
                leader->ltcMuted = true; // the time code now belongs to the song that starts
                startFromAudioThread();
                float* shifted[64];
                const int n = juce::jmin (numOut, 64);
                for (int ch = 0; ch < n; ++ch) shifted[ch] = out[ch] + from;
                renderTransport (shifted, n, numSamples - from);
                renderPad (out, numOut, numSamples);
                return;
            }
        }

    if (! playing.load() && songLoaded && prerollOn.load())
    {
        renderPreroll (out, numOut, numSamples);
        renderPad (out, numOut, numSamples);
        return;
    }

    renderTransport (out, numOut, numSamples);
    renderPad (out, numOut, numSamples);
}

// ---------------------------------------------------------------------------------------
// Click first
// ---------------------------------------------------------------------------------------

void AudioEngine::startClickFirst()
{
    if (! songLoaded || playing.load() || prerollOn.load())
        return;
    const double seconds = (double) positionSamples.load() / sampleRate;
    const double beat = juce::jmax (0.0, song.tempo.secondsToBeat (seconds));
    const double bpm = song.tempo.bpmAtBeat (beat);
    auto tm = std::make_shared<pbc::TempoMap> (bpm, song.tempo.timeSignature(), 0.0);
    if (prerollTempos.size() > 8)
        prerollTempos.erase (prerollTempos.begin(), prerollTempos.end() - 4); // old ones, long unused
    prerollTempos.push_back (tm);
    prerollTempoPtr = tm.get();
    prerollBpm = bpm;
    prerollPos = 0;
    prerollArm = false;
    prerollMs = juce::Time::getMillisecondCounterHiRes();
    prerollOn = true;
}

void AudioEngine::retuneClickFirst()
{
    const auto* now = prerollTempoPtr.load();
    if (! prerollOn.load() || now == nullptr)
        return;
    const double beat = juce::jmax (0.0, song.tempo.secondsToBeat ((double) positionSamples.load() / sampleRate));
    const double bpm = song.tempo.bpmAtBeat (beat), old = prerollBpm.load();
    const auto a = now->timeSignature(), b = song.tempo.timeSignature();
    if (std::abs (bpm - old) < 1e-6 && a.numerator == b.numerator && a.denominator == b.denominator && a.slow == b.slow)
        return;
    auto tm = std::make_shared<pbc::TempoMap> (bpm, b, 0.0);
    if (prerollTempos.size() > 8)
        prerollTempos.erase (prerollTempos.begin(), prerollTempos.end() - 4);
    prerollTempos.push_back (tm);
    prerollPos = (int64_t) std::llround ((double) prerollPos.load() * old / bpm); // the same beat goes on
    prerollTempoPtr = tm.get();
    prerollBpm = bpm;
    if (prerollArm.load())
        armClickFirstStart(); // the downbeat it waits for has moved
}

void AudioEngine::stopClickFirst()
{
    prerollArm = false;
    prerollOn = false;
}

void AudioEngine::armClickFirstStart()
{
    if (! prerollOn.load())
        return;
    // the disk readers fill their first buffers now, so the start on the downbeat is clean
    if (prepared) setBankUse (activeBank.load(), disk::DiskStream::wanted);
    fadeTarget = 1.0f;
    stopWhenFaded = false;
    fadeGain = 1.0f;

    // When the sequence starts: one bar of count (at least 4 beats) after Play, and on the click's grid,
    // also when the song starts off the downbeat (a pick-up before bar 1): its beats continue the click.
    if (const auto* tm = prerollTempoPtr.load())
    {
        const double bpm = prerollBpm.load();
        const double bpb = juce::jmax (1.0, (double) tm->beatsPerBar());
        const double now = (double) prerollPos.load() / sampleRate * bpm / 60.0;
        const double songBeat = song.tempo.secondsToBeat ((double) positionSamples.load() / sampleRate);
        const double phase = songBeat - bpb * std::floor (songBeat / bpb); // 0 .. bpb: where in the bar it starts
        const double earliest = now + 4.0 - 0.5;                          // 4 beats (pressed a little late: still)
        const double at = phase + bpb * std::ceil ((earliest - phase) / bpb);
        prerollTarget = (int64_t) std::llround (at * 60.0 / bpm * sampleRate);
    }
    prerollArm = true;
}

double AudioEngine::clickFirstBeat() const
{
    if (! prerollOn.load())
        return 0.0;
    // samples rendered, moved on with the clock like positionSmooth()
    const double elapsed = juce::jlimit (0.0, 2.0 * blockSize, (juce::Time::getMillisecondCounterHiRes() - blockStartMs.load()) * 0.001 * sampleRate);
    const double pos = (double) prerollPos.load() - (double) blockSize + elapsed; // the block being heard
    return juce::jmax (0.0, pos) / sampleRate * prerollBpm.load() / 60.0;
}

void AudioEngine::renderClickInto (float* const* out, int numOut, int offset, const pbc::TempoMap& tm, int64_t pos, int n)
{
    pbc::ClickSettings cs;
    cs.accent = clickAccent.load();
    cs.quarter = clickQuarter.load();
    cs.eighth = clickEighth.load();
    cs.sixteenth = clickSixteenth.load();
    cs.sound = clickSound.load();
    cs.accentOn = clickAccentOn.load();
    int done = 0;
    while (done < n)
    {
        const int chunk = juce::jmin (n - done, maxBlock);
        juce::FloatVectorOperations::clear (clickScratch.data(), chunk);
        pbc::ClickGenerator::render (tm, cs, sampleRate, pos + done, clickScratch.data(), chunk);
        juce::FloatVectorOperations::multiply (clickScratch.data(), clickGain.load(), chunk);
        keepMax (clickPeak, peakOf (clickScratch.data(), chunk));
        const int ch = clickChannel.load();
        if (ch >= 0 && ch < numOut)
            juce::FloatVectorOperations::add (out[ch] + offset + done, clickScratch.data(), chunk);
        done += chunk;
    }
}

void AudioEngine::renderPreroll (float* const* out, int numOut, int numSamples)
{
    const auto* tm = prerollTempoPtr.load();
    if (tm == nullptr)
        return;
    const int64_t v = prerollPos.load();
    int cut = numSamples;
    if (prerollArm.load())
    {
        // the sequence starts where armClickFirstStart() put it (a bar of count, on the click's grid)
        const int64_t next = juce::jmax (v, prerollTarget.load());
        if (next - v < numSamples)
            cut = (int) juce::jmax<int64_t> (0, next - v);
    }
    if (cut > 0)
        renderClickInto (out, numOut, 0, *tm, v, cut);
    prerollPos = v + cut;

    if (cut < numSamples)
    {
        prerollArm = false;
        prerollOn = false;
        startFromAudioThread();
        float* shifted[64];
        const int n = juce::jmin (numOut, 64);
        for (int ch = 0; ch < n; ++ch) shifted[ch] = out[ch] + cut;
        renderTransport (shifted, n, numSamples - cut);
    }
}

int64_t AudioEngine::leaderPositionAtBlockStart (const AudioEngine& leader) const
{
    // the device calls every engine once per block, in some order: if the leader already ran this
    // block, its position has moved on, and the start of its block is what was saved at its start
    return leader.lastBlockId.load() == deviceBlock.load() ? leader.blockStartPos.load() : leader.positionSamples.load();
}

// Where in this buffer the leader gets to that sample of its song: playing on, or with a jump (an arrangement whose
// last part does not follow the one before it in the file). -1: not in this buffer.
int AudioEngine::leaderReaches (const AudioEngine& leader, int64_t sample, int block, bool allowPrevious, int numSamples) const
{
    if (! leaderWasPlaying (leader)) return -1;
    const bool ran = leader.lastBlockId.load() == deviceBlock.load();
    const int64_t lp = leaderPositionAtBlockStart (leader);
    if (ran ? leader.swapBlockId.load() == deviceBlock.load() : leader.jumpState.load() == 2)
        if (leader.jumpTargetStart.load() == sample && (block < 0 || leader.jumpArrIndex.load() == block))
        {
            const int64_t at = ran ? (int64_t) leader.swapOffset.load() : juce::jmax ((int64_t) 0, leader.jumpBoundary.load() - lp);
            if (at < numSamples) return (int) at;
        }
    const int cursor = leader.arrCursor.load();
    const bool rightBlock = block < 0 || cursor == block || (allowPrevious && cursor == block - 1);
    return rightBlock && lp <= sample && sample < lp + numSamples ? (int) (sample - lp) : -1;
}

bool AudioEngine::leaderWasPlaying (const AudioEngine& leader) const
{
    return leader.lastBlockId.load() == deviceBlock.load() ? leader.blockStartPlaying.load() : leader.playing.load();
}

void AudioEngine::startFromAudioThread()
{
    fadeTarget = 1.0f;
    stopWhenFaded = false;
    fadeGain = 1.0f;
    appliedMaster = -1.0f;
    ltcMuted = false;
    ltcLocatePending = true;
    setBankUse (activeBank.load(), disk::DiskStream::sounding);
    playing = true;
    ++startsFired;
}

void AudioEngine::armStartWith (AudioEngine* leader, int64_t leaderSample, int leaderBlock, bool allowPreviousBlock)
{
    if (prepared && ! playing.load()) setBankUse (activeBank.load(), disk::DiskStream::wanted);
    startLeaderBlock = leaderBlock;
    startAllowPrev = allowPreviousBlock;
    startLeader = leader;
    startAt = leaderSample; // last: the audio thread checks this one first
}

int64_t AudioEngine::songEndSample() const
{
    if (blocks.empty())
        return -1;
    const bool arranged = song.activeArrangement >= 0 || song.isEmpty();
    const int64_t lastEnd = blocks.back().end;
    if (arranged)
        return lastEnd;
    return juce::jmax (lastEnd, (int64_t) std::llround (song.lengthSeconds * sampleRate));
}

void AudioEngine::copySettingsFrom (const AudioEngine& o)
{
    clickAccent = o.clickAccent.load();
    clickQuarter = o.clickQuarter.load();
    clickEighth = o.clickEighth.load();
    clickSixteenth = o.clickSixteenth.load();
    clickSound = o.clickSound.load();
    clickAccentOn = o.clickAccentOn.load();
    clickAuto = o.clickAuto.load();
    clickChannel = o.clickChannel.load();
    clickGain = o.clickGain.load();
    guideGain = o.guideGain.load();
    guideMuted = o.guideMuted.load();
    guideChannel = o.guideChannel.load();
    masterGain = o.masterGain.load();
    levellerOn = o.levellerOn;
    levellerTarget = o.levellerTarget;
    levellerCeiling = o.levellerCeiling;
    ltcRate = o.ltcRate.load();
    ltcChannel = o.ltcChannel.load();
    if (o.guideKit != nullptr && std::abs (o.guideKit->rate - o.sampleRate) < 0.5)
    {
        // the same spoken cues, already in memory
        sampleRate = o.sampleRate;
        guideKit = o.guideKit;
        guideKitPtr = guideKit.get();
        guideKitDir = o.guideKitDir;
        lastEventKey = "-";
    }
    else if (o.guideKitDir.isDirectory())
        loadGuideKit (o.guideKitDir);
}

void AudioEngine::renderPad (float* const* out, int numOut, int numSamples)
{
    const int left = padPair.load() * 2;
    const int lc = ltcChannel.load();
    if (left >= numOut)
        return;

    int done = 0;
    while (done < numSamples)
    {
        const int chunk = juce::jmin (numSamples - done, maxBlock);
        juce::FloatVectorOperations::clear (padL.data(), chunk);
        juce::FloatVectorOperations::clear (padR.data(), chunk);
        pad.process (padL.data(), padR.data(), chunk);

        // cutoff: a gentle low-pass, glides to the knob value so turning it does not click
        const float target = juce::jlimit (60.0f, 20000.0f, padCutoffTarget.load());
        const float top = (float) juce::jmin (19000.0, sampleRate * 0.45);
        if (target < top || padCutoffNow < top)
        {
            if (padCutoffApplied < 0.0f) // was bypassed: start clean from the top
            {
                padFilterL.reset();
                padFilterR.reset();
                padCutoffNow = juce::jmin (padCutoffNow, top);
            }
            const float ratio = std::pow (target / juce::jmax (1.0f, padCutoffNow), juce::jmin (1.0f, (float) chunk / (float) (sampleRate * 0.05)));
            padCutoffNow = juce::jlimit (60.0f, 20000.0f, padCutoffNow * ratio);
            const float f = juce::jmin (padCutoffNow, top);
            if (std::abs (f - padCutoffApplied) > padCutoffApplied * 0.003f)
            {
                const auto c = juce::IIRCoefficients::makeLowPass (sampleRate, f, 0.75);
                padFilterL.setCoefficients (c);
                padFilterR.setCoefficients (c);
                padCutoffApplied = f;
            }
            padFilterL.processSamples (padL.data(), chunk);
            padFilterR.processSamples (padR.data(), chunk);
            if (target >= top && padCutoffNow >= top * 0.995f)
            {
                padCutoffNow = 20000.0f; // fully open again: bypass
                padCutoffApplied = -1.0f;
            }
        }
        else
            padCutoffApplied = -1.0f;
        keepMax (padPeak, juce::jmax (peakOf (padL.data(), chunk), peakOf (padR.data(), chunk)));

        if (left != lc)
            juce::FloatVectorOperations::add (out[left] + done, padL.data(), chunk);
        if (left + 1 < numOut && left + 1 != lc)
            juce::FloatVectorOperations::add (out[left + 1] + done, padR.data(), chunk);
        done += chunk;
    }
}

void AudioEngine::renderTransport (float* const* out, int numOut, int numSamples)
{
    if (! playing.load() || ! songLoaded)
        return;

    if (auto* t = pendingTempoPtr.exchange (nullptr))
    {
        audioTempoPtr = t;
        const int64_t rel = pendingRelocate.exchange (-1);
        if (rel >= 0) // a new tempo in an empty song: the same bar, at its new position
        {
            positionSamples = rel;
            xfadeRemaining = 0;
            ltcLocatePending = true;
        }
    }

    if (ltcLocatePending.exchange (false) || ltc.rate() != ltcRate.load())
        ltcFollow (positionSamples.load());

    const int mixChannels = juce::jmin (numOut, mixA.getNumChannels());
    int done = 0;

    while (done < numSamples && playing.load())
    {
        int chunk = juce::jmin (numSamples - done, maxBlock);
        const int64_t pos = positionSamples.load();

        const bool armed = jumpState.load() == 2;
        const int64_t boundary = armed ? jumpBoundary.load() : 0;

        if (armed && boundary <= pos)
        {
            performSwap (done); // boundary reached (or slightly late): jump now
            continue;
        }
        if (armed)
            chunk = (int) juce::jmin<int64_t> (chunk, boundary - pos);
        const int64_t forced = forcedStop.load();
        if (forced >= 0)
        {
            if (pos >= forced)
            {
                playing = false; // handed over to another engine: no rewind, no "end reached"
                forcedStop = -1;
                break;
            }
            chunk = (int) juce::jmin<int64_t> (chunk, forced - pos);
        }
        const int64_t stopAt = armed ? -1 : stopAtSample.load();
        if (stopAt >= 0)
        {
            if (pos >= stopAt)
            {
                playing = false;
                endReached = true;
                break;
            }
            chunk = (int) juce::jmin<int64_t> (chunk, stopAt - pos);
        }

        // render the active bank (and the outgoing one while cross-fading)
        renderBank (activeBank.load(), mixA, chunk, pos);
        if (xfadeRemaining > 0)
        {
            renderBank (oldBank, mixB, chunk);
            const int fadeLen = juce::jmin (xfadeRemaining, chunk);
            for (int ch = 0; ch < mixChannels; ++ch)
            {
                auto* a = mixA.getWritePointer (ch);
                const auto* b = mixB.getReadPointer (ch);
                for (int i = 0; i < fadeLen; ++i)
                {
                    const float g = (float) (crossfadeSamples - xfadeRemaining + i) / (float) crossfadeSamples;
                    a[i] = a[i] * g + b[i] * (1.0f - g);
                }
            }
            xfadeRemaining -= fadeLen;
        }

        // the rest of the sequence: generated guide and loops
        if (genGuideOn.load())
            renderGuideVoice (pos, chunk, mixA, mixChannels);
        renderLoops (pos, chunk, mixA, mixChannels);

        // master fader and fades apply to the sequence only (not to click / pad / LTC)
        float fadeStart = fadeGain.load(), fadeEnd = fadeStart;
        const float fadeTo = fadeTarget.load();
        if (std::abs (fadeStart - fadeTo) > 1.0e-6f)
        {
            const float step = fadeStep.load() * (float) chunk;
            fadeEnd = fadeTo < fadeStart ? juce::jmax (fadeTo, fadeStart - step) : juce::jmin (fadeTo, fadeStart + step);
            fadeGain = fadeEnd;
        }
        const float masterNow = masterGain.load();
        const float gEnd = masterNow * fadeEnd;
        const float gStart = appliedMaster < 0.0f ? masterNow * fadeStart : appliedMaster;
        appliedMaster = gEnd;

        float mp = 0.0f;
        for (int ch = 0; ch < mixChannels; ++ch)
        {
            mixA.applyGainRamp (ch, 0, chunk, gStart, gEnd);
            mp = juce::jmax (mp, peakOf (mixA.getReadPointer (ch), chunk));
        }
        keepMax (masterPeak, mp);

        // the song's own click wins: the app's click only on the beats where it is silent
        const bool masked = clickAuto.load() && songHasClick.load();
        const auto* mask = masked ? clickMaskPtr.load() : nullptr;
        if (clickOn.load() && ! clickHeld.load())
        {
            pbc::ClickSettings cs;
            cs.accent = clickAccent.load();
            cs.quarter = clickQuarter.load();
            cs.eighth = clickEighth.load();
            cs.sixteenth = clickSixteenth.load();
            cs.sound = clickSound.load();
            cs.accentOn = clickAccentOn.load();
            cs.mask = mask;

            juce::FloatVectorOperations::clear (clickScratch.data(), chunk);
            if (const auto* tm = audioTempoPtr.load())
            {
                const auto* t = masked ? takeoverPtr.load() : nullptr;
                for (int at = 0; at < chunk;) // stretches with and without the song's click
                {
                    bool ours = false;
                    int64_t end = pos + chunk;
                    if (t != nullptr)
                        for (const auto& [a, b] : t->ranges)
                        {
                            if (pos + at >= a && pos + at < b) { ours = true; end = juce::jmin (end, b); }
                            else if (a > pos + at) end = juce::jmin (end, a);
                        }
                    const int n = (int) (end - (pos + at));
                    cs.mask = ours ? nullptr : mask;
                    if (ours || ! masked || mask != nullptr)
                        pbc::ClickGenerator::render (*tm, cs, sampleRate, pos + at, clickScratch.data() + at, n);
                    at += n;
                }
            }
            juce::FloatVectorOperations::multiply (clickScratch.data(), clickGain.load(), chunk);
            keepMax (clickPeak, peakOf (clickScratch.data(), chunk));

            const int ch = clickChannel.load(); // mono, one output only
            if (ch >= 0 && ch < mixChannels)
                juce::FloatVectorOperations::add (mixA.getWritePointer (ch), clickScratch.data(), chunk);
        }

        for (int ch = 0; ch < mixChannels; ++ch)
            juce::FloatVectorOperations::copy (out[ch] + done, mixA.getReadPointer (ch), chunk);

        // LTC replaces whatever is routed to its channel
        const int lc = ltcChannel.load();
        if (lc >= 0 && lc < numOut)
        {
            if (ltcMuted.load()) // another engine (the next song) sends the time code
                juce::FloatVectorOperations::clear (out[lc] + done, chunk);
            else
            {
                ltc.render (ltcScratch.data(), chunk);
                juce::FloatVectorOperations::copy (out[lc] + done, ltcScratch.data(), chunk);
            }
        }

        positionSamples = pos + chunk;
        done += chunk;

        if (armed && positionSamples.load() >= boundary)
            performSwap (done);

        if (stopWhenFaded.load() && fadeEnd <= 0.0f)
        {
            fadeDone = true; // the message thread rewinds in housekeeping()
            playing = false;
        }
    }
}
