#include "AutoTuneEngine.h"

#include <cmath>

namespace
{
    constexpr double kMinF0 = 60.0;
    constexpr double kMaxF0 = 1000.0;
    constexpr double kMinCorrSemis = -7.0;
    constexpr double kMaxCorrSemis = 7.0;
    constexpr float kVoiceThreshold = 0.15f;
    constexpr float kUnvoicedThreshold = 0.35f;
    constexpr double kRmsGate = 0.0012;

    // 12-bit masks of scale degrees (bit 0 = root) in the same order as getScaleNames().
    constexpr int kScaleMasks[] = {
        0xFFF, // Chromatic
        0xAB5, // Major            {0,2,4,5,7,9,11}
        0x5AD, // Natural Minor    {0,2,3,5,7,8,10}
        0x9AD, // Harmonic Minor   {0,2,3,5,7,8,11}
        0x6AD, // Dorian           {0,2,3,5,7,9,10}
        0x5AB, // Phrygian         {0,1,3,5,7,8,10}
        0xAD5, // Lydian           {0,2,4,6,7,9,11}
        0x6B5, // Mixolydian       {0,2,4,5,7,9,10}
        0x4A9, // Pentatonic Minor {0,3,5,7,10}
        0x295, // Pentatonic Major {0,2,4,7,9}
        0x4E9, // Blues            {0,3,5,6,7,10}
    };

    int nextPowerOfTwo (int v)
    {
        int p = 1;
        while (p < v)
            p <<= 1;
        return p;
    }
}

// ---------------------------------------------------------------------------
AutoTuneEngine::AutoTuneEngine()
{
    prepare (48000.0, 2);
}

void AutoTuneEngine::prepare (double newSampleRate, int /*numChannels*/)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;

    hopSec = 0.005;
    hop = juce::jmax (32, (int) std::lround (sampleRate * hopSec));
    tauMin = juce::jmax (2, (int) std::floor (sampleRate / kMaxF0));
    tauMax = (int) std::ceil (sampleRate / kMinF0);
    frameSize = juce::jmax (2048, nextPowerOfTwo (2 * tauMax + 64));
    fftSize = 2 * frameSize;
    fftOrder = 0;
    while ((1 << fftOrder) < fftSize)
        ++fftOrder;

    defaultPeriod = juce::jmax (16, (int) std::lround (sampleRate / 200.0));

    // Look-ahead: detection needs frameSize/2, scheduling is limited by the latest
    // detection centre, and a grain may extend up to 0.5 * tauMax past the horizon.
    latency = frameSize / 2 + hop + tauMax / 2 + 256;

    ringSize = nextPowerOfTwo ((int) std::ceil (sampleRate * 2.0) + 1);
    ringMask = ringSize - 1;

    historySize = 1024;
    historyMask = historySize - 1;

    fft = std::make_unique<juce::dsp::FFT> (fftOrder);
    fftA.assign ((size_t) fftSize, juce::dsp::Complex<float> (0.0f, 0.0f));
    fftB.assign ((size_t) fftSize, juce::dsp::Complex<float> (0.0f, 0.0f));
    fftC.assign ((size_t) fftSize, juce::dsp::Complex<float> (0.0f, 0.0f));
    frameBuf.assign ((size_t) frameSize, 0.0f);
    prefixEnergy.assign ((size_t) frameSize + 1, 0.0f);
    diff.assign ((size_t) tauMax + 2, 0.0f);
    diffNorm.assign ((size_t) tauMax + 2, 0.0f);

    for (int ch = 0; ch < 2; ++ch)
    {
        inRing[ch].assign ((size_t) ringSize, 0.0f);
        outAcc[ch].assign ((size_t) ringSize, 0.0f);
    }
    inMono.assign ((size_t) ringSize, 0.0f);
    outWeight.assign ((size_t) ringSize, 0.0f);
    history.assign ((size_t) historySize, {});

    reset();
}

void AutoTuneEngine::reset()
{
    for (int ch = 0; ch < 2; ++ch)
    {
        std::fill (inRing[ch].begin(), inRing[ch].end(), 0.0f);
        std::fill (outAcc[ch].begin(), outAcc[ch].end(), 0.0f);
    }
    std::fill (inMono.begin(), inMono.end(), 0.0f);
    std::fill (outWeight.begin(), outWeight.end(), 0.0f);
    std::fill (history.begin(), history.end(), HistorySlot {});

    inPos = 0;
    nextDetectEnd = frameSize;
    detectionIndex = 0;
    lastDetectionIndex = -1;
    lastDetectedCenter = -1;
    periodHistCount = 0;
    nextSynthPos = 0.0;
    phaseOffset = 0.0;
    corrSmooth = 0.0;
    displayPitchHz.store (0.0f, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
int AutoTuneEngine::snapMidiToScale (double midi, int keyIndex, int scaleIndex)
{
    const int mask = kScaleMasks[juce::jlimit (0, (int) (sizeof (kScaleMasks) / sizeof (kScaleMasks[0])) - 1, scaleIndex)];
    const int key = ((keyIndex % 12) + 12) % 12;
    const int base = (int) std::llround (midi);

    double bestDist = 1.0e9;
    int bestNote = base;

    for (int n = base - 14; n <= base + 14; ++n)
    {
        const int pc = ((n % 12) + 12) % 12;
        const int rel = ((pc - key) % 12 + 12) % 12;
        if ((mask & (1 << rel)) == 0)
            continue;

        const double d = std::abs ((double) n - midi);
        if (d < bestDist - 1.0e-9)
        {
            bestDist = d;
            bestNote = n;
        }
    }
    return bestNote;
}

// ---------------------------------------------------------------------------
void AutoTuneEngine::process (float* const* channels, int numChannels, int numSamples,
                              float retune01, float correction01, int keyIndex, int scaleIndex)
{
    if (numChannels < 1 || numSamples <= 0 || channels == nullptr)
        return;

    numChannels = juce::jmin (numChannels, 2);
    curRetune = retune01;
    curCorrection = correction01;
    curKey = keyIndex;
    curScale = scaleIndex;

    // 1) Append the incoming block to the input rings.
    for (int i = 0; i < numSamples; ++i)
    {
        const long long idx = inPos + i;
        const int slot = (int) (idx & (long long) ringMask);

        for (int ch = 0; ch < numChannels; ++ch)
            inRing[ch][(size_t) slot] = channels[ch][i];

        if (numChannels >= 2)
            inMono[(size_t) slot] = 0.5f * (channels[0][i] + channels[1][i]);
        else
            inMono[(size_t) slot] = channels[0][i];
    }
    inPos += numSamples;

    // 2) Pitch detection + correction smoothing on every hop.
    runDetections();

    // 3) Schedule pitch-synchronous grains for the freshly detected region.
    scheduleGrains (numChannels);

    // 4) Emit the delayed output block.
    renderOutput (channels, numChannels, numSamples);
}

void AutoTuneEngine::runDetections()
{
    while (nextDetectEnd <= inPos)
    {
        const long long center = nextDetectEnd - (long long) (frameSize / 2);

        float period = 0.0f;
        const bool voiced = detectPitch (period);
        double desired = 0.0;

        if (voiced && period > 0.0f)
        {
            // Median-of-3 across consecutive voiced frames suppresses single-frame outliers.
            if (periodHistCount < 3)
                periodHist[periodHistCount++] = period;
            else
            {
                periodHist[0] = periodHist[1];
                periodHist[1] = periodHist[2];
                periodHist[2] = period;
            }

            if (periodHistCount == 3)
            {
                const float a = periodHist[0], b = periodHist[1], c = periodHist[2];
                period = a < b ? (b < c ? b : (a < c ? c : a))
                               : (a < c ? a : (b < c ? c : b));
            }

            const double f0 = sampleRate / (double) period;
            const double midi = 69.0 + 12.0 * std::log2 (f0 / 440.0);
            const int target = snapMidiToScale (midi, curKey, curScale);
            const double corr = juce::jlimit (0.0, 1.0, (double) curCorrection / 100.0);
            desired = juce::jlimit (kMinCorrSemis, kMaxCorrSemis, ((double) target - midi) * corr);
            displayPitchHz.store ((float) f0, std::memory_order_relaxed);
        }
        else
        {
            periodHistCount = 0;
            displayPitchHz.store (0.0f, std::memory_order_relaxed);
        }

        const double r = juce::jlimit (0.0, 100.0, (double) curRetune);
        const double retuneMs = 2.0 + (r / 100.0) * (r / 100.0) * 300.0;
        const double tau = juce::jmax (0.0005, retuneMs / 1000.0);
        const double alpha = 1.0 - std::exp (-(double) hop / sampleRate / tau);
        corrSmooth += (desired - corrSmooth) * alpha;
        corrSmooth = juce::jlimit (kMinCorrSemis, kMaxCorrSemis, corrSmooth);

        HistorySlot slot;
        slot.center = center;
        slot.period = voiced ? period : 0.0f;
        slot.corrSemi = (float) corrSmooth;
        slot.voiced = voiced;

        history[(size_t) (detectionIndex & (long long) historyMask)] = slot;
        lastDetectionIndex = detectionIndex;
        lastDetectedCenter = center;

        ++detectionIndex;
        nextDetectEnd += hop;
    }
}

bool AutoTuneEngine::detectPitch (float& outPeriodSamples)
{
    outPeriodSamples = 0.0f;

    const long long start = nextDetectEnd - (long long) frameSize;
    const float* frame = frameBuf.data();

    double energy = 0.0;
    prefixEnergy[0] = 0.0f;
    for (int j = 0; j < frameSize; ++j)
    {
        const float x = readMono (start + j);
        frameBuf[(size_t) j] = x;
        energy += (double) x * (double) x;
        prefixEnergy[(size_t) j + 1] = (float) energy;
    }

    const double rms = std::sqrt (energy / (double) frameSize);
    if (rms < kRmsGate)
        return false;

    // Real autocorrelation via one zero-padded complex FFT of size 2 * frameSize.
    for (int k = 0; k < fftSize; ++k)
    {
        const float v = (k < frameSize) ? frame[k] : 0.0f;
        fftA[(size_t) k] = juce::dsp::Complex<float> (v, 0.0f);
    }

    fft->perform (fftA.data(), fftB.data(), false); // forward

    for (int k = 0; k < fftSize; ++k)
    {
        const auto c = fftB[(size_t) k];
        fftC[(size_t) k] = juce::dsp::Complex<float> (c.real() * c.real() + c.imag() * c.imag(), 0.0f);
    }

    fft->perform (fftC.data(), fftB.data(), true); // inverse: r[tau] = fftB[tau].real()

    const float e0total = prefixEnergy[(size_t) frameSize];
    for (int tau = 1; tau <= tauMax; ++tau)
    {
        const float ea = prefixEnergy[(size_t) (frameSize - tau)];
        const float eb = e0total - prefixEnergy[(size_t) tau];
        double d = (double) ea + (double) eb - 2.0 * (double) fftB[(size_t) tau].real();
        if (d < 0.0) d = 0.0;
        diff[(size_t) tau] = (float) d;
    }

    // Cumulative mean normalised difference function.
    diffNorm[0] = 1.0f;
    double running = 0.0;
    for (int tau = 1; tau <= tauMax; ++tau)
    {
        running += (double) diff[(size_t) tau];
        diffNorm[(size_t) tau] = running > 1.0e-12 ? (float) ((double) diff[(size_t) tau] * (double) tau / running) : 1.0f;
    }

    int tauBest = -1;
    for (int tau = juce::jmax (2, tauMin); tau <= tauMax; ++tau)
    {
        if (diffNorm[(size_t) tau] < kVoiceThreshold)
        {
            while (tau + 1 <= tauMax && diffNorm[(size_t) tau + 1] < diffNorm[(size_t) tau])
                ++tau;
            tauBest = tau;
            break;
        }
    }

    if (tauBest < 0)
    {
        float bestVal = 1.0e9f;
        for (int tau = juce::jmax (2, tauMin); tau <= tauMax; ++tau)
        {
            if (diffNorm[(size_t) tau] < bestVal)
            {
                bestVal = diffNorm[(size_t) tau];
                tauBest = tau;
            }
        }
        if (tauBest < 0 || bestVal > kUnvoicedThreshold)
            return false;
    }

    // Parabolic interpolation for sub-sample period accuracy.
    double tauEst = (double) tauBest;
    if (tauBest > 1 && tauBest < tauMax)
    {
        const double s0 = diff[(size_t) tauBest - 1];
        const double s1 = diff[(size_t) tauBest];
        const double s2 = diff[(size_t) tauBest + 1];
        const double denom = s0 - 2.0 * s1 + s2;
        if (std::abs (denom) > 1.0e-12)
        {
            double delta = 0.5 * (s0 - s2) / denom;
            delta = juce::jlimit (-1.0, 1.0, delta);
            tauEst = (double) tauBest + delta;
        }
    }

    tauEst = juce::jlimit ((double) tauMin, (double) tauMax, tauEst);
    if (tauEst < 1.0)
        return false;

    outPeriodSamples = (float) tauEst;
    return true;
}

AutoTuneEngine::HistorySlot AutoTuneEngine::queryHistory (double time) const
{
    HistorySlot empty;
    if (lastDetectionIndex < 0)
        return empty;

    const double centerOrigin = (double) (frameSize / 2);
    long long m = (long long) std::llround ((time - centerOrigin) / (double) hop);
    if (m < 0)
        return empty;
    if (m > lastDetectionIndex)
        m = lastDetectionIndex;

    for (int attempt = 0; attempt < 4 && m >= 0; ++attempt, --m)
    {
        const auto& slot = history[(size_t) (m & (long long) historyMask)];
        const long long expectedCenter = (long long) (frameSize / 2) + m * (long long) hop;
        if (slot.center == expectedCenter)
            return slot;
    }
    return empty;
}

void AutoTuneEngine::scheduleGrains (int numChannels)
{
    if (lastDetectionIndex < 0)
        return;

    int safety = 0;
    while (safety++ < 4096)
    {
        const double s = nextSynthPos;
        if (s > (double) lastDetectedCenter)
            break;
        // Grain reads up to a + H, with |a - s| <= T/2, so we need s + 1.5 * tauMax in the input.
        if (s + 1.5 * (double) tauMax + 8.0 > (double) inPos)
            break;

        const HistorySlot rec = queryHistory (s);

        double tOut = 0.0;
        double analysisPos = s;
        int halfLen = defaultPeriod;

        if (rec.voiced && rec.period > 1.0f)
        {
            const double tIn = (double) rec.period;
            const double semis = juce::jlimit (kMinCorrSemis, kMaxCorrSemis, (double) rec.corrSemi);
            const double ratio = std::pow (2.0, semis / 12.0);
            tOut = tIn / ratio;

            // Keep the analysis position phase-locked to the previous grain's input
            // position modulo the pitch period (stepping whole periods per grain).
            const double x = phaseOffset - tOut;
            const double k = std::round (x / tIn);
            phaseOffset = x - k * tIn;
            analysisPos = s + phaseOffset;

            halfLen = (int) std::llround (tIn);
        }
        else
        {
            phaseOffset = 0.0;
            tOut = (double) defaultPeriod;
            analysisPos = s;
            halfLen = defaultPeriod;
        }

        if (tOut < 8.0)
            tOut = 8.0;
        halfLen = juce::jlimit (16, 4 * tauMax, halfLen);

        addGrain (analysisPos, s, halfLen, numChannels);
        nextSynthPos = s + tOut;
    }
}

float AutoTuneEngine::readInputRing (const std::vector<float>& ring, long long idx) const
{
    if (idx < 0 || idx >= inPos)
        return 0.0f;
    return ring[(size_t) (idx & (long long) ringMask)];
}

float AutoTuneEngine::readMono (long long idx) const
{
    if (idx < 0 || idx >= inPos)
        return 0.0f;
    return inMono[(size_t) (idx & (long long) ringMask)];
}

float AutoTuneEngine::readInput (int ch, double pos) const
{
    if (pos < 0.0 || pos > (double) (inPos - 1))
        return 0.0f;

    const long long i0 = (long long) std::floor (pos);
    const float frac = (float) (pos - (double) i0);
    const float a = readInputRing (inRing[ch], i0);
    const float b = readInputRing (inRing[ch], i0 + 1);
    return a + (b - a) * frac;
}

void AutoTuneEngine::addGrain (double analysisPos, double synthPos, int halfLen, int numChannels)
{
    if (halfLen < 1)
        return;

    const int si = (int) std::llround (synthPos);
    const float invH = juce::MathConstants<float>::pi / (float) halfLen;

    for (int n = -halfLen; n <= halfLen; ++n)
    {
        const int outIdx = si + n;
        if (outIdx < 0)
            continue;

        const int slot = outIdx & ringMask;
        const float w = 0.5f + 0.5f * std::cos ((float) n * invH);
        const double readPos = analysisPos + (double) n;

        for (int ch = 0; ch < numChannels; ++ch)
            outAcc[ch][(size_t) slot] += readInput (ch, readPos) * w;

        outWeight[(size_t) slot] += w;
    }
}

void AutoTuneEngine::renderOutput (float* const* channels, int numChannels, int numSamples)
{
    // Output block corresponds to input timeline positions [inPos - latency - numSamples, inPos - latency).
    const long long t0 = inPos - (long long) latency - (long long) numSamples;

    for (int i = 0; i < numSamples; ++i)
    {
        const long long t = t0 + i;
        if (t < 0)
        {
            for (int ch = 0; ch < numChannels; ++ch)
                channels[ch][i] = 0.0f;
            continue;
        }

        const int slot = (int) (t & (long long) ringMask);
        const float w = outWeight[(size_t) slot];
        const float inv = w > 1.0e-4f ? 1.0f / w : 0.0f;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            channels[ch][i] = outAcc[ch][(size_t) slot] * inv;
            outAcc[ch][(size_t) slot] = 0.0f;
        }
        outWeight[(size_t) slot] = 0.0f;
    }
}
