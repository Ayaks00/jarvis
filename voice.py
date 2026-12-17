"""Запись с микрофона и распознавание речи на видеокарте."""
import logging
import os
import sys
import time
from pathlib import Path

import numpy as np

RATE, BLOCK = 16000, 1600  # блок 0,1 с


def _add_cuda_dlls():
    for d in Path(sys.prefix, "Lib", "site-packages", "nvidia").glob("*/bin"):
        os.add_dll_directory(str(d))
        os.environ["PATH"] = f"{d};{os.environ['PATH']}"


def record(on_level, stop, silence=1.2, max_wait=6.0, max_len=30.0):
    """Пишет до паузы после речи. Возвращает None, если ничего не сказали."""
    import sounddevice as sd
    chunks, noise, speaking, quiet = [], [], False, 0.0
    start = time.monotonic()
    with sd.InputStream(samplerate=RATE, channels=1, dtype="float32", blocksize=BLOCK) as mic:
        while time.monotonic() - start < max_len and not stop.is_set():
            data = mic.read(BLOCK)[0][:, 0].copy()
            chunks.append(data)
            rms = float(np.sqrt(np.mean(data ** 2)))
            on_level(min(rms * 12, 1.0))
            if len(noise) < 3:  # первые 0,3 с: замеряем фоновый шум
                noise.append(rms)
                continue
            threshold = max(min(noise) * 3, 0.01)
            if rms > threshold:
                speaking, quiet = True, 0.0
            else:
                quiet += BLOCK / RATE
            if speaking and quiet >= silence:
                break
            if not speaking and time.monotonic() - start > max_wait:
                return None
    # Ручная остановка: отдаём всё записанное, тишину отсеет VAD.
    return np.concatenate(chunks) if chunks and (speaking or stop.is_set()) else None


class Recognizer:
    def __init__(self, model="large-v3-turbo"):
        _add_cuda_dlls()
        from faster_whisper import WhisperModel
        try:
            self.model = WhisperModel(model, device="cuda", compute_type="int8_float16")
            list(self.model.transcribe(np.zeros(RATE, np.float32), language="ru")[0])
        except Exception:
            logging.exception("CUDA не работает, перехожу на процессор")
            self.model = WhisperModel("small", device="cpu", compute_type="int8")

    def text(self, audio) -> str:
        segments, _ = self.model.transcribe(audio, language="ru", vad_filter=True, beam_size=5)
        return " ".join(s.text.strip() for s in segments).strip()
