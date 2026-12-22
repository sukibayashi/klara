# Klara

> 极简、轻巧、反作弊安全的 Windows 桌面音频与麦克风处理工具（C++20 / Dear ImGui + DX11 / WASAPI）

![Version](https://img.shields.io/badge/version-v1.2.3-0ea5e9)
![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11%20x64-1f2937)
![License](https://img.shields.io/badge/license-MIT-22c55e)

## 核心特性

### 1. 独立自研 KlaraAPO 耳机引擎 & 图形化 EQ 调音台（模式 A · 反作弊安全）
- **完全脱离 Equalizer APO 依赖**：内置自研原生 Windows APO 插件 `KlaraAPO.dll`（静态 CRT、64 位双精度级联双二阶滤波、无锁三缓冲热重载、6 ms 无爆音交叉淡入淡出），支持一键安装到指定耳机/音箱并在卸载时 100% 二进制无损还原原始 `FxProperties`。
- **图形化参数 EQ 调音台**：融合 **SteelSeries GG** 对数频率响应曲线（可拖拽彩色频段节点、滚轮调 Q 值）与 **Realtek Audio Console** 竖向发光推子（悬停/拖动气泡实时显示 dB），并支持自定义 `Preamp`、滤波类型（`PK / LS / HS / LP / HP`）、频率 `Hz`、增益 `dB` 与 `Q` 值。
- **独立创建与实时试听 `.txt`**：支持新建、实时试听、保存、另存为与删除本地 `eq_profiles\` 文件夹内的 Equalizer APO 标准 `.txt` 预设。
- **4 种模式一键切换**：`关闭 EQ (耳机原声)` / `自动检测游戏` / `强制一般 EQ` / `强制游戏 EQ`。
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
- **暗色 / 浅色双主题 & 简体中文 / English 实时切换**：横向双栏现代工作台布局，同步 Windows DWM 标题栏颜色，收起到托盘后 0% GPU 占用并自动裁剪闲置工作集内存。

## 快速编译

需安装 Visual Studio 2022（含 C++ 桌面开发组件与 CMake）：

```powershell
# 1. （可选）下载 DeepFilterNet3 48kHz 专业降噪模块
.\scripts\download_deepfilter.ps1

# 2. 一键编译 Release x64 并输出 Klara.exe 到根目录
.\build.ps1
```

## 版本记录
- **v1.2.3**：EQ 调音台重磅升级——频响曲线自动计入总增益（`Preamp` 中文化为「总增益」）、实时显示「峰值增益」并将超过 `0 dB` 削波风险区高亮红色与支持「一键防爆」；彩色节点 100% 精准吸附曲线并简化固定 Q 值；推子顶部 dB 与底部 Hz 支持直接点击输入；顶部栏与左右底栏像素级对齐（移除多余圆标、将开机自启收纳至顶栏与托盘菜单）；修复游戏弹窗外层滚动条、重构矢量居中 `×` 按钮，并升级注册表图标识别精准跳过反作弊程序；麦克风两步校准向导算法全面收敛防过推，趣味变声新增响度均衡并精调轻量女声/花栗鼠/机器人音质。
- **v1.2.2**：为 `KlaraAPO.dll` 完整实现标准 **COM 聚合（`INonDelegatingUnknown` + `CoCreateFreeThreadedMarshaler`）**，彻底解决 Windows 音频引擎 `audiodg.exe` 实例化 APO 失败导致无声的问题；界面精修：版本号移至系统标题栏、消除 EQ 曲线下方竖条纹与 0 dB 紫线、优化推子顶部边距与丝滑拖拽手感、所有弹窗统一圆角与点击外侧自动关闭、游戏自动切换弹窗升级为等高表头 + 真实 `.exe` 图标卡片网格。
- **v1.2.1**：将 `KlaraAPO.dll` 移至受信任只读目录 `C:\Program Files\Klara\` 并采用官方 `RegisterAPO()` 注册；恢复一屏左右双栏布局。
- **v1.2.0**：引入 4x MSAA 矢量级 EQ 曲线、等宽对齐无滚动条推子、滚轮/Shift 0.1 dB 精调、高饱和悬停配色及源码全字符自动提取防缺字机制。
- **v1.1.10**：独立自研 Windows 系统级音频引擎 `KlaraAPO.dll`（64 位浮点级联 biquad + 6 ms 无爆音切换 + 零 CPU 文件热监听 + 一键 UAC 安装/无损卸载备份），彻底脱离 Equalizer APO 依赖。
- **v1.1.9**：全新横向双栏现代界面（Dear ImGui + DX11，托盘驻留 0% GPU）、暗色/浅色双主题一键切换、图形化参数 EQ 编辑器（对数频响曲线 + Realtek 竖向推子 + 自定义 Hz/dB/Q + 本地 `.txt` 新建/试听/保存）、麦克风 ClearCast 实时波形与视觉统一的 2D 声色画板。
- **v1.1.8**：首个 GitHub 完整稳定基线版（双引擎 AI 降噪、房间去回声、两步自由朗读校准、专业人声美化、7 种轻量趣味变声、游戏自动 EQ 切换）。
