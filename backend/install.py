"""Install each engine into its own CPU-only virtual environment."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import venv

PACKAGES = {
    "qwen": ["qwen-tts==0.1.1"],
    "pocket": ["pocket-tts==4.0.1"],
    "lux": [
        "git+https://github.com/ysharma3501/LinaCodec.git",
        "git+https://github.com/ysharma3501/LuxTTS.git@28ae6a61151684fffc9d1a7aa15eafa02286fe0b",
    ],
    "velvet": [
        "pocket-tts==4.0.1",
        "git+https://github.com/ysharma3501/VelvetVoice.git@5207936520146cd2501cfb238fc994652a57f8fc",
    ],
}

IMPORTS = {
    "qwen": "qwen_tts",
    "pocket": "pocket_tts",
    "lux": "zipvoice.luxvoice",
    "velvet": "velvet_tts",
}

TORCH_VERSION = "2.9.1+cpu"


def install(engine, directory):
    if not (3, 10) <= sys.version_info[:2] <= (3, 14):
        raise RuntimeError("Choose a Python 3.10–3.14 interpreter with venv support.")
    directory = directory.resolve()
    directory.mkdir(parents=True, exist_ok=True)
    ready = directory / "ready"
    ready.unlink(missing_ok=True)
    environment = directory / "venv"
    venv.EnvBuilder(with_pip=True).create(environment)
    python = str(environment / "bin/python")
    pip = [python, "-m", "pip", "--disable-pip-version-check", "install"]
    constraints = directory / "constraints.txt"
    constraints.write_text(f"torch=={TORCH_VERSION}\ntorchaudio=={TORCH_VERSION}\n")
    subprocess.run(
        pip + ["--index-url", "https://download.pytorch.org/whl/cpu",
               f"torch=={TORCH_VERSION}", f"torchaudio=={TORCH_VERSION}"],
        check=True,
    )
    subprocess.run(
        pip + ["-c", str(constraints),
               "--find-links", "https://k2-fsa.github.io/icefall/piper_phonemize.html",
               "soundfile"] + PACKAGES[engine],
        check=True,
    )
    subprocess.run([python, "-c", f"import {IMPORTS[engine]}"], check=True)
    pending = directory / "ready.tmp"
    pending.write_text("1\n")
    os.replace(pending, ready)


if __name__ == "__main__":
    try:
        install(sys.argv[1], Path(sys.argv[2]))
    except Exception as error:
        print(f"Setup failed: {error}", file=sys.stderr)
        if isinstance(error, subprocess.CalledProcessError) and not shutil.which("git"):
            print("Install Git for engines distributed from GitHub.", file=sys.stderr)
        sys.exit(1)
