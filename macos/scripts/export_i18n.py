#!/usr/bin/env python3
"""
Single-source-of-truth 5-language exporter for Klara macOS.
Parses src/i18n.cpp (kDict) and generates:
  1. macos/app/Resources/{en,zh-Hans,zh-Hant,ja,ko}.lproj/Localizable.strings
  2. macos/app/Sources/KlaraL10n.swift (runtime live 5-language table matching Windows!)
"""
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
I18N_CPP = os.path.join(REPO, "src", "i18n.cpp")
TRAY_CPP = os.path.join(REPO, "src", "tray_app.cpp")
RES_DIR = os.path.join(REPO, "macos", "app", "Resources")
SWIFT_OUT = os.path.join(REPO, "macos", "app", "Sources", "KlaraL10n.swift")


def unescape_cpp(s: str) -> str:
    return (
        s.replace(r"\\", "\x00BS\x00")
        .replace(r"\n", "\n")
        .replace(r"\r", "\r")
        .replace(r"\t", "\t")
        .replace(r"\"", '"')
        .replace("\x00BS\x00", "\\")
    )


def escape_strings(s: str) -> str:
    return (
        s.replace("\\", "\\\\")
        .replace('"', '\\"')
        .replace("\n", "\\n")
        .replace("\r", "")
    )


def parse_i18n_cpp():
    with open(I18N_CPP, "r", encoding="utf-8") as f:
        txt = f.read()
    m = re.search(r"kDict\[\]\s*=\s*\{(.*?)\n\};", txt, re.S)
    if not m:
        raise RuntimeError("Could not locate kDict[] in src/i18n.cpp")
    body = m.group(1)
    row_re = re.compile(
        r'\{\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*\}'
    )
    rows = []
    for rm in row_re.finditer(body):
        cn, tw, ja, ko = (unescape_cpp(g) for g in rm.groups())
        rows.append((cn, tw, ja, ko))
    return rows


def main():
    rows = parse_i18n_cpp()
    os.makedirs(RES_DIR, exist_ok=True)
    os.makedirs(os.path.dirname(SWIFT_OUT), exist_ok=True)

    # Write 5 .lproj/Localizable.strings files (keys are zh-Hans canonical strings, matching Windows tr())
    lang_map = {
        "zh-Hans": {cn: cn for cn, tw, ja, ko in rows},
        "zh-Hant": {cn: tw for cn, tw, ja, ko in rows},
        "ja": {cn: ja for cn, tw, ja, ko in rows},
        "ko": {cn: ko for cn, tw, ja, ko in rows},
        "en": {},
    }

    for code, kv in lang_map.items():
        lproj = os.path.join(RES_DIR, f"{code}.lproj")
        os.makedirs(lproj, exist_ok=True)
        out_path = os.path.join(lproj, "Localizable.strings")
        with open(out_path, "w", encoding="utf-8", newline="\n") as f:
            f.write(f"/* Auto-generated from src/i18n.cpp ({code}) — DO NOT EDIT MANUALLY */\n")
            for k, v in kv.items():
                f.write(f'"{escape_strings(k)}" = "{escape_strings(v)}";\n')

    # Emit compact Swift live-switching lookup table (supports zh-Hans / zh-Hant / en / ja / ko instantaneously)
    with open(SWIFT_OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("// Auto-generated from src/i18n.cpp via macos/scripts/export_i18n.py\n")
        f.write("import Foundation\n\n")
        f.write("enum KlaraLang: String, CaseIterable, Identifiable {\n")
        f.write('    case en = "en"\n')
        f.write('    case zhHans = "zh-Hans"\n')
        f.write('    case zhHant = "zh-Hant"\n')
        f.write('    case ja = "ja"\n')
        f.write('    case ko = "ko"\n\n')
        f.write("    var id: String { rawValue }\n\n")
        f.write("    var nativeName: String {\n")
        f.write("        switch self {\n")
        f.write('        case .en: return "English"\n')
        f.write('        case .zhHans: return "简体中文"\n')
        f.write('        case .zhHant: return "繁體中文"\n')
        f.write('        case .ja: return "日本語"\n')
        f.write('        case .ko: return "한국어"\n')
        f.write("        }\n")
        f.write("    }\n\n")
        f.write("    static func detectSystemDefault() -> KlaraLang {\n")
        f.write("        let pref = Locale.preferredLanguages.first ?? \"en\"\n")
        f.write('        if pref.hasPrefix("zh-Hant") || pref.hasPrefix("zh-HK") || pref.hasPrefix("zh-MO") || pref.hasPrefix("zh-TW") { return .zhHant }\n')
        f.write('        if pref.hasPrefix("zh") { return .zhHans }\n')
        f.write('        if pref.hasPrefix("ja") { return .ja }\n')
        f.write('        if pref.hasPrefix("ko") { return .ko }\n')
        f.write("        return .en\n")
        f.write("    }\n")
        f.write("}\n\n")
        f.write("enum KlaraL10n {\n")
        f.write("    private static let dict: [String: (String, String, String)] = [\n")
        for cn, tw, ja, ko in rows:
            f.write(
                f'        "{escape_strings(cn)}": ("{escape_strings(tw)}", "{escape_strings(ja)}", "{escape_strings(ko)}"),\n'
            )
        f.write("    ]\n\n")
        f.write("    static func tr(_ lang: KlaraLang, _ zhCn: String, _ enUs: String) -> String {\n")
        f.write("        switch lang {\n")
        f.write("        case .zhHans: return zhCn\n")
        f.write("        case .en: return enUs\n")
        f.write("        case .zhHant: return dict[zhCn]?.0 ?? enUs\n")
        f.write("        case .ja: return dict[zhCn]?.1 ?? enUs\n")
        f.write("        case .ko: return dict[zhCn]?.2 ?? enUs\n")
        f.write("        }\n")
        f.write("    }\n")
        f.write("}\n")

    print(f"Exported {len(rows)} 5-language entries to {RES_DIR} & {SWIFT_OUT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
