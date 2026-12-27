#include "GuideAnalyzer.h"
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
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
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
    return Library::appDataFolder().getChildFile ("ggml-base-q5_1.bin");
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
    if (click.existsAsFile())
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
    if (! guide.existsAsFile())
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
            r.transcribed = transcribe (model, m16, lang, r.words, error, [this] (float p)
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
                                std::vector<pbc::TimedWord>& words, juce::String& error, std::function<bool (float)> progress)
{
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

    const juce::String langCopy = language.isEmpty() ? juce::String ("auto") : language;
    auto p = whisper_full_default_params (WHISPER_SAMPLING_GREEDY);
    p.n_threads = juce::jlimit (1, 2, juce::SystemStats::getNumCpus() - 2); // leave cores to MainStage
    p.print_progress = false;
    p.print_realtime = false;
    p.print_timestamps = false;
    p.print_special = false;
    p.translate = false;
    p.language = langCopy.toRawUTF8();
    p.no_context = true;
    p.token_timestamps = true;
    p.max_len = 1;           // one word per segment
    p.split_on_word = true;
    p.suppress_blank = true;
    p.initial_prompt = "Count in. Intro. Verse 1. Pre-Chorus. Chorus. Verse 2. Bridge. Instrumental. Tag. Outro. Ending. "
                       "Strofa. Pre-coro. Coro. Ritornello. Ponte. Finale.";

    Abort abort { &progress };
    p.progress_callback = [] (whisper_context*, whisper_state*, int percent, void* user)
    {
        auto* a = static_cast<Abort*> (user);
        if (! (*a->progress) ((float) percent / 100.0f)) a->cancelled = true;
    };
    p.progress_callback_user_data = &abort;
    p.abort_callback = [] (void* user) { return static_cast<Abort*> (user)->cancelled; };
    p.abort_callback_user_data = &abort;

    const int rc = whisper_full (ctx, p, m16.data(), (int) m16.size());
    if (rc != 0 || abort.cancelled)
    {
        whisper_free (ctx);
        error = abort.cancelled ? "analisi annullata" : "trascrizione fallita";
        return false;
    }

    const int n = whisper_full_n_segments (ctx);
    for (int i = 0; i < n; ++i)
    {
        const juce::String text = juce::String::fromUTF8 (whisper_full_get_segment_text (ctx, i)).trim();
        if (text.isEmpty())
            continue;
        pbc::TimedWord w;
        w.text = text.toStdString();
        w.start = (double) whisper_full_get_segment_t0 (ctx, i) / 100.0;
        w.end = (double) whisper_full_get_segment_t1 (ctx, i) / 100.0;
        words.push_back (w);
    }
    whisper_free (ctx);
    return true;
#else
    juce::ignoreUnused (modelFile, m16, language, words, progress);
    error = "riconoscimento vocale non incluso";
    return false;
#endif
}
