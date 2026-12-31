<div align="center">

<img src="docs/assets/klara-logo.svg" width="112" height="112" alt="清澜 Klara Logo" />

# 清澜 Klara

**简体中文** · [繁體中文](docs/README.zh-Hant.md) · [English](README_EN.md) · [日本語](docs/README.ja.md) · [한국어](docs/README.ko.md)

**轻巧安静的 Windows 调音与 AI 降噪助手 · 让声音回归清澈，让调音归于纯粹**

[![Release](https://img.shields.io/github/v/release/sukibayashi/klara?style=flat-square&color=007aff&label=Release)](https://github.com/sukibayashi/klara/releases)
[![Stars](https://img.shields.io/github/stars/sukibayashi/klara?style=flat-square&color=f57c00)](https://github.com/sukibayashi/klara/stargazers)
[![Downloads](https://img.shields.io/github/downloads/sukibayashi/klara/total?style=flat-square&color=1fa955)](https://github.com/sukibayashi/klara/releases)
[![Platform](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-475569?style=flat-square)](#快速开始)
[![GPU](https://img.shields.io/badge/Idle%20GPU-0%25%20%7C%20~12%20MB%20RAM-10b981?style=flat-square)](#核心体验)
[![License](https://img.shields.io/badge/License-MIT-64748b?style=flat-square)](THIRD_PARTY_LICENSES.md)

[官方网站](https://sukibayashi.github.io/klara/) · [下载最新版](https://github.com/sukibayashi/klara/releases/latest) · [功能预览](#界面预览) · [麦克风 3 步配置](#开启右侧-ai-降噪麦克风vb-audio-virtual-cable) · [技术规格](#技术规格写给进阶与极客玩家) · [赞助支持](#支持作者)

<br/>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/zh-Hans/hero-dark.webp" />
  <source media="(prefers-color-scheme: light)" srcset="docs/assets/zh-Hans/hero-light.webp" />
  <img src="docs/assets/zh-Hans/hero-light.webp" width="96%" alt="清澜 Klara 主界面预览" />
</picture>

</div>

---

## 核心体验

- **装上即用，不依赖其他软件**：独立运行，不捆绑任何第三方驱动。切换耳机或音箱会自动记住各自调音；不想用了，随时一键无损还原系统原声。
- **智能调音，听见你的专属音色**：不用懂赫兹和参数。5,000+ 耳机型号一搜即用；也可以做个简短的听力测试或听歌盲选，自动调出最顺耳的声音。
- **AI 降噪，只留清晰人声**：智能滤除键盘声、风扇底噪与空房间回声；打游戏时自动切入超轻省电模式，不抢帧率。内置自然人声美化与趣味变声，插拔设备自动恢复。
- **点一下托盘，声音尽在掌握**：单击右下角图标瞬间滑出小窗，耳机/音箱直接展开一键切换、切预设、一键禁麦（带水滴提示音）、滚轮 1% 细调系统音量，后台零显卡占用。
- **进游戏听脚步，退游戏享音乐**：内置 12 款热门 FPS 一键勾选清单，支持为每款游戏单独绑定预设（Apex / 守望先锋已内置实测专属调音），游戏开启自动切入，退出立即还原。
- **全屏游戏，一键掌控**：不切出桌面也能用快捷键随时禁麦、开关调音或切换音效，附带轻柔提示音，安心兼容主流反作弊。

---

## 界面预览

<table>
  <tr>
    <td width="38%" align="center">
      <img src="docs/assets/zh-Hans/feature-flyout.webp" alt="托盘快捷浮窗" /><br/>
      <b>托盘快捷浮窗（切耳机 · 选预设 · 一键禁麦 · 调音量）</b>
    </td>
    <td width="62%" align="center">
      <img src="docs/assets/zh-Hans/feature-autogame.webp" alt="游戏自动切换 EQ" /><br/>
      <b>游戏自动切换 EQ（12 款热门 FPS 一键勾选 + 单游戏专属预设）</b>
    </td>
  </tr>
</table>

---

## 快速开始

1. 前往 **[官方网站](https://sukibayashi.github.io/klara/)** 或 **[GitHub Releases](https://github.com/sukibayashi/klara/releases/latest)** 下载（二选一）：
   - **一键安装版（推荐）**：下载 `Klara_v1.4.6_Setup.exe` 双击完成安装（支持开始菜单与 Windows 设置一键无损卸载）。
   - **绿色便携版**：下载 `Klara_v1.4.6_Win64.zip` 解压到任意目录（如 `D:\Tools\Klara`），双击 **`Klara.exe`** 启动。
2. **开启耳机 / 音箱调音（左侧，装上就能用）**：点击左上角 **`安装 Klara 引擎`**，勾选你的播放设备即可生效。

---

## 开启右侧 AI 降噪麦克风（VB-Audio Virtual Cable）

左侧耳机/音箱调音**无需任何第三方软件**。如果想把右侧的 **AI 降噪、键盘过滤与人声美化** 接入 Discord、游戏语音、微信或 OBS，只需 3 步安装免费虚拟声卡：

<p align="center">
  <img src="docs/assets/zh-Hans/guide-vbcable.webp" width="760" alt="清澜 Klara 麦克风与 VB-Audio Virtual Cable 连接示意图" />
</p>

1. **下载安装虚拟声卡**：前往 [VB-Audio Virtual Cable 官网](https://vb-audio.com/Cable/) 免费下载并解压，右键 **`VBCABLE_Setup_x64.exe`** → **以管理员身份运行** → 点击 **Install Driver**，完成后**重启一次电脑**。
2. **在清澜右侧连接（对照上图 ① ②）**：① **输入麦** 选你的物理麦克风；② **虚拟出** 选 **`CABLE Input (VB-Audio Virtual Cable)`**，点击右上角 **`启动`** 与 **`两步校准向导`**。
3. **在游戏 / 语音软件中选中虚拟麦**：打开 Discord / Apex / 无畏契约 / 微信 / OBS 音频设置，将输入设备（麦克风）改为 **`CABLE Output (VB-Audio Virtual Cable)`** 即可！

---

## 安全提示（Windows SmartScreen）

- 清澜 Klara 为个人免费开源项目，尚未购买商业代码签名证书，首次启动时 Windows 可能弹出 **「Windows 已保护你的电脑」**：点击 **「更多信息」→「仍要运行」** 即可。
- 所有官方 Release 均由 **GitHub Actions** 从本公开仓库云端透明编译，并附带 `SHA256SUMS.txt` 校验值。

---

## 技术规格（写给进阶与极客玩家）

<details>
<summary>展开查看底层架构、DSP 管线、反作弊合规与源码构建说明</summary>

| 模块 | 实现细节 |
| :--- | :--- |
| **核心引擎** | 原生 `C++20`，自研独立 64 位双精度级联双二阶 Windows APO（`KlaraEngine.dll`），6 ms 无爆音热重载，零 Equalizer APO 依赖，自动备份设备音频注册表并支持 `Uninstall.exe` 无损还原。 |
| **AI 麦克风管线** | `DeepFilterNet3` 48 kHz 深度学习降噪（游戏运行时自动切换极轻 `RNNoise`）+ 子带瞬态键盘滤波 + 300 ms 多频段去回声 + 双向联动 2D 音色盘 + 招牌「防破防降噪麦（软拐点渐进压限）」+ WASAPI USB/蓝牙热插拔 600 ms 自动重连。 |
| **图形与低占用** | 托盘快捷浮窗采用纯 CPU `Direct2D / DirectWrite` 100 Hz 渲染（`0% GPU`）；主窗口最小化或隐藏至托盘后自动释放 `DX11` 显存，常驻内存 `~12 MB`。 |
| **反作弊与快捷键** | 全局快捷键基于 Windows 原生 `RegisterHotKey`（零键盘钩子，支持单键 `Shift / Ctrl` 宽容注册）；游戏检测基于被动 `SetWinEventHook` 前台事件，零内核驱动、零 DLL 注入、绝不对游戏调用 `OpenProcess`。 |
| **智能调音与预设** | 多节点 `jsDelivr` CDN 镜像检索 5,000+ AutoEq 实测曲线；6 频段改良阶梯纯音测听 + 严格等响度 5 轮音乐 A/B 盲听；内置 6 套实测官方预设（`Klara_Normal`、`Klara_Normal_Beat`、`Klara_Game_Balanced`、`Klara_Game_Footstep`、`Klara_Game_APEX`、`Klara_Game_Overwatch`）。 |

自行编译（Visual Studio 2022 + CMake）：

```powershell
.\scripts\build.ps1
```

</details>

---

## 支持作者

清澜 Klara 永久免费开源、无广告、无遥测。如果它帮到了你，欢迎点一颗 **Star** 或请熊猫吃根竹子：

- **爱发电**：[ifdian.net/a/panpanda318](https://ifdian.net/a/panpanda318)
- **Ko-fi**：[ko-fi.com/panpanda318](https://ko-fi.com/panpanda318)
