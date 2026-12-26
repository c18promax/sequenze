#include "VoiceRecognizer.h"
#include <algorithm>
#include <cmath>
#if PBC_HAS_WHISPER
 #include <whisper.h>
#endif

#if PBC_HAS_WHISPER
struct VoiceRecognizer::Impl
{
    whisper_context* ctx = nullptr;
    ~Impl() { if (ctx != nullptr) whisper_free (ctx); }

    // log-probabilities of the next token after `tokens`, the first `known` of which are in the cache already
    bool next (const std::vector<whisper_token>& tokens, int known, int threads, std::vector<float>& logp)
    {
        if (whisper_decode (ctx, tokens.data() + known, (int) tokens.size() - known, known, threads) != 0)
            return false;
        const int n = whisper_n_vocab (ctx);
        const float* l = whisper_get_logits (ctx) + (size_t) n * (tokens.size() - (size_t) known - 1); // a row per token given: the last
        const float top = *std::max_element (l, l + n);
        double sum = 0.0;
        for (int i = 0; i < n; ++i) sum += std::exp ((double) (l[i] - top));
        const auto norm = (float) (top + std::log (sum));
        logp.resize ((size_t) n);
        for (int i = 0; i < n; ++i) logp[(size_t) i] = l[i] - norm;
        return true;
    }

    std::vector<whisper_token> tokens (const std::string& text)
    {
        std::vector<whisper_token> t (64);
        const int n = whisper_tokenize (ctx, text.c_str(), t.data(), (int) t.size());
        t.resize ((size_t) std::max (0, n));
        return t;
    }
};

VoiceRecognizer::VoiceRecognizer() = default;
VoiceRecognizer::~VoiceRecognizer() = default;
bool VoiceRecognizer::loaded() const { return impl != nullptr; }

bool VoiceRecognizer::load (const std::string& modelFile)
{
    whisper_log_set ([] (enum ggml_log_level, const char*, void*) {}, nullptr);
    auto p = whisper_context_default_params();
    p.use_gpu = false;
    auto i = std::make_unique<Impl>();
    i->ctx = whisper_init_from_file_with_params (modelFile.c_str(), p);
    if (i->ctx == nullptr || ! whisper_is_multilingual (i->ctx))
        return false;
    impl = std::move (i);
    return true;
}

VoiceRecognizer::Answer VoiceRecognizer::recognise (const std::vector<float>& audio, const std::vector<pbc::VoiceCommand>& vocabulary, int threads)
{
    Answer a;
    if (impl == nullptr || audio.size() < 3200 || vocabulary.empty())
        return a;
    auto* ctx = impl->ctx;

    // The encoder works on 30 s; a command lasts two: only that part (whisper_full is the only way to say so).
    std::vector<float> pcm (std::max<size_t> (audio.size() + 3200, 48000), 0.0f);
    std::copy (audio.begin(), audio.end(), pcm.begin() + 1600);
    auto p = whisper_full_default_params (WHISPER_SAMPLING_GREEDY);
    p.n_threads = threads;
    p.language = "it";
    p.no_context = true;
    p.no_timestamps = true;
    p.single_segment = true;
    p.max_tokens = 1; // its text is not used
    p.temperature_inc = 0.0f;
    p.print_progress = p.print_realtime = p.print_timestamps = p.print_special = false;
    p.audio_ctx = std::min (1500, (int) (pcm.size() / 320) + 16);
    if (whisper_full (ctx, p, pcm.data(), (int) pcm.size()) != 0)
        return a;

    const whisper_token eot = whisper_token_eot (ctx);
    const std::vector<whisper_token> start { whisper_token_sot (ctx), whisper_token_lang (ctx, whisper_lang_id ("it")),
                                             whisper_token_transcribe (ctx), whisper_token_not (ctx) };
    std::vector<float> first, lp;
    if (! impl->next (start, 0, threads, first))
        return a;

    // the phrases in alphabetical order of their tokens: common beginnings ("vai al ...") are computed once
    struct Phrase { std::vector<whisper_token> t; int command; };
    std::vector<Phrase> phrases;
    for (int c = 0; c < (int) vocabulary.size(); ++c)
        for (const auto& text : vocabulary[(size_t) c].phrases)
        {
            auto capital = text;
            if (! capital.empty()) capital[0] = (char) std::toupper ((unsigned char) capital[0]);
            for (const auto& form : { text, capital })
                if (auto t = impl->tokens (" " + form); ! t.empty())
                    phrases.push_back ({ std::move (t), c });
        }
    std::sort (phrases.begin(), phrases.end(), [] (const Phrase& x, const Phrase& y) { return x.t < y.t; });

    std::vector<double> scores (vocabulary.size(), -1.0e6);
    std::vector<whisper_token> path = start;           // what the cache holds
    std::vector<std::vector<float>> after { first };   // after[i] = what may follow the first i tokens of the phrase
    const size_t s = start.size();
    for (const auto& ph : phrases)
    {
        size_t same = 0;
        while (same < ph.t.size() && s + same < path.size() && path[s + same] == ph.t[same]) ++same;
        path.resize (s + same);
        after.resize (same + 1);
        double sum = 0.0;
        for (size_t i = 0; i < same; ++i) sum += after[i][(size_t) ph.t[i]];
        bool ok = true;
        for (size_t i = same; i < ph.t.size() && ok; ++i)
        {
            sum += after[i][(size_t) ph.t[i]];
            path.push_back (ph.t[i]);
            ok = impl->next (path, (int) path.size() - 1, threads, lp);
            after.push_back (lp);
        }
        if (! ok) return {};
        sum += after[ph.t.size()][(size_t) eot];
        auto& best = scores[(size_t) ph.command];
        best = std::max (best, sum);
    }

    // the free transcription, the yardstick
    double anything = 0.0;
    path = start;
    lp = first;
    for (int i = 0; i < 12; ++i)
    {
        const auto t = (whisper_token) (std::max_element (lp.begin(), lp.begin() + eot + 1) - lp.begin());
        anything += lp[(size_t) t];
        if (t == eot) break;
        a.heard += whisper_token_to_str (ctx, t);
        path.push_back (t);
        if (! impl->next (path, (int) path.size() - 1, threads, lp)) return {};
    }

    a.nearest = (int) (std::max_element (scores.begin(), scores.end()) - scores.begin());
    a.below = anything - scores[(size_t) a.nearest];
    double second = -1.0e6;
    for (int i = 0; i < (int) scores.size(); ++i)
        if (i != a.nearest) second = std::max (second, scores[(size_t) i]);
    a.margin = scores[(size_t) a.nearest] - second;
    a.command = pbc::chooseVoiceCommand (scores, anything);
    return a;
}

std::string VoiceRecognizer::transcribe (const std::vector<float>& audio, const std::string& hint, int threads)
{
    if (impl == nullptr || audio.size() < 3200)
        return {};
    auto* ctx = impl->ctx;
    std::vector<float> pcm (std::max<size_t> (audio.size() + 3200, 48000), 0.0f);
    std::copy (audio.begin(), audio.end(), pcm.begin() + 1600);
    auto p = whisper_full_default_params (WHISPER_SAMPLING_GREEDY);
    p.n_threads = threads;
    p.language = "it";
    p.no_context = true;
    p.no_timestamps = true;
    p.single_segment = true;
    p.max_tokens = 10 + (int) (audio.size() / 16000 * 8); // nobody speaks faster
    p.temperature_inc = 0.0f;
    p.suppress_nst = true;
    p.initial_prompt = hint.c_str();
    p.print_progress = p.print_realtime = p.print_timestamps = p.print_special = false;
    p.audio_ctx = std::min (1500, (int) (pcm.size() / 320) + 16);
    if (whisper_full (ctx, p, pcm.data(), (int) pcm.size()) != 0)
        return {};
    std::string text;
    for (int i = 0; i < whisper_full_n_segments (ctx); ++i) text += whisper_full_get_segment_text (ctx, i);
    return text;
}

#else
struct VoiceRecognizer::Impl {};
VoiceRecognizer::VoiceRecognizer() = default;
VoiceRecognizer::~VoiceRecognizer() = default;
bool VoiceRecognizer::loaded() const { return false; }
bool VoiceRecognizer::load (const std::string&) { return false; }
VoiceRecognizer::Answer VoiceRecognizer::recognise (const std::vector<float>&, const std::vector<pbc::VoiceCommand>&, int) { return {}; }
std::string VoiceRecognizer::transcribe (const std::vector<float>&, const std::string&, int) { return {}; }
#endif

pbc::VoiceIntent listenForCommand (VoiceRecognizer& r, const std::vector<float>& x, const std::string& name, int threads, std::string& heard)
{
    heard = r.transcribe (x, "Ok " + name + ". " + name + ", " + name + ".", threads);
    auto i = pbc::parseVoiceIntent (heard, name);
    if (! i.named || i.understood || i.words < 2) // the name alone: also what it hears in pure noise
        return i;
    const auto second = r.transcribe (x, "Ok " + name + ", andiamo al coro. " + name + ", torniamo alla strofa. Al bridge, al pre coro, all'intro, allo strumentale.", threads);
    if (const auto j = pbc::parseVoiceIntent (second, name); j.understood)
    {
        heard = second;
        return j;
    }
    return i;
}
