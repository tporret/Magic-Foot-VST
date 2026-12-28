# MagicFoot

MagicFoot is a stereo guitar effects rack for Windows x64. Run the standalone
app with an audio interface or load the VST3 in a DAW. Start with one of
33 factory patches, load a mono NAM capture, or build a sound around eight
independently modulated delay taps.

**Development status**

MF-1 through MF-6 are implemented. All six Release
CTest suites passed on the v0.2.0 build. [MF-7 hardware matching](#mf-7-hardware-matching)
is in progress.

[Windows download](#download-windows-x64) · [First session](#first-session) ·
[MIDI Learn](#midi-learn) · [Factory patches](#factory-patches) ·
[Build](#configure-and-build) · [Tests](#run-the-tests)

## First session

1. Start with the output level low. In standalone, select your interface
   in **Options**. In a DAW, insert MagicFoot on a monitored guitar track
   and use stereo output to hear the panned taps.
2. Choose **Clean Amp** for a basic tone or **Tokyo Nights** to hear the
   eight-tap delay. Use **Patch Trim** to balance presets and **Global Output**
   to set the listening level.
3. For a capture, open **EDIT AMP / DIST**, select **NAM Capture**, then
   **LOAD .NAM**. Choose the matching instrument input profile and play
   your loudest chords during **Test 10s**.
4. Open **EDIT SPX** to try MicroPitch or SPX Infinity. Choose **MIDI LEARN**
   on the main screen to assign a pedal. Use **SAVE AS** to keep your sound.

## Current features

| Phase | What changed | Where to find it |
| --- | --- | --- |
| MF-1 | Block-based NAM processing, capture crossfades and rate-conversion latency compensation | [NAM captures](#nam-captures) |
| MF-2 | Single-clock SPX processing at steady settings, cached coefficients and sleep after tails drain | [SPX levels and routing](#spx-levels-and-routing) |
| MF-3 | HQ Pitch, MicroPitch and stereo phasing with 4, 6, 8 or 12 all-pass stages | [Pitch and phasing](#mf-3-pitch-and-phasing) |
| MF-4 | Eight-line modulated feedback delay network with Freeze | [SPX Infinity](#mf-4-spx-infinity) |
| MF-5 | Advanced Gate, nine interface profiles, stereo peak check and optional Ceiling 4x | [Gate and output](#gate-and-output) |
| MF-6 | 25 MIDI CC targets, pedal curves, channel filtering and toggle or momentary switches | [MIDI Learn](#midi-learn) |

## Download (Windows x64)

[Download MagicFoot v0.2.0](https://github.com/tporret/Magic-Foot-VST/releases/download/v0.2.0/MagicFoot-v0.2.0-Windows-x64.zip).
Extract the ZIP and copy the entire `MagicFoot.vst3` folder to
`C:\Program Files\Common Files\VST3\`, then rescan plugins in your DAW.
Alternatively, run `MagicFoot.exe` from the extracted `Standalone` folder.
Keep the accompanying `Licenses` folder with the standalone app.
The binaries are unsigned and may trigger Windows security warnings. If Windows
reports missing runtime DLLs, install the Microsoft Visual C++ 2015-2022
Redistributable for x64.
This release has not yet passed pluginval or a real-DAW smoke test.

MagicFoot's original source is licensed under
[AGPL-3.0-or-later](LICENSE). Third-party components have their own licenses;
see [ThirdPartyNotices.txt](ThirdPartyNotices.txt) and the bundled licenses.

## Modules and presets

MagicFoot opens on the **Modules** screen. Use **Delay** to switch the
8-Tap Modulated Delay in or out without changing its settings. **Edit Delay**
opens the tap grid, timeline, mix, and feedback controls; **Modules**
returns to the overview. The module switch is saved with the session and can
be automated. When off, the output fades to dry while the delay continues
running internally, so switching it back on can reveal echoes already in flight.
The red-LED footswitches control Amp / Dist, Delay, Modulation / Pitch and Reverb. The
**Rack Bypass** switch bypasses the entire rack (red means bypassed), without
changing the module switches. It is saved and automatable, and fades between
the processed and dry signal. The rack continues running when bypassed through
this control. The three top knobs adjust delay mix, delay feedback, and reverb
mix; their detailed controls remain available in the module editors.

All editors share the purple chassis, brushed-silver bezels and lime LCD
readouts. The detailed editors retain their full-width controls inside a
scrollable body and open at a height that fits the display. Resize vertically
or use the scrollbar / mouse wheel over the page background to reach lower
controls; the header and **< MODULES** button stay fixed. The compact SPX
pages use tighter preview padding and control rows. Use **< MODULES** to
return to the footswitches. The header
toggle controls the current module (Modulation on the SPX
Routing tab). Delay uses **TAPS 1-8** and **FILTERS & LFO** matrix pages.

The main-screen preset display selects saved MagicFoot presets and imported
patches. **SAVE AS** creates a new `.mfpreset` containing all delay, modulation,
reverb, routing, and enable parameters. Presets are stored in the user's
application-data `MagicFoot/Presets` folder and appear when the editor opens.
Existing names are not overwritten; choose a different name. An asterisk marks
settings changed since selection. Imported patch banks and the selected preset
name remain available when the editor is closed and reopened, independently for
each plugin instance. DAW sessions embed the imported patches and restore the
selection and edited settings without needing the original patch file.

The Modules screen has an active **DIST MULTI / AMP MULTI** card. It shows an
ACTIVE/BYPASSED badge, an **Amp / Dist On** toggle, a **Mod > Dly > Rev**
series-chain toggle, and an **EDIT AMP / DIST** button. The **Dual-Effect
Parallel** and **Dual-Effect Series** cards select the delay/reverb routing
(the same setting as EDIT SPX). Clicking the active mode again returns to
normal routing.

### Rack levels

Use **Patch Trim** (-24 to +12 dB) to balance a sound after all effects, then
use **Save As** to keep the adjustment. **Global Output** (-60 to +12 dB)
stays fixed when switching patches and is stored in the host session.
Double-click either slider to reset it to 0 dB.

The IN and OUT meters show sample peaks in dBFS. The default Live limiter
caps the active rack at -1 dBFS. Rack and host bypass preserve the dry signal
with the same reported delay. Bypassed audio is unprotected.
Reselect a factory preset to load its calibrated trim. Older saved patches
open at 0 dB trim. The 33 factory trims balance RMS measurements of two
synthetic plucks, so pickup level and playing dynamics can still affect loudness.

## Gate and output

Open **EDIT AMP / DIST** and scroll below the compressor for the two
gain-reduction meters and controls. The gate is inside the amp section.
Master Output applies to the entire active rack, even with the amp off.

- **Classic** retains the original gate. Set Threshold above zero to enable
  either gate. Attack, Hold and Decay are shared.
- **Advanced** opens at the existing threshold and closes at a lower level
  set by Hysteresis. Start with 6 dB of hysteresis and 30 dB of attenuation
  to preserve sustain. Raise attenuation for tighter stops. Detector HPF
  reduces triggering by low-frequency rumble without filtering the guitar.
  Set it to zero to disable the detector filter.
- **Live** uses sample peaks with no added lookahead delay and a 100 ms release.
- **Ceiling 4x** estimates intersample peaks with a 16-tap interpolator per
  fractional phase, stereo-linked lookahead, a 96-sample gain ramp and an
  adjustable release of 10 to 1500 ms. The target ranges from -12 to 0 dBTP.
  The detector is an estimate. Leave headroom for encoding or resampling.
  Studio protection adds 128 samples (2.67 ms at 48 kHz) to any NAM rate
  conversion delay. Change modes with playback stopped to give the host
  time to update compensation and the lookahead buffer time to refill.

Older presets and sessions default to Classic and Live. The seven additional
parameters are appended after MF-4 for host automation. Saved user presets
and DAW sessions recall them. Factory song selection retains output protection.

## MIDI Learn

Enable your controller in the standalone audio/MIDI settings or route MIDI
to MagicFoot in the DAW. The **MIDI LEARN** button on the main screen flashes
green on incoming CC messages. Open it, choose a target and press **LEARN**.
Move one controller or press a footswitch. The first CC assigns the control
without changing the target. Use **CANCEL**, **DONE** or Escape to leave Learn.

- By default a new assignment listens to the incoming channel. Select
  **Learn on all channels** before learning for Omni. Relearning a CC moves
  overlapping assignments. Channel-specific bindings on disjoint channels
  can coexist. Clear removes the current binding. Reset All requires a second
  click and restores the original eight mappings.
- Expression controls offer minimum and maximum percentages of normalized
  control travel, inversion, and linear, slow-start or fast-start curves.
  For a volume pedal, choose Global output and set a safe maximum before
  playing. For pitch sweeps use Pitch 1 or Pitch 2 with Dual Pitch active.
- Toggle changes on a rising edge at 64. Momentary follows the switch state.
  Invert supports active-low hardware. Infinity Freeze requires SPX Infinity.
- Factory defaults are Omni CC 11 for delay mix, 1 for feedback, 2 for
  reverb mix and 80 through 84 for the five footswitches in screen order.
- The map is part of standalone and DAW session state. Changing patches keeps
  the controller layout. A .mfpreset contains the sound settings only.
- Incoming CCs drive DSP with the existing parameter smoothing. Dense moves
  are grouped within 16 samples to bound processing cost. The editor and
  host receive the latest values on the 30 Hz message timer. Host automation
  recording can therefore be coarser than the sound heard during playback.

Program changes, MIDI notes and MIDI clock sync remain unsupported.

## NAM captures

Select **NAM Capture**, appended after the existing Amp / Dist types, then
use **LOAD .NAM** below the selector. The backlit readout shows the capture's
filename or a loading/error status. Mono NAM captures use the existing chain:
Input Trim -> Compressor -> Noise Gate -> 3-Band Pre-EQ -> NAM ->
Amp Master -> 4-Band Post-EQ -> Speaker Sim. Stereo inputs are averaged before
the core and its mono output feeds both channels. The built-in voicing,
Tone and Presence stages are not applied to NAM captures.
The existing host `ampType` parameter retains its original 20 choices and
normalized automation curve. The editor's additional NAM entry controls the
new `namCaptureEnabled` host parameter, appended before input calibration;
selecting a built-in type in the editor turns NAM off without changing old automation.

**Amp Gain** becomes a -24 to +24 dB input drive trim (0 dB at the existing
midpoint, 5). **NAM Input Calibration** (`namInputCalDbu`) is a new host
parameter appended last: 0 to +24 dBu, default +12 dBu at 0 dBFS sine.
Set it to your interface's measured Hi-Z headroom. Input gain in dB is
`namInputCalDbu - input_level_dbu + Amp Gain trim`; captures without
`input_level_dbu` use +12 dBu. Amp Master retains its existing output-level
curve. Loading a capture turns Speaker Sim **Off**; enable it manually for
DI/head-only captures. Saved speaker overrides survive state/preset restore.

Models are normally constructed and prewarmed off the audio callback. Atomic
hazard-pointer handoff keeps locks, allocation and model destruction out of
realtime audio processing. Host restores use a loader worker; an offline
render waits for a pending restore before its first block and applies restored
amp and rack-bypass settings without their normal activation ramps. `prepareToPlay`
rebuilds the model for the host rate. Models run at their `sample_rate` (8-384 kHz);
legacy files without it use 48 kHz with a status warning. Different host/model
rates use the same 64-tap streaming sinc kernels as the SPX clock conversion,
without PCM quantization. Matched rates add zero latency. For other rates the
converter pads its group delay to ceil(32 + 32 * hostRate / modelRate) host
samples. MagicFoot reports this delay while NAM is selected and delays the
dry and bypass paths accordingly. Live latency changes are reported on the
message timer. Model receptive field is excluded from processing latency.

MF-1 processes up to 32 host samples per NAM batch. Live replacements warm
up the new converter and crossfade over 10 ms. On the NAM page choose an
interface profile at minimum instrument gain, pad and boost off, or set Input
Cal manually. Test 10s measures raw peaks while you play your loudest chords.
It displays separate peak readings for stereo input and a single reading
for mono. CLIP means a sample reached full scale. Reduce hardware gain
and repeat the check. The test leaves gain and calibration unchanged.
Profiles write the numeric dBu calibration into the preset. A peak reading
alone cannot determine an interface's analog calibration.

DAW state and version-3 `.mfpreset` files store the absolute path, a relative
fallback (relative to the preset folder, or working directory for host state),
and the complete successfully loaded JSON. Embedded JSON is authoritative on
restore, preserving the tone if the file is moved or replaced. Without embedded
data, absolute then relative paths are tried. Missing/invalid captures display
an error and mute the NAM stage instead of playing a stale capture. Files are
limited to 32 MiB; stereo/multi-channel NAM models are explicitly rejected.
Version-1/2 presets keep their original Amp Type selection and default the new
calibration to +12 dBu.

The build fetches MIT-licensed **NeuralAmpModelerCore**, pinned to
`d3189ed482ded880c128bf312941266c4fa5ceec`, plus its Eigen dependency.
CMake 3.24+ and a C++20 compiler are required for the core (MagicFoot remains
C++17). Distributed plugin/standalone builds include third-party notices and
licenses. Eigen is MPL-2.0 with additional compatible licensed components;
its unmodified source is available at the revision linked in those notices.
`NamTests` checks drive/calibration, routing, sample-rate conversion, capture
swapping, missing-file recovery and host/preset round-trips.

The Release `BenchmarkTests` target takes paths to a NAM model, a UB99 bank
containing `AH Chorus1`, and a stereo 44.1 kHz WAV of at least 20 seconds:
`BenchmarkTests <model.nam> <bank.ub9> <input.wav>`. It reports headless
callback timings, identity-model conversion delay versus host-reported latency,
and input/output stereo metrics for seconds 2–20 of the WAV. The stress
configuration and signals are defined in the benchmark source. Timing is not a
live-host deadline or CPU measurement.

The default benchmark enables a NAM amp for its chorus measurement.
For a patch-only comparison, follow the [MF-7 procedure](MF7-AH-Chorus1.md).

## Eight-tap delay

The delay editor offers **Parallel** (each tap gets the input), **Series**
(enabled taps feed the next enabled tap), and **Dual Series** (taps 1–4 and
5–8 form separate chains). All enabled taps can contribute to the wet output;
level and pan shape that output, not the signal sent to the next stage. The
timeline shows individual base times, not cumulative arrival times.
After a tap fades off, it stops recording and writes silence; switching it
back on cannot replay an old echo from a previous trip around its delay buffer.
**Feedback Low Cut** and **Feedback High Cut** shape the recirculated signal
in each tap, leaving the first pass unfiltered. A cutoff of 0 Hz bypasses that
filter. Existing sessions stay in Parallel with both filters off.

MagicFoot supports mono-in/mono-out, mono-in/stereo-out, and
stereo-in/stereo-out. With a true mono input and stereo output, the dry signal
goes to both channels at equal level and each wet tap follows its pan setting.
With stereo input, the dry channels stay separate and each tap pans the average
of its two delayed inputs. In mono-out mode, tap pan is ignored. Tap pan uses a
unity-centre balance law: a tap at Level 1.0 matches the dry level whether it
is centred or hard-panned, and panning only attenuates the opposite side
(`1 - |pan|`). The default patch (eight taps at Level 0.45, pans ±0.65)
measures about −1.3 dB below dry at 100% wet on plucked notes
(`SpxPluginTests`). Existing sessions keep their saved tap levels, but
non-hard-panned taps get louder (a centred tap gains the full 3 dB).

Each tap's LFO sweeps its delay time around the base time. Depth is 0–20 ms in
either direction and phase offset is 0–360 degrees. The global **Tap LFO
Hardware Range** parameter selects the rate control: on (default for new
instances and UB99 imports) uses each tap's *LFO Hardware Rate*, 0.05–40 Hz on a
log curve with about 60% of the travel below 3 Hz; off uses the original
*LFO Rate* parameters (0.05–10 Hz, unchanged automation curve). Sessions and
version-1 presets saved before this switch existed load with it off.
The swept delay stays within 1–2700 ms. Depth defaults to zero, including when
loading older sessions. For a chorus-like sound, try two short taps at 20 ms,
pan them apart, and set both to 0.5 Hz and 2 ms depth with phases of 0 and 180
degrees.

The delay remains a general-purpose foundation, not a verified emulation of
Yamaha hardware. The hardware-style UI does not imply hardware audio parity.

The editor can open a UB99 V1.00 `.ub9` bank and list eight-band parallel
(`0x01`) and series (`0x02`) delay patches. Import selects the corresponding
routing and maps the same delay times, tap levels/pans, independent feedback
amounts, and wet/dry balance. The series mapping was cross-checked against the
public field table and the `EMTC 2 1` patch in `Delays.ub9`; it does not claim
hardware audio parity.

Per-tap modulation speed (SPD), depth (DPT) and phase (PHS) are mapped through
a per-algorithm scaling table keyed by algorithm ID. Yamaha publishes no Hz/ms
tables for these fields, so every modulation mapping is tagged
`PROVISIONAL_APPROX` (logged on import and noted in the status line):
speed raw 0–70 → 0.1–3 Hz and 70–100 → 3–18 Hz (exponential segments), depth
raw 0–100 → 0–5 ms delay excursion, phase Normal/Reverse → 0/180 degrees.
The raw UB99 values are stored with the session and `.mfpreset` (version 2)
together with a per-field `isUserModified` flag. Any user or host edit of an
imported field sets the flag; on load, unedited fields are re-derived from
their raw values with the current calibration, while edited fields keep their
saved value. Metadata keys are namespaced (`dly.tapN.speed`, `dly.feedback`,
`rev.time`, …); importing a combined Delay+Reverb patch replaces the metadata
with its own `dly.*`/`rev.*` fields, so edit tracking and re-derivation work the
same way for combined patches.

Each tap also maps its filter, waveform and LFO sync, all `PROVISIONAL_APPROX`
because Yamaha publishes no tables for them. Edit these in the delay editor's
`FILTERS & LFO` page, which exposes per-tap HPF/LPF sliders, waveform
selectors and LFO-source selectors:
LCF raw 0 = Thru, 1–100 → 20–800 Hz high-pass; HCF raw 0 = Thru, 1–100 →
20 kHz–800 Hz low-pass (both one-pole, applied to the tap read, so they also
filter that tap's feedback); WAV Sine, or the bank's W.F. setting (Triangle,
Saw Up, Saw Down); SYN selects which tap's LFO this tap follows (LFO sharing,
not tempo sync). Other UB99 algorithms are not imported.

Combined Delay+Reverb imports tag fields with published 02R96 manual values as
`VERIFIED_MANUAL` (delay/pre-delay times, feedback %, balance, density, high
ratio, HPF Thru/21.2 Hz/8 kHz and LPF 50 Hz/16 kHz/Thru endpoints); interior
HPF/LPF steps use the nominal 1/12-octave series and, with mix, reverb time and
diffusion, are `PROVISIONAL_APPROX`. The 02R96 version has SYNC/NOTE tempo
fields, but the UB99 Delay+Reverb record defines none (codes 0x00–0x21; unused
codes are zero in the fixture bank), so there is no tempo sync to import.

## SPX-inspired modulation, pitch and reverb (experimental v1)

The main screen has separate **Modulation / Pitch** and **Reverb** enable
footswitches; **EDIT SPX** groups the detailed controls into three fixed,
tabs: **MODULATION & PITCH**, **REVERB & EARLY REFLECTIONS**,
and **SPX ROUTING & WET EQ**. The shared Vintage Clock is in Routing.
The animated quadrature LFO, EQ curves, reflection pattern and decay envelope
are parameter previews, not live audio measurements. Both modules default to **disabled**,
including when restoring sessions made before these parameters existed.
In normal routing the delay runs first; **SPX Routing**
then selects Modulation -> Reverb, Reverb -> Modulation, or parallel branches.
Parallel sums each branch's change from dry, so a lone enabled branch keeps its
own Mix; the sum is scaled down only when the two Mix values exceed 100% together.
The 8-tap delay's enable control remains available on the main screen.

Modulation offers **Symphonic**, **Stereo Phasing**, **Tremolo**, **Dual Pitch**,
**Chorus** and **Flange**. Symphonic uses a mono-fed, multi-voice interpolated
delay ensemble with phase-offset LFOs; its shelf/parametric EQ is on the wet
output. Dual Pitch uses two overlapping read heads per voice, with independent
semitones, cents, pre-delay, signed feedback, level and pan.

### MF-3 pitch and phasing

Open **EDIT SPX > MODULATION & PITCH** and enable Modulation. Choose
**Dual Pitch** in Modulation Mode, then select a **Dual Pitch Engine**.

- **Classic** keeps the original time-domain shifter and Pitch Mode window.
- **HQ Pitch** adds four-point interpolation, a direct unison tap and a
  20 ms crossfade between stationary delay taps. Pitch Mode sets the grain
  window. Try +12 st on voice 1, Fine 1 at zero and Level 2 at zero.
- **MicroPitch** fixes the window at 50 ms. Try both voices at 0 st, Fine
  at -8 and +8 cents, delays of 12 and 19 ms and 25% Modulation Mix.
  Width folds the panned pair toward mono. Crossfeed routes feedback
  between voices and is audible when feedback is above or below zero.

Both enhanced engines soften feedback with saturation. These are original
time-domain designs. They do not decode Yamaha HQ Pitch patches or add
spectral transposition. The dry path retains its existing timing.

For **Stereo Phasing**, choose **Classic** for the original short delays or
select 4, 6, 8 or 12 all-pass stages. Start at 50% Modulation Mix to hear
the notches. Rate and Depth control the sweep. Stereo Offset separates the
two LFOs by 0 to 180 degrees. Vintage has a lower centre frequency and a
narrower sweep than Modern. Use signed Modulation Feedback for resonance.
Stage and engine changes fade the wet signal out and back in.

The six new controls are appended after Global Output for DAW automation.
Older presets and mapped UB99 patches default to Classic.

Chorus now uses the saved **Modulation Delay**, including on imported MULTI
patches. To reproduce the previous fixed chorus timing, set it to **15 ms**.

Reverb offers **Reverb** (Hall, Room, Stage, Plate), **Early Reflections**,
**Gate Reverb**, and **Reverse Gate**. The Classic late tank uses eight
parallel combs and four all-pass diffusers after an early-reflection network.
Low/Mid/High feedback gains follow `g = 10^(-3 * delaySeconds / bandRT60)`.
High/Low Ratio scale the corresponding decay times. ER modes use up to 19
reflections with room-size scaling, density, diffusion, liveness and signed
feedback. Gate/Reverse Gate are finite reflection envelopes, not offline
reversal of the incoming audio. The Reverb algorithm also offers an
input-envelope gate. Its **Gate Decay (raw)** acoustic mapping is provisional.
**Reverb Type** labels show the alternatives for Reverb / ER / Gate; only the
appropriate entries are selectable.

### MF-4 SPX Infinity

Open **EDIT SPX > REVERB & EARLY REFLECTIONS**, enable Reverb, set
**Reverb Algorithm** to **Reverb** and choose **SPX Infinity** in
**Reverb Engine**. Classic remains the default. Early Reflections,
Gate Reverb and Reverse Gate retain their original paths.

For a first ambient sound, try Hall, Reverb Time 10 s, Initial Delay 30 ms,
Diffusion 8, ER / Reverb Balance 85%, Infinity Size 130%, Mod Rate 0.3 Hz,
Mod Depth 25% and Reverb Mix 30%. Play a chord, let the tail build for
a second, then engage **FREEZE**. Leave some dry signal to solo over it.
If ER / Reverb Balance is zero, the late tank is inaudible.

Infinity uses eight modulated delay lines with an orthogonal Householder
feedback matrix. Size scales delay lengths from 25% to 200%. Mod Rate
and Mod Depth control movement. The existing High and Low Ratios colour
the decay. Reverb Time is a nominal decay target.

Freeze fades out new excitation and early reflections over 20 ms. Integer
delay taps keep the late field circulating without interpolation loss.
Reverb clock changes wait until release. An enabled frozen tank reports
an infinite host tail. Release Freeze before a finite offline bounce.
Bypassing the module allows its internal tail to drain and sleep.

The five controls are appended to the automation list. Presets and DAW
state store settings including Freeze, never the captured audio. After
loading a frozen preset into an empty tank, release Freeze and play a new
chord to refill it. Switching engines resets the tank during a wet fade.

### SPX levels and routing

Classic wet levels are calibrated so 100% wet sits within about ±2.5 dB of dry on
sustained material (`spx::Tuning::earlyMakeup` / `lateMakeup`; measured by
`SpxTests`). Mix is a linear dry/wet crossfade, so 50% dips about 3 dB with a
decorrelated reverb wet. Early-reflection loudness is normalized across ER
Number/Density/Liveness on the outputs only, keeping ER feedback loop gain
unchanged; ER / Reverb Balance is equal-power. Very long decays (about 10 s
and up) still build up above dry on sustained input. Dual Pitch uses the same
unity-centre pan law as the delay taps, so Level 100% matches dry at any pan.
The reverb gate and stereo fold-down still
silence the wet when the gate is closed or when L and R inputs cancel.
Controls the active routing ignores are dimmed with a tooltip naming the
control that replaces them.

**Vintage Clock** crossfades between independent wet engines at 44.1 kHz and
31.25 kHz. Both directions use streaming, 64-tap Blackman-windowed sinc
resampling. Modern bandwidth targets 20 kHz; Vintage targets 12 kHz and adds
16-bit rounding/saturation. These are finite filter transitions, **not an
ideal brick-wall filter or a measured converter model**. Host rates also limit
available bandwidth. Resampling adds approximately `32 / hostRate + 32 /
internalRate` seconds to each wet module, in addition to its effect delays.
SPX adds no host compensation for its wet effect delays. MF-2 runs only the
selected clock at steady settings. During a clock change both engines run
while the new clock fades in from a clean history. Differences in delay and
phase can temporarily change wet level. Once disabled, each module fades
out, drains on silence for its estimated tail, then sleeps. A quick re-enable
during that interval can recover the tail. Static coefficients and pitch
ratios are cached. Dynamic filtering continues tracking the envelope.

The two **Wet EQ** peak bands and **Wet Dynamic Filter** are optional
MagicFoot additions on the reverb wet output, not authenticated controls
present in every Yamaha program. Their defaults are neutral/off.

Symphonic is a 4-tap ensemble: taps use LFO phases 0/90/180/270
degrees, taps 1 and 3 pan left and taps 2 and 4 pan right, with a crossfeed
constant (`spx::Tuning::crossfeed`, 0.3, provisional). Tap base offsets differ,
so L and R differ slightly even at depth 0, but nothing is modulated then.
**Modulation Wet High Pass / Low Pass** (0 = Thru) are one-pole damping
filters on the modulation wet path only. SPX Routing **Reverb + Symphonic**
feeds both effects from the dry input and computes
`out = dry + symLevel * symWet(dry) + revLevel * revWet(dry)`. The Symphonic
wet never reaches the reverb. **Reverb + Symphonic Level** and **Reverb /
Symphonic Balance** set `symLevel = level * (1 - balance)` and
`revLevel = level * balance`. This balance law is provisional.

## AMP MULTI / DIST MULTI amp engine (experimental)

The `amp*` parameters run before the delay and SPX modules in this fixed order:
input trim (-15 / -25 dBm, +10 dB) -> compressor -> noise gate (threshold, attack, hold,
decay) -> 3-band pre-EQ (low shelf, peak, high shelf, plus Pre EQ Level) ->
amp/distortion shaper -> 4-band parametric post-EQ -> bypassable speaker sim.
The core is mono: inputs are averaged and the result is sent to both outputs.

The shaper runs at 4x oversampling with 8th-order Butterworth filters. Its
small-signal gain is normalised, and Master is the output level. The 20 types
(Clean/Crunch/Drive/Lead/Heavy amps plus Overdrive, Distortion, Fuzz, Tube and
Solidstate stompboxes) are pre-/de-emphasis and waveshaper voicings in
`amp::Calibration`. Speaker sim **Off** bypasses the cab when you run into a
real amp or cab. All voicings and cabinets are `PROVISIONAL_APPROX`
behavioural hypotheses, not measured Magicstomp models.

The **EDIT AMP / DIST** page offers these controls:
- type (all 20 models), input trim, gate, Gain, Tone, Presence and Master;
- a cabinet model and a **Speaker Sim** bypass toggle, which restores the last
  cabinet when turned back on;
- two EQ response displays: **Pre-Clipping** (3-band) and **Post-Clipping**
  (4-band parametric).

On the EQ displays, drag a numbered handle to set frequency and gain, and use
the mouse wheel over a handle to change Q.

Supported import IDs are Amp Simulator `08`, AMP MULTI `37`-`3A`, Distortion
`2F` and DIST MULTI `3B`-`3E`.

The MULTI algorithms also import their modulation, delay and reverb sections:
- **Modulation (`mod.*`):** Chorus/Flange/Tremolo/Phaser map to the SPX Chorus,
  Flange, Tremolo and Stereo Phasing modes. Wave, speed, depth, delay and level
  are mapped. Flange/Phaser feedback (`mod.feedback`, raw 0-99 -> -99..+99 %)
  drives the new **Modulation Feedback** parameter. Its 50 % default is the
  previous fixed flange loop gain; older sessions and presets saved in Stereo
  Phasing load it as 0 %, so they sound the same as before.
- **Delay (`dly.*`):** time, L/R taps (a percentage of the delay time), feedback,
  level and the HPF/LPF are mapped. Delay High (`dly.highRatio`, raw 0-9 ->
  0.1-1.0) drives **Feedback High Ratio**, a high shelf in the feedback loop
  (provisional 3 kHz crossover; 1.0 = flat). Non-MULTI delay imports reset it to 1.0.
- **Reverb (`rev.*`):** pre-delay, time, high ratio, diffusion, density and level are mapped.
- **Compressor (`comp.*`, AMP MULTI and DIST MULTI, shared offsets):** threshold (`0x04`, 2 bytes,
  raw 0-540 -> -54..0 dB), ratio (`0x34`, 1:1..inf:1), attack (`0x35`, 0-120 ms),
  release (`0x36`, raw 0-127 -> 5.8 ms..11.5 s), knee (`0x37`, 0-5) and level
  (`0x38`, raw 0-36 -> 0..+18 dB). All are `VERIFIED_MANUAL` except interior
  release steps (`PROVISIONAL_APPROX`). `CompEngine` is a feed-forward peak
  compressor with dB-domain attack/release and makeup gain; it is an exact
  bypass when off or at 1:1 with 0 dB level. Non-MULTI imports turn it off.
  The Amp / Dist page has a compressor strip with a live gain-reduction meter.

Choosing **Stereo Phasing** by hand sets Modulation Feedback to 0 % (SPX
behaviour) unless you have edited feedback since the last import; choosing
Flange restores 50 %.

These MULTI patches turn on the **Mod > Dly > Rev** chain (`ampMultiChain`), so
audio runs amp -> modulation -> delay -> reverb in series. Each block keeps
its own mix and enable state. A Dual-Effect routing mode overrides this chain.

The modulation speed
curve, the signed feedback encoding (`raw * 2 - 99`), the reverb/delay High
scaling and the tap-percentage interpretation are `PROVISIONAL_APPROX`.

On AMP algorithms the Treble/High Mid/Low Mid/Bass knobs become
post-EQ band gains (`(knob - 5) * 2.4 dB`, provisional). Distortion algorithms
have no cab field, so the speaker sim is set to Off. Values with exact manual
units are `VERIFIED_MANUAL`: gains and levels (0-10), EQ gains (-12 to +12 dB),
and EQ frequency and Q endpoints (Yamaha Magicstomp Effect List p.4: Q
0.100-20.0). Yamaha publishes no interior steps; frequency uses a 128-step
exponential (raw 0-127) and Q a 100-step exponential (raw 0-99), consistent
with factory-bank bytes. Interior EQ frequency/Q curves, cab types
other than Off, and gate decay index 70 (reconstructed) are
`PROVISIONAL_APPROX`. Imported fields use the `amp.*`, `cab.*`, `preEq.bandN.*`,
`postEq.bandN.*` and `sym.*` keys and get the same `isUserModified` tracking as
delay imports. Reverb + Symphonic (`25`) is imported. Reverb -> Symphonic
(`26`) is not.

## Factory patches

The patch list includes 33 factory patches. MagicFoot builds
the original thirteen from scratch as raw UB99 records: Init Symph, Sym + Hall, Clean Amp, Crunch
Amp, Lead Dist and Fuzz Dist, plus full-chain showcases: Liquid Lead (AMP
MULTI chorus/delay/hall lead), Surf Trem (tremolo, slapback, spring-style
room), Phase Crunch (AMP MULTI phaser), Jet Echo (DIST MULTI flanged fuzz),
Vibe Wash (DIST MULTI phaser into long echoes and hall), Ambient Swl
(Delay -> Reverb) and Shimmer 12 (Dual Pitch octave/unison). They import like
`.ub9` patches.

Twenty additional full-rig song-inspired presets are built in: No Name Streets,
Crazy Diamond Shine, Bottled Message, Raining Purple, Hell Run, Holy Black
Sun, Too Soon Now, Witchcraft Kid, Killer Name, Happening Space Station,
Zone of Danger, Tokyo Nights, Eruption Taps, Spirit of Radio, Come As You Are,
Sultans Clean, Welcome Jungle, Lonely Boy, Big Empty and Creep Crush.
They reset the module settings on selection but preserve Rack Bypass; edit and
save a copy with **SAVE AS**. Their settings are starting points, not verified
matches to the recordings. The amp and cabinet models are provisional, and
pickup, playing technique and tempo matter.

The fixed amp-first signal path and single modulation/pitch block impose
important compromises: Diamond cannot combine phaser and rotary/chorus;
Bottled Message cannot combine flanger and chorus; Holy Black Sun uses chorus
for rotary and starts clean (select a heavier amp type for the chorus);
Too Soon Now uses stereo tremolo, not four synchronized amp tracks;
Witchcraft Kid has fuzz and phasing but no wah or separate Plexi stage;
Killer Name starts one octave up after distortion. Assign MIDI Learn to Pitch 1 for a pedal sweep.
Happening Space Station uses a reverse-gate approximation after its
modulation and delay, not the original reverse-reverb-first FX500 chain.
No Name Streets uses fixed 357/476 ms modulated taps, not tempo sync. Hell
Run uses fixed 425/565 ms stereo taps rather than automated panning.

Tokyo Nights uses eight softly filtered, independently and subtly modulated
delay taps, not a phase-perfect multiband chorus; a small amount of pitch
modulation remains. Eruption Taps uses a fully wet 375 ms delay; perform swells
with the guitar volume control or a volume pedal before MagicFoot. Lonely Boy
places its octave-down pitch effect after the fuzz rather than before it, and
uses spring-like early reflections, not a spring tank. Come As You Are and
Creep Crush start clean; MagicFoot has no separate dirt toggle alongside the
clean amp. For a dirtier section, change the amp type and gain in **EDIT AMP /
DIST**, or save a separate edited preset. For Creep Crush's chorus, try
Distortion 2 at gain 7.5, pre-EQ band 2 at 800 Hz / -4 dB and post-EQ band 3
at 2 kHz / +3 dB, and switch off modulation. All delay times are fixed, not
tempo-synchronized.

### Patch import and parameter provenance

The main-screen **LOAD PATCHES** accepts `.ub9`, Magicstomp UB99 bulk `.syx`, and `.mid`/`.midi`
files containing those bulk messages. Supported SPX-family IDs are Reverb
`09`, Early Reflections `0A`, Gate Reverb `0B`, Reverse Gate `0C`, Symphonic `14`,
Reverb + Symphonic `25`, and Dual Pitch `19` (hex), plus the amp/distortion IDs listed above. Delay + Reverb `2A` and Delay -> Reverb `2B`
are supported experimentally. The existing delay IDs `01`/`02` remain supported.
Native SPX90/SPX900 SysEx, parameter-change-only dumps, fragmented SysEx events,
HQ Pitch and other combined-effect patch algorithms are **not supported**.

The SysEx reader requires complete start/common/effect/end sequences, checks
7-bit data, lengths, checksums and block order, and rejects incomplete files
without changing the current bank. Patch mappings are range-checked before
applying any parameters. Single-effect import selects the matching module and disables the
other modules. Delay/reverb import enables both and disables modulation.
Imported patches are not full MagicFoot presets; use **SAVE AS** after editing
if a full-module preset is needed. The imported bank list is not saved in the session.
Importing an SPX patch resets the optional MagicFoot EQ/filter and routing to
their defaults. Importing a delay patch retains the earlier delay-import
limitations described above. MIDI files are containers only.

### Combined delay and reverb

Combined patches use two delay taps with independent output times and a shared
feedback time and signed feedback gain. Zero delay times are limited to 1 ms.
The delay HPF/LPF indices are approximated as feedback-loop filters using the
existing SPX display conversions; delay High Ratio is not implemented. Reverb
uses the existing behavioural Hall algorithm with defaults for fields absent
from the combined patch. Stereo delay taps use the existing mono-averaged
input/pan policy, not a verified Yamaha stereo layout.

In EDIT SPX, **Delay / Reverb Routing** selects normal, parallel, or series
operation. The combined router runs the delay and reverb wet-only, adds dry
once, and uses the user-specified routing equations. Its provisional linear
calibration sets delay level to `mix * balance` and reverb level to
`mix * (1 - balance)`; balance 100 is delay only. Neither this taper nor the
hardware's precise wet/dry levels or serial balance law are verified.
Combined Wet Level and Delay / Reverb Balance replace the individual mix
controls in this mode; Combined Feedback and Combined Feedback Time replace
the delay master feedback and linked feedback time. AMP / DIST MULTI also uses
these combined feedback controls. The reported delay tail estimates decay to
-60 dB from the active feedback settings; it is not a guarantee of absolute
silence. Module enable switches
fade their wet contributions. Modulation, if enabled, follows the combined
router; SPX Routing applies only in normal mode. Switching between normal and
combined routing uses separate SPX engine states, so their tails are not
transferred.

Control offsets, ranges and index-to-display mappings were cross-checked against
[MagicstompFrenzy at e19e929](https://github.com/dulnikovsky/magicstompfrenzy/tree/e19e929725d9cdba5b826b36e0cd47d0f833b346):
`magicstomp.h`, `mainwindow.cpp`, and the Symphonic, Dual Pitch, Reverb,
GateReverb, DelayReverb, DelayMulti, ReverbTime, Exp, HPF and LPF widget definitions. These are protocol
facts used by an independently written implementation; no third-party DSP,
ROM, presets or audio assets are included. Nonlinear frequency and reverb-time
controls store the original discrete indices and show converted units.
The public editor's exponential display approximations are **not verified
Yamaha rounding/scaling curves**. Its explicitly uncertain Q and gate-decay
indices are retained rather than presented as authenticated acoustic values.
No official service-manual converter curve has been verified or implemented:
in particular, this version does **not** claim a 50/15 us emphasis model.

DSP hypotheses live in `spx::Tuning` in `Source/dsp/SpxEffects.h`: voice count,
base offsets, phase spread, depth, crossfeed, reflection/comb/all-pass times,
type scales, crossover frequencies and uncertain Q/pitch/gate control laws.
Defaults are MagicFoot working settings, **not ROM-derived factory presets**.
[RaveGeneration/Symphonic](https://github.com/RaveGeneration/Symphonic) was
verified to publish documentation/presets, not open DSP source.

## MF-7 hardware matching

**Initial measurement only.** The same DI was reamped through a Yamaha
MagicStomp UB99 MkII and processed by MagicFoot with **AH Chorus1**.
The patch-only MF-6 render closely reproduces the earlier VST recording.
This comparison covers one patch and one performance.

| Measurement, 5 to 47 seconds | MagicFoot | UB99 MkII |
| --- | ---: | ---: |
| Left/right correlation | 0.0772 | 0.0788 |
| Side/mid level | -0.671 dB | -0.684 dB |
| Stereo RMS | -38.08 dBFS | -44.95 dBFS |

The stereo spread is close. The four short taps in MagicFoot move by about
1.25 ms each. The estimated hardware depths span roughly 0.68 to 1.46 ms and
appear to vary with delay time. The measured level gap also varies by passage.
The pending bypass and AH Chorus1 reamps will help isolate the recording path.
No production DSP or factory trims have been changed from this initial result.

See the [comparison report and capture instructions](MF7-AH-Chorus1.md).
The optional [analysis script](tools/compare_ah.py) requires FFmpeg, NumPy
and the local reference recordings. The [probe generator](tools/mf7_probe.py)
creates a 38-second test WAV. Neither tool is required to play MagicFoot.
Hardware calibration, pluginval and a real DAW save/reopen test remain open.

### Offline IR inspection

`tools/analyze_spx_ir.py` reads PCM16/24/32 and float32/64 WAVs. It reports up
to 24 reflection candidates in the first 100 ms, retaining file amplitudes and
channel polarity, plus noise-checked T20-to-RT60 estimates at 125 Hz, 1 kHz and
8 kHz. Unusable decay fits report a reason instead of a fabricated time.
NumPy is the only dependency; this optional utility is not part of the plugin
or required for its C++ build.

```powershell
python -m pip install -r tools\requirements.txt
python tools\analyze_spx_ir.py "C:\captures\spx-wet.wav" --output "C:\captures\spx-ir.json"
python Tests\test_analyze_spx_ir.py
```

Supply a legally usable wet-only hardware capture with known program settings.
Reflection candidates can include filter ringing, diffusion or direct sound;
they are not automatically substituted into the engine's tuning table. No
external IR pack is bundled or treated as licensed merely because it is public.

Yamaha and Magic Stomp are trademarks of their respective owner. MagicFoot is
not affiliated with or endorsed by Yamaha.

## Requirements

- CMake 3.24 or newer
- Git
- A C++20-capable toolchain (on Windows, Visual Studio 2022 with the Desktop development
  with C++ workload)
- Internet access on the first CMake configure, to fetch JUCE 8.0.15, NeuralAmpModelerCore and Eigen

## Configure and build

From the project directory:

```powershell
cmake -S . -B build
cmake --build build --config Release --target MagicFoot_VST3 MagicFoot_Standalone
```

The VST3 bundle is generated under `build/MagicFoot_artefacts/Release/VST3/`.
The standalone app is generated under
`build/MagicFoot_artefacts/Release/Standalone/`. Run it to preview the editor
without opening a DAW. Plugin installation is intentionally disabled; copy the
VST3 bundle to your host's VST3 directory when ready to test it.

## Layout

- `CMakeLists.txt` - JUCE dependency and VST3 target
- `Source/PluginProcessor.*` - audio processor and automatable parameters
- `Source/PluginEditor.*` - tap timeline and parameter controls
- `Source/Ub99Bank.*` - UB99 V1.00 bank parser and supported-patch mapping
- `Source/dsp/MultiTapDelay.*` - real-time-safe multi-tap delay engine
- `Source/dsp/Spx*` - behavioural modulation/reverb engines and parameter table
- `Source/SpxPresets.*` - checked Magicstomp bulk reader and SPX-family mappings
- `Source/SpxEditor.*` - SPX controls and previews
- `Source/MidiLearn.h` and `Source/MidiPanel.h` - CC mappings and pedal editor
- `Source/dsp/AmpEngine.*` and `Source/dsp/NamCapture.*` - amp, gate and capture processing
- `Source/dsp/Ceiling.h` and `Source/dsp/InputCheck.h` - studio limiter and input metering
- `Tests/NamTests.cpp` - NAM, gate, limiter, MIDI and audio-thread allocation checks
- `Tests/BenchmarkTests.cpp` - optional timing and patch-only rendering tool
- `Tests/MultiTapDelayTests.cpp` - delay timing, feedback, and mix tests
- `Tests/Ub99BankTests.cpp` - bank validation and patch mapping tests
- `Tests/Vst3RoutingTests.cpp` - headless VST3 host routing and fold-down test
- `Tests/SpxTests.cpp` - DSP, bandwidth, pitch, decay, routing and protocol tests
- `Tests/SpxPluginTests.cpp` - processor/state/legacy-restore and editor tests

## Run the tests

```powershell
cmake --build build --config Release --target MultiTapDelayTests Ub99BankTests SpxTests SpxPluginTests NamTests Vst3RoutingTests
ctest --test-dir build -C Release --output-on-failure
```

For a DAW smoke test, confirm that the host negotiates one input and two outputs
for MagicFoot; a mono clip on a stereo track may still use the 2-in/2-out
layout. Play an impulse or a mono guitar clip, pan taps to opposite
sides, and check that the dry signal stays centered and the echoes land on the
expected sides. Insert a mono utility **after** MagicFoot and check that echoes
from both sides remain audible.

The UB99 file layout was cross-checked against the public
[wolery/ub99](https://github.com/wolery/ub99) utility. MagicFoot has no
dependency on that project.
