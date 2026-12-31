const LANG_LABELS = {
  "en": "English",
  "zh-Hans": "简体中文",
  "zh-Hant": "繁體中文",
  "ja": "日本語",
  "ko": "한국어"
};

const I18N = {
  "zh-Hans": {
    pageTitle: "清澜 Klara — 轻巧安静的 Windows 调音与 AI 降噪助手",
    brandName: "清澜 Klara",
    navFeatures: "核心体验", navFlyout: "快捷浮窗", navGuide: "麦克风指南", navFaq: "安全与问答", navSupport: "赞助支持",
    heroBadge: "轻量免费 · 后台零显卡占用 · 开源无广告",
    heroTitle: "让声音回归清澈<br/>让调音归于纯粹",
    heroSub: "告别臃肿驱动与强制登录<br/>轻巧安静的 Windows 调音与 AI 降噪助手，打开即用",
    heroDownload: "免费下载 Windows 64位", heroSource: "浏览 GitHub 源码",
    heroMeta: "Windows 10/11 64位 · 提供安装版与便携版 · 一键无损还原",
    themeLight: "陶瓷白浅色", themeDark: "炭黑暗色",
    mGpu: "后台显卡占用", mRam: "常驻内存占用", mAutoEq: "支持耳机型号", mFlyout: "丝滑托盘小窗", mLangs: "原生界面语言",
    featKicker: "ESSENTIALS", featTitle: '好声音<span class="t-gap"></span>本该如此简单',
    featDesc: "没有臃肿后台和难懂术语<br/>把日常听歌、游戏听声与清晰开黑收进一个安静的小窗口",
    f1Title: '独立运行<span class="t-gap"></span>装上即用', f1Desc: "不捆绑任何第三方驱动，切换耳机或音箱会自动记住各自调音，随时一键无损还原系统原声。",
    perfOther: "传统耳机驱动套装",
    f2Title: '智能调音<span class="t-gap"></span>听见你的专属音色', f2Desc: "内置 5,000+ 耳机型号一键匹配，支持听感测听与听歌盲选，无需懂参数即可调出顺耳好声音。",
    eqPreNormal: "日常听歌", eqPreGame: "游戏脚步", guiActive: "已启用",
    eqFreq: "频率", eqGain: "增益", eqMode: "预设",
    f3Title: '全屏游戏<span class="t-gap"></span>一键掌控', f3Desc: "不用切出桌面，随时一键禁麦或切换音效，附带轻柔水滴提示音并安心兼容主流反作弊。",
    f4Title: 'AI 降噪<span class="t-gap"></span>只留清晰人声', f4Desc: "实时滤除键盘声、风扇底噪与房间回声，游戏时自动省电不掉帧，支持自然人声美化与自动重连。",
    micPanelTitle: "实时麦克风处理", stateOn: "运行中", stateOff: "已关闭",
    tagAiDenoise: "AI 降噪", tagKeyGate: "键盘过滤", tagDereverb: "房间去回声", tagVoiceFx: "人声美化与变声",
    flyKicker: "QUICK FLYOUT", flyTitle: '轻点托盘<span class="t-gap"></span>声音尽在掌握',
    flyDesc: "左键单击右下角图标瞬间滑出，常用音频操作一步到位，后台零显卡占用",
    flyL1: "耳机与音箱直接展开，点一下丝滑切换并同步各自调音",
    flyL2: "随日常/游戏模式自动变色，随时快速切换预设",
    flyL3: "一键禁麦或开麦，附带柔和清晰的升/降调水滴提示音",
    flyL4: "细腻跟手的系统音量条，支持滚轮 1% 微调与弹性反馈",
    gameKicker: "AUTO GAME EQ", gameTitle: '进游戏听脚步<span class="t-gap"></span>退游戏享音乐',
    gameDesc: "勾选常用游戏一次即可。启动游戏瞬间切入专属游戏 EQ，退出立即还原日常音乐调音。",
    gameL1: "内置 12 款主流 FPS 一键勾选清单，无需翻硬盘找深层文件",
    gameL2: "每个游戏卡片均可单独绑定不同 EQ（Apex / 守望先锋自动匹配专属预设）",
    gameL3: "后台静默感应，游戏全程零掉帧，安心兼容主流反作弊",
    vbKicker: "MICROPHONE SETUP", vbTitle: "3 分钟开启 AI 降噪麦克风",
    vbDesc: "左侧耳机调音装上即用<br/>如需将 AI 降噪与键盘过滤接入语音或游戏，按以下 3 步安装免费虚拟声卡",
    vbS1Title: "下载并安装 VB-Audio Virtual Cable", vbS1Desc: "前往官网下载免费压缩包并解压，右键 <code>VBCABLE_Setup_x64.exe</code> 选择「以管理员身份运行」→ 点击 Install Driver，完成后重启一次电脑。", vbLink: "前往 VB-Audio 官网免费下载 →",
    vbS2Title: "在清澜右侧连接物理麦与虚拟声卡", vbS2Desc: "对照左图标注：①「输入麦」选你的真实物理麦克风；②「虚拟出」选 <code>CABLE Input (VB-Audio Virtual Cable)</code>，然后点击右上角「启动」与「两步校准向导」。",
    vbS3Title: "在游戏或语音软件中选用 CABLE Output", vbS3Desc: "打开 Discord / Apex / 无畏契约 / 微信 / OBS 音频设置，将输入设备（麦克风）改为 <code>CABLE Output (VB-Audio Virtual Cable)</code> 即刻生效！",
    faqKicker: "SECURITY & FAQ", faqTitle: "常见问题与开源透明",
    q1Title: "为什么首次运行会出现「Windows 已保护你的电脑」？", q1Desc: "清澜 Klara 为个人免费开源项目，尚未购买商业代码签名证书，因此首次运行会触发微软默认未知发布者提醒。点击「更多信息」→「仍要运行」即可正常使用。",
    q2Title: "如何验证下载的程序安全无后门？", q2Desc: "所有官方 Release 均由 GitHub Actions 公开流水线从本仓库源码直接云端编译，并附带 SHA256SUMS.txt 校验值。源码 100% 开源透明，随时可自行编译。",
    q3Title: "后台挂着打游戏会掉帧或触发反作弊吗？", q3Desc: "不会。隐藏至托盘或最小化后自动释放全部显卡资源（后台 0% GPU）；不注入任何游戏进程、不使用键盘钩子，对主流反作弊 100% 友好。",
    q4Title: "卸载后会残留系统音效改动吗？", q4Desc: "不会。安装前会自动完整备份原设备的音频注册表属性；点击软件内卸载或运行 Uninstall.exe 即可 100% 无损还原出厂状态。",
    techTitle: "技术规格与底层架构",
    tech1K: "核心引擎", tech1V: "原生 C++20 · 独立 64 位双精度级联双二阶 Windows APO（KlaraEngine.dll），6 ms 无爆音热重载，无需 Equalizer APO，支持注册表完整备份与无损卸载。",
    tech2K: "AI 麦克风管线", tech2V: "DeepFilterNet3 48 kHz 深度降噪（游戏运行时自动切换极轻 RNNoise）、子带瞬态键盘滤波、300 ms 多频段去回声、防破防降噪麦（软拐点渐进压限）与 WASAPI USB/蓝牙热插拔 600 ms 自动重连。",
    tech3K: "图形与资源占用", tech3V: "托盘浮窗采用纯 CPU Direct2D / DirectWrite 100 Hz 渲染（0% GPU）；主窗口隐藏或最小化自动释放 DX11 显存，常驻内存 ~12 MB。",
    tech4K: "反作弊与快捷键", tech4V: "原生 RegisterHotKey（零键盘钩子，支持单键 Shift/Ctrl 宽容注册）、被动 SetWinEventHook 前台事件监听，零驱动、零 DLL 注入、绝不 OpenProcess 游戏。",
    tech5K: "智能调音与构建", tech5V: "多节点 jsDelivr CDN 镜像检索 5,000+ AutoEq 实测数据、6 频段改良阶梯纯音测听 + 严格等响度 5 轮音乐 A/B 盲听；GitHub Actions 云端透明编译并附 SHA256SUMS.txt。",
    supTitle: '永久免费开源<span class="t-gap"></span>请熊猫吃根竹子',
    supDesc: "无广告 · 无会员 · 无遥测<br/>如果清澜 Klara 帮到了你，欢迎点一颗 GitHub Star 或随喜赞助支持维护",
    supAfdian: "爱发电支持", supKofi: "Support on Ko-fi", supGh: "Star on GitHub"
  },
  "zh-Hant": {
    pageTitle: "清瀾 Klara — 輕巧安靜的 Windows 調音與 AI 降噪助手",
    brandName: "清瀾 Klara",
    navFeatures: "核心體驗", navFlyout: "快捷浮窗", navGuide: "麥克風教學", navFaq: "安全與問答", navSupport: "贊助支持",
    heroBadge: "輕量免費 · 背景零顯卡佔用 · 開源無廣告",
    heroTitle: "讓聲音回歸清澈<br/>讓調音歸於純粹",
    heroSub: "告別臃腫驅動與強制登入<br/>輕巧安靜的 Windows 調音與 AI 降噪助手，打開即用",
    heroDownload: "免費下載 Windows 64位元", heroSource: "瀏覽 GitHub 原始碼",
    heroMeta: "Windows 10/11 64位元 · 提供安裝版與可攜版 · 一鍵無損還原",
    themeLight: "陶瓷白淺色", themeDark: "炭黑深色",
    mGpu: "背景顯卡佔用", mRam: "常駐記憶體", mAutoEq: "支援耳機型號", mFlyout: "絲滑系統匣小窗", mLangs: "原生介面語言",
    featKicker: "ESSENTIALS", featTitle: '好聲音<span class="t-gap"></span>本該如此簡單',
    featDesc: "沒有臃腫背景與難懂術語<br/>把日常聽歌、遊戲聽聲與清晰語音收進一個安靜的小視窗",
    f1Title: '獨立執行<span class="t-gap"></span>裝上即用', f1Desc: "不綑綁任何第三方驅動，切換耳機或喇叭會自動記住各自調音，隨時一鍵無損還原系統原聲。",
    perfOther: "傳統耳機驅動套裝",
    f2Title: '智慧調音<span class="t-gap"></span>聽見你的專屬音色', f2Desc: "內建 5,000+ 耳機型號一鍵配對，支援聽感測聽與聽歌盲選，不用懂參數即可調出順耳好聲音。",
    eqPreNormal: "日常聽歌", eqPreGame: "遊戲腳步", guiActive: "已啟用",
    eqFreq: "頻率", eqGain: "增益", eqMode: "預設",
    f3Title: '全螢幕遊戲<span class="t-gap"></span>一鍵掌控', f3Desc: "不用切出桌面，隨時一鍵靜音或切換音效，附帶輕柔水滴提示音並安心相容主流反作弊。",
    f4Title: 'AI 降噪<span class="t-gap"></span>只留清晰人聲', f4Desc: "即時濾除鍵盤聲、風扇底噪與房間回音，遊戲時自動省電不掉幀，支援自然人聲美化與自動重連。",
    micPanelTitle: "即時麥克風處理", stateOn: "運作中", stateOff: "已關閉",
    tagAiDenoise: "AI 降噪", tagKeyGate: "鍵盤過濾", tagDereverb: "房間去回音", tagVoiceFx: "人聲美化與變聲",
    flyKicker: "QUICK FLYOUT", flyTitle: '輕點系統匣<span class="t-gap"></span>聲音盡在掌握',
    flyDesc: "左鍵單擊右下角圖示瞬間滑出，常用音訊操作一步到位，背景零顯卡佔用",
    flyL1: "耳機與喇叭直接展開，點一下絲滑切換並同步各自調音",
    flyL2: "隨日常/遊戲模式自動變色，隨時快速切換預設",
    flyL3: "一鍵靜音或開麥，附帶柔和清晰的升/降調水滴提示音",
    flyL4: "細膩跟手的系統音量條，支援滾輪 1% 微調與彈性回饋",
    gameKicker: "AUTO GAME EQ", gameTitle: '進遊戲聽腳步<span class="t-gap"></span>退遊戲享音樂',
    gameDesc: "勾選常用遊戲一次即可。啟動遊戲瞬間切入專屬遊戲 EQ，關閉立即還原日常音樂調音。",
    gameL1: "內建 12 款熱門 FPS 一鍵勾選清單，免翻硬碟找深層檔案",
    gameL2: "每個遊戲卡片皆可獨立指定專屬 EQ（Apex / 鬥陣特攻自動配對專屬預設）",
    gameL3: "背景靜默感應，遊戲全程零掉幀，安心相容主流反作弊",
    vbKicker: "MICROPHONE SETUP", vbTitle: "3 分鐘開啟 AI 降噪麥克風",
    vbDesc: "左側耳機調音裝上即用<br/>若需將 AI 降噪與鍵盤過濾接入語音或遊戲，按以下 3 步安裝免費虛擬音效卡",
    vbS1Title: "下載並安裝 VB-Audio Virtual Cable", vbS1Desc: "前往官網下載免費壓縮檔並解壓，右鍵 <code>VBCABLE_Setup_x64.exe</code> 選「以系統管理員身分執行」→ 點擊 Install Driver，完成後重新開機一次。", vbLink: "前往 VB-Audio 官網免費下載 →",
    vbS2Title: "在清瀾右側連接實體麥與虛擬音效卡", vbS2Desc: "對照左圖標註：①「輸入麥」選實體麥克風；②「虛擬出」選 <code>CABLE Input (VB-Audio Virtual Cable)</code>，點擊右上角「啟動」與「兩步校準精靈」。",
    vbS3Title: "在遊戲或語音軟體中選用 CABLE Output", vbS3Desc: "開啟 Discord / Apex / 特戰英豪 / OBS 音訊設定，將輸入裝置改為 <code>CABLE Output (VB-Audio Virtual Cable)</code> 即刻生效！",
    faqKicker: "SECURITY & FAQ", faqTitle: "常見問題與開源透明",
    q1Title: "為何首次執行會跳出「Windows 已保護您的電腦」？", q1Desc: "清瀾 Klara 為免費獨立開源專案，尚未購買商業程式碼簽章憑證。點擊「其他資訊」→「仍要執行」即可正常啟動。",
    q2Title: "如何驗證下載的檔案安全無後門？", q2Desc: "所有官方 Release 皆透過 GitHub Actions 公開流水線從本倉庫原始碼直接雲端編譯，並附上 SHA256SUMS.txt 供獨立驗證，也可隨時自行編譯。",
    q3Title: "背景常駐打遊戲會掉幀或觸發反作弊嗎？", q3Desc: "不會。隱藏至系統匣或最小化後完全釋放顯卡資源（0% GPU）；不注入任何遊戲進程、不使用鍵盤掛鉤，對主流反作弊 100% 友善。",
    q4Title: "移除後會殘留系統音效改動嗎？", q4Desc: "不會。安裝前會自動完整備份原裝置音訊登錄檔屬性，點擊移除或執行 Uninstall.exe 即可 100% 無損還原。",
    techTitle: "技術規格與底層架構",
    tech1K: "核心引擎", tech1V: "原生 C++20 · 獨立 64 位元雙精度級聯雙二階 Windows APO（KlaraEngine.dll），6 ms 無爆音熱重載，不需 Equalizer APO，支援完整備份與無損移除。",
    tech2K: "AI 麥克風管線", tech2V: "DeepFilterNet3 48 kHz 深度降噪（遊戲中自動切極輕 RNNoise）、子頻段瞬態鍵盤濾波、300 ms 多頻段去回音、防破防降噪麥（軟拐點漸進壓限）與 WASAPI USB/藍牙熱插拔 600 ms 自動重連。",
    tech3K: "圖形與資源佔用", tech3V: "系統匣浮窗採純 CPU Direct2D / DirectWrite 100 Hz 渲染（0% GPU）；主視窗隱藏或最小化自動釋放 DX11 顯存，常駐記憶體 ~12 MB。",
    tech4K: "反作弊與快捷鍵", tech4V: "原生 RegisterHotKey（零鍵盤掛鉤，支援單鍵 Shift/Ctrl 寬容註冊）、被動 SetWinEventHook 前景事件監聽，零驅動、零 DLL 注入、絕不 OpenProcess 遊戲。",
    tech5K: "智慧調音與建置", tech5V: "多節點 jsDelivr CDN 檢索 5,000+ AutoEq 實測資料、6 頻段改良階梯純音測聽 + 嚴格等響度 5 輪音樂 A/B 盲聽；GitHub Actions 雲端透明編譯並附 SHA256SUMS.txt。",
    supTitle: '永久免費開源<span class="t-gap"></span>請熊貓吃根竹子',
    supDesc: "無廣告 · 無會員 · 無遙測<br/>如果清瀾 Klara 幫到了你，歡迎點顆 GitHub Star 或在 Ko-fi 贊助支持",
    supAfdian: "愛發電支持", supKofi: "在 Ko-fi 贊助支持", supGh: "Star on GitHub"
  },
  "en": {
    pageTitle: "Klara — Lightweight Windows Audio Tuning & AI Noise Cancellation",
    brandName: "Klara",
    navFeatures: "Features", navFlyout: "Quick Flyout", navGuide: "Mic Guide", navFaq: "FAQ & Specs", navSupport: "Support",
    heroBadge: "Free & Lightweight · 0% Idle GPU · Open Source",
    heroTitle: "Clarity for your voice<br/>Craft for your ears",
    heroSub: "No bloated drivers or forced logins<br/>Quiet headphone tuning and AI mic denoising, ready in seconds",
    heroDownload: "Free Download (Win64)", heroSource: "Browse Source on GitHub",
    heroMeta: "Windows 10/11 (64-bit) · Installer & Portable ZIP · Lossless Restore",
    themeLight: "Ceramic White", themeDark: "Charcoal Dark",
    mGpu: "Idle GPU Usage", mRam: "Idle Memory", mAutoEq: "Headphone Models", mFlyout: "Smooth Tray Flyout", mLangs: "Native Languages",
    featKicker: "ESSENTIALS", featTitle: "Great sound shouldn't feel complicated",
    featDesc: "No heavy background apps or confusing jargon<br/>Music tuning, game footsteps, and clean voice chat in one calm window",
    f1Title: "Install once, works standalone", f1Desc: "Runs completely standalone with zero extra EQ software required. Automatically remembers each device profile and restores stock sound cleanly anytime.",
    perfOther: "Typical Gaming Audio Suite",
    f2Title: "Sound tuned to your ears", f2Desc: "Match 5,000+ headphone models in one click or run a quick listening test with no audio jargon required.",
    eqPreNormal: "Music", eqPreGame: "Footsteps", guiActive: "Active",
    eqFreq: "Freq", eqGain: "Gain", eqMode: "Preset",
    f3Title: "Instant control in fullscreen games", f3Desc: "Mute your mic or switch sound modes without alt-tabbing. Gentle audio chimes confirm every press, fully safe with major anti-cheat systems.",
    f4Title: "AI noise removal for pure voice", f4Desc: "Filters keyboard clicks, fan hum, and room echo in real time with ultra-light in-game mode and automatic device reconnect.",
    micPanelTitle: "Live Mic Processing", stateOn: "Running", stateOff: "Off",
    tagAiDenoise: "AI Denoise", tagKeyGate: "Keyboard Filter", tagDereverb: "Room De-Reverb", tagVoiceFx: "Voice Polish & FX",
    flyKicker: "QUICK FLYOUT", flyTitle: "A better Windows sound menu",
    flyDesc: "Click the tray icon once for an instant, silky popup covering every daily audio switch with 0% GPU usage",
    flyL1: "All headphones & speakers upfront, switch in one click with synced EQ",
    flyL2: "Color adapts to Normal / Game mode with quick preset switching",
    flyL3: "One-click hardware mic mute with soft rising and falling droplet chimes",
    flyL4: "Smooth system volume slider with 1% mouse-wheel precision and spring bounce",
    gameKicker: "AUTO GAME EQ", gameTitle: "Footsteps in-game, music off-game",
    gameDesc: "Check your games once. Klara switches to your game EQ the moment you launch and reverts cleanly when you exit.",
    gameL1: "Built-in 12 popular FPS checklist, no hunting through folders",
    gameL2: "Per-game dedicated EQ binding (Apex & Overwatch auto-bind dedicated presets)",
    gameL3: "Quiet background detection with zero FPS drop, anti-cheat friendly",
    vbKicker: "MICROPHONE SETUP", vbTitle: "3-Minute AI Microphone Setup",
    vbDesc: "Headphone EQ works out of the box<br/>To route AI noise removal into Discord or games, install the free virtual cable in 3 steps",
    vbS1Title: "Download & Install VB-Audio Virtual Cable", vbS1Desc: "Download and extract the free Windows ZIP from the official site, right-click <code>VBCABLE_Setup_x64.exe</code> → Run as administrator → Install Driver, then restart your PC once.", vbLink: "Download VB-Audio Virtual Cable (Free) →",
    vbS2Title: "Connect Your Mic in Klara", vbS2Desc: "As marked on the left: (1) Select your physical mic under Input; (2) Select <code>CABLE Input (VB-Audio Virtual Cable)</code> under Virtual, then click Start Mic and Calibrate.",
    vbS3Title: "Pick CABLE Output in Discord / Games", vbS3Desc: "In Discord, Apex Legends, VALORANT, or OBS audio settings, set Input Device (Microphone) to <code>CABLE Output (VB-Audio Virtual Cable)</code>. Done!",
    faqKicker: "SECURITY & FAQ", faqTitle: "Questions & Open Source",
    q1Title: "Why does Windows show 'Windows protected your PC'?", q1Desc: "Klara is a free indie open-source project without a commercial code-signing certificate yet. Click 'More info' → 'Run anyway' on first launch.",
    q2Title: "How can I verify the release binary is clean?", q2Desc: "Every official release is built directly from this public repo via GitHub Actions CI with SHA256SUMS.txt attached. You can also compile from source anytime.",
    q3Title: "Will it drop FPS or trigger anti-cheat?", q3Desc: "No. Minimizing or hiding to tray releases all graphics memory (0% GPU). Klara never injects into games or installs keyboard hooks.",
    q4Title: "Does uninstalling leave anything behind?", q4Desc: "No. Original endpoint audio settings are backed up automatically before installation. Built-in Uninstall restores 100% stock Windows audio cleanly.",
    techTitle: "Technical Specifications & Architecture",
    tech1K: "Audio Engine", tech1V: "Native C++20 · Standalone 64-bit double-precision cascaded biquad Windows APO (KlaraEngine.dll), 6 ms click-free hot-reload, zero Equalizer APO dependency, full registry backup & restore.",
    tech2K: "AI Mic Pipeline", tech2V: "DeepFilterNet3 48 kHz neural denoise (auto-switches to ultra-light RNNoise in-game), sub-band transient keyboard filter, 300 ms multi-band de-reverb, soft-knee Anti-Scream Mic, and 600 ms WASAPI USB/Bluetooth hot-plug auto-reconnect.",
    tech3K: "Graphics & Footprint", tech3V: "Pure CPU Direct2D / DirectWrite 100 Hz tray flyout (0% GPU); main window releases all DX11 VRAM when hidden or minimized (~12 MB idle RAM).",
    tech4K: "Anti-Cheat & Hotkeys", tech4V: "Native RegisterHotKey (zero keyboard hooks, Shift/Ctrl-tolerant single-key binding) and passive SetWinEventHook foreground detection — zero kernel drivers, zero DLL injection, never calls OpenProcess on games.",
    tech5K: "Sound Match & CI", tech5V: "Multi-node jsDelivr CDN mirror for 5,000+ AutoEq curves, 6-band staircase pure-tone test & loudness-matched 5-round Music A/B blind tuner; reproducible GitHub Actions CI builds with SHA256SUMS.txt.",
    supTitle: "Free & Open Source<br/>Buy the Panda a Bamboo",
    supDesc: "No ads · No subscriptions · No telemetry<br/>If Klara improved your audio, star it on GitHub or support ongoing development",
    supAfdian: "Support on Afdian", supKofi: "Support on Ko-fi", supGh: "Star on GitHub"
  },
  "ja": {
    pageTitle: "Klara — 軽くて静かな Windows 音質調整＆AI ノイズ除去ツール",
    brandName: "Klara",
    navFeatures: "特徴", navFlyout: "トレイ小窓", navGuide: "マイク設定", navFaq: "FAQ・仕様", navSupport: "応援する",
    heroBadge: "軽量・無料 · 待機時 GPU 0% · オープンソース",
    heroTitle: "澄みわたる声<br/>研ぎ澄まされた音",
    heroSub: "重たいドライバもログイン強制も不要<br/>軽くて静かな Windows 調音と AI ノイズ除去をすぐ手元に",
    heroDownload: "無料ダウンロード (Win64)", heroSource: "GitHub でソースを見る",
    heroMeta: "Windows 10/11 (64bit) · インストーラー＆ポータブル版 · ワンクリック復元",
    themeLight: "セラミック白", themeDark: "チャコール暗色",
    mGpu: "待機時 GPU 負荷", mRam: "待機時メモリ", mAutoEq: "対応ヘッドホン数", mFlyout: "滑らかトレイ小窓", mLangs: "ネイティブ言語",
    featKicker: "ESSENTIALS", featTitle: 'いい音は<span class="t-gap"></span>もっとシンプルでいい',
    featDesc: "難しい専門用語も重たい常駐もなし<br/>音楽の心地よさ、ゲームの足音、クリアな通話をこれひとつで",
    f1Title: '単体動作<span class="t-gap"></span>入れるだけで完結', f1Desc: "外部ソフト不要で単体動作。ヘッドホンやスピーカーごとの設定を自動記憶し、いつでも元に戻せます。",
    perfOther: "従来の大手オーディオソフト",
    f2Title: "あなたの耳に合うスマート調音", f2Desc: "5,000 機種以上のヘッドホンに即対応。簡単な聴感テストだけで専門知識なしに好みの音へ自動調整。",
    eqPreNormal: "音楽", eqPreGame: "足音重視", guiActive: "有効",
    eqFreq: "周波数", eqGain: "ゲイン", eqMode: "プリセット",
    f3Title: "フルスクリーンでもひと押し操作", f3Desc: "ゲーム画面のままマイクミュートや音質切替が可能。優しい水滴音で状態が分かりアンチチートも安心。",
    f4Title: "AI ノイズ除去で声だけクリア", f4Desc: "キーボード音・ファン音・部屋の反響をリアルタイム除去。ゲーム中は自動省電力化し機器の抜き差しも自動復帰。",
    micPanelTitle: "リアルタイムマイク処理", stateOn: "稼働中", stateOff: "オフ",
    tagAiDenoise: "AI ノイズ除去", tagKeyGate: "キーボード遮断", tagDereverb: "部屋の残響除去", tagVoiceFx: "ボイス補正・変声",
    flyKicker: "QUICK FLYOUT", flyTitle: 'トレイをひと押し<span class="t-gap"></span>音を自在に',
    flyDesc: "ワンクリックで滑らかに開き、普段の音量・機器・マイク操作がすぐ終わります",
    flyL1: "ヘッドホンやスピーカーを一覧表示、クリックひとつで専用 EQ ごと切替",
    flyL2: "通常／ゲームモードで自動配色、プリセットもその場で変更",
    flyL3: "ワンクリックでマイクミュート、優しい高／低音チャイム付き",
    flyL4: "ホイールで 1% ずつ細かく動かせる、心地よい音量バー",
    gameKicker: "AUTO GAME EQ", gameTitle: 'ゲーム中は足音<span class="t-gap"></span>終了後は音楽へ',
    gameDesc: "EQ の切替忘れをゼロに。ゲーム起動を検知して自動でゲーム EQ へ切替、終了と同時に普段の音楽 EQ へ戻ります。",
    gameL1: "人気 FPS 12 タイトルのワンクリックリスト内蔵、ファイル探し不要",
    gameL2: "タイトルごとに専用 EQ を個別割当（Apex / Overwatch は自動設定）",
    gameL3: "静かなバックグラウンド検知で FPS 低下ゼロ、アンチチート安全",
    vbKicker: "MICROPHONE SETUP", vbTitle: "3 分でできる AI マイク設定",
    vbDesc: "左側のヘッドホン調音はそのまま使えます<br/>AI ノイズ除去を Discord やゲームで使うには、無料の仮想ケーブルを導入します",
    vbS1Title: "VB-Audio Virtual Cable をインストール", vbS1Desc: "公式サイトから無料 ZIP を展開し、<code>VBCABLE_Setup_x64.exe</code> を右クリック → 管理者として実行 → Install Driver を押し、PC を 1 回再起動します。", vbLink: "VB-Audio 公式サイトへ（無料）→",
    vbS2Title: "Klara 右側で実マイクと仮想ケーブルを接続", vbS2Desc: "左図の通り：①「入力」に物理マイク、②「仮想出力」に <code>CABLE Input (VB-Audio Virtual Cable)</code> を選び、「マイク開始」と「2ステップ調整」を実行します。",
    vbS3Title: "Discord やゲーム側で CABLE Output を選択", vbS3Desc: "Discord / Apex / VALORANT / OBS の音声入力設定を <code>CABLE Output (VB-Audio Virtual Cable)</code> に変更すれば完了です！",
    faqKicker: "SECURITY & FAQ", faqTitle: "よくある質問とオープンソース",
    q1Title: "初回起動時に「Windows によって PC が保護されました」と出る理由は？", q1Desc: "個人開発の無料オープンソースソフトのため商用コード署名証明書を未取得だからです。「詳細情報」→「実行」で安全に起動できます。",
    q2Title: "配布バイナリの安全性はどう確認できますか？", q2Desc: "すべての公式リリースは公開リポジトリから GitHub Actions CI で自動ビルドされ、SHA256SUMS.txt を添付しています。手元でビルドすることも可能です。",
    q3Title: "ゲーム中の FPS 低下やアンチチート誤検知はありますか？", q3Desc: "ありません。トレイ収納時は GPU リソースを完全解放（GPU 0%）。キーボードフックやゲームプロセスへの注入も一切行いません。",
    q4Title: "アンインストール後に設定は残りますか？", q4Desc: "残りません。導入前に元のオーディオ設定を自動バックアップしており、アンインストール時に 100% 元の状態へ復元します。",
    techTitle: "技術仕様・アーキテクチャ",
    tech1K: "オーディオエンジン", tech1V: "ネイティブ C++20 · 独立 64-bit 倍精度双二次 Windows APO（KlaraEngine.dll）、6 ms 無ノイズ熱切替、Equalizer APO 不要、レジストリ完全バックアップ＆復元。",
    tech2K: "AI マイク処理", tech2V: "DeepFilterNet3 48 kHz（ゲーム中は超軽量 RNNoise へ自動切替）、サブバンド瞬間キーボード抑制、300 ms マルチバンド残響除去、防爆ノイキャン、WASAPI USB/Bluetooth 600 ms 自動再接続。",
    tech3K: "描画とリソース", tech3V: "トレイ小窓は純 CPU Direct2D / DirectWrite 100 Hz 描画（GPU 0%）。メイン画面の最小化・格納時は DX11 VRAM を完全解放（待機メモリ ~12 MB）。",
    tech4K: "アンチチート設計", tech4V: "ネイティブ RegisterHotKey（フック不使用・Shift/Ctrl 併用許容）およびパッシブ SetWinEventHook 監視。カーネルドライバ・DLL 注入・OpenProcess 一切なし。",
    tech5K: "自動調整・ビルド", tech5V: "マルチノード jsDelivr CDN による 5,000+ AutoEq 取得、6 バンド階段法純音測定＋等ラウドネス音楽 A/B 比較。GitHub Actions 公開ビルド＆SHA256SUMS.txt 付属。",
    supTitle: "永久無料・オープンソース<br/>パンダに竹を 1 本応援しませんか",
    supDesc: "広告なし · 課金なし · テレメトリなし<br/>Klara が気に入ったら、GitHub の Star や Ko-fi での応援が励みになります",
    supAfdian: "Afdian で応援", supKofi: "Ko-fi で応援する", supGh: "GitHub で Star"
  },
  "ko": {
    pageTitle: "Klara — 가볍고 조용한 Windows 사운드 튜닝 & AI 노이즈 제거",
    brandName: "Klara",
    navFeatures: "핵심 기능", navFlyout: "트레이 팝업", navGuide: "마이크 설정", navFaq: "FAQ · 사양", navSupport: "후원하기",
    heroBadge: "초경량 무료 · 대기 GPU 0% · 오픈소스",
    heroTitle: "소리는 맑고 선명하게<br/>튜닝은 간결하게",
    heroSub: "무거운 드라이버와 강제 로그인에서 벗어나세요<br/>가볍고 조용한 Windows 사운드 튜닝과 AI 노이즈 제거를 바로 시작",
    heroDownload: "무료 다운로드 (Win64)", heroSource: "GitHub 소스 보기",
    heroMeta: "Windows 10/11 (64비트) · 설치판 및 포터블 ZIP · 원클릭 완벽 복원",
    themeLight: "세라믹 라이트", themeDark: "차콜 다크",
    mGpu: "대기 시 GPU", mRam: "대기 메모리", mAutoEq: "지원 헤드폰 모델", mFlyout: "부드러운 트레이 창", mLangs: "기본 지원 언어",
    featKicker: "ESSENTIALS", featTitle: "좋은 소리는 원래 쉬워야 합니다",
    featDesc: "무거운 백그라운드도 어려운 전문 용어도 없습니다<br/>음악 감상과 게임 발소리, 선명한 음성 채팅을 가벼운 창 하나에 담았습니다",
    f1Title: "설치 한 번으로 단독 실행", f1Desc: "외부 EQ 프로그램 없이 단독으로 작동합니다. 헤드폰과 스피커별 설정을 기억하고 원할 때 순정 상태로 깔끔히 복원합니다.",
    perfOther: "기존 대형 오디오 스위트",
    f2Title: "내 귀에 맞춘 스마트 튜닝", f2Desc: "5,000종 이상의 헤드폰 원클릭 매칭과 간편 청감 테스트로 전문 지식 없이도 편안한 소리를 완성합니다.",
    eqPreNormal: "음악 감상", eqPreGame: "게임 발소리", guiActive: "활성화됨",
    eqFreq: "주파수", eqGain: "게인", eqMode: "프리셋",
    f3Title: "전체 화면 게임에서도 원터치 제어", f3Desc: "바탕화면으로 나가지 않고 마이크 음소거와 사운드 모드를 바로 전환합니다. 은은한 물방울 알림음과 안티치트 안전 지원.",
    f4Title: "AI 노이즈 제거로 선명한 목소리", f4Desc: "키보드와 팬 소음, 방 울림을 실시간 제거하고 게임 중에는 초경량 모드로 전환합니다. 보이스 보정과 자동 재연결 지원.",
    micPanelTitle: "실시간 마이크 처리", stateOn: "작동 중", stateOff: "꺼짐",
    tagAiDenoise: "AI 노이즈 제거", tagKeyGate: "키보드 필터", tagDereverb: "방 울림 제거", tagVoiceFx: "보이스 보정 · 변조",
    flyKicker: "QUICK FLYOUT", flyTitle: "트레이 한 번 클릭으로 사운드 제어",
    flyDesc: "아이콘을 한 번 클릭하면 부드럽게 열려 자주 쓰는 오디오 조작을 바로 끝냅니다",
    flyL1: "헤드폰과 스피커 목록 상시 펼침, 클릭 한 번으로 전용 EQ 전환",
    flyL2: "일상/게임 모드에 따라 자동 색상 변경 및 빠른 프리셋 전환",
    flyL3: "원클릭 마이크 음소거 (부드러운 고/저음 물방울 알림음)",
    flyL4: "마우스 휠 1% 단위 미세 조절과 탄력 있는 시스템 볼륨 바",
    gameKicker: "AUTO GAME EQ", gameTitle: '게임할 땐 발소리<span class="t-gap"></span>끝나면 음악',
    gameDesc: "EQ 전환을 깜빡할 일이 없습니다. 게임 실행을 감지해 전용 EQ로 자동 전환하고 종료 시 일상 음악 EQ로 복귀합니다.",
    gameL1: "인기 FPS 12종 원클릭 체크리스트 내장 (폴더 뒤질 필요 없음)",
    gameL2: "게임 카드별 전용 EQ 개별 지정 (Apex / 오버워치 전용 프리셋 자동 매칭)",
    gameL3: "조용한 백그라운드 감지, 프레임 드랍 제로 및 안티치트 안전",
    vbKicker: "MICROPHONE SETUP", vbTitle: "3분 완성 AI 노이즈 제거 마이크 설정",
    vbDesc: "좌측 헤드폰 튜닝은 바로 작동합니다<br/>AI 노이즈 제거를 Discord나 게임에 연결하려면 무료 가상 케이블을 3단계로 설치하세요",
    vbS1Title: "VB-Audio Virtual Cable 다운로드 및 설치", vbS1Desc: "공식 사이트에서 무료 ZIP을 내려받아 압축 해제 후 <code>VBCABLE_Setup_x64.exe</code>를 우클릭 → 관리자 권한으로 실행 → Install Driver를 누르고 PC를 한 번 재부팅합니다.", vbLink: "VB-Audio 공식 사이트에서 무료 다운로드 →",
    vbS2Title: "Klara 우측에서 물리 마이크와 가상 케이블 연결", vbS2Desc: "왼쪽 그림처럼 ① '입력'에 실제 마이크, ② '가상 출력'에 <code>CABLE Input (VB-Audio Virtual Cable)</code>을 선택한 뒤 '시작'과 '2단계 보정'을 실행하세요.",
    vbS3Title: "Discord 및 게임에서 CABLE Output 선택", vbS3Desc: "Discord, Apex Legends, 발로란트, OBS 오디오 설정에서 입력 마이크를 <code>CABLE Output (VB-Audio Virtual Cable)</code>으로 지정하면 완료!",
    faqKicker: "SECURITY & FAQ", faqTitle: "자주 묻는 질문과 오픈소스",
    q1Title: "처음 실행할 때 'Windows의 PC 보호' 창이 뜨는 이유는?", q1Desc: "개인 무료 오픈소스 프로젝트라 상용 코드 서명 인증서가 아직 없기 때문입니다. '추가 정보' → '실행'을 클릭해 정상 실행할 수 있습니다.",
    q2Title: "배포 파일이 안전한지 어떻게 확인하나요?", q2Desc: "모든 공식 릴리스는 공개 저장소에서 GitHub Actions CI로 투명하게 자동 빌드되며 SHA256SUMS.txt를 제공합니다. 직접 소스에서 빌드할 수도 있습니다.",
    q3Title: "게임 중 프레임 드랍이나 안티치트 충돌이 있나요?", q3Desc: "없습니다. 트레이로 숨기면 그래픽 메모리를 즉시 해제해 GPU 0%를 유지하며, 게임 프로세스 주입이나 키보드 훅을 전혀 사용하지 않습니다.",
    q4Title: "제거하면 시스템 오디오 설정이 남나요?", q4Desc: "남지 않습니다. 설치 전 기존 오디오 설정을 자동 백업하며 제거 시 100% 순정 상태로 복원합니다.",
    techTitle: "기술 사양 및 아키텍처",
    tech1K: "오디오 엔진", tech1V: "네이티브 C++20 · 독립 64비트 배정밀도 바이쿼드 Windows APO(KlaraEngine.dll), 6 ms 무잡음 핫 리로드, Equalizer APO 불필요, 레지스트리 백업 및 복원.",
    tech2K: "AI 마이크 파이프라인", tech2V: "DeepFilterNet3 48 kHz(게임 중 초경량 RNNoise 자동 전환), 서브밴드 키보드 과도음 억제, 300 ms 멀티밴드 울림 제거, 고음 차단 노이즈 마이크, WASAPI USB/블루투스 600 ms 자동 재연결.",
    tech3K: "그래픽 및 자원", tech3V: "트레이 팝업은 순수 CPU Direct2D / DirectWrite 100 Hz 렌더링(GPU 0%); 메인 창 숨김·최소화 시 DX11 VRAM 자동 해제(대기 메모리 ~12 MB).",
    tech4K: "안티치트 및 단축키", tech4V: "네이티브 RegisterHotKey(키보드 훅 없음 · Shift/Ctrl 허용) 및 패시브 SetWinEventHook 감지 — 커널 드라이버·DLL 주입·OpenProcess 없음.",
    tech5K: "맞춤 튜닝 및 빌드", tech5V: "멀티노드 jsDelivr CDN 5,000+ AutoEq 조회, 6밴드 계단식 순음 검사 + 등라우도 5라운드 음악 A/B 블라인드 튜닝; GitHub Actions 공개 빌드 & SHA256SUMS.txt.",
    supTitle: "영구 무료 오픈소스<br/>판다에게 대나무 한 그루 후원하기",
    supDesc: "광고 · 구독 · 텔레메트리 없음<br/>Klara가 도움이 되셨다면 GitHub Star 또는 Ko-fi 후원으로 개발을 응원해 주세요",
    supAfdian: "Afdian 후원", supKofi: "Ko-fi 후원하기", supGh: "GitHub Star"
  }
};

function detectLang() {
  const qsLang = new URLSearchParams(window.location.search).get("lang");
  if (qsLang && I18N[qsLang]) return qsLang;
  const saved = localStorage.getItem("klara_site_lang");
  if (saved && I18N[saved]) return saved;
  const nav = (navigator.language || "en").toLowerCase();
  if (nav.startsWith("zh-tw") || nav.startsWith("zh-hk") || nav.startsWith("zh-mo") || nav.startsWith("zh-hant")) return "zh-Hant";
  if (nav.startsWith("zh")) return "zh-Hans";
  if (nav.startsWith("ja")) return "ja";
  if (nav.startsWith("ko")) return "ko";
  return "en";
}

let currentLang = "en";
let currentTheme = "light";

function updateLocalizedImages(lang, theme) {
  const dir = `assets/${lang}`;
  const isDark = theme === "dark";
  const setSrc = (id, file) => {
    const el = document.getElementById(id);
    if (el) el.src = `${dir}/${file}`;
  };
  setSrc("heroImgLight", "hero-light.webp");
  setSrc("heroImgDark", "hero-dark.webp");
  setSrc("imgFlyout", isDark ? "feature-flyout-dark.webp" : "feature-flyout.webp");
  setSrc("imgAutoGame", isDark ? "feature-autogame-dark.webp" : "feature-autogame.webp");
  setSrc("imgVbCable", isDark ? "guide-vbcable-dark.webp" : "guide-vbcable.webp");
}

function syncGameWaveChannel() {
  const section = document.querySelector(".game-stage-section");
  const wave = document.querySelector(".game-wave-svg");
  if (!section || !wave) return;
  const secRect = section.getBoundingClientRect();
  if (secRect.height <= 0) return;

  const isPortrait = window.innerWidth <= 960;
  const clipLeft = document.querySelector("#clipWaveLeft rect");
  const clipRight = document.querySelector("#clipWaveRight rect");
  const pulseBlue = document.getElementById("gamePulseBlue");
  const pulseOrange = document.getElementById("gamePulseOrange");
  const gradStops = document.querySelectorAll("#gameWaveGrad stop");

  if (isPortrait) {
    // Portrait Tablet/Mobile: center the wave behind the scaled centered modal so Blue enters left & Orange emerges right seamlessly
    const media = section.querySelector(".game-media");
    if (media) {
      const mRect = media.getBoundingClientRect();
      const midY = (mRect.top + mRect.bottom) * 0.5 - secRect.top;
      wave.style.top = `${Math.round(midY)}px`;
    }
    if (clipLeft) clipLeft.setAttribute("width", "720");
    if (clipRight) { clipRight.setAttribute("x", "720"); clipRight.setAttribute("width", "720"); }
    if (pulseBlue) pulseBlue.setAttribute("x2", "740");
    if (pulseOrange) pulseOrange.setAttribute("x1", "700");
    if (gradStops.length >= 5) {
      gradStops[1].setAttribute("offset", "45%");
      gradStops[2].setAttribute("offset", "55%");
    }
  } else {
    // Desktop: center wave inside the corridor between right-column .sec-desc and .clean-list (handoff hidden behind left-column modal)
    const desc = section.querySelector(".sec-desc");
    const list = section.querySelector(".clean-list");
    if (desc && list) {
      const descRect = desc.getBoundingClientRect();
      const listRect = list.getBoundingClientRect();
      if (listRect.top > descRect.bottom) {
        const midY = (descRect.bottom + listRect.top) * 0.5 - secRect.top;
        wave.style.top = `${Math.round(midY)}px`;
      }
    }
    if (clipLeft) clipLeft.setAttribute("width", "500");
    if (clipRight) { clipRight.setAttribute("x", "460"); clipRight.setAttribute("width", "980"); }
    if (pulseBlue) pulseBlue.setAttribute("x2", "520");
    if (pulseOrange) pulseOrange.setAttribute("x1", "460");
    if (gradStops.length >= 5) {
      gradStops[1].setAttribute("offset", "28%");
      gradStops[2].setAttribute("offset", "40%");
    }
  }
}

// Calm, organic randomized pulse scheduler: Blue glides IN on left, simultaneously driving Orange OUT on right, then rests peacefully
function startGameWavePulse() {
  const pIn = document.querySelector(".wave-pulse-in");
  const pOut = document.querySelector(".wave-pulse-out");
  if (!pIn || !pOut || typeof pIn.animate !== "function") return;
  if (window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches) return;

  let timerId = null;
  const scheduleNext = (delayMs) => {
    clearTimeout(timerId);
    timerId = setTimeout(runOnce, delayMs);
  };

  const runOnce = () => {
    if (document.hidden) {
      scheduleNext(1800);
      return;
    }
    const isPortrait = window.innerWidth <= 960;
    // 1) Blue pulse enters calmly from left edge into the Auto Game EQ modal
    pIn.animate(
      isPortrait
        ? [
            { strokeDashoffset: 175, opacity: 0 },
            { strokeDashoffset: 80,  opacity: 0.96, offset: 0.14 },
            { strokeDashoffset: -470, opacity: 0.95, offset: 0.84 },
            { strokeDashoffset: -540, opacity: 0 }
          ]
        : [
            { strokeDashoffset: 175, opacity: 0 },
            { strokeDashoffset: 90,  opacity: 0.96, offset: 0.14 },
            { strokeDashoffset: -330, opacity: 0.95, offset: 0.84 },
            { strokeDashoffset: -410, opacity: 0 }
          ],
      { duration: 1500, easing: "linear", fill: "forwards" }
    );

    // 2) Synchronized orange pulse surges out of the modal right edge as blue enters
    const outAnim = pOut.animate(
      isPortrait
        ? [
            { strokeDashoffset: -450, opacity: 0 },
            { strokeDashoffset: -520, opacity: 1, offset: 0.12 },
            { strokeDashoffset: -960, opacity: 0.92, offset: 0.86 },
            { strokeDashoffset: -1080, opacity: 0 }
          ]
        : [
            { strokeDashoffset: -290, opacity: 0 },
            { strokeDashoffset: -380, opacity: 1, offset: 0.12 },
            { strokeDashoffset: -960, opacity: 0.92, offset: 0.86 },
            { strokeDashoffset: -1080, opacity: 0 }
          ],
      { delay: 240, duration: 1850, easing: "cubic-bezier(0.22, 0.1, 0.25, 1)", fill: "forwards" }
    );

    // 3) Rest calmly for a random 2.4s - 4.8s interval before the next wave
    outAnim.onfinish = () => {
      const restMs = 2400 + Math.round(Math.random() * 2400);
      scheduleNext(restMs);
    };
  };

  scheduleNext(650);
}

function applyLang(lang) {
  const safe = I18N[lang] ? lang : "en";
  currentLang = safe;
  const dict = I18N[safe];
  document.documentElement.lang = safe;
  document.title = dict.pageTitle;
  document.querySelectorAll("[data-i18n]").forEach((el) => {
    const key = el.getAttribute("data-i18n");
    if (dict[key]) el.innerHTML = dict[key];
  });

  const curLbl = document.getElementById("langCurrentLabel");
  if (curLbl) curLbl.textContent = LANG_LABELS[safe] || "English";
  document.querySelectorAll(".lang-opt").forEach((btn) => {
    btn.classList.toggle("active", btn.dataset.lang === safe);
  });

  updateLocalizedImages(currentLang, currentTheme);
  localStorage.setItem("klara_site_lang", safe);
  requestAnimationFrame(syncGameWaveChannel);
}

function setPreviewTheme(mode) {
  const toggle = document.getElementById("previewToggle");
  const imgL = document.getElementById("heroImgLight");
  const imgD = document.getElementById("heroImgDark");
  toggle?.classList.toggle("is-dark", mode === "dark");
  document.querySelectorAll(".seg-btn").forEach((b) => {
    b.classList.toggle("active", b.dataset.preview === mode);
  });
  if (imgL && imgD) {
    imgL.classList.toggle("visible", mode === "light");
    imgD.classList.toggle("visible", mode === "dark");
  }
}

function applyTheme(theme) {
  currentTheme = theme === "dark" ? "dark" : "light";
  document.documentElement.setAttribute("data-theme", currentTheme);
  localStorage.setItem("klara_site_theme", currentTheme);
  setPreviewTheme(currentTheme);
  updateLocalizedImages(currentLang, currentTheme);
}

document.addEventListener("DOMContentLoaded", () => {
  applyLang(detectLang());

  const savedTheme = localStorage.getItem("klara_site_theme") ||
    (window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches ? "dark" : "light");
  applyTheme(savedTheme);
  window.addEventListener("resize", syncGameWaveChannel);
  window.addEventListener("load", syncGameWaveChannel);
  document.getElementById("imgAutoGame")?.addEventListener("load", syncGameWaveChannel);
  if (document.fonts && document.fonts.ready) {
    document.fonts.ready.then(syncGameWaveChannel);
  }
  startGameWavePulse();
  initInteractiveDemoGui();

  // Custom Rounded Popover Dropdown behavior
  const dd = document.getElementById("langDropdown");
  const trigger = document.getElementById("langTrigger");
  const closeDd = () => {
    dd?.classList.remove("open");
    trigger?.setAttribute("aria-expanded", "false");
  };
  trigger?.addEventListener("click", (e) => {
    e.stopPropagation();
    const isOpen = dd.classList.toggle("open");
    trigger.setAttribute("aria-expanded", isOpen ? "true" : "false");
  });
  document.querySelectorAll(".lang-opt").forEach((opt) => {
    opt.addEventListener("click", () => {
      applyLang(opt.dataset.lang);
      closeDd();
    });
  });
  document.addEventListener("click", (e) => {
    if (dd && !dd.contains(e.target)) closeDd();
  });
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape") closeDd();
  });

  // Theme & Preview Toggles — bidirectionally synced across the entire site & all screenshots!
  document.getElementById("themeToggle")?.addEventListener("click", () => {
    const next = document.documentElement.getAttribute("data-theme") === "dark" ? "light" : "dark";
    applyTheme(next);
  });
  document.querySelectorAll(".seg-btn").forEach((btn) => {
    btn.addEventListener("click", () => applyTheme(btn.dataset.preview));
  });

  // Scroll-reveal entrance animations
  const reveals = document.querySelectorAll(".reveal");
  if ("IntersectionObserver" in window) {
    const obs = new IntersectionObserver((entries) => {
      entries.forEach((en) => {
        if (en.isIntersecting) {
          en.target.classList.add("in-view");
          obs.unobserve(en.target);
        }
      });
    }, { threshold: 0.08 });
    reveals.forEach((el) => obs.observe(el));
  } else {
    reveals.forEach((el) => el.classList.add("in-view"));
  }

  // Live latest GitHub Release tag badge (download button opens Releases so users can pick Setup.exe or Portable ZIP)
  fetch("https://api.github.com/repos/sukibayashi/klara/releases/latest")
    .then((r) => (r.ok ? r.json() : null))
    .then((data) => {
      if (!data || !data.tag_name) return;
      const verEl = document.getElementById("navVersion");
      if (verEl) verEl.textContent = data.tag_name;
    })
    .catch(() => {});
});

function initInteractiveDemoGui() {
  // Real 48 kHz RBJ biquad EQ visualizer driven directly by Klara_Normal.txt & Klara_Game_Footstep.txt
  // Mapped onto the exact [20Hz, 100Hz, 1kHz, 10kHz, 20kHz] axis ticks (x = 0, 90, 180, 270, 360)
  const eqPath = document.getElementById("demoEqPath");
  const eqFill = document.getElementById("demoEqFill");
  const eqPin = document.getElementById("demoEqPin");
  const eqFreqEl = document.getElementById("demoEqFreq");
  const eqGainEl = document.getElementById("demoEqGain");
  const eqTagEl = document.getElementById("demoEqTag");

  const PRESETS = {
    normal: {
      isGame: false,
      label: "Klara_Normal",
      freqText: "2.85 kHz",
      gainText: "+3.5 dB",
      // Authentic filters from eq_profiles/Klara_Normal.txt
      filters: [
        { type: "LS", fc: 75.0,  gain:  2.0, q: 0.71 },
        { type: "PK", fc: 230.0, gain: -0.3, q: 1.20 },
        { type: "PK", fc: 920.0, gain: -1.4, q: 0.90 },
        { type: "PK", fc: 2850.0, gain:  3.5, q: 0.92 },
        { type: "PK", fc: 5750.0, gain: -1.9, q: 2.00 },
        { type: "HS", fc: 12500.0, gain:  2.6, q: 0.71 }
      ]
    },
    game: {
      isGame: true,
      label: "Klara_Game_Footstep",
      freqText: "4.8 kHz",
      gainText: "+3.8 dB",
      // Authentic filters from eq_profiles/Klara_Game_Footstep.txt
      filters: [
        { type: "LS", fc: 115.0, gain: -5.0, q: 0.71 },
        { type: "PK", fc: 250.0, gain: -1.5, q: 1.15 },
        { type: "PK", fc: 1200.0, gain:  1.2, q: 1.00 },
        { type: "PK", fc: 2600.0, gain:  3.4, q: 1.00 },
        { type: "PK", fc: 4800.0, gain:  3.8, q: 1.30 },
        { type: "PK", fc: 7800.0, gain: -2.2, q: 1.90 }
      ]
    }
  };

  const AXIS_STOPS = [
    [0, 20],
    [90, 100],
    [180, 1000],
    [270, 10000],
    [360, 20000]
  ];

  const xToFreq = (x) => {
    for (let i = 0; i < AXIS_STOPS.length - 1; i++) {
      const [x0, f0] = AXIS_STOPS[i];
      const [x1, f1] = AXIS_STOPS[i + 1];
      if (x <= x1) {
        const t = (x - x0) / (x1 - x0);
        return f0 * Math.pow(f1 / f0, t);
      }
    }
    return 20000;
  };

  const biquadDb = (freq, flt) => {
    const fs = 48000;
    const A = Math.pow(10, flt.gain / 40);
    const w0 = (2 * Math.PI * flt.fc) / fs;
    const cw = Math.cos(w0);
    const sw = Math.sin(w0);
    const alpha = sw / (2 * flt.q);
    let b0, b1, b2, a0, a1, a2;
    if (flt.type === "PK") {
      b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
      a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
    } else if (flt.type === "LS") {
      const s = 2 * Math.sqrt(A) * alpha;
      b0 = A * ((A + 1) - (A - 1) * cw + s);
      b1 = 2 * A * ((A - 1) - (A + 1) * cw);
      b2 = A * ((A + 1) - (A - 1) * cw - s);
      a0 = (A + 1) + (A - 1) * cw + s;
      a1 = -2 * ((A - 1) + (A + 1) * cw);
      a2 = (A + 1) + (A - 1) * cw - s;
    } else {
      const s = 2 * Math.sqrt(A) * alpha;
      b0 = A * ((A + 1) + (A - 1) * cw + s);
      b1 = -2 * A * ((A - 1) + (A + 1) * cw);
      b2 = A * ((A + 1) + (A - 1) * cw - s);
      a0 = (A + 1) - (A - 1) * cw + s;
      a1 = 2 * ((A - 1) - (A + 1) * cw);
      a2 = (A + 1) - (A - 1) * cw - s;
    }
    const w = (2 * Math.PI * freq) / fs;
    const c1 = Math.cos(w), s1 = Math.sin(w);
    const c2 = Math.cos(2 * w), s2 = Math.sin(2 * w);
    const nr = b0 + b1 * c1 + b2 * c2;
    const ni = -(b1 * s1 + b2 * s2);
    const dr = a0 + a1 * c1 + a2 * c2;
    const di = -(a1 * s1 + a2 * s2);
    const mag2 = (nr * nr + ni * ni) / Math.max(1e-12, dr * dr + di * di);
    return 10 * Math.log10(Math.max(1e-12, mag2));
  };

  let curPreset = "normal";

  const renderEq = () => {
    if (!eqPath || !eqFill || !eqPin) return;
    const p = PRESETS[curPreset];
    const pts = [];
    let bestX = 220;
    let bestY = 60;
    let bestDb = -999;

    for (let x = 0; x <= 360; x += 3) {
      const f = xToFreq(x);
      let db = 0;
      for (const flt of p.filters) db += biquadDb(f, flt);
      // Map ±6.0 dB onto [14..106] around 0 dB centerline y=60 (authentic relative scale, zero flat-top clipping)
      const y = 60 - (db / 6.0) * 46;
      pts.push([x, y]);
      if (x >= 180 && x <= 265 && db > bestDb) {
        bestDb = db;
        bestX = x;
        bestY = y;
      }
    }

    const dLine = pts.map(([x, y], i) => `${i === 0 ? "M" : "L"}${x},${y.toFixed(2)}`).join(" ");
    eqPath.setAttribute("d", dLine);
    eqFill.setAttribute("d", `${dLine} L 360,120 L 0,120 Z`);

    const accentColor = p.isGame ? "var(--orange)" : "var(--accent)";
    eqPath.setAttribute("stroke", accentColor);
    eqFill.setAttribute("fill", p.isGame ? "url(#eqAreaOrange)" : "url(#eqArea)");

    eqPin.style.left = `${(bestX / 360) * 100}%`;
    eqPin.style.top = `${(bestY / 120) * 100}%`;
    eqPin.classList.toggle("is-game", p.isGame);

    if (eqFreqEl) eqFreqEl.textContent = p.freqText;
    if (eqGainEl) eqGainEl.textContent = p.gainText;
    if (eqTagEl) eqTagEl.textContent = p.label;
  };

  document.querySelectorAll(".gui-seg-btn[data-eq-preset]").forEach((btn) => {
    btn.addEventListener("click", () => {
      const k = btn.dataset.eqPreset;
      if (!PRESETS[k]) return;
      curPreset = k;
      document.querySelectorAll(".gui-seg-btn[data-eq-preset]").forEach((b) => b.classList.toggle("active", b === btn));
      renderEq();
    });
  });

  renderEq();
}
