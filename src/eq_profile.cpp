#include "eq_profile.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace audiohub {

namespace {
constexpr float kSampleRate = 48000.0f;
constexpr float kTwoPi = 6.28318530717958647692f;

std::string toUpperAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}
} // namespace

const char* EqProfile::filterTypeCode(EqFilterType t) {
    switch (t) {
        case EqFilterType::PK: return "PK";
        case EqFilterType::LS: return "LS";
        case EqFilterType::HS: return "HS";
        case EqFilterType::LP: return "LP";
        case EqFilterType::HP: return "HP";
    }
    return "PK";
}

EqFilterType EqProfile::parseFilterType(const std::string& token) {
    std::string u = toUpperAscii(token);
    if (u == "LS" || u == "LSC") return EqFilterType::LS;
    if (u == "HS" || u == "HSC") return EqFilterType::HS;
    if (u == "LP" || u == "LPQ") return EqFilterType::LP;
    if (u == "HP" || u == "HPQ") return EqFilterType::HP;
    return EqFilterType::PK;
}

EqProfile EqProfile::makeDefaultFlat(const std::wstring& name) {
    EqProfile p;
    p.fileName = name;
    p.preampDb = 0.0f;
    p.bands = {
        {true, EqFilterType::LS,   80.0f, 0.0f, 0.71f},
        {true, EqFilterType::PK,  250.0f, 0.0f, 1.20f},
        {true, EqFilterType::PK, 1000.0f, 0.0f, 1.00f},
        {true, EqFilterType::PK, 2500.0f, 0.0f, 1.10f},
        {true, EqFilterType::PK, 5000.0f, 0.0f, 1.40f},
        {true, EqFilterType::HS, 10000.0f, 0.0f, 0.71f},
    };
    return p;
}

bool EqProfile::loadFromFile(const std::wstring& fullPath, EqProfile& outProfile) {
    std::filesystem::path fp(fullPath);
    std::ifstream in(fp, std::ios::binary);
    if (!in.is_open()) return false;

    outProfile = EqProfile{};
    outProfile.fileName = fp.filename().wstring();
    outProfile.preampDb = 0.0f;

    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        // Strip leading spaces
        size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line[start] == '#') continue;

        std::istringstream iss(line.substr(start));
        std::string first;
        iss >> first;
        std::string uFirst = toUpperAscii(first);

        if (uFirst == "PREAMP:") {
            float val = 0.0f;
            if (iss >> val) {
                outProfile.preampDb = std::clamp(val, -24.0f, 18.0f);
            }
        } else if (uFirst == "FILTER" || uFirst == "FILTER:") {
            // Supports both "Filter: ON PK Fc 1000 Hz Gain 2 dB Q 1.0"
            // and "Filter 1: ON LS Fc 110 Hz Gain -5.0 dB Q 0.71"
            std::vector<std::string> toks;
            std::string tok;
            while (iss >> tok) toks.push_back(tok);

            EqBand band;
            for (size_t i = 0; i < toks.size(); ++i) {
                std::string u = toUpperAscii(toks[i]);
                if (u == "ON") {
                    band.enabled = true;
                } else if (u == "OFF") {
                    band.enabled = false;
                } else if (u == "PK" || u == "LS" || u == "LSC" || u == "HS" || u == "HSC" ||
                           u == "LP" || u == "LPQ" || u == "HP" || u == "HPQ") {
                    band.type = parseFilterType(u);
                } else if (u == "FC" && i + 1 < toks.size()) {
                    try { band.freqHz = std::clamp(std::stof(toks[++i]), 20.0f, 20000.0f); } catch (...) {}
                } else if (u == "GAIN" && i + 1 < toks.size()) {
                    try { band.gainDb = std::clamp(std::stof(toks[++i]), -15.0f, 15.0f); } catch (...) {}
                } else if (u == "Q" && i + 1 < toks.size()) {
                    try { band.q = std::clamp(std::stof(toks[++i]), 0.15f, 15.0f); } catch (...) {}
                }
            }
            if (outProfile.bands.size() < 12) {
                outProfile.bands.push_back(band);
            }
        }
    }

    if (outProfile.bands.empty()) {
        outProfile = makeDefaultFlat(outProfile.fileName);
    }
    return true;
}

bool EqProfile::saveToFile(const std::wstring& fullPath) const {
    std::ofstream out(std::filesystem::path(fullPath), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    out << std::fixed << std::setprecision(1);
    out << "Preamp: " << preampDb << " dB\r\n";

    for (size_t i = 0; i < bands.size(); ++i) {
        const auto& b = bands[i];
        out << "Filter " << (i + 1) << ": " << (b.enabled ? "ON" : "OFF") << " "
            << filterTypeCode(b.type) << " Fc "
            << std::setprecision(b.freqHz < 100.0f ? 1 : 0) << b.freqHz << " Hz";
        if (b.type == EqFilterType::PK || b.type == EqFilterType::LS || b.type == EqFilterType::HS) {
            out << " Gain " << std::setprecision(1) << b.gainDb << " dB";
        }
        out << " Q " << std::setprecision(2) << b.q << "\r\n";
    }

    out.flush();
    return out.good();
}

float EqProfile::bandMagnitudeDb(const EqBand& band, float freqHz) {
    if (!band.enabled) return 0.0f;

    const float fc = std::clamp(band.freqHz, 20.0f, 20000.0f);
    const float q = std::clamp(band.q, 0.15f, 15.0f);
    const float w0 = kTwoPi * fc / kSampleRate;
    const float cosW0 = std::cos(w0);
    const float sinW0 = std::sin(w0);
    const float A = std::pow(10.0f, band.gainDb / 40.0f);
    const float alpha = sinW0 / (2.0f * q);

    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a0 = 1.0f, a1 = 0.0f, a2 = 0.0f;

    switch (band.type) {
        case EqFilterType::PK: {
            b0 = 1.0f + alpha * A;
            b1 = -2.0f * cosW0;
            b2 = 1.0f - alpha * A;
            a0 = 1.0f + alpha / A;
            a1 = -2.0f * cosW0;
            a2 = 1.0f - alpha / A;
            break;
        }
        case EqFilterType::LS: {
            float twoSqrtAAlpha = 2.0f * std::sqrt(A) * alpha;
            b0 = A * ((A + 1.0f) - (A - 1.0f) * cosW0 + twoSqrtAAlpha);
            b1 = 2.0f * A * ((A - 1.0f) - (A + 1.0f) * cosW0);
            b2 = A * ((A + 1.0f) - (A - 1.0f) * cosW0 - twoSqrtAAlpha);
            a0 = (A + 1.0f) + (A - 1.0f) * cosW0 + twoSqrtAAlpha;
            a1 = -2.0f * ((A - 1.0f) + (A + 1.0f) * cosW0);
            a2 = (A + 1.0f) + (A - 1.0f) * cosW0 - twoSqrtAAlpha;
            break;
        }
        case EqFilterType::HS: {
            float twoSqrtAAlpha = 2.0f * std::sqrt(A) * alpha;
            b0 = A * ((A + 1.0f) + (A - 1.0f) * cosW0 + twoSqrtAAlpha);
            b1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cosW0);
            b2 = A * ((A + 1.0f) + (A - 1.0f) * cosW0 - twoSqrtAAlpha);
            a0 = (A + 1.0f) - (A - 1.0f) * cosW0 + twoSqrtAAlpha;
            a1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * cosW0);
            a2 = (A + 1.0f) - (A - 1.0f) * cosW0 - twoSqrtAAlpha;
            break;
        }
        case EqFilterType::LP: {
            b0 = (1.0f - cosW0) * 0.5f;
            b1 = 1.0f - cosW0;
            b2 = (1.0f - cosW0) * 0.5f;
            a0 = 1.0f + alpha;
            a1 = -2.0f * cosW0;
            a2 = 1.0f - alpha;
            break;
        }
        case EqFilterType::HP: {
            b0 = (1.0f + cosW0) * 0.5f;
            b1 = -(1.0f + cosW0);
            b2 = (1.0f + cosW0) * 0.5f;
            a0 = 1.0f + alpha;
            a1 = -2.0f * cosW0;
            a2 = 1.0f - alpha;
            break;
        }
    }

    b0 /= a0; b1 /= a0; b2 /= a0;
    a1 /= a0; a2 /= a0;

    // Evaluate H(e^{j*w}) at target frequency
    const float w = kTwoPi * freqHz / kSampleRate;
    const std::complex<float> z1(std::cos(-w), std::sin(-w));
    const std::complex<float> z2(std::cos(-2.0f * w), std::sin(-2.0f * w));
    const std::complex<float> num = b0 + b1 * z1 + b2 * z2;
    const std::complex<float> den = 1.0f + a1 * z1 + a2 * z2;

    float mag = std::abs(num / (den + std::complex<float>(1e-12f, 0.0f)));
    return 20.0f * std::log10(std::max(mag, 1e-5f));
}

float EqProfile::totalMagnitudeDb(float freqHz, bool includePreamp) const {
    float db = includePreamp ? preampDb : 0.0f;
    for (const auto& b : bands) {
        db += bandMagnitudeDb(b, freqHz);
    }
    return db;
}

float EqProfile::peakGainDb() const {
    constexpr int kSteps = 256;
    const float logMin = std::log10(20.0f);
    const float logMax = std::log10(20000.0f);
    float peak = -120.0f;
    for (int i = 0; i < kSteps; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSteps - 1);
        float hz = std::pow(10.0f, logMin + t * (logMax - logMin));
        float db = totalMagnitudeDb(hz, true);
        if (db > peak) peak = db;
    }
    return peak;
}

} // namespace audiohub
