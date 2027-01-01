# Klara for macOS（实验性）

面向 Apple Silicon Mac，需要 macOS 14.2 或更高版本。界面以原项目的简体中文双栏调音台为准，麦克风和系统 EQ 使用 Core Audio，音频在本机处理。启动后默认待机。

## 操作

- 麦克风降噪。右侧选择输入麦，虚拟出先选“仅看电平或录音”，点“启动引擎”并允许麦克风权限。AI 默认 RNNoise，强度 88%，键盘过滤 20%。停止后可切换引擎，再启动。两步校准先安静打字 6 秒，再自然朗读并应用建议。
- 录音和离线处理。待机时点顶部“降噪录音”选择保存位置，结束时点“停止录音”。已有录音可拖入窗口，或选择“音频文件”。先在调音台设参数，文件面板中切换人声或仅均衡、导出和试听。文件导出为 48 kHz 双声道 16 位 WAV。语音处理把左右声道混合后送入引擎，仅均衡会保留立体声。
- 虚拟麦克风（试用）。关闭监听耳返，虚拟出选择 Klara Microphone，启动引擎，允许录制系统音频。必要时退出并重新打开 Klara，再在会议软件中选择同名输入。橙色电平显示回读。停止引擎会移除临时设备。耳返与虚拟输出切换使用，耳返请选择耳机。
- 系统 EQ（试用）。选择左侧输出和预设，点击左上角“启动 Klara 系统 EQ”，允许录制系统音频。再次点击停止。系统 EQ、麦克风和文件导出共用处理通道，每次运行一项。
- EQ 调音台。拖动推子调节增益，点推子下的频率编辑频率、Q 值与类型。智能调音按实际响应计算总增益余量，支持导入参数 EQ 文本和最多 32 个频段。自动检测游戏根据添加的 Mac 应用是否运行切换一般和游戏预设。语音链路的独立 EQ 在“配置”里选择。自定义预设保存在 ~/Library/Application Support/Klara 的 EQ 和人声子目录。
- 关闭主窗口后可从菜单栏返回或停止处理，退出 Klara 会结束录音。快捷键在应用内生效。Windows 的在线耳机库、测听盲选及全局快捷键暂缺。

## 构建和验证

使用 Xcode 命令行工具、CMake 3.20 或更高版本、Rust/Cargo 和 Python 3。在仓库根目录运行下列命令，首次构建需要联网获取锁定的 Rust 依赖。模型和六套 EQ 随应用打包。

```sh
bash macos/build.sh
codesign --verify --deep --strict dist/Klara.app
dist/Klara.app/Contents/MacOS/Klara --devices
dist/Klara.app/Contents/MacOS/Klara --render input.wav result.wav rn 0.88 0.20 0 0 0
```

渲染参数依次为输入路径、新 WAV 路径、引擎（df、rn、voice 或 eq）、降噪强度、门限、去混响、EQ 编号、变声编号。后三项默认 0。强度与去混响取 0 到 1，门限取 0 到 0.95，两个编号取 0 到 6。voice 关闭 AI，eq 仅处理立体声均衡。命令行拒绝覆盖已有文件。

构建脚本使用临时签名（ad hoc）。可在仓库根目录运行 `open dist/Klara.app` 启动。需要安装时，将 `dist/Klara.app` 拖到“应用程序”文件夹。

## 复现降噪评测

Python 3.11 以上安装 numpy、scipy、soundfile、pystoi，需有系统中文语音 Tingting 和 Li-Mu (Enhanced)。在仓库根目录运行 `python3 macos/evaluate.py`。默认测试刚构建的 dist/Klara.app，也可在命令末尾指定其他 .app 路径。脚本下载并校验两段英语朗读和三段实录噪声，调用 say 合成中文，检查尾帧，再将音频及指标写到 build/eval。metrics.csv 覆盖 24 组输入与两种引擎，tuning.csv 追加三种场景的 DeepFilterNet3 强度实验。STOI、SI-SDR 使用中间 6 秒，gap_db 仅使用开头第 0.5 至 1 秒的纯噪声。
