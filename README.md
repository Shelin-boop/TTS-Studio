# TTS Studio

TTS Studio is a native Qt 6 desktop application for running and comparing local text-to-speech engines on Linux x86_64.

| Engine | Languages | Controls |
| --- | --- | --- |
| [Qwen3-TTS](https://github.com/QwenLM/Qwen3-TTS) | English, German, French, Italian, Spanish, Portuguese, Russian, Chinese, Japanese, Korean | 0.6B CustomVoice, nine speakers, temperature |
| [Pocket TTS](https://github.com/kyutai-labs/pocket-tts) | English, German, French, Italian, Spanish, Portuguese, Dutch | Language-specific voices, temperature, sampling steps |
| [LuxTTS](https://github.com/ysharma3501/LuxTTS) | English | Reference audio, sampling steps, time shift, speed |
| [VelvetVoice](https://github.com/ysharma3501/VelvetVoice) | English | Mini and Small bundles, preset characters, flow gain |

## Run the AppImage

Download the x86_64 artifact from a successful [GitHub Actions build](https://github.com/Shelin-boop/TTS-Studio/actions/workflows/build.yml). Make the AppImage executable in your file manager and open it. If FUSE is unavailable, launch it with `--appimage-extract-and-run`. If a minimal installation is missing `libOpenGL.so.0`, install `libopengl0` on Kubuntu or `libglvnd-opengl` on Fedora.

The desktop is bundled. For engine setup, have Python 3.10–3.14 with venv and pip support, Git, and SoX available on your system. SoX is used by Qwen3-TTS. On Kubuntu the packages are `python3-venv git sox`. On Fedora use `python3 python3-pip git sox`. If needed, choose the interpreter under **Settings → Python interpreter**.

1. Open an engine tab and click **Install**. Watch setup progress in **Activity**.
2. Enter text, choose the language and voice, then click **Generate clip**. First generation downloads the weights for that configuration.
3. To compare, install at least two engines and select **Include in comparison** on each. Set their languages and controls, then click **Compare selected**. The app runs them in sequence with the same text.
4. Select a clip to play, seek, or export it as a PCM WAV. The table shows the audio duration and the time to generate it, including any first-use loading or downloads.

The app installs a separate CPU-only Python environment per engine. Allow several GB of disk space for environments and cached weights. Model switching unloads the previous worker before starting the next one. Repeated requests to the same worker reuse its loaded model where possible. Synthesis runs on your CPU and uses no GPU VRAM. Downloads require internet access, and synthesis uses the locally cached weights after setup. Clips and model caches live under the app's local data directory (normally `~/.local/share/TTS Studio/`).

LuxTTS uses Anna's VCTK sample from the [Kyutai voice collection](https://huggingface.co/kyutai/tts-voices) as its default reference. VelvetVoice weights by Yatharth Sharma are licensed [CC BY 4.0](https://huggingface.co/YatharthS/VelvetVoice). Engine code, weights, and voices retain their upstream licenses and are downloaded separately.

## Build from source

Build with a C++17 compiler, CMake 3.21 or newer, and Qt 6.4 or newer with Widgets and Multimedia development files. The GitHub workflow packages Qt 6.8.3 on Ubuntu 22.04.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/tts-studio
```

For an AppImage build, put `linuxdeploy-x86_64.AppImage` and `linuxdeploy-plugin-qt-x86_64.AppImage` on PATH and point `QMAKE` to the Qt installation used by CMake. Run `packaging/build-appimage.sh build dist`.
