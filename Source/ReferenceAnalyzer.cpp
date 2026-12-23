#include "ReferenceAnalyzer.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace
{
    juce::String utf8 (const char* text)
    {
        return juce::String::fromUTF8 (text);
    }

    constexpr int kFftOrder = 13;
    constexpr int kFftSize = 1 << kFftOrder;   // 8192 (~5.4 Hz bins @44.1 kHz)
    constexpr int kHop = kFftSize / 2;
    constexpr int kEnvHop = 512;               // ~86-94 Hz onset envelope
    constexpr int kReadBlock = 8192;
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kMaxAnalysisSeconds = 300.0;
    constexpr float kActiveRms = 0.001f;
    constexpr float kDynamicsFloorRms = 0.003f; // -50 dBFS: skip silent intro/outro/breaks when measuring density

    const char* const kKeyNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    const char* const kScaleNames[] = {
        "Chromatic", "Major", "Natural Minor", "Harmonic Minor", "Dorian", "Phrygian",
        "Lydian", "Mixolydian", "Pentatonic Minor", "Pentatonic Major", "Blues"
    };

    const char* const kScaleShortNames[] = {
        "Chromatic", "Major", "Nat. Minor", "Harm. Minor", "Dorian", "Phrygian",
        "Lydian", "Mixolydian", "Pent. Minor", "Pent. Major", "Blues"
    };

    const char* const kTuneStyleNames[] = { "Natural", "Pop", "R&B", "Trap — Hard", "Soft", "Robot" };

    // Scale templates: intervals from the tonic + degree weights (Krumhansl-style).
    // scaleIndex matches RefTuneAudioProcessor::getScaleNames().
    struct ScaleTemplate
    {
        int scaleIndex;
        int numTones;
        int intervals[7];
        double weights[7];
        double outsideWeight;
    };

    const ScaleTemplate kTemplates[] = {
        { 1, 7, { 0, 2, 4, 5, 7, 9, 11 }, { 6.35, 3.48, 4.38, 4.09, 5.19, 3.66, 2.88 }, 2.10 }, // Major
        { 2, 7, { 0, 2, 3, 5, 7, 8, 10 }, { 6.33, 3.52, 5.38, 3.53, 4.75, 3.98, 3.34 }, 2.10 }, // Natural Minor
        { 3, 7, { 0, 2, 3, 5, 7, 8, 11 }, { 6.33, 3.52, 5.38, 3.53, 4.75, 3.98, 4.50 }, 2.00 }, // Harmonic Minor
        { 4, 7, { 0, 2, 3, 5, 7, 9, 10 }, { 6.10, 3.50, 4.10, 3.90, 5.00, 3.70, 2.90 }, 2.00 }, // Dorian
        { 5, 7, { 0, 1, 3, 5, 7, 8, 10 }, { 6.10, 3.20, 4.10, 3.90, 5.00, 3.70, 2.90 }, 2.00 }, // Phrygian
        { 6, 7, { 0, 2, 4, 6, 7, 9, 11 }, { 6.10, 3.50, 4.20, 3.20, 5.00, 3.70, 2.90 }, 2.00 }, // Lydian
        { 7, 7, { 0, 2, 4, 5, 7, 9, 10 }, { 6.10, 3.50, 4.20, 3.90, 5.00, 3.70, 2.90 }, 2.00 }, // Mixolydian
        { 8, 5, { 0, 3, 5, 7, 10 },       { 6.20, 4.40, 3.90, 5.00, 3.50, 0.0, 0.0 },   1.70 }, // Pentatonic Minor
        { 9, 5, { 0, 2, 4, 7, 9 },        { 6.20, 3.60, 4.30, 5.10, 3.70, 0.0, 0.0 },   1.70 }, // Pentatonic Major
        { 10, 6, { 0, 3, 5, 6, 7, 10 },   { 6.00, 4.40, 4.00, 3.20, 5.00, 3.50, 0.0 },  1.70 }, // Blues
    };

    double correlate (const double* a, const double* b)
    {
        double ma = 0.0, mb = 0.0;
        for (int i = 0; i < 12; ++i) { ma += a[i]; mb += b[i]; }
        ma /= 12.0; mb /= 12.0;

        double num = 0.0, da = 0.0, db = 0.0;
        for (int i = 0; i < 12; ++i)
        {
            const double x = a[i] - ma, y = b[i] - mb;
            num += x * y;
            da += x * x;
            db += y * y;
        }
        if (da <= 1.0e-18 || db <= 1.0e-18)
            return -2.0;
        return num / std::sqrt (da * db);
    }

    double percentileOfSorted (const std::vector<double>& sorted, double p)
    {
        if (sorted.empty())
            return 0.0;
        const double idx = juce::jlimit (0.0, (double) (sorted.size() - 1), p * (double) (sorted.size() - 1));
        return sorted[(size_t) std::llround (idx)];
    }
}

// ---------------------------------------------------------------------------
juce::String ReferenceAnalyzer::getKeyName (int keyIndex)
{
    return juce::String (kKeyNames[juce::jlimit (0, 11, keyIndex)]);
}

juce::String ReferenceAnalyzer::getScaleName (int scaleIndex)
{
    return juce::String (kScaleNames[juce::jlimit (0, 10, scaleIndex)]);
}

juce::String ReferenceAnalyzer::getScaleShortName (int scaleIndex)
{
    return juce::String (kScaleShortNames[juce::jlimit (0, 10, scaleIndex)]);
}

juce::String ReferenceAnalyzer::getTuneStyleName (int presetIndex)
{
    return juce::String::fromUTF8 (kTuneStyleNames[juce::jlimit (0, 5, presetIndex)]);
}

juce::File ReferenceAnalyzer::getProfilesFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("RefTune")
               .getChildFile ("profiles");
}

// ---------------------------------------------------------------------------
juce::String ReferenceProfile::toJsonString() const
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("version", 1);
    obj->setProperty ("sourcePath", sourcePath);
    obj->setProperty ("profilePath", profilePath);
    obj->setProperty ("fileName", fileName);
    obj->setProperty ("keyIndex", keyIndex);
    obj->setProperty ("key", ReferenceAnalyzer::getKeyName (keyIndex));
    obj->setProperty ("scaleIndex", scaleIndex);
    obj->setProperty ("scale", ReferenceAnalyzer::getScaleName (scaleIndex));
    obj->setProperty ("keyConfidence", (double) keyConfidence);
    obj->setProperty ("bpm", (double) bpm);
    obj->setProperty ("brightnessHz", (double) brightnessHz);
    obj->setProperty ("density", (double) density);
    obj->setProperty ("dynamicRangeDb", (double) dynamicRangeDb);
    obj->setProperty ("tuneStyle", tuneStylePreset);
    obj->setProperty ("tuneStyleName", ReferenceAnalyzer::getTuneStyleName (tuneStylePreset));

    juce::Array<juce::var> eqArray;
    for (float v : eq)
        eqArray.add ((double) v);
    obj->setProperty ("eq", eqArray);

    return juce::JSON::toString (juce::var (obj), true);
}

bool ReferenceProfile::saveToFile (const juce::File& file) const
{
    file.getParentDirectory().createDirectory();
    return file.replaceWithText (toJsonString());
}

ReferenceProfile ReferenceProfile::fromJsonString (const juce::String& text)
{
    ReferenceProfile p;
    const auto parsed = juce::JSON::parse (text);
    auto* obj = parsed.getDynamicObject();
    if (obj == nullptr)
    {
        p.error = utf8 ("Некорректный JSON профиля");
        return p;
    }

    p.sourcePath = obj->getProperty ("sourcePath").toString();
    p.profilePath = obj->getProperty ("profilePath").toString();
    p.fileName = obj->getProperty ("fileName").toString();
    p.keyIndex = juce::jlimit (0, 11, (int) (double) obj->getProperty ("keyIndex"));
    p.scaleIndex = juce::jlimit (0, 10, (int) (double) obj->getProperty ("scaleIndex"));
    p.keyConfidence = (float) (double) obj->getProperty ("keyConfidence");
    p.bpm = (float) (double) obj->getProperty ("bpm");
    p.brightnessHz = (float) (double) obj->getProperty ("brightnessHz");
    p.density = (float) (double) obj->getProperty ("density");
    p.dynamicRangeDb = (float) (double) obj->getProperty ("dynamicRangeDb");
    p.tuneStylePreset = juce::jlimit (0, 5, (int) (double) obj->getProperty ("tuneStyle"));

    const auto eqVar = obj->getProperty ("eq");
    if (auto* arr = eqVar.getArray())
    {
        for (int i = 0; i < refbands::kNumBands; ++i)
            p.eq[(size_t) i] = i < arr->size() ? (float) (double) (*arr)[i] : 0.0f;
        p.valid = true;
    }
    else
    {
        p.error = utf8 ("В профиле нет кривой eq");
    }
    return p;
}

ReferenceProfile ReferenceProfile::loadFromFile (const juce::File& file)
{
    if (! file.existsAsFile())
    {
        ReferenceProfile p;
        p.error = utf8 ("Файл профиля не найден");
        return p;
    }

    auto p = fromJsonString (file.loadFileAsString());
    if (p.valid)
        p.profilePath = file.getFullPathName();
    return p;
}

// ---------------------------------------------------------------------------
ReferenceProfile ReferenceAnalyzer::analyzeFile (const juce::File& file,
                                                 const ProgressCallback& onProgress,
                                                 const CancelCallback& isCancelled)
{
    ReferenceProfile result;
    result.sourcePath = file.getFullPathName();
    result.fileName = file.getFileName();

    auto cancelled = [&] { return isCancelled && isCancelled(); };
    auto report = [&] (double frac) { if (onProgress) onProgress ((float) juce::jlimit (0.0, 1.0, frac)); };

    report (0.0);

    if (! file.existsAsFile())
    {
        result.error = utf8 ("Файл не найден");
        return result;
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
    {
        result.error = utf8 ("Формат не поддерживается или файл повреждён");
        return result;
    }

    const double sr = reader->sampleRate > 0.0 ? reader->sampleRate : 44100.0;
    const juce::int64 capSamples = (juce::int64) std::llround (kMaxAnalysisSeconds * sr);
    const juce::int64 totalSamples = reader->lengthInSamples > 0
                                         ? juce::jmin (reader->lengthInSamples, capSamples)
                                         : capSamples;
    const int srcChannels = juce::jmax (1, (int) reader->numChannels);
    const int readChannels = juce::jmin (srcChannels, 2);

    juce::dsp::FFT fft (kFftOrder);
    std::vector<juce::dsp::Complex<float>> fftIn ((size_t) kFftSize), fftOut ((size_t) kFftSize);
    std::vector<float> window ((size_t) kFftSize);
    for (int n = 0; n < kFftSize; ++n)
        window[(size_t) n] = 0.5f - 0.5f * std::cos (2.0f * (float) kPi * (float) n / (float) kFftSize);

    const int numBins = kFftSize / 2 + 1;
    std::vector<int> binToBand ((size_t) numBins, -1);
    std::vector<int> bandBinCount ((size_t) refbands::kNumBands, 0);
    for (int k = 1; k < numBins; ++k)
    {
        const double f = (double) k * sr / (double) kFftSize;
        const int b = refbands::bandForFrequency (f);
        binToBand[(size_t) k] = b;
        if (b >= 0)
            ++bandBinCount[(size_t) b];
    }

    double chroma[12] {};
    std::vector<double> bandPower ((size_t) refbands::kNumBands, 0.0);
    double centroidSum = 0.0, centroidWeight = 0.0;
    std::vector<double> frameDbs, allFrameDbs;
    std::vector<float> env;
    env.reserve ((size_t) (std::min<double> (kMaxAnalysisSeconds, 300.0) * sr / (double) kEnvHop) + 16);
    int activeFrames = 0;

    auto processFrame = [&] (const float* frame)
    {
        double sumSq = 0.0;
        for (int n = 0; n < kFftSize; ++n)
            sumSq += (double) frame[n] * (double) frame[n];
        const float rms = (float) std::sqrt (sumSq / (double) kFftSize);
        const double db = 20.0 * std::log10 (std::max (1.0e-5f, rms));
        allFrameDbs.push_back (db);
        if (rms >= kDynamicsFloorRms)
            frameDbs.push_back (db);
        if (rms < kActiveRms)
            return;

        ++activeFrames;

        for (int n = 0; n < kFftSize; ++n)
            fftIn[(size_t) n] = juce::dsp::Complex<float> (frame[n] * window[(size_t) n], 0.0f);
        fft.perform (fftIn.data(), fftOut.data(), false);

        double rawChroma[12] {};
        double chromaSum = 0.0;
        const double binHz = sr / (double) kFftSize;

        for (int k = 1; k < numBins; ++k)
        {
            const auto c = fftOut[(size_t) k];
            const float magSq = c.real() * c.real() + c.imag() * c.imag();
            if (! std::isfinite (magSq) || magSq <= 0.0f)
                continue;

            const int b = binToBand[(size_t) k];
            if (b >= 0)
                bandPower[(size_t) b] += (double) magSq;

            const double f = (double) k * binHz;
            if (f >= 55.0 && f <= 2000.0)
            {
                const double midi = 69.0 + 12.0 * std::log2 (f / 440.0);
                int pc = (int) std::llround (midi) % 12;
                if (pc < 0) pc += 12;
                rawChroma[pc] += (double) magSq;
                chromaSum += (double) magSq;
            }
            if (f >= 100.0 && f <= 8000.0)
            {
                centroidSum += f * (double) magSq;
                centroidWeight += (double) magSq;
            }
        }

        if (chromaSum > 1.0e-18)
            for (int i = 0; i < 12; ++i)
                chroma[i] += rawChroma[i] / chromaSum;
    };

    juce::AudioBuffer<float> buffer (readChannels, kReadBlock);
    std::vector<float> pending;
    pending.reserve ((size_t) kFftSize + (size_t) kReadBlock * 2);
    std::vector<float> paddedFrame ((size_t) kFftSize, 0.0f);

    double envSum = 0.0;
    int envCount = 0;
    auto pushEnvSample = [&] (float s)
    {
        envSum += (double) s * (double) s;
        if (++envCount == kEnvHop)
        {
            env.push_back ((float) std::sqrt (envSum / (double) kEnvHop));
            envSum = 0.0;
            envCount = 0;
        }
    };

    juce::int64 pos = 0;
    while (pos < totalSamples)
    {
        if (cancelled())
        {
            result.error = utf8 ("Анализ отменён");
            return result;
        }

        const int toRead = (int) juce::jmin<juce::int64> ((juce::int64) kReadBlock, totalSamples - pos);
        if (toRead <= 0 || ! reader->read (&buffer, 0, toRead, pos, true, true))
            break;

        for (int i = 0; i < toRead; ++i)
        {
            float mono = 0.0f;
            for (int ch = 0; ch < readChannels; ++ch)
                mono += buffer.getSample (ch, i);
            mono /= (float) readChannels;
            pending.push_back (mono);
            pushEnvSample (mono);
        }
        pos += toRead;

        while (pending.size() >= (size_t) kFftSize)
        {
            if (cancelled())
            {
                result.error = utf8 ("Анализ отменён");
                return result;
            }
            processFrame (pending.data());
            pending.erase (pending.begin(), pending.begin() + kHop);
        }

        report (0.99 * (double) pos / (double) std::max<juce::int64> (1, totalSamples));

        if (toRead < kReadBlock)
            break;
    }

    if (pending.size() > (size_t) kHop)
    {
        std::copy (pending.begin(), pending.end(), paddedFrame.begin());
        processFrame (paddedFrame.data());
    }
    if (envCount > 0)
        env.push_back ((float) std::sqrt (envSum / (double) envCount));

    if (cancelled())
    {
        result.error = utf8 ("Анализ отменён");
        return result;
    }

    if (activeFrames == 0)
    {
        result.error = utf8 ("В файле не найдено звука");
        return result;
    }

    // ---- key + scale ------------------------------------------------------
    {
        double chromaSum = 0.0;
        for (double v : chroma)
            chromaSum += v;
        if (chromaSum > 1.0e-18)
            for (double& v : chroma)
                v /= chromaSum;

        double bestScore = -2.0, secondScore = -2.0;
        int bestKey = 0, bestScale = 2;

        for (const auto& st : kTemplates)
        {
            for (int root = 0; root < 12; ++root)
            {
                double templ[12];
                for (int i = 0; i < 12; ++i)
                    templ[i] = st.outsideWeight;
                for (int t = 0; t < st.numTones; ++t)
                    templ[(root + st.intervals[t]) % 12] = st.weights[t];

                const double score = correlate (chroma, templ);
                if (score > bestScore)
                {
                    secondScore = bestScore;
                    bestScore = score;
                    bestKey = root;
                    bestScale = st.scaleIndex;
                }
                else if (score > secondScore)
                {
                    secondScore = score;
                }
            }
        }

        result.keyIndex = bestKey;
        result.scaleIndex = bestScale;
        result.keyConfidence = (float) juce::jlimit (0.0, 1.0, (bestScore - secondScore) * 4.0);
    }

    // ---- tempo (onset-envelope autocorrelation) ---------------------------
    {
        const double envRate = sr / (double) kEnvHop;
        const int n = (int) env.size();
        std::vector<double> flux ((size_t) n, 0.0);
        for (int i = 1; i < n; ++i)
            flux[(size_t) i] = std::max (0.0, (double) env[(size_t) i] - (double) env[(size_t) (i - 1)]);

        double meanFlux = 0.0;
        for (double v : flux)
            meanFlux += v;
        meanFlux /= std::max (1, n);
        double fluxEnergy = 0.0;
        for (double& v : flux)
        {
            v -= meanFlux;
            fluxEnergy += v * v;
        }

        const int minLag = std::max (1, (int) std::floor (60.0 * envRate / 220.0));
        const int maxLag = std::min (n / 2, (int) std::ceil (60.0 * envRate / 55.0));

        if (n >= 8 && maxLag > minLag + 2 && fluxEnergy > 1.0e-12)
        {
            std::vector<double> corrs ((size_t) maxLag + 1, -1.0);
            double bestCorr = -1.0;
            int bestLag = 0;

            for (int lag = minLag; lag <= maxLag; ++lag)
            {
                double num = 0.0, e1 = 0.0, e2 = 0.0;
                for (int i = 0; i + lag < n; ++i)
                {
                    const double a = flux[(size_t) i];
                    const double b = flux[(size_t) (i + lag)];
                    num += a * b;
                    e1 += a * a;
                    e2 += b * b;
                }
                const double c = (e1 > 1.0e-15 && e2 > 1.0e-15) ? num / std::sqrt (e1 * e2) : -1.0;
                corrs[(size_t) lag] = c;
                if (c > bestCorr)
                {
                    bestCorr = c;
                    bestLag = lag;
                }
            }

            if (bestLag > 0 && bestCorr > 0.08)
            {
                double lagEst = (double) bestLag;
                if (bestLag > minLag && bestLag < maxLag)
                {
                    const double a = corrs[(size_t) bestLag - 1];
                    const double b = corrs[(size_t) bestLag];
                    const double c = corrs[(size_t) bestLag + 1];
                    const double denom = a - 2.0 * b + c;
                    if (std::abs (denom) > 1.0e-12)
                        lagEst = (double) bestLag + 0.5 * (a - c) / denom;
                }
                lagEst = juce::jlimit ((double) minLag, (double) maxLag, lagEst);
                result.bpm = (float) (60.0 * envRate / lagEst);
            }
        }
    }

    // ---- brightness / density / dynamics ---------------------------------
    result.brightnessHz = centroidWeight > 1.0e-12 ? (float) (centroidSum / centroidWeight) : 0.0f;

    {
        if (frameDbs.size() < 8)
            frameDbs = allFrameDbs; // very quiet track: fall back to all frames
        std::vector<double> dbs = frameDbs;
        std::sort (dbs.begin(), dbs.end());
        if (dbs.size() >= 2)
        {
            const double p10 = percentileOfSorted (dbs, 0.10);
            const double p95 = percentileOfSorted (dbs, 0.95);
            result.dynamicRangeDb = (float) std::max (0.0, p95 - p10);
            result.density = (float) juce::jlimit (0.0, 1.0, 1.0 - (p95 - p10 - 3.0) / 15.0);
        }
        else
        {
            result.dynamicRangeDb = 0.0f;
            result.density = 1.0f;
        }
    }

    // ---- 31-band timbre curve --------------------------------------------
    {
        float raw[refbands::kNumBands] {};
        bool valid[refbands::kNumBands] {};
        for (int b = 0; b < refbands::kNumBands; ++b)
        {
            valid[b] = bandBinCount[(size_t) b] > 0 && bandPower[(size_t) b] > 1.0e-20;
            raw[b] = valid[b] ? 10.0f * std::log10 ((float) bandPower[(size_t) b]) : 0.0f;
        }
        refbands::fillGapsAndNormalise (raw, valid, result.eq.data());
    }

    // ---- tune style suggestion -------------------------------------------
    if (result.bpm >= 120.0f)      result.tuneStylePreset = 3; // Trap — Hard
    else if (result.bpm >= 96.0f)  result.tuneStylePreset = 1; // Pop
    else if (result.bpm >= 72.0f)  result.tuneStylePreset = 2; // R&B
    else if (result.bpm > 0.0f)    result.tuneStylePreset = 4; // Soft
    else                           result.tuneStylePreset = 0; // Natural

    result.valid = true;
    report (1.0);
    return result;
}
