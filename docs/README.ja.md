<div align="center">

<img src="assets/klara-logo.svg" width="112" height="112" alt="Klara Logo" />

# Klara

[简体中文](../README.md) · [繁體中文](README.zh-Hant.md) · [English](../README_EN.md) · **日本語** · [한국어](README.ko.md)

**軽くて静かな Windows 音質調整＆AI ノイズ除去ツール · 澄みわたる声、研ぎ澄まされた音**

[![Release](https://img.shields.io/github/v/release/sukibayashi/klara?style=flat-square&color=007aff&label=Release)](https://github.com/sukibayashi/klara/releases)
[![Stars](https://img.shields.io/github/stars/sukibayashi/klara?style=flat-square&color=f57c00)](https://github.com/sukibayashi/klara/stargazers)
[![Downloads](https://img.shields.io/github/downloads/sukibayashi/klara/total?style=flat-square&color=1fa955)](https://github.com/sukibayashi/klara/releases)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-475569?style=flat-square)](#クイックスタート)
[![GPU](https://img.shields.io/badge/Idle%20GPU-0%25%20%7C%20~12%20MB%20RAM-10b981?style=flat-square)](#主な特徴)

[公式サイト](https://sukibayashi.github.io/klara/) · [最新版をダウンロード](https://github.com/sukibayashi/klara/releases/latest) · [スクリーンショット](#スクリーンショット) · [マイク設定ガイド](#右側-ai-マイク設定ガイドvb-audio-virtual-cable) · [技術仕様](#技術仕様上級者開発者向け) · [応援する](#開発を応援する)

<br/>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/ja/hero-dark.webp" />
  <source media="(prefers-color-scheme: light)" srcset="assets/ja/hero-light.webp" />
  <img src="assets/ja/hero-light.webp" width="96%" alt="Klara メイン UI" />
</picture>

</div>

---

## 主な特徴

- **入れるだけ、他ソフト不要で完結**：外部ソフトに依存せず単体で動作。ヘッドホンやスピーカーを切り替えてもそれぞれの設定を自動記憶し、いつでも元通りに戻せます。
- **あなたの耳に合わせた、スマート調音**：難しい周波数知識は不要。5,000 機種以上から探して即適用できるほか、簡単な聴感テストに答えるだけで好みの音へ自動調整します。
- **AI ノイズ除去、声だけをクリアに**：キーボード音・ファン音・部屋の反響をリアルタイムで除去。ゲーム中は自動で省電力モードに切り替わりフレームレートを守ります。自然なボイス補正や抜き差し時の自動復帰も完備。
- **トレイをひと押し、音を自在に操作**：タスクトレイを 1 回クリックするだけで滑らかに開き、出力機器の一覧切替・プリセット変更・マイクミュート・ホイール 1% 音量調整がすぐ終わります（待機時 GPU 0%）。
- **ゲーム中は足音強調、終了後は高音質音楽へ**：人気 FPS 12 タイトルのワンクリックリスト内蔵（Apex / Overwatch 専用プリセット自動対応）。ゲーム起動で自動切替、終了と同時に普段の音楽へ戻ります。
- **フルスクリーンでも、ひと押し操作**：ゲーム画面のままマイクミュートや音質切替が可能。優しい水滴音で状態が分かり、アンチチートにも安心対応。

---

## スクリーンショット

<table>
  <tr>
    <td width="38%" align="center">
      <img src="assets/ja/feature-flyout.webp" alt="トレイ小窓" /><br/>
      <b>トレイ小窓（ワンクリック出力切替・ミュート・音量）</b>
    </td>
    <td width="62%" align="center">
      <img src="assets/ja/feature-autogame.webp" alt="ゲーム自動 EQ 切替" /><br/>
      <b>ゲーム自動 EQ 切替（人気 FPS 12 タイトル＆個別 EQ 指定）</b>
    </td>
  </tr>
</table>

---

## クイックスタート

1. **[公式サイト](https://sukibayashi.github.io/klara/)** または **[GitHub Releases](https://github.com/sukibayashi/klara/releases/latest)** からダウンロード：
   - **インストーラー版（おすすめ）**：`Klara_v1.4.5_Setup.exe` を実行してワンクリック導入（Windows 設定から無損失アンインストール対応）。
   - **ポータブル ZIP 版**：`Klara_v1.4.5_Win64.zip` を展開して **`Klara.exe`** を起動。
2. 左上の **`Klara エンジンを導入`** からお使いの再生デバイスを選択すれば、すぐにシステム調音が有効になります。

---

## 右側 AI マイク設定ガイド（VB-Audio Virtual Cable）

左側のヘッドホン調音は**そのまま即動作します**。右側の AI ノイズ除去やキーボード遮断を Discord やゲームへ送るには無料の **VB-Audio Virtual Cable** を 3 ステップで導入します：

<p align="center">
  <img src="assets/ja/guide-vbcable.webp" width="760" alt="Klara VB-Audio Virtual Cable 設定図解" />
</p>

1. **仮想ケーブルを導入**：[VB-Audio Virtual Cable 公式サイト](https://vb-audio.com/Cable/) から無料 ZIP を展開し、**`VBCABLE_Setup_x64.exe`** を右クリック → **管理者として実行** → **Install Driver** を押し、PC を 1 回再起動。
2. **Klara 右側で接続（上図 ① ②）**：①「入力」に物理マイク、②「仮想出力」に **`CABLE Input (VB-Audio Virtual Cable)`** を選んで「マイク開始」を押します。
3. **Discord / ゲーム側で指定**：音声入力マイクを **`CABLE Output (VB-Audio Virtual Cable)`** に設定して完了！

---

## 技術仕様（上級者・開発者向け）

<details>
<summary>アーキテクチャ・DSP パイプライン・アンチチート設計を表示</summary>

| 項目 | 技術詳細 |
| :--- | :--- |
| **オーディオエンジン** | ネイティブ `C++20`、独立 64-bit 倍精度双二次 Windows APO（`KlaraEngine.dll`）、6 ms 無ノイズ熱切替、Equalizer APO 不要、レジストリ完全バックアップ＆無損失復元。 |
| **AI マイク処理** | `DeepFilterNet3` 48 kHz（ゲーム中は超軽量 `RNNoise` 自動切替）＋サブバンド瞬間キーボード抑制＋300 ms マルチバンド残響除去＋双方向 2D 音色パッド＋防爆ノイキャン＋WASAPI USB/Bluetooth 600 ms 自動再接続。 |
| **描画・負荷** | トレイ小窓は純 CPU `Direct2D / DirectWrite` 100 Hz 描画（`GPU 0%`）。メイン画面格納時は `DX11` VRAM を完全解放（待機メモリ `~12 MB`）。 |
| **アンチチート設計** | ネイティブ `RegisterHotKey`（フック不使用・Shift/Ctrl 併用許容）＋パッシブ `SetWinEventHook` 監視。カーネルドライバ・DLL 注入・`OpenProcess` 一切なし。 |
| **自動調整・ビルド** | マルチノード `jsDelivr` CDN による 5,000+ AutoEq 取得、6 バンド階段法純音測定＋等ラウドネス音楽 A/B 比較。GitHub Actions 公開ビルド＆`SHA256SUMS.txt` 付属。 |

</details>

---

## 開発を応援する

- **Ko-fi**：[ko-fi.com/panpanda318](https://ko-fi.com/panpanda318)
- **Afdian**：[ifdian.net/a/panpanda318](https://ifdian.net/a/panpanda318)
