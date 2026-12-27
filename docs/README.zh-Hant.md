<div align="center">

<img src="assets/klara-logo.svg" width="112" height="112" alt="清瀾 Klara Logo" />

# 清瀾 Klara

[简体中文](../README.md) · **繁體中文** · [English](../README_EN.md) · [日本語](README.ja.md) · [한국어](README.ko.md)

**輕巧安靜的 Windows 調音與 AI 降噪助手 · 讓聲音回歸清澈，讓調音歸於純粹**

[![Release](https://img.shields.io/github/v/release/sukibayashi/klara?style=flat-square&color=007aff&label=Release)](https://github.com/sukibayashi/klara/releases)
[![Stars](https://img.shields.io/github/stars/sukibayashi/klara?style=flat-square&color=f57c00)](https://github.com/sukibayashi/klara/stargazers)
[![Downloads](https://img.shields.io/github/downloads/sukibayashi/klara/total?style=flat-square&color=1fa955)](https://github.com/sukibayashi/klara/releases)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-475569?style=flat-square)](#快速開始)
[![GPU](https://img.shields.io/badge/Idle%20GPU-0%25%20%7C%20~12%20MB%20RAM-10b981?style=flat-square)](#核心體驗)

[官方網站](https://sukibayashi.github.io/klara/) · [下載最新版](https://github.com/sukibayashi/klara/releases/latest) · [介面預覽](#介面預覽) · [麥克風 3 步教學](#開啟右側-ai-降噪麥克風vb-audio-virtual-cable) · [技術規格](#技術規格寫給進階與極客玩家) · [贊助支持](#贊助支持)

<br/>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/zh-Hant/hero-dark.webp" />
  <source media="(prefers-color-scheme: light)" srcset="assets/zh-Hant/hero-light.webp" />
  <img src="assets/zh-Hant/hero-light.webp" width="96%" alt="清瀾 Klara 主介面預覽" />
</picture>

</div>

---

## 核心體驗

- **裝上即用，不依賴其他軟體**：獨立執行，不綑綁任何第三方驅動。切換耳機或喇叭會自動記住各自調音；不想用了，隨時一鍵無損還原系統原聲。
- **智慧調音，聽見你的專屬音色**：不用懂赫茲與參數。5,000+ 耳機型號一搜即用；也可以做個簡短的聽力測試或聽歌盲選，自動調出最順耳的聲音。
- **AI 降噪，只留清晰人聲**：智慧濾除鍵盤聲、風扇底噪與空房間回音；打遊戲時自動切入超輕省電模式，不搶幀率。內建自然人聲美化與趣味變聲，插拔裝置自動恢復。
- **點一下系統匣，聲音盡在掌握**：單擊右下角圖示瞬間滑出小窗，耳機與喇叭直接展開一鍵切換、換預設、一鍵靜音（附水滴提示音）、滾輪 1% 細調音量，背景零顯卡佔用。
- **進遊戲聽腳步，退遊戲享音樂**：內建 12 款熱門 FPS 一鍵勾選清單，支援為每款遊戲單獨指定預設（Apex / 鬥陣特攻已內建實測專屬調音），遊戲開啟自動切入，關閉立即還原。
- **全螢幕遊戲，一鍵掌控**：免切出桌面即可用快捷鍵隨時靜音、開關調音或切換音效，附帶輕柔提示音，安心相容主流反作弊。

---

## 介面預覽

<table>
  <tr>
    <td width="38%" align="center">
      <img src="assets/zh-Hant/feature-flyout.webp" alt="系統匣快捷浮窗" /><br/>
      <b>系統匣快捷浮窗（切耳機 · 選預設 · 一鍵靜音 · 調音量）</b>
    </td>
    <td width="62%" align="center">
      <img src="assets/zh-Hant/feature-autogame.webp" alt="遊戲自動切換 EQ" /><br/>
      <b>遊戲自動切換 EQ（12 款熱門 FPS 一鍵勾選 + 單遊戲專屬預設）</b>
    </td>
  </tr>
</table>

---

## 快速開始

1. 前往 **[官方網站](https://sukibayashi.github.io/klara/)** 或 **[GitHub Releases](https://github.com/sukibayashi/klara/releases/latest)** 下載（二選一）：
   - **一鍵安裝版（推薦）**：執行 `Klara_v1.4.5_Setup.exe` 完成安裝（支援開始功能表與 Windows 設定一鍵無損移除）。
   - **綠色可攜版**：下載 `Klara_v1.4.5_Win64.zip` 解壓至任意路徑（如 `D:\Tools\Klara`），雙擊 **`Klara.exe`** 啟動。
2. 點擊左上角 **`安裝 Klara 引擎`**，勾選耳機/喇叭即可啟用系統調音。

---

## 開啟右側 AI 降噪麥克風（VB-Audio Virtual Cable）

左側耳機/喇叭調音**裝上就能用**。若想把右側的 **AI 降噪、鍵盤過濾與人聲美化** 接入 Discord、遊戲或 OBS，依以下 3 步安裝免費虛擬音效卡：

<p align="center">
  <img src="assets/zh-Hant/guide-vbcable.webp" width="760" alt="清瀾 Klara 與 VB-Audio Virtual Cable 設定圖解" />
</p>

1. **安裝虛擬音效卡**：前往 [VB-Audio Virtual Cable 官網](https://vb-audio.com/Cable/) 免費下載解壓，右鍵 **`VBCABLE_Setup_x64.exe`** → **以系統管理員身分執行** → 點擊 **Install Driver**，完成後**重新開機一次**。
2. **在清瀾右側連接（對照上圖 ① ②）**：①「輸入麥」選實體麥克風；②「虛擬出」選 **`CABLE Input (VB-Audio Virtual Cable)`**，點右上角 **`啟動`** 與 **`兩步校準精靈`**。
3. **在遊戲 / 語音軟體中選用虛擬麥**：將 Discord / Apex / 特戰英豪 / OBS 的輸入麥克風設為 **`CABLE Output (VB-Audio Virtual Cable)`** 即可！

---

## 安全提示（Windows SmartScreen）

- 個人免費開源專案尚未購買商業程式碼簽章憑證，首次執行可能顯示「Windows 已保護您的電腦」，點擊 **「其他資訊」→「仍要執行」** 即可。
- 所有官方 Release 皆由 **GitHub Actions** 公開原始碼雲端自動編譯並附 `SHA256SUMS.txt`。

---

## 技術規格（寫給進階與極客玩家）

<details>
<summary>展開檢視底層架構、DSP 管線、反作弊合規與原始碼建置說明</summary>

| 模組 | 實作細節 |
| :--- | :--- |
| **核心引擎** | 原生 `C++20`，獨立 64 位元雙精度級聯雙二階 Windows APO（`KlaraEngine.dll`），6 ms 無爆音熱重載，不需 Equalizer APO，完整備份登錄檔並支援 `Uninstall.exe` 無損還原。 |
| **AI 麥克風管線** | `DeepFilterNet3` 48 kHz 深度降噪（遊戲中自動切換極輕 `RNNoise`）+ 子頻段瞬態鍵盤濾波 + 300 ms 多頻段去回音 + 雙向連動 2D 音色盤 + 招牌「防破防降噪麥」+ WASAPI USB/藍牙熱插拔 600 ms 自動重連。 |
| **圖形與低佔用** | 系統匣浮窗採純 CPU `Direct2D / DirectWrite` 100 Hz 渲染（`0% GPU`）；主視窗隱藏或最小化自動釋放 `DX11` 顯存，常駐記憶體 `~12 MB`。 |
| **反作弊與快捷鍵** | 原生 `RegisterHotKey`（零鍵盤掛鉤，支援單鍵 `Shift / Ctrl` 寬容註冊）、被動 `SetWinEventHook` 前景事件監聽，零核心驅動、零 DLL 注入、絕不對遊戲呼叫 `OpenProcess`。 |
| **智慧調音與預設** | 多節點 `jsDelivr` CDN 檢索 5,000+ AutoEq 實測曲線、6 頻段階梯純音測聽 + 嚴格等響度 5 輪音樂 A/B 盲聽；內建 6 套實測官方預設（含 Apex / 鬥陣特攻專屬曲線）。 |

</details>

---

## 贊助支持

- **Ko-fi**：[ko-fi.com/panpanda318](https://ko-fi.com/panpanda318)
- **愛發電**：[ifdian.net/a/panpanda318](https://ifdian.net/a/panpanda318)
