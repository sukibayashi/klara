<div align="center">

<img src="docs/assets/klara-logo.svg" width="112" height="112" alt="Klara Logo" />

# Klara

[简体中文](README.md) · [繁體中文](docs/README.zh-Hant.md) · **English** · [日本語](docs/README.ja.md) · [한국어](docs/README.ko.md)

**A quiet, lightweight Windows audio companion for headphone tuning and AI noise removal**

[![Release](https://img.shields.io/github/v/release/sukibayashi/klara?style=flat-square&color=007aff&label=Release)](https://github.com/sukibayashi/klara/releases)
[![Stars](https://img.shields.io/github/stars/sukibayashi/klara?style=flat-square&color=f57c00)](https://github.com/sukibayashi/klara/stargazers)
[![Downloads](https://img.shields.io/github/downloads/sukibayashi/klara/total?style=flat-square&color=1fa955)](https://github.com/sukibayashi/klara/releases)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-475569?style=flat-square)](#quick-start)
[![GPU](https://img.shields.io/badge/Idle%20GPU-0%25%20%7C%20~12%20MB%20RAM-10b981?style=flat-square)](#highlights)
[![License](https://img.shields.io/badge/License-MIT-64748b?style=flat-square)](THIRD_PARTY_LICENSES.md)

[Website](https://sukibayashi.github.io/klara/) · [Download Latest](https://github.com/sukibayashi/klara/releases/latest) · [Screenshots](#screenshots) · [Mic Setup Guide](#ai-microphone-setup-guide-vb-audio-virtual-cable) · [Tech Specs](#technical-specifications-for-power-users) · [Support](#support-development)

<br/>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/en/hero-dark.webp" />
  <source media="(prefers-color-scheme: light)" srcset="docs/assets/en/hero-light.webp" />
  <img src="docs/assets/en/hero-light.webp" width="96%" alt="Klara Main Studio UI" />
</picture>

</div>

---

## Highlights

- **Install once, works on its own**: Runs completely standalone with zero extra EQ software required. Automatically remembers a separate sound profile for each headphone or speaker, and restores stock Windows audio cleanly anytime.
- **Sound tuned to your ears**: No need to understand frequencies or curves. Search 5,000+ headphone models in seconds — or take a quick listening test and let Klara shape your ideal sound automatically.
- **AI noise removal, pure voice only**: Cleans out keyboard clicks, fan hum, and empty-room echo in real time, and shifts into an ultra-light mode while you game so your frame rate stays untouched. Natural voice polish, fun FX, and automatic device reconnect included.
- **A better Windows sound menu**: Click the tray icon once for an instant popup with all outputs expanded upfront, quick EQ preset switching, one-click mic mute with soft droplet chimes, and a smooth 1% mouse-wheel volume slider (0% GPU).
- **Footsteps in-game, Hi-Fi music off-game**: Built-in 12 popular FPS 1-click checklist with per-game dedicated EQ presets (including custom-measured Apex Legends & Overwatch profiles) — switches automatically on launch and reverts cleanly on exit.
- **Instant control in fullscreen games**: Mute your mic or toggle sound modes with global hotkeys without alt-tabbing, confirmed by subtle audio chimes and fully safe with major anti-cheat systems.

---

## Screenshots

<table>
  <tr>
    <td width="38%" align="center">
      <img src="docs/assets/en/feature-flyout.webp" alt="Tray Quick Flyout" /><br/>
      <b>Tray Quick Flyout (1-Click Output, EQ, Mic Mute & Volume)</b>
    </td>
    <td width="62%" align="center">
      <img src="docs/assets/en/feature-autogame.webp" alt="Auto Game EQ Switching" /><br/>
      <b>Auto Game EQ Switching (12 Popular FPS Checklist & Per-Game EQ)</b>
    </td>
  </tr>
</table>

---

## Quick Start

1. Download from the **[Official Website](https://sukibayashi.github.io/klara/)** or **[GitHub Releases](https://github.com/sukibayashi/klara/releases/latest)**:
   - **Windows Installer (Recommended)**: Run `Klara_v1.4.6_Setup.exe` for one-click setup and clean Windows Settings uninstall.
   - **Portable ZIP**: Extract `Klara_v1.4.6_Win64.zip` (e.g. `D:\Tools\Klara`) and launch **`Klara.exe`**.
2. **Enable Headphone / Speaker EQ (Left Pane, Standalone)**: Click **`Install Klara Engine`** at the top-left and check your playback device(s).

---

## AI Microphone Setup Guide (VB-Audio Virtual Cable)

Headphone & speaker tuning works **right out of the box**. To send AI noise removal, keyboard filtering, and voice polish into Discord, games, or OBS, install the free **VB-Audio Virtual Cable** in 3 steps:

<p align="center">
  <img src="docs/assets/en/guide-vbcable.webp" width="760" alt="Klara VB-Audio Virtual Cable Setup" />
</p>

1. **Install Virtual Cable**: Download the free Windows ZIP from [VB-Audio Virtual Cable](https://vb-audio.com/Cable/), extract it, right-click **`VBCABLE_Setup_x64.exe`** → **Run as administrator** → **Install Driver**, then **restart your PC once**.
2. **Connect in Klara (see ① & ② above)**: ① **Input** = your physical microphone; ② **Virtual** = **`CABLE Input (VB-Audio Virtual Cable)`**, then click **`Start Mic`** (and optionally run **Calibrate**).
3. **Select Virtual Mic in Apps / Games**: Set your Microphone / Input Device in Discord, Apex Legends, VALORANT, or OBS to **`CABLE Output (VB-Audio Virtual Cable)`**.

---

## Windows SmartScreen Notice

- As an independent free open-source project without a commercial code-signing certificate yet, Windows SmartScreen may show **"Windows protected your PC"** on first run — click **More info** → **Run anyway**.
- All official releases are built transparently from this public repository via **GitHub Actions CI** with verifiable `SHA256SUMS.txt`.

---

## Technical Specifications (For Power Users)

<details>
<summary>Expand architecture, DSP pipeline, anti-cheat compliance & build instructions</summary>

| Component | Technical Details |
| :--- | :--- |
| **Audio Engine** | Native `C++20`, standalone 64-bit double-precision cascaded biquad Windows APO (`KlaraEngine.dll`), 6 ms click-free hot-reload, zero Equalizer APO dependency, full endpoint registry backup & lossless `Uninstall.exe`. |
| **AI Mic Pipeline** | `DeepFilterNet3` 48 kHz neural denoise (auto-switches to ultra-light `RNNoise` in-game), sub-band transient keyboard filter, 300 ms multi-band de-reverb, bidirectional 2D voice pad, soft-knee Anti-Scream Mic, and 600 ms WASAPI USB/Bluetooth hot-plug auto-reconnect. |
| **Graphics & Footprint** | Pure CPU `Direct2D / DirectWrite` 100 Hz tray flyout (`0% GPU`); main window releases all `DX11` VRAM when hidden or minimized (`~12 MB` idle RAM). |
| **Anti-Cheat & Hotkeys** | Native `RegisterHotKey` (zero keyboard hooks, Shift/Ctrl-tolerant single-key binding) and passive `SetWinEventHook` foreground detection — zero kernel drivers, zero DLL injection, never calls `OpenProcess` on games. |
| **Sound Match & Presets** | Multi-node `jsDelivr` CDN mirror for 5,000+ AutoEq curves, 6-band staircase pure-tone test & loudness-matched 5-round Music A/B blind tuner; 6 measured official presets (`Klara_Normal`, `Klara_Normal_Beat`, `Klara_Game_Balanced`, `Klara_Game_Footstep`, `Klara_Game_APEX`, `Klara_Game_Overwatch`). |

Build from source (Visual Studio 2022 + CMake):

```powershell
.\scripts\build.ps1
```

</details>

---

## Support Development

Klara is 100% free, open-source, and ad-free. Star the repo or buy the panda a bamboo:

- **Ko-fi**: [ko-fi.com/panpanda318](https://ko-fi.com/panpanda318)
- **Afdian**: [ifdian.net/a/panpanda318](https://ifdian.net/a/panpanda318)
