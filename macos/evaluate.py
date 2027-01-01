# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "scipy", "soundfile", "pystoi"]
# ///
"""Run the packaged file renderer on fixed, reference-aligned speech/noise mixes."""
import csv
from hashlib import sha256
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

import numpy as np
from pystoi import stoi
from scipy.signal import resample_poly
import soundfile as sf

ROOT = Path(__file__).resolve().parents[1]
APP = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "dist/Klara.app"
BINARY = APP / "Contents/MacOS/Klara"
DATA = ROOT / "build/eval"
RATE = 48000
SPEECH = slice(RATE, 7 * RATE)
GAP = slice(RATE // 2, RATE)
LIBRI = "https://librosa.org/data/audio/"
NOISE = "https://raw.githubusercontent.com/microsoft/MS-SNSD/master/noise_test/"
SAMPLES = {
    "libri1.ogg": (LIBRI + "5703-47212-0000.ogg", "a284612b46af0535f7e1873758c4387bb8369f6dbbe192ffdec1f171108f98dd"),
    "libri2.ogg": (LIBRI + "3436-172162-0000.ogg", "780e482b52f2c8a500356babf60178ce005449cc171a8537eb3ef2961eb3e855"),
    "AirConditioner_1.wav": (NOISE + "AirConditioner_1.wav", "3fe55d7035d7ef2599841738f818dc4463f5ef983eb4b5fefeee153d8caa2110"),
    "Babble_1.wav": (NOISE + "Babble_1.wav", "d7a64dd995a92f4790308dbff196332585eec502734ac737bfc9e2ac317dacd6"),
    "Typing_1.wav": (NOISE + "Typing_1.wav", "47980660888977fb45e5cdfd4a14d6585139e90267c0e61a01eeadb4a5891222"),
}


def obtain_sources():
    DATA.mkdir(exist_ok=True, parents=True)
    for name, (url, digest) in SAMPLES.items():
        path = DATA / name
        if not path.exists():
            subprocess.run(["curl", "-fsSL", "--retry", "2", url, "-o", path], check=True)
        if sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unexpected test sample: {name}")
    for name, voice, speed, sentence in [
        ("ting", "Tingting", "205", "今天的会议定在下午三点。请把窗户关上，听一听，键盘和风扇的声音还有多大？"),
        ("li", "Li-Mu (Enhanced)", "190", "喂，你好。现在能听清我的声音吗？请记下这几个数字，四，七，八，十二。"),
    ]:
        path = DATA / f"{name}.aiff"
        if not path.exists():
            subprocess.run(["say", "-v", voice, "-r", speed, "-o", path, sentence], check=True)


def read(name):
    values, rate = sf.read(DATA / name, always_2d=True)
    return resample_poly(values.mean(axis=1), RATE, rate)


def power(samples):
    return max(np.mean(samples ** 2), 1e-15)


def metrics(reference, audio):
    clean = reference - reference.mean()
    speech = audio[SPEECH] - audio[SPEECH].mean()
    projected = clean * (np.mean(speech * clean) / power(clean))
    ratio = 10 * np.log10(power(projected) / power(speech - projected))
    return stoi(clean, speech, RATE), ratio


def run_case(voice, clean, name, noise, snr, strength=0.88):
    mix = noise * np.sqrt(power(clean) / (power(noise[SPEECH]) * 10 ** (snr / 10)))
    mix[SPEECH] += clean
    mix *= min(0.05 / np.sqrt(power(clean)), 0.90 / np.max(np.abs(mix)))
    stem = f"{voice}-{name}-{snr}"
    path = DATA / f"{stem}.wav"
    baseline = strength == 0.88
    if baseline:
        sf.write(path, mix, RATE, subtype="PCM_16")
    mix, _ = sf.read(path)
    before, initial_ratio = metrics(clean, mix)
    for engine in (("df", "rn") if baseline else ("df",)):
        with TemporaryDirectory(dir=DATA) as tmp:
            result = Path(tmp) / f"{stem}-{engine}.wav"
            cmd = [BINARY, "--render", path, result, engine, str(strength), "0.20", "0"]
            info = subprocess.check_output(cmd, text=True)
            times = dict(part.split("=") for part in info.split())
            if (times["df"] == "true") != (engine == "df"):
                raise RuntimeError(f"Unexpected active engine: {info}")
            audio, rate = sf.read(result, always_2d=True)
            if rate != RATE or audio.shape != (len(mix), 2) or not np.isfinite(audio).all():
                raise RuntimeError(f"Invalid output: {result}")
            if baseline:
                result.replace(DATA / result.name)
        mono = audio.mean(axis=1)
        after, ratio = metrics(clean, mono)
        reduction = 10 * np.log10(power(mix[GAP]) / power(mono[GAP]))
        yield [voice, name, snr, engine, before, after, initial_ratio, ratio,
               reduction, float(times["init"]), float(times["render"]), np.max(np.abs(audio))]


def check_tail():
    # End on speech rather than on a pause, so dropped lookahead frames are observable.
    samples = read("ting.aiff")[:6 * RATE]
    peak = np.argmax(np.abs(samples[RATE:])) + RATE
    clip = samples[peak - RATE:peak + 1]
    with TemporaryDirectory(dir=DATA) as tmp:
        source = Path(tmp) / "voice.wav"
        sf.write(source, clip, RATE, subtype="PCM_16")
        for engine in ("df", "rn"):
            output = Path(tmp) / f"{engine}.wav"
            subprocess.check_output([BINARY, "--render", source, output, engine, "0.35", "0"])
            audio, rate = sf.read(output, always_2d=True)
            if rate != RATE or len(audio) != len(clip) or not audio[-480:].any():
                raise RuntimeError(f"Truncated speech at end of file: {engine}")


def main():
    obtain_sources()
    check_tail()
    with TemporaryDirectory(dir=DATA) as tmp:
        results = Path(tmp) / "metrics.csv"
        tuning = Path(tmp) / "tuning.csv"
        write_metrics(results, tuning)
        results.replace(DATA / results.name)
        tuning.replace(DATA / tuning.name)


def write_metrics(results, tuning):
    with results.open("w", newline="") as handle, tuning.open("w", newline="") as extra:
        writer = csv.writer(handle)
        tuned = csv.writer(extra)
        tuned.writerow("voice noise snr strength stoi_out sisdr_out gap_db".split())
        writer.writerow("voice noise snr engine stoi_in stoi_out sisdr_in sisdr_out gap_db init_s render_s peak".split())
        for name in ("AirConditioner", "Typing", "Babble"):
            noise = read(f"{name}_1.wav")
            for i, speaker in enumerate(["ting.aiff", "li.aiff", "libri1.ogg", "libri2.ogg"]):
                clean = read(speaker)[:6 * RATE]
                segment = noise[i*4*RATE:(i*4+8)*RATE]
                for snr in (0, 10):
                    case = Path(speaker).stem, clean, name, segment, snr
                    writer.writerows(run_case(*case))
                    if (name, snr) in {("Typing", 10), ("AirConditioner", 0), ("Babble", 0)}:
                        for strength in (0.35, 0.55):
                            row = next(run_case(*case, strength))
                            tuned.writerow([*row[:3], strength, row[5], row[7], row[8]])
                    handle.flush()
                print(name, speaker, flush=True)


if __name__ == "__main__":
    main()
