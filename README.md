# ra-port

**Native macOS, Linux, Android, and iOS source port of Command & Conquer: Red Alert.**

[![macOS](https://img.shields.io/badge/macOS-native-111111?logo=apple&logoColor=white)](#quick-start)
[![Linux](https://img.shields.io/badge/Linux-Ubuntu-e95420?logo=ubuntu&logoColor=white)](#linux-desktop)
[![Android](https://img.shields.io/badge/Android-debug%20APK-3ddc84?logo=android&logoColor=white)](#android-debug-apk)
[![iOS](https://img.shields.io/badge/iOS-debug%20app-111111?logo=apple&logoColor=white)](#ios-debug-app)
[![Build](https://img.shields.io/badge/build-CMake%20%2B%20Ninja-064f8c)](#build-from-source)
[![Runtime](https://img.shields.io/badge/runtime-SDL2-cc3333)](#current-status)
[![Source-only](https://img.shields.io/badge/source--only-no%20game%20data-lightgrey)](#game-data)
[![License](https://img.shields.io/badge/license-GPLv3%20with%20additional%20terms-blue)](#license-and-notice)

## Android Fixes

> These Android fixes have been tested on Android only. The iOS build has not been tested with them.

- Much work was ported over from https://github.com/nl-saw/cnc-port-android
- Carried over the Android touch camera from the CnC-Port work: one-finger edge panning with selection clamping, two-finger pan/zoom, zoomed views reaching map edges, smooth pan batching, and a zoom deadband.
- Ported player attack-move from CnC-Port: a normal tap-to-move engages the best enemy inside weapon range and then resumes to the clicked destination. Alt+click (desktop) or a quick two-finger tap (touch) issues a plain move. Dying enemies are skipped and a rejected target does not strand the unit.
- Touch gestures after that port: quick two-finger tap = plain move, quick three-finger tap = show the whole screen again, long press = right click/deselect, and a tap during a movie skips it.
- Stopped one-finger edge panning once a selection drag is active, and ignored extra fingers until the drag ends, so pinch cannot cancel the rubber band.
- Restricted tactical zoom to the tactical viewport on the GPU; the sidebar and HUD stay unscaled.
- Moved mission reminder text onto a captured overlay layer drawn at its original size and top-left position after the zoom overlay, so it no longer duplicates or scales with the tactical view.
- Cached palette conversion and texture uploads for unchanged frames, so static screens (for example map selection) do not re-upload the frame texture 15 times a second. This avoids an Adreno `glBindTexture` crash.
- Enabled vsync on the mobile renderer (with an uncapped fallback if the EGL stack rejects it), avoiding an Adreno `eglSwapBuffers` crash when opening map select.
- Coalesced primary-surface presents so the after-mission score screen and hall-of-fame animations no longer block on vsync for every small drawing operation.
- Fixed dragging a selection rectangle stalling the simulation: the software cursor's 60 Hz timer was presenting the primary surface on every Lock/Unlock pair, blocking on vsync inside the input path. Frames now present only from the normal display blit.
- Suspended the touch camera while win/lose/restart dialogs are active.
- Added Android IME text entry for save descriptions and hall-of-fame names, including re-showing the keyboard when an active prompt is tapped.
- Recreated the SDL renderer/texture after `SDL_RENDER_DEVICE_RESET` instead of continuing to update a dead texture.
- Built the legacy engine as signed-char so ARM64 matches the original Windows behavior for movement, reinforcements, hovercraft, and fog-of-war shadows.
- Removed the Ctrl+Q turbo cheat from the touch build (it could latch into an uncapped present storm).
- Android now builds debug and release APKs for arm64-v8a and x86_64, currently signed with the debug key for local testing.

`ra-port` lets you play Red Alert (1996) on modern platforms. It currently runs as native macOS and Linux executables, local Android debug and release APKs, and an iOS debug app, with SDL2 providing the platform layer.

![Red Alert running natively in a macOS window](docs/images/ra-port-macos-window.png)

The repository contains only source code and build tooling. No game assets are included in the repository. To play, provide legally obtained Red Alert assets from your own discs, mounted images, or local backups.

## Why This Exists

Red Alert was released for a very different desktop world. This project keeps the original code recognizable while supporting macOS, Linux, Android, and iOS.

This is an unofficial source port based on the source code Electronic Arts released under GPLv3 with additional terms: <https://github.com/electronicarts/CnC_Red_Alert>.

## Current Status

| Status | Feature | Notes |
| --- | --- | --- |
| :white_check_mark: | macOS on Apple Silicon | Builds and runs with CMake/Ninja. |
| :white_check_mark: | Linux on Ubuntu | Builds and runs as a native SDL2 desktop executable. |
| :white_check_mark: | Android debug APK | Builds a local landscape APK for arm64-v8a and x86_64 devices and emulators. |
| :white_check_mark: | Android release APK | Builds locally for arm64-v8a and x86_64. Signed with the debug key for local testing; not a store-ready release. |
| :white_check_mark: | iOS debug app | Builds a landscape simulator/device app with CMake/Xcode. |
| :white_check_mark: | Campaign | Allied and Soviet campaigns are fully working. |
| :white_check_mark: | Skirmish | Local skirmish is fully working. |
| :white_check_mark: | Videos | Videos are playing with sound. |
| :white_check_mark: | Controls and audio | macOS keyboard/mouse plus Android and iOS touch/audio work. |
| :x: | Online/network multiplayer | Not wired up yet. |
| :x: | Launcher/setup tools | Not ported. |
| :x: | Expansion packs | Not a focus yet. |
| :x: | `.app` bundle | Not packaged yet; the build creates a normal macOS executable. |
| :construction: | Android runtime validation | On-device/waydroid playtesting of the new camera and release build is in progress; see `docs/android-fixes.md`. |
| :x: | iOS release build | Only local debug simulator/device builds are supported right now. |

## Quick Start

Install the macOS build tools:

```sh
brew install cmake ninja pkg-config sdl2
xcode-select --install
```

Build the port:

```sh
cmake -S . -B build -G Ninja
cmake --build build --target redalert_mac -j 8
```

On Ubuntu, install the Linux build tools and build the port:

```sh
sudo apt-get update
sudo apt-get install -y build-essential cmake ninja-build pkg-config libsdl2-dev
cmake -S . -B build-linux -G Ninja
cmake --build build-linux --target redalert_linux -j 8
```

Prepare local game data:

```sh
scripts/prepare_assets_from_local.sh \
  --allies /path/to/allies-disc \
  --soviet /path/to/soviet-disc
```

Run:

```sh
scripts/run_mac_dev.sh --no-build
```

On Ubuntu, run:

```sh
scripts/run_linux_dev.sh --no-build
```

To build and run the Android debug APK, install the Android prerequisites listed below, keep the same prepared local game data under `assets/redalert`, then run:

```sh
scripts/build_android_debug.sh
scripts/run_android_debug.sh --no-build
```

To build and run the iOS simulator debug app, install full Xcode, keep the same prepared local game data under `assets/redalert`, then run:

```sh
scripts/build_ios_debug.sh
scripts/run_ios_simulator.sh --no-build
```

## Game Data

The repository contains only source code and build tooling. It does not contain game data, movies, music, disc images, archives, installers, generated palettes, or packaged executables.

The asset preparation script copies from local paths that you provide:

- `assets/redalert/allies`
- `assets/redalert/soviet`

Those directories are ignored by git. They should contain original disc-root style files such as `INSTALL/REDALERT.INI` and the base-game `.MIX` files.

The Android and iOS debug builds use the same ignored `assets/redalert` tree. Gradle copies those local files into generated Android debug assets, and the iOS CMake target copies them into the debug app bundle. They are not checked in and they are not used for release packaging.

## Build From Source

Configure and build on macOS:

```sh
cmake -S . -B build -G Ninja
cmake --build build --target redalert_mac -j 8
```

If you do not have Ninja installed, omit `-G Ninja` and CMake will choose the default generator.

The build currently creates a raw macOS executable:

```sh
build/redalert_mac
```

It is not packaged as a `.app` bundle yet.

## Linux Desktop

Install Ubuntu build dependencies:

```sh
sudo apt-get update
sudo apt-get install -y build-essential cmake ninja-build pkg-config libsdl2-dev
```

Configure and build:

```sh
cmake -S . -B build-linux -G Ninja
cmake --build build-linux --target redalert_linux -j 8
```

Run from the repository root:

```sh
scripts/run_linux_dev.sh
```

For headless smoke validation, install Xvfb and ImageMagick, then capture the title/menu:

```sh
sudo apt-get install -y xvfb imagemagick
scripts/smoke_linux_menu.sh --seconds 20
```

## Run

The normal development run command builds if needed, verifies local assets, codesigns the executable, and launches from the repository root:

```sh
scripts/run_mac_dev.sh
```

Useful variants:

```sh
scripts/run_mac_dev.sh --no-build
scripts/run_mac_dev.sh --prepare-only
```

The Linux run helper follows the same flow without codesigning:

```sh
scripts/run_linux_dev.sh
scripts/run_linux_dev.sh --no-build
scripts/run_linux_dev.sh --prepare-only
```

You can also run the built executable directly after codesigning:

```sh
codesign --force --sign - build/redalert_mac
./build/redalert_mac
```

Runtime files such as `SAVEGAME.*`, `OPTIONS.INI`, `ASSERT.TXT`, screenshots, logs, and generated palette caches are ignored by git.

## Android APKs

Android CI builds an arm64 debug APK with only a placeholder INI file. The `ra-port-android-build-check` artifact verifies compilation and packaging; playing requires a local build with your own game data.

The Android target is for local development and testing only. It builds arm64-v8a and x86_64 debug/release APKs, locks the activity to landscape, uses touch-native input, and extracts the bundled assets into app storage on first launch.

Install Android tooling:

- JDK 17
- Gradle compatible with Android Gradle Plugin 9.2.0
- Android SDK Platform 36
- Android SDK Build Tools
- Android NDK `28.2.13676358`
- Android CMake package
- Android platform-tools for `adb`

Android Studio is the easiest way to install the SDK, NDK, CMake, emulator, and platform-tools. On Homebrew-based macOS setups, the helper scripts auto-detect common `openjdk@17` and Android SDK locations when `JAVA_HOME`, `ANDROID_HOME`, or `ANDROID_SDK_ROOT` are not already set.

Build the debug APK:

```sh
scripts/build_android_debug.sh
```

The first build downloads SDL2 sources into ignored local storage under `android/third_party/`. The APK is written to:

```text
android/app/build/outputs/apk/debug/app-debug.apk
```

Build a release APK (still signed with the debug key, so it is for local testing only). On this machine the Android SDK and Gradle live under `./tmp`:

```sh
export ANDROID_HOME=$PWD/tmp/android-sdk
export ANDROID_SDK_ROOT=$ANDROID_HOME
export GRADLE_USER_HOME=$PWD/tmp/gradle-home
tmp/gradle/gradle-9.4.1/bin/gradle -p android :app:assembleRelease
```

The release APK is written to:

```text
android/app/build/outputs/apk/release/app-release.apk
```

Install and launch on a connected device or emulator:

```sh
scripts/run_android_debug.sh --no-build
```

If an emulator is low on space and in-place install fails, uninstall the old debug app first:

```sh
scripts/run_android_debug.sh --no-build --fresh-install
```

`--fresh-install` removes existing app data, including extracted assets and saves.

Build, install, launch, and tail Android logs:

```sh
scripts/run_android_debug.sh --logcat
```

Useful direct commands:

```sh
adb install -r android/app/build/outputs/apk/debug/app-debug.apk
adb shell am start -n com.raport.redalert/.RedAlertActivity
```

The debug APK intentionally includes your local ignored game data so the app can run on the device without external storage setup. Do not distribute that APK.

## iOS Debug App

The iOS target is for local development and testing only. It builds a landscape app for the iOS simulator by default, or for a signed arm64 device build when you provide an Apple development team.

Install iOS tooling:

- Full Xcode, not only Command Line Tools
- CMake
- Local Red Alert assets prepared under `assets/redalert`

Build the simulator app:

```sh
scripts/build_ios_debug.sh
```

The first build downloads SDL2 sources into ignored local storage under `ios/third_party/`. The app is written under:

```text
ios/build-simulator/Debug-iphonesimulator/redalert_ios.app
```

Install and launch on the booted iOS simulator:

```sh
scripts/run_ios_simulator.sh --no-build
```

Build a signed device app for iPhone or iPad:

```sh
RA_IOS_DEVELOPMENT_TEAM=TEAMID scripts/build_ios_debug.sh --device
```

The default bundle identifier, `com.raport.redalert`, can only be registered by one Apple team. If signing reports that it is not available, pass your own:

```sh
RA_IOS_DEVELOPMENT_TEAM=TEAMID scripts/build_ios_debug.sh --device -- -DRA95_IOS_BUNDLE_ID=com.example.redalert
```

The debug iOS app intentionally includes your local ignored game data. On first launch it copies that bundled data into app-writable storage before starting the game, so saves and options can be written inside the iOS sandbox. Do not distribute that app bundle.

## Fullscreen

Start fullscreen:

```sh
RA_FULLSCREEN=1 scripts/run_mac_dev.sh
```

Toggle fullscreen while running:

```text
Command+Return on macOS
Alt+Return on Linux
```

## Touch Controls

On Android and iOS:

| Gesture | Action |
| --- | --- |
| Tap | Left click; with units selected, attack-move (engage enemies in range, then continue) |
| Drag | Left-button drag, e.g. a selection box |
| Long press | Right click, e.g. deselect units |
| Quick two-finger tap | Plain move (no attack-move auto-engagement) |
| Hold or drag near a tactical-map edge | Pan the map |
| Two-finger drag | Scroll the map, or move the magnified view when zoomed in |
| Pinch | Magnify the tactical map, up to 3x (sidebar/HUD stay unscaled) |
| Quick three-finger tap | Show the whole screen again |
| Tap during a movie | Skip the movie |

## Cheats

Pressing **Q** during a single-player mission instantly wins it: the victory
briefing plays and the campaign advances to the next mission, exactly as if
the mission objective had been completed. Q also remains the default
"queue move" hotkey, so keyboard users who rely on queueing move waypoints
will trigger the win instead.

## Tests

Run the source-level tests and script checks:

```sh
tests/run_script_tests.sh
```

Validate a fresh checkout with a full build first:

```sh
cmake -S . -B build -G Ninja
cmake --build build --target redalert_mac -j 8
tests/run_script_tests.sh
```

On Linux:

```sh
cmake -S . -B build-linux -G Ninja
cmake --build build-linux --target redalert_linux -j 8
tests/run_script_tests.sh
```

## Project Layout

| Path | Purpose |
| --- | --- |
| `CODE/` | Main Red Alert game code |
| `PORT/MAC/` | Shared desktop runtime, compatibility shims, SDL2 integration |
| `PORT/ANDROID/` | Android entrypoint and platform-specific resource setup |
| `PORT/IOS/` | iOS entrypoint and writable sandbox resource setup |
| `android/` | Gradle Android app that builds the debug APK |
| `ios/` | CMake/Xcode iOS app target |
| `WIN32LIB/`, `WINVQ/` | Legacy support libraries used by the port |
| `scripts/` | Asset preparation, run helpers, smoke capture, Linux include overlay generation |
| `tests/` | Focused source-level and shim tests |
| `docs/images/` | README images only, not game data |

## Contributing

The port is intentionally conservative: keep original source layout and behavior recognizable, and prefer small platform-specific support files over broad rewrites. Good next areas are macOS `.app` packaging, Linux packaging, Android/iOS release packaging, physical device validation, Intel macOS validation, save/load hardening, expansion support, CI coverage, and mobile input/UI polish.

Network and online multiplayer are out of scope for the current milestone.

## License And Notice

The source code is distributed under GPLv3 with additional terms. See `LICENSE.md`.

This is an unofficial modified source port. It is not affiliated with, endorsed by, sponsored by, or supported by Electronic Arts or any other rights holder. See `NOTICE.md`.
