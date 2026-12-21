#pragma once

#include "app_config.h"

namespace audiohub {

struct UiStrings {
    const wchar_t* windowTitle;

    // Group 1: EQ
    const wchar_t* grpEq;
    const wchar_t* lblNormalEq;
    const wchar_t* lblGameEq;
    const wchar_t* btnRefreshEq;
    const wchar_t* btnOpenEqDir;
    const wchar_t* lblSwitchPolicy;
    const wchar_t* radOff;
    const wchar_t* radAuto;
    const wchar_t* radForceNormal;
    const wchar_t* radForceGame;
    const wchar_t* lblGameList;
    const wchar_t* btnAddRunning;
    const wchar_t* btnAddBrowse;
    const wchar_t* btnRemoveGame;

    // Group 2: Mic DSP
    const wchar_t* grpMic;
    const wchar_t* lblInputMic;
    const wchar_t* lblChannel;
    const wchar_t* chAutoMix;
    const wchar_t* chLeftOnly;
    const wchar_t* chRightOnly;
    const wchar_t* lblVirtualOut;
    const wchar_t* virtualOutNone;
    const wchar_t* btnRefreshAudio;
    const wchar_t* btnSoundCpl;
    const wchar_t* chkMonitor;
    const wchar_t* btnStartMic;
    const wchar_t* btnStopMic;
    const wchar_t* micRouteStopped;
    const wchar_t* micRouteMonitorOnly;
    const wchar_t* micRouteVirtualPrefix;
    const wchar_t* micRouteVirtualMonOff;
    const wchar_t* micRouteVirtualMonOn;
    const wchar_t* vadIdle;
    const wchar_t* vadFormat;

    // AI Denoise + Room De-Reverb
    const wchar_t* chkAiDenoise;
    const wchar_t* lblAiEngine;
    const wchar_t* engineDf3Ready;
    const wchar_t* engineDf3Missing;
    const wchar_t* engineRnnoise;
    const wchar_t* btnCalibWizard;
    const wchar_t* lblAiStrength;
    const wchar_t* lblVadGate;
    const wchar_t* lblInputGain;
    const wchar_t* lblDereverb;
    const wchar_t* lblDereverbTip;

    // 2-Step Guided Calibration Modal
    const wchar_t* calibDlgTitle;
    const wchar_t* calibStep1Title;
    const wchar_t* calibStep1Sub;
    const wchar_t* calibStep1StatusFmt;
    const wchar_t* calibStep2Title;
    const wchar_t* calibStep2Poem;
    const wchar_t* calibStep2StatusFmt;
    const wchar_t* calibStep2NeedMore;
    const wchar_t* calibDoneTitle;
    const wchar_t* calibDoneSub;
    const wchar_t* calibDoneDetailFmt;
    const wchar_t* calibBtnCancel;
    const wchar_t* calibBtnFinishRead;
    const wchar_t* calibBtnDone;

    // Studio Voice Color & FX
    const wchar_t* chkVoiceFx;
    const wchar_t* lblWarmth;
    const wchar_t* lblDeEsser;
    const wchar_t* lblComp;
    const wchar_t* lblPresets;
    const wchar_t* presetFlat;
    const wchar_t* presetRadio;
    const wchar_t* presetSinger;
    const wchar_t* presetComms;
    const wchar_t* presetSoft;
    const wchar_t* padTopLabel;
    const wchar_t* padLeftLabel;
    const wchar_t* padRightLabel;
    const wchar_t* padHint;

    // Fun Voice Effects
    const wchar_t* lblFunVoice;
    const wchar_t* lblFunAmount;
    const wchar_t* funModes[8];
    const wchar_t* menuFunVoiceSub;

    // Footer
    const wchar_t* chkAutoRun;
    const wchar_t* lblLanguage;
    const wchar_t* btnHideTray;

    // Status & Tooltips
    const wchar_t* modeOff;
    const wchar_t* modeNormal;
    const wchar_t* modeGame;
    const wchar_t* statusEqPrefix;
    const wchar_t* statusMicPrefix;
    const wchar_t* statusRunning;
    const wchar_t* statusStopped;
    const wchar_t* statusMonitorOn;
    const wchar_t* statusNotice;
    const wchar_t* tipOffEq;
    const wchar_t* tipNormalEq;
    const wchar_t* tipGameEq;
    const wchar_t* tipMicOn;
    const wchar_t* tipMicOff;

    // Tray Menu
    const wchar_t* menuOpenWindow;
    const wchar_t* menuModeOff;
    const wchar_t* menuModeAuto;
    const wchar_t* menuModeNormal;
    const wchar_t* menuModeGame;
    const wchar_t* menuToggleMic;
    const wchar_t* menuToggleMonitor;
    const wchar_t* menuToggleAi;
    const wchar_t* menuToggleFx;
    const wchar_t* menuSwitchLang;
    const wchar_t* menuExit;

    // Dialogs
    const wchar_t* pickerTitle;
    const wchar_t* pickerPrompt;
    const wchar_t* pickerRefresh;
    const wchar_t* pickerAdd;
    const wchar_t* pickerCancel;
    const wchar_t* browseExeTitle;
    const wchar_t* browseExeFilter;
};

inline const UiStrings& tr(AppLang lang) {
    static const UiStrings kZhCN = {
        L"Klara",

        L" 耳机 EQ 自动切换（本地 eq_profiles 文件夹，模式 A：游戏运行中自动切换）",
        L"一般 EQ:",
        L"游戏 EQ:",
        L"刷新",
        L"目录",
        L"模式:",
        L"关闭 EQ (耳机原声)",
        L"自动检测游戏",
        L"强制一般 EQ",
        L"强制游戏 EQ",
        L"已监控的游戏程序 (.exe，仅枚举进程名，反作弊安全):",
        L"从运行中窗口一键添加...",
        L"手动选择 .exe 文件...",
        L"移除选中的游戏",

        L" 麦克风处理引擎（DeepFilterNet3 专业AI降噪 + 房间去回声 + 专业人声美化）",
        L"输入麦克风:",
        L"声道:",
        L"自动混合 (L+R)",
        L"仅左声道 Ch1 (声卡)",
        L"仅右声道 Ch2",
        L"虚拟输出:",
        L"(无 / 请在声音面板「播放」页启用 CABLE Input)",
        L"刷新",
        L"声音面板",
        L"监听测试 (勾选即试听):",
        L"启动麦克风处理",
        L"停止麦克风处理",
        L"当前模式: 未启动（勾选上方「监听测试」立即试听，或选好虚拟输出后启动）",
        L"当前模式: 仅监听测试中（耳机耳返已开 | 未输出至虚拟声卡）",
        L"当前模式: 虚拟麦克风运行中 -> ",
        L"（游戏/通讯可用 | 耳返已关）",
        L"（游戏/通讯可用 | 耳返已开）",
        L"人声(VAD): --",
        L"人声(VAD): %d%% (%s)",

        L"启用 AI 降噪",
        L"引擎:",
        L"DeepFilterNet3 (强力48kHz)",
        L"DeepFilterNet3 (缺少DLL)",
        L"RNNoise (极简 3MB)",
        L"声音与键盘校准向导...",
        L"AI 降噪:",
        L"键盘过滤:",
        L"增益:",
        L"房间去回声:",
        L"(消除空房间 / 无吸音墙面回响)",

        L"Klara 声音与键盘校准向导",
        L"步骤 1 / 2：请保持安静不要说话，随意敲击键盘（4 秒）",
        L"已自动屏蔽中文输入法与按键提示音 · 纯内存分析，绝不保存任何录音文件",
        L"剩余 %.1f 秒   |   已检测按键: %d 次   |   实时噪音波动: %d%%",
        L"步骤 2 / 2：请用平时连麦的自然语速慢慢朗读下方诗句（不限时）",
        L"「 床前明月光，疑是地上霜，举头望明月，低头思故乡。 」",
        L"已采集有效人声: %.1f 秒   —   念完后请按 Enter 回车或点击「我念完了」",
        L"检测到的人声时间太短（不足 0.2 秒），请确认麦克风未静音并出声念几句再确认！",
        L"校准完成！已为你自动优化全部麦克风参数",
        L"已根据你的键盘噪音、人声响度与房间回响完成专属标定（已启用双阈值防啪嗒门控）",
        L"增益: %+ddB   |   AI降噪: %d%%   |   键盘过滤: %d%%   |   去回声: %d%%",
        L"取消",
        L"我念完了 (Enter)",
        L"完成 (Enter)",

        L"启用专业人声美化（拖动左侧 2D 声色画板，双击画板复位）",
        L"磁性暖声:",
        L"齿音消除:",
        L"人声压缩:",
        L"场景预设:",
        L"原声",
        L"磁性电台",
        L"唱见棚感",
        L"清晰报点",
        L"温柔陪聊",
        L"空间环绕 FX",
        L"浑厚 Lo",
        L"清亮 Hi",
        L"声色: X=%.2f   空间: Y=%.2f",

        L"趣味变声:",
        L"程度:",
        {
            L"关闭 (正常人声)",
            L"战术对讲机 (Radio)",
            L"低沉大叔 (Deep)",
            L"恶魔低音 (Demon)",
            L"轻量女声 (整活)",
            L"搞怪花栗鼠 (Chipmunk)",
            L"赛博机器人 (Robot)",
            L"扩音大喇叭 (Megaphone)"
        },
        L"趣味变声 / 特殊音效",

        L"开机自动启动并隐藏至托盘",
        L"语言/Lang:",
        L"隐藏至右下角托盘",

        L"已关闭 (耳机原声)",
        L"一般模式",
        L"游戏模式",
        L"  当前 EQ: ",
        L"   |   麦克风: ",
        L"运行中",
        L"已停止",
        L" (监听开)",
        L" [提示] ",
        L"原声(无EQ)",
        L"一般EQ",
        L"游戏EQ",
        L"开",
        L"关",

        L"打开 Klara 主窗口",
        L"EQ 模式：关闭 EQ (耳机原声)",
        L"EQ 模式：自动检测游戏 (模式 A)",
        L"EQ 模式：强制一般 EQ",
        L"EQ 模式：强制游戏 EQ",
        L"麦克风处理引擎 (开/关)",
        L"监听测试 / 耳返 (开/关)",
        L"AI 降噪 (DeepFilterNet3 / RNNoise)",
        L"专业人声美化",
        L"切换语言: English",
        L"退出 Klara",

        L"从当前运行中的窗口添加游戏",
        L"请从当前打开的窗口选择游戏程序（自动获取真实 .exe，可双击添加）：",
        L"刷新列表",
        L"添加选中程序",
        L"取消",
        L"选择游戏可执行文件 (.exe)",
        L"可执行文件 (*.exe)\0*.exe\0所有文件 (*.*)\0*.*\0"
    };

    static const UiStrings kEnUS = {
        L"Klara",

        L" Headphone Auto-EQ (Local eq_profiles folder, Mode A: Switch while game runs)",
        L"Normal:",
        L"Gaming:",
        L"Reload",
        L"Folder",
        L"Mode:",
        L"EQ Off (Raw Audio)",
        L"Auto Detect Game",
        L"Force Normal EQ",
        L"Force Game EQ",
        L"Monitored Game Executables (.exe, snapshot-only, anti-cheat safe):",
        L"Add From Running Windows...",
        L"Browse .exe File...",
        L"Remove Selected",

        L" Mic Engine (DeepFilterNet3 Pro AI Denoise + Room De-Reverb + Studio Voice FX)",
        L"Mic Input:",
        L"Channel:",
        L"Auto Mix (L+R)",
        L"Left Only Ch1 (Interface)",
        L"Right Only Ch2",
        L"Virtual Out:",
        L"(None / Enable 'CABLE Input' in Sound CPL Playback tab)",
        L"Reload",
        L"Sound CPL",
        L"Monitor (Instant Test):",
        L"Start Mic Engine",
        L"Stop Mic Engine",
        L"Mic Mode: Stopped (Check 'Monitor' to test now, or pick Virtual Out & Start)",
        L"Mic Mode: Monitor Test Only (Headphone ON | No virtual mic output)",
        L"Mic Mode: Virtual Mic Active -> ",
        L" (Games/Comms Ready | Monitor OFF)",
        L" (Games/Comms Ready | Monitor ON)",
        L"Voice VAD: --",
        L"Voice VAD: %d%% (%s)",

        L"AI Denoise",
        L"Engine:",
        L"DeepFilterNet3 (Pro 48kHz)",
        L"DeepFilterNet3 (DLL Missing)",
        L"RNNoise (Ultra-Light 3MB)",
        L"Voice & Key Wizard...",
        L"AI Level:",
        L"Key Gate:",
        L"Gain:",
        L"Room De-Reverb:",
        L"(Removes empty room wall echo)",

        L"Klara Voice & Keyboard Calibration",
        L"Step 1 / 2: Stay silent and type on your keyboard normally (4s)",
        L"IME & key beeps disabled · RAM-only analysis, zero audio files saved to disk",
        L"%.1fs left   |   Key hits: %d   |   Live noise VAD: %d%%",
        L"Step 2 / 2: Read the sentence aloud at your own comfortable pace (no timer)",
        L"\" The quick brown fox jumps over the lazy dog near the quiet river. \"",
        L"Voice captured: %.1fs   —   Press Enter or click 'I'm Done' when finished",
        L"No voice detected yet (< 0.2s). Please check your mic and read aloud first!",
        L"Calibration Complete! Optimal mic settings applied.",
        L"Tuned for your keyboard, voice loudness & room echo (with Hysteresis anti-click gate)",
        L"Gain: %+ddB   |   AI: %d%%   |   Key Gate: %d%%   |   De-Reverb: %d%%",
        L"Cancel",
        L"I'm Done (Enter)",
        L"Done (Enter)",

        L"Enable Studio Voice FX (Drag 2D Pad, double-click to reset)",
        L"Warmth:",
        L"De-Esser:",
        L"Comp:",
        L"Presets:",
        L"Dry",
        L"Radio",
        L"Vocal",
        L"Comms",
        L"Soft",
        L"Space / FX",
        L"Warm Lo",
        L"Bright Hi",
        L"Tone X=%.2f   Space Y=%.2f",

        L"Voice FX:",
        L"Mix:",
        {
            L"Off (Normal Voice)",
            L"Tactical Radio",
            L"Deep Voice",
            L"Demon Bass",
            L"Light Female (Fun)",
            L"Chipmunk (Funny)",
            L"Cyber Robot",
            L"Megaphone"
        },
        L"Fun Voice Effects",

        L"Run at Windows startup (minimized)",
        L"Language:",
        L"Hide to System Tray",

        L"EQ Off (Raw)",
        L"Normal",
        L"Gaming",
        L"  Active EQ: ",
        L"   |   Mic: ",
        L"Running",
        L"Stopped",
        L" (Monitor ON)",
        L" [Notice] ",
        L"EQ Off",
        L"Normal EQ",
        L"Game EQ",
        L"ON",
        L"OFF",

        L"Open Klara Window",
        L"EQ Mode: Off (Raw Audio)",
        L"EQ Mode: Auto Detect Game (Mode A)",
        L"EQ Mode: Force Normal EQ",
        L"EQ Mode: Force Game EQ",
        L"Mic Engine (On/Off)",
        L"Monitor / Sidetone Test (On/Off)",
        L"AI Denoise (DeepFilterNet3 / RNNoise)",
        L"Studio Voice FX",
        L"Switch Language: 简体中文",
        L"Exit Klara",

        L"Add Game From Running Windows",
        L"Select a running window to add its real .exe (double-click to add):",
        L"Refresh",
        L"Add Selected",
        L"Cancel",
        L"Select Game Executable (.exe)",
        L"Executables (*.exe)\0*.exe\0All Files (*.*)\0*.*\0"
    };

    return (lang == AppLang::EnUS) ? kEnUS : kZhCN;
}

} // namespace audiohub
