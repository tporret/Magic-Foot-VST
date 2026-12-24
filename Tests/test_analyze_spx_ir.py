import importlib.util
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

import numpy as np

script_path = Path(__file__).resolve().parents[1] / "tools" / "analyze_spx_ir.py"
spec = importlib.util.spec_from_file_location("analyze_spx_ir", script_path)
assert spec is not None and spec.loader is not None
analysis = importlib.util.module_from_spec(spec)
spec.loader.exec_module(analysis)


class AnalysisTests(unittest.TestCase):
    def test_float_wav_and_reflection_positions(self) -> None:
        audio = np.zeros((4800, 2), dtype="<f4")
        audio[240] = [0.5, -0.5]
        audio[960] = [-0.25, 0.25]
        fmt = struct.pack("<HHIIHH", 3, 2, 48000, 48000 * 8, 8, 32)
        payload = b"fmt " + struct.pack("<I", len(fmt)) + fmt
        payload += b"data" + struct.pack("<I", audio.nbytes) + audio.tobytes()
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "fixture.wav"
            path.write_bytes(b"RIFF" + struct.pack("<I", len(payload) + 4) + b"WAVE" + payload)
            rate, decoded = analysis.read_wav(path)
            np.testing.assert_array_equal(decoded, audio)
            candidates = analysis.reflection_candidates(decoded, rate)
            self.assertEqual([tap["time_ms"] for tap in candidates], [5, 20])
            self.assertEqual([tap["gain"] for tap in candidates], [0.5, -0.25])
            output = Path(directory) / "report.json"
            subprocess.run([sys.executable, "-B", str(script_path), str(path), "--output", str(output)],
                           check=True, capture_output=True, text=True)
            report = json.loads(output.read_text(encoding="utf-8"))
            self.assertEqual(report["sample_rate"], 48000)
            self.assertEqual(len(report["reflection_candidates"]), 2)
            self.assertEqual(set(report["decay_bands_hz"]), {"125", "1000", "8000"})
            integers = [-8388608, -1, 0, 1, 8388607]
            pcm = b"".join(value.to_bytes(3, "little", signed=True) for value in integers)
            fmt = struct.pack("<HHIIHH", 1, 1, 48000, 48000 * 3, 3, 24)
            payload = b"fmt " + struct.pack("<I", len(fmt)) + fmt
            payload += b"data" + struct.pack("<I", len(pcm)) + pcm + b"\0"
            wav = b"RIFF" + struct.pack("<I", len(payload) + 4) + b"WAVE" + payload
            path.write_bytes(wav)
            _, decoded = analysis.read_wav(path)
            np.testing.assert_array_equal(decoded[:, 0], np.array(integers) / 2 ** 23)
            path.write_bytes(wav[:-1])
            with self.assertRaises(ValueError):
                analysis.read_wav(path)

    def test_exponential_decay_and_antiphase_channels(self) -> None:
        rate = 24000
        time = np.arange(rate * 2) / rate
        mono = np.sin(2 * np.pi * 1000 * time) * np.exp(-np.log(1000) * time / 0.7)
        audio = np.column_stack((mono, -mono))
        decay = analysis.band_decay(audio, rate, 1000)
        self.assertAlmostEqual(decay["rt60_seconds"], 0.7, delta=0.03)
        self.assertGreater(decay["r_squared"], 0.99)

    def test_noise_and_invalid_input_are_not_successful_decay(self) -> None:
        rng = np.random.default_rng(42)
        noise = rng.normal(0, 0.01, (24000, 1))
        self.assertIsNone(analysis.band_decay(noise, 24000, 1000)["rt60_seconds"])
        self.assertIsNone(analysis.band_decay(noise, 8000, 8000)["rt60_seconds"])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bad.wav"
            path.write_bytes(b"not a wave file")
            with self.assertRaises(ValueError):
                analysis.read_wav(path)


if __name__ == "__main__":
    unittest.main()
