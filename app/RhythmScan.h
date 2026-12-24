#pragma once
#include "GridDetect.h"
#include "Parts.h"
#include "Song.h"
#include "TapGrid.h"
#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>

// Reads the song's files in the background and finds its hits: what the grid snaps to in Edit, and what
// makes the tapped grid precise. The click track alone if there is one, else all the music.
class RhythmScan : public juce::Thread
{
public:
    using Done = std::function<void (juce::String songId, std::vector<pbc::Hit>)>;

    RhythmScan (juce::String songId, const pbc::Song& song, Done d)
        : juce::Thread ("pbc-rhythm"), id (std::move (songId)), done (std::move (d))
    {
        for (const auto& t : song.tracks)
        {
            const juce::File f (juce::File::isAbsolutePath (juce::String (t.file)) ? juce::File (juce::String (t.file)) : juce::File());
            const auto role = (pbc::TrackRole) t.role;
            if (! t.active || ! f.existsAsFile() || role == pbc::TrackRole::Guide) continue;
            if (role == pbc::TrackRole::Click) { if (click == juce::File()) click = f; continue; }
            music.push_back ({ f, role == pbc::TrackRole::Drums ? 1.0f : 0.35f });
        }
    }
    ~RhythmScan() override { stopThread (8000); }
    const juce::String& songId() const { return id; }

    void run() override
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::vector<pbc::Hit> hits;
        if (click != juce::File())
        {
            std::vector<float> all;
            double rate = 48000.0;
            read (fm, click, rate, [&all] (const float* x, int n) { all.insert (all.end(), x, x + n); });
            for (const auto& o : pbc::detectClickOnsets (all.data(), (int64_t) all.size(), rate))
                hits.push_back ({ o.time, 1.0f });
        }
        if (hits.size() < 8)
        {
            pbc::HitFinder finder;
            for (const auto& [f, weight] : music)
            {
                std::unique_ptr<pbc::HitFinder::Track> t;
                double rate = 48000.0;
                read (fm, f, rate, [&] (const float* x, int n)
                {
                    if (t == nullptr) t = std::make_unique<pbc::HitFinder::Track> (rate);
                    t->process (x, n);
                });
                if (threadShouldExit()) return;
                if (t != nullptr) finder.add (*t, weight);
            }
            hits = finder.hits();
        }
        if (! threadShouldExit() && done)
            done (id, std::move (hits));
    }

private:
    template <typename Fn>
    void read (juce::AudioFormatManager& fm, const juce::File& f, double& rate, Fn&& use)
    {
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
        if (r == nullptr || r->lengthInSamples <= 0 || r->sampleRate < 1000.0) return;
        rate = r->sampleRate;
        const int block = 32768, ch = juce::jmin (2, (int) r->numChannels);
        juce::AudioBuffer<float> b (ch, block);
        for (juce::int64 pos = 0; pos < r->lengthInSamples && ! threadShouldExit(); pos += block)
        {
            const int n = (int) juce::jmin ((juce::int64) block, r->lengthInSamples - pos);
            r->read (&b, 0, n, pos, true, ch > 1);
            if (ch > 1) { b.addFrom (0, 0, b, 1, 0, n); b.applyGain (0, 0, n, 0.5f); }
            use (b.getReadPointer (0), n);
        }
    }

    juce::String id;
    Done done;
    juce::File click;
    std::vector<std::pair<juce::File, float>> music;
};
