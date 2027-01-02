#include "app_config.h"
#include "i18n.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>

namespace klara {

namespace fs = std::filesystem;

std::string ConfigStore::wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring ConfigStore::utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::wstring ConfigStore::toLower(const std::wstring& s) {
    std::wstring out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return out;
}

std::wstring ConfigStore::getExeDirectory() {
    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    return fs::path(exePath).parent_path().wstring();
}

std::wstring ConfigStore::getLocalEqProfilesDir() {
    fs::path exeDir(getExeDirectory());
    fs::path localDir = exeDir / L"eq_profiles";
    std::error_code ec;
    if (fs::is_directory(localDir, ec)) {
        return localDir.wstring();
    }
    fs::path parentCandidate = exeDir.parent_path().parent_path() / L"eq_profiles";
    if (fs::is_directory(parentCandidate, ec)) {
        return parentCandidate.wstring();
    }
    fs::create_directories(localDir, ec);
    return localDir.wstring();
}

std::wstring ConfigStore::getLocalVoiceProfilesDir() {
    fs::path exeDir(getExeDirectory());
    fs::path localDir = exeDir / L"voice_profiles";
    std::error_code ec;
    fs::create_directories(localDir, ec);
    return localDir.wstring();
}

std::wstring ConfigStore::getConfigFilePath() {
    wchar_t appData[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        fs::path dir = fs::path(appData) / L"Klara";
        std::error_code ec;
        fs::create_directories(dir, ec);
        fs::path cfgFile = dir / L"settings.ini";
        return cfgFile.wstring();
    }
    return L"settings.ini";
}

bool ConfigStore::load(AppConfig& cfg) {
    std::wstring path = getConfigFilePath();
    std::ifstream in(fs::path(path), std::ios::binary);
    if (!in.is_open()) {
        // Brand-new user install: auto-match Windows OS language (EN/ZH-CN/ZH-TW/JA/KO, fallback English) & trigger onboarding!
        cfg.language = detectSystemDefaultLanguage();
        cfg.onboardingDone = false;
        return false;
    }

    bool hasOnboardingKey = false;
    bool hasLanguageKey = false;

    cfg.gameProcesses.clear();
    cfg.gameEqBindings.clear();
    cfg.eqProfileOrder.clear();
    cfg.voiceProfileOrder.clear();
    cfg.deviceEqBindings.clear();
    cfg.deviceEqNameBindings.clear();
    cfg.hotkeys.fill(HotkeyBinding{});
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);

        try {
            if (key == "language") {
                cfg.language = parseLangCode(val);
                hasLanguageKey = true;
            }
            else if (key == "dark_theme") cfg.darkTheme = (val != "0");
            else if (key == "eapo_dir") cfg.eapoConfigDir = utf8ToWide(val);
            else if (key == "normal_eq") cfg.normalEqFile = utf8ToWide(val);
            else if (key == "game_eq") cfg.gameEqFile = utf8ToWide(val);
            else if (key == "eq_order") {
                std::wstring fn = utf8ToWide(val);
                if (!fn.empty()) cfg.eqProfileOrder.push_back(std::move(fn));
            }
            else if (key == "dev_eq") {
                // Format: <guid_lower>|<normal.txt>|<game.txt>
                size_t p1 = val.find('|');
                size_t p2 = (p1 != std::string::npos) ? val.find('|', p1 + 1) : std::string::npos;
                if (p1 != std::string::npos && p2 != std::string::npos) {
                    std::wstring g = toLower(utf8ToWide(val.substr(0, p1)));
                    std::wstring nEq = utf8ToWide(val.substr(p1 + 1, p2 - p1 - 1));
                    std::wstring gEq = utf8ToWide(val.substr(p2 + 1));
                    if (!g.empty() && !nEq.empty() && !gEq.empty()) {
                        cfg.deviceEqBindings[g] = DeviceEqBinding{nEq, gEq};
                    }
                }
            }
            else if (key == "dev_eq_name") {
                // Format: <friendly_name_lower>|<normal.txt>|<game.txt>
                size_t p1 = val.find('|');
                size_t p2 = (p1 != std::string::npos) ? val.find('|', p1 + 1) : std::string::npos;
                if (p1 != std::string::npos && p2 != std::string::npos) {
                    std::wstring nm = toLower(utf8ToWide(val.substr(0, p1)));
                    std::wstring nEq = utf8ToWide(val.substr(p1 + 1, p2 - p1 - 1));
                    std::wstring gEq = utf8ToWide(val.substr(p2 + 1));
                    if (!nm.empty() && !nEq.empty() && !gEq.empty()) {
                        cfg.deviceEqNameBindings[nm] = DeviceEqBinding{nEq, gEq};
                    }
                }
            }
            else if (key == "eq_mode_v2") cfg.eqMode = static_cast<EqSwitchMode>(std::clamp(std::stoi(val), 0, 3));
            else if (key == "game") {
                std::wstring g = toLower(utf8ToWide(val));
                if (!g.empty() && std::find(cfg.gameProcesses.begin(), cfg.gameProcesses.end(), g) == cfg.gameProcesses.end()) {
                    cfg.gameProcesses.push_back(std::move(g));
                }
            }
            else if (key == "game_eq_bind") {
                // Format: <exe_lower>|<eq_profile.txt>
                size_t p1 = val.find('|');
                if (p1 != std::string::npos) {
                    std::wstring exe = toLower(utf8ToWide(val.substr(0, p1)));
                    std::wstring eqf = utf8ToWide(val.substr(p1 + 1));
                    if (!exe.empty() && !eqf.empty()) {
                        cfg.gameEqBindings[exe] = eqf;
                    }
                }
            }
            else if (key == "mic_auto_start") cfg.micAutoStart = (val == "1");
            else if (key == "capture_id") cfg.captureDeviceId = utf8ToWide(val);
            else if (key == "render_id") cfg.renderDeviceId = utf8ToWide(val);
            else if (key == "monitor_enabled") cfg.monitorEnabled = (val == "1");
            else if (key == "monitor_id") cfg.monitorDeviceId = utf8ToWide(val);
            else if (key == "input_ch_mode") cfg.inputChannelMode = static_cast<InputChannelMode>(std::clamp(std::stoi(val), 0, 2));
            else if (key == "ai_denoise_enabled") cfg.aiDenoiseEnabled = (val == "1");
            else if (key == "ai_engine") cfg.aiEngine = static_cast<AiDenoiseEngine>(std::clamp(std::stoi(val), 0, 2));
            else if (key == "game_lightweight_mic") cfg.gameLightweightMic = (val != "0");
            else if (key == "ai_denoise_strength") cfg.aiDenoiseStrength = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "vad_gate_thresh") cfg.vadGateThreshold = std::clamp(std::stof(val), 0.0f, 0.95f);
            else if (key == "dereverb_amount") cfg.dereverbAmount = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "input_gain_db") cfg.inputGainDb = std::clamp(std::stof(val), -12.0f, 24.0f);
            else if (key == "voice_fx_enabled") cfg.voiceFxEnabled = (val == "1");
            else if (key == "voice_preset_idx") cfg.voicePresetIdx = std::clamp(std::stoi(val), 0, 5);
            else if (key == "active_voice") cfg.activeVoiceProfile = utf8ToWide(val);
            else if (key == "voice_order") {
                std::wstring fn = utf8ToWide(val);
                if (!fn.empty()) cfg.voiceProfileOrder.push_back(std::move(fn));
            }
            else if (key == "color_x") cfg.colorX = std::clamp(std::stof(val), -1.0f, 1.0f);
            else if (key == "color_y") cfg.colorY = std::clamp(std::stof(val), -1.0f, 1.0f);
            else if (key == "warmth_amount") cfg.warmthAmount = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "deesser_amount") cfg.deEsserAmount = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "comp_amount") cfg.compAmount = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "custom_color_x") cfg.customColorX = std::clamp(std::stof(val), -1.0f, 1.0f);
            else if (key == "custom_color_y") cfg.customColorY = std::clamp(std::stof(val), -1.0f, 1.0f);
            else if (key == "custom_warmth") cfg.customWarmth = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "custom_deesser") cfg.customDeEsser = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "custom_comp") cfg.customComp = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "fun_voice_mode") {
                int m = std::stoi(val);
                cfg.funVoiceMode = (m >= 0 && m <= 6) ? static_cast<FunVoiceMode>(m) : FunVoiceMode::Off;
            }
            else if (key == "fun_voice_amount") cfg.funVoiceAmount = std::clamp(std::stof(val), 0.1f, 1.0f);
            else if (key == "fun_amt_2") cfg.funVoiceAmounts[2] = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "fun_amt_3") cfg.funVoiceAmounts[3] = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "fun_amt_4") cfg.funVoiceAmounts[4] = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "fun_amt_5") cfg.funVoiceAmounts[5] = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "fun_amt_6") cfg.funVoiceAmounts[6] = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "scream_thresh_db") cfg.screamThreshDb = std::clamp(std::stof(val), -32.0f, -4.0f);
            else if (key == "start_minimized") cfg.startMinimized = (val == "1");
            else if (key == "show_q_factor") cfg.showQFactor = (val != "0");
            else if (key == "onboarding_done") { cfg.onboardingDone = (val == "1"); hasOnboardingKey = true; }
            else if (key == "hk_sound_cue") cfg.hotkeySoundCue = (val != "0");
            else if (key.rfind("hk_", 0) == 0 && key.size() == 4 && key[3] >= '0' && key[3] <= '4') {
                size_t idx = static_cast<size_t>(key[3] - '0');
                size_t comma = val.find(',');
                if (comma != std::string::npos) {
                    uint32_t mods = static_cast<uint32_t>(std::stoul(val.substr(0, comma)));
                    uint32_t vk = static_cast<uint32_t>(std::stoul(val.substr(comma + 1)));
                    cfg.hotkeys[idx] = HotkeyBinding{mods & 0x0Fu, vk & 0xFFu};
                }
            }
        } catch (...) {
        }
    }
    if (!hasOnboardingKey) cfg.onboardingDone = true;

    // Seamless migration from legacy preset names to official Klara_Normal / Klara_Game_Balanced
    std::error_code ec;
    fs::path eqDir(getLocalEqProfilesDir());
    auto migrateEqName = [&](std::wstring& name) {
        std::wstring low = toLower(name);
        if ((low == L"apo_yuandao_normal.txt" || low == L"klara_normal.txt" || low == L"klara_normal3.txt") &&
            fs::exists(eqDir / L"Klara_Normal.txt", ec)) {
            name = L"Klara_Normal.txt";
        } else if (low == L"klara_normal2.txt" && fs::exists(eqDir / L"Klara_Normal_Beat.txt", ec)) {
            name = L"Klara_Normal_Beat.txt";
        } else if ((low == L"apo_yuandao_e9.txt" || low == L"klara_game.txt") &&
                   !fs::exists(eqDir / name, ec) && fs::exists(eqDir / L"Klara_Game_Balanced.txt", ec)) {
            name = L"Klara_Game_Balanced.txt";
        }
    };
    migrateEqName(cfg.normalEqFile);
    migrateEqName(cfg.gameEqFile);
    for (auto& kv : cfg.deviceEqBindings) {
        migrateEqName(kv.second.normalEq);
        migrateEqName(kv.second.gameEq);
    }
    for (auto& kv : cfg.deviceEqNameBindings) {
        migrateEqName(kv.second.normalEq);
        migrateEqName(kv.second.gameEq);
    }
    if (!hasLanguageKey) {
        cfg.language = detectSystemDefaultLanguage();
    }
    for (auto& kv : cfg.gameEqBindings) {
        migrateEqName(kv.second);
    }
    return true;
}

bool ConfigStore::save(const AppConfig& cfg) {
    std::wstring path = getConfigFilePath();
    std::ofstream out(fs::path(path), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    out << "# Klara Configuration v1.5 (UTF-8)\n";
    out << "language=" << langCode(cfg.language) << "\n";
    out << "dark_theme=" << (cfg.darkTheme ? "1" : "0") << "\n";
    out << "eapo_dir=" << wideToUtf8(cfg.eapoConfigDir) << "\n";
    out << "normal_eq=" << wideToUtf8(cfg.normalEqFile) << "\n";
    out << "game_eq=" << wideToUtf8(cfg.gameEqFile) << "\n";
    for (const auto& fn : cfg.eqProfileOrder) {
        out << "eq_order=" << wideToUtf8(fn) << "\n";
    }
    for (const auto& kv : cfg.deviceEqBindings) {
        out << "dev_eq=" << wideToUtf8(kv.first) << "|" << wideToUtf8(kv.second.normalEq)
            << "|" << wideToUtf8(kv.second.gameEq) << "\n";
    }
    for (const auto& kv : cfg.deviceEqNameBindings) {
        out << "dev_eq_name=" << wideToUtf8(kv.first) << "|" << wideToUtf8(kv.second.normalEq)
            << "|" << wideToUtf8(kv.second.gameEq) << "\n";
    }
    out << "eq_mode_v2=" << static_cast<int>(cfg.eqMode) << "\n";
    for (const auto& g : cfg.gameProcesses) {
        out << "game=" << wideToUtf8(g) << "\n";
    }
    for (const auto& kv : cfg.gameEqBindings) {
        if (!kv.first.empty() && !kv.second.empty()) {
            out << "game_eq_bind=" << wideToUtf8(kv.first) << "|" << wideToUtf8(kv.second) << "\n";
        }
    }
    out << "mic_auto_start=" << (cfg.micAutoStart ? "1" : "0") << "\n";
    out << "capture_id=" << wideToUtf8(cfg.captureDeviceId) << "\n";
    out << "render_id=" << wideToUtf8(cfg.renderDeviceId) << "\n";
    out << "monitor_enabled=" << (cfg.monitorEnabled ? "1" : "0") << "\n";
    out << "monitor_id=" << wideToUtf8(cfg.monitorDeviceId) << "\n";
    out << "input_ch_mode=" << static_cast<int>(cfg.inputChannelMode) << "\n";
    out << "ai_denoise_enabled=" << (cfg.aiDenoiseEnabled ? "1" : "0") << "\n";
    out << "ai_engine=" << static_cast<int>(cfg.aiEngine) << "\n";
    out << "game_lightweight_mic=" << (cfg.gameLightweightMic ? "1" : "0") << "\n";
    out << "ai_denoise_strength=" << cfg.aiDenoiseStrength << "\n";
    out << "vad_gate_thresh=" << cfg.vadGateThreshold << "\n";
    out << "dereverb_amount=" << cfg.dereverbAmount << "\n";
    out << "input_gain_db=" << cfg.inputGainDb << "\n";
    out << "voice_fx_enabled=" << (cfg.voiceFxEnabled ? "1" : "0") << "\n";
    out << "voice_preset_idx=" << cfg.voicePresetIdx << "\n";
    out << "active_voice=" << wideToUtf8(cfg.activeVoiceProfile) << "\n";
    for (const auto& fn : cfg.voiceProfileOrder) {
        out << "voice_order=" << wideToUtf8(fn) << "\n";
    }
    out << "color_x=" << cfg.colorX << "\n";
    out << "color_y=" << cfg.colorY << "\n";
    out << "warmth_amount=" << cfg.warmthAmount << "\n";
    out << "deesser_amount=" << cfg.deEsserAmount << "\n";
    out << "comp_amount=" << cfg.compAmount << "\n";
    out << "custom_color_x=" << cfg.customColorX << "\n";
    out << "custom_color_y=" << cfg.customColorY << "\n";
    out << "custom_warmth=" << cfg.customWarmth << "\n";
    out << "custom_deesser=" << cfg.customDeEsser << "\n";
    out << "custom_comp=" << cfg.customComp << "\n";
    out << "fun_voice_mode=" << static_cast<int>(cfg.funVoiceMode) << "\n";
    out << "fun_voice_amount=" << cfg.funVoiceAmount << "\n";
    for (int i = 2; i <= 6; ++i) {
        out << "fun_amt_" << i << "=" << cfg.funVoiceAmounts[static_cast<size_t>(i)] << "\n";
    }
    out << "scream_thresh_db=" << cfg.screamThreshDb << "\n";
    out << "start_minimized=" << (cfg.startMinimized ? "1" : "0") << "\n";
    out << "show_q_factor=" << (cfg.showQFactor ? "1" : "0") << "\n";
    out << "onboarding_done=" << (cfg.onboardingDone ? "1" : "0") << "\n";
    out << "hk_sound_cue=" << (cfg.hotkeySoundCue ? "1" : "0") << "\n";
    for (size_t i = 0; i < cfg.hotkeys.size(); ++i) {
        if (cfg.hotkeys[i].vk != 0) {
            out << "hk_" << i << "=" << cfg.hotkeys[i].mods << "," << cfg.hotkeys[i].vk << "\n";
        }
    }
    return out.good();
}

bool ConfigStore::exportBundle(const AppConfig& cfg, const std::wstring& eqDir, const std::wstring& outFilePath) {
    save(cfg);
    std::ifstream cfgIn(fs::path(getConfigFilePath()), std::ios::binary);
    if (!cfgIn.is_open()) return false;

    std::ofstream out(fs::path(outFilePath), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    out << "# KLARA_BUNDLE_V1\n";
    out << "[KLARA_SETTINGS]\n";
    out << cfgIn.rdbuf() << "\n";

    std::error_code ec;
    if (fs::is_directory(fs::path(eqDir), ec)) {
        for (const auto& entry : fs::directory_iterator(fs::path(eqDir), ec)) {
            if (!entry.is_regular_file(ec)) continue;
            if (toLower(entry.path().extension().wstring()) != L".txt") continue;
            std::ifstream eqIn(entry.path(), std::ios::binary);
            if (!eqIn.is_open()) continue;
            out << "[EQ_PROFILE:" << wideToUtf8(entry.path().filename().wstring()) << "]\n";
            out << eqIn.rdbuf() << "\n";
        }
    }
    fs::path voiceDir(getLocalVoiceProfilesDir());
    if (fs::is_directory(voiceDir, ec)) {
        for (const auto& entry : fs::directory_iterator(voiceDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            if (toLower(entry.path().extension().wstring()) != L".txt") continue;
            std::ifstream vIn(entry.path(), std::ios::binary);
            if (!vIn.is_open()) continue;
            out << "[VOICE_PROFILE:" << wideToUtf8(entry.path().filename().wstring()) << "]\n";
            out << vIn.rdbuf() << "\n";
        }
    }
    return out.good();
}

bool ConfigStore::importBundle(AppConfig& cfg, const std::wstring& eqDir, const std::wstring& inFilePath) {
    std::ifstream in(fs::path(inFilePath), std::ios::binary);
    if (!in.is_open()) return false;

    std::string line;
    std::string section;
    std::string settingsBuf;
    std::vector<std::pair<std::string, std::string>> eqFiles;
    std::vector<std::pair<std::string, std::string>> voiceFiles;

    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "[KLARA_SETTINGS]") {
            section = "SETTINGS";
            continue;
        }
        if (line.rfind("[EQ_PROFILE:", 0) == 0 && line.back() == ']') {
            std::string fname = line.substr(12, line.size() - 13);
            if (!fname.empty() && fname.find("..") == std::string::npos &&
                fname.find('/') == std::string::npos && fname.find('\\') == std::string::npos) {
                eqFiles.emplace_back(fname, "");
                section = "EQ";
            } else {
                section.clear();
            }
            continue;
        }
        if (line.rfind("[VOICE_PROFILE:", 0) == 0 && line.back() == ']') {
            std::string fname = line.substr(15, line.size() - 16);
            if (!fname.empty() && fname.find("..") == std::string::npos &&
                fname.find('/') == std::string::npos && fname.find('\\') == std::string::npos) {
                voiceFiles.emplace_back(fname, "");
                section = "VOICE";
            } else {
                section.clear();
            }
            continue;
        }
        if (section == "SETTINGS") {
            settingsBuf += line + "\n";
        } else if (section == "EQ" && !eqFiles.empty()) {
            eqFiles.back().second += line + "\n";
        } else if (section == "VOICE" && !voiceFiles.empty()) {
            voiceFiles.back().second += line + "\n";
        }
    }

    if (settingsBuf.empty() && eqFiles.empty() && voiceFiles.empty()) return false;

    std::error_code ec;
    fs::create_directories(fs::path(eqDir), ec);
    for (const auto& kv : eqFiles) {
        std::ofstream eqOut(fs::path(eqDir) / utf8ToWide(kv.first), std::ios::binary | std::ios::trunc);
        if (eqOut.is_open()) eqOut.write(kv.second.data(), static_cast<std::streamsize>(kv.second.size()));
    }

    if (!voiceFiles.empty()) {
        fs::path voiceDir(getLocalVoiceProfilesDir());
        fs::create_directories(voiceDir, ec);
        for (const auto& kv : voiceFiles) {
            std::ofstream vOut(voiceDir / utf8ToWide(kv.first), std::ios::binary | std::ios::trunc);
            if (vOut.is_open()) vOut.write(kv.second.data(), static_cast<std::streamsize>(kv.second.size()));
        }
    }

    if (!settingsBuf.empty()) {
        std::ofstream cfgOut(fs::path(getConfigFilePath()), std::ios::binary | std::ios::trunc);
        if (cfgOut.is_open()) cfgOut.write(settingsBuf.data(), static_cast<std::streamsize>(settingsBuf.size()));
        cfgOut.close();
        load(cfg);
    }
    return true;
}

bool ConfigStore::isAutoRunEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, size = 0;
    LONG res = RegQueryValueExW(key, L"Klara", nullptr, &type, nullptr, &size);
    RegCloseKey(key);
    return (res == ERROR_SUCCESS && type == REG_SZ && size > 0);
}

bool ConfigStore::setAutoRunEnabled(bool enable) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    LONG res = ERROR_SUCCESS;
    if (enable) {
        wchar_t exePath[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring cmd = L"\"" + std::wstring(exePath) + L"\" --minimized";
        res = RegSetValueExW(key, L"Klara", 0, REG_SZ,
                             reinterpret_cast<const BYTE*>(cmd.c_str()),
                             static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        res = RegDeleteValueW(key, L"Klara");
        if (res == ERROR_FILE_NOT_FOUND) res = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return (res == ERROR_SUCCESS);
}

} // namespace klara
