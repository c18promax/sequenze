#include "GuideAnalyzer.h"
#include "Disk.h"
#include "Library.h"
#include "Resampler.h"

#if PBC_HAS_WHISPER
 #include <whisper.h>
#endif

namespace
{
// whole file as mono at its own rate
bool readMono (const juce::File& f, std::vector<float>& out, double& rate)
{
    auto r = disk::openReader (f, 2 << 20);
    if (r == nullptr || r->lengthInSamples <= 0)
        return false;
    rate = r->sampleRate;
    const auto len = (size_t) r->lengthInSamples;
    out.assign (len, 0.0f);
    const int block = 65536;
    const int ch = juce::jmin (2, (int) r->numChannels);
    juce::AudioBuffer<float> b (ch, block);
    for (size_t pos = 0; pos < len; pos += (size_t) block)
    {
        const int n = (int) juce::jmin ((size_t) block, len - pos);
        r->read (&b, 0, n, (juce::int64) pos, true, ch > 1);
        for (int i = 0; i < n; ++i)
            out[pos + (size_t) i] = ch > 1 ? 0.5f * (b.getSample (0, i) + b.getSample (1, i)) : b.getSample (0, i);
    }
    return true;
}
} // namespace

GuideAnalyzer::GuideAnalyzer (juce::String songId, juce::File clickFile, juce::File guideFile, juce::File modelFile,
                              juce::String language, Done onDone)
    : juce::Thread ("pbc-analysis"), id (std::move (songId)), click (std::move (clickFile)), guide (std::move (guideFile)),
      model (std::move (modelFile)), lang (std::move (language)), done (std::move (onDone))
{
}

GuideAnalyzer::~GuideAnalyzer() { stopThread (15000); }

bool GuideAnalyzer::speechRecognitionAvailable()
{
#if PBC_HAS_WHISPER
    return true;
#else
    return false;
#endif
}

juce::File GuideAnalyzer::defaultModelFile()
{
    const auto own = Library::appDataFolder().getChildFile ("ggml-base-q5_1.bin");
   #if PBC_FREE_PITCH
    // downloaded by Sequenze already: the same one
    if (const auto theirs = Library::appDataFolder().getSiblingFile ("Sequenze").getChildFile (own.getFileName()); ! own.existsAsFile() && theirs.existsAsFile()) return theirs;
   #endif
    return own;
}

juce::String GuideAnalyzer::modelUrl()
{
    return "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base-q5_1.bin";
}

void GuideAnalyzer::run()
{
    Result r;
    r.songId = id;

    // ---- 1. grid from the click ----
    if (disk::Copies::get().available (click))
    {
        setStage ("Griglia dal click");
        std::vector<float> mono;
        double rate = 48000.0;
        if (readMono (click, mono, rate))
        {
            const auto onsets = pbc::detectClickOnsets (mono.data(), (int64_t) mono.size(), rate);
            for (const auto& o : onsets) r.onsets.push_back (o.time);
            r.grid = meterKnown ? pbc::fitGridInMeter (onsets, meter, bpm, r.tempo) : pbc::fitGrid (onsets);
            if (! meterKnown && r.grid.ok) r.tempo = pbc::tempoMapFromGrid (r.grid);
            r.gridOk = r.grid.ok && r.grid.confidence > 0.6;
            if (! r.gridOk) r.note = "click non riconosciuto";
        }
    }
    else
        r.note = "nessuna traccia click";
    progressValue = 0.1f;
    if (threadShouldExit()) return;

    // ---- 2. structure from the guide ----
    if (! disk::Copies::get().available (guide))
        r.note << (r.note.isEmpty() ? "" : ", ") << "nessuna traccia guida";
    else if (! speechRecognitionAvailable())
        r.note << (r.note.isEmpty() ? "" : ", ") << "riconoscimento vocale non incluso in questa build";
    else if (! model.existsAsFile())
        r.note << (r.note.isEmpty() ? "" : ", ") << "modello per la guida non scaricato (Impostazioni)";
    else
    {
        setStage ("Ascolto la guida");
        std::vector<float> mono;
        double rate = 48000.0;
        if (readMono (guide, mono, rate))
        {
            r.phrases = pbc::findPhrases (mono.data(), (int64_t) mono.size(), rate);
            // 16 kHz for whisper
            pbc::SincResampler rs (rate / 16000.0);
            const int outN = (int) std::floor ((double) mono.size() / rs.ratio());
            std::vector<float> m16 ((size_t) juce::jmax (0, outN));
            const int block = 16000 * 10;
            for (int done16 = 0; done16 < outN && ! threadShouldExit(); done16 += block)
            {
                const int n = juce::jmin (block, outN - done16);
                int64_t a = 0, b = 0;
                rs.sourceRange (done16, n, a, b);
                const int64_t s0 = juce::jmax<int64_t> (0, a), s1 = juce::jmin<int64_t> ((int64_t) mono.size() - 1, b);
                rs.process (mono.data() + s0, s0, s1 - s0 + 1, done16, n, m16.data() + done16);
            }
            mono.clear();
            mono.shrink_to_fit();

            juce::String error;
            r.transcribed = transcribe (model, m16, lang, r.phrases, r.texts, error, [this] (float p)
            {
                progressValue = 0.1f + 0.9f * p;
                return ! threadShouldExit();
            });
            if (! r.transcribed)
                r.note << (r.note.isEmpty() ? "" : ", ") << error;
        }
    }
    progressValue = 1.0f;
    if (! threadShouldExit() && done)
        done (std::move (r));
}

#if PBC_HAS_WHISPER
namespace
{
struct Abort
{
    std::function<bool (float)>* progress;
    bool cancelled = false;
};
} // namespace
#endif

bool GuideAnalyzer::transcribe (const juce::File& modelFile, const std::vector<float>& m16, const juce::String& language,
                                const std::vector<pbc::SpokenPhrase>& phrases, std::vector<std::string>& texts,
                                juce::String& error, std::function<bool (float)> progress)
{
    texts.assign (phrases.size(), {});
#if PBC_HAS_WHISPER
    whisper_log_set ([] (enum ggml_log_level, const char*, void*) {}, nullptr);
    auto cparams = whisper_context_default_params();
    cparams.use_gpu = false;
    whisper_context* ctx = whisper_init_from_file_with_params (modelFile.getFullPathName().toRawUTF8(), cparams);
    if (ctx == nullptr)
    {
        error = "modello non valido";
        return false;
    }

    // Each phrase on its own: over a whole song the long silences make whisper skip cues and drift by bars.
    Abort abort { &progress };
    auto hear = [&] (const pbc::SpokenPhrase& ph, bool italian, std::string& text)
    {
        const auto from = (size_t) juce::jlimit (0.0, (double) m16.size(), (ph.start - 0.12) * 16000.0);
        const auto to = (size_t) juce::jlimit ((double) from, (double) m16.size(), (ph.end + 0.2) * 16000.0);
        std::vector<float> pcm (juce::jmax<size_t> (to - from + 6400, 48000), 0.0f);
        std::copy (m16.begin() + (long) from, m16.begin() + (long) to, pcm.begin() + 3200);
        float peak = 0.0f;
        for (float v : pcm) peak = juce::jmax (peak, std::abs (v));
        if (peak > 0.0f) juce::FloatVectorOperations::multiply (pcm.data(), 0.5f / peak, (int) pcm.size());

        auto p = whisper_full_default_params (WHISPER_SAMPLING_GREEDY);
        p.n_threads = juce::jlimit (1, 2, juce::SystemStats::getNumCpus() - 2); // leave cores to MainStage
        p.print_progress = p.print_realtime = p.print_timestamps = p.print_special = false;
        p.language = italian ? "it" : "en";
        p.no_context = true;
        p.no_timestamps = true;
        p.single_segment = true;
        p.max_tokens = 16;
        p.temperature_inc = 0.0f;
        p.suppress_nst = true;
        p.initial_prompt = italian ? "Intro. Strofa. Pre-coro. Coro, due, tre, quattro. Bridge. Strumentale. Interludio. Tag. Finale. Piano. Tutti."
                                   : "Intro. Verse. Pre-Chorus. Chorus, two, three, four. Bridge. Interlude. Vamp. Refrain. Breakdown. Turnaround. "
                                     "Instrumental. Tag. Outro. Ending. Build. All in. Hold.";
        p.audio_ctx = juce::jmin (1500, (int) (pcm.size() / 320) + 16); // only as much as there is to hear
        p.abort_callback = [] (void* user) { return static_cast<Abort*> (user)->cancelled; };
        p.abort_callback_user_data = &abort;
        if (whisper_full (ctx, p, pcm.data(), (int) pcm.size()) != 0)
            return false;
        text.clear();
        for (int i = 0; i < whisper_full_n_segments (ctx); ++i)
            text += whisper_full_get_segment_text (ctx, i);
        return true;
    };

    // "auto": the language that names more parts in the first cues goes first in the whole song
    const bool either = language != "it" && language != "en";
    bool ok = true, italian = language == "it";
    if (either)
    {
        int named[2] = {};
        std::string text;
        for (size_t i = 0; i < phrases.size() && ok && named[0] + named[1] < 6; ++i)
            for (int l = 0; l < 2 && ok; ++l)
            {
                int counts = 0;
                ok = hear (phrases[i], l == 1, text);
                if (pbc::partFromPhrase (text, counts) >= 0) ++named[l];
                if (! progress (0.0f)) { abort.cancelled = true; ok = false; }
            }
        italian = named[1] > named[0];
    }
    for (size_t i = 0; i < phrases.size() && ok; ++i)
    {
        ok = hear (phrases[i], italian, texts[i]);
        std::string other;
        int counts = 0;
        if (ok && either && pbc::partFromPhrase (texts[i], counts) < 0) // no part in it: perhaps in the other language
        {
            ok = hear (phrases[i], ! italian, other);
            if (pbc::partFromPhrase (other, counts) >= 0) texts[i] = other;
        }
        if (! progress ((float) (i + 1) / (float) phrases.size())) { abort.cancelled = true; ok = false; }
    }
    whisper_free (ctx);
    if (! ok)
        error = abort.cancelled ? "analisi annullata" : "trascrizione fallita";
    return ok;
#else
    juce::ignoreUnused (modelFile, m16, language, progress);
    error = "riconoscimento vocale non incluso";
    return false;
#endif
}
