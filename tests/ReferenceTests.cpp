// The reference set (data/reference.json): makes each case's input with
// dsp/ReferenceSignals.h, runs it through the audio processing natively and
// checks every expected result within its tolerance. Fails when a result is
// off, when an input is not the one the file names (its hash), when the file
// has a result this run did not produce, or when this run produced one the
// file does not have. wasm/reference.mjs checks the same file through
// master.wasm, all but the cases marked "native" (processors the browser
// build has no functions for), which only the native builds check.
//
//   ReferenceTests [data/reference.json]          check (the default path is this repository's)
//   ReferenceTests --compute cases.json out.json  write the results of the cases in cases.json
//                                                 (tools/reference.py, which writes data/reference.json)
//
// Built without JUCE as the browser build is; a product can build it with
// JUCE too (without VS_NO_JUCE), against its own copy of this repository.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <variant>
#include <vector>
#include "dsp/AbCompare.h"
#include "dsp/Chorus.h"
#include "dsp/Phaser.h"
#include "dsp/Ensemble.h"
#include "dsp/Sampler.h"
#include "dsp/Synth.h"
#include "dsp/TimeStretch.h"
#include "dsp/Mix.h"
#include "dsp/Lpc.h"
#include "dsp/Meters.h"
#include "dsp/Analysis.h"
#include "dsp/Channels.h"
#include "dsp/Compressor.h"
#include "dsp/DeviceSim.h"
#include "dsp/Dither.h"
#include "dsp/Doubler.h"
#include "dsp/Dsd.h"
#include "dsp/DrumSynth.h"
#include "dsp/Dynamics.h"
#include "dsp/EqBand.h"
#include "dsp/FracDelay.h"
#include "dsp/Gate.h"
#include "dsp/GuitarFixes.h"
#include "dsp/Loudness.h"
#include "dsp/LoudnessReport.h"
#include "dsp/MasterChain.h"
#include "dsp/MasterMonitor.h"
#include "dsp/Mastering.h"
#include "dsp/Metronome.h"
#include "dsp/Music.h"
#include "dsp/NoteEdit.h"
#include "dsp/Onsets.h"
#include "dsp/PitchDetector.h"
#include "dsp/ReferenceSignals.h"
#include "dsp/Resampler.h"
#include "dsp/ReverbEngine.h"
#include "dsp/LiveSet.h"
#include "dsp/Rider.h"
#include "dsp/Saturator.h"
#include "dsp/ScaleLibrary.h"
#include "dsp/SongProfile.h"
#include "dsp/Space.h"
#include "dsp/Spectrum.h"
#include "dsp/Tempo.h"
#include "dsp/TimingCheck.h"
#include "dsp/TruePeak.h"
#include "dsp/TunerPitch.h"
#include "dsp/TheoryCalls.h"
#include "dsp/VocalEq.h"
#include "dsp/Waveform.h"
#include "dsp/Yin.h"
#include "dsp/BodyMatch.h"
#include "dsp/DeEsser.h"
#include "dsp/PitchEngine.h"
#include "dsp/Restoration.h"
#include "dsp/RestorationAnalysis.h"

namespace
{
    // ---- a small JSON reader

    struct Json
    {
        enum Kind { null, boolean, number, string, array, object } kind = null;
        double num = 0.0;
        bool b = false;
        std::string str;
        std::vector<Json> items;
        std::vector<std::string> keys;   // an object's member names, and their values in items

        const Json* find (const std::string& key) const
        {
            if (kind != object) return nullptr;
            for (size_t k = 0; k < keys.size(); ++k) if (keys[k] == key) return &items[k];
            return nullptr;
        }
        double get (const std::string& key, double fallback) const
        {
            const auto* v = find (key);
            return v != nullptr && v->kind == number ? v->num : fallback;
        }
        std::string text (const std::string& key) const
        {
            const auto* v = find (key);
            return v != nullptr && v->kind == string ? v->str : std::string();
        }
    };

    struct Parser
    {
        const std::string& s;
        size_t i = 0;
        bool failed = false;

        void space() { while (i < s.size() && std::strchr (" \t\r\n", s[i]) != nullptr && s[i] != 0) ++i; }
        bool eat (char c) { space(); if (i < s.size() && s[i] == c) { ++i; return true; } return false; }

        // The four hex digits after \u (and a second \u's for a surrogate pair), as a code point
        std::uint32_t unicode()
        {
            auto hex4 = [this]
            {
                std::uint32_t v = 0;
                for (int k = 0; k < 4 && i < s.size(); ++k, ++i)
                {
                    const char h = s[i];
                    v = v * 16 + (std::uint32_t) (h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
                }
                return v;
            };
            std::uint32_t u = hex4();
            if (u >= 0xd800 && u < 0xdc00 && s.compare (i, 2, "\\u") == 0)
            {
                i += 2;
                u = 0x10000 + ((u - 0xd800) << 10) + (hex4() - 0xdc00);
            }
            return u;
        }

        static void utf8 (std::string& out, std::uint32_t u)
        {
            if (u < 0x80) out += (char) u;
            else if (u < 0x800) { out += (char) (0xc0 | (u >> 6)); out += (char) (0x80 | (u & 0x3f)); }
            else if (u < 0x10000) { out += (char) (0xe0 | (u >> 12)); out += (char) (0x80 | ((u >> 6) & 0x3f)); out += (char) (0x80 | (u & 0x3f)); }
            else { out += (char) (0xf0 | (u >> 18)); out += (char) (0x80 | ((u >> 12) & 0x3f)); out += (char) (0x80 | ((u >> 6) & 0x3f)); out += (char) (0x80 | (u & 0x3f)); }
        }

        std::string readString()
        {
            std::string out;
            if (! eat ('"')) { failed = true; return out; }
            while (i < s.size() && s[i] != '"')
            {
                char c = s[i++];
                if (c == '\\' && i < s.size())
                {
                    const char e = s[i++];
                    if (e == 'u') { utf8 (out, unicode()); continue; }
                    if (e == 'n') c = '\n'; else if (e == 't') c = '\t'; else c = e;
                }
                out += c;
            }
            ++i;
            return out;
        }

        Json value()
        {
            Json v;
            space();
            if (i >= s.size()) { failed = true; return v; }
            const char c = s[i];
            if (c == '{')
            {
                ++i; v.kind = Json::object;
                if (eat ('}')) return v;
                do { v.keys.push_back (readString()); if (! eat (':')) failed = true; v.items.push_back (value()); } while (! failed && eat (','));
                if (! eat ('}')) failed = true;
            }
            else if (c == '[')
            {
                ++i; v.kind = Json::array;
                if (eat (']')) return v;
                do v.items.push_back (value()); while (! failed && eat (','));
                if (! eat (']')) failed = true;
            }
            else if (c == '"') { v.kind = Json::string; v.str = readString(); }
            else if (s.compare (i, 4, "true") == 0) { v.kind = Json::boolean; v.b = true; i += 4; }
            else if (s.compare (i, 5, "false") == 0) { v.kind = Json::boolean; i += 5; }
            else if (s.compare (i, 4, "null") == 0) { i += 4; }
            else
            {
                char* end = nullptr;
                v.kind = Json::number;
                v.num = std::strtod (s.c_str() + i, &end);
                if (end == s.c_str() + i) failed = true;
                i = (size_t) (end - s.c_str());
            }
            return v;
        }
    };

    bool readJson (const std::string& path, Json& out)
    {
        std::ifstream f (path, std::ios::binary);
        if (! f) return false;
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string text = ss.str();
        Parser p { text };
        out = p.value();
        return ! p.failed;
    }

    // ---- inputs

    // A part's fields in the order dsp/ReferenceSignals.h reads them
    const char* const partFields[] { "type", "from", "to", "l", "r", "hz", "mult", "phase", "vibHz", "vibDepth",
                                     "attack", "decay", "every", "seed", "lowpass", "highpass" };

    std::vector<double> encodeParts (const Json& parts)
    {
        std::vector<double> out;
        for (const auto& p : parts.items)
        {
            const std::string type = p.text ("type");
            const double t = type == "noise" ? 1 : type == "samples" ? 2 : type == "clip" ? 3 : 0;
            const auto* values = p.find ("values");
            for (int k = 0; k < 16; ++k)
            {
                const std::string name = partFields[k];
                double fallback = name == "to" ? -1.0 : name == "mult" || name == "seed" ? 1.0 : 0.0;
                out.push_back (k == 0 ? t : p.get (name, fallback));
            }
            out.push_back (values != nullptr ? (double) values->items.size() : 0.0);
            if (values != nullptr) for (const auto& v : values->items) out.push_back (v.num);
        }
        return out;
    }

    vs::reference::Signal makeInput (const Json& input)
    {
        const double fs = input.get ("rate", 48000);
        const auto frames = (std::int64_t) std::llround (input.get ("seconds", 1) * fs);
        const auto parts = encodeParts (*input.find ("parts"));
        return vs::reference::render (fs, frames, (int) input.get ("channels", 1), parts.data(), (int) parts.size());
    }

    std::string hex (std::uint32_t h)
    {
        char b[16];
        std::snprintf (b, sizeof (b), "%08x", h);
        return b;
    }

    // ---- results

    using Value = std::variant<double, std::string>;
    using Results = std::vector<std::pair<std::string, Value>>;

    double sumAbs (const std::vector<float>& x) { double s = 0.0; for (float v : x) s += std::abs ((double) v); return s; }
    double peakAbs (const std::vector<float>& x) { float p = 0.0f; for (float v : x) p = std::max (p, std::abs (v)); return p; }

    void fingerprint (Results& out, const std::string& name, const std::vector<float>& x)
    {
        out.push_back ({ name + ".length", (double) x.size() });
        if (x.empty()) return;
        out.push_back ({ name + ".sum", sumAbs (x) });
        out.push_back ({ name + ".peak", peakAbs (x) });
    }

    // A slice of the input: params from (seconds) and length (samples)
    std::vector<float> slice (const Json& c, const vs::reference::Signal& in, double fs)
    {
        const auto from = (size_t) std::llround (c.get ("from", 0) * fs);
        const auto n = (size_t) c.get ("length", (double) in.l.size());
        const size_t a = std::min (from, in.l.size()), b = std::min (in.l.size(), a + n);
        return std::vector<float> (in.l.begin() + (std::ptrdiff_t) a, in.l.begin() + (std::ptrdiff_t) b);
    }

    template <typename Feed>
    void blocks (std::int64_t n, int block, Feed&& feed)
    {
        for (std::int64_t s = 0; s < n; s += block) feed (s, (int) std::min<std::int64_t> (block, n - s));
    }

    // ---- helpers for the cases below

    std::vector<double> nums (const Json& c, const std::string& key)
    {
        std::vector<double> v;
        if (const auto* a = c.find (key)) for (const auto& x : a->items) v.push_back (x.num);
        return v;
    }

    using Channels = std::vector<std::vector<float>>;

    Channels copyOf (const vs::reference::Signal& in)
    {
        Channels ch { in.l };
        if (in.channels > 1) ch.push_back (in.r);
        return ch;
    }

    std::vector<float*> pointers (Channels& ch)
    {
        std::vector<float*> p;
        for (auto& c : ch) p.push_back (c.data());
        return p;
    }

    std::vector<const float*> constPointers (const Channels& ch)
    {
        std::vector<const float*> p;
        for (auto& c : ch) p.push_back (c.data());
        return p;
    }

    // Length, sum of |x| over every channel, peak and integrated loudness of a processed signal
    void fingerprintAudio (Results& out, const std::string& name, const Channels& ch, double fs)
    {
        const std::string p = name.empty() ? "" : name + ".";
        const size_t len = ch.empty() ? 0 : ch[0].size();
        out.push_back ({ p + "length", (double) len });
        if (len == 0) return;
        double sum = 0.0;
        float peak = 0.0f;
        for (const auto& c : ch) for (float v : c) { sum += std::abs ((double) v); peak = std::max (peak, std::abs (v)); }
        out.push_back ({ p + "sum", sum });
        out.push_back ({ p + "peak", (double) peak });
        vs::LoudnessMeter m;
        m.prepare (fs);
        for (size_t s = 0; s < len; s += 4096)
        {
            const int k = (int) std::min<size_t> (4096, len - s);
            m.process (ch[0].data() + s, ch.size() > 1 ? ch[1].data() + s : nullptr, k);
        }
        out.push_back ({ p + "lufs", (double) m.integrated() });
    }

    // Sum and largest of the finite values, where the largest is, and the values at the bins asked for
    template <typename T>
    void arrayStats (Results& out, const std::string& name, const T* x, int n, const std::vector<double>& picks)
    {
        double sum = 0.0, best = -1e300;
        int at = -1;
        for (int i = 0; i < n; ++i)
        {
            const double v = (double) x[i];
            if (! std::isfinite (v)) continue;
            sum += v;
            if (v > best) { best = v; at = i; }
        }
        out.push_back ({ name + ".count", (double) n });
        out.push_back ({ name + ".sum", sum });
        out.push_back ({ name + ".max", best });
        out.push_back ({ name + ".maxAt", (double) at });
        for (double b : picks)
            if ((int) b < n) out.push_back ({ name + ".at" + std::to_string ((int) b), (double) x[(int) b] });
    }

    template <typename Process>
    void inBlocks (Channels& ch, int block, Process&& process)
    {
        const int len = ch.empty() ? 0 : (int) ch[0].size();
        for (int s = 0; s < len; s += block)
        {
            const int k = std::min (block, len - s);
            float* p[2] { ch[0].data() + s, ch.size() > 1 ? ch[1].data() + s : nullptr };
            process (p, (int) ch.size(), k);
        }
    }

    const char* const analysisNames[] {
        "empty", "duration", "samplePeakDb", "samplePeakAt", "peakLDb", "peakRDb", "dcL", "dcR", "oversFloat", "corr",
        "monoLossDb", "sideToMidDb", "identical", "maxDiff", "silentL", "silentR", "silent", "lufs", "shortTermMax",
        "shortTermMaxAt", "lra", "balanceDb", "truePeakDb", "truePeakAt", "tpOverCount", "tpOverZeroCount", "clipRuns",
        "clipEvents", "clipLongest", "clipHasLevel", "clipLevelDb", "lowCorr", "lowMonoLossDb", "lowShareDb", "leadSec",
        "tailSec", "firstSampleDb", "lastSampleDb", "headRmsDb", "endRmsDb", "endDecayDb", "hasSpectrum", "cliffHz",
        "cliffDrop", "hasPadded16", "padded16", "dcLDb", "dcRDb", "lowSideToMidDb" };
    constexpr int numAnalysis = (int) std::size (analysisNames);

    double analysisValue (const vs::analysis::Measurements& m, int what)
    {
        switch (what)
        {
            case 0: return m.empty ? 1 : 0;
            case 1: return m.duration;
            case 2: return m.samplePeakDb;
            case 3: return m.samplePeakAt;
            case 4: return m.peakLDb;
            case 5: return m.peakRDb;
            case 6: return m.dcL;
            case 7: return m.dcR;
            case 8: return m.oversFloat;
            case 9: return m.corr;
            case 10: return m.monoLossDb;
            case 11: return m.sideToMidDb;
            case 12: return m.identical ? 1 : 0;
            case 13: return m.maxDiff;
            case 14: return m.silentL ? 1 : 0;
            case 15: return m.silentR ? 1 : 0;
            case 16: return m.silent ? 1 : 0;
            case 17: return m.lufs;
            case 18: return m.shortTermMax;
            case 19: return m.shortTermMaxAt;
            case 20: return m.lra;
            case 21: return m.balanceDb;
            case 22: return m.truePeakDb;
            case 23: return m.truePeakAt;
            case 24: return m.tpOverCount;
            case 25: return m.tpOverZeroCount;
            case 26: return m.clip.runs;
            case 27: return m.clip.events;
            case 28: return m.clip.longest;
            case 29: return m.clip.hasLevel ? 1 : 0;
            case 30: return m.clip.levelDb;
            case 31: return m.low.corr;
            case 32: return m.low.monoLossDb;
            case 33: return m.low.shareDb;
            case 34: return m.leadSec;
            case 35: return m.tailSec;
            case 36: return m.firstSampleDb;
            case 37: return m.lastSampleDb;
            case 38: return m.headRmsDb;
            case 39: return m.endRmsDb;
            case 40: return m.endDecayDb;
            case 41: return m.hasSpectrum ? 1 : 0;
            case 42: return m.spectrum.cliffHz;
            case 43: return m.spectrum.drop;
            case 44: return m.hasPadded16 ? 1 : 0;
            case 45: return m.padded16 ? 1 : 0;
            case 46: return m.dcLDb;
            case 47: return m.dcRDb;
            case 48: return m.low.sideToMidDb;
            default: return 0.0;
        }
    }

    // A spelled note as text
    std::string spelled (vs::music::Note n) { return vs::music::noteText (n); }

    std::string joined (const std::vector<int>& v, const char* sep)
    {
        std::string t;
        for (size_t i = 0; i < v.size(); ++i) t += (i ? sep : "") + std::to_string (v[i]);
        return t;
    }

    // A DSD stream from a reference input, one bit per sample frame, most
    // significant bit first: kind "sine", a second-order delta-sigma
    // modulator in integers (the samples to 24-bit fixed point, rounded
    // down), so every system makes the same bits; kind "sign", each sample's
    // sign (a noise input makes random bytes).
    std::vector<std::uint8_t> dsdBits (const std::vector<float>& x, const std::string& kind)
    {
        std::vector<std::uint8_t> out (x.size() / 8, 0);
        std::int64_t i1 = 0, i2 = 0, y = 0;
        constexpr std::int64_t one = 1LL << 24;
        for (size_t k = 0; k < out.size() * 8; ++k)
        {
            bool bit;
            if (kind == "sine")
            {
                const auto xi = (std::int64_t) std::floor ((double) x[k] * (double) one);
                i1 += xi - y;
                i2 += i1 - y;
                bit = i2 >= 0;
                y = bit ? one : -one;
            }
            else bit = x[k] >= 0.0f;
            if (bit) out[k >> 3] = (std::uint8_t) (out[k >> 3] | (0x80 >> (k & 7)));
        }
        return out;
    }

    bool runMore (const std::string& op, const Json& c, const vs::reference::Signal* in, double fs, int block, Results& out)
    {
        const std::int64_t n = in != nullptr ? (std::int64_t) in->l.size() : 0;
        const bool stereo = in != nullptr && in->channels > 1;

        // ---- a pad player
        if (op == "pad-loop")
        {
            // pads: [note, start, end, fade, pitch, volume, pan, choke, retrigger], each playing the signal
            vs::Sampler smp;
            smp.prepare (fs);
            smp.setVelocityCurve ((float) c.get ("velocityCurve", 1));
            const auto pads = nums (c, "pads");
            for (size_t k = 0; k + 8 < pads.size(); k += 9)
            {
                vs::Sampler::Sound snd;
                snd.left = in->l;
                if (stereo) snd.right = in->r;
                snd.sampleRate = fs;
                snd.rootNote = snd.lowNote = snd.highNote = (int) pads[k];
                snd.startSeconds = pads[k + 1]; snd.endSeconds = pads[k + 2]; snd.fadeSeconds = pads[k + 3]; snd.pitchSemitones = pads[k + 4];
                snd.gainDb = vs::ampToDb ((float) pads[k + 5], 0.0f); snd.pan = (float) pads[k + 6]; snd.choke = (int) pads[k + 7]; snd.retrigger = pads[k + 8] != 0;
                snd.releaseSeconds = (float) c.get ("release", 0.005);
                smp.addSound (std::move (snd));
            }
            const auto hits = nums (c, "hits");   // [note, beat, velocity] each
            std::vector<vs::sampler::LoopHit> loopHits;
            for (size_t k = 0; k + 2 < hits.size(); k += 3) loopHits.push_back ({ (int) hits[k], hits[k + 1], (float) hits[k + 2] });
            auto [L, R] = vs::sampler::renderLoop (smp, loopHits, c.get ("bpm", 120), c.get ("loopBeats", 4), fs, c.get ("tail", 3), (float) c.get ("busGain", 0.85));
            fingerprintAudio (out, "", { L, R }, fs);
            return true;
        }
        if (op == "ensemble" || op == "ensemble-live")
        {
            // a score: parts [volume, pan], synth sounds, a recorded instrument (its one recording the input), notes of 11 numbers each
            vs::Ensemble e;
            e.prepare (fs);
            if (const auto* syn = c.find ("synths")) for (const auto& f : syn->items) e.addSynth (f.str);
            const auto rec = std::make_shared<const std::vector<float>> (in->l);
            e.addRecorded (c.text ("manifest"), [rec] (int i) -> std::shared_ptr<const std::vector<float>> { return i == 0 ? rec : nullptr; }, c.get ("trimDb", 0), c.text ("family"));
            const auto pv = nums (c, "parts");
            std::vector<vs::Ensemble::Part> parts;
            for (size_t k = 0; k + 1 < pv.size(); k += 2) parts.push_back ({ (float) pv[k], (float) pv[k + 1] });
            e.setParts (parts);
            const auto nv = nums (c, "notes");
            std::vector<vs::Ensemble::Note> notes;
            for (size_t k = 0; k + 10 < nv.size(); k += 11)
            {
                vs::Ensemble::Note n;
                n.time = nv[k]; n.dur = nv[k + 1]; n.midi = (int) nv[k + 2]; n.velocity = (float) nv[k + 3]; n.velocityEnd = (float) nv[k + 4];
                n.part = (int) nv[k + 5]; n.instrument = (int) nv[k + 6]; n.slurred = ((int) nv[k + 7] & 1) != 0; n.muted = ((int) nv[k + 7] & 2) != 0;
                n.technique = (vs::Ensemble::Technique) (int) nv[k + 8]; n.bendTo = (int) nv[k + 9]; n.bendAt = (float) nv[k + 10];
                notes.push_back (n);
            }
            if (op == "ensemble-live")
            {
                // live: scheduled on the clock, the clicks beside it, a stop part-way, in 128-frame blocks
                e.startLive();
                for (const auto& n : notes) e.schedule (n);
                const auto cv = nums (c, "clicks");
                for (size_t k = 0; k + 2 < cv.size(); k += 3) e.click (cv[k], cv[k + 1] != 0, (float) cv[k + 2]);
                const auto frames = (size_t) std::llround (c.get ("seconds", 3) * fs), stopAt = (size_t) std::llround (c.get ("cancel", 1e9) * fs);
                std::vector<float> L (frames), R (frames);
                bool stopped = false;
                for (size_t at = 0; at < frames; at += 128)
                {
                    if (! stopped && at >= stopAt) { e.cancel (c.get ("cancel", 0)); stopped = true; }
                    e.renderLive (L.data() + at, R.data() + at, (std::int64_t) at, (int) std::min<size_t> (128, frames - at));
                }
                fingerprintAudio (out, "", { L, R }, fs);
                return true;
            }
            std::vector<int> only;
            for (double x : nums (c, "only")) only.push_back ((int) x);
            auto [L, R] = e.render (notes, c.get ("normalize", 1) != 0, only);
            fingerprintAudio (out, "", { L, R }, fs);
            return true;
        }
        if (op == "soft-clip")
        {
            auto ch = copyOf (*in);
            const float gain = (float) c.get ("gain", 1);
            for (auto& x : ch) for (auto& v : x) v = vs::softClip (v * gain, (float) c.get ("knee", 0.7));
            fingerprintAudio (out, "", ch, fs);
            return true;
        }
        if (op == "trim-start")
        {
            const Channels ch = copyOf (*in);
            const auto p = constPointers (ch);
            for (double db : nums (c, "thresholds"))
                out.push_back ({ "at" + std::to_string ((int) -db),
                                 vs::channels::trimStart (p.data(), (int) ch.size(), (int) n, fs, std::pow (10.0, db / 20.0), c.get ("lead", 0.0)) });
            return true;
        }
        if (op == "loop-timing")
        {
            namespace lp = vs::noteedit::loop;
            const double bpm = c.get ("bpm", 120), L = c.get ("loopBeats", 4);
            const auto times = nums (c, "times");
            for (size_t i = 0; i < times.size(); ++i)
            {
                out.push_back ({ "beatAt" + std::to_string (i), lp::beatAt (times[i], 0.25, bpm, L) });
                for (int steps : { 2, 3, 4, 6 }) out.push_back ({ "snap" + std::to_string (steps) + "." + std::to_string (i), lp::snap (times[i], steps, L) });
                out.push_back ({ "grid" + std::to_string (i), lp::nextGridTime (times[i], 0.1, 60.0 / bpm / 4) });
            }
            const auto beats = nums (c, "beats");
            const auto due = lp::hitsBetween (beats.data(), nullptr, (int) beats.size(), c.get ("from", 0), c.get ("to", 4), 0.25, bpm, L);
            out.push_back ({ "due", (double) due.size() });
            for (size_t i = 0; i < due.size(); ++i) { out.push_back ({ "due" + std::to_string (i) + ".time", due[i].time }); out.push_back ({ "due" + std::to_string (i) + ".hit", (double) due[i].hit }); }
            const auto clicks = lp::clicksBetween (c.get ("from", 0), c.get ("to", 4), 0.25, bpm, 4);
            out.push_back ({ "clicks", (double) clicks.size() });
            for (size_t i = 0; i < clicks.size(); ++i) { out.push_back ({ "click" + std::to_string (i) + ".time", clicks[i].time }); out.push_back ({ "click" + std::to_string (i) + ".down", clicks[i].down ? 1.0 : 0.0 }); }
            return true;
        }

        // ---- live recordings
        if (op == "live-set")
        {
            vs::LiveSetAnalyzer a (fs);
            blocks (n, block, [&] (std::int64_t s, int k) { a.push (in->l.data() + s, stereo ? in->r.data() + s : nullptr, k); });
            vs::liveset::Options o;
            o.minSongSec = c.get ("minSong", 40);
            o.mergeGapSec = c.get ("mergeGap", 6);
            const auto set = a.finish (o);
            out.push_back ({ "seconds", (double) set.seconds });
            out.push_back ({ "judged", set.judged ? 1.0 : 0.0 });
            out.push_back ({ "threshold", set.threshold });
            out.push_back ({ "peak", set.peak });
            out.push_back ({ "songs", (double) set.songs.size() });
            for (size_t i = 0; i < set.songs.size(); ++i)
            {
                const auto& x = set.songs[i];
                const std::string p = "song" + std::to_string (i) + ".";
                out.push_back ({ p + "start", x.start });
                out.push_back ({ p + "end", x.end });
                out.push_back ({ p + "confidence", x.confidence });
                out.push_back ({ p + "level", x.level });
            }
            out.push_back ({ "gaps", (double) set.gaps.size() });
            for (size_t i = 0; i < set.gaps.size(); ++i) out.push_back ({ "gap" + std::to_string (i) + ".kind", (double) (int) set.gaps[i].kind });
            for (int k = 0; k < 5; ++k)
                out.push_back ({ std::string ("timeline.") + vs::liveset::kindName ((vs::liveset::Kind) k),
                                 (double) std::count (set.timeline.begin(), set.timeline.end(), (vs::liveset::Kind) k) });
            return true;
        }
        if (op == "live-ride")
        {
            vs::LevelRider r (fs, c.get ("target", -18), c.get ("range", 12));
            blocks (n, block, [&] (std::int64_t s, int k) { r.push (in->l.data() + s, stereo ? in->r.data() + s : nullptr, k); });
            out.push_back ({ "count", (double) r.track().size() });
            double sum = 0.0, peak = 0.0;
            for (float v : r.track()) { sum += std::abs ((double) v); peak = std::max (peak, std::abs ((double) v)); }
            out.push_back ({ "track.sum", sum });
            out.push_back ({ "track.peak", peak });
            out.push_back ({ "levelDb", r.levelDb() });
            return true;
        }
        if (op == "gain-track")
        {
            auto ch = copyOf (*in);
            std::vector<float> db;
            for (double v : nums (c, "db")) db.push_back ((float) v);
            const auto start = (std::int64_t) c.get ("start", 0);
            blocks (n, block, [&] (std::int64_t s, int k)
            {
                vs::mix::applyGainTrack (db.data(), (int) db.size(), c.get ("hop", 0.1), c.get ("offset", 0), fs, start + s,
                                         ch[0].data() + s, ch.size() > 1 ? ch[1].data() + s : nullptr, k);
            });
            fingerprintAudio (out, "", ch, fs);
            return true;
        }
        if (op == "live-route")
        {
            // four inputs: the signal's pair as the board, and again as the room
            const int delay = (int) c.get ("delay", 0);
            const int count = (int) n - delay;
            const float* raw[4] { in->l.data(), (stereo ? in->r : in->l).data(), in->l.data(), (stereo ? in->r : in->l).data() };
            Channels o (2, std::vector<float> ((size_t) std::max (0, count)));
            const auto main = nums (c, "main");
            const auto room = nums (c, "room");
            vs::channels::routeLive (raw, (int) c.get ("inputs", 4), count, delay, (int) main[0], (int) main[1], c.get ("mono", 0) != 0,
                                     room.empty() ? -1 : (int) room[0], room.empty() ? -1 : (int) room[1], c.get ("roomDb", -6), o[0].data(), o[1].data());
            fingerprintAudio (out, "", o, fs);
            return true;
        }
        if (op == "input-survey")
        {
            const Channels ch = copyOf (*in);
            vs::channels::InputSurvey sv ((int) ch.size());
            const int win = vs::channels::InputSurvey::windowLength (n, fs);
            for (int k = 0; k < vs::channels::InputSurvey::spots; ++k)
            {
                const auto at = vs::channels::InputSurvey::windowStart (k, n, fs);
                std::vector<const float*> p;
                for (const auto& x : ch) p.push_back (x.data() + at);
                sv.add (p.data(), (int) std::min<std::int64_t> (win, n - at));
            }
            for (int k = 0; k < (int) ch.size(); ++k)
            {
                out.push_back ({ "input" + std::to_string (k) + ".levelDb", sv.levelDb (k) });
                out.push_back ({ "input" + std::to_string (k) + ".corr", sv.nextCorr (k) });
                if (k + 1 < (int) ch.size()) out.push_back ({ "input" + std::to_string (k) + ".pairLevelDb", sv.pairLevelDb (k) });
            }
            return true;
        }
        if (op == "delay-between")
        {
            // the board hears the signal `lag` frames sooner than the room
            const int lag = (int) c.get ("lag", 0);
            const float* a = in->l.data() + lag;
            const float* b = in->l.data();
            out.push_back ({ "lag", (double) vs::timing::delayBetween (a, a, b, b, (int) n - lag, fs, c.get ("maxSec", 0.15)) });
            return true;
        }
        if (op == "peaks-overloads")
        {
            const Channels ch = copyOf (*in);
            const int nc = (int) ch.size();
            std::vector<float> inter ((size_t) n * (size_t) nc);
            for (std::int64_t i = 0; i < n; ++i) for (int k = 0; k < nc; ++k) inter[(size_t) i * (size_t) nc + (size_t) k] = ch[(size_t) k][(size_t) i];
            std::vector<float> peaks ((size_t) nc);
            std::vector<int> overloads ((size_t) nc);
            vs::channels::peaksAndOverloads (inter.data(), (int) n, nc, peaks.data(), overloads.data());
            for (int k = 0; k < nc; ++k)
            {
                out.push_back ({ "input" + std::to_string (k) + ".peak", (double) peaks[(size_t) k] });
                out.push_back ({ "input" + std::to_string (k) + ".overloads", (double) overloads[(size_t) k] });
            }
            return true;
        }
        if (op == "rumble")
        {
            auto ch = copyOf (*in);
            vs::BiquadChain f (vs::restore::rumbleSections (fs, true, c.get ("hz", 30), false), 2);
            for (int k = 0; k < (int) ch.size(); ++k) blocks (n, block, [&] (std::int64_t s, int len) { f.process (k, ch[(size_t) k].data() + s, len); });
            fingerprintAudio (out, "", ch, fs);
            return true;
        }

        // ---- restoration of record and tape transfers
        if (op == "restore-chain" || op == "restore-analysis")
        {
            const float* l = in->l.data();
            const float* r = stereo ? in->r.data() : in->l.data();
            if (op == "restore-chain")
            {
                // the noise profile learned from 20 frames, half a frame apart, from learnFrom seconds on
                const int N = vs::denoise::frameSize (fs);
                vs::NoiseProfileLearner learner (fs, N);
                const std::int64_t from = (std::int64_t) std::llround (c.get ("learnFrom", 0) * fs);
                for (int k = 0; k < 20 && from + k * (N / 2) + N <= n; ++k) learner.add (l + from + k * (N / 2), r + from + k * (N / 2));
                auto s = vs::restore::settingsFromJson (*vs::json::parse (c.text ("settings")));
                if (const auto prof = learner.profile()) s.denoise.profile = *prof;
                vs::restore::Chain chain (fs, s);
                std::vector<float> L, R;
                for (std::int64_t p = 0; p < n; p += block)
                {
                    const int m = (int) std::min<std::int64_t> (block, n - p);
                    const int got = chain.push (l + p, r + p, m);
                    L.insert (L.end(), chain.output (0).begin(), chain.output (0).begin() + got);
                    R.insert (R.end(), chain.output (1).begin(), chain.output (1).begin() + got);
                }
                const int got = chain.flush();
                L.insert (L.end(), chain.output (0).begin(), chain.output (0).begin() + got);
                R.insert (R.end(), chain.output (1).begin(), chain.output (1).begin() + got);
                double sumL = 0, sumR = 0;
                float peakL = 0, peakR = 0;
                for (size_t i = 0; i < L.size(); ++i) { sumL += std::abs (L[i]); sumR += std::abs (R[i]); peakL = std::max (peakL, std::abs (L[i])); peakR = std::max (peakR, std::abs (R[i])); }
                out.push_back ({ "length", (double) L.size() });
                out.push_back ({ "events", (double) chain.clicks().size() });
                out.push_back ({ "sumL", sumL });
                out.push_back ({ "sumR", sumR });
                out.push_back ({ "peakL", (double) peakL });
                out.push_back ({ "peakR", (double) peakR });
                return true;
            }
            vs::restore::RestoreAnalyzer a (fs, n);
            for (std::int64_t p = 0; p < n; p += block) a.push (l + p, r + p, (int) std::min<std::int64_t> (block, n - p));
            a.finish();
            out.push_back ({ "summary.peakDb", a.peakDb() });
            out.push_back ({ "summary.musicDb", a.musicDb().value_or (-200) });
            const auto hum = vs::restore::detectHum (a.lowLeft(), a.lowRight(), a.lowRate());
            out.push_back ({ "hum.found", hum.found ? 1.0 : 0.0 });
            out.push_back ({ "hum.hz", hum.hz });
            out.push_back ({ "hum.harmonics", (double) hum.harmonics.size() });
            const auto t = vs::restore::detectTuning (a.lowMid(), a.lowRate());
            out.push_back ({ "tuning.found", t.found ? 1.0 : 0.0 });
            out.push_back ({ "tuning.cents", t.cents });
            out.push_back ({ "wow.found", vs::restore::detectWow (a.lowMid(), a.lowRate()).found ? 1.0 : 0.0 });
            const auto tr = vs::restore::findTracksIn (a.lowMid(), a.lowRate(), 1.2, 3);
            out.push_back ({ "tracks.tracks", (double) tr.tracks.size() });
            out.push_back ({ "tracks.gapStart", tr.gaps.empty() ? -1.0 : tr.gaps[0].start });
            out.push_back ({ "tracks.gapEnd", tr.gaps.empty() ? -1.0 : tr.gaps[0].end });
            const auto spots = vs::restore::quietSpots (a.hopEnergy(), a.hopSize());
            out.push_back ({ "spots.spots", (double) spots.size() });
            std::vector<double> humHz;
            for (const auto& h : hum.harmonics) humHz.push_back (h.hz);
            vs::NoiseProfileLearner learner (fs, a.frameSize(), humHz);
            int taken = 0;
            for (auto at : spots) { if (at + a.frameSize() > n) continue; learner.add (l + at, r + at); if (++taken >= 300) break; }
            const auto prof = learner.profile();
            out.push_back ({ "noise.frames", (double) learner.framesKept() });
            out.push_back ({ "noise.profileDb", prof ? vs::restore::rounded (vs::denoise::profileDb (*prof, a.frameSize()), 1) : -200.0 });
            const auto wins = vs::restore::checkWindows (n, fs);
            vs::restore::ChannelCompare cc (fs);
            vs::restore::ClickCounter counter (fs);
            for (const auto& w : wins)
            {
                cc.add (l + w.at, r + w.at, std::min (w.length, (int) fs / 2));
                counter.add (l + w.at, r + w.at, w.length, w.at);
            }
            const auto ch = cc.result();
            out.push_back ({ "channels.corr", ch.corr });
            out.push_back ({ "channels.balanceDb", ch.balanceDb });
            out.push_back ({ "channels.delay", ch.delay });
            out.push_back ({ "channels.mono", ch.mono ? 1.0 : 0.0 });
            out.push_back ({ "clicks.perMinute", counter.result().perMinute[0] });
            vs::restore::LevelEnvelope env (fs);
            env.push (l, r, (int) n);
            const auto g = vs::restore::gapCandidates (env.levels(), env.hopSeconds());
            out.push_back ({ "envelope.levels", (double) env.levels().size() });
            out.push_back ({ "envelope.candidates", (double) g.cands.size() });
            out.push_back ({ "envelope.candidateAt", g.cands.empty() ? -1.0 : g.cands[0].at });
            return true;
        }

        // ---- measurement
        if (op == "file-analysis")
        {
            vs::analysis::Options o;
            o.bitDepth = (int) c.get ("bitDepth", 0);
            o.isFloat = c.get ("isFloat", 0) != 0;
            vs::FileAnalysis a;
            a.prepare (fs, in->channels, n, o);
            do blocks (n, block, [&] (std::int64_t s, int k) { a.process (in->l.data() + s, stereo ? in->r.data() + s : in->l.data() + s, k); });
            while (a.nextPass());
            const auto m = a.finish();
            for (int k = 0; k < numAnalysis; ++k) out.push_back ({ analysisNames[k], analysisValue (m, k) });
            static const char* const bandFields[] { "corr", "monoLossDb", "shareDb" };
            for (int b = 0; b < vs::analysis::numBands; ++b)
                for (int k = 0; k < 3; ++k)
                    out.push_back ({ "band" + std::to_string (b) + "." + bandFields[k], k == 0 ? m.band[b].corr : k == 1 ? m.band[b].monoLossDb : m.band[b].shareDb });
            const std::vector<double> lists[] { { m.timeline.begin(), m.timeline.end() }, { m.tpOvers.begin(), m.tpOvers.end() },
                                                { m.tpOverZero.begin(), m.tpOverZero.end() }, { m.clip.times.begin(), m.clip.times.end() },
                                                { m.low.outTimes.begin(), m.low.outTimes.end() } };
            static const char* const listNames[] { "timeline", "tpOvers", "tpOverZero", "clipTimes", "lowOut" };
            for (int l = 0; l < 5; ++l)
            {
                out.push_back ({ std::string (listNames[l]) + ".count", (double) lists[l].size() });
                for (size_t i = 0; i < lists[l].size(); ++i) out.push_back ({ std::string (listNames[l]) + "." + std::to_string (i), lists[l][i] });
            }
        }
        else if (op == "spectrum")
        {
            vs::SpectrumAnalyser::Options o;
            if (c.get ("webAudio", 0) != 0) o = vs::SpectrumAnalyser::webAudio ((int) c.get ("size", 2048), (float) c.get ("smoothing", 0.8));
            else
            {
                o.size = (int) c.get ("size", 4096);
                o.history = (int) c.get ("history", 8192);
                const int w = (int) c.get ("window", 0);
                o.window = w == 2 ? vs::SpectrumAnalyser::Window::blackman : w == 1 ? vs::SpectrumAnalyser::Window::hannPeriodic : vs::SpectrumAnalyser::Window::hannSymmetric;
                o.scale = (float) c.get ("scale", 1024);
                o.attack = (float) c.get ("attack", 0.5);
                o.release = (float) c.get ("release", 0.15);
                o.powerSmoothing = (float) c.get ("powerSmoothing", 0.04);
                o.smoothing = (float) c.get ("smoothing", 0);
            }
            vs::SpectrumAnalyser a;
            a.prepare (o);
            const bool update = c.text ("mode") == "update";
            blocks (n, block, [&] (std::int64_t s, int k) { a.push (in->l.data() + s, k); if (update) a.update(); else a.analyse(); });
            const auto picks = nums (c, "bins");
            arrayStats (out, "magnitude", a.magnitude().data(), a.bins(), picks);
            if (update)
            {
                arrayStats (out, "levels", a.levelsDb().data(), a.bins(), picks);
                arrayStats (out, "power", a.power().data(), a.bins(), picks);
                for (double hz : nums (c, "levelAt")) out.push_back ({ "levelAt" + std::to_string ((int) hz), (double) a.levelAt (hz, fs, 3.0f, 1000.0f) });
            }
            else arrayStats (out, "decibels", a.decibels().data(), a.bins(), picks);
        }
        else if (op == "welch")
        {
            const float* ch[2] { in->l.data(), stereo ? in->r.data() : nullptr };
            const int size = (int) c.get ("size", 4096);
            const auto starts = nums (c, "starts");
            vs::AveragedSpectrum s;
            if (starts.empty()) s = vs::welch (ch, in->channels, n, fs, size, (int) c.get ("maxSegments", 64));
            else
            {
                std::vector<std::int64_t> at;
                for (double v : starts) at.push_back ((std::int64_t) v);
                s = vs::welchAt (ch, in->channels, fs, size, at);
            }
            arrayStats (out, "power", s.power.data(), (int) s.power.size(), nums (c, "bins"));
        }
        else if (op == "tonal-balance")
        {
            // "lr": judged on the mid of both channels, as a song is
            const auto t = c.get ("lr", 0) != 0 && stereo ? vs::tonalBalance (in->l.data(), in->r.data(), n, fs)
                                                                    : vs::tonalBalance (in->l.data(), n, fs);
            for (int b = 0; b < vs::TonalBalance::numBands; ++b)
            {
                out.push_back ({ "level" + std::to_string (b), t.levelDb[b] });
                out.push_back ({ "rel" + std::to_string (b), t.relDb[b] });
            }
            out.push_back ({ "lows", t.lows });
            out.push_back ({ "mud", t.mud });
            out.push_back ({ "harsh", t.harsh });
            out.push_back ({ "top", t.top });
        }
        else if (op == "waveform")
        {
            vs::waveform::Overview::Options o;
            o.columns = (int) c.get ("columns", 16);
            o.stride = (int) c.get ("stride", 1);
            o.rms = c.get ("rms", 0) != 0;
            o.bands = c.get ("bands", 0) != 0;
            vs::waveform::Overview w;
            w.prepare (fs, n, o);
            blocks (n, block, [&] (std::int64_t s, int k) { w.process (in->l.data() + s, stereo ? in->r.data() + s : nullptr, k); });
            const std::vector<double> picks { 0, (double) (o.columns / 2), (double) (o.columns - 1) };
            auto stat = [&] (const char* name, const std::vector<float>& v) { arrayStats (out, name, v.data(), (int) v.size(), picks); };
            stat ("peak", w.peak());
            stat ("peakL", w.peakL());
            stat ("peakR", w.peakR());
            if (o.rms) stat ("rms", w.rms());
            if (o.bands) stat ("bands", w.bands());
            if (o.rms || o.bands) stat ("levelDb", w.levelDb());
        }
        else if (op == "minmax")
        {
            // a DAW's waveform picture: added a block at a time, read in equal stretches
            vs::waveform::MinMax mm;
            mm.reset (in->channels, (int) c.get ("size", 256));
            blocks (n, block, [&] (std::int64_t s, int k)
            {
                const float* ch[2] { in->l.data() + s, stereo ? in->r.data() + s : in->l.data() + s };
                mm.add (ch, in->channels, k);
            });
            const int columns = (int) c.get ("columns", 50);
            for (int ci = 0; ci < in->channels; ++ci)
                for (int col = 0; col < columns; ++col)
                {
                    const auto r = mm.range (ci, n * col / columns, n * (col + 1) / columns);
                    out.push_back ({ "c" + std::to_string (ci) + ".lo" + std::to_string (col), (double) r.lo });
                    out.push_back ({ "c" + std::to_string (ci) + ".hi" + std::to_string (col), (double) r.hi });
                }
            out.push_back ({ "peak", (double) mm.peak() });
        }
        else if (op == "block-peaks")
        {
            vs::waveform::BlockPeaks b ((int) c.get ("blockSize", 100));
            blocks (n, block, [&] (std::int64_t s, int k) { b.process (in->l.data() + s, k); });
            const auto peaks = b.peaks();
            arrayStats (out, "peaks", peaks.data(), (int) peaks.size(), {});
            const auto shape = vs::waveform::shape (peaks.data(), (int) peaks.size(), (int) c.get ("points", 200));
            const int pts = (int) shape.size();
            arrayStats (out, "shape", shape.data(), pts, { 0, (double) (pts / 2), (double) std::max (0, pts - 1) });
            const float* ch[2] { in->l.data(), stereo ? in->r.data() : nullptr };
            const auto px = vs::waveform::pixelPeaks (ch, in->channels, n, (int) c.get ("width", 64));
            arrayStats (out, "pixels", px.data(), (int) px.size(), {});
        }
        else if (op == "clip-runs")
        {
            const float* ch[2] { in->l.data(), stereo ? in->r.data() : nullptr };
            const double tol = vs::FlatRuns::tolerance ((int) c.get ("bitDepth", 0), c.get ("isFloat", 0) != 0);
            std::vector<vs::FlatRuns::Event> all;
            int runs = 0, longest = 0;
            for (int ci = 0; ci < in->channels; ++ci)
            {
                float peak = 0.0f;
                for (std::int64_t i = 0; i < n; ++i) peak = std::max (peak, std::abs (ch[ci][i]));
                if (peak < 0.5f) continue;
                vs::FlatRuns fr;
                fr.prepare (peak, tol, fs);
                fr.process (ch[ci], (int) n);
                fr.finish();
                runs += fr.runs();
                longest = std::max (longest, fr.longest());
                all.insert (all.end(), fr.events().begin(), fr.events().end());
            }
            const auto spots = vs::FlatRuns::merge (all);
            out.push_back ({ "runs", (double) runs });
            out.push_back ({ "longest", (double) longest });
            out.push_back ({ "spots", (double) spots.size() });
            for (size_t k = 0; k < spots.size(); ++k) out.push_back ({ "spot" + std::to_string (k), spots[k].start });
        }

        // ---- processing
        else if (op == "resample")
        {
            const double to = c.get ("to", 48000);
            vs::Resampler r (fs, to, in->channels);
            Channels res ((size_t) in->channels);
            auto take = [&] (int got) { for (int ci = 0; ci < in->channels; ++ci) res[(size_t) ci].insert (res[(size_t) ci].end(), r.output (ci), r.output (ci) + got); };
            blocks (n, block, [&] (std::int64_t s, int k)
            {
                const float* ch[2] { in->l.data() + s, stereo ? in->r.data() + s : nullptr };
                take (r.push (ch, k));
            });
            take (r.flush());
            out.push_back ({ "resampledLength", (double) vs::resampledLength ((int) n, fs, to) });
            fingerprintAudio (out, "", res, to);
        }
        else if (op == "live-resample")
        {
            // played live (a clip at another rate or speed): fixed steps fed a block at a time
            const double step = c.get ("step", 1.0);
            const int outBlock = (int) c.get ("block", 512);
            Channels res ((size_t) in->channels);
            std::vector<vs::LiveResampler> rs ((size_t) in->channels);
            for (auto& r : rs) r.prepare (std::max (1.0, step));
            out.push_back ({ "latency", (double) rs[0].latency() });
            std::int64_t at = 0;
            double owed = 0.0;
            while (true)
            {
                owed += outBlock * step;
                const int want = (int) owed;
                if (at + want > n) break;
                owed -= want;
                for (int ci = 0; ci < in->channels; ++ci)
                {
                    const float* src = (ci == 0 ? in->l.data() : in->r.data()) + at;
                    auto& o = res[(size_t) ci];
                    o.resize (o.size() + (size_t) outBlock);
                    rs[(size_t) ci].process (step, src, want, o.data() + o.size() - (size_t) outBlock, outBlock);
                }
                at += want;
            }
            fingerprintAudio (out, "", res, fs / step);
        }
        else if (op == "lpc")
        {
            // a lossless encoder's predictors: blocks of the first channel as 16-bit whole numbers, Tukey (0.5)
            const int size = (int) c.get ("size", 4096), maxOrder = (int) c.get ("order", 12);
            const auto w = vs::windows::tukey (size, 0.5);
            for (double t : { 0.0, 0.25, 0.5, 0.9 }) out.push_back ({ "tukey" + std::to_string ((int) (t * 100)), w[(size_t) (t * (size - 1))] });
            int b = 0;
            for (std::int64_t at = 0; at + size <= n && b < (int) c.get ("blocks", 3); at += size * 7, ++b)
            {
                std::vector<std::int32_t> x ((size_t) size);
                for (int i = 0; i < size; ++i) x[(size_t) i] = (std::int32_t) std::lround (in->l[(size_t) (at + i)] * 32767.0f);
                int count = 0;
                vs::lpc::blockPredictors (x.data(), size, w.data(), maxOrder, [&] (int order, const double* a, double err)
                {
                    const auto p = "b" + std::to_string (b) + ".o" + std::to_string (order);
                    out.push_back ({ p + ".err", err });
                    out.push_back ({ p + ".a1", a[1] });
                    out.push_back ({ p + ".last", a[order] });
                    count = order;
                });
                out.push_back ({ "b" + std::to_string (b) + ".orders", (double) count });
            }
        }
        else if (op == "levels")
        {
            using namespace vs::channels;
            const auto chans = copyOf (*in);
            const auto src = constPointers (chans);
            out.push_back ({ "rms", (double) rmsOf (in->l.data(), (int) n) });
            {
                std::vector<float> inter ((size_t) n * (size_t) in->channels);
                for (size_t i = 0; i < (size_t) n; ++i)
                    for (int c = 0; c < in->channels; ++c) inter[i * (size_t) in->channels + (size_t) c] = chans[(size_t) c][i];
                out.push_back ({ "pairDb", (double) vs::ampToDb (rmsOf (inter.data(), (int) n, in->channels, std::min (2, in->channels))) });
            }
            out.push_back ({ "silent", isNearlySilent (in->l.data(), (int) n) ? 1.0 : 0.0 });
            std::vector<float> quiet ((size_t) n, 0.0001f);
            out.push_back ({ "quietSilent", isNearlySilent (quiet.data(), (int) n) ? 1.0 : 0.0 });
            Channels mono (1, std::vector<float> ((size_t) n));
            monoAverage (src.data(), in->channels, (int) n, mono[0].data());
            fingerprintAudio (out, "mono", mono, fs);
            out.push_back ({ "gainDb", (double) gainToPeakDb (peakOf (src.data(), in->channels, (int) n), -0.3f) });
            // a gain given in dB (pr_apply_gain_db)
            auto gained = copyOf (*in);
            std::vector<float*> gp;
            for (auto& c : gained) gp.push_back (c.data());
            vs::mix::applyGain (vs::dbToGain (-6.5f), gp.data(), (int) gp.size(), (int) n);
            fingerprintAudio (out, "gained", gained, fs);
        }
        else if (op == "fracdelay")
        {
            auto ch = copyOf (*in);
            vs::FracDelay d (nums (c, "delays"));
            for (int ci = 0; ci < (int) ch.size(); ++ci)
                for (std::int64_t s = 0; s < n; s += block) d.process (ci, ch[(size_t) ci].data() + s, (int) std::min<std::int64_t> (block, n - s));
            out.push_back ({ "latency", (double) d.latency() });
            fingerprintAudio (out, "", ch, fs);
        }
        else if (op == "decimate")
        {
            const int factor = (int) c.get ("factor", 2);
            vs::Decimator d (fs, factor);
            std::vector<float> res, buf ((size_t) d.maxOutput (block));
            blocks (n, block, [&] (std::int64_t s, int k) { const int got = d.push (in->l.data() + s, k, buf.data()); res.insert (res.end(), buf.begin(), buf.begin() + got); });
            fingerprintAudio (out, "", { res }, fs / factor);
        }
        else if (op == "quantize")
        {
            const int bits = (int) c.get ("bits", 16);
            const int mode = (int) c.get ("mode", 0);
            vs::Quantizer q (bits, mode == 1 ? vs::Quantizer::Dither::always : mode == 2 ? vs::Quantizer::Dither::never : vs::Quantizer::Dither::automatic,
                             (std::uint32_t) c.get ("seed", 1));
            const auto ch = copyOf (*in);
            const auto src = constPointers (ch);
            std::vector<std::vector<std::int32_t>> ints ((size_t) in->channels, std::vector<std::int32_t> ((size_t) n));
            for (std::int64_t s = 0; s < n; s += block)
            {
                const int k = (int) std::min<std::int64_t> (block, n - s);
                const float* inp[2] { src[0] + s, in->channels > 1 ? src[1] + s : nullptr };
                std::int32_t* o[2] { ints[0].data() + s, in->channels > 1 ? ints[1].data() + s : nullptr };
                q.process (inp, in->channels, k, o);
            }
            double sum = 0.0, peak = 0.0;
            std::uint32_t h = 2166136261u;
            for (const auto& ci : ints)
                for (auto v : ci)
                {
                    sum += std::abs ((double) v);
                    peak = std::max (peak, std::abs ((double) v));
                    for (int k = 0; k < 4; ++k) { h ^= ((std::uint32_t) v >> (8 * k)) & 0xffu; h *= 16777619u; }
                }
            out.push_back ({ "dithering", q.isDithering() ? 1.0 : 0.0 });
            out.push_back ({ "onGrid", vs::Quantizer::onGrid (src.data(), in->channels, (int) n, bits) ? 1.0 : 0.0 });
            out.push_back ({ "sum", sum });
            out.push_back ({ "peak", peak });
            out.push_back ({ "hash", hex (h) });
        }
        else if (op == "fades")
        {
            using namespace vs::channels;
            auto ch = copyOf (*in);
            auto p = pointers (ch);
            const auto curve = (FadeCurve) (int) c.get ("curve", 0);
            const auto kind = c.text ("kind");
            if (kind == "seconds") fades (p.data(), (int) p.size(), (int) n, fs, c.get ("in", 0), c.get ("out", 0), curve);
            else if (kind == "samples") fadeSamples (p.data(), (int) p.size(), (int) n, (int) c.get ("in", 0), (int) c.get ("out", 0), curve, (FadePoint) (int) c.get ("point", 0));
            else
            {
                const int len = (int) c.get ("length", 1000);
                Channels into, from;
                for (auto& x : ch) { into.emplace_back (x.begin(), x.begin() + len); from.emplace_back (x.begin() + len, x.begin() + 2 * len); }
                auto pi = pointers (into);
                auto pf = constPointers (from);
                crossfade (pi.data(), pf.data(), (int) into.size(), len, curve, (FadePoint) (int) c.get ("point", 0));
                ch = into;
            }
            fingerprintAudio (out, "", ch, fs);
        }
        else if (op == "channels")
        {
            using namespace vs::channels;
            const auto ch = copyOf (*in);
            const auto src = constPointers (ch);
            static const char* const maps[] { "keep", "left", "right", "mono", "stereo" };
            for (int m = 0; m < 5; ++m)
            {
                const int nOut = mappedChannels ((Map) m, in->channels);
                Channels o ((size_t) nOut, std::vector<float> ((size_t) n));
                auto po = pointers (o);
                map ((Map) m, src.data(), in->channels, (int) n, po.data());
                out.push_back ({ std::string (maps[m]) + ".channels", (double) nOut });
                fingerprintAudio (out, maps[m], o, fs);
            }
            out.push_back ({ "peakOf", (double) peakOf (src.data(), in->channels, (int) n) });
            const auto t = nums (c, "trim");
            for (size_t k = 0; k + 1 < t.size(); k += 2)
            {
                const auto r = trimRange ((int) n, fs, t[k], t[k + 1]);
                out.push_back ({ "trim" + std::to_string (k / 2) + ".first", (double) r.first });
                out.push_back ({ "trim" + std::to_string (k / 2) + ".last", (double) r.last });
            }
            for (int mode = 1; mode <= 2; ++mode)
            {
                auto x = copyOf (*in);
                auto px = pointers (x);
                const auto r = normalize (px.data(), in->channels, (int) n, fs, (Normalize) mode);
                const std::string p = mode == 1 ? "normalizePeak" : "normalizeLufs";
                out.push_back ({ p + ".gainDb", r.gainDb });
                out.push_back ({ p + ".outcome", (double) r.outcome });
                out.push_back ({ p + ".measuredLufs", (double) r.lufs });
                out.push_back ({ p + ".reachedLufs", r.reachedLufs });
                fingerprintAudio (out, p, x, fs);
            }
        }
        else if (op == "devices")
        {
            const auto freqs = nums (c, "freqs");
            for (int d = 0; d < (int) vs::device::devices().size(); ++d)
            {
                vs::DeviceSim sim;
                sim.prepare (fs);
                sim.setDevice (d);
                auto ch = copyOf (*in);
                inBlocks (ch, block, [&] (float** p, int, int k) { sim.process (p[0], p[1], k); });
                const std::string id = vs::device::devices()[(size_t) d].id;
                fingerprintAudio (out, id, ch, fs);
                for (double f : freqs) out.push_back ({ id + ".magnitude" + std::to_string ((int) f), sim.magnitudeDb (f) });
            }
        }
        else if (op == "vocal-eq")
        {
            vs::VocalEq eq;
            eq.prepare (fs);
            vs::VocalEq::Settings s;
            s.lowCutHz = (float) c.get ("lowCutHz", 20); s.lowDb = (float) c.get ("lowDb", 0); s.bodyDb = (float) c.get ("bodyDb", 0);
            s.presenceDb = (float) c.get ("presenceDb", 0); s.airDb = (float) c.get ("airDb", 0);
            eq.setSettings (s);
            auto ch = copyOf (*in);
            inBlocks (ch, block, [&] (float** p, int nc, int k) { eq.process (p, nc, k); });
            fingerprintAudio (out, "", ch, fs);
            for (double f : nums (c, "freqs")) out.push_back ({ "magnitude" + std::to_string ((int) f), eq.magnitudeDb (f) });
        }
        else if (op == "ab")
        {
            vs::AbCompare ab;
            ab.prepare (fs, block, (int) c.get ("latency", 0));
            ab.setHearOriginal (true);
            Channels res (2);
            std::vector<float> pl ((size_t) block), pr ((size_t) block);
            const std::int64_t half = n / 2;
            blocks (n, block, [&] (std::int64_t s, int k)
            {
                if (s >= half) ab.setHearOriginal (false);
                const float* r = stereo ? in->r.data() + s : in->l.data() + s;
                ab.takeOriginal (in->l.data() + s, r, k);
                for (int i = 0; i < k; ++i) { pl[(size_t) i] = in->l[(size_t) (s + i)] * 0.5f; pr[(size_t) i] = r[i] * 0.5f; }
                ab.mix (pl.data(), pr.data(), k);
                res[0].insert (res[0].end(), pl.begin(), pl.begin() + k);
                res[1].insert (res[1].end(), pr.begin(), pr.begin() + k);
            });
            out.push_back ({ "matchDb", (double) ab.matchGainDb() });
            fingerprintAudio (out, "", res, fs);
        }

        // ---- the effects: each one over the input in blocks (stereo out)
        else if (op == "effect" || op == "vocoder")   // vocoder: the pitch shifter, whose single loudest sample has its own tolerance
        {
            const std::string fx = c.text ("fx");
            Channels res (2, std::vector<float> ((size_t) n, 0.0f));
            for (std::int64_t i = 0; i < n; ++i) { res[0][(size_t) i] = in->l[(size_t) i]; res[1][(size_t) i] = stereo ? in->r[(size_t) i] : in->l[(size_t) i]; }
            vs::Chorus chorus; vs::Phaser phaser; vs::EqBand band; vs::PitchShift pitch; vs::Compressor comp; vs::Space space;
            vs::ReverbEngine reverb; vs::Ramp<false> mixAmount;
            std::vector<float> wl ((size_t) block), wr ((size_t) block);
            if (fx == "chorus") { chorus.prepare (fs); chorus.setSettings ({ (float) c.get ("depthMs", 3), (float) c.get ("speedHz", 1), (float) c.get ("width", 0.5), (float) c.get ("mix", 0.5) }); }
            else if (fx == "phaser") { phaser.prepare (fs); phaser.setSettings ({ (float) c.get ("depth", 5), (float) c.get ("rate", 0.4), (float) c.get ("feedback", 0.7) }); }
            else if (fx == "filter")
            {
                band.prepare (fs);
                vs::EqBand::Settings b; b.type = (int) c.get ("type", vs::EqBand::highCut); b.freq = (float) c.get ("hz", 1000); b.q = (float) c.get ("q", 0.7071); b.slope = (int) c.get ("slope", 0);
                band.setTarget (b);
            }
            else if (fx == "pitch") { pitch.prepare (fs, 2, block); pitch.setSemitones ((float) c.get ("semitones", 12)); out.push_back ({ "latency", (double) pitch.latency() }); }
            else if (fx == "comp")
            {
                comp.prepare (fs);
                comp.setDetail ({ (float) c.get ("threshold", -20), (float) c.get ("ratio", 4), (float) c.get ("attackMs", 5), (float) c.get ("releaseMs", 100), (float) c.get ("makeup", 0), c.get ("rms", 0) != 0 });
            }
            else if (fx == "delay")
            {
                space.prepare ({ fs, (std::uint32_t) block, 2u });
                space.setParams (0.0f, 0.5f, (float) c.get ("amount", 0.4), vs::Space::delaySeconds ((int) c.get ("time", vs::Space::eighth), c.get ("bpm", 120)), (float) c.get ("feedback", 0.35));
            }
            else if (fx == "reverb")
            {
                reverb.prepare (fs, block);
                vs::ReverbEngine::Settings rs; rs.mode = (int) c.get ("mode", vs::ReverbEngine::hall); rs.decaySec = (float) c.get ("decay", 2.0);
                reverb.setSettings (rs);
                mixAmount.reset (fs, 0.05); mixAmount.setCurrentAndTarget ((float) c.get ("mix", 0.3));
            }
            blocks (n, block, [&] (std::int64_t s, int k)
            {
                float* ch[2] { res[0].data() + s, res[1].data() + s };
                if (fx == "chorus") chorus.process (ch, 2, k);
                else if (fx == "phaser") phaser.process (ch, 2, k);
                else if (fx == "filter") band.process (ch, 2, 0, k);
                else if (fx == "pitch") pitch.process (ch, 2, k);
                else if (fx == "comp") comp.process (ch, 2, k);
                else if (fx == "delay") space.process (ch, k, true);
                else if (fx == "reverb")
                {
                    reverb.process (ch[0], ch[1], wl.data(), wr.data(), k);
                    vs::mix::sendMix (mixAmount, ch, 2, wl.data(), wr.data(), k);
                }
            });
            fingerprintAudio (out, "", res, fs);
        }

        // ---- the instruments: a fixed phrase of notes, rendered in blocks
        else if (op == "instrument")
        {
            const std::string what = c.text ("instrument");
            const int len = (int) (c.get ("seconds", 3) * fs);
            Channels res (2, std::vector<float> ((size_t) len, 0.0f));
            vs::Synth synth; vs::Sampler sampler;
            struct Ev { int at; int note; float vel; bool on; };
            const int beat = (int) (0.25 * fs);
            const std::vector<Ev> phrase { { 0, 48, 0.9f, true }, { 0, 55, 0.7f, true }, { beat, 60, 0.8f, true }, { 2 * beat, 60, 0, false },
                                           { 3 * beat, 64, 0.6f, true }, { 4 * beat, 48, 0, false }, { 4 * beat, 55, 0, false }, { 6 * beat, 64, 0, false },
                                           { 6 * beat, 36, 1.0f, true }, { 7 * beat, 36, 0, false } };
            if (what == "synth")
            {
                synth.prepare (fs);
                vs::Synth::Settings st;
                st.osc[0].wave = vs::Oscillator::Wave::sawUp; st.osc[0].unison = 3; st.osc[0].detuneCents = 12;
                st.osc[1] = st.osc[0]; st.osc[1].wave = vs::Oscillator::Wave::square; st.osc[1].semitones = -12; st.osc[1].levelDb = -10; st.osc[1].unison = 1;
                st.filter.hz = 1200; st.filter.resonance = 1.5f; st.filter.envSemitones = 24; st.filter.keyTrack = 0.5f;
                st.lfo[0] = { vs::Oscillator::Wave::sine, 5.0f, 0.15f, vs::Synth::LfoTarget::pitch };
                synth.setSettings (st);
            }
            else
            {
                sampler.prepare (fs);
                vs::Sampler::Sound snd;
                snd.left.assign (in->l.begin(), in->l.begin() + std::min<std::int64_t> (n, (std::int64_t) fs));
                if (stereo) snd.right.assign (in->r.begin(), in->r.begin() + std::min<std::int64_t> (n, (std::int64_t) fs));
                snd.sampleRate = fs; snd.rootNote = 60; snd.lowNote = 30; snd.highNote = 90; snd.oneShot = false; snd.pan = 0.25f;
                sampler.addSound (std::move (snd));
            }
            size_t next = 0;
            blocks (len, block, [&] (std::int64_t s, int k)
            {
                for (int i = 0; i < k; )
                {
                    while (next < phrase.size() && phrase[next].at <= s + i)
                    {
                        const auto& e = phrase[next++];
                        if (what == "synth") { if (e.on) synth.noteOn (e.note, e.vel); else synth.noteOff (e.note); }
                        else { if (e.on) sampler.noteOn (e.note, e.vel); else sampler.noteOff (e.note); }
                    }
                    const int until = next < phrase.size() ? (int) std::min<std::int64_t> (k, phrase[next].at - s) : k;
                    const int m = std::max (1, until - i);
                    if (what == "synth") synth.render (res[0].data() + s + i, res[1].data() + s + i, m);
                    else sampler.render (res[0].data() + s + i, res[1].data() + s + i, m);
                    i += m;
                }
            });
            fingerprintAudio (out, "", res, fs);
        }

        // ---- music
        else if (op == "music")
        {
            using namespace vs::music;
            for (int m = 0; m < 128; ++m) out.push_back ({ "name" + std::to_string (m), noteName (m, true) });
            out.push_back ({ "name-1", noteName (-1, true) });
            for (int letter = 0; letter < 7; ++letter)
                for (int acc = -1; acc <= 1; ++acc)
                    for (int minor = 0; minor < 2; ++minor)
                    {
                        const Key k { note (letter, acc), minor ? Mode::minor : Mode::major };
                        const auto id = noteText (note (letter, acc)) + (minor ? "m" : "");
                        out.push_back ({ id + ".name", keyName (k) });
                        out.push_back ({ id + ".signature", (double) signature (k) });
                        std::string scale;
                        for (auto nn : scaleNotes (k)) scale += (scale.empty() ? "" : " ") + spelled (nn);
                        out.push_back ({ id + ".scale", scale });
                        out.push_back ({ id + ".midi61", noteName (61, k, true) });
                    }
            for (int pc = 0; pc < 12; ++pc)
            {
                const auto p = "pc" + std::to_string (pc);
                out.push_back ({ p + ".plain", spelled (plainNote (pc)) });
                std::string all;
                for (auto s : spellings (pc)) all += (all.empty() ? "" : " ") + spelled (s);
                out.push_back ({ p + ".spellings", all });
                out.push_back ({ p + ".sharp", spelled (spellNote (pc, nullptr, 1)) });
                out.push_back ({ p + ".flat", spelled (spellNote (pc, nullptr, -1)) });
                out.push_back ({ p + ".inF#", spelled (inKey (pc, note (3, 1))) });
                out.push_back ({ p + ".inDb", spelled (inKey (pc, note (1, -1))) });
            }
            // keys by their signature, and notes spelled in them on their way up, down or neither
            for (int f = -7; f <= 7; ++f)
                for (int minor = 0; minor < 2; ++minor)
                {
                    const auto mode = minor ? Mode::minor : Mode::major;
                    const auto id = "fifths" + std::to_string (f) + (minor ? "m" : "");
                    out.push_back ({ id + ".key", keyName (keyFromFifths (f, mode)) });
                    std::string sig;
                    for (int l = 0; l < 7; ++l) sig += std::to_string (signatureAlter (l, f)) + (l < 6 ? " " : "");
                    out.push_back ({ id + ".signature", sig });
                    out.push_back ({ id + ".written2", (double) transposeFifths (f, 2) });
                    out.push_back ({ id + ".written9", (double) transposeFifths (f, 9) });
                    for (int dir = -1; dir <= 1; ++dir)
                    {
                        std::string line;
                        for (int pc = 0; pc < 12; ++pc) line += (pc ? " " : "") + spelled (spellMoving (pc, f, mode, dir));
                        out.push_back ({ id + ".moving" + std::to_string (dir), line });
                    }
                }
            for (const auto& t : c.find ("parse")->items)
            {
                const auto nn = parseNote (t.str);
                out.push_back ({ "note:" + t.str, nn ? spelled (*nn) : std::string ("-") });
                const auto k = parseKey (t.str);
                out.push_back ({ "key:" + t.str, k ? keyName (*k) : std::string ("-") });
            }
            for (double hz : nums (c, "hz")) out.push_back ({ "hzToMidi" + std::to_string ((int) hz), hzToMidi (hz, 440.0) });
            for (double m : nums (c, "midi")) out.push_back ({ "midiToHz" + std::to_string ((int) m), midiToHz (m, 442.0) });
            for (int d = 27; d <= 87; ++d)
            {
                const char* g = gmDrumName (d);
                out.push_back ({ "drum" + std::to_string (d), std::string (g != nullptr ? g : "") });
                out.push_back ({ "pad" + std::to_string (d), (double) padForNote (d) });
            }
            for (int letter = 0; letter < 7; ++letter)
            {
                for (int pc = 0; pc < 12; ++pc)
                    out.push_back ({ "onLetter." + std::to_string (letter) + "." + std::to_string (pc), spelled (onLetter (letter, pc)) });
                for (int acc = -2; acc <= 2; ++acc)
                    out.push_back ({ "soundsAs." + std::to_string (letter) + "." + std::to_string (acc), soundsAs (note (letter, acc)) });
            }
            std::string major, minor;
            for (auto k : majorKeys) major += (major.empty() ? "" : " ") + std::string (k);
            for (auto k : minorKeys) minor += (minor.empty() ? "" : " ") + std::string (k);
            out.push_back ({ "majorKeys", major });
            out.push_back ({ "minorKeys", minor });
        }
        else if (op == "meter")
        {
            using namespace vs::metronome;
            const auto tops = nums (c, "tops"), bottoms = nums (c, "bottoms");
            for (double t : tops)
                for (double b : bottoms)
                {
                    const int top = (int) t, bottom = (int) b;
                    const auto m = std::to_string (top) + "/" + std::to_string (bottom);
                    std::string options;
                    for (const auto& g : groupingOptions (top, bottom)) options += (options.empty() ? "" : " ") + joined (g, "+");
                    out.push_back ({ "options." + m, options });
                    const auto g = defaultGroups (top, bottom);
                    out.push_back ({ "groups." + m, joined (g, "+") });
                    out.push_back ({ "accents." + m, joined (defaultAccents (g), " ") });
                    std::string map;
                    for (const auto& place : groupMap (g)) map += (map.empty() ? "" : " ") + std::to_string (place.group) + (place.start ? "s" : "");
                    out.push_back ({ "map." + m, map });
                    std::string units;
                    for (const auto& u : unitOptions (g, bottom)) units += (units.empty() ? "" : ", ") + std::to_string (u.units) + " " + u.name;
                    out.push_back ({ "units." + m, units });
                }
            const auto parse = c.find ("parse");
            for (size_t i = 0; parse != nullptr && i < parse->items.size(); ++i)
            {
                const auto& item = parse->items[i];
                const auto g = parseGroups (item.items.at (0).str, (int) item.items.at (1).num);
                out.push_back ({ "parse" + std::to_string (i), g ? joined (*g, "+") : std::string ("-") });
            }
            for (int units = 1; units <= 12; ++units)
                for (int bottom : { 1, 2, 4, 8, 16, 32, 3 })
                    out.push_back ({ "noteValue." + std::to_string (units) + "/" + std::to_string (bottom), noteValueName (units, bottom) });
            const auto swings = nums (c, "swings");
            for (const char* id : { "none", "8", "3", "16", "5", "6", "x" })
                for (size_t k = 0; k < swings.size(); ++k)
                {
                    const auto f = subFractions (id, swings[k]);
                    const auto name = std::string ("sub.") + id + "." + std::to_string (k);
                    out.push_back ({ name + ".count", (double) f.size() });
                    for (size_t i = 0; i < f.size(); ++i) out.push_back ({ name + ".f" + std::to_string (i), f[i] });
                }
            const auto bpms = nums (c, "bpms");
            for (size_t k = 0; k < bpms.size(); ++k) out.push_back ({ "tempoName" + std::to_string (k), std::string (tempoName (bpms[k])) });
            // settings objects mended (cleanSettings), as sd_clean_settings reads and writes them
            const auto clean = c.find ("clean");
            for (size_t i = 0; clean != nullptr && i < clean->items.size(); ++i)
            {
                const auto& item = clean->items[i];
                std::vector<double> v;
                for (const auto& x : item.find ("s")->items) v.push_back (x.num);
                auto r = [&] (double x) { return std::isnan (x) ? 0 : (int) roundHalfUp (x); };
                MetronomeSettings m;
                m.bpm = v[0]; m.top = r (v[1]); m.bottom = r (v[2]); m.units = r (v[3]); m.swing = v[4]; m.randomMute = v[5];
                m.poly = { v[6] != 0, r (v[7]) };
                m.gap = { v[8] != 0, r (v[9]), r (v[10]) };
                m.trainer.mode = v[11] == 1 ? TrainerMode::steps : v[11] == 2 ? TrainerMode::ramp : TrainerMode::off;
                m.trainer.from = v[12]; m.trainer.step = v[13]; m.trainer.every = v[14]; m.trainer.to = v[15];
                m.trainer.loop = v[16] != 0; m.trainer.minutes = v[17];
                if (const auto* g = item.find ("groups")) { m.groups.clear(); for (const auto& x : g->items) m.groups.push_back ((int) x.num); }
                if (const auto* a = item.find ("accents")) { m.accents.clear(); for (const auto& x : a->items) m.accents.push_back ((int) x.num); }
                m.sub = item.text ("sub");
                m = cleanSettings (m);
                const auto p = "clean" + std::to_string (i) + ".";
                const double mode = m.trainer.mode == TrainerMode::steps ? 1 : m.trainer.mode == TrainerMode::ramp ? 2 : 0;
                const double w[] { m.bpm, (double) m.top, (double) m.bottom, (double) m.units, m.swing, m.randomMute,
                                   m.poly.on ? 1.0 : 0.0, (double) m.poly.n, m.gap.on ? 1.0 : 0.0, (double) m.gap.play, (double) m.gap.mute,
                                   mode, m.trainer.from, m.trainer.step, m.trainer.every, m.trainer.to, m.trainer.loop ? 1.0 : 0.0, m.trainer.minutes };
                for (int k = 0; k < 18; ++k) out.push_back ({ p + "v" + std::to_string (k), w[k] });
                out.push_back ({ p + "groups", joined (m.groups, "+") });
                out.push_back ({ p + "accents", joined (m.accents, " ") });
                out.push_back ({ p + "sub", m.sub });
            }
        }
        else if (op == "laws")
        {
            // the mixer's laws: pan, the volume fader, fade shapes, automation curves, and the ranges and axes products draw with
            // (results named by each value's place in its list)
            const auto pans = nums (c, "pans"), positions = nums (c, "positions"), dbs = nums (c, "dbs"), ts = nums (c, "ts"),
                       curves = nums (c, "curves"), xs = nums (c, "xs"), bpms = nums (c, "bpms"), hzs = nums (c, "hzs"), rates = nums (c, "rates");
            auto at = [] (size_t i) { return std::to_string (i); };
            static const char* const panLaws[] { "linear", "3dB", "2.5dB", "4.5dB", "6dB" };
            for (int law = 0; law < 5; ++law)
                for (size_t i = 0; i < pans.size(); ++i)
                {
                    const auto g = vs::mix::panGains (0.8f, (float) pans[i], (vs::mix::PanLaw) law);
                    const auto name = std::string ("pan.") + panLaws[law] + "." + at (i);
                    out.push_back ({ name + ".l", (double) g.left });
                    out.push_back ({ name + ".r", (double) g.right });
                }
            for (size_t i = 0; i < positions.size(); ++i)
            {
                out.push_back ({ "fader.pos" + at (i) + ".db", (double) vs::meters::faderPositionToDb ((float) positions[i]) });
                out.push_back ({ "fader.pos" + at (i) + ".gain", (double) vs::meters::faderPositionToGain ((float) positions[i]) });
                out.push_back ({ "amp.pos" + at (i) + ".db", (double) vs::ampToDb ((float) positions[i]) });
            }
            for (size_t i = 0; i < dbs.size(); ++i)
            {
                out.push_back ({ "fader.db" + at (i) + ".pos", (double) vs::meters::dbToFaderPosition ((float) dbs[i]) });
                out.push_back ({ "fader.db" + at (i) + ".fromGain", (double) vs::meters::gainToFaderPosition (vs::dbToGain ((float) dbs[i])) });
            }
            using vs::channels::FadeCurve;
            for (int curve = 0; curve < 5; ++curve)
                for (size_t i = 0; i < ts.size(); ++i)
                {
                    const auto name = "fade." + std::to_string (curve) + "." + at (i);
                    out.push_back ({ name + ".gain", vs::channels::fadeGain ((FadeCurve) curve, ts[i]) });
                    out.push_back ({ name + ".out", vs::channels::fadeOutGain ((FadeCurve) curve, ts[i]) });
                    out.push_back ({ name + ".float", (double) vs::channels::fadeGainFloat ((FadeCurve) curve, ts[i]) });
                }
            for (size_t i = 0; i < ts.size(); ++i)
            {
                const auto g = vs::channels::crossfadeGains ((float) ts[i]);
                out.push_back ({ "xfade." + at (i) + ".first", (double) g.first });
                out.push_back ({ "xfade." + at (i) + ".second", (double) g.second });
            }
            for (size_t k = 0; k < curves.size(); ++k)
                for (size_t i = 0; i < xs.size(); ++i)
                {
                    out.push_back ({ "curve.up." + at (k) + "." + at (i), (double) vs::curve::valueAt (xs[i], 0.0, 0.2f, (float) curves[k], 1.0, 0.9f) });
                    out.push_back ({ "curve.down." + at (k) + "." + at (i), (double) vs::curve::valueAt (xs[i], 0.0, 0.9f, (float) curves[k], 1.0, 0.2f) });
                }
            out.push_back ({ "tempo.min", vs::tempo::minBpm });
            out.push_back ({ "tempo.max", vs::tempo::maxBpm });
            for (size_t i = 0; i < bpms.size(); ++i)
            {
                out.push_back ({ "tempo.clamp" + at (i), vs::tempo::clampTempo (bpms[i]) });
                out.push_back ({ "tempo.is" + at (i), vs::tempo::isTempo (bpms[i]) ? 1.0 : 0.0 });
            }
            for (size_t i = 0; i < hzs.size(); ++i) out.push_back ({ "axis.hz" + at (i), (double) vs::axis::logPosition ((float) hzs[i]) });
            for (size_t i = 0; i < positions.size(); ++i) out.push_back ({ "axis.at" + at (i), (double) vs::axis::logHz ((float) positions[i]) });
            const auto playback = nums (c, "playback");   // lufs, peak, ref, up in fours
            for (size_t i = 0; i + 3 < playback.size(); i += 4)
                out.push_back ({ "playback" + at (i / 4), vs::loudness::playbackGainDb (playback[i], playback[i + 1], playback[i + 2], playback[i + 3] != 0) });
            for (size_t i = 0; i < rates.size(); ++i)
            {
                const auto w = vs::TunerPitch::window (rates[i]);
                out.push_back ({ "tuner.stride" + at (i), (double) w.stride });
                out.push_back ({ "tuner.n" + at (i), (double) w.n });
            }
        }
        else if (op == "downsample")
        {
            for (double stride : nums (c, "strides"))
            {
                const auto y = vs::boxDownsample (in->l.data(), (int) n, (int) stride);
                const auto p = "stride" + std::to_string ((int) stride);
                out.push_back ({ p + ".length", (double) y.size() });
                double sum = 0.0;
                for (float v : y) sum += std::abs ((double) v);
                out.push_back ({ p + ".sum", sum });
                for (double at : nums (c, "at"))
                    if ((size_t) at < y.size()) out.push_back ({ p + ".at" + std::to_string ((int) at), (double) y[(size_t) at] });
            }
        }
        else if (op == "dsd")
        {
            const std::string kind = c.text ("kind");
            std::vector<std::vector<std::uint8_t>> bits { dsdBits (in->l, kind) };
            if (stereo) bits.push_back (dsdBits (in->r, kind));
            vs::dsd::Decoder d (fs, (int) bits.size());
            out.push_back ({ "rate", d.ok() ? d.outputSampleRate() : 0.0 });
            Channels pcm (bits.size());
            const int len = (int) bits[0].size();
            for (int s = 0; s < len; s += block)
            {
                const int k = std::min (block, len - s);
                std::vector<const std::uint8_t*> p;
                for (auto& b : bits) p.push_back (b.data() + s);
                const int made = d.push (p.data(), k);
                for (size_t ch = 0; ch < bits.size(); ++ch) pcm[ch].insert (pcm[ch].end(), d.output ((int) ch), d.output ((int) ch) + made);
            }
            fingerprintAudio (out, "", pcm, d.ok() ? d.outputSampleRate() : 88200.0);
            for (double at : nums (c, "at"))
                if ((size_t) at < pcm[0].size()) out.push_back ({ "at" + std::to_string ((int) at), (double) pcm[0][(size_t) at] });
        }
        else if (op == "limiter")
        {
            vs::TruePeakLimiter lim;
            lim.prepare (fs, 4096);
            lim.setCeilingDb ((float) c.get ("ceiling", -1));
            if (c.find ("release") != nullptr) lim.setReleaseMs ((float) c.get ("release", 80), fs);
            out.push_back ({ "latency", (double) lim.getLatency() });
            auto ch = copyOf (*in);
            inBlocks (ch, block, [&] (float** p, int nc, int k)
            {
                for (int s = 0; s < k; s += 4096)
                {
                    float* q[2] { p[0] + s, nc > 1 ? p[1] + s : nullptr };
                    juce::dsp::AudioBlock<float> b (q, (size_t) nc, (size_t) std::min (4096, k - s));
                    lim.process (b);
                }
            });
            fingerprintAudio (out, "", ch, fs);
            vs::TruePeakMeter tp;
            tp.prepare ((int) ch.size(), 4096);
            for (size_t s = 0; s < ch[0].size(); s += 4096)
            {
                const float* q[2] { ch[0].data() + s, ch.size() > 1 ? ch[1].data() + s : nullptr };
                tp.process (q, (int) std::min<size_t> (4096, ch[0].size() - s));
            }
            tp.finish();
            out.push_back ({ "truePeak", (double) tp.truePeak (-1) });
        }
        else if (op == "host-mix")
        {
            // what a DAW does around a hosted plugin and a rack: the ramps, the dry/wet
            // rule, the clean-up, and a compressor keyed by the other channel
            const int len = (int) n;
            auto rampFirst = copyOf (*in);
            for (auto& c : rampFirst) vs::mix::applyGainRampStepFirst (c.data(), len, 0.2f, 0.9f);
            fingerprintAudio (out, "rampStepFirst", rampFirst, fs);
            auto added = copyOf (*in);
            if (added.size() > 1) vs::mix::addWithGainRamp (added[1].data(), added[0].data(), len, 1.0f, 0.25f);
            fingerprintAudio (out, "addWithRamp", added, fs);
            auto wet = copyOf (*in);
            auto wp = pointers (wet);
            vs::mix::hostWetGain (0.5f, wp.data(), (int) wet.size(), len);
            fingerprintAudio (out, "hostWet", wet, fs);
            auto clean = copyOf (*in);
            auto cp = pointers (clean);
            vs::channels::sanitise (cp.data(), (int) clean.size(), len, 0.3f);
            fingerprintAudio (out, "sanitise", clean, fs);
            Channels keyed (1, in->l);
            float* kp[] { keyed[0].data() };
            const float* key[] { in->channels > 1 ? in->r.data() : in->l.data() };
            vs::Compressor comp;
            comp.prepare (fs);
            comp.setDetail ({ -24.0f, 6.0f, 2.0f, 80.0f, 0.0f, false });
            for (int s = 0; s < len; s += block)
            {
                const int k = std::min (block, len - s);
                float* bp[] { kp[0] + s };
                const float* bk[] { key[0] + s };
                comp.process (bp, 1, k, bk, 1, 0.8f);
            }
            fingerprintAudio (out, "keyedCompressor", keyed, fs);
        }
        else if (op == "theory")
        {
            // each request's answer, named by its function and its place in the list
            const auto& requests = c.find ("requests")->items;
            for (size_t i = 0; i < requests.size(); ++i)
            {
                const auto q = vs::theorycalls::parse (requests[i].str);
                const auto* fn = q ? q->get ("fn") : nullptr;
                out.push_back ({ (fn ? fn->s : std::string ("?")) + "." + std::to_string (i), vs::theorycalls::call (requests[i].str) });
            }
        }
        else if (op == "scale-library")
        {
            for (const auto& s : vs::scales::library)
            {
                std::string semis;
                for (int v : s.semis) semis += (semis.empty() ? "" : " ") + std::to_string (v);
                out.push_back ({ std::string (s.id) + ".name", std::string (s.name) });
                out.push_back ({ std::string (s.id) + ".group", std::string (s.group) });
                out.push_back ({ std::string (s.id) + ".semis", semis });
            }
        }
        else return false;
        return true;
    }

    // ---- processors the browser build has no functions for (the native and JUCE builds only)

    vs::MasterChain::Learned lockedLearned()
    {
        vs::MasterChain::Learned l;
        l.valid = true;
        l.preGainDb = -3.0f;
        l.driveDb = 6.0f;
        const float tone[5] { 1.0f, -0.5f, 0.0f, 0.5f, -1.0f };
        for (int b = 0; b < 5; ++b) l.toneMatch[b] = tone[b];
        return l;
    }

    bool runProcessor (const std::string& op, const Json& c, const vs::reference::Signal* in, double fs, int block, Results& out)
    {
        if (op != "processor" && op != "follow") return false;
        const std::string kind = c.text ("kind");
        auto ch = in != nullptr ? copyOf (*in) : Channels {};
        if (ch.size() == 1) ch.push_back (ch[0]); // processors run in stereo
        const int nCh = (int) ch.size();
        const float amount = (float) c.get ("amount", 0.5);

        if (op == "follow")
        {
            vs::PitchDetector d;
            d.prepare (fs);
            const int w = d.windowSize();
            const int hop = (int) c.get ("hop", 4800);
            int k = 0;
            for (std::int64_t s = 0; s + w <= (std::int64_t) in->l.size(); s += hop, ++k)
            {
                const auto r = d.analyse (in->l.data() + s);
                out.push_back ({ "f0." + std::to_string (k), (double) r.f0 });
                out.push_back ({ "confidence." + std::to_string (k), (double) r.confidence });
            }
            return true;
        }
        if (kind == "compressor")
        {
            vs::Compressor x;
            x.prepare (fs);
            x.setParams (amount, (int) c.get ("style", 0));
            inBlocks (ch, block, [&] (float** p, int nc, int k) { x.process (p, nc, k); });
        }
        else if (kind == "gate")
        {
            vs::Gate x;
            x.prepare (fs);
            x.setThreshold ((float) c.get ("threshold", -40));
            inBlocks (ch, block, [&] (float** p, int nc, int k) { x.process (p, nc, k); });
        }
        else if (kind == "rider")
        {
            vs::Rider x;
            x.prepare (fs);
            x.setParams ((float) c.get ("target", -18), (float) c.get ("range", 6), (float) c.get ("speed", 0.5));
            inBlocks (ch, block, [&] (float** p, int nc, int k) { x.process (p, nc, k); });
        }
        else if (kind == "dynamic-bell")
        {
            vs::DynamicBell x;
            x.prepare (fs, (float) c.get ("freq", 3000), c.get ("q", 2));
            const float cut = (float) c.get ("cut", 6);
            int done = 0;
            inBlocks (ch, block, [&] (float** p, int nc, int k) { x.process (p, nc, 0, k, cut * (float) ((done++ % 4) + 1) / 4.0f); });
        }
        else if (kind == "eq-band")
        {
            vs::EqBand x;
            x.prepare (fs);
            vs::EqBand::Settings s;
            s.type = (int) c.get ("type", 0);
            s.freq = (float) c.get ("freq", 1000);
            s.gainDb = (float) c.get ("gain", 0);
            s.q = (float) c.get ("q", 0.7);
            s.slope = (int) c.get ("slope", 1);
            x.setTarget (s);
            inBlocks (ch, block, [&] (float** p, int nc, int k) { x.process (p, nc, 0, k); });
        }
        else if (kind == "dynamic-band")
        {
            vs::DynamicBand x;
            x.prepare (fs);
            vs::DynamicBand::Settings s;
            s.on = true;
            s.freq = (float) c.get ("freq", 3000);
            s.rangeDb = (float) c.get ("range", 6);
            s.thresholdDb = (float) c.get ("threshold", -24);
            x.setSettings (s);
            inBlocks (ch, block, [&] (float** p, int nc, int k) { x.process (p, nc, 0, k); });
        }
        else if (kind == "carve")
        {
            vs::Carve x;
            x.prepare (fs);
            vs::Carve::Settings s;
            s.on = true;
            s.depthDb = (float) c.get ("depth", 6);
            x.setSettings (s);
            const auto side = copyOf (*in); // the side-chain: the input itself, before carving
            int at = 0;
            inBlocks (ch, block, [&] (float** p, int nc, int k)
            {
                const float* sc[1] { side[0].data() + at };
                x.process (p, nc, sc, 1, 0, k);
                at += k;
            });
        }
        else if (kind == "saturator")
        {
            vs::Saturator x;
            x.prepare (fs, block);
            x.setDrive (amount);
            inBlocks (ch, block, [&] (float** p, int nc, int k) { juce::dsp::AudioBlock<float> b (p, (size_t) nc, (size_t) k); x.process (b); });
            out.push_back ({ "latency", (double) x.getLatencySamples() });
        }
        else if (kind == "doubler")
        {
            vs::Doubler x;
            x.prepare (fs);
            inBlocks (ch, block, [&] (float** p, int, int k) { x.process (p[0], p[1], k, amount); });
        }
        else if (kind == "reverb")
        {
            vs::ReverbEngine x;
            x.prepare (fs, block);
            vs::ReverbEngine::Settings s = c.find ("space") != nullptr ? vs::ReverbEngine::space ((float) c.get ("size", 0.5)) : vs::ReverbEngine::Settings {};
            if (c.find ("mode") != nullptr) s.mode = (int) c.get ("mode", 0);
            x.setSettings (s);
            Channels wet (2, std::vector<float> (ch[0].size()));
            for (size_t s0 = 0; s0 < ch[0].size(); s0 += (size_t) block)
            {
                const int k = (int) std::min<size_t> ((size_t) block, ch[0].size() - s0);
                x.process (ch[0].data() + s0, ch[1].data() + s0, wet[0].data() + s0, wet[1].data() + s0, k);
            }
            ch = wet;
        }
        else if (kind == "space")
        {
            vs::Space x;
            x.prepare ({ fs, (std::uint32_t) block, 2 });
            x.setParams (amount, (float) c.get ("size", 0.5), (float) c.get ("delay", 0.3), (float) c.get ("delaySeconds", 0.25), (float) c.get ("feedback", 0.3));
            inBlocks (ch, block, [&] (float** p, int, int k) { x.process (p, k); });
        }
        else if (kind == "squeak" || kind == "pick" || kind == "boom")
        {
            auto run = [&] (auto& x) { x.prepare (fs); inBlocks (ch, block, [&] (float** p, int nc, int k) { x.process (p, nc, k, amount, true); }); };
            if (kind == "squeak") { vs::SqueakTamer x; run (x); }
            else if (kind == "pick") { vs::PickTamer x; run (x); }
            else { vs::BoomTamer x; run (x); }
        }
        else if (kind == "master-chain")
        {
            auto chain = std::make_unique<vs::MasterChain>();
            chain->prepare (fs, block);
            vs::MasterChain::Settings s;
            s.style = (int) c.get ("style", 0);
            s.medium = (int) c.get ("medium", 0);
            chain->setSettings (s);
            chain->lockLearned (lockedLearned());
            out.push_back ({ "latency", (double) chain->getLatency() });
            inBlocks (ch, block, [&] (float** p, int, int k) { chain->process (p[0], p[1], k); });
        }
        else if (kind == "de-esser")
        {
            vs::DeEsser x;
            x.prepare ({ fs, (std::uint32_t) block, 2 });
            if (c.get ("spike", 0) != 0) x.setMode (vs::DeEsser::Mode::spike);
            x.setParams (amount, (float) c.get ("freq", 6500));
            inBlocks (ch, block, [&] (float** p, int nc, int k) { x.process (p, nc, k); });
        }
        else if (kind == "pitch-engine")
        {
            vs::PitchEngine x;
            x.prepare (fs);
            vs::PitchEngine::Settings s;
            s.tuneOn = true;
            s.key = (int) c.get ("key", 0);
            s.scale = (int) c.get ("scale", 0);
            s.speedMs = (float) c.get ("speedMs", 20);
            s.harmonyOn = c.get ("harmony", 0) != 0;
            s.voice[0].interval = (int) c.get ("interval", 0);
            x.setSettings (s);
            Channels lead (1, std::vector<float> (ch[0].size())), harm (2, std::vector<float> (ch[0].size()));
            for (size_t s0 = 0; s0 < ch[0].size(); s0 += (size_t) block)
            {
                const int k = (int) std::min<size_t> ((size_t) block, ch[0].size() - s0);
                x.process (ch[0].data() + s0, lead[0].data() + s0, harm[0].data() + s0, harm[1].data() + s0, k);
            }
            fingerprintAudio (out, "harmony", harm, fs);
            ch = lead;
        }
        else if (kind == "body")
        {
            // learning: the DI is the input's left channel, the mic the same through a bell and a shelf
            vs::BodyLearner learner;
            learner.prepare (fs);
            learner.requestStart();
            Channels mic { in->l };
            vs::EqBand a, b;
            a.prepare (fs); b.prepare (fs);
            vs::EqBand::Settings sa, sb;
            sa.type = vs::EqBand::bell; sa.freq = 220.0f; sa.gainDb = 5.0f; sa.q = 1.2f;
            sb.type = vs::EqBand::highShelf; sb.freq = 4000.0f; sb.gainDb = -4.0f;
            a.setTarget (sa); b.setTarget (sb);
            inBlocks (mic, block, [&] (float** p, int, int k) { a.process (p, 1, 0, k); b.process (p, 1, 0, k); });
            for (size_t s0 = 0; s0 < in->l.size(); s0 += (size_t) block)
                learner.process (in->l.data() + s0, mic[0].data() + s0, (int) std::min<size_t> ((size_t) block, in->l.size() - s0));
            const auto curve = learner.computeCurve();
            std::vector<float> db (curve.db.begin(), curve.db.end());
            arrayStats (out, "curve", db.data(), (int) db.size(), { 0, 40, 60, 80, 100, 120 });
            out.push_back ({ "curve.levelDb", (double) curve.levelDb });
            fingerprintAudio (out, "ir", { vs::BodyFilter::design (curve, 1.0f, fs) }, fs);
            return true;
        }
        else
        {
            out.push_back ({ "unknown processor " + kind, std::string() });
            return true;
        }
        fingerprintAudio (out, "", ch, fs);
        return true;
    }

    Results run (const Json& c, const vs::reference::Signal* in)
    {
        Results out;
        const std::string op = c.text ("op");
        const auto* input = c.find ("input");
        const double fs = input != nullptr ? input->get ("rate", 48000) : c.get ("rate", 48000);
        const int block = (int) c.get ("block", 4096);
        const std::int64_t n = in != nullptr ? (std::int64_t) in->l.size() : 0;
        const bool stereo = in != nullptr && in->channels > 1;
        auto right = [&] (std::int64_t s) { return stereo ? in->r.data() + s : nullptr; };

        if (op == "loudness-meter")
        {
            vs::LoudnessMeter m;
            m.prepare (fs);
            blocks (n, block, [&] (std::int64_t s, int k) { m.process (in->l.data() + s, right (s), k); });
            out.push_back ({ "integrated", (double) m.integrated() });
        }
        else if (op == "loudness-report")
        {
            vs::LoudnessReporter m;
            m.prepare (fs, in->channels, block);
            blocks (n, block, [&] (std::int64_t s, int k) { m.process (in->l.data() + s, right (s), k); });
            const auto r = m.finish();
            out.push_back ({ "integrated", r.integrated });
            out.push_back ({ "shortTermMax", r.shortTermMax });
            out.push_back ({ "momentaryMax", r.momentaryMax });
            out.push_back ({ "range", r.range });
            out.push_back ({ "samplePeak", r.samplePeakDb });
            out.push_back ({ "truePeak", r.truePeakDb });
            out.push_back ({ "rmsLeft", r.rmsDb[0] });
            if (stereo) { out.push_back ({ "rmsRight", r.rmsDb[1] }); out.push_back ({ "balance", r.balanceDb }); }
            out.push_back ({ "frames", (double) r.frames });
        }
        else if (op == "true-peak")
        {
            vs::TruePeakMeter m;
            m.prepare (in->channels, block);
            blocks (n, block, [&] (std::int64_t s, int k)
            {
                const float* ch[2] { in->l.data() + s, stereo ? in->r.data() + s : nullptr };
                m.process (ch, k);
            });
            m.finish();
            out.push_back ({ "truePeak", (double) m.truePeak (-1) });
            out.push_back ({ "samplePeak", (double) m.samplePeak (-1) });
            // where the loudest peak is: asked for only where one peak stands clear of the rest
            if (c.find ("position") != nullptr) out.push_back ({ "position", (double) m.truePeakPosition() });
            if (stereo) for (int ch = 0; ch < 2; ++ch) out.push_back ({ ch == 0 ? "truePeakLeft" : "truePeakRight", (double) m.truePeak (ch) });
        }
        else if (op == "tuner")
        {
            const auto x = slice (c, *in, fs);
            const float hz = vs::TunerPitch::estimate (x.data(), (int) x.size(), fs, (float) c.get ("minHz", 25), (float) c.get ("maxHz", 2100));
            out.push_back ({ "hz", (double) hz });
            const auto r = vs::TunerReading::of (hz, 440.0, {}, {}, 0);
            out.push_back ({ "note", (double) r.note });
            if (hz > 0) out.push_back ({ "cents", (double) r.cents });
        }
        else if (op == "voice")
        {
            const auto x = slice (c, *in, fs);
            vs::Yin yin (vs::Yin::voice (c.get ("minHz", 65), c.get ("maxHz", 1100)));
            const auto& r = yin.analyse (x.data(), (int) x.size(), fs);
            out.push_back ({ "hz", r.hz });
            out.push_back ({ "clarity", r.clarity });
        }
        else if (op == "tempo")
        {
            vs::tempo::TempoFinder f (fs);
            blocks (n, block, [&] (std::int64_t s, int k) { f.push (in->l.data() + s, k); });
            const auto e = f.estimate (c.get ("minBpm", 60), c.get ("maxBpm", 200));
            out.push_back ({ "valid", e.valid ? 1.0 : 0.0 });
            out.push_back ({ "bpm", e.bpm });
            out.push_back ({ "others", (double) e.others.size() });
            for (size_t i = 0; i < e.others.size(); ++i) out.push_back ({ "other" + std::to_string (i), e.others[i] });
        }
        else if (op == "onsets")
        {
            vs::OnsetDetector d (fs, c.get ("sensitivity", 50), c.get ("refractoryMs", 45));
            std::vector<double> found;
            blocks (n, block, [&] (std::int64_t s, int k) { d.push (in->l.data() + s, k, s, found); });
            out.push_back ({ "count", (double) found.size() });
            for (size_t i = 0; i < found.size(); ++i) out.push_back ({ "onset" + std::to_string (i), found[i] });
        }
        else if (op == "song-profile")
        {
            vs::SongProfile p;
            p.begin (fs, n);
            if (c.get ("stretchLength", 0) > 0) p.setStretch ((long long) c.get ("stretchFrom", 0), (long long) c.get ("stretchLength", 0), (float) c.get ("whole", -100));
            else blocks (n, block, [&] (std::int64_t s, int k) { p.feedSong (in->l.data() + s, right (s), k); });
            const auto w = p.stretch();
            blocks (w.length, block, [&] (std::int64_t s, int k) { p.feedStretch (in->l.data() + w.from + s, right (w.from + s), k); });
            const auto r = p.finish();
            out.push_back ({ "from", (double) w.from });
            out.push_back ({ "length", (double) w.length });
            out.push_back ({ "lufs", (double) r.lufs });
            out.push_back ({ "wholeLufs", (double) r.wholeLufs });
            out.push_back ({ "plr", (double) r.plr });
            for (int b = 0; b < vs::SongProfile::numTone; ++b) out.push_back ({ "tone" + std::to_string (b), (double) r.tone[(size_t) b] });
            for (int b = 0; b < vs::SongProfile::numWidth; ++b) out.push_back ({ "width" + std::to_string (b), (double) r.width[(size_t) b] });
        }
        else if (op == "master-monitor")
        {
            vs::MasterMonitor m;
            m.prepare (fs, block);
            vs::MasterChain::Settings st;
            st.style = (int) c.get ("style", 0);
            m.chain.setSettings (st);
            m.setHearOriginal (c.get ("original", 0) != 0);
            if (c.get ("level", 0) != 0) m.setPlaybackLevel (true, (float) c.get ("master", 0), (float) c.get ("orig", 0));
            m.setDevice ((int) c.get ("device", 0));
            std::vector<float> l (in->l), r (stereo ? in->r : in->l);
            blocks (n, block, [&] (std::int64_t s, int k) { m.process (l.data() + s, r.data() + s, k); });
            vs::LoudnessMeter lm;
            lm.prepare (fs);
            lm.process (l.data(), r.data(), (int) n);
            float peak = 0;
            for (std::int64_t i = 0; i < n; ++i) peak = std::max ({ peak, std::abs (l[(size_t) i]), std::abs (r[(size_t) i]) });
            out.push_back ({ "lufs", (double) lm.integrated() });
            out.push_back ({ "peak", (double) peak });
            out.push_back ({ "matchDb", (double) m.ab.matchGainDb() });
        }
        else if (op == "mastering")
        {
            vs::MasterChain::Settings st;
            st.style = (int) c.get ("style", 0);
            st.intensity = (float) c.get ("intensity", 0.5);
            st.targetLufs = (float) c.get ("target", -14);
            st.ceilingDb = (float) c.get ("ceiling", -1);
            st.medium = (int) c.get ("medium", 0);
            vs::Mastering m;
            m.begin (fs, st, n);
            blocks (n, block, [&] (std::int64_t s, int k) { m.feedEnergy (in->l.data() + s, right (s), k); });
            const auto w = m.learningWindow();
            blocks (w.length, block, [&] (std::int64_t s, int k) { m.feedWindow (in->l.data() + w.from + s, right (w.from + s), k); });
            m.learn();
            std::vector<float> ol ((size_t) n + 1), orr ((size_t) n + 1);
            std::vector<float> bl ((size_t) (block + 4 * vs::Mastering::block + 16384)), br (bl.size());
            do
            {
                m.beginRender();
                std::int64_t o = 0;
                auto keep = [&] (int k) { std::copy (bl.begin(), bl.begin() + k, ol.begin() + o); std::copy (br.begin(), br.begin() + k, orr.begin() + o); o += k; };
                blocks (n, block, [&] (std::int64_t s, int k) { keep (m.render (in->l.data() + s, right (s), k, bl.data(), br.data())); });
                keep (m.finishRender (bl.data(), br.data()));
            }
            while (m.nextPass());
            out.push_back ({ "lufs", (double) m.renderedLufs() });
            out.push_back ({ "preGain", (double) m.learned().preGainDb });
            out.push_back ({ "drive", (double) m.learned().driveDb });
            vs::TruePeakMeter tp;
            tp.prepare (2, block);
            blocks (n, block, [&] (std::int64_t s, int k) { const float* ch[2] { ol.data() + s, orr.data() + s }; tp.process (ch, k); });
            tp.finish();
            out.push_back ({ "truePeak", (double) tp.truePeak (-1) });
        }
        else if (op == "click-sounds")
        {
            static const char* const roles[] { "accent", "beat", "sub", "poly", "alt" };
            for (const auto& set : vs::metronome::soundSets)
            {
                const auto s = vs::metronome::makeSounds (set.id, fs);
                const std::vector<float>* r[] { &s.accent, &s.beat, &s.sub, &s.poly, &s.alt };
                for (int k = 0; k < 5; ++k) fingerprint (out, std::string (set.id) + "." + roles[k], *r[k]);
            }
        }
        else if (op == "drum-sounds")
        {
            for (const auto& d : vs::drumsynth::sounds()) fingerprint (out, d.id, vs::drumsynth::renderSound (d.id, fs));
        }
        else if (op == "drum-kits")
        {
            for (const auto& k : vs::drumsynth::kits())
                for (size_t p = 0; p < k.pads.size(); ++p)
                {
                    const auto name = std::string (k.id) + "." + std::to_string (p);
                    out.push_back ({ name + ".sound", std::string (k.pads[p].sound) });
                    out.push_back ({ name + ".slot", (double) k.pads[p].slot });
                    out.push_back ({ name + ".note", (double) k.pads[p].note });
                    out.push_back ({ name + ".choke", (double) k.pads[p].choke });
                }
        }
        else if (! runMore (op, c, in, fs, block, out) && ! runProcessor (op, c, in, fs, block, out))
            out.push_back ({ "unknown op " + op, std::string() });
        return out;
    }

    // ---- writing results (tools/reference.py)

    std::string quote (const std::string& s)
    {
        std::string o = "\"";
        for (char ch : s) { if (ch == '"' || ch == '\\') o += '\\'; o += ch; }
        return o + "\"";
    }

    int compute (const std::string& casesPath, const std::string& outPath)
    {
        Json cases;
        if (! readJson (casesPath, cases)) { std::fprintf (stderr, "can't read %s\n", casesPath.c_str()); return 1; }
        std::ofstream o (outPath, std::ios::binary);
        o << "[\n";
        bool first = true;
        for (const auto& c : cases.find ("cases")->items)
        {
            std::unique_ptr<vs::reference::Signal> in;
            if (const auto* input = c.find ("input")) in = std::make_unique<vs::reference::Signal> (makeInput (*input));
            const auto results = run (c, in.get());
            o << (first ? "" : ",\n") << "{\"id\": " << quote (c.text ("id"));
            first = false;
            if (in) o << ", \"inputHash\": \"" << hex (vs::reference::hash (in->l.data(), in->channels > 1 ? in->r.data() : nullptr, (std::int64_t) in->l.size())) << "\"";
            o << ", \"results\": [";
            for (size_t i = 0; i < results.size(); ++i)
            {
                o << (i > 0 ? ", " : "") << "[" << quote (results[i].first) << ", ";
                if (const auto* d = std::get_if<double> (&results[i].second))
                {
                    char b[40];
                    if (std::isfinite (*d)) std::snprintf (b, sizeof (b), "%.17g", *d); else std::snprintf (b, sizeof (b), "null");
                    o << b;
                }
                else o << quote (std::get<std::string> (results[i].second));
                o << "]";
            }
            o << "]}";
        }
        o << "\n]\n";
        return 0;
    }

    // ---- checking

    int failures = 0, checks = 0;

    void report (bool ok, const std::string& name, const std::string& detail)
    {
        ++checks;
        if (! ok) ++failures;
        if (! ok) std::printf ("FAIL %-62s %s\n", name.c_str(), detail.c_str());
    }

    int check (const std::string& path)
    {
        Json file;
        if (! readJson (path, file)) { std::printf ("FAIL can't read %s\n", path.c_str()); return 1; }
        const auto* tolerances = file.find ("tolerances");
        const auto* cases = file.find ("cases");
        if (tolerances == nullptr || cases == nullptr || cases->items.empty()) { std::printf ("FAIL %s has no cases\n", path.c_str()); return 1; }
        std::map<std::string, std::pair<double, double>> worst; // tolerance -> largest difference, its allowance
        std::map<std::string, std::string> worstAt;
        for (const auto& c : cases->items)
        {
            const std::string id = c.text ("id");
            const int before = failures, checksBefore = checks;
            std::unique_ptr<vs::reference::Signal> in;
            if (const auto* input = c.find ("input"))
            {
                in = std::make_unique<vs::reference::Signal> (makeInput (*input));
                const auto h = hex (vs::reference::hash (in->l.data(), in->channels > 1 ? in->r.data() : nullptr, (std::int64_t) in->l.size()));
                report (h == c.text ("inputHash"), id + " input", "made " + h + ", the file names " + c.text ("inputHash"));
            }
            const auto got = run (c, in.get());
            const auto* expected = c.find ("results");
            std::vector<bool> used (got.size(), false);
            for (size_t m = 0; m < expected->keys.size(); ++m)
            {
                const auto& name = expected->keys[m];
                const auto& e = expected->items[m];
                const auto& value = e.items.at (0);
                const std::string tol = e.items.at (1).str;
                const auto* t = tolerances->find (tol);
                size_t k = 0;
                while (k < got.size() && got[k].first != name) ++k;
                if (k == got.size()) { report (false, id + " " + name, "not produced by this build"); continue; }
                used[k] = true;
                if (t == nullptr) { report (false, id + " " + name, "unknown tolerance " + tol); continue; }
                if (value.kind == Json::string)
                {
                    const auto* s = std::get_if<std::string> (&got[k].second);
                    report (s != nullptr && *s == value.str, id + " " + name, "expected " + value.str + ", got " + (s ? *s : std::string ("a number")));
                    continue;
                }
                const auto* d = std::get_if<double> (&got[k].second);
                if (d == nullptr) { report (false, id + " " + name, "got text, expected a number"); continue; }
                const double allow = t->get ("abs", 0) + t->get ("rel", 0) * std::abs (value.num);
                const double diff = *d == value.num ? 0.0 : std::abs (*d - value.num);
                auto& w = worst[tol];
                if (diff > w.first) { w = { diff, allow }; worstAt[tol] = id + " " + name; }
                char b[160];
                std::snprintf (b, sizeof (b), "expected %.17g, got %.17g (off by %.3g, %s allows %.3g)", value.num, *d, diff, tol.c_str(), allow);
                report (allow > 0 ? diff <= allow : diff == 0.0, id + " " + name, b);
            }
            for (size_t k = 0; k < got.size(); ++k)
                if (! used[k]) report (false, id + " " + got[k].first, "produced but not in the file: regenerate it (tools/reference.py)");
            std::printf ("%s %-62s %d checks\n", failures == before ? "PASS" : "FAIL", id.c_str(), checks - checksBefore);
        }
        std::printf ("\nLargest difference from the file, by tolerance:\n");
        for (const auto& [t, w] : worst) std::printf ("  %-16s %.3g (allowed %.3g)  %s\n", t.c_str(), w.first, w.second, w.first > 0 ? worstAt[t].c_str() : "");
        std::printf ("\n%s (%d checks, %d failed)\n", failures == 0 ? "ALL PASSED" : "SOME FAILED", checks, failures);
        return failures == 0 ? 0 : 1;
    }
}

int main (int argc, char** argv)
{
    if (argc == 4 && std::string (argv[1]) == "--compute") return compute (argv[2], argv[3]);
#ifdef ENCORE_AUDIO_ROOT_DIR
    std::string path = std::string (ENCORE_AUDIO_ROOT_DIR) + "/data/reference.json";
#else
    std::string path = "data/reference.json";
#endif
    if (argc == 2) path = argv[1];
    return check (path);
}
