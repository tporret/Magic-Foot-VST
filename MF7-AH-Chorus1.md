# MF-7 - AH Chorus1 initial comparison

The same DI fed the Yamaha UB99 MkII and the original VST recording. Both used AH Chorus1. The new render uses the MF-6 processor, 44.1 kHz, 512 samples per block, default trim and AH Chorus1 alone. The usual stress benchmark adds a NAM amp, so this test uses a separate patch-only path. All four local .ub9 banks containing AH Chorus1 had identical 159-byte records.

## What matches

The new render and original VST recording correlate at 0.9999997 over the full take. Subtracting the original from the current render gives a residual of -101.5 dBFS RMS. This rules out a large change in this particular patch across the updates. It does not establish a hardware match.

| 5-47 s | Stereo RMS dBFS | Peak dBFS | L/R correlation | Side/mid dB |
|---|---:|---:|---:|---:|
| DI | -39.61 | -20.90 | 1.000 | mono |
| Recorded VST | -38.08 | -19.91 | 0.0771 | -0.671 |
| MF-6 | -38.08 | -19.91 | 0.0772 | -0.671 |
| Yamaha | -44.95 | -22.33 | 0.0788 | -0.684 |

The Yamaha return is 6.88 dB lower overall. For successive ten-second sections starting at 5 s, the differences are -5.34, -2.72, -9.12 and -9.19 dB. Hardware input and return gain are unknown. Do not use this difference as a factory trim correction. After RMS matching, Yamaha energy is lower by 2.72 dB at 100-200 Hz and 2.07 dB at 200-400 Hz, then higher by 2.73 dB at 400-800 Hz. These are passage-dependent energy differences, not a measured EQ transfer function.

## Four short taps

The two independent fits use 5-25 and 26-47 seconds. Each pair below is listed in that order. Depth is one-sided deviation in milliseconds.

| Tap | Current rate Hz | Yamaha rate Hz | Current depth ms | Yamaha depth ms |
|---|---:|---:|---:|---:|
| L 23.5 ms | 0.552 / 0.548 | 0.551 / 0.549 | 1.251 / 1.248 | 0.714 / 0.682 |
| R 29.9 ms | 0.701 / 0.700 | 0.763 / 0.757 | 1.249 / 1.250 | 0.924 / 0.840 |
| R 38.0 ms | 0.770 / 0.770 | 0.886 / 0.884 | 1.243 / 1.241 | 1.172 / 1.145 |
| L 47.5 ms | 0.600 / 0.601 | 0.593 / 0.589 | 1.246 / 1.217 | 1.461 / 1.371 |

The Yamaha depth estimates cluster around 3% of the nominal delay at this patch setting. MagicFoot maps all four identical depth settings to 1.25 ms. The 38 ms right tap shows the clearest rate discrepancy. Validate the hardware law before changing any global mapping. Neither long taps nor other effects have been calibrated.

Method: phase-weighted short-time cross-correlation with the DI, 8192-sample Hann windows and 1024-sample hops. Search within +/-110 samples of each nominal short tap after estimating the direct offset. Fit sinusoidal movement on windows with a peak-to-RMS ratio above 3.7. Hardware fit R^2 ranges from 0.79 to 0.98. Direct offset estimates varied from 167 to 180 samples, which includes the recording chain. The estimates are not a measurement of standalone pedal latency.

## Next capture

Use MF7-UB99-probe.wav at 44.1 kHz. The two channels are identical. Feed one channel into the same reamp path as the original DI. Keep monitors low or muted. The probe includes a single impulse at 2 s, noise at 8-32 s and a six-second tail. Peak is -21 dBFS. Do not normalize.

1. Record the stereo hardware return with the effect bypassed.
2. Repeat with the original AH Chorus1 enabled, keeping all send and return levels fixed.

Export the full 38 seconds of each return as stereo 24-bit WAV from the same timeline start. Leave the leading silence and tails intact. Disable extra FX, fades, normalization and time stretching. If possible note input switch position, output setting and any interface gain changes. The bypass pass establishes the reference path. The processed pass helps identify tap movement, wet balance and repeat levels.

## Repeat the initial analysis

From the MagicFoot folder, build the Release BenchmarkTests target. Use a fresh output path for the patch-only renderer. The analysis script expects build-release/mf7-ah.f32. It requires FFmpeg on PATH and NumPy from tools/requirements.txt.

```powershell
.\build-release\Release\BenchmarkTests.exe --chorus-only (Resolve-Path .patches\UDstompPreset.ub9).Path (Resolve-Path VST-MagicFoot-di.wav).Path "$pwd\build-release\mf7-ah.f32"
python tools/compare_ah.py
```
