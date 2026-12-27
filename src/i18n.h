#pragma once

#include "app_config.h"

#include <string>

namespace klara {

// Canonical dropdown display order: English, 简体中文, 繁體中文, 日本語, 한국어
inline constexpr AppLang kLangDisplayOrder[5] = {
    AppLang::EnUS,
    AppLang::ZhCN,
    AppLang::ZhTW,
    AppLang::JaJP,
    AppLang::KoKR
};

const char* langNativeName(AppLang lang);
const wchar_t* langNativeNameW(AppLang lang);
const char* langCode(AppLang lang);
AppLang parseLangCode(const std::string& val);
AppLang detectSystemDefaultLanguage();

// O(1) zero-allocation UI translation lookup keyed by Simplified Chinese source string.
// Returns zhCn for ZhCN, enUs for EnUS, and curated native idiom for ZhTW / JaJP / KoKR.
const char* tr(AppLang lang, const char* zhCn, const char* enUs);
std::wstring trW(AppLang lang, const char* zhCn, const char* enUs);

} // namespace klara
