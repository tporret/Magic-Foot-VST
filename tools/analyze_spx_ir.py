"""Inspect supplied hardware IRs; never infer or overwrite DSP tuning automatically."""

import argparse
import json
import math
from pathlib import Path
import struct

import numpy as np
from numpy.typing import NDArray


def read_wav(path: Path) -> tuple[int, NDArray[np.float64]]:
    data = path.read_bytes()
    if len(data) < 12 or data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError("Expected a little-endian RIFF/WAVE file.")
    limit = struct.unpack_from("<I", data, 4)[0] + 8
    if limit > len(data):
        raise ValueError("Truncated RIFF file.")
    position = 12
    fmt = payload = b""
    while position + 8 <= limit:
        kind, size = struct.unpack_from("<4sI", data, position)
        position += 8
        if position + size > limit:
            raise ValueError("Truncated WAV chunk.")
        if kind == b"fmt ":
            fmt = data[position:position + size]
        elif kind == b"data":
            payload = data[position:position + size]
        position += size + (size & 1)
    if len(fmt) < 16 or not payload:
        raise ValueError("Missing WAV format or audio data.")
    code, channels, rate, _, alignment, bits = struct.unpack_from("<HHIIHH", fmt)
    if code == 0xFFFE:
        if len(fmt) < 40 or fmt[28:40] != bytes.fromhex("00001000800000aa00389b71"):
            raise ValueError("Unsupported extensible WAV subtype.")
        code = struct.unpack_from("<I", fmt, 24)[0]
    if channels < 1 or rate < 1000 or alignment != channels * (bits // 8) or alignment == 0:
        raise ValueError("Invalid WAV format dimensions.")
    if len(payload) % alignment:
        raise ValueError("Incomplete audio frame.")
    if code == 1 and bits in (16, 32):
        samples = np.frombuffer(payload, dtype=f"<i{bits // 8}").astype(np.float64) / (2 ** (bits - 1))
    elif code == 1 and bits == 24:
        octets = np.frombuffer(payload, dtype=np.uint8).reshape(-1, 3).astype(np.int32)
        integers = octets[:, 0] | (octets[:, 1] << 8) | (octets[:, 2] << 16)
        samples = np.where(integers >= 2 ** 23, integers - 2 ** 24, integers).astype(np.float64) / 2 ** 23
    elif code == 3 and bits in (32, 64):
        samples = np.frombuffer(payload, dtype=f"<f{bits // 8}").astype(np.float64)
    else:
        raise ValueError("Supported WAV encodings: PCM16/24/32 and IEEE float32/64.")
    if not np.all(np.isfinite(samples)) or not np.any(samples):
        raise ValueError("Audio contains non-finite values or only silence.")
    return rate, samples.reshape(-1, channels)


def reflection_candidates(
    samples: NDArray[np.float64], rate: int, count: int = 24, window_ms: float = 100
) -> list[dict[str, float | int]]:
    if count < 1 or count > 64 or not math.isfinite(window_ms) or window_ms <= 0:
        raise ValueError("Use 1-64 candidates and a positive finite reflection window.")
    audio = samples[:max(1, int(rate * window_ms / 1000))]
    magnitude = np.max(np.abs(audio), axis=1)
    padded = np.pad(magnitude, (1, 1))
    peaks = np.flatnonzero((magnitude > padded[:-2]) & (magnitude >= padded[2:]))
    threshold = float(np.max(magnitude)) * 0.01
    separation = max(1, round(rate * 0.001))
    selected: list[int] = []
    for candidate in sorted(peaks, key=lambda i: float(magnitude[i]), reverse=True):
        index = int(candidate)
        if magnitude[index] < threshold:
            break
        if all(abs(index - prior) >= separation for prior in selected):
            selected.append(index)
            if len(selected) == count:
                break
    result: list[dict[str, float | int]] = []
    for index in sorted(selected):
        channel = int(np.argmax(np.abs(audio[index])))
        result.append({"time_ms": index * 1000 / rate, "gain": float(audio[index, channel]), "channel": channel})
    return result


def octave_band(samples: NDArray[np.float64], rate: int, frequency: float) -> NDArray[np.float64]:
    omega = 2 * math.pi * frequency / rate
    alpha = math.sin(omega) / (2 * math.sqrt(2))
    a0 = 1 + alpha
    b0, b2 = alpha / a0, -alpha / a0
    a1, a2 = -2 * math.cos(omega) / a0, (1 - alpha) / a0
    result = samples.copy()
    # Two causal band-pass sections suppress leakage from other decay bands.
    for _ in range(2):
        for channel in range(result.shape[1]):
            z1 = z2 = 0.0
            for index in range(len(result)):
                value = float(result[index, channel])
                output = b0 * value + z1
                z1 = -a1 * output + z2
                z2 = b2 * value - a2 * output
                result[index, channel] = output
    return result


def band_decay(samples: NDArray[np.float64], rate: int, frequency: float) -> dict[str, float | str | None]:
    unavailable: dict[str, float | str | None] = {"rt60_seconds": None}
    if frequency * math.sqrt(2) >= rate / 2:
        return {**unavailable, "reason": "Octave band exceeds Nyquist."}
    if len(samples) < rate // 10:
        return {**unavailable, "reason": "Capture is shorter than 100 ms."}
    band = octave_band(samples, rate, frequency)
    power = np.sum(band * band, axis=1)
    noise = float(np.median(power[-max(1, len(power) // 10):]))
    integrated = np.cumsum((power - noise)[::-1])[::-1]
    peak = float(np.max(integrated))
    if peak <= 0:
        return {**unavailable, "reason": "No decaying band energy above the estimated noise floor."}
    db = 10 * np.log10(np.maximum(integrated, peak * 1e-15) / peak)
    remaining = np.arange(len(power), 0, -1)
    selected = (db <= -5) & (db >= -25) & (integrated > 10 * noise * remaining)
    if np.count_nonzero(selected) < max(16, rate // 100):
        return {**unavailable, "reason": "Insufficient -5 to -25 dB decay range above noise."}
    time = np.flatnonzero(selected) / rate
    slope, intercept = np.polyfit(time, db[selected], 1)
    residual = float(np.sum((db[selected] - (slope * time + intercept)) ** 2))
    variance = float(np.sum((db[selected] - np.mean(db[selected])) ** 2))
    r_squared = 1 - residual / max(variance, 1e-30)
    if slope >= 0 or r_squared < 0.95:
        return {**unavailable, "reason": "Decay is not sufficiently linear.", "r_squared": r_squared}
    return {"rt60_seconds": float(-60 / slope), "r_squared": r_squared,
            "fit_start_seconds": float(time[0]), "fit_end_seconds": float(time[-1])}


def analyze(path: Path, count: int = 24, window_ms: float = 100) -> dict[str, object]:
    rate, samples = read_wav(path)
    return {
        "source": str(path.resolve()),
        "sample_rate": rate,
        "channels": samples.shape[1],
        "duration_seconds": len(samples) / rate,
        "reflection_candidates": reflection_candidates(samples, rate, count, window_ms),
        "decay_bands_hz": {str(hz): band_decay(samples, rate, hz) for hz in (125, 1000, 8000)},
        "caveats": [
            "Peaks are candidates, not authenticated delay taps; direct sound, filtering and diffusion can create peaks.",
            "Gains retain file amplitude and polarity. Channels are not summed before energy analysis.",
            "RT60 is extrapolated from a noise-checked T20 fit, not a measured 60 dB decay.",
            "An IR alone cannot identify modulated/nonlinear DSP or authenticate a unique tank topology.",
        ],
    }


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("wav", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--count", type=int, default=24)
    parser.add_argument("--window-ms", type=float, default=100)
    args = parser.parse_args()
    try:
        text = json.dumps(analyze(args.wav, args.count, args.window_ms), indent=2, allow_nan=False)
        if args.output:
            args.output.write_text(text + "\n", encoding="utf-8")
        else:
            print(text)
    except (OSError, ValueError, struct.error) as error:
        parser.exit(2, f"IR analysis failed: {error}\n")


if __name__ == "__main__":
    main()
