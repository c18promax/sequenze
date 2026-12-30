#pragma once
#include <array>
#include <map>
#if PBC_FREE_PITCH
 #include "Access.h"
 #include "Shelf.h"
#endif
#include "AudioEngine.h"
#include "MidiClock.h"
#include "Controls.h"
#include "MapMode.h"
#include "GuideAnalyzer.h"
#include "Keys.h"
#include "SongInfo.h"
#include <optional>
#include "RhythmScan.h"
#include "VoiceInput.h"
#include "Library.h"
#include "SetlistPanel.h"
#include "MixerComponent.h"
#include "Peaks.h"
#include "SectionBar.h"
#include "TimelineComponent.h"
#include "Transposer.h"
#include "Ui.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>

struct AppSettings
{
    int ltcChannel = -1;      // -1 = off, otherwise 0-based output
    int ltcRateIndex = 1;     // 0: 24, 1: 25, 2: 29.97 DF, 3: 30
    float clickAccent = 1.0f, clickQuarter = 0.7f, clickEighth = 0.0f, clickSixteenth = 0.0f;
    int clickSubdivision = 0; // 0 = 1/4, 1 = 1/8, 2 = 1/16 ("..." on the click strip)
    int clickSound = 6;       // pbc::ClickSound (6 = Base, the recorded click)
    bool clickAuto = true;    // the app's click only where the song's own click is silent
    int skin = 0;             // ui::Skin
    int zoom = 100;           // per cent, the whole app
    bool boldText = false;
    bool clickAccentOn = true;
    bool timelineHidden = false; // only the arrangement bar (big) and the mixer
    juce::StringArray midiClockOuts; // MIDI outputs that get the clock (identifiers)
    bool midiClockVirtual = false;   // Mac: the virtual port "Sequenze" (MainStage...)
    int midiClockOffsetMs = 0;       // manual correction of the MIDI clock (+ later, - earlier)
    bool localCopies = true;  // the songs of the setlist that live on another disk are kept on this computer too
    int midiClockReceiverBuffer = 128; // the buffer of the app that follows the clock (MainStage)
    double lastBpm = 100.0;
    double lastFirstBar = 0.0;
    bool levellerOn = true;
    float levellerTarget = -18.0f;  // LUFS for click / guide stems
    float levellerCeiling = -1.0f;  // dBTP
    juce::String guideLanguage = "auto"; // whisper language: auto, en, it
    juce::String guideKitFolder;        // spoken cues for the generated guide
    juce::String padFolder;             // pads by key: one sub-folder per key, numbered sounds
    int padDefault = 1;                 // the sound used when a song does not pick one
    int guideChannel = 1;
    int clickChannel = 0, padPair = 0;  // outputs of the app's own strips
    float masterDb = 0.0f;
    bool voiceOn = false;               // commands by voice: nothing is opened while this is off
    juce::String voiceMic, voicePedal;  // the input card, the MIDI pedal ("cc 64", "nota 36")
    int voiceChannel = 0;
    bool voiceSave = false;             // keep every take in a folder (to teach it, to understand mistakes)
    bool monoPerTrack = true;           // every multitrack: one mono output per track (unless chosen by hand)
    juce::String surfaceId, surfaceName; // the one MIDI input that commands the app ("" = none)
    bool pickUp = true;                  // a fader takes over only when it gets where the volume is
    int monoLastOutput = 0;             // up to this output (0 = the card's last): the others stay free, e.g. for MainStage
};

class WelcomePanel;

class MainComponent : public juce::Component,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer,
                      private juce::ChangeListener
{
public:
    void setSkin (int skin);
    std::function<void()> onFullScreen, onLookChanged; // the window: whole screen on / off; another skin or zoom
    std::function<void()> onFillScreen;    // as big as it can be, menu bar and Dock in sight; and back
    std::function<bool()> isScreenFilled;
    bool coveringScreen = false;
    static constexpr int minWidth = 1100, minHeight = 600; // the smallest window
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void setEmptySongBpm (double bpm, bool settle); // empty songs, also while playing
    void showTempoMenu();                           // multitracks: half / double tempo
    bool canAddTracks() const;
    void chooseTracksToAdd();
    void askAddOrNew (const juce::Array<juce::File>& files);
    void askAddTracks (const juce::String& songId, const juce::Array<juce::File>& files);
    void addTracks (const juce::Array<juce::File>& files); // to the song that is open
    void askRemoveTrack (int index);
    void askRenameTrack (int index);
    static juce::File audioStateFile();
    bool keptAwake = false;
    MidiClock midiClock;
    void applyMidiClock() { midiClock.setOutputs (settings.midiClockOuts, settings.midiClockVirtual); }
    void updateMidiClock();

    // ---- keys and MIDI controls given by hand (MapMode.cpp) ----
    enum class MapMode { Off, Key, Midi };
    struct MapTarget { juce::String id, name; juce::Rectangle<int> area; bool fader; };
    MapMode mapMode = MapMode::Off;
    juce::String mapSelected;
    ControlMap controls;
    ControlSurface surface;
    std::unique_ptr<MapPanel> mapPanel;
    std::unique_ptr<MapOverlay> mapOverlay;
    int heldKey = 0;
    void setMapMode (MapMode m);        // the mode that is on already: off
    void refreshMapMode();
    void pickTarget (const juce::String& id);
    void chooseSurface (const juce::String& id, const juce::String& name);
    std::vector<MapTarget> mapTargets();
    juce::String mapName (const juce::String& id);
    bool mapKey (const juce::KeyPress&);
    void mapMidi (const juce::MidiMessage&);
    static bool isFaderTarget (const juce::String& id);
    float faderTarget (const juce::String& id);         // where it is (0-1), -1: not in this song
    void moveTarget (const juce::String& id, float pos);
    void pressTarget (const juce::String& id);
    void drawFrame();                  // with the screen's refresh: one area of the window at a time
    bool tickClock();
    int nextArea = 0, frameCount = 0;
    double lastMeterMs = 0.0;
    std::unique_ptr<juce::VBlankAttachment> vblank;
    void wake();                       // something moves: the timer back to thirty times a second
    void reanalyse();                  // grid and parts again (asks before replacing your own structure)
    int outputsForTracks() const;
    void applyOutputs();               // the loaded song, on the card as it is now
    void spreadOutputs();              // one mono output per track
    void toggleGeneratedGuide();
    // files (or a folder) dropped on the window: a new song
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { setDropping (true); }
    void fileDragExit (const juce::StringArray&) override { setDropping (false); }
    void filesDropped (const juce::StringArray& files, int, int) override;
    void paintOverChildren (juce::Graphics&) override;

    // ---- transitions between the songs of the setlist (AutoLink, Overlap, Crossfade, Cue next...) ----
    // The next song waits loaded on a second engine ("deck"), starts on the exact sample, and once the
    // old song is over it is loaded on the main engine, which takes over on the exact sample too.
    enum class DeckPhase { Idle, Ready, Playing, Handover };
    std::unique_ptr<AudioEngine> nextDeck;
    std::vector<std::pair<juce::uint32, std::unique_ptr<AudioEngine>>> retiringDecks;
    DeckPhase deckPhase = DeckPhase::Idle;
    juce::String deckFromId, deckSongId, deckFailedFor;
    int deckMode = -1, deckStarts = 0, mainStarts = 0, lastNaturalEnds = 0, handoverBlock = -1;
    int64_t deckTrigger = -2, handoverAt = -1;
    Transition currentTransition (juce::String& nextId) const;
    void updateTransitions();
    void retireDeck();
    bool deckAudible() const { return nextDeck != nullptr && nextDeck->isPlaying(); }

    // ---- used by the settings panel and by tests ----------------------------------------------------
    AudioEngine& getEngine() { return engine; }
    AppSettings settings;
    void applyLtcSettings();
    void applyClickLevels();
    void applyTempo (double bpm, double firstBarSeconds); // only while stopped
    // Adds the multitrack to the library and the current setlist, loads it and starts the analysis.
    juce::String loadSongFromFiles (const juce::Array<juce::File>& files, const juce::String& title,
                                    double bpm, double firstBarSeconds, const juce::String& key = {},
                                    std::optional<pbc::TimeSignature> meter = {}, // none: from the click
                                    const juce::String& artist = {}, const juce::String& album = {}, const juce::Image& cover = {});
    void openSidecar (const juce::File& f); // a ".sequenza" file: the work done on a song, from this or another computer
    void loadEmptySong (const juce::String& title, double bpm, std::optional<pbc::TimeSignature> meter = {});
    void applyLeveller();

    // ---- library / setlist ----------------------------------------------------------------------------
    Library& getLibrary() { return library; }
    void loadSongById (const juce::String& id);       // while playing: queued, loads when stopped
    juce::String currentSong() const { return currentSongId; }
    void syncCurrentSong();                            // engine -> library (saves if changed)
    void startAnalysis (const juce::String& songId, bool force = false);
    bool isAnalysing() const { return analyzer != nullptr; }
    void saveAppSettings();

    // ---- general undo / redo of the current song (structure, grid, parts, title, key, mixer) -----
    void undo();
    void redo();

    // ---- key versions --------------------------------------------------------------------------------
    bool selectKeyVersion (int versionIndex);          // -1 = original; only while stopped
    void addKeyVersionFromFiles();                     // files recorded in another key
    void startTranspose (int semitones) { transpose (currentSongId, semitones, false); } // prepared (offline) transposition
   #if PBC_FREE_PITCH
    void prepareMissingKeys();
   #endif
    void transpose (const juce::String& songId, int semitones, bool use); // one at a time: the others wait. use: the song plays in it when it is ready
    void deleteGeneratedVersions();
    bool isTransposing() const { return transposer != nullptr; }
    static juce::File transposeCacheFolder();

private:
    juce::Rectangle<int> bpmArea() const { return ui::board() ? boardBpm : juce::Rectangle<int> (12, 10, 80, 60); }
    juce::Rectangle<int> boardBpm, boardClock, boardHeader, boardFooter, boardSub, boardStatus;
    std::vector<juce::Rectangle<int>> boardCards; // Equilibrio V2: the glass cards, drawn with the background
    void resizedBoard();
    void paintBoardHeader (juce::Graphics&, juce::Rectangle<int> clip);
    juce::String keyNote() const; // " (trasposta +5)"
    static constexpr int gutter = 8; // the same margin left and right of every row
    bool bpmEditable() const { return engine.getSong().isEmpty() && engine.getSong().sections.size() > 0; }
    bool draggingBpm = false;
    double bpmDragStart = 0.0, bpmDragValue = 0.0;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void chooseFiles();
    void askSongDetails (const juce::Array<juce::File>& files);
    void askEmptySong();
    void choosePad();
    bool dropping = false;
    void setDropping (bool on) { if (dropping != on) { dropping = on; repaint(); } }
    std::unique_ptr<WelcomePanel> welcome;   // nothing loaded yet: how to start
    void updateWelcome();
    bool wasWelcome = false;
    juce::uint32 lastBusyMs = 0;
    bool slowTimer = false;
    juce::Rectangle<int> clockArea() const { return ui::board() ? boardClock : juce::Rectangle<int> (104, 10, 158, 60); }
    void paintHeader (juce::Graphics&, juce::Rectangle<int> clip);
    void paintFooter (juce::Graphics&);
    juce::Rectangle<int> infoArea;           // title: a click opens the song's window
    // ---- pads by key ----
    friend class MenuBar;
    friend class MapOverlay;
    friend class MapPanel;
    friend class PadPanel;
    friend class WelcomePanel;
    friend class SettingsView;
    friend class SongView;
public:
    struct PadSound { juce::String label; std::array<juce::File, 12> files; bool operator== (const PadSound& o) const { return label == o.label && files == o.files; } };
    using PadSounds = std::map<int, PadSound>;
    static constexpr int basePadSound = 90; // the pad that comes with the app
private:
    PadSounds padSounds;                  // sound number -> label and one file per key (C = 0)
    void setPadSounds (PadSounds);
    void keepPadSounds (const PadSounds&) const;
    void scanPadFolder();
    void choosePadFolder();
    enum class PadPick { Keep, None, File };
    PadPick resolveSongPad (const pbc::Song& song, juce::File& file, int& pitch) const;
    void applySongPad();
    void setSongPadSound (int sound);     // 0 = default, -1 = none, n = sound n
    void setSongPadKey (int pitch);       // -1 = follow the song's key
    void setSongPadLevel (float db, bool done);
    void setSongPadCutoff (float hz, bool done);
    juce::String padSoundName (int sound) const;
    int defaultPadSound() const;          // the one picked in the settings, or the first there is
    void showPadPanel();
    // ---- files that moved (a disk not connected, a renamed folder) ----
    juce::File resolveSongPath (const std::string& path) const;
    int countMissingFiles (const pbc::Song& song) const;
    void offerRelink (const juce::String& songId, int missing);
    void chooseRelinkFolder();
    void relinkFromFolder (const juce::File& folder);
    static const juce::Array<int>& zoomSteps();
    static bool zoomFits (int percent);   // the smallest window still fits the screen
    void setZoom (int percent);           // the window keeps its size, what is inside grows or shrinks
    void setBoldText (bool on);
    juce::Image glowImage; // Equilibrio's light, drawn once per size
    std::string glowCover; // and per cover (Equilibrio V2)
    std::string backdropCover() const;
    // ---- diagnosis ----
    static juce::File diagnosisFile();
    static void logDiagnosis (const juce::String& line);
    void logAudioHealth();
    juce::String lastDiagSetup;
    int lastXruns = -1;
    bool diagWasSounding = false;
    juce::Component::SafePointer<juce::CallOutBox> padCallout;
    ui::IconButton padMoreButton { ui::IconButton::Icon::TriDown, "" };
    void startPeaks (const pbc::Song& song);
    void showMenu();
    void toggleEdit();
    void togglePlay();
    void afterSongLoaded (const juce::String& message, bool ok, bool emptySong);
    void timerCallback() override;

    juce::Rectangle<int> headerBounds() const { return ui::board() ? boardHeader : juce::Rectangle<int> (0, 0, getWidth(), headerH); }
    juce::Rectangle<int> footerBounds() const { return ui::board() ? boardFooter : juce::Rectangle<int> (0, getHeight() - footerH, getWidth(), footerH); }

    static constexpr int headerH = 80;
    static constexpr int footerH = 30;

    AudioEngine::BlockClock blockClock;     // first callback on the device: numbers the blocks (song transitions)
    juce::AudioDeviceManager deviceManager; // declared first: outlives the engine
    AudioEngine engine { deviceManager };
    Library library;
    SetlistPanel setlistPanel { library };
    SectionBar sectionBar { engine };
    TimelineComponent timeline { engine };
    MixerComponent mixer { engine };
    std::unique_ptr<PeakBuilder> peakBuilder;
    std::unique_ptr<Transposer> transposer;
    juce::String transposeLabel, transientStatus, transposeSongId;
    juce::String currentSongId, queuedSongId;
    std::unique_ptr<GuideAnalyzer> analyzer;
    juce::StringArray analysisQueue;
    std::unique_ptr<GuideAnalyzer::Result> pendingAnalysis; // for the current song, applied when stopped
    std::map<juce::String, std::vector<pbc::Hit>> songHits; // per song, this session: clicks, or the hits of the music
    std::unique_ptr<RhythmScan> rhythmScan;
    std::vector<double> taps; // the ONEs tapped so far (seconds in the song)
    juce::uint32 lastTapMs = 0;
    // voice commands
    std::unique_ptr<VoiceInput> voice;
    std::vector<pbc::VoiceCommand> voiceWords; // what could be said when the pedal went up
    bool voiceKeyDown = false;
    juce::String voiceError;
    juce::uint32 voiceBadgeUntil = 0;
    struct VoiceBadge : public juce::Component // big, in the middle: what was understood
    {
        VoiceBadge() { setInterceptsMouseClicks (false, false); }
        void show (const juce::String& t, juce::Colour c) { if (t != text || c != colour) { text = t; colour = c; repaint(); } setVisible (true); toFront (false); }
        void paint (juce::Graphics&) override;
        juce::String text;
        juce::Colour colour;
    } voiceBadge;
    void applyVoice();                 // the settings: opens or closes everything
    void voiceButton (bool down);
    void updateVoice();
    void onVoice (const VoiceInput::Answer& a);
    static juce::File voiceTakesFolder();
    songinfo::Writer sidecars { library };
    void offerSidecar (const juce::File& f, const juce::Array<juce::File>& files);
    void askNewSong (const juce::Array<juce::File>& files);
    void scanRhythm();
    void giveHitsToTimeline();
    void tapOne();
    void updateTaps();
    void askBpm();
    juce::uint32 lastUndoMs = 0, lastSaveMs = 0;
    int lastHands = 0, lastMissed = 0;
    // undo: snapshots (JSON) of the song; changes made close together (a fader move) are one step
    std::vector<juce::String> undoStack, redoStack;
    juce::String stableJson, liveJson;
    juce::uint32 lastChangeMs = 0;
    bool changing = false;
    void trackUndo();
    void resetUndo();
    void restoreSnapshot (const juce::String& json);

    // transpose button in the header
    void showKeyMenu (const juce::String& songId, juce::Rectangle<int> screenArea); // any song, also from the lists
    void chooseKey (const juce::String& songId, int version);
    void rememberKey (const juce::String& songId, const juce::String& code); // in the setlist on screen
    void cancelTransposing();
    void forgetWanted (const juce::String& songId, int semitones);
    const pbc::Song* songOf (const juce::String& id); // the loaded one is the engine's
    bool cacheUsedElsewhere (const std::string& folder, const juce::String& songId) const;
    // one song, its keys inside
    void askMerge (const juce::String& id, const juce::String& otherId);
    void mergeSongs (const juce::String& keepId, const juce::String& goneId);
    void addAsKey (const juce::String& songId, pbc::Song other);
    juce::String mergeProblem (pbc::MergeProblem p, const pbc::Song& a, const pbc::Song& b) const;
    pbc::Song songFromFiles (const juce::Array<juce::File>& files, const juce::String& title, double bpm, double firstBarSeconds, const juce::String& key,
                             std::optional<pbc::TimeSignature> meter, const juce::String& artist, const juce::String& album, const juce::Image& cover);
    void addNewSong (const pbc::Song& song);
    struct Waiting { juce::String songId; int semitones; bool use; };
    std::vector<Waiting> transposeQueue;
    bool transposeUse = false;
    int transposeSemitones = 0;
    void updateKeyButton();
    int pendingKeyVersion = -2;        // chosen while playing: applied when stopped (-2 = none)
    juce::String lastSavedSettings;

    struct ModelDownload;
    std::unique_ptr<ModelDownload> modelDownload;
    void downloadModel();

    juce::String addToLibrary (const pbc::Song& song); // + current setlist, returns the id
    void onAnalysisDone (GuideAnalyzer::Result r);
    juce::String applyAnalysisToSong (pbc::Song& song, const GuideAnalyzer::Result& r);
    static void buildDefaultSections (pbc::Song& song);
    void loadAppSettings();
    void queueRelative (int direction);
    void chooseGuideKit();
   #if PBC_FREE_PITCH
    // the personal code and the personal space
    static juce::MemoryBlock codeKey();
    permit::Pass pass { Library::appDataFolder().getChildFile ("accesso.json"), codeKey() };
    std::unique_ptr<Shelf> shelf;             // null: no space
    bool codeNeeded() const { return codeKey().getSize() == 32; }
    bool mayPlay();                           // or it says why not
    void askCode (const juce::String& wrong = {}); // wrong: what was not good about the one just put in
    void openShelf();
    void addFromCloud (const juce::File& sidecar);
    void setlistFromCloud (const juce::String& name, const juce::var&);
    void setlistToCloud();
    int guideVoice() const;       // 0: English, 1: Italian, 2: a folder
    void setGuideVoice (int which);
   #endif
    bool lastGuideStrip = false;
    void showClickOptions (juce::Component& target);
    // The files of a song being opened in the background (see loadSongById)
    struct Opening
    {
        juce::String id;
        int version = -1;
        std::vector<std::shared_ptr<disk::AudioFile>> files;
        juce::WaitableEvent done { true };
        bool waited = false;
        juce::uint32 since = juce::Time::getMillisecondCounter();
    };
    std::shared_ptr<Opening> openFiles (const juce::String& id, const pbc::Song&);
    std::shared_ptr<Opening> opening, deckOpening; // the song chosen, the one that follows in a transition
    bool playWhenOpen = false;
    juce::ThreadPool filePool { juce::ThreadPoolOptions{}.withThreadName ("Sequenze files").withNumberOfThreads (2) };
    void updateCopies();
    int songSerial = 0;
    void finishTranspose (bool ok, const juce::String& message, const juce::StringArray& outputs,
                          int serial, int semitones, const juce::File& folder);
    void reloadCurrentSong (const juce::String& message);

    ui::IconButton padButton { ui::IconButton::Icon::None, "Pad" };
    ui::IconButton keyButton { ui::IconButton::Icon::None, "Tono" };
    ui::IconButton clickFirstButton { ui::IconButton::Icon::Metronome };
    ui::IconButton rewindButton { ui::IconButton::Icon::Rewind };
    ui::IconButton playButton { ui::IconButton::Icon::Play };
    ui::IconButton fadeButton { ui::IconButton::Icon::Fade };
    ui::IconButton editButton { ui::IconButton::Icon::None, "Edit" };
    ui::IconButton keyMapButton { ui::IconButton::Icon::None, "Key" }, midiMapButton { ui::IconButton::Icon::None, "MIDI" };
    ui::IconButton timelineButton { ui::IconButton::Icon::TriDown, "Timeline" };
    void setTimelineHidden (bool hidden);
    ui::IconButton menuButton { ui::IconButton::Icon::Menu };
    ui::IconButton followButton { ui::IconButton::Icon::None, "Segui" };
    ui::IconButton zoomOutButton { ui::IconButton::Icon::None, "-" };
    ui::IconButton zoomInButton { ui::IconButton::Icon::None, "+" };
    ui::IconButton fitButton { ui::IconButton::Icon::None, "Adatta" };

    juce::TooltipWindow tooltips { this, 900 }; // what the buttons without a word do, if you wait on them
    juce::String lastHeaderKey, lastClockKey, lastFooterKey;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::File lastFolder;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
