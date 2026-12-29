#include "Peaks.h"
#include "Disk.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace
{
constexpr int bucket = 128; // 2.7 ms at 48 kHz: zoomed in, a click starts where its bar line is
constexpr int cacheVersion = 2; // + 1 when the overview or the loudness are computed differently
}

void PeakData::makeCoarse()
{
    const size_t n = (minimum.size() + coarse - 1) / coarse;
    coarseMin.assign (n, 0.0f);
    coarseMax.assign (n, 0.0f);
    for (size_t i = 0; i < minimum.size(); ++i)
    {
        coarseMin[i / coarse] = std::min (coarseMin[i / coarse], minimum[i]);
        coarseMax[i / coarse] = std::max (coarseMax[i / coarse], maximum[i]);
    }
}

PeakBuilder::PeakBuilder (juce::StringArray filePaths, Callback onDone, juce::File cacheFolder)
    : juce::Thread ("pbc-peaks"), files (std::move (filePaths)), done (std::move (onDone)), cache (std::move (cacheFolder))
{
}

PeakBuilder::~PeakBuilder()
{
    stopThread (3000);
}

juce::File PeakBuilder::cacheFileFor (const juce::File& audio) const
{
    juce::int64 size = 0, stamp = 0;
    if (cache == juce::File() || ! disk::Copies::get().identity (audio, size, stamp))
        return {};
    const juce::String key = audio.getFullPathName() + "|" + juce::String (size) + "|"
                           + juce::String (stamp) + "|" + juce::String (cacheVersion);
    return cache.getChildFile (juce::String::toHexString (key.hashCode64()) + ".onda");
}

bool PeakBuilder::readCache (const juce::File& f, Entry& e)
{
    juce::FileInputStream in (f);
    if (in.failedToOpen() || in.readInt() != 0x31574250) // "PBW1"
        return false;
    auto data = std::make_shared<PeakData>();
    data->samplesPerBucket = in.readInt();
    data->sampleRate = in.readDouble();
    e.loudness.lufs = in.readFloat();
    e.loudness.truePeak = in.readFloat();
    const int count = in.readInt();
    if (data->samplesPerBucket != bucket || data->sampleRate < 1000.0 || count < 0 || in.getNumBytesRemaining() != 2 * (juce::int64) count)
        return false; // cut short: made again
    std::vector<signed char> raw ((size_t) count * 2);
    if (count > 0 && in.read (raw.data(), count * 2) != count * 2)
        return false;
    data->minimum.resize ((size_t) count);
    data->maximum.resize ((size_t) count);
    for (size_t i = 0; i < (size_t) count; ++i)
    {
        data->minimum[i] = (float) raw[i] / 127.0f;
        data->maximum[i] = (float) raw[(size_t) count + i] / 127.0f;
    }
    e.peaks = std::move (data);
    return true;
}

void PeakBuilder::writeCache (const juce::File& f, const Entry& e)
{
    if (f == juce::File() || e.peaks == nullptr || ! f.getParentDirectory().createDirectory())
        return;
    juce::TemporaryFile temp (f); // in place only once it is whole
    {
        juce::FileOutputStream out (temp.getFile());
        if (out.failedToOpen())
            return;
        out.writeInt (0x31574250);
        out.writeInt (e.peaks->samplesPerBucket);
        out.writeDouble (e.peaks->sampleRate);
        out.writeFloat (e.loudness.lufs);
        out.writeFloat (e.loudness.truePeak);
        const size_t n = e.peaks->minimum.size();
        out.writeInt ((int) n);
        std::vector<signed char> raw (n * 2);
        for (size_t i = 0; i < n; ++i)
        {
            raw[i] = (signed char) juce::jlimit (-127, 127, (int) std::floor (e.peaks->minimum[i] * 127.0f));
            raw[n + i] = (signed char) juce::jlimit (-127, 127, (int) std::ceil (e.peaks->maximum[i] * 127.0f));
        }
        out.write (raw.data(), raw.size());
        out.flush();
        if (out.getStatus().failed())
            return;
    }
    temp.overwriteTargetFileWithTemporary();
}

bool PeakBuilder::analyse (const juce::File& file, Entry& e)
{
    e.peaks = std::make_shared<PeakData>();
    e.peaks->samplesPerBucket = bucket;
    auto r = disk::openReader (file, 2 << 20);
    if (r == nullptr || r->lengthInSamples <= 0)
        return true;

    auto& data = *e.peaks;
    data.sampleRate = r->sampleRate;
    const juce::int64 length = r->lengthInSamples;
    const juce::int64 numBuckets = (length + bucket - 1) / bucket;
    data.minimum.assign ((size_t) numBuckets, 0.0f);
    data.maximum.assign ((size_t) numBuckets, 0.0f);
    const bool stereo = r->numChannels > 1;
    pbc::LoudnessMeter meter (r->sampleRate, stereo ? 2 : 1);
    constexpr int block = bucket * 256;
    juce::AudioBuffer<float> tmp (2, block);

    for (juce::int64 pos = 0; pos < length; pos += block)
    {
        disk::giveWay ([this] { return threadShouldExit(); }); // what plays reads first
        if (threadShouldExit())
            return false;
        const int n = (int) juce::jmin ((juce::int64) block, length - pos);
        tmp.clear();
        r->read (&tmp, 0, n, pos, true, stereo);
        meter.process (tmp.getArrayOfReadPointers(), n);
        if (stereo) // fold to mono for the overview
        {
            tmp.addFrom (0, 0, tmp, 1, 0, n);
            tmp.applyGain (0, 0, n, 0.5f);
        }
        const float* s = tmp.getReadPointer (0);
        for (int i = 0; i < n; i += bucket)
        {
            const auto range = juce::FloatVectorOperations::findMinAndMax (s + i, juce::jmin (bucket, n - i));
            const size_t index = (size_t) ((pos + i) / bucket);
            data.minimum[index] = range.getStart();
            data.maximum[index] = range.getEnd();
        }
    }

    float peak = 0.0f;
    for (size_t i = 0; i < data.minimum.size(); ++i)
        peak = juce::jmax (peak, std::abs (data.minimum[i]), std::abs (data.maximum[i]));
    if (peak > 1.0e-6f)
        for (size_t i = 0; i < data.minimum.size(); ++i)
        {
            data.minimum[i] /= peak;
            data.maximum[i] /= peak;
        }
    e.loudness.lufs = (float) meter.integratedLufs();
    e.loudness.truePeak = (float) meter.truePeakDb();
    return true;
}

void PeakBuilder::trimCache() const
{
    static std::atomic<bool> trimmed { false };
    if (cache == juce::File() || trimmed.exchange (true)) // once per run
        return;
    const auto old = juce::Time::getCurrentTime() - juce::RelativeTime::days (180);
    for (const auto& f : cache.findChildFiles (juce::File::findFiles, false, "*.onda;*.battiti"))
        if (f.getLastModificationTime() < old)
            f.deleteFile();
}

void PeakBuilder::run()
{
    StemPeaks result ((size_t) files.size());
    std::vector<StemLoudness> loudness ((size_t) files.size());
    std::vector<int> toDo;
    for (int i = 0; i < files.size(); ++i)
    {
        if (threadShouldExit())
            return;
        const juce::File file (files[i]);
        const auto cached = cacheFileFor (file);
        Entry e;
        if (cached == juce::File() || ! readCache (cached, e))
        {
            toDo.push_back (i);
            continue;
        }
        if (cached.getLastModificationTime() < juce::Time::getCurrentTime() - juce::RelativeTime::days (30))
            cached.setLastModificationTime (juce::Time::getCurrentTime()); // still in use
        e.peaks->makeCoarse();
        loudness[(size_t) i] = e.loudness;
        result[(size_t) i] = e.peaks;
    }
    if (onProgress && ! toDo.empty() && (int) toDo.size() < files.size()) onProgress (result, loudness);
    for (size_t k = 0; k < toDo.size(); ++k)
    {
        const int i = toDo[k];
        const juce::File file (files[i]);
        Entry e;
        if (! analyse (file, e))
            return;
        if (! e.peaks->minimum.empty())
            writeCache (cacheFileFor (file), e);
        e.peaks->makeCoarse();
        loudness[(size_t) i] = e.loudness;
        result[(size_t) i] = e.peaks;
        if (onProgress && k + 1 < toDo.size()) onProgress (result, loudness);
    }
    if (! threadShouldExit() && done)
        done (std::move (result), std::move (loudness));
    trimCache();
}
