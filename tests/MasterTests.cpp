// Offline checks for the mastering chain. Run: build\MasterTests_artefacts\Release\MasterTests.exe
#include <juce_dsp/juce_dsp.h>
#include <cstdio>
#include "dsp/MasterChain.h"
#include "dsp/DeEsser.h"

namespace
{
    constexpr double fs = 48000.0;
    int failures = 0;

    void expect (const juce::String& name, bool ok, const juce::String& detail = {})
    {
        std::printf ("%s %-52s %s\n", ok ? "PASS" : "FAIL", name.toRawUTF8(), detail.toRawUTF8());
        if (! ok) ++failures;
    }

    struct Stereo { std::vector<float> l, r; };

    Stereo sine (float hz, double sec, float dbfs, bool left = true, bool right = true)
    {
        const float a = std::pow (10.0f, dbfs / 20.0f);
        Stereo s { std::vector<float> ((size_t) (sec * fs)), std::vector<float> ((size_t) (sec * fs)) };
        for (size_t i = 0; i < s.l.size(); ++i)
        {
            const float v = a * (float) std::sin (juce::MathConstants<double>::twoPi * hz * (double) i / fs);
            s.l[i] = left ? v : 0.0f;
            s.r[i] = right ? v : 0.0f;
        }
        return s;
    }

    // "Music-ish": pinkish noise with a beat (kick-like thumps + snare-ish bursts),
    // slightly different left/right. 'tilt' shapes the tone: <0 dull, >0 bright.
    Stereo music (double sec, float gain, int seed = 1, float tilt = 0.0f)
    {
        juce::Random r (seed);
        Stereo s { std::vector<float> ((size_t) (sec * fs)), std::vector<float> ((size_t) (sec * fs)) };
        float b[2][3] {};
        vs::Biquad tone;
        tone.c = tilt >= 0 ? vs::BiquadCoefs::highShelf (fs, 3000.0, 0.7, tilt) : vs::BiquadCoefs::highShelf (fs, 2000.0, 0.7, tilt);
        for (size_t i = 0; i < s.l.size(); ++i)
        {
            const double t = (double) i / fs, beat = std::fmod (t, 0.5);
            const float kick = (float) (std::exp (-beat * 30.0) * std::sin (juce::MathConstants<double>::twoPi * 55.0 * beat) * 0.9);
            const float snareEnv = (float) (std::fmod (t + 0.25, 1.0) < 0.12 ? std::exp (-std::fmod (t + 0.25, 1.0) * 25.0) : 0.0);
            for (int c = 0; c < 2; ++c)
            {
                const float w = r.nextFloat() * 2.0f - 1.0f;
                b[c][0] = 0.99f * b[c][0] + 0.05f * w; b[c][1] = 0.9f * b[c][1] + 0.1f * w; b[c][2] = 0.5f * b[c][2] + 0.2f * w;
                const float pink = (b[c][0] + b[c][1] + b[c][2]) * 0.6f;
                const float v = (pink * 0.35f + kick + snareEnv * w * 0.6f) * gain;
                (c == 0 ? s.l : s.r)[i] = tone.process (c, v);
            }
        }
        return s;
    }

    float lufsOf (const Stereo& s, size_t from = 0)
    {
        vs::LoudnessMeter m;
        m.prepare (fs);
        m.process (s.l.data() + from, s.r.data() + from, (int) (s.l.size() - from));
        return m.integrated();
    }

    // 4x-oversampled peak, the way a true-peak meter measures it
    float truePeakDb (const Stereo& s)
    {
        juce::dsp::Oversampling<float> os (2, 2, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true);
        os.initProcessing (512);
        float peak = 0.0f;
        std::vector<float> l (512), r (512);
        for (size_t start = 0; start < s.l.size(); start += 512)
        {
            const size_t len = std::min ((size_t) 512, s.l.size() - start);
            std::copy (s.l.begin() + (long) start, s.l.begin() + (long) (start + len), l.begin());
            std::copy (s.r.begin() + (long) start, s.r.begin() + (long) (start + len), r.begin());
            float* ch[2] { l.data(), r.data() };
            juce::dsp::AudioBlock<float> blk (ch, 2, len);
            auto up = os.processSamplesUp (blk);
            for (size_t c = 0; c < 2; ++c)
                for (size_t i = 0; i < up.getNumSamples(); ++i) peak = std::max (peak, std::abs (up.getSample ((int) c, (int) i)));
        }
        return 20.0f * std::log10 (peak + 1e-9f);
    }

    float samplePeakDb (const Stereo& s)
    {
        float p = 0.0f;
        for (size_t i = 0; i < s.l.size(); ++i) p = std::max ({ p, std::abs (s.l[i]), std::abs (s.r[i]) });
        return 20.0f * std::log10 (p + 1e-9f);
    }

    Stereo runChain (vs::MasterChain& chain, Stereo in)
    {
        for (size_t start = 0; start < in.l.size(); start += 512)
        {
            const int len = (int) std::min ((size_t) 512, in.l.size() - start);
            chain.process (in.l.data() + start, in.r.data() + start, len);
        }
        return in;
    }

    bool finite (const Stereo& s)
    {
        for (size_t i = 0; i < s.l.size(); ++i) if (! std::isfinite (s.l[i]) || ! std::isfinite (s.r[i])) return false;
        return true;
    }

    // Learn on the whole input, then master it with what was learned, lined up with the input
    Stereo learnAndRender (const Stereo& in, const vs::MasterChain::Settings& s)
    {
        vs::MasterChain learner;
        learner.prepare (fs, 512);
        learner.setSettings (s);
        learner.startLearning();
        runChain (learner, in);
        learner.finishLearningNow();
        vs::MasterChain chain;
        chain.prepare (fs, 512);
        chain.setSettings (s);
        chain.lockLearned (learner.getLearned());
        const size_t lat = (size_t) chain.getLatency();
        Stereo padded = in;
        padded.l.resize (in.l.size() + lat, 0.0f); padded.r.resize (in.r.size() + lat, 0.0f);
        auto out = runChain (chain, padded);
        out.l.erase (out.l.begin(), out.l.begin() + (long) lat); out.r.erase (out.r.begin(), out.r.begin() + (long) lat);
        return out;
    }
}

int main()
{
    // 1. Loudness meter against the EBU Tech 3341 reference signals
    {
        float got = lufsOf (sine (1000.0f, 20.0, -23.0f));
        expect ("EBU 3341 #1: stereo 1 kHz at -23 dBFS = -23.0 LUFS", std::abs (got + 23.0f) < 0.1f, juce::String (got, 2) + " LUFS");
        got = lufsOf (sine (1000.0f, 20.0, -33.0f));
        expect ("EBU 3341 #2: stereo 1 kHz at -33 dBFS = -33.0 LUFS", std::abs (got + 33.0f) < 0.1f, juce::String (got, 2) + " LUFS");

        auto a = sine (1000.0f, 10.0, -36.0f), b = sine (1000.0f, 60.0, -23.0f), c = sine (1000.0f, 10.0, -36.0f);
        Stereo all;
        for (auto* p : { &a, &b, &c }) { all.l.insert (all.l.end(), p->l.begin(), p->l.end()); all.r.insert (all.r.end(), p->r.begin(), p->r.end()); }
        got = lufsOf (all);
        expect ("EBU 3341 #3: gating ignores quiet intro/outro", std::abs (got + 23.0f) < 0.1f, juce::String (got, 2) + " LUFS");

        got = lufsOf (sine (997.0f, 20.0, 0.0f, true, false));
        expect ("BS.1770: 0 dBFS 997 Hz in one channel = -3.01 LKFS", std::abs (got + 3.01f) < 0.1f, juce::String (got, 2));
    }

    // 2. Limiter: nothing over the ceiling, even between samples
    {
        vs::TruePeakLimiter lim;
        lim.prepare (fs, 512);
        lim.setCeilingDb (-1.0f);
        auto in = music (10.0, 4.0f, 3); // very hot
        // add a few nasty single-sample spikes and near-Nyquist content
        for (size_t i = 10000; i < in.l.size(); i += 37000) { in.l[i] = 6.0f; in.r[i] = -6.0f; }
        auto out = in;
        for (size_t start = 0; start < out.l.size(); start += 512)
        {
            const size_t len = std::min ((size_t) 512, out.l.size() - start);
            float* ch[2] { out.l.data() + start, out.r.data() + start };
            juce::dsp::AudioBlock<float> blk (ch, 2, len);
            lim.process (blk);
        }
        const float sp = samplePeakDb (out), tp = truePeakDb (out);
        expect ("limiter: sample peaks never above -1 dBFS", sp <= -1.0f + 0.01f, juce::String (sp, 2) + " dBFS");
        expect ("limiter: true peak at or under the -1 dBTP ceiling", tp <= -0.95f, juce::String (tp, 2) + " dBTP (ceiling -1)");

        vs::TruePeakLimiter lim2;
        lim2.prepare (fs, 512);
        lim2.setCeilingDb (-1.0f);
        auto quiet = sine (440.0f, 2.0, -12.0f);
        auto q = quiet;
        for (size_t start = 0; start < q.l.size(); start += 512)
        {
            const size_t len = std::min ((size_t) 512, q.l.size() - start);
            float* ch[2] { q.l.data() + start, q.r.data() + start };
            juce::dsp::AudioBlock<float> blk (ch, 2, len);
            lim2.process (blk);
        }
        expect ("limiter: leaves material under the ceiling alone", std::abs (lufsOf (q, (size_t) fs) - lufsOf (quiet, (size_t) fs)) < 0.1f);
    }

    // 3. Every style learns the song and lands on the target, quiet or hot mix
    const char* names[] { "Balanced", "Heavy", "Bright", "Warm", "Gentle", "Wide", "Arena", "Drive" };
    for (int st = 0; st < vs::MasterChain::numStyles; ++st)
    {
        for (float inGain : { 0.08f, 0.9f })
        {
            vs::MasterChain chain;
            chain.prepare (fs, 512);
            vs::MasterChain::Settings s; s.style = st; s.targetLufs = -14.0f;
            chain.setSettings (s);
            auto in = music (40.0, inGain, 5 + st);
            const float inLufs = lufsOf (in);
            auto out = runChain (chain, in);
            const float got = lufsOf (out, (size_t) (30 * fs));
            const float tp = truePeakDb (out);
            const bool ok = finite (out) && std::abs (got + 14.0f) < 1.0f && tp <= -0.95f && ! chain.isLearning();
            expect (juce::String (names[st]) + (inGain < 0.5f ? " (quiet mix)" : " (hot mix)") + " -> -14 LUFS", ok,
                    "in " + juce::String (inLufs, 1) + ", out " + juce::String (got, 2) + " LUFS, TP " + juce::String (tp, 2));
        }
    }

    // 4. Louder targets
    for (float target : { -11.0f, -9.0f })
    {
        vs::MasterChain chain;
        chain.prepare (fs, 512);
        vs::MasterChain::Settings s; s.style = vs::MasterChain::fire; s.targetLufs = target;
        chain.setSettings (s);
        auto out = runChain (chain, music (40.0, 0.2f, 9));
        const float got = lufsOf (out, (size_t) (30 * fs));
        expect ("Heavy -> " + juce::String ((int) target) + " LUFS", std::abs (got - target) < 1.0f, juce::String (got, 2) + " LUFS, TP " + juce::String (truePeakDb (out), 2));
    }

    // 5. Switching style after learning re-levels to the target
    {
        vs::MasterChain chain;
        chain.prepare (fs, 512);
        vs::MasterChain::Settings s; s.style = vs::MasterChain::natural;
        chain.setSettings (s);
        runChain (chain, music (25.0, 0.2f, 11));
        s.style = vs::MasterChain::cinematic; s.intensity = 1.0f;
        chain.setSettings (s);
        auto out = runChain (chain, music (20.0, 0.2f, 12));
        const float got = lufsOf (out, (size_t) (12 * fs));
        expect ("Gentle -> Arena after learning stays at -14", std::abs (got + 14.0f) < 1.0f, juce::String (got, 2) + " LUFS");
    }

    // 6. Tone matching moves the right way
    {
        auto learnTone = [] (float tilt)
        {
            vs::MasterChain chain;
            chain.prepare (fs, 512);
            chain.setSettings ({});
            runChain (chain, music (25.0, 0.2f, 13, tilt));
            return chain.getLearned();
        };
        const auto dull = learnTone (-12.0f), bright = learnTone (9.0f);
        expect ("dull mix gets more air than a bright one", dull.toneMatch[4] > bright.toneMatch[4] + 2.0f,
                "air: dull " + juce::String (dull.toneMatch[4], 1) + " dB, bright " + juce::String (bright.toneMatch[4], 1) + " dB");
        bool bounded = true;
        for (auto* l : { &dull, &bright }) for (float v : l->toneMatch) bounded = bounded && std::abs (v) <= 9.0f;
        expect ("tone corrections stay within the 9 dB limit", bounded);
    }

    // 7. Silence in, silence out (no noise, no NaN, no learning from nothing)
    {
        vs::MasterChain chain;
        chain.prepare (fs, 512);
        chain.setSettings ({});
        Stereo z { std::vector<float> ((size_t) (5 * fs), 0.0f), std::vector<float> ((size_t) (5 * fs), 0.0f) };
        auto out = runChain (chain, z);
        expect ("silence stays silent", finite (out) && samplePeakDb (out) < -100.0f && ! chain.getLearned().valid,
                juce::String (samplePeakDb (out), 1) + " dBFS");
    }

    // 9. Where it's going: vinyl and cassette get their format's handling, digital is untouched by it
    {
        const size_t sr = (size_t) fs, N = sr * 12;
        Stereo in { std::vector<float> (N), std::vector<float> (N) };
        juce::Random rnd (11);
        const double twoPi = juce::MathConstants<double>::twoPi;
        for (size_t i = 0; i < N; ++i)
        {
            const double t = (double) i / fs, beat = std::fmod (t, 0.5), sec = std::fmod (t, 1.0);
            const double bass = 0.3 * std::sin (twoPi * 55 * t) * std::exp (-beat * 3), chord = 0.1 * (std::sin (twoPi * 220 * t) + std::sin (twoPi * 330 * t));
            const double ess = sec > 0.5 && sec < 0.6 ? 0.25 * (rnd.nextFloat() * 2.0f - 1.0f) : 0.0, rumble = 0.08 * std::sin (twoPi * 14 * t);
            in.l[i] = (float) (bass + chord + ess + rumble);
            in.r[i] = (float) (0.7 * bass + chord - ess + rumble);   // the bass leans left: stereo lows
        }
        auto render = [&] (float lufs, float ceiling, int medium)
        {
            vs::MasterChain::Settings s; s.style = vs::MasterChain::universal; s.intensity = 0.5f; s.targetLufs = lufs; s.ceilingDb = ceiling; s.medium = medium;
            return learnAndRender (in, s);
        };
        // each test tone's exact amplitude (projection), against the chord's, so a quieter master isn't mistaken for a filtered one
        auto amp = [&] (const std::vector<float>& x, double hz)
        {
            double a = 0, b = 0;
            for (size_t i = sr; i < N; ++i) { a += x[i] * std::sin (twoPi * hz * (double) i / fs); b += x[i] * std::cos (twoPi * hz * (double) i / fs); }
            return 2 * std::hypot (a, b) / (double) (N - sr);
        };
        auto rel = [&] (const std::vector<float>& x, double hz, const Stereo& o) { return 20 * std::log10 (amp (x, hz) / amp (o.l, 220)); };
        auto lowSide = [&] (const Stereo& o) { std::vector<float> sd (N); for (size_t i = 0; i < N; ++i) sd[i] = 0.5f * (o.l[i] - o.r[i]); return rel (sd, 55, o); };
        auto sub = [&] (const Stereo& o) { return rel (o.l, 14, o); };
        auto peak = [&] (const Stereo& o) { float p = 0; for (size_t i = sr; i < N; ++i) p = std::max ({ p, std::abs (o.l[i]), std::abs (o.r[i]) }); return 20 * std::log10 (p); };
        auto ess = [&] (const Stereo& o)
        {
            vs::Biquad a, b;   // 2nd-order high-pass at 7 kHz, twice
            a.c = b.c = vs::BiquadCoefs::highPass (fs, 7000.0, 0.7071);
            double e = 0; int n = 0;
            for (size_t i = 0; i < N; ++i)
            {
                const float h = b.process (0, a.process (0, o.l[i]));
                const double t = std::fmod ((double) i / fs, 1.0);
                if (i >= sr && t > 0.52 && t < 0.58) { e += (double) h * h; ++n; }
            }
            return 10 * std::log10 (e / n) - 20 * std::log10 (amp (o.l, 220));
        };
        const auto streaming = render (-14, -1, 0), vinyl = render (-16, -6, 1), cassette = render (-14, -3, 2);
        const double side = lowSide (streaming) - lowSide (vinyl), vSub = sub (streaming) - sub (vinyl), cSub = sub (streaming) - sub (cassette);
        const double vEss = ess (streaming) - ess (vinyl);
        expect ("vinyl: lows mono (side bass >= 15 dB lower)", side >= 15, juce::String (side, 1) + " dB lower");
        expect ("vinyl: peaks held at about -6 dB", peak (vinyl) <= -5.8f, juce::String (peak (vinyl), 2) + " dBFS");
        expect ("vinyl: rumble cut (>= 10 dB less below 20 Hz)", vSub >= 10, juce::String (vSub, 1) + " dB less");
        expect ("vinyl: s sounds tamed (>= 4 dB less in the bursts)", vEss >= 4, juce::String (vEss, 1) + " dB less");
        expect ("cassette: peaks held at about -3 dB", peak (cassette) <= -2.8f, juce::String (peak (cassette), 2) + " dBFS");
        expect ("cassette: rumble cut (>= 10 dB less below 20 Hz)", cSub >= 10, juce::String (cSub, 1) + " dB less");

        // digital after vinyl leaves nothing behind: sample-identical to a chain that was always digital
        vs::MasterChain::Settings d; d.targetLufs = -14;
        vs::MasterChain fresh, switched;
        fresh.prepare (fs, 512); switched.prepare (fs, 512);
        fresh.setSettings (d);
        auto v = d; v.medium = vs::MasterChain::vinylDisc;
        switched.setSettings (v); switched.setSettings (d);
        const auto a = runChain (fresh, in), b = runChain (switched, in);
        expect ("digital: sample-identical after switching from vinyl", a.l == b.l && a.r == b.r && switched.deEssGrDb() == 0.0f);

        // the de-esser's meter moves on vinyl, during the bursts
        vs::MasterChain meter;
        meter.prepare (fs, 512);
        vs::MasterChain::Settings vinylSettings; vinylSettings.targetLufs = -16; vinylSettings.ceilingDb = -6; vinylSettings.medium = vs::MasterChain::vinylDisc;
        meter.setSettings (vinylSettings);
        float most = 0.0f;
        Stereo work = in;
        for (size_t start = 0; start < N; start += 512)
        {
            const int len = (int) std::min ((size_t) 512, N - start);
            meter.process (work.l.data() + start, work.r.data() + start, len);
            most = std::max (most, meter.deEssGrDb());
        }
        expect ("vinyl: de-esser meter shows its cut (positive dB)", most > 0.5f && most <= 12.0f, juce::String (most, 1) + " dB");
    }

    // 10. The de-esser: relative is the default and spike only takes the spikes
    {
        auto vox = music (4.0, 0.3f, 31, 6.0f);
        auto run = [&] (vs::DeEsser& x, Stereo s)
        {
            for (size_t start = 0; start < s.l.size(); start += 512)
            {
                const int len = (int) std::min ((size_t) 512, s.l.size() - start);
                float* ch[2] { s.l.data() + start, s.r.data() + start };
                x.process (ch, 2, len);
            }
            return s;
        };
        vs::DeEsser byDefault, relative;
        for (auto* x : { &byDefault, &relative }) { x->prepare ({ fs, 512u, 2u }); x->setParams (1.0f, 6500.0f); }
        relative.setMode (vs::DeEsser::Mode::spike); relative.setMode (vs::DeEsser::Mode::relative);
        const auto a = run (byDefault, vox), b = run (relative, vox);
        expect ("de-esser: relative mode by default", byDefault.getMode() == vs::DeEsser::Mode::relative && a.l == b.l && a.r == b.r);

        // a steady bright tone is left alone in spike mode once its average has caught up
        vs::DeEsser spike;
        spike.prepare ({ fs, 512u, 2u });
        spike.setMode (vs::DeEsser::Mode::spike);
        spike.setParams (0.8f, 5500.0f);
        auto steady = sine (8000.0f, 3.0, -12.0f);
        auto out = run (spike, steady);
        double eIn = 0.0, eOut = 0.0;
        for (size_t i = (size_t) (2 * fs); i < out.l.size(); ++i) { eIn += (double) steady.l[i] * steady.l[i]; eOut += (double) out.l[i] * out.l[i]; }
        const double changeDb = 10.0 * std::log10 (eOut / eIn);
        expect ("de-esser spike: a steady bright tone is left alone", std::abs (changeDb) < 0.1, juce::String (changeDb, 2) + " dB in its last second");
    }

    // 8. CPU
    {
        vs::MasterChain chain;
        chain.prepare (fs, 512);
        vs::MasterChain::Settings s; s.style = vs::MasterChain::cinematic; s.intensity = 1.0f;
        chain.setSettings (s);
        auto in = music (20.0, 0.2f, 21);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        runChain (chain, in);
        std::printf ("INFO Master CPU (Arena, full intensity): %.2f%% of one core at 48 kHz\n",
                     (juce::Time::getMillisecondCounterHiRes() - t0) / 20000.0 * 100.0);
    }

    std::printf ("\n%s: %d failure(s)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
