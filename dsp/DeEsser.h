#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include "JuceInclude.h"
#include "Crossover.h"
#include "Dynamics.h"
#include "Svf.h"
#include "Util.h"

namespace vs
{
    // Split-band de-esser, in two modes. Only the band above the split is
    // turned down. Up to two channels.
    //
    // relative (the default, for a voice): listens for *relative* sibilance,
    // how much of the signal's energy sits above the split frequency. That
    // makes one setting work on a whisper and a scream alike, since it doesn't
    // depend on how loud the singer is. The split is a state-variable
    // high-pass (Svf.h), the band subtracted from the signal.
    //
    // spike (for a whole mix, the mastering chain's vinyl and cassette): acts
    // only when the top band jumps out, above its share of the whole signal
    // AND above its own recent average (an s, a t, a sharp hi-hat), turning
    // just that band down, fast, then letting it back up. A section that is
    // simply bright (a cymbal-heavy chorus) raises the average and is left
    // alone. The split is a Linkwitz-Riley pair (Crossover.h) that sums flat.
    // The amount sets both how early it acts and how far (at most 12 dB at 1).
    class DeEsser
    {
    public:
        enum class Mode { relative, spike };

        void prepare (const juce::dsp::ProcessSpec& spec)
        {
            hp.prepare (spec.sampleRate, (int) spec.numChannels);
            hp.setType (StateVariableFilter<float>::Type::highPass);
            hp.setResonance ((float) butterworthQ2);
            envAtk = onePole (1.0f, spec.sampleRate);
            envRel = onePole (60.0f, spec.sampleRate);
            grAtk = onePole (0.5f, spec.sampleRate);
            grRel = onePole (40.0f, spec.sampleRate);
            hEnv = fEnv = 1.0e-9f;
            grDb = 0.0f;

            using LR = LinkwitzRiley<float>::Type;
            splitLow.setType (LR::lowPass);
            splitHigh.setType (LR::highPass);
            splitLow.prepare (spec.sampleRate);
            splitHigh.prepare (spec.sampleRate);
            spikeHiAtk = onePole (0.5f, spec.sampleRate);
            spikeHiRel = onePole (60.0f, spec.sampleRate);
            spikeFullAtk = onePole (5.0f, spec.sampleRate);
            spikeFullRel = onePole (150.0f, spec.sampleRate);
            spikeAvg = onePole (400.0f, spec.sampleRate);
            spikeGainAtk = onePole (1.0f, spec.sampleRate);
            spikeGainRel = onePole (80.0f, spec.sampleRate);
            hiEnv = fullEnv = hiAvg = 0.0f;
            gain = 1.0f;
        }

        void setMode (Mode m) { mode = m; }
        Mode getMode() const { return mode; }

        void setParams (float amount01, float freqHz)
        {
            thresholdDb = -2.0f - amount01 * 14.0f;
            hp.setCutoffFrequency (freqHz);
            amount = amount01;
            splitLow.setCutoffFrequency (freqHz);
            splitHigh.setCutoffFrequency (freqHz);
        }

        void process (float* const* ch, int numCh, int numSamples)
        {
            if (mode == Mode::spike) { processSpike (ch, numCh, numSamples); return; }

            float maxGr = 0.0f;

            for (int i = 0; i < numSamples; ++i)
            {
                float h[2] {}, hs = 0.0f, fs = 0.0f;
                for (int c = 0; c < numCh; ++c)
                {
                    const float x = ch[c][i];
                    h[c] = hp.processSample (c, x);
                    hs = std::max (hs, h[c] * h[c]);
                    fs = std::max (fs, x * x);
                }

                followEnvelope (hEnv, hs, envAtk, envRel);
                followEnvelope (fEnv, fs, envAtk, envRel);

                const float ratioDb = powerToDb (hEnv) - powerToDb (fEnv);
                const float over = ratioDb - thresholdDb;
                const float target = powerToDb (fEnv) > -60.0f ? dynamics::cutDb (over, 1.5f, 0.0f, 14.0f) : 0.0f;

                followEnvelope (grDb, target, grAtk, grRel);
                maxGr = std::max (maxGr, grDb);
                const float g = dbToGain (-grDb);

                for (int c = 0; c < numCh; ++c)
                    ch[c][i] = (ch[c][i] - h[c]) + g * h[c];
            }

            meterDb.store (maxGr);
        }

        // The most the band above the split was turned down in the last
        // process() call, dB (0 when it wasn't)
        std::atomic<float> meterDb { 0.0f };

    private:
        void processSpike (float* const* ch, int numCh, int numSamples)
        {
            const float jump = 1.9f - 0.5f * amount;            // how far above its average counts as a spike
            const float threshold = 0.42f - 0.22f * amount;     // top band level, as a share of the whole
            const float floorGain = dbToGain (-12.0f * amount); // never more than this much off
            const float slope = 0.5f + amount;
            float minGain = 1.0f;

            for (int i = 0; i < numSamples; ++i)
            {
                float lo[2] {}, hi[2] {}, h = 0.0f, full = 0.0f;
                for (int c = 0; c < numCh; ++c)
                {
                    const float x = ch[c][i];
                    lo[c] = splitLow.processSample (c, x);
                    hi[c] = splitHigh.processSample (c, x);
                    h = std::max (h, std::abs (hi[c]));
                    full = std::max (full, std::abs (x));
                }
                followEnvelope (hiEnv, h, spikeHiAtk, spikeHiRel);
                followEnvelope (fullEnv, full, spikeFullAtk, spikeFullRel);
                hiAvg += spikeAvg * (hiEnv - hiAvg);
                const float limit = std::max (threshold * fullEnv, jump * hiAvg); // where the top band may go
                float want = 1.0f;
                if (hiEnv > limit) want = std::max (floorGain, std::pow (limit / (hiEnv + 1.0e-9f), slope));
                followEnvelope (gain, want, spikeGainRel, spikeGainAtk);           // down fast, back up slowly
                minGain = std::min (minGain, gain);
                for (int c = 0; c < numCh; ++c) ch[c][i] = lo[c] + hi[c] * gain;
            }
            if (std::abs (hiEnv) < 1.0e-15f) hiEnv = 0.0f;
            if (std::abs (fullEnv) < 1.0e-15f) fullEnv = 0.0f;
            if (std::abs (hiAvg) < 1.0e-15f) hiAvg = 0.0f;
            meterDb.store (std::max (0.0f, -ampToDb (minGain, 0.0f)));
        }

        Mode mode = Mode::relative;
        float amount = 0.0f;

        // relative
        StateVariableFilter<float> hp;
        float thresholdDb = -8.0f;
        float envAtk = 0.0f, envRel = 0.0f, grAtk = 0.0f, grRel = 0.0f;
        float hEnv = 0.0f, fEnv = 0.0f, grDb = 0.0f;

        // spike
        LinkwitzRiley<float> splitLow, splitHigh;
        float spikeHiAtk = 0.0f, spikeHiRel = 0.0f, spikeFullAtk = 0.0f, spikeFullRel = 0.0f, spikeAvg = 0.0f;
        float spikeGainAtk = 0.0f, spikeGainRel = 0.0f;
        float hiEnv = 0.0f, fullEnv = 0.0f, hiAvg = 0.0f, gain = 1.0f;
    };
}
