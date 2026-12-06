"""One local inference worker per active engine. Requests are JSON lines."""
import contextlib
import json
import os
from pathlib import Path
import sys
import time
import traceback

# Reserve a separate descriptor for replies. Native libraries may write to fd 1.
protocol = os.fdopen(os.dup(sys.stdout.fileno()), "w", encoding="utf-8", buffering=1)
os.dup2(sys.stderr.fileno(), sys.stdout.fileno())


def qwen_model_path():
    from huggingface_hub import snapshot_download
    from huggingface_hub.errors import LocalEntryNotFoundError

    repo = "Qwen/Qwen3-TTS-12Hz-0.6B-CustomVoice"
    files = (
        "config.json", "generation_config.json", "model.safetensors",
        "merges.txt", "vocab.json", "tokenizer_config.json", "preprocessor_config.json",
        "speech_tokenizer/config.json", "speech_tokenizer/configuration.json",
        "speech_tokenizer/model.safetensors", "speech_tokenizer/preprocessor_config.json",
    )
    try:
        local = snapshot_download(repo, local_files_only=True)
    except LocalEntryNotFoundError:
        pass
    else:
        if all((Path(local) / filename).is_file() for filename in files):
            return local
    # The upstream loader makes a repository API call when given a model ID.
    # A complete local snapshot keeps generation available with no connection.
    return snapshot_download(repo, allow_patterns=list(files))


class Session:
    def __init__(self, engine):
        self.engine = engine
        self.key = None
        self.model = None
        self.voice_key = None
        self.voice_state = None

    def load(self, request):
        engine = self.engine
        key = ()
        if engine == "pocket":
            key = (request["language"],)
        elif engine == "velvet":
            key = (request["bundle"], request["flow_gain"])
        if self.model is not None and key == self.key:
            return

        self.voice_state = self.model = None
        self.voice_key = None
        import torch
        torch.set_num_threads(min(4, os.cpu_count() or 1))
        if engine == "qwen":
            from qwen_tts import Qwen3TTSModel
            self.model = Qwen3TTSModel.from_pretrained(
                qwen_model_path(),
                device_map="cpu", dtype=torch.float32, attn_implementation="sdpa",
            )
        elif engine == "pocket":
            from pocket_tts import TTSModel
            self.model = TTSModel.load_model(language=request["language"].lower())
        elif engine == "lux":
            from zipvoice.luxvoice import LuxTTS
            self.model = LuxTTS(device="cpu", threads=min(4, os.cpu_count() or 1))
        elif engine == "velvet":
            from velvet_tts import VelvetVoice
            self.model = VelvetVoice(
                bundle=request["bundle"], load_mode="tts", codec="24k", device="cpu",
                flow_gain=request["flow_gain"], cache_dir="velvet_models",
            )
        else:
            raise ValueError(f"Unknown engine: {engine}")
        self.key = key

    def cached_voice(self, key, get_state):
        if self.voice_key != key:
            self.voice_state = get_state(key)
            self.voice_key = key
        return self.voice_state

    def synthesize(self, request):
        engine = self.engine
        text = request["text"]
        voice = request["voice"]
        if engine == "qwen":
            clips, rate = self.model.generate_custom_voice(
                text=text, language=request["language"], speaker=voice,
                temperature=request["temperature"],
            )
            return clips[0], rate

        if engine == "pocket":
            from pocket_tts.default_parameters import get_default_voice_for_language

            self.model.temp = request["temperature"]
            self.model.sampler_decode_steps = request["steps"]
            voice = voice or get_default_voice_for_language(request["language"].lower())
            state = self.cached_voice(voice, self.model.get_state_for_audio_prompt)
            return self.model.generate_audio(state, text).cpu().numpy(), self.model.sample_rate

        if engine == "lux":
            if not voice:
                from huggingface_hub import hf_hub_download

                voice = hf_hub_download("kyutai/tts-voices", "vctk/p228_023_enhanced.wav")
            # Include mtime because a reference file may be edited between requests.
            state = self.cached_voice(
                (voice, Path(voice).stat().st_mtime_ns),
                lambda key: self.model.encode_prompt(key[0], rms=0.01),
            )
            def generate(speed):
                return self.model.generate_speech(
                    text, state, num_steps=request["steps"], t_shift=request["shift"],
                    speed=speed,
                )

            speed = request["speed"]
            try:
                clip = generate(speed)
            except RuntimeError as error:
                # The CPU sampler can predict zero output frames for short text.
                if "Kernel size can't be greater than actual input size" not in str(error):
                    raise
                speed *= 0.5
                print(f"LuxTTS produced too few frames. Retrying at {speed:g}× speed.",
                      file=sys.stderr)
                clip = generate(speed)
                request["effective_speed"] = speed
            return clip.detach().numpy().reshape(-1), 48000

        self.model.tts.use_voice(voice)
        result = self.model.tts.generate([text])
        return result.waveforms[0].detach().cpu().numpy(), result.sample_rate

    def run(self, request):
        import numpy as np
        import soundfile as sf

        started = time.monotonic()
        self.load(request)
        samples, rate = self.synthesize(request)
        audio = np.asarray(samples, dtype=np.float32).reshape(-1)
        if not audio.size or not np.isfinite(audio).all():
            raise ValueError("The engine returned empty or invalid audio.")
        output = Path(request["output"])
        temporary = output.with_suffix(".part")
        try:
            sf.write(temporary, audio, rate, format="WAV", subtype="PCM_16")
            os.replace(temporary, output)
        finally:
            temporary.unlink(missing_ok=True)
        result = {"duration": audio.size / rate, "elapsed": time.monotonic() - started}
        if "effective_speed" in request:
            result["effective_speed"] = request["effective_speed"]
        return result


def main():
    session = Session(sys.argv[1])
    for line in sys.stdin:
        try:
            request = json.loads(line)
            with contextlib.redirect_stdout(sys.stderr):
                result = session.run(request)
            reply = {"ok": True, **result}
        except Exception as error:
            traceback.print_exc(file=sys.stderr)
            reply = {"ok": False, "error": str(error) or type(error).__name__}
        print(json.dumps(reply), file=protocol)


if __name__ == "__main__":
    main()
