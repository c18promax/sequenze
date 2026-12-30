#pragma once
#include "Click.h"
#include "Disk.h"
#include "GuideCues.h"
#include "Jump.h"
#include "Ltc.h"
#include "Loudness.h"
#include "Pad.h"
#include "ResamplingSource.h"
#include "Song.h"
#include <atomic>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include <map>
#include <memory>
#include <vector>

// Multitrack engine: streams the active stems from disk, mixes them live (gain / mute / solo /
// output pair per stem, master, meters), performs bar-quantised section jumps and generates LTC
// on one output channel.
//
// Jumps use two "banks" of readers per stem. The standby bank is seeked to the target section as
// soon as a jump is requested ("prefetch on request"); once its buffers are filled the jump is armed
// for the next bar line, where the audio thread swaps banks with a short cross-fade and relocates the LTC.
class AudioEngine : public juce::AudioIODeviceCallback,
                    private juce::Timer
{
public:
    explicit AudioEngine (juce::AudioDeviceManager& dm);
    ~AudioEngine() override;

    struct LoadResult
    {
        bool ok = false;
        juce::String message;
        int missing = 0;   // tracks whose file is not there: the song plays without them
    };

    // Message thread only. File paths in song.tracks are absolute or relative to baseFolder.
    LoadResult loadSong (const pbc::Song& song, const juce::File& baseFolder);

    // ---- transport ----------------------------------------------------------------------------
    void play();
    void pause();                          // keeps the position
    void stop();                           // stops and rewinds
    void fadeOutAndStop (double seconds = 4.0);
    void requestJump (int sectionIndex);
    void locate (int64_t samplePosition);  // only while stopped
    void notifyStructureChanged();         // call after editing sections: cancels a pending jump
    // Empty songs: a new tempo, also while playing (the playhead stays on the same bar).
    // refitLoops: stretch the loops to the new tempo now (slower: do it when the value settles).
    bool setSongBpm (double bpm, bool refitLoops = true);

    bool isPlaying() const { return playing.load(); }
    // Play was pressed and the disk is not ready yet: it starts by itself in a moment (never a frozen window).
    bool isStarting() const { return starting; }
    bool isFading() const { return fadeTarget.load() < 1.0f; }

    // Fade of the sequence only (stems, loops, generated guide): the click, the pad and the LTC go on,
    // so the band can keep playing. Choosing a block brings the sequence back on its next bar line;
    // fadeInSequence() brings it back where it is.
    void fadeOutSequence (double seconds = 4.0);
    void fadeInSequence (double seconds = 0.3);
    bool isSequenceFaded() const { return fadeTarget.load() < 1.0f && ! stopWhenFaded.load(); }
    double positionSeconds() const;
    // for the screen: between two audio blocks, where playback is now (moves every frame, not every block)
    double positionSecondsSmooth() const;
    int64_t positionSmooth() const;
    int currentSectionIndex() const;

    // ---- arrangement (playing order of the blocks; "Originale" = file order) ------------------------------
    // Jumps between non-adjacent blocks happen by themselves, exactly at the end of each block.
    const std::vector<pbc::PlayBlock>& playBlocks() const { return blocks; }
    int currentBlock() const { return arrCursor.load(); }
    int pendingJumpBlock() const;               // -1 if none
    bool isManualJumpPending() const { return jumpState.load() != 0 && jumpFixedBoundary.load() < 0; }
    void requestBlockJump (int blockIndex);     // manual (section bar, keys): on the next bar line
    // After editing the arrangement. cursorShift: blocks inserted (+) / removed (-) before the playing one.
    void arrangementChanged (int cursorShift = 0); // also rebuilds the block list
    void locateBlock (int blockIndex);          // stopped: playhead to the start of that block
    double remainingSeconds() const;            // to the end of the arrangement

    // ---- transitions between songs ---------------------------------------------------------------------
    // Two engines on the same device, each its own callback: the next song waits loaded on a second engine,
    // starts on the exact sample this one reaches, and later hands back over the same way.
    void copySettingsFrom (const AudioEngine& other);   // click, guide, master, leveller, LTC: before loadSong()
    // One device block = one tick: a tiny callback registered on the device BEFORE any engine advances it,
    // so every engine knows whether another one has already rendered the current block.
    static std::atomic<juce::uint64> deviceBlock;
    static juce::File cacheFolder; // what is worked out once per file (the level of the click)
    struct BlockClock : public juce::AudioIODeviceCallback
    {
        void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n,
                                               const juce::AudioIODeviceCallbackContext&) override
        {
            for (int ch = 0; ch < numOut; ++ch) juce::FloatVectorOperations::clear (out[ch], n);
            ++deviceBlock;
        }
        void audioDeviceAboutToStart (juce::AudioIODevice*) override {}
        void audioDeviceStopped() override {}
    };
    // Start playing (from my current position) when `leader` reaches `leaderSample` while playing block
    // `leaderBlock` (or the one before it when the two are adjacent in the file: the cursor follows later).
    void armStartWith (AudioEngine* leader, int64_t leaderSample, int leaderBlock, bool allowPreviousBlock);
    void disarmStart() { startAt = -1; startLeader = nullptr; }
    bool isStartArmed() const { return startAt.load() >= 0; }
    int startsFiredCount() const { return startsFired.load(); }
    void setForcedStop (int64_t mySample) { forcedStop = mySample; } // stop exactly there (no rewind); -1 none
    int64_t songEndSample() const;   // where playback ends by itself (end of the last block / of the audio)
    int naturalEndCount() const { return naturalEnds.load(); }
    // the card changed sample rate (another app, e.g. MainStage): the song must be set up again
    bool takeRateChanged() { return rateChanged.exchange (false); }
    int64_t positionNow() const { return positionSamples.load(); }

    // Repeat (live): a block with repeat on plays once more from its beginning when it ends, then the
    // arrangement goes on (the repeat switches itself off). Press again during the repeat for another
    // one. Not saved with the song.
    void toggleBlockLoop (int blockIndex);
    bool isBlockLooped (int blockIndex) const;
    void clearLoops() { loopFlags.clear(); }

    // ---- generated guide: spoken cues from a folder of the user's files ------------------------------------
    // "Intro.wav", "Strofa.wav", "Strofa 2.wav", "Coro.wav", "1.wav".."4.wav"... (see pbc::parseCueFileName).
    // Each cue announces the next block on the first beat of the last bar; the count-in counts.
    LoadResult loadGuideKit (const juce::File& folder);   // message thread
    juce::StringArray guideKitCues() const;                 // what was recognised, for the settings
    bool hasGuideKit() const { return guideKit != nullptr && ! guideKit->audio.empty(); }
    juce::File guideKitFolder() const { return guideKitDir; }
    void setGeneratedGuide (bool on);                       // per song (saved with it)
    void setOriginalGuideInArrangements (bool on);          // per song: the base's guide also in arrangements
    // On in empty songs (or when chosen for a song), and in the arrangements of a multitrack only when
    // "Generata" was chosen for it: then the original guide track is muted and the guide is rebuilt from
    // the kit in the order of the arrangement. Otherwise the song's own guide plays (joins fixed).
    bool generatedGuideActive() const
    {
        return hasGuideKit() && (song.generatedGuide || song.isEmpty()
                                 || (song.activeArrangement >= 0 && ! song.originalGuideInArrangements));
    }
    void setGuideGainDb (float db) { guideGain = db <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (db); }
    void setGuideChannel (int ch) { guideChannel = juce::jmax (0, ch); }
    int getGuideChannel() const { return guideChannel.load(); }
    void setGuideMuted (bool m) { guideMuted = m; }
    float takeGuidePeak();

    // ---- loop lanes (shaker, tambourine, percussion): in time with the song, on in the sections that want them
    LoadResult addLoopLane (const juce::File& file);
    void removeLoopLane (int lane);
    int numLoopLanes() const { return (int) song.loopLanes.size(); }
    juce::String loopLaneName (int lane) const;
    juce::String loopLaneInfo (int lane) const;          // "4 bt a 96 BPM -> 100 BPM"
    void toggleLoopCell (int sectionIndex, int lane);
    void setLoopGainDb (int lane, float db);
    void setLoopMuted (int lane, bool m);
    bool isLoopMuted (int lane) const { return lane >= 0 && lane < pbc::maxLoopLanes && loopMuteFlags[lane].load(); }
    void setLoopOutput (int lane, int monoChannel, int pair); // monoChannel >= 0, or -1 and a stereo pair
    float takeLoopPeak (int lane);
    void prepareLoops();                                  // (re)reads and fits the loops to the song tempo
    int pendingJumpSection() const;        // -1 if none
    double pendingJumpBeatsRemaining() const; // -1 if unknown / none
    const pbc::Song& getSong() const { return song; }
    pbc::Song& songForEditing() { return song; } // message thread: edit sections only, never tempo/tracks while playing
    double getSampleRate() const { return sampleRate; }
    juce::String statusMessage() const { return status; }
    juce::String deviceDescription() const;
    int getNumOutputChannels() const; // outputs the current device really offers (>= 2)

    // ---- live mixer ----------------------------------------------------------------------------
    int numStems() const { return (int) stems.size(); }
    juce::String stemName (int i) const;
    void setStemName (int i, const juce::String& name); // also in the song
    void setStemGainDb (int i, float db);   // <= -59.9 dB means off
    float stemGainDb (int i) const;
    void reapplyMixFromSong();              // after the song's track settings were replaced (undo)
    // Output of a stem: a single (mono) output 0..n-1 or a stereo pair.
    void setStemMonoOutput (int i, int channel);   // -1 = use the stereo pair
    int stemMonoOutput (int i) const;
    int stemRole (int i) const;             // pbc::TrackRole

    // LUFS leveller for click and guide stems: a fixed gain per song from the import analysis.
    void setLeveller (bool on, float targetLufs, float ceilingDbtp);
    bool levellerEnabled() const { return levellerOn; }
    void setTrackLoudness (int trackIndex, float lufs, float truePeak);
    void setTrackRole (int stemIndex, int role);
    float stemLevellerDb (int i) const;     // gain the leveller applies (0 if none)
    bool stemLevellerPending (int i) const; // levelled role, analysis not finished yet
    void setStemMute (int i, bool mute);
    void setStemSolo (int i, bool solo);
    void setStemOutputPair (int i, int pair);
    int stemOutputPair (int i) const;
    bool isStemMuted (int i) const;
    bool isStemMissing (int i) const { return i >= 0 && i < (int) stems.size() && stems[(size_t) i]->missing; }
    int stemTrackIndex (int i) const { return i >= 0 && i < (int) stems.size() ? stems[(size_t) i]->trackIndex : -1; } // in song.tracks
    bool isStemSolo (int i) const;
    bool isStemAudible (int i) const;       // not muted, and (no solo active or this one is solo)
    float takeStemPeak (int i);             // linear peak since the last call
    void setMasterGainDb (float db);
    float takeMasterPeak();

    // Click: synthesised, mono, on ONE output channel (0-based), follows the song position.
    void setClick (bool enabled, float accent, float quarter, float eighth, float sixteenth, int outputChannel);
    void setClickChannel (int outputChannel) { clickChannel = juce::jmax (0, outputChannel); }
    void setClickEnabled (bool on) { clickOn = on; }
    // the app's click only where the multitrack's Click track is silent (analysed in the background on load)
    void setClickAuto (bool on) { clickAuto = on; }
    bool clickMaskReady() const { return clickMaskPtr.load() != nullptr; }
    // Click first: the click alone at the tempo where the song starts, so the band can begin before the
    // sequence. armClickFirstStart() then starts the sequence on the next downbeat of that click.
    void startClickFirst();
    void stopClickFirst();
    void armClickFirstStart();
    void disarmClickFirstStart() { prerollArm = false; }
    bool isClickFirst() const { return prerollOn.load(); }
    bool clickFirstArmed() const { return prerollArm.load(); }
    double clickFirstBeat() const;   // beats since the click started (for the lights and the MIDI clock)
    void setClickHeld (bool b) { clickHeld = b; } // silent while the ONE is being tapped
    double clickFirstBpm() const { return prerollBpm.load(); }
    bool isClickEnabled() const { return clickOn.load(); }
    void setClickGainDb (float db) { clickGain = db <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (db); }
    void setClickLevels (float accent, float quarter, float eighth, float sixteenth)
    {
        clickAccent = accent; clickQuarter = quarter; clickEighth = eighth; clickSixteenth = sixteenth;
    }
    int getClickChannel() const { return clickChannel.load(); }
    void setClickSound (int sound) { clickSound = sound; }
    void setClickAccentOn (bool on) { clickAccentOn = on; }
    float takeClickPeak();

    // Pad: independent loop on an output pair (0 = outputs 1-2, 1 = outputs 3-4, ...).
    LoadResult loadPad (const juce::File& file); // message thread; seamless loop, max 3 minutes
    // Loads a pad on a background thread (no stall during a song change); installReadyPad() puts it in
    // place on the message thread (call it from a timer). The newest request wins.
    void loadPadAsync (const juce::File& file);
    bool installReadyPad();
    static juce::File basePad (int pitchClass); // the pad that comes with the app: the name of a file that is never there
    static bool isBasePad (const juce::File& f) { return f.hasFileExtension ("sequenze-pad"); }
    void clearPad();                       // no pad at all (stops it)
    bool padLoading() const { return padRequest.load() != padDone.load(); }
    const juce::File& currentPadFile() const { return padFile; }
    bool isPadPlaying() const { return padWanted; }
    void setPadWanted (bool w) { padWanted = w; } // starts with the pad that is loading (no old pad first)
    void setPadCutoff (float hz) { padCutoffTarget = hz; } // low-pass; >= 19000 = open
    void setPadPlaying (bool shouldPlay);
    void setPadOutputPair (int outputPair) { padPair = juce::jmax (0, outputPair); }
    int getPadOutputPair() const { return padPair.load(); }
    void setPadGainDb (float db) { pad.setGain (db <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (db)); }
    bool hasPad() const { return padBuffer != nullptr; }
    float takePadPeak();

    void housekeeping(); // call regularly from the message thread

    // outputChannel: 0-based index, -1 = LTC off. Both can change while it plays.
    void setLtc (int outputChannel, pbc::LtcRate rate, float amplitude);

    // juce::AudioIODeviceCallback
    void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;
    void audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                           float* const* outputChannelData, int numOutputChannels,
                                           int numSamples,
                                           const juce::AudioIODeviceCallbackContext& context) override;

private:
    struct Stem
    {
        juce::String name;
        std::unique_ptr<disk::DiskStream> stream[2];
        int numChannels = 2;
        float pan = 0.0f;
        double fileSampleRate = 48000.0;
        int trackIndex = 0;
        int role = 0;
        juce::File file;
        bool missing = false;
        float levellerDb = 0.0f;
        std::atomic<float> trim { 1.0f }; // leveller gain

        std::atomic<int> outputPair { 0 };
        std::atomic<int> monoOutput { -1 }; // >= 0: L+R summed on this one output
        std::atomic<float> gain { 1.0f };
        std::atomic<bool> mute { false };
        std::atomic<bool> solo { false };
        std::atomic<float> peak { 0.0f };
        float appliedGain = -1.0f; // audio thread only (-1 = snap to target)
    };

    void timerCallback() override;
    void prepareStreams();
    bool bankReady (int bank, double seconds) const;       // every track has this much from its position
    void setBankUse (int bank, disk::DiskStream::Use use);
    bool starting = false;
    juce::uint32 startAskedMs = 0, restingSinceMs = 0;
    int parkedSwaps = 0;
    void begin();                                         // the actual start of play()
    void renderBank (int bank, juce::AudioBuffer<float>& dest, int n, int64_t pos = -1);
    void mixStem (Stem& stem, const juce::AudioBuffer<float>& src, juce::AudioBuffer<float>& dest, int n, bool anySoloNow);
    void performSwap (int offset); // offset: where in the buffer being rendered
    void renderTransport (float* const* out, int numOut, int numSamples);
    void renderPad (float* const* out, int numOut, int numSamples);
    void seekAllBanks (int64_t samplePosition);
    void applyLeveller();

    static constexpr int maxBlock = 8192;
    static constexpr int crossfadeSamples = 128;
    static constexpr int safetyMarginSamples = 2048; // minimum distance between "armed" and the bar line

    juce::AudioDeviceManager& deviceManager;
    juce::AudioFormatManager formatManager;
    std::vector<std::unique_ptr<Stem>> stems;
    pbc::Song song;
    juce::String status;

    double sampleRate = 48000.0;
    int blockSize = 512;
    bool prepared = false;
    bool levellerOn = true;
    float levellerTarget = -18.0f, levellerCeiling = -1.0f;
    bool songLoaded = false; // only written while the callback is detached

    juce::AudioBuffer<float> stemScratch, mixA, mixB;
    std::vector<float> ltcScratch;

    // transport
    std::atomic<bool> playing { false };
    std::atomic<int64_t> positionSamples { 0 };
    std::atomic<int> activeBank { 0 };

    // jump state: 0 idle, 1 preparing (message thread), 2 armed (audio thread swaps at the boundary)
    std::atomic<int> jumpState { 0 };
    std::atomic<int> jumpSection { -1 };
    std::atomic<int64_t> jumpTargetStart { 0 };
    std::atomic<int64_t> jumpBoundary { 0 };
    juce::uint32 jumpRequestedAtMs = 0;
    std::atomic<int64_t> jumpFixedBoundary { -1 }; // >= 0: jump exactly there (end of a block)
    std::atomic<int> jumpArrIndex { -1 };
    std::atomic<int> arrCursor { 0 };
    std::atomic<int64_t> stopAtSample { -1 };      // end of the last block of an arrangement
    std::atomic<bool> endReached { false };
    std::atomic<int> swapCounter { 0 }, swapFrom { -1 }, swapTo { -1 };
    int seenSwaps = 0;
    std::vector<pbc::PlayBlock> blocks;            // message thread only
    std::vector<char> loopFlags;                   // per block, message thread only

    // Guide at the junctions: when a block is followed by something other than what follows it in the
    // file (arrangement, loop), the last bar of the guide is replaced by the bar of the guide that
    // precedes the target in the file, where the guide announces it.
    struct Announce
    {
        int block = -1;
        int64_t start = 0;              // file samples (inside the block's last bar)
        int length = 0;
        std::vector<std::pair<int, std::shared_ptr<juce::AudioBuffer<float>>>> stems; // stem index, audio
    };
    struct AnnouncePlan { std::vector<Announce> entries; };
    std::atomic<AnnouncePlan*> announcePlan { nullptr };
    std::vector<std::pair<juce::uint32, std::unique_ptr<AnnouncePlan>>> announceGraveyard;
    std::unique_ptr<AnnouncePlan> announceOwned;
    juce::String lastAnnounceKey;
    void rebuildAnnouncements();
    // They are read in the background (an arrangement of 26 parts asks for some 70 places of the guide). What was
    // already read is kept while the song is loaded.
    struct GuideWords
    {
        std::mutex lock;
        std::map<std::pair<int, std::pair<int64_t, int64_t>>, int64_t> speech;                                     // guide, end, look back
        std::map<std::pair<int, std::pair<int64_t, int>>, std::shared_ptr<juce::AudioBuffer<float>>> audio;       // guide, start, length
    };
    std::shared_ptr<GuideWords> guideWords;
    std::unique_ptr<juce::ThreadPool> announcePool;
    std::atomic<int> announceRequest { 0 };
    std::mutex readyPlanLock;
    std::unique_ptr<AnnouncePlan> readyPlan;
    int readyPlanRequest = 0;
    juce::WaitableEvent planDone;
    void installAnnouncements();
    bool planReady (int request);
    int planInstalled = 0;
    void publishPlan (std::unique_ptr<AnnouncePlan> plan);

    struct GuideKitData
    {
        std::vector<pbc::CueFileInfo> info;
        std::vector<std::vector<float>> audio; // mono, at kitRate
        juce::StringArray names;
        double rate = 0.0;
    };
    std::shared_ptr<GuideKitData> guideKit;                  // message thread
    // replaced data (kits, loops) is let go a while later: the audio thread may still be reading it
    std::vector<std::pair<juce::uint32, std::shared_ptr<const void>>> retired;
    void retire (std::shared_ptr<const void> p) { if (p != nullptr) retired.emplace_back (juce::Time::getMillisecondCounter(), std::move (p)); }
    std::atomic<const GuideKitData*> guideKitPtr { nullptr };
    juce::File guideKitDir;
    struct EventSet { int count = 0; pbc::GuideEvent ev[32]; };
    EventSet eventSets[2];
    std::atomic<int> activeEvents { 0 };
    juce::String lastEventKey;
    struct Voice { const float* data = nullptr; int length = 0, pos = 0, delay = 0; };
    Voice voices[4];                                         // audio thread only
    std::vector<float> guideScratch;
    std::atomic<bool> guideMuted { false };
    std::atomic<bool> resetVoices { false };
    std::atomic<bool> genGuideOn { false };
    std::atomic<int> clickSound { 6 }; // pbc::ClickBase
    std::atomic<bool> clickAccentOn { true };
    std::atomic<float> guideGain { 1.0f };
    std::atomic<int> guideChannel { 1 };
    std::atomic<float> guidePeak { 0.0f };
    void updateGuideEvents();

    struct LoopAudio
    {
        std::vector<juce::AudioBuffer<float>> lanes; // stretched to the song tempo, at the device rate
        std::vector<juce::String> info;
        double bpm = 0.0, rate = 0.0;
    };
    std::shared_ptr<LoopAudio> loopAudio;

    // the audio thread's copy of the tempo (the click), swapped without locks
    void publishTempo();
    std::shared_ptr<pbc::TempoMap> audioTempo;
    std::atomic<const pbc::TempoMap*> audioTempoPtr { nullptr }, pendingTempoPtr { nullptr };
    std::atomic<int64_t> pendingRelocate { -1 };
    std::vector<std::shared_ptr<pbc::TempoMap>> oldTempos;
    int64_t positionOverride = -1;

    // transitions (see armStartWith)
    void startFromAudioThread();
    int64_t leaderPositionAtBlockStart (const AudioEngine& leader) const;
    int leaderReaches (const AudioEngine& leader, int64_t sample, int block, bool allowPrevious, int numSamples) const;
    std::atomic<juce::uint64> swapBlockId { ~(juce::uint64) 0 }; // the last jump: in which buffer, and where in it
    std::atomic<int> swapOffset { 0 };
    std::atomic<AudioEngine*> startLeader { nullptr };
    std::atomic<int64_t> startAt { -1 };
    std::atomic<int> startLeaderBlock { -1 };
    std::atomic<bool> startAllowPrev { false };
    std::atomic<int> startsFired { 0 };
    std::atomic<int64_t> forcedStop { -1 };
    std::atomic<bool> ltcMuted { false };
    std::atomic<juce::uint64> lastBlockId { ~(juce::uint64) 0 };
    std::atomic<int64_t> blockStartPos { 0 };
    std::atomic<bool> blockStartPlaying { false };
    std::atomic<double> blockStartMs { 0.0 };
    bool leaderWasPlaying (const AudioEngine& leader) const;
    std::atomic<int> naturalEnds { 0 };
    double loadedRate = 0.0;
    std::atomic<bool> rateChanged { false };

    // loadSong() swaps the song under this lock instead of leaving the device: the audio thread skips the
    // sequence meanwhile (try-lock) but keeps the pad going (a pad that continues into the next song)
    juce::SpinLock songLock;
    bool registered = false;
    std::atomic<const LoopAudio*> loopAudioPtr { nullptr };
    struct LoopMap { int count = 0; struct R { int64_t start, end; uint32_t mask; } r[64]; int64_t bar0 = 0; };
    LoopMap loopMaps[2];
    std::atomic<int> activeLoopMap { 0 };
    juce::String lastLoopMapKey;
    std::atomic<float> loopGain[pbc::maxLoopLanes];
    std::atomic<bool> loopMuteFlags[pbc::maxLoopLanes];
    std::atomic<int> loopMono[pbc::maxLoopLanes], loopPair[pbc::maxLoopLanes];
    std::atomic<float> loopPeak[pbc::maxLoopLanes];
    float loopApplied[pbc::maxLoopLanes] = {};             // audio thread
    void updateLoopMap();
    void applyLoopSettingsFromSong();
    void renderLoops (int64_t pos, int chunk, juce::AudioBuffer<float>& mix, int mixChannels);
    void renderGuideVoice (int64_t pos, int chunk, juce::AudioBuffer<float>& mix, int mixChannels);
    void rebuildBlocks();
    void arrangementTick();
    void startJump (int64_t targetStart, int sectionIndex, int arrIndex, int64_t fixedBoundary);
    int64_t arrangementStart() const;

    // crossfade (audio thread only)
    int oldBank = 0;
    int xfadeRemaining = 0;

    // master bus (stems only) and fade-out
    std::atomic<float> masterGain { 1.0f };
    std::atomic<float> masterPeak { 0.0f };
    std::atomic<bool> anySolo { false };
    float appliedMaster = -1.0f; // audio thread only
    std::atomic<float> fadeTarget { 1.0f };
    std::atomic<float> fadeStep { 1.0f / 192000.0f }; // per sample
    std::atomic<bool> stopWhenFaded { false };
    std::atomic<bool> fadeDone { false };
    std::atomic<float> fadeGain { 1.0f };

    // click
    std::atomic<bool> clickOn { false };
    std::atomic<float> clickAccent { 1.0f }, clickQuarter { 0.7f }, clickEighth { 0.0f }, clickSixteenth { 0.0f };
    std::atomic<int> clickChannel { 0 };
    std::atomic<float> clickPeak { 0.0f };
    std::atomic<float> clickGain { 1.0f };
    std::vector<float> clickScratch;

    // pad
    pbc::PadMixer pad;
    std::shared_ptr<const pbc::PadBuffer> padBuffer;
    juce::File padFile;
    double padBufferRate = 0.0;
    bool padWanted = false;
    std::atomic<int> padPair { 0 };
    std::atomic<float> padPeak { 0.0f };
    std::vector<float> padL, padR;
    // the song's own click (ClickMask)
    std::atomic<bool> clickAuto { true }, songHasClick { false };
    juce::File songBaseFolder;
    std::atomic<const pbc::ClickMask*> clickMaskPtr { nullptr };
    std::atomic<int> clickMaskRequest { 0 };
    std::mutex clickMaskLock;
    std::vector<std::shared_ptr<pbc::ClickMask>> clickMasks; // kept: the audio thread may still read one
    void analyseSongClick();
    // parts where the app's click plays instead of the song's own (endings): device samples in the file
    struct Takeover { std::vector<std::pair<int64_t, int64_t>> ranges; };
    std::atomic<const Takeover*> takeoverPtr { nullptr };
    std::vector<std::shared_ptr<Takeover>> takeovers; // kept: the audio thread may still read one
    void publishTakeover();
    bool appClickAudible() const { return clickOn.load() && clickAuto.load() && ! clickHeld.load(); }
    juce::ThreadPool& backgroundPool();
    // click first
    std::atomic<bool> prerollOn { false }, prerollArm { false };
    std::atomic<int64_t> prerollPos { 0 }, prerollTarget { 0 };
    std::atomic<double> prerollBpm { 120.0 }, prerollMs { 0.0 };
    std::atomic<pbc::TempoMap*> prerollTempoPtr { nullptr };
    void retuneClickFirst(); // tempo or time signature changed while the click runs alone
    std::atomic<bool> clickHeld { false };
    std::vector<std::shared_ptr<pbc::TempoMap>> prerollTempos; // kept: the audio thread may still read one
    void renderPreroll (float* const* out, int numOut, int numSamples);
    void renderClickInto (float* const* out, int numOut, int offset, const pbc::TempoMap& tm, int64_t pos, int n);
    std::atomic<float> padCutoffTarget { 20000.0f };
    float padCutoffNow = 20000.0f;        // audio thread
    float padCutoffApplied = -1.0f;       // audio thread
    juce::IIRFilter padFilterL, padFilterR;
    std::shared_ptr<pbc::PadBuffer> buildPadBuffer (const juce::File& file, double rate, juce::String& error);
    std::unique_ptr<juce::ThreadPool> padPool;
    std::atomic<int> padRequest { 0 }, padDone { 0 };
    std::mutex readyPadLock;
    std::shared_ptr<const pbc::PadBuffer> readyPad;
    juce::File readyPadFile;
    double readyPadRate = 0.0;
    int readyPadRequest = 0;

    // LTC
    pbc::LtcGenerator ltc;
    std::atomic<int> ltcChannel { -1 };
    std::atomic<bool> ltcLocatePending { false };
    std::atomic<int> ltcStart { 0 };                             // of the song: hours, minutes, seconds, frames, one byte each
    std::atomic<pbc::LtcRate> ltcRate { pbc::LtcRate::Fps25 };   // the one asked for; the generator follows at the next buffer
    void ltcFollow (int64_t samplePosition);                     // audio thread: start of the song + position in its files
    void refreshLtcStart();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};
