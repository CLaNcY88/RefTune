#pragma once

#include <cmath>

// 31 third-octave bands from 20 Hz to 20 kHz, shared by the voice FX, the
// reference analyser and the editor so all curves use the same band layout.
namespace refbands
{
    constexpr int kNumBands = 31;
    constexpr int kMeanFirst = 7;   // ~100 Hz
    constexpr int kMeanLast  = 26;  // ~8.1 kHz

    inline double centreHz (int band)
    {
        return 20.0 * std::pow (2.0, (double) band / 3.0);
    }

    inline int bandForFrequency (double hz)
    {
        if (hz <= 0.0)
            return -1;
        const int b = (int) std::lround (3.0 * std::log2 (hz / 20.0));
        return (b >= 0 && b < kNumBands) ? b : -1;
    }

    // rawDb[] holds band levels in dB; valid[i] tells whether band i had any
    // spectral bins. Missing bands are filled from their neighbours, then the
    // curve is normalised so the average band power over bands 7..26 is 0 dB
    // (energy-domain mean: a sparse voice and a full mix stay comparable in
    // MatchEQ) and clamped.
    inline void fillGapsAndNormalise (const float* rawDb, const bool* valid, float* outDb)
    {
        int first = -1;
        for (int i = 0; i < kNumBands; ++i)
            if (valid[i]) { first = i; break; }

        if (first < 0)
        {
            for (int i = 0; i < kNumBands; ++i)
                outDb[i] = 0.0f;
            return;
        }

        float filled[kNumBands];
        for (int i = 0; i < first; ++i)
            filled[i] = rawDb[first];

        float last = rawDb[first];
        for (int i = first; i < kNumBands; ++i)
        {
            if (valid[i])
                last = rawDb[i];
            filled[i] = last;
        }

        double powerSum = 0.0;
        int n = 0;
        for (int i = kMeanFirst; i <= kMeanLast; ++i)
        {
            powerSum += std::pow (10.0, (double) filled[i] / 10.0);
            ++n;
        }

        const float meanDb = (n > 0 && powerSum > 1.0e-300)
                                 ? (float) (10.0 * std::log10 (powerSum / (double) n))
                                 : 0.0f;
        for (int i = 0; i < kNumBands; ++i)
        {
            const float v = filled[i] - meanDb;
            outDb[i] = v < -40.0f ? -40.0f : (v > 40.0f ? 40.0f : v);
        }
    }
}
