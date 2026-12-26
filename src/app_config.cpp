#include "app_config.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>

namespace audiohub {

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

std::wstring ConfigStore::getConfigFilePath() {
    wchar_t appData[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        fs::path dir = fs::path(appData) / L"Klara";
        std::error_code ec;
        fs::create_directories(dir, ec);
        fs::path cfgFile = dir / L"settings.ini";
        // Seamless one-time migration from earlier AudioHubTray config if present
        if (!fs::exists(cfgFile, ec)) {
            fs::path legacy = fs::path(appData) / L"AudioHubTray" / L"settings.ini";
            if (fs::exists(legacy, ec)) {
                fs::copy_file(legacy, cfgFile, fs::copy_options::none, ec);
            }
        }
        return cfgFile.wstring();
    }
    return L"settings.ini";
}

bool ConfigStore::load(AppConfig& cfg) {
    std::wstring path = getConfigFilePath();
    std::ifstream in(fs::path(path), std::ios::binary);
    if (!in.is_open()) {
        // Brand-new user install: trigger first-run spotlight onboarding guide once!
        cfg.onboardingDone = false;
        return false;
    }

    bool hasOnboardingKey = false;

    cfg.gameProcesses.clear();
    cfg.deviceEqBindings.clear();
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);

        try {
            if (key == "language") cfg.language = (val == "en-US" || val == "1") ? AppLang::EnUS : AppLang::ZhCN;
            else if (key == "dark_theme") cfg.darkTheme = (val != "0");
            else if (key == "eapo_dir") cfg.eapoConfigDir = utf8ToWide(val);
            else if (key == "normal_eq") cfg.normalEqFile = utf8ToWide(val);
            else if (key == "game_eq") cfg.gameEqFile = utf8ToWide(val);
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
            else if (key == "eq_mode_v2") cfg.eqMode = static_cast<EqSwitchMode>(std::clamp(std::stoi(val), 0, 3));
            else if (key == "game") {
                std::wstring g = toLower(utf8ToWide(val));
                if (!g.empty() && std::find(cfg.gameProcesses.begin(), cfg.gameProcesses.end(), g) == cfg.gameProcesses.end()) {
                    cfg.gameProcesses.push_back(std::move(g));
                }
            }
            else if (key == "mic_auto_start") cfg.micAutoStart = (val == "1");
            else if (key == "capture_id") cfg.captureDeviceId = utf8ToWide(val);
            else if (key == "render_id") cfg.renderDeviceId = utf8ToWide(val);
            else if (key == "monitor_enabled") cfg.monitorEnabled = (val == "1");
            else if (key == "monitor_id") cfg.monitorDeviceId = utf8ToWide(val);
            else if (key == "input_ch_mode") cfg.inputChannelMode = static_cast<InputChannelMode>(std::clamp(std::stoi(val), 0, 2));
            else if (key == "ai_denoise_enabled") cfg.aiDenoiseEnabled = (val == "1");
            else if (key == "ai_engine") cfg.aiEngine = static_cast<AiDenoiseEngine>(std::clamp(std::stoi(val), 0, 1));
            else if (key == "game_lightweight_mic") cfg.gameLightweightMic = (val != "0");
            else if (key == "ai_denoise_strength") cfg.aiDenoiseStrength = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "vad_gate_thresh") cfg.vadGateThreshold = std::clamp(std::stof(val), 0.0f, 0.95f);
            else if (key == "dereverb_amount") cfg.dereverbAmount = std::clamp(std::stof(val), 0.0f, 1.0f);
            else if (key == "input_gain_db") cfg.inputGainDb = std::clamp(std::stof(val), -12.0f, 24.0f);
            else if (key == "voice_fx_enabled") cfg.voiceFxEnabled = (val == "1");
            else if (key == "voice_preset_idx") cfg.voicePresetIdx = std::clamp(std::stoi(val), 0, 5);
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
            else if (key == "fun_voice_mode") cfg.funVoiceMode = static_cast<FunVoiceMode>(std::clamp(std::stoi(val), 0, 7));
            else if (key == "fun_voice_amount") cfg.funVoiceAmount = std::clamp(std::stof(val), 0.1f, 1.0f);
            else if (key == "start_minimized") cfg.startMinimized = (val == "1");
            else if (key == "show_q_factor") cfg.showQFactor = (val != "0");
            else if (key == "onboarding_done") { cfg.onboardingDone = (val == "1"); hasOnboardingKey = true; }
        } catch (...) {
        }
    }
    if (!hasOnboardingKey) cfg.onboardingDone = true;

    // Seamless migration from legacy personal preset names to official Klara_normal.txt / Klara_game.txt
    std::error_code ec;
    fs::path eqDir(getLocalEqProfilesDir());
    if (toLower(cfg.normalEqFile) == L"apo_yuandao_normal.txt" &&
        !fs::exists(eqDir / cfg.normalEqFile, ec) && fs::exists(eqDir / L"Klara_normal.txt", ec)) {
        cfg.normalEqFile = L"Klara_normal.txt";
    }
    if (toLower(cfg.gameEqFile) == L"apo_yuandao_e9.txt" &&
        !fs::exists(eqDir / cfg.gameEqFile, ec) && fs::exists(eqDir / L"Klara_game.txt", ec)) {
        cfg.gameEqFile = L"Klara_game.txt";
    }
    return true;
}

bool ConfigStore::save(const AppConfig& cfg) {
    std::wstring path = getConfigFilePath();
    std::ofstream out(fs::path(path), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    out << "# Klara Configuration v1.5 (UTF-8)\n";
    out << "language=" << (cfg.language == AppLang::EnUS ? "en-US" : "zh-CN") << "\n";
    out << "dark_theme=" << (cfg.darkTheme ? "1" : "0") << "\n";
    out << "eapo_dir=" << wideToUtf8(cfg.eapoConfigDir) << "\n";
    out << "normal_eq=" << wideToUtf8(cfg.normalEqFile) << "\n";
    out << "game_eq=" << wideToUtf8(cfg.gameEqFile) << "\n";
    for (const auto& kv : cfg.deviceEqBindings) {
        out << "dev_eq=" << wideToUtf8(kv.first) << "|" << wideToUtf8(kv.second.normalEq)
            << "|" << wideToUtf8(kv.second.gameEq) << "\n";
    }
    out << "eq_mode_v2=" << static_cast<int>(cfg.eqMode) << "\n";
    for (const auto& g : cfg.gameProcesses) {
        out << "game=" << wideToUtf8(g) << "\n";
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
    out << "start_minimized=" << (cfg.startMinimized ? "1" : "0") << "\n";
    out << "show_q_factor=" << (cfg.showQFactor ? "1" : "0") << "\n";
    out << "onboarding_done=" << (cfg.onboardingDone ? "1" : "0") << "\n";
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
    return out.good();
}

bool ConfigStore::importBundle(AppConfig& cfg, const std::wstring& eqDir, const std::wstring& inFilePath) {
    std::ifstream in(fs::path(inFilePath), std::ios::binary);
    if (!in.is_open()) return false;

    std::string line;
    std::string section;
    std::string settingsBuf;
    std::vector<std::pair<std::string, std::string>> eqFiles;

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
        if (section == "SETTINGS") {
            settingsBuf += line + "\n";
        } else if (section == "EQ" && !eqFiles.empty()) {
            eqFiles.back().second += line + "\n";
        }
    }

    if (settingsBuf.empty() && eqFiles.empty()) return false;

    std::error_code ec;
    fs::create_directories(fs::path(eqDir), ec);
    for (const auto& kv : eqFiles) {
        std::ofstream eqOut(fs::path(eqDir) / utf8ToWide(kv.first), std::ios::binary | std::ios::trunc);
        if (eqOut.is_open()) eqOut.write(kv.second.data(), static_cast<std::streamsize>(kv.second.size()));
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
    // Remove legacy AudioHubTray autorun entry if it exists
    RegDeleteValueW(key, L"AudioHubTray");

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

} // namespace audiohub
