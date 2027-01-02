# Ablaut Companion

A Windows tray app that sends any number of languages (with video if you like) to [ablaut](https://github.com/ablaut-live/ablaut-Studio) channels and plays ablaut channels back, each on its own device channel, next to vMix or any other software. It uses the same engine as the [Ablaut VST3 plugin](https://github.com/ablaut-live/ablaut-VST3), but runs on its own: you can update or restart it while vMix keeps running.

## ablaut repositories

| Repository | What it is |
| --- | --- |
| [ablaut-Studio](https://github.com/ablaut-live/ablaut-Studio) | The server: events, channels, listener and speaker links, QR codes |
| [ablaut-App](https://github.com/ablaut-live/ablaut-App) | Android and iOS app for listeners and speakers |
| [ablaut-VST3](https://github.com/ablaut-live/ablaut-VST3) | VST3 plugin for vMix: send and receive ablaut audio |
| **[ablaut-companion](https://github.com/ablaut-live/ablaut-companion)** (this repository) | Windows tray app: send and receive ablaut audio next to vMix, with Windows audio or ASIO |

## Download

Get `Ablaut-Companion-Setup.exe` from the [latest release](../../releases/latest) (or the latest successful run under **Actions**). Setup installs it in `C:\Program Files\Ablaut Companion` and can start it with Windows.

### Updates

The app looks for a new release on GitHub when it starts and twice a day. When there is one, an **Update to ...** button appears at the top of the window and in the tray menu. Nothing is installed until you press it: the app asks first, downloads the installer, checks it against the SHA-256 that GitHub lists for it, and runs it. Windows asks for permission, then the app closes, updates and opens again, and reconnects if it was connected. Sending and receiving stop meanwhile, so don't update during a live event.

Version 0.4.2 and older can't do this: install the newer version by hand once. If you use the zip instead of Setup, the button opens the download page.

### Windows blocked it?

The app isn't code-signed yet, so Windows may warn about it. Only continue with a file you downloaded from this repository.

- **"Windows protected your PC"** (blue box): click **More info**, then **Run anyway**.
- **The browser holds the download back**: open its downloads list and choose **Keep**.
- **An error names `MSVCP140.dll` or `VCRUNTIME140.dll`** (version 0.4.2): install Microsoft's [Visual C++ runtime (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe). Later versions include it.
- **Nothing seems to happen**: the app may already be running in the tray. Click its icon near the clock (it may be under the **^** arrow).

You don't need to turn Defender off. If it names the app as a threat, please [open an issue](https://github.com/ablaut-live/ablaut-companion/issues) with the name it shows.

## Use

**Event link**: paste any link of the event (for example `https://<server>/listen/<event>`) and press **Load channels**. Every language row then lists the event's channels.

**Languages**: one row per language, as many as you need (**Add language**, **Remove**). Each row has two lines, and each line picks its own device, so one language can come from an ASIO driver, the next from a USB interface, a virtual cable or a microphone:
- **Send**: a device, one of its input channels (`In 3`) or two mixed (`In 1+2`), and the ablaut channel it is sent to.
- **Receive**: the ablaut channel to play, a device, and one of its output channels (`Out 3`) or two as stereo (`Out 1+2`).

The devices are:
- **Recording devices**: microphones, USB interfaces, virtual cables (for example `CABLE-C Output`, carrying a vMix bus).
- **What a playback device plays**: records what vMix (or anything else) sends to a playback device, so a vMix bus routed to an output can be sent without an extra cable.
- **Playback devices**, for receiving.
- **ASIO** drivers (for example `VB-Matrix VASIO-8`), for sending and receiving with all their channels. ASIO allows one driver per program, so only one ASIO driver can be in use at a time; any number of Windows devices can be used next to it. The driver must run at 48 kHz.

**Video**: each row can also send video with its Send line, to the same ablaut channel, as the speaker page's stage video does. Pick a camera, a capture card (Blackmagic DeckLink) or a vMix external output (`vMix Video`, `vMix Video External 2` to `8`, so each language can carry its own picture; turn on External output in vMix). **Sync** on the Video line lines the sound up with the picture: above 0 the language's sound waits that many ms (up to 1000), below 0 its video waits (up to 500). Set it by eye on the listener page; double-click for 0. Frames are scaled down to fit 1280x720 and sent at the source's frame rate (50 fps from a 50 fps vMix output), or at half that with **Video at half frame rate**, which saves CPU and data when several languages send video. The website shows the video on channels that have video turned on in Studio; listeners can switch it off.

Devices open when a row uses them and are shared between rows that pick the same one. Either line can be *None*. Picking an ablaut channel fills in its link; you can also paste a speaker or listener link by hand. The password fields are only needed for channels that have one. **Refresh devices** finds devices plugged in after the app started.

**Connect** connects every row. **Receive level** and **Buffer** apply to everything received (raise the buffer if the dropout count in a status tooltip climbs). The app never passes audio straight from in to out, so a device can't hear itself.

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

Self-check without touching saved settings: `"Ablaut Companion.exe" --snapshot out.png` sets up four languages on mixed devices (ASIO, the first playback device, the first recording device), waits a few seconds and writes a picture of the window plus `out.txt` with each language's devices and status. Add `--asio "<driver name>"` to include an ASIO driver, `--video "<device name>"` to send that video with language 1, `--hold` to keep running for a minute, and `--connect` to connect to the test event on voice.silvans.ch (language 1 sends from ASIO, language 3 receives it back on ASIO).

## Release

Publish a GitHub release with a new tag such as `v0.5.0`. The build takes the version from the tag and attaches the installer, and installed apps then offer it. The updater needs the installer to keep the name `Ablaut-Companion-Setup.exe`. Any other build calls itself `<version>-dev`, with the version in `CMakeLists.txt`.

To try the updater, start the installed app with `--update-from 0.4.1`: it then offers the latest release as if it were that version. Every pull request runs `installer/test-update.ps1`, which does a real update on the build machine.

## License

GNU Affero General Public License v3.0 or later (`AGPL-3.0-or-later`), the same for every ablaut repository. See [LICENSE](LICENSE).

Third-party parts: JUCE is used under its AGPLv3 option; the LiveKit SDK is Apache-2.0. ASIO support uses the Steinberg ASIO SDK header bundled with JUCE, under the SDK's GPLv3 option. ASIO is a trademark of Steinberg Media Technologies GmbH.
