#include "autoeq_db.h"
#include "app_config.h"
#include "updater.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace klara {

namespace fs = std::filesystem;

namespace {

std::string toLowerAscii(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

int sourcePriority(const std::string& relPath) {
    std::string low = toLowerAscii(relPath);
    if (low.find("oratory1990/") == 0) return 100;
    if (low.find("crinacle/") == 0) return 90;
    if (low.find("rtings/") == 0) return 80;
    if (low.find("innerfidelity/") == 0) return 75;
    if (low.find("headphone.com") == 0) return 70;
    return 50;
}

void parseIndexMarkdown(const std::string& md, std::vector<AutoEqEntry>& outEntries) {
    // Each line looks like: - [Headphone Name](./oratory1990/over-ear/Headphone%20Name) by oratory1990
    std::unordered_map<std::string, AutoEqEntry> bestByLowerName;
    std::istringstream iss(md);
    std::string line;
    while (std::getline(iss, line)) {
        size_t lb = line.find('[');
        size_t rb = (lb != std::string::npos) ? line.find("](", lb + 1) : std::string::npos;
        size_t rp = (rb != std::string::npos) ? line.find(')', rb + 2) : std::string::npos;
        if (lb == std::string::npos || rb == std::string::npos || rp == std::string::npos) continue;

        std::string name = line.substr(lb + 1, rb - lb - 1);
        std::string url = line.substr(rb + 2, rp - rb - 2);
        if (name.empty() || url.size() < 4) continue;
        if (url.rfind("./", 0) == 0) url = url.substr(2);
        if (url.find("http") == 0 || url.find('#') == 0) continue;

        std::string src;
        size_t sl = url.find('/');
        if (sl != std::string::npos) {
            src = url.substr(0, sl);
            // Decode URL-encoded spaces (e.g. "Super%20Review" -> "Super Review") for clean display
            size_t pos = 0;
            while ((pos = src.find("%20", pos)) != std::string::npos) {
                src.replace(pos, 3, " ");
                pos += 1;
            }
        }

        int prio = sourcePriority(url);
        std::string key = toLowerAscii(name);
        auto it = bestByLowerName.find(key);
        if (it == bestByLowerName.end() || prio > it->second.priority) {
            AutoEqEntry e;
            e.displayName = std::move(name);
            e.source = std::move(src);
            e.relPath = std::move(url);
            e.priority = prio;
            bestByLowerName[key] = std::move(e);
        }
    }

    outEntries.clear();
    outEntries.reserve(bestByLowerName.size());
    for (auto& kv : bestByLowerName) {
        outEntries.push_back(std::move(kv.second));
    }
    std::sort(outEntries.begin(), outEntries.end(), [](const AutoEqEntry& a, const AutoEqEntry& b) {
        return toLowerAscii(a.displayName) < toLowerAscii(b.displayName);
    });
}

bool parseEqTextIntoProfile(const std::string& text, const std::wstring& fileName, EqProfile& out) {
    // Write to memory-safe temp or parse line by line using EqProfile format
    out = EqProfile{};
    out.fileName = fileName;
    out.preampDb = 0.0f;

    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        line = line.substr(first);
        if (line[0] == '#') continue;

        if (line.rfind("Preamp:", 0) == 0) {
            float v = 0.0f;
            if (std::sscanf(line.c_str() + 7, "%f", &v) == 1) {
                out.preampDb = std::clamp(std::round(v * 10.0f) / 10.0f, -15.0f, 15.0f);
            }
            continue;
        }
        if (line.rfind("Filter", 0) == 0) {
            size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            std::istringstream fs(line.substr(colon + 1));
            std::string tok;
            EqBand b;
            bool hasFc = false;
            while (fs >> tok) {
                if (tok == "ON") b.enabled = true;
                else if (tok == "OFF") b.enabled = false;
                else if (tok == "PK") b.type = EqFilterType::PK;
                else if (tok == "LS" || tok == "LSC") b.type = EqFilterType::LS;
                else if (tok == "HS" || tok == "HSC") b.type = EqFilterType::HS;
                else if (tok == "LP" || tok == "LPQ") b.type = EqFilterType::LP;
                else if (tok == "HP" || tok == "HPQ") b.type = EqFilterType::HP;
                else if (tok == "Fc") { if (fs >> b.freqHz) hasFc = true; }
                else if (tok == "Gain") { fs >> b.gainDb; }
                else if (tok == "Q") { fs >> b.q; }
            }
            if (hasFc) {
                b.freqHz = std::clamp(b.freqHz, 20.0f, 20000.0f);
                b.gainDb = std::clamp(std::round(b.gainDb * 10.0f) / 10.0f, -15.0f, 15.0f);
                b.q = std::clamp(b.q, 0.2f, 10.0f);
                out.bands.push_back(b);
            }
        }
    }
    // Keep at most 10 most impactful bands if an AutoEq file has > 10 so UI fader deck stays clean
    if (out.bands.size() > 10) {
        std::sort(out.bands.begin(), out.bands.end(), [](const EqBand& a, const EqBand& b) {
            return std::fabs(a.gainDb) > std::fabs(b.gainDb);
        });
        out.bands.resize(10);
    }
    std::sort(out.bands.begin(), out.bands.end(), [](const EqBand& a, const EqBand& b) {
        return a.freqHz < b.freqHz;
    });
    return !out.bands.empty();
}

} // namespace

std::vector<AutoEqEntry> AutoEqDb::getBuiltinFallbackEntries() {
    // Popular gaming & HiFi headsets (offline instant fallback when GitHub/CDN is unavailable)
    return {
        {"HyperX Cloud II", "Builtin", "",
         "Preamp: -4.2 dB\nFilter 1: ON LS Fc 105 Hz Gain 2.5 dB Q 0.71\nFilter 2: ON PK Fc 220 Hz Gain -2.0 dB Q 1.20\n"
         "Filter 3: ON PK Fc 1100 Hz Gain 1.2 dB Q 1.41\nFilter 4: ON PK Fc 3600 Hz Gain 3.8 dB Q 1.50\n"
         "Filter 5: ON PK Fc 6500 Hz Gain -3.5 dB Q 2.20\nFilter 6: ON HS Fc 10000 Hz Gain 1.5 dB Q 0.71\n", 95},
        {"Logitech G Pro X", "Builtin", "",
         "Preamp: -4.8 dB\nFilter 1: ON LS Fc 90 Hz Gain 3.2 dB Q 0.71\nFilter 2: ON PK Fc 240 Hz Gain -3.0 dB Q 1.10\n"
         "Filter 3: ON PK Fc 1200 Hz Gain 1.0 dB Q 1.41\nFilter 4: ON PK Fc 3200 Hz Gain 4.2 dB Q 1.41\n"
         "Filter 5: ON PK Fc 5800 Hz Gain -2.2 dB Q 2.00\nFilter 6: ON HS Fc 11000 Hz Gain 2.0 dB Q 0.71\n", 95},
        {"Razer BlackShark V2", "Builtin", "",
         "Preamp: -4.5 dB\nFilter 1: ON LS Fc 100 Hz Gain -2.5 dB Q 0.71\nFilter 2: ON PK Fc 260 Hz Gain -2.8 dB Q 1.20\n"
         "Filter 3: ON PK Fc 1500 Hz Gain 2.2 dB Q 1.41\nFilter 4: ON PK Fc 3500 Hz Gain 4.0 dB Q 1.41\n"
         "Filter 5: ON PK Fc 7200 Hz Gain -1.8 dB Q 2.00\nFilter 6: ON HS Fc 12000 Hz Gain 2.5 dB Q 0.71\n", 95},
        {"SteelSeries Arctis Nova Pro", "Builtin", "",
         "Preamp: -3.6 dB\nFilter 1: ON LS Fc 105 Hz Gain 1.8 dB Q 0.71\nFilter 2: ON PK Fc 280 Hz Gain -1.5 dB Q 1.30\n"
         "Filter 3: ON PK Fc 1800 Hz Gain 2.0 dB Q 1.41\nFilter 4: ON PK Fc 3800 Hz Gain 2.8 dB Q 1.41\n"
         "Filter 5: ON PK Fc 6500 Hz Gain -2.5 dB Q 2.10\nFilter 6: ON HS Fc 11000 Hz Gain 1.5 dB Q 0.71\n", 95},
        {"Sennheiser HD 600", "Builtin", "",
         "Preamp: -5.4 dB\nFilter 1: ON LS Fc 105 Hz Gain 5.2 dB Q 0.71\nFilter 2: ON PK Fc 240 Hz Gain -1.4 dB Q 1.20\n"
         "Filter 3: ON PK Fc 1400 Hz Gain -1.2 dB Q 1.41\nFilter 4: ON PK Fc 3300 Hz Gain -1.8 dB Q 1.60\n"
         "Filter 5: ON PK Fc 5500 Hz Gain 1.5 dB Q 1.80\nFilter 6: ON HS Fc 10000 Hz Gain 1.8 dB Q 0.71\n", 95},
        {"Sennheiser IE 200", "Builtin", "",
         "Preamp: -3.2 dB\nFilter 1: ON LS Fc 95 Hz Gain 2.2 dB Q 0.71\nFilter 2: ON PK Fc 250 Hz Gain -1.2 dB Q 1.30\n"
         "Filter 3: ON PK Fc 1600 Hz Gain 1.5 dB Q 1.41\nFilter 4: ON PK Fc 4000 Hz Gain 2.5 dB Q 1.50\n"
         "Filter 5: ON PK Fc 7500 Hz Gain -2.4 dB Q 2.20\nFilter 6: ON HS Fc 12000 Hz Gain 1.2 dB Q 0.71\n", 95},
        {"Sony WH-1000XM5", "Builtin", "",
         "Preamp: -4.2 dB\nFilter 1: ON LS Fc 110 Hz Gain -4.5 dB Q 0.71\nFilter 2: ON PK Fc 250 Hz Gain -3.2 dB Q 1.10\n"
         "Filter 3: ON PK Fc 1400 Hz Gain 1.8 dB Q 1.41\nFilter 4: ON PK Fc 3100 Hz Gain 3.6 dB Q 1.41\n"
         "Filter 5: ON PK Fc 6200 Hz Gain 2.2 dB Q 1.80\nFilter 6: ON HS Fc 11000 Hz Gain 1.8 dB Q 0.71\n", 95},
        {"Apple AirPods Pro 2", "Builtin", "",
         "Preamp: -2.6 dB\nFilter 1: ON LS Fc 90 Hz Gain -1.0 dB Q 0.71\nFilter 2: ON PK Fc 240 Hz Gain -1.2 dB Q 1.30\n"
         "Filter 3: ON PK Fc 1800 Hz Gain 1.4 dB Q 1.41\nFilter 4: ON PK Fc 3400 Hz Gain 1.8 dB Q 1.50\n"
         "Filter 5: ON PK Fc 6800 Hz Gain -1.5 dB Q 2.00\nFilter 6: ON HS Fc 11500 Hz Gain 1.6 dB Q 0.71\n", 95},
        {"Beyerdynamic DT 990 Pro", "Builtin", "",
         "Preamp: -4.4 dB\nFilter 1: ON LS Fc 105 Hz Gain 4.0 dB Q 0.71\nFilter 2: ON PK Fc 210 Hz Gain -2.5 dB Q 1.20\n"
         "Filter 3: ON PK Fc 1800 Hz Gain 1.5 dB Q 1.41\nFilter 4: ON PK Fc 4200 Hz Gain 1.8 dB Q 1.50\n"
         "Filter 5: ON PK Fc 8200 Hz Gain -6.5 dB Q 2.50\nFilter 6: ON HS Fc 12000 Hz Gain -2.0 dB Q 0.71\n", 95},
        {"Moondrop Aria / Chu II", "Builtin", "",
         "Preamp: -2.4 dB\nFilter 1: ON LS Fc 95 Hz Gain 1.0 dB Q 0.71\nFilter 2: ON PK Fc 260 Hz Gain -1.0 dB Q 1.30\n"
         "Filter 3: ON PK Fc 1500 Hz Gain 0.8 dB Q 1.41\nFilter 4: ON PK Fc 3200 Hz Gain 1.6 dB Q 1.41\n"
         "Filter 5: ON PK Fc 6500 Hz Gain -1.8 dB Q 2.00\nFilter 6: ON HS Fc 12000 Hz Gain 1.5 dB Q 0.71\n", 95}
    };
}

bool AutoEqDb::loadOrFetchIndex(std::vector<AutoEqEntry>& outEntries, bool forceOnlineRefresh) {
    fs::path cachePath = fs::path(ConfigStore::getConfigFilePath()).parent_path() / L"autoeq_index.md";
    std::string md;

    if (!forceOnlineRefresh) {
        std::ifstream in(cachePath, std::ios::binary);
        if (in.is_open()) {
            std::ostringstream ss;
            ss << in.rdbuf();
            md = ss.str();
        }
    }

    if (md.size() < 2000) {
        // China-friendly multi-CDN failover (Fastly -> Gcore -> jsDelivr main -> GitHub raw) + upstream fallback
        const wchar_t* urls[6] = {
            L"https://fastly.jsdelivr.net/gh/sukibayashi/AutoEq@master/results/INDEX.md",
            L"https://gcore.jsdelivr.net/gh/sukibayashi/AutoEq@master/results/INDEX.md",
            L"https://cdn.jsdelivr.net/gh/sukibayashi/AutoEq@master/results/INDEX.md",
            L"https://fastly.jsdelivr.net/gh/jaakkopasanen/AutoEq@master/results/INDEX.md",
            L"https://raw.githubusercontent.com/sukibayashi/AutoEq/master/results/INDEX.md",
            L"https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/INDEX.md"
        };
        for (const wchar_t* u : urls) {
            if (AppUpdater::httpGetToString(u, md, 4800) && md.size() > 2000) {
                std::ofstream out(cachePath, std::ios::binary | std::ios::trunc);
                if (out.is_open()) out.write(md.data(), static_cast<std::streamsize>(md.size()));
                break;
            }
        }
    }

    if (md.size() >= 2000) {
        parseIndexMarkdown(md, outEntries);
        if (!outEntries.empty()) return true;
    }

    outEntries = getBuiltinFallbackEntries();
    return false;
}

std::wstring AutoEqDb::getDefaultPlaybackDeviceName() {
    std::wstring name;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool didInit = SUCCEEDED(hrInit);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))) && enumerator) {
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev) {
            IPropertyStore* props = nullptr;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
                PROPVARIANT var;
                PropVariantInit(&var);
                if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &var)) && var.vt == VT_LPWSTR && var.pwszVal) {
                    name = var.pwszVal;
                }
                PropVariantClear(&var);
                props->Release();
            }
            dev->Release();
        }
        enumerator->Release();
    }
    if (didInit) CoUninitialize();
    return name;
}

int AutoEqDb::detectMatchingHeadphone(const std::wstring& deviceFriendlyName, const std::vector<AutoEqEntry>& entries) {
    if (deviceFriendlyName.empty() || entries.empty()) return -1;
    std::string raw = toLowerAscii(ConfigStore::wideToUtf8(deviceFriendlyName));

    // Analog/DAC sound cards cannot identify plugged-in 3.5mm headphones!
    const char* dacKeywords[] = {"focusrite", "realtek", "sound blaster", "scarlett", "motu", "audient", "steinberg",
                                 "vb-audio", "cable input", "voicemeeter", "nvidia high definition", "amd high definition"};
    for (const char* dk : dacKeywords) {
        if (raw.find(dk) != std::string::npos) return -1;
    }

    // Extract alphanumeric tokens (length >= 2) ignoring generic Windows audio words
    auto tokenize = [](const std::string& s) {
        std::vector<std::string> toks;
        std::string cur;
        auto flush = [&]() {
            if (cur.size() >= 2 &&
                cur != "usb" && cur != "audio" && cur != "headset" && cur != "headphones" &&
                cur != "speakers" && cur != "stereo" && cur != "wireless" && cur != "bluetooth" &&
                cur != "game" && cur != "chat" && cur != "hands" && cur != "free" && cur != "device") {
                toks.push_back(cur);
            }
            cur.clear();
        };
        for (unsigned char c : s) {
            if (std::isalnum(c)) cur.push_back(static_cast<char>(std::tolower(c)));
            else flush();
        }
        flush();
        return toks;
    };

    auto devToks = tokenize(raw);
    if (devToks.empty()) return -1;

    int bestIdx = -1;
    int bestScore = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        auto entToks = tokenize(entries[i].displayName);
        if (entToks.empty()) continue;
        int hits = 0;
        for (const auto& dt : devToks) {
            for (const auto& et : entToks) {
                if (dt == et) { ++hits; break; }
            }
        }
        if (hits >= 2 || (hits == 1 && entToks.size() == 1 && devToks[0].size() >= 4)) {
            int score = hits * 100 - static_cast<int>(entToks.size()) * 8 + entries[i].priority / 10;
            if (score > bestScore) {
                bestScore = score;
                bestIdx = static_cast<int>(i);
            }
        }
    }
    return bestIdx;
}

bool AutoEqDb::fetchProfile(const AutoEqEntry& entry, EqProfile& outNormalEq, std::string& outErr) {
    std::wstring stem = makeSafeFileStem(entry.displayName);
    std::wstring fname = stem + L"_normal.txt";

    if (!entry.offlineEqText.empty()) {
        if (parseEqTextIntoProfile(entry.offlineEqText, fname, outNormalEq)) return true;
        outErr = "Failed to parse built-in preset.";
        return false;
    }

    std::string eqText;
    std::wstring relW = ConfigStore::utf8ToWide(entry.relPath);
    // AutoEq names every parametric EQ file "<HeadphoneName> ParametricEQ.txt" (URL-encoded as "<lastSeg>%20ParametricEQ.txt")
    std::wstring lastSeg = relW;
    size_t slashPos = relW.rfind(L'/');
    if (slashPos != std::wstring::npos && slashPos + 1 < relW.size()) {
        lastSeg = relW.substr(slashPos + 1);
    }
    std::wstring fileNamed = lastSeg + L"%20ParametricEQ.txt";

    // China-friendly multi-CDN failover (Fastly -> Gcore -> jsDelivr -> GitHub raw) + upstream mirror & bare fallback
    std::wstring urls[8] = {
        L"https://fastly.jsdelivr.net/gh/sukibayashi/AutoEq@master/results/" + relW + L"/" + fileNamed,
        L"https://gcore.jsdelivr.net/gh/sukibayashi/AutoEq@master/results/" + relW + L"/" + fileNamed,
        L"https://cdn.jsdelivr.net/gh/sukibayashi/AutoEq@master/results/" + relW + L"/" + fileNamed,
        L"https://fastly.jsdelivr.net/gh/jaakkopasanen/AutoEq@master/results/" + relW + L"/" + fileNamed,
        L"https://raw.githubusercontent.com/sukibayashi/AutoEq/master/results/" + relW + L"/" + fileNamed,
        L"https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/" + relW + L"/" + fileNamed,
        L"https://fastly.jsdelivr.net/gh/sukibayashi/AutoEq@master/results/" + relW + L"/ParametricEQ.txt",
        L"https://fastly.jsdelivr.net/gh/jaakkopasanen/AutoEq@master/results/" + relW + L"/ParametricEQ.txt"
    };
    for (const auto& u : urls) {
        if (AppUpdater::httpGetToString(u, eqText, 4800) && eqText.find("Filter") != std::string::npos) {
            if (parseEqTextIntoProfile(eqText, fname, outNormalEq)) return true;
        }
    }

    outErr = "Could not download ParametricEQ.txt from AutoEq.";
    return false;
}

EqProfile AutoEqDb::deriveGameEqFromNormal(const EqProfile& normalEq, const std::wstring& gameFileName) {
    // Start from the headphone's neutral normal EQ (keeping up to 8 key calibration bands),
    // then overlay Klara's FPS Footstep & Anti-Harshness Delta and auto-normalize Preamp to Peak = -0.1 dB!
    EqProfile game = normalEq;
    game.fileName = gameFileName;

    if (game.bands.size() > 8) {
        std::sort(game.bands.begin(), game.bands.end(), [](const EqBand& a, const EqBand& b) {
            return std::fabs(a.gainDb) > std::fabs(b.gainDb);
        });
        game.bands.resize(8);
    }

    // Klara_Game_Balanced 6-band FPS Delta (acoustically validated on tactical FPS + teammate comms):
    // 1) Clean low-end masking (-4.0 dB LS @ 105 Hz) while keeping 250-630 Hz teammate voice warmth natural (-1.0 dB @ 250 Hz)
    // 2) Lift teammate speech clarity & mid footsteps (+1.0 dB @ 1200 Hz)
    // 3) Smooth wide plateau for footsteps, abilities & surface texture (+2.6 dB @ 2600 Hz, +2.8 dB @ 4600 Hz)
    // 4) Gentle gunfire fatigue guard at 7600 Hz (-1.8 dB, Q 1.80) without cutting 5.5-6.5 kHz footstep detail
    const EqBand fpsDelta[6] = {
        {true, EqFilterType::LS,  105.0f, -4.0f, 0.71f},
        {true, EqFilterType::PK,  250.0f, -1.0f, 1.10f},
        {true, EqFilterType::PK, 1200.0f, +1.0f, 1.00f},
        {true, EqFilterType::PK, 2600.0f, +2.6f, 0.95f},
        {true, EqFilterType::PK, 4600.0f, +2.8f, 1.25f},
        {true, EqFilterType::PK, 7600.0f, -1.8f, 1.80f}
    };

    for (const auto& d : fpsDelta) {
        // Merge cleanly if an existing band is within 18% of target frequency; otherwise append
        bool merged = false;
        for (auto& b : game.bands) {
            if (b.enabled && std::fabs(b.freqHz - d.freqHz) / d.freqHz < 0.18f && b.type == d.type) {
                b.gainDb = std::clamp(std::round((b.gainDb + d.gainDb) * 10.0f) / 10.0f, -15.0f, 15.0f);
                merged = true;
                break;
            }
        }
        if (!merged && game.bands.size() < 12) {
            game.bands.push_back(d);
        }
    }

    std::sort(game.bands.begin(), game.bands.end(), [](const EqBand& a, const EqBand& b) {
        return a.freqHz < b.freqHz;
    });

    // Auto-calculate Preamp so final composite Peak Gain = -0.1 dB (100% zero digital clipping!)
    game.preampDb = 0.0f;
    float peak = game.peakGainDb();
    if (peak > -0.1f) {
        game.preampDb = std::clamp(std::floor((-peak - 0.1f) * 10.0f) / 10.0f, -15.0f, 15.0f);
    }
    return game;
}

std::wstring AutoEqDb::makeSafeFileStem(const std::string& displayName) {
    std::string safe;
    for (unsigned char c : displayName) {
        if (std::isalnum(c) || c == '-' || c == '_') safe.push_back(static_cast<char>(c));
        else if (c == ' ') {
            if (!safe.empty() && safe.back() != '_') safe.push_back('_');
        }
    }
    while (!safe.empty() && safe.back() == '_') safe.pop_back();
    if (safe.empty()) safe = "Headphone";
    if (safe.size() > 32) safe.resize(32);
    return ConfigStore::utf8ToWide(safe);
}

} // namespace klara
