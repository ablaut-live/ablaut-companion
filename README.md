# Ablaut Companion

A Windows tray app that sends audio to [ablaut](https://github.com/ablaut-live/ablaut-Studio) channels and plays ablaut channels back, next to vMix or any other software. It has the same engine and window as the [Ablaut VST3 plugin](https://github.com/ablaut-live/ablaut-VST3), but runs on its own: you can update or restart it while vMix keeps running.

## ablaut repositories

| Repository | What it is |
| --- | --- |
| [ablaut-Studio](https://github.com/ablaut-live/ablaut-Studio) | The server: events, channels, listener and speaker links, QR codes |
| [ablaut-App](https://github.com/ablaut-live/ablaut-App) | Android and iOS app for listeners and speakers |
| [ablaut-VST3](https://github.com/ablaut-live/ablaut-VST3) | VST3 plugin for vMix: send and receive ablaut audio |
| **[ablaut-companion](https://github.com/ablaut-live/ablaut-companion)** (this repository) | Windows tray app: send and receive ablaut audio next to vMix, with Windows audio or ASIO |

## Download

Get `Ablaut-Companion-Setup.exe` from the [latest release](../../releases/latest) (or the latest successful run under **Actions**). Setup installs it in `C:\Program Files\Ablaut Companion` and can start it with Windows.

## Use

**Driver**
- **Windows audio**: *Audio in* is a microphone, a cable (for example `CABLE-C Output`, carrying a vMix bus), or, under *What a playback device plays*, any playback device. That last option records what vMix (or anything else) sends to that device, so a vMix bus routed to an output device can be sent without an extra cable. *Audio out* is any playback device, or *None* to send only.
- **ASIO**: pick an ASIO driver (for example `VB-Matrix VASIO-8`) and a channel pair for audio in and for audio out. Sample rate and buffer come from the driver, so it runs on the same clock as the rest of your ASIO routing.

**Mode**, **Languages**, the **Event link** with its channel lists, the speaker and listener links and the controls work as in the plugin; see its [README](https://github.com/ablaut-live/ablaut-VST3#use). In 2-language mode, the left and right of the audio in are the two languages, and so are the left and right of the audio out. In Send mode the app plays nothing, so a device can't hear itself.

**Start with Windows** starts it hidden in the tray. **Connect when the app starts** reconnects by itself. Closing the window keeps it running in the tray; quit from the tray icon's right-click menu.

Settings are saved in `%APPDATA%\Ablaut\Companion.xml`.

## Build

Windows x64, Visual Studio 2022 (or Build Tools) and CMake 3.25+.

```powershell
git clone --recurse-submodules https://github.com/ablaut-live/ablaut-companion.git
cd ablaut-companion
./engine/scripts/fetch-deps.ps1
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target AblautCompanion
```

The app is in `build\out\Release`. `engine/` is the ablaut-VST3 repository as a git submodule; update it with `git submodule update --remote engine`.

Self-check without touching saved settings: `"Ablaut Companion.exe" --minimized --snapshot out.png` records the first playback device for 3 seconds and writes a picture of the window plus `out.txt` with the device status. Add `--asio "<driver name>"` to check an ASIO driver instead.

## License

GNU Affero General Public License v3.0 or later (`AGPL-3.0-or-later`), the same for every ablaut repository. See [LICENSE](LICENSE).

Third-party parts: JUCE is used under its AGPLv3 option; the LiveKit SDK is Apache-2.0. ASIO support uses the Steinberg ASIO SDK header bundled with JUCE, under the SDK's GPLv3 option. ASIO is a trademark of Steinberg Media Technologies GmbH.
