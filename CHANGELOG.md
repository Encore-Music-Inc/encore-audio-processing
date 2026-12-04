# Changes

Each release's notes, newest first. When a release is published, the release
job puts its section on the GitHub release (see "Release notes" in
`CLAUDE.md`).

## v5.0.0

Mastering knows where a song is going (digital, vinyl or cassette), and the
mastering styles and the tone match are refitted. The styles' new values move
mastering results, so a product needs to check its masters again.

### What's new
- Mastering for vinyl and cassette (`MasterChain::Settings::medium`, and
  `mc_medium`, `mm_medium` and `mt_medium` in the browser), on top of the
  chosen style. Vinyl: a low cut at 25 Hz, mono lows up to 150 Hz, no extra
  width, lighter glue and saturation, a softer top and firm de-essing.
  Cassette: a low cut at 40 Hz, mono lows up to 100 Hz, no saturation, a
  softer top and lighter de-essing. Digital sounds exactly as before.
- How hard the glue works in each band, and the de-esser, in dB
  (`MasterChain::glueGrDb` and `deEssGrDb`, and values 15 to 18 of `mc_get`
  and `mm_get`), for a meter.
- The de-esser's spike mode: it acts only when the top band is louder than
  its usual share of the signal and its own recent level. Its usual mode is
  unchanged.
- The tone match's table can be changed by calibration tools
  (`MasterChain::overrideMatch`, `mc_override_match`).

### What's changed
- The Balanced, Heavy, Bright and Warm styles are refitted: less glue and new
  tone values.
- The tone match corrects each band by its own share of the difference from
  the reference (none in the lows, the most in the air band), by 9 dB at
  most.
- The reference set (`reference.json`) has new mastering results for the
  refitted styles, and new cases for mastering to vinyl and cassette and for
  the spike de-esser. Every other case keeps its results.

### Downloads
- `master.wasm`: the browser engine, with `master.wasm.sha256`.
- `tunings.json`, `scales.json`, `chords.json`, `presets.json`: the tuner's
  instruments and tunings, the scale library, the chord types and the chains'
  presets for the browser, each with its `.sha256`.
- `reference.json`: the reference set, with `reference.json.sha256`.

### Using it
Pin `external/encore-audio-processing` to `v5.0.0`, then fetch its JUCE by
path:

```
git -C external/encore-audio-processing submodule update --init --depth 1 external/JUCE
```

On Apple systems, link the Accelerate framework (JUCE products already do).
Green Room pins `master.wasm`, `tunings.json`, `scales.json`, `chords.json`
and `reference.json` by their SHA-256 and runs `wasm/reference.mjs` on them.

### Built on
JUCE 9.0.5. `master.wasm` is built without JUCE, with Emscripten 6.0.13.

Questions or problems: support@encoremusic.studio

## v4.0.0

What the Green Room's tools in the ENCORE. app need: restoration of record
and tape transfers, live recordings, a pad player, scores played by their
instruments, and mastering as you listen. The 808 kit is now called Deep, so
a product that saved the old name needs the new one.

### What's new
- Restoration of record and tape transfers (`Restoration.h`,
  `RestorationAnalysis.h`, `Declicker.h`, `NoiseReduction.h`, `rs_*` in the
  browser): rumble, channels, de-click and de-crackle, de-hum, noise
  reduction, playback curves, speed and wow. Its analysis finds hum, tuning,
  wow, dropouts, clicks, the songs on a side, a side's level and its gaps, and
  hears when a side's recording is over.
- Live recordings (`LiveSet.h`, `lv_*`): the songs in a set and what's
  between them (applause, talk, tuning, quiet), the slow ride (a gain track
  for a whole recording), a live recording's inputs, and a pair of inputs'
  level together.
- A pad player: the sampler's pad options, a loop rendered through it, a
  safety curve where sounds pile up, and a recorded hit's start in seconds
  with its lead-in.
- Scores (`Instruments.h`, `Ensemble.h`, `NoteExpression.h`): a synth sound
  for each family of instruments, an instrument's recordings as sampler
  zones, which recordings a score's notes play (to fetch first), and a score
  played by its instruments, as a whole or live on a running clock.
- Mastering as you listen (`MasterMonitor.h`, `mm_*`): the chain, the
  original at the same loudness, a streaming service's level, a playback
  device and a live spectrum. A song's profile (`SongProfile.h`), to compare
  one song with another.
- A mix's tonal balance from both channels, and how far the side sits under
  the mid below 120 Hz in the whole-file analysis.
- For the theory tools and the voice: the note player (a chord strummed or
  struck, a melody, a progression) with the singing guide's drone and the
  metronome's click, the singing guide, a voice's centred pitch, keys by their
  signature, a line's notes spelled in a key, and a warm-up's length and a
  siren's pitch as theory calls.
- Smaller pieces: the tuner's reference tone, catching drum hits in a live
  input, the click engine's master volume, a gain in dB, a pair's RMS level in
  dB, and a level in dB for a meter's number.
- The synthesizer gains options for the score's instruments, each off by
  default (a burst at a note's start, a cutoff that follows the note, a
  vibrato that fades in, a velocity curve, a start phase per oscillator,
  per-note expression), and the envelope a second, slower decay.

### What's changed
- The 808 kit is now Deep (`deep`, its sounds `deepKick`, `deepSnare` and so
  on). Every sound keeps its settings and its seed, so every sample is the
  same; only the names change. A product that saved `808` or an `808` sound
  name needs the new one.
- The triangle wave now starts a note where the triangle is, with no offset.
  Before, each note started at the wave's lowest point and carried an offset
  that faded over about a hundred cycles. Every triangle oscillator and LFO
  sounds slightly different at a note's start.
- The reference set (`reference.json`) has the new requests and results, and
  the drum kit's new names. Every case already in v3.0.0 keeps its results.

### Downloads
- `master.wasm`: the browser engine, with `master.wasm.sha256`.
- `tunings.json`, `scales.json`, `chords.json`, `presets.json`: the tuner's
  instruments and tunings, the scale library, the chord types and the chains'
  presets for the browser, each with its `.sha256`.
- `reference.json`: the reference set, with `reference.json.sha256`.

### Using it
Pin `external/encore-audio-processing` to `v4.0.0`, then fetch its JUCE by
path:

```
git -C external/encore-audio-processing submodule update --init --depth 1 external/JUCE
```

On Apple systems, link the Accelerate framework (JUCE products already do).
Green Room pins `master.wasm`, `tunings.json`, `scales.json`, `chords.json`
and `reference.json` by their SHA-256 and runs `wasm/reference.mjs` on them.

### Built on
JUCE 9.0.5. `master.wasm` is built without JUCE, with Emscripten 6.0.13.

Questions or problems: support@encoremusic.studio

## v3.0.0

One implementation of everything: what the plugins, Basement Studio and the
ENCORE. app still worked out on their own is here now, and this repository's
own second copies are merged into one each. Most results stay as they were;
the metronome's clicks sound slightly different, and some processing moves a
little, so products re-check before they use it.

### What's new
- For a DAW: a clip's fade worked out section by section, the de-click when
  playback jumps, the level while scrubbing, the clean-up of what goes to the
  sound card (everything that isn't a normal number becomes zero), a meter's
  highest level since it was last read, and the click's soft count.
- The denormal guard (`Denormals.h`): turns the processor's denormals off
  while audio code runs, on x86 and Arm. It does nothing in the browser.
- For plugin editors: the reverb's decay picture, a note readout held through
  short gaps, and the curve Body applies.
- For the ENCORE. app, through `th_call`: guessing a song's key from its
  chords, the capo that plays a shift with the same shapes, the keys that suit
  a vocal range, and the notes of warm-ups, sing-back and the note-matching
  drill. An exercise's random numbers come with the request, so it can be
  repeated.

### What's changed
- The metronome's clicks are the drum synthesizer's sounds. Each sound set
  keeps its character, its lengths and its peaks, but sounds slightly
  different. The drum kits don't change.
- The reverb's modulation and the harmony voices' drift run on the one
  oscillator, counting in double precision. The reverb's tails and the
  mastering styles that use the reverb move slightly; the harmony output's
  peak is about 0.16 dB lower.
- Smaller moves, inside the reference set's allowances: the EQ's steep cuts,
  the compressor, the chorus, the pan law of the synth, sampler and harmony
  voices, and the waveform picture's band levels.
- The reference set (`reference.json`) has the new results and the new
  requests.

### What's fixed
- A compressor curve with a hard knee no longer divides 0 by 0 at the
  threshold.
- A meter no longer takes a NaN as its loudest reading in a fast-math build.

### Downloads
- `master.wasm`: the browser engine, with `master.wasm.sha256`.
- `tunings.json`, `scales.json`, `chords.json`, `presets.json`: the tuner's
  instruments and tunings, the scale library, the chord types and the chains'
  presets for the browser, each with its `.sha256`.
- `reference.json`: the reference set, with `reference.json.sha256`.

### Using it
Pin `external/encore-audio-processing` to `v3.0.0`, then fetch its JUCE by
path:

```
git -C external/encore-audio-processing submodule update --init --depth 1 external/JUCE
```

On Apple systems, link the Accelerate framework (JUCE products already do).
Green Room pins `master.wasm`, `tunings.json`, `scales.json`, `chords.json`
and `reference.json` by their SHA-256 and runs `wasm/reference.mjs` on them.

### Built on
JUCE 9.0.5. `master.wasm` is built without JUCE, with Emscripten 6.0.13.

Questions or problems: support@encoremusic.studio

## v2.3.0

Adds the effects, instruments, mixer and hosting laws a DAW needs, the
prediction for a FLAC encoder, a streaming service's playback gain, and chord
and scale theory, so the plugins, Basement Studio and the browser all use one
copy. Nothing that worked before changes, except one fix to the drum kits.

### What's new
- Effects: chorus (`Chorus.h`), phaser (`Phaser.h`), and time stretching and
  a real-time pitch shifter (`TimeStretch.h`, on Signalsmith Stretch). The
  compressor gets a general setting and a key input for a sidechain.
- Instruments: a synth (`Synth.h`: four oscillators with unison, a filter
  with its own envelope, two LFOs, glide, poly, mono and legato) and a sampler
  (`Sampler.h`: key ranges, root note, one-shot or released, choke groups).
- A DAW's mixer and timeline, number for number as Tracktion Engine computes
  them, so saved songs play the same: pan laws, fixed gain stages and gain
  ramps (`Mix.h`), the volume fader's law (`Meters.h`), concave and S-curve
  fades and equal-power crossfades (`Channels.h`), and automation curves
  (`Ramp.h`).
- Plugin hosting, the same way: a hosted plugin's dry and wet levels, a
  rack return's ramps, and the clean-up after a plugin (tiny samples and NaN
  to zero, loud ones held at a limit).
- Playback: the resampler's live form for clips at another rate or speed,
  the click engine's voices for a host's own timeline, and a waveform picture
  readable at any zoom.
- Meters (ballistics, peak hold, clip latch, scale), note editing (grid
  sizes, quantize, transpose, velocities, step grids), an oscillator and an
  ADSR envelope, and the tempo range.
- "Hear the original" (`AbCompare`) can compare two renders after the fact,
  with a fixed loudness match or none. The live match is unchanged.
- The five chains' presets as one list (`dsp/Presets.h`, `presets.json`).
- A FLAC encoder's prediction (`lpc::blockPredictors`), in the browser too.
- A streaming service's playback gain (`loudness::playbackGainDb`): the gain
  it applies to reach its reference loudness, turning quiet songs up only as
  far as the true peak allows. In the browser too.
- Chord and scale theory: the chord types (`ChordTypes.h`, `chords.json`),
  chord symbols, numerals, the map of a key, key changes and the moves
  between chords (`Harmony.h`), fretted and piano voicings and capo choices
  (`Voicings.h`), and scales on a root, their modes and chords, which scale
  fits a chord or a progression, and positions on a neck (`ScaleTheory.h`).
  The browser asks all of it through one function, `th_call`. Every build
  gives the same answers.
- Browser functions for the effects (`fx_*`), the instruments (`in_*`) and
  the theory (`th_*`), and more in the existing areas.

### What's fixed
- A drum kit missing a sound now stands in one of the same kind of drum: Club
  no longer plays its ride for a floor tom, and Boom no longer plays its
  cowbell for a ride.

### Downloads
- `master.wasm`: the browser engine, with `master.wasm.sha256`.
- `tunings.json`, `scales.json`, `chords.json`, `presets.json`: the tuner's
  instruments and tunings, the scale library, the chord types and the chains'
  presets for the browser, each with its `.sha256`.
- `reference.json`: the reference set, with `reference.json.sha256`.

### Using it
Pin `external/encore-audio-processing` to `v2.3.0`, then fetch its JUCE by
path:

```
git -C external/encore-audio-processing submodule update --init --depth 1 external/JUCE
```

On Apple systems, link the Accelerate framework (JUCE products already do).
Green Room pins `master.wasm`, `tunings.json`, `scales.json`, `chords.json`
and `reference.json` by their SHA-256 and runs `wasm/reference.mjs` on them.

### Built on
JUCE 9.0.5. `master.wasm` is built without JUCE, with Emscripten 6.0.13.

Questions or problems: support@encoremusic.studio

## v2.2.0

Adds what a plugin needs to draw the reverb's early reflections and the carve
curve from these headers, and fixes "hear the original" when the processing
has no latency.

### What's new
- `ReverbEngine::earlyReflections`: each early reflection's time and gains
  for a mode and size, and the level the mode mixes them at. The reverb plays
  from the same table.
- `Carve::bandCurve`: one carve band's bell as the band applies it.

### What's fixed
- "Hear the original" (`AbCompare`) with no latency played the original one
  sample late. It now plays it in line. On the reference set this moves the
  matched loudness of that case by 0.0035 LU.

### Downloads
- `master.wasm`: the browser engine, with `master.wasm.sha256`.
- `tunings.json`, `scales.json`: the tuner's instruments and tunings and the
  scale library for the browser, each with its `.sha256`.
- `reference.json`: the reference set, with `reference.json.sha256`.

### Using it
Pin `external/encore-audio-processing` to `v2.2.0`, then fetch its JUCE by
path:

```
git -C external/encore-audio-processing submodule update --init --depth 1 external/JUCE
```

On Apple systems, link the Accelerate framework (JUCE products already do).
Green Room pins `master.wasm`, `tunings.json`, `scales.json` and
`reference.json` by their SHA-256 and runs `wasm/reference.mjs` on them.

### Built on
JUCE 9.0.5. `master.wasm` is built without JUCE, with Emscripten 6.0.13.

Questions or problems: support@encoremusic.studio

## v2.1.0

Adds the browser functions the ENCORE. app still kept its own copies of, DSD
to PCM, the true-peak limiter on its own and a much faster resampler, and
fixes two defects. Nothing that worked before changes, except the two fixes.

### What's new
- Browser functions for the metronome's beat grid (groupings, accents, note
  values, subdivisions, tempo names, mending settings), the tuner's block
  averaging, spelled notes, and the major and minor key lists.
- DSD to PCM (`dsp/Dsd.h`): one-bit SACD audio, from .dsf and .dff files, to
  PCM, in the browser too.
- The mastering chain's true-peak limiter on its own, for previews and stream
  files.
- The file analysis reports each channel's DC offset in dBFS.
- The resampler is about ten times faster. Whole-number rate ratios (96 to
  48 kHz, 88.2 to 44.1, 192 to 48) give exactly the same samples as before.
  Other ratios (44.1 to 48 and the like) now keep exact time over long files,
  where they drifted before, and end at exactly the expected length. A new
  constructor takes the two sample rates.

### What's fixed
- The device previews (phone, laptop, earbuds) no longer add a bump where
  their low and high cuts begin (it reached +1.75 dB near 500 Hz on the
  phone).
- The tempo finder reports no tempo for silence (it reported 60 BPM).

### Downloads
- `master.wasm`: the browser engine, with `master.wasm.sha256`.
- `tunings.json`, `scales.json`: the tuner's instruments and tunings and the
  scale library for the browser, each with its `.sha256`.
- `reference.json`: the reference set, with `reference.json.sha256`.

### Using it
Pin `external/encore-audio-processing` to `v2.1.0`, then fetch its JUCE by
path:

```
git -C external/encore-audio-processing submodule update --init --depth 1 external/JUCE
```

On Apple systems, link the Accelerate framework (JUCE products already do).
Green Room pins `master.wasm`, `tunings.json`, `scales.json` and
`reference.json` by their SHA-256 and runs `wasm/reference.mjs` on them.

### Built on
JUCE 9.0.5. `master.wasm` is built without JUCE, with Emscripten 6.0.13.

Questions or problems: support@encoremusic.studio

## v2.0.0

All of ENCORE.'s audio processing, in one place, for the desktop and the
browser. Everything ENCORE. VST, ENCORE. Basement Studio and Green Room kept
their own copies of is here once, and every header builds without JUCE, so the
browser engine can use any of it. Some sounds and measurements change on
purpose (below), so products re-check them when they move to this release.

### What's new
- Building blocks: one FFT (on Apple's Accelerate framework on Apple systems),
  windows, random generators, statistics, linear prediction, filters,
  oversampling, convolution, a delay line and a ramp.
- Measurement: one true-peak detector (the limiter's), the loudness report,
  the file analysis behind Last Call, the spectrum analyser, the long-term
  spectrum, waveform overviews and one clip rule.
- Processing and mastering: resampling, dither, fades, channel handling, the
  playback device filters, Vox's EQ, one A/B, and one whole-song mastering
  driver that renders until the master is within 0.1 LU of its target.
- Pitch and rhythm: one pitch detector behind the pitch follower, the tuner
  and the voice exercises; the voice tracker; drum tuning; tap tempo, the
  tempo finder, onsets and the timing check.
- Sound: one metronome engine with every click set (now with Clave and Soft
  tick) and one drum engine with every kit (ENCORE., Boom, Club, Studio, 808,
  Rock and Lo-fi).
- Music: note names, keys, the GM drum map and the scale library
  (`data/scales.json`).
- The reference set (`data/reference.json`): inputs every system makes the
  same way, with this release's results and their tolerances. A product runs
  it to prove it uses this release.
- The browser engine has one set of functions per area (`mc_`, `mt_`, `lm_`,
  `ms_`, `pr_`, `pi_`, `tp_`, `rh_`, `sd_`, `mu_`, `rf_`).

### What changes how things sound or measure
- The mastering limiter's true-peak detector is longer, the same on the
  desktop and in the browser. Browser masters no longer go over the -1 dBTP
  ceiling (they reached -0.74 dBTP).
- One mastering driver: it learns from the loudest 30 seconds and keeps
  rendering until the master is within 0.1 LU of the target, or the drive is
  at its limit.
- One true-peak meter: readings that used another detector move by up to
  1.3 dB, closer to the true value. Mono files are measured as one channel.
- One dither (triangular) for 16 and 24-bit files.
- The Space reverb is a setting of the one reverb, and its 8 kHz low-pass now
  works at 44.1 and 48 kHz.
- Basement Studio's drum kits and its Clave and Soft tick clicks are rebuilt on
  the shared engines. "Louder click on beat 1" plays the other beats at 0.4 of
  beat one.
- The Hi-hat and Kick and hat click sets no longer break at sample rates under
  24 kHz.

### Downloads
- `master.wasm`: the browser engine, with `master.wasm.sha256`.
- `tunings.json`, `scales.json`: the tuner's instruments and tunings and the
  scale library for the browser, each with its `.sha256`.
- `reference.json`: the reference set, with `reference.json.sha256`.

### Using it
Pin `external/encore-audio-processing` to `v2.0.0`, then fetch its JUCE by
path:

```
git -C external/encore-audio-processing submodule update --init --depth 1 external/JUCE
```

On Apple systems, link the Accelerate framework (JUCE products already do).
Build `tests/ReferenceTests.cpp` and run it on `data/reference.json` to check
the product gets this release's results. Green Room pins `master.wasm`,
`tunings.json`, `scales.json` and `reference.json` by their SHA-256 and runs
`wasm/reference.mjs` on them.

### Built on
JUCE 9.0.5. `master.wasm` is built without JUCE, with Emscripten 6.0.13.

Questions or problems: support@encoremusic.studio

## v1.0.1

No change to how anything sounds. JUCE moves to a release, and this
repository's JUCE becomes the JUCE version for all of ENCORE.

### What's new
- JUCE moves to its 9.0.5 release (from a commit between 9.0.4 and 9.0.5). The
  part the audio processing uses (`juce_dsp`) is unchanged; the rest is JUCE's
  security and crash fixes.
- This repository's JUCE is the JUCE version for all of ENCORE.: products build
  with it instead of a JUCE of their own, so what is tested here is what ships.
- The tests run on Linux, Windows and macOS on every pull request, with weekly
  checks for memory errors and undefined behaviour.
- CI checks that every pin is a published release.

### Downloads
- `master.wasm`, byte-identical to v1.0.0
  (SHA-256 `108ba14b5f587dee2f412a146186c83eba2ca527f194bc0493b5c4ec78f845e0`),
  with `master.wasm.sha256`.

### Using it
Pin `external/encore-audio-processing` to `v1.0.1`, then fetch its JUCE by path:

```
git -C external/encore-audio-processing submodule update --init --depth 1 external/JUCE
```

Green Room: nothing to change (same `master.wasm`).

### Built on
JUCE 9.0.5. `master.wasm` is built without JUCE, with Emscripten 6.0.13.

Questions or problems: support@encoremusic.studio

## v1.0.0

The first release of ENCORE. Audio Processing: the sound engine shared by
ENCORE. VST, ENCORE. Basement Studio and Green Room (the artist tools in the
ENCORE. app).

### What's in it
- The mastering chain, EQ, compressor, de-esser, gate, rider, reverb, pitch
  detection and correction, and the acoustic guitar fixes, as header-only C++20.
- `master.wasm`: the browser build of the mastering chain, which Green Room uses.
- Six test suites.

### Downloads
- `master.wasm` (SHA-256 `108ba14b5f587dee2f412a146186c83eba2ca527f194bc0493b5c4ec78f845e0`),
  with `master.wasm.sha256`.

### Using it
Pin `external/encore-audio-processing` to `v1.0.0` and put that folder on the
include path, so `#include "dsp/MasterChain.h"` resolves. Green Room pins
`master.wasm` by its SHA-256.

### Built on
JUCE 9 at commit `7ff644f` (between the 9.0.4 and 9.0.5 releases), for the
tests. `master.wasm` is built without JUCE, with Emscripten 6.0.13.

Questions or problems: support@encoremusic.studio
