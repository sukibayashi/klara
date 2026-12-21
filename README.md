# Klara

> 极简、轻巧、反作弊安全的 Windows 桌面音频与麦克风处理工具（C++20 / 原生 Win32 / WASAPI）

![Version](https://img.shields.io/badge/version-v1.1.8-0ea5e9)
![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11%20x64-1f2937)
![License](https://img.shields.io/badge/license-MIT-22c55e)

## 核心特性

### 1. 耳机 EQ 自动切换（模式 A · 反作弊安全）
- **4 种模式一键切换**：`关闭 EQ (耳机原声)` / `自动检测游戏` / `强制一般 EQ` / `强制游戏 EQ`。
- **本地独立配置**：EQ 预设文件存放在 `eq_profiles\` 文件夹（兼容 Equalizer APO 标准 `.txt` 语法）。
- **从运行中窗口一键添加游戏**：自动抓取真实游戏 `.exe`，全程仅使用 `CreateToolhelp32Snapshot` 枚举进程名，绝不 `OpenProcess`、不读内存、不注入 DLL，兼容大陆游戏反作弊（ACE 等）。

### 2. 麦克风实时 AI 降噪、房间去回声与专业人声美化
- **双 AI 引擎自由切换（0 显存占用）**：
  - `DeepFilterNet3`（48 kHz 专业级 AI 降噪，需同目录放置 `deep_filter_ladspa.dll`）；
  - `RNNoise`（内置纯 C 轻量神经网络模型，私有内存仅 ~3 MB）。
- **双阈值滞回门控（Hysteresis Gate）+ 房间去回声（De-Reverb）**：消除近距离机械键盘敲击与空房间墙面回响，彻底防止句尾最后一个字「啪塔啪塔」抖动。
- **自由节奏两步校准向导**：
  - 第 1 步（4 秒）：屏蔽中文输入法与按键提示音，静默敲键盘测量键盘噪音峰值；
  - 第 2 步（不限时）：按自然语速朗读诗句并按 `Enter` 确认，自动标定输入增益、AI 降噪、防啪嗒门控与去回声（纯内存分析，零录音文件落地）。
- **专业人声美化**：2D 声色环绕画板 + **磁性暖声 (Warmth)** + **齿音消除 (De-Esser)** + **人声压缩 (Comp)** + **低切立体板式混响** + 5 组一键预设。
- **轻量趣味变声**（< 0.1 MB 内存，关闭时 0% CPU）：战术对讲机 / 低沉大叔 / 恶魔低音 / 轻量女声 / 搞怪花栗鼠 / 赛博机器人 / 扩音大喇叭。
- **简体中文 / English** 实时切换，托盘驻留自动裁剪闲置工作集内存。

## 快速编译

需安装 Visual Studio 2022（含 C++ 桌面开发组件与 CMake）：

```powershell
# 1. （可选）下载 DeepFilterNet3 48kHz 专业降噪模块
.\scripts\download_deepfilter.ps1

# 2. 一键编译 Release x64 并输出 Klara.exe 到根目录
.\build.ps1
```

## 版本记录
- **v1.1.8**：首个 GitHub 完整稳定基线版（双引擎 AI 降噪、房间去回声、两步自由朗读校准、专业人声美化、7 种轻量趣味变声、游戏自动 EQ 切换）。
