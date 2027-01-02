#include "klara_apo_dsp.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>

namespace klara_apo {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string toUpperAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string trimAscii(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool parseFilterTypeToken(const std::string& tok, FilterType& outType) {
    std::string u = toUpperAscii(tok);
    if (u == "PK" || u == "PEQ") { outType = FilterType::PK; return true; }
    if (u == "LS" || u == "LSC" || u == "LOWSHELF") { outType = FilterType::LS; return true; }
    if (u == "HS" || u == "HSC" || u == "HIGHSHELF") { outType = FilterType::HS; return true; }
    if (u == "LP" || u == "LPQ" || u == "LOWPASS") { outType = FilterType::LP; return true; }
    if (u == "HP" || u == "HPQ" || u == "HIGHPASS") { outType = FilterType::HP; return true; }
    if (u == "NO" || u == "NOTCH") { outType = FilterType::NO; return true; }
    if (u == "BP" || u == "BANDPASS") { outType = FilterType::BP; return true; }
    if (u == "AP" || u == "ALLPASS") { outType = FilterType::AP; return true; }
    return false;
}

BiquadCoeffs computeBiquad(const RawFilterDef& f, double fs) {
    BiquadCoeffs c{};
    if (!f.enabled || fs < 8000.0) return c;

    const double fc = std::clamp(f.freqHz, 10.0, fs * 0.485);
    const double q = std::clamp(f.q, 0.1, 30.0);
    const double gainDb = std::clamp(f.gainDb, -30.0, 30.0);

    // Zero-gain peaking/shelf is exact unity
    if ((f.type == FilterType::PK || f.type == FilterType::LS || f.type == FilterType::HS) &&
        std::fabs(gainDb) < 1e-4) {
        return c;
    }

    const double w0 = 2.0 * kPi * fc / fs;
    const double cosw = std::cos(w0);
    const double sinw = std::sin(w0);
    const double alpha = sinw / (2.0 * q);
    const double A = std::pow(10.0, gainDb / 40.0);

    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a0 = 1.0, a1 = 0.0, a2 = 0.0;

    switch (f.type) {
        case FilterType::PK:
            b0 = 1.0 + alpha * A;
            b1 = -2.0 * cosw;
            b2 = 1.0 - alpha * A;
            a0 = 1.0 + alpha / A;
            a1 = -2.0 * cosw;
            a2 = 1.0 - alpha / A;
            break;

        case FilterType::LS: {
            const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
            b0 = A * ((A + 1.0) - (A - 1.0) * cosw + twoSqrtAAlpha);
            b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosw);
            b2 = A * ((A + 1.0) - (A - 1.0) * cosw - twoSqrtAAlpha);
            a0 = (A + 1.0) + (A - 1.0) * cosw + twoSqrtAAlpha;
            a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosw);
            a2 = (A + 1.0) + (A - 1.0) * cosw - twoSqrtAAlpha;
            break;
        }

        case FilterType::HS: {
            const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
            b0 = A * ((A + 1.0) + (A - 1.0) * cosw + twoSqrtAAlpha);
            b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw);
            b2 = A * ((A + 1.0) + (A - 1.0) * cosw - twoSqrtAAlpha);
            a0 = (A + 1.0) - (A - 1.0) * cosw + twoSqrtAAlpha;
            a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosw);
            a2 = (A + 1.0) - (A - 1.0) * cosw - twoSqrtAAlpha;
            break;
        }

        case FilterType::LP:
            b0 = (1.0 - cosw) * 0.5;
            b1 = 1.0 - cosw;
            b2 = (1.0 - cosw) * 0.5;
            a0 = 1.0 + alpha;
            a1 = -2.0 * cosw;
            a2 = 1.0 - alpha;
            break;

        case FilterType::HP:
            b0 = (1.0 + cosw) * 0.5;
            b1 = -(1.0 + cosw);
            b2 = (1.0 + cosw) * 0.5;
            a0 = 1.0 + alpha;
            a1 = -2.0 * cosw;
            a2 = 1.0 - alpha;
            break;

        case FilterType::NO:
            b0 = 1.0;
            b1 = -2.0 * cosw;
            b2 = 1.0;
            a0 = 1.0 + alpha;
            a1 = -2.0 * cosw;
            a2 = 1.0 - alpha;
            break;

        case FilterType::BP:
            b0 = alpha;
            b1 = 0.0;
            b2 = -alpha;
            a0 = 1.0 + alpha;
            a1 = -2.0 * cosw;
            a2 = 1.0 - alpha;
            break;

        case FilterType::AP:
            b0 = 1.0 - alpha;
            b1 = -2.0 * cosw;
            b2 = 1.0 + alpha;
            a0 = 1.0 + alpha;
            a1 = -2.0 * cosw;
            a2 = 1.0 - alpha;
            break;
    }

    if (!std::isfinite(a0) || std::fabs(a0) < 1e-12) return c;
    const double invA0 = 1.0 / a0;
    c.b0 = b0 * invA0;
    c.b1 = b1 * invA0;
    c.b2 = b2 * invA0;
    c.a1 = a1 * invA0;
    c.a2 = a2 * invA0;

    if (!std::isfinite(c.b0) || !std::isfinite(c.b1) || !std::isfinite(c.b2) ||
        !std::isfinite(c.a1) || !std::isfinite(c.a2)) {
        return BiquadCoeffs{};
    }
    return c;
}

inline double flushDenormal(double v) {
    return (std::fabs(v) < 1e-24) ? 0.0 : v;
}

} // namespace

KlaraEqDsp::KlaraEqDsp() {
    resetState();
}

void KlaraEqDsp::configureFormat(double sampleRate, int channels) {
    sampleRate_ = std::clamp(sampleRate, 8000.0, 384000.0);
    channels_ = std::clamp(channels, 1, kMaxChannels);

    BiquadBank bank{};
    computeBank(lastParsed_, sampleRate_, bank);
    currBank_ = bank;
    prevBank_ = bank;
    resetState();

    // Synchronize staging slot as well
    int slot = publishedSlot_.load(std::memory_order_relaxed);
    stagingBanks_[slot] = bank;
    rtSeq_ = publishedSeq_.load(std::memory_order_acquire);

    publishedFilterCount_.store(bank.filterCount, std::memory_order_relaxed);
    publishedPreampDb_.store(bank.preampDb, std::memory_order_relaxed);
    publishedBypass_.store(bank.bypass, std::memory_order_relaxed);
}

void KlaraEqDsp::resetState() {
    std::memset(currState_, 0, sizeof(currState_));
    std::memset(prevState_, 0, sizeof(prevState_));
    xfadeTotal_ = 0;
    xfadePos_ = 0;
}

bool KlaraEqDsp::parseEqText(const std::string& text, ParsedEqConfig& outCfg) {
    outCfg = ParsedEqConfig{};
    std::istringstream ss(text);
    std::string line;
    bool hasAnyActiveDirective = false;

    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        // Strip inline comments
        size_t hashPos = line.find('#');
        if (hashPos != std::string::npos) line = line.substr(0, hashPos);
        line = trimAscii(line);
        if (line.empty()) continue;

        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;

        std::string key = toUpperAscii(trimAscii(line.substr(0, colon)));
        std::string val = trimAscii(line.substr(colon + 1));

        if (key == "BYPASS") {
            std::string uval = toUpperAscii(val);
            if (uval == "ON" || uval == "1" || uval == "TRUE") {
                outCfg.bypass = true;
            }
            continue;
        }

        if (key == "PREAMP") {
            std::istringstream vs(val);
            double db = 0.0;
            if (vs >> db) {
                outCfg.preampDb = std::clamp(db, -30.0, 24.0);
                if (std::fabs(outCfg.preampDb) > 1e-4) hasAnyActiveDirective = true;
            }
            continue;
        }

        if (key.rfind("FILTER", 0) == 0 && outCfg.filterCount < kMaxFilters) {
            std::istringstream vs(val);
            std::string tok;
            RawFilterDef def{};
            bool gotState = false;
            bool gotType = false;
            bool gotFreq = false;
            bool gotQ = false;

            while (vs >> tok) {
                std::string u = toUpperAscii(tok);
                if (!gotState && (u == "ON" || u == "OFF")) {
                    def.enabled = (u == "ON");
                    gotState = true;
                    continue;
                }
                if (!gotType && parseFilterTypeToken(u, def.type)) {
                    gotType = true;
                    continue;
                }
                if (u == "FC") {
                    double hz = 1000.0;
                    if (vs >> hz) {
                        def.freqHz = std::clamp(hz, 10.0, 24000.0);
                        gotFreq = true;
                    }
                    continue;
                }
                if (u == "GAIN") {
                    double db = 0.0;
                    if (vs >> db) {
                        def.gainDb = std::clamp(db, -30.0, 30.0);
                    }
                    continue;
                }
                if (u == "Q") {
                    double q = 1.0;
                    if (vs >> q) {
                        def.q = std::clamp(q, 0.1, 30.0);
                        gotQ = true;
                    }
                    continue;
                }
                if (u == "BW" || u == "OCT") {
                    // Optional bandwidth in octaves -> approximate Q
                    double bw = 1.0;
                    if (vs >> bw && bw > 0.01) {
                        double p2 = std::pow(2.0, bw);
                        def.q = std::clamp(std::sqrt(p2) / (p2 - 1.0), 0.1, 30.0);
                        gotQ = true;
                    }
                    continue;
                }
            }

            if (gotType && gotFreq) {
                if (!gotQ) {
                    def.q = (def.type == FilterType::LS || def.type == FilterType::HS ||
                             def.type == FilterType::LP || def.type == FilterType::HP)
                                ? 0.70710678
                                : 1.0;
                }
                if (def.enabled) {
                    outCfg.filters[outCfg.filterCount++] = def;
                    hasAnyActiveDirective = true;
                }
            }
        }
    }

    if (!hasAnyActiveDirective) {
        outCfg.bypass = true;
    }
    return true;
}

void KlaraEqDsp::computeBank(const ParsedEqConfig& cfg, double sampleRate, BiquadBank& outBank) {
    outBank = BiquadBank{};
    if (cfg.bypass) {
        outBank.bypass = true;
        outBank.preampLin = 1.0;
        outBank.preampDb = 0.0;
        outBank.filterCount = 0;
        return;
    }

    outBank.preampDb = std::clamp(cfg.preampDb, -30.0, 24.0);
    outBank.preampLin = std::pow(10.0, outBank.preampDb / 20.0);

    int count = 0;
    for (int i = 0; i < cfg.filterCount && count < kMaxFilters; ++i) {
        const RawFilterDef& f = cfg.filters[i];
        if (!f.enabled) continue;
        if ((f.type == FilterType::PK || f.type == FilterType::LS || f.type == FilterType::HS) &&
            std::fabs(f.gainDb) < 1e-4) {
            continue;
        }
        outBank.stages[count++] = computeBiquad(f, sampleRate);
    }

    outBank.filterCount = count;
    outBank.bypass = (count == 0 && std::fabs(outBank.preampDb) < 1e-4);
}

bool KlaraEqDsp::loadFromText(const std::string& text) {
    if (text.empty()) return false;
    ParsedEqConfig cfg{};
    parseEqText(text, cfg);
    lastParsed_ = cfg;

    BiquadBank newBank{};
    computeBank(cfg, sampleRate_, newBank);

    // Publish into next slot in triple buffer (lock-free handoff to RT thread)
    int nextSlot = (publishedSlot_.load(std::memory_order_relaxed) + 1) % 3;
    stagingBanks_[nextSlot] = newBank;
    publishedSlot_.store(nextSlot, std::memory_order_release);
    publishedSeq_.fetch_add(1, std::memory_order_release);

    publishedFilterCount_.store(newBank.filterCount, std::memory_order_relaxed);
    publishedPreampDb_.store(newBank.preampDb, std::memory_order_relaxed);
    publishedBypass_.store(newBank.bypass, std::memory_order_relaxed);
    return true;
}

#ifdef _WIN32
bool KlaraEqDsp::loadFromFile(const wchar_t* filePath) {
    if (!filePath || filePath[0] == L'\0') return false;

    // Open with FILE_SHARE_DELETE so atomic MoveFileExW from Klara.exe NEVER suffers ERROR_SHARING_VIOLATION!
    HANDLE hFile = CreateFileW(
        filePath, GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false; // Transient lock or missing file: NEVER silently force bypass=1!
    }

    LARGE_INTEGER sz{};
    std::string buf;
    if (GetFileSizeEx(hFile, &sz) && sz.QuadPart > 0 && sz.QuadPart < 262144) {
        buf.resize(static_cast<size_t>(sz.QuadPart));
        DWORD bytesRead = 0;
        if (!ReadFile(hFile, buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, nullptr) || bytesRead == 0) {
            buf.clear();
        } else {
            buf.resize(bytesRead);
        }
    }
    CloseHandle(hFile);

    // Reject empty or half-written files without corrupting current live DSP bank!
    if (buf.empty() || buf.back() != '\n') {
        return false;
    }
    return loadFromText(buf);
}
#endif

bool KlaraEqDsp::loadFromUtf8File(const std::string& utf8Path) {
    if (utf8Path.empty()) return false;
    std::ifstream in(utf8Path, std::ios::binary);
    if (!in.is_open()) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string buf = ss.str();
    if (buf.empty()) return false;
    return loadFromText(buf);
}

void KlaraEqDsp::processBankFrame(const BiquadBank& bank,
                                  BiquadState (&states)[kMaxChannels][kMaxFilters],
                                  const float* inFrame,
                                  float* outFrame,
                                  int channels) {
    if (bank.bypass) {
        for (int ch = 0; ch < channels; ++ch) {
            outFrame[ch] = inFrame[ch];
        }
        return;
    }

    const double pre = bank.preampLin;
    const int nStages = bank.filterCount;

    for (int ch = 0; ch < channels; ++ch) {
        double x = static_cast<double>(inFrame[ch]) * pre;
        for (int s = 0; s < nStages; ++s) {
            const BiquadCoeffs& c = bank.stages[s];
            BiquadState& st = states[ch][s];
            const double y = c.b0 * x + st.z1;
            st.z1 = flushDenormal(c.b1 * x - c.a1 * y + st.z2);
            st.z2 = flushDenormal(c.b2 * x - c.a2 * y);
            x = y;
        }
        if (!std::isfinite(x)) x = 0.0;
        outFrame[ch] = static_cast<float>(x);
    }
}

void KlaraEqDsp::process(const float* inBuf, float* outBuf, uint32_t frameCount) {
    if (!inBuf || !outBuf || frameCount == 0) return;

    const int chCount = channels_;

    // Check for lock-free EQ update from watcher thread
    uint64_t seq = publishedSeq_.load(std::memory_order_acquire);
    if (seq != rtSeq_) {
        int slot = publishedSlot_.load(std::memory_order_acquire);
        // Move current bank + states into prev for smooth ~6 ms de-click crossfade
        prevBank_ = currBank_;
        std::memcpy(prevState_, currState_, sizeof(currState_));
        currBank_ = stagingBanks_[slot];
        std::memset(currState_, 0, sizeof(currState_));

        xfadeTotal_ = std::clamp(static_cast<int>(sampleRate_ * 0.006), 64, 512);
        xfadePos_ = 0;
        rtSeq_ = seq;
    }

    // Fast path: pure unity bypass with no active crossfade
    if (currBank_.bypass && xfadePos_ >= xfadeTotal_) {
        if (inBuf != outBuf) {
            std::memcpy(outBuf, inBuf, static_cast<size_t>(frameCount) * chCount * sizeof(float));
        }
        return;
    }

    float tmpOld[kMaxChannels];
    float tmpNew[kMaxChannels];

    for (uint32_t f = 0; f < frameCount; ++f) {
        const float* inFrame = inBuf + static_cast<size_t>(f) * chCount;
        float* outFrame = outBuf + static_cast<size_t>(f) * chCount;

        if (xfadePos_ < xfadeTotal_) {
            // Copy input frame first in case of in-place processing
            float inCopy[kMaxChannels];
            for (int ch = 0; ch < chCount; ++ch) inCopy[ch] = inFrame[ch];

            processBankFrame(prevBank_, prevState_, inCopy, tmpOld, chCount);
            processBankFrame(currBank_, currState_, inCopy, tmpNew, chCount);

            const float t = static_cast<float>(xfadePos_ + 1) / static_cast<float>(xfadeTotal_);
            const float invT = 1.0f - t;
            for (int ch = 0; ch < chCount; ++ch) {
                outFrame[ch] = tmpOld[ch] * invT + tmpNew[ch] * t;
            }
            ++xfadePos_;
        } else {
            processBankFrame(currBank_, currState_, inFrame, outFrame, chCount);
        }
    }
}

} // namespace klara_apo
