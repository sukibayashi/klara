#!/usr/bin/env python3
"""
Klara Automated Anti-Regression Gatekeeper (scripts/verify_klara.py)
Encodes all historical Klara engineering, i18n, glyph, UI layout, and release guardrails
into a single fast (<2s) hard-fail verification script.
"""
import glob
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ERRORS = []
WARNINGS = []


def fail(cat, msg):
    ERRORS.append(f"[FAIL][{cat}] {msg}")


def warn(cat, msg):
    WARNINGS.append(f"[WARN][{cat}] {msg}")


def ok(cat, msg):
    print(f"[PASS][{cat}] {msg}")


def read_utf8(path):
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        return f.read()


def check_i18n_and_glyphs():
    src_files = sorted(
        glob.glob(os.path.join(REPO, "src", "*.*"))
        + glob.glob(os.path.join(REPO, "apo", "*.*"))
    )
    i18n_path = os.path.join(REPO, "src", "i18n.cpp")
    i18n_txt = read_utf8(i18n_path)

    row_pat = re.compile(
        r'\{\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*\}',
        re.S,
    )
    rows = row_pat.findall(i18n_txt)
    if len(rows) < 350:
        fail("i18n", f"Expected >=350 i18n rows in src/i18n.cpp, found {len(rows)}")

    zh_map = {}
    dups = []
    empty_cols = []
    ko_han = []
    for idx, (cn, tw, ja, ko) in enumerate(rows):
        if cn in zh_map:
            dups.append(cn)
        zh_map[cn] = (tw, ja, ko)
        if not all([cn, tw, ja, ko]):
            empty_cols.append((idx, cn))
        if re.search(r"[\u4e00-\u9fff]", ko):
            ko_han.append((cn, ko))

    if dups:
        fail("i18n", f"Duplicate cn keys ({len(dups)}): {dups[:5]}")
    if empty_cols:
        fail("i18n", f"Empty translation columns ({len(empty_cols)}): {empty_cols[:5]}")
    if ko_han:
        fail("i18n", f"Korean rows containing Han characters ({len(ko_han)}): {ko_han[:5]}")

    call_pat = re.compile(
        r'\b(?:L|tr|trW)\s*\(\s*(?:[^,()"]+?,\s*)?"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*\)',
        re.S,
    )
    missing = []
    all_en = []
    for fp in src_files:
        if os.path.basename(fp) in ("i18n.cpp", "i18n.h"):
            continue
        txt = read_utf8(fp)
        for m in call_pat.finditer(txt):
            zh_k, en_k = m.group(1), m.group(2)
            all_en.append(en_k)
            if zh_k not in zh_map:
                line_no = txt[: m.start()].count("\n") + 1
                missing.append(f"{os.path.basename(fp)}:L{line_no} '{zh_k}'")
    if missing:
        fail("i18n", f"Missing i18n keys ({len(missing)}): {missing[:10]}")

    # Check leaked binary `en ?` / `if (en)` checks that break zh-Hant/ja/ko
    leaked_en = []
    for fp in src_files:
        if os.path.basename(fp) in ("i18n.cpp", "i18n.h"):
            continue
        for i, line in enumerate(read_utf8(fp).splitlines(), 1):
            if re.search(r"\ben\s*\?", line) or re.search(r"\bif\s*\(\s*!?\s*en\b", line):
                leaked_en.append(f"{os.path.basename(fp)}:L{i}: {line.strip()[:80]}")
    if leaked_en:
        fail("i18n", f"Leaked binary `en` branches ({len(leaked_en)}): {leaked_en[:5]}")

    # Glyph safety across ui_glyphs.h + Big5 + GB2312 + Shift-JIS + EUC-KR
    ui_g_txt = read_utf8(os.path.join(REPO, "src", "ui_glyphs.h"))
    extra = set()
    for s in re.findall(r'"((?:[^"\\]|\\.)*)"', ui_g_txt):
        extra.update(s)

    def covered_basic(ch):
        cp = ord(ch)
        if 0x20 <= cp <= 0xFF:
            return True
        if 0x3000 <= cp <= 0x303F or 0xFF00 <= cp <= 0xFFEF:
            return True
        if 0x4E00 <= cp <= 0x9FFF:
            return True
        if 0x3040 <= cp <= 0x30FF or 0x31F0 <= cp <= 0x31FF:
            return True
        if 0xAC00 <= cp <= 0xD7AF or 0x1100 <= cp <= 0x11FF or 0x3130 <= cp <= 0x318F:
            return True
        return ch in extra

    uncovered_syms = set()
    tw_oob = set()
    cn_oob = set()
    ja_oob = set()
    ko_oob = set()

    for cn, tw, ja, ko in rows:
        for s in (cn, tw, ja, ko):
            for ch in s.replace("\\n", "\n").replace('\\"', '"'):
                if ch in "\n\r\t":
                    continue
                if not covered_basic(ch):
                    uncovered_syms.add(ch)
        for ch in tw:
            if 0x4E00 <= ord(ch) <= 0x9FFF and ch not in extra:
                try:
                    b1 = ch.encode("cp950")[0]
                    if not (0xA4 <= b1 <= 0xC6):
                        tw_oob.add(ch)
                except UnicodeEncodeError:
                    tw_oob.add(ch)
        for ch in cn:
            if 0x4E00 <= ord(ch) <= 0x9FFF and ch not in extra:
                try:
                    b1 = ch.encode("gb2312")[0]
                    if not (0xB0 <= b1 <= 0xD7):
                        cn_oob.add(ch)
                except UnicodeEncodeError:
                    cn_oob.add(ch)
        for ch in ja:
            if 0x4E00 <= ord(ch) <= 0x9FFF and ch not in extra:
                try:
                    ch.encode("shift_jis")
                except UnicodeEncodeError:
                    ja_oob.add(ch)
        for ch in ko:
            if 0xAC00 <= ord(ch) <= 0xD7AF and ch not in extra:
                try:
                    ch.encode("euc-kr")
                except UnicodeEncodeError:
                    ko_oob.add(ch)

    for s in all_en:
        for ch in s.replace("\\n", "\n").replace('\\"', '"'):
            if ch not in "\n\r\t" and not covered_basic(ch):
                uncovered_syms.add(ch)

    if uncovered_syms:
        fail("glyphs", f"Uncovered symbols missing from ui_glyphs.h: {sorted(uncovered_syms)}")
    if tw_oob:
        fail("glyphs", f"ZhTW chars outside Big5 Common & ui_glyphs.h: {sorted(tw_oob)}")
    if cn_oob:
        fail("glyphs", f"ZhCN chars outside GB2312 L1 & ui_glyphs.h: {sorted(cn_oob)}")
    if ja_oob:
        fail("glyphs", f"JaJP Kanji outside Shift-JIS & ui_glyphs.h: {sorted(ja_oob)}")
    if ko_oob:
        fail("glyphs", f"KoKR Hangul outside EUC-KR & ui_glyphs.h: {sorted(ko_oob)}")

    if not any(e.startswith("[FAIL][i18n]") or e.startswith("[FAIL][glyphs]") for e in ERRORS):
        ok("i18n/glyphs", f"{len(rows)} rows verified across 5 scripts: 0 missing, 0 leaks, 0 uncovered glyphs")


def check_tray_app_safety():
    tray_path = os.path.join(REPO, "src", "tray_app.cpp")
    tray_h = read_utf8(os.path.join(REPO, "src", "tray_app.h"))
    txt = read_utf8(tray_path)
    lines = txt.splitlines()

    # 1. Check PushFont/PopFont, PushStyleVar/PopStyleVar, PushStyleColor/PopStyleColor balance per draw* function
    funcs = []
    for i, l in enumerate(lines, 1):
        m = re.match(r"^(?:void|bool)\s+TrayApp::(draw\w+)\s*\(", l)
        if m:
            funcs.append((i, m.group(1)))

    imbalances = []
    for idx, (start, name) in enumerate(funcs):
        end = funcs[idx + 1][0] - 1 if idx + 1 < len(funcs) else len(lines)
        body = "\n".join(lines[start - 1 : end])
        pf, ppf = body.count("PushFont("), body.count("PopFont(")
        psv = len(re.findall(r"PushStyleVar\(", body))
        ppsv = sum(int(x.strip()) if x.strip().isdigit() else 1 for x in re.findall(r"PopStyleVar\(([^)]*)\)", body))
        psc = len(re.findall(r"PushStyleColor\(", body))
        ppsc = sum(int(x.strip()) if x.strip().isdigit() else 1 for x in re.findall(r"PopStyleColor\(([^)]*)\)", body))
        if pf != ppf or psv != ppsv or psc != ppsc:
            imbalances.append(f"{name} (Font {pf}/{ppf}, Var {psv}/{ppsv}, Col {psc}/{ppsc})")
    if imbalances:
        fail("imgui-stack", f"Push/Pop mismatch in: {imbalances}")
    else:
        ok("imgui-stack", f"All {len(funcs)} draw* functions have 100% balanced Font/StyleVar/StyleColor stacks")

    # 2. Check UTF-8 buffer truncation safety: any char buf[N] with N < 96 used in snprintf with L( or tr(
    small_bufs = []
    for i, l in enumerate(lines, 1):
        m = re.search(r"\bchar\s+(\w+)\[(\d+)\]", l)
        if m:
            bname, bsz = m.group(1), int(m.group(2))
            if bsz < 96:
                window = "\n".join(lines[i - 1 : min(len(lines), i + 10)])
                if re.search(rf"snprintf\s*\(\s*{re.escape(bname)}\b[^;]*\b(?:L|tr)\s*\(", window):
                    small_bufs.append(f"L{i}: char {bname}[{bsz}]")
    if small_bufs:
        fail("utf8-buf", f"Small char buffers (<96B) used with localized snprintf: {small_bufs}")
    else:
        ok("utf8-buf", "All localized snprintf char buffers are >= 96 bytes (zero UTF-8 mid-char truncation risk)")

    # 3. Regression defaults guard
    if "bool autoEqAlsoGenGame_ = false;" not in tray_h:
        fail("defaults", "autoEqAlsoGenGame_ must default to false")
    if "bool hearingAlsoGenGame_ = false;" not in tray_h:
        fail("defaults", "hearingAlsoGenGame_ must default to false")

    # 4. Canonical EQ preset ordering guard
    eq_eng = read_utf8(os.path.join(REPO, "src", "eq_engine.cpp"))
    for p in ["klara_normal.txt", "klara_normal_beat.txt", "klara_game_balanced.txt", "klara_game_footstep.txt", "klara_game_apex.txt", "klara_game_overwatch.txt"]:
        if p not in eq_eng:
            fail("eq-order", f"Missing canonical preset rank '{p}' in src/eq_engine.cpp")

    # 5. Double-click disabled on tray icon guard
    if "WM_LBUTTONDBLCLK" not in txt:
        fail("tray", "WM_LBUTTONDBLCLK explicit no-op guard missing in tray_app.cpp")

    # 6. 2D Voice Pad bidirectional linkage contract (dragging right sliders must smoothly glide left 2D dot)
    if "syncVoicePadFromSliders" not in txt:
        fail("voice-pad", "Missing bidirectional helper 'syncVoicePadFromSliders' in src/tray_app.cpp")
    else:
        for sl_id, call_pat in [
            ("##SlWarm", r"##SlWarm.*?syncVoicePadFromSliders\s*\(\s*true\s*,\s*false\s*\)"),
            ("##SlDeEss", r"##SlDeEss.*?syncVoicePadFromSliders\s*\(\s*true\s*,\s*false\s*\)"),
            ("##SlComp", r"##SlComp.*?syncVoicePadFromSliders\s*\(\s*false\s*,\s*true\s*\)"),
        ]:
            if not re.search(call_pat, txt, re.S):
                fail("voice-pad", f"Right-side slider '{sl_id}' no longer syncs back to 2D Voice Pad via syncVoicePadFromSliders")

    # 7. About modal unified [Author + 8px + Description] vertical centering contract
    m_about = re.search(r"void\s+TrayApp::drawAboutModal\s*\(\)(.*?)\nvoid\s+TrayApp::", txt, re.S)
    if not m_about:
        fail("about-modal", "Could not locate TrayApp::drawAboutModal() in src/tray_app.cpp")
    else:
        about_body = m_about.group(1)
        if "measureWrappedTextCjkHeight" not in about_body or "aboutTotalBlockH" not in about_body or "aboutBlockY" not in about_body:
            fail("about-modal", "drawAboutModal() must vertically center unified [Author + 8px + Description] block using measureWrappedTextCjkHeight")

    # 8. HiDPI Taskbar / Alt+Tab icon contract (ICON_BIG must use dedicated >= 128px currentBigIcon_, never upscaled 32px)
    if "currentBigIcon_" not in txt or "buildStatusIcon(vis, sysMicMuted_, 128)" not in txt or "WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(currentBigIcon_)" not in txt:
        fail("hidpi-icon", "addOrUpdateTrayIcon() must build a dedicated 128px currentBigIcon_ for WM_SETICON/ICON_BIG so Taskbar & Alt+Tab stay crisp on 4K/200% DPI")

    # 9. Mid-frame ImGui::DestroyContext() re-entrancy crash guard, DX11 device-lost recovery & single-instance restore
    if re.search(r'"##WinMinBtn".{0,180}ShowWindow\s*\(\s*hwnd_\s*,\s*SW_MINIMIZE\s*\)', txt, re.S):
        fail("crash-guard", "##WinMinBtn must set minimizePending_ = true instead of calling ShowWindow(SW_MINIMIZE) synchronously inside renderFrame()")
    if "if (inRenderFrame_)" not in txt or "releaseUiPending_ = true;" not in txt:
        fail("crash-guard", "TrayApp::releaseUiResources() must guard against inRenderFrame_ re-entrancy via releaseUiPending_")
    if "ImGui::GetCurrentContext()" not in txt:
        fail("crash-guard", "TrayApp::wndProc() must check ImGui::GetCurrentContext() before calling ImGui helpers")
    if "DXGI_ERROR_DEVICE_REMOVED" not in txt:
        fail("crash-guard", "TrayApp::renderFrame() must detect DXGI_ERROR_DEVICE_REMOVED / DXGI_ERROR_DEVICE_RESET and trigger clean recovery")
    main_txt = read_utf8(os.path.join(REPO, "src", "main.cpp"))
    if "PostMessageW(existing, WM_COMMAND, 3001, 0)" not in main_txt:
        fail("crash-guard", "src/main.cpp single-instance restore must post IDM_OPEN_WINDOW (3001) to invoke flicker-free showFromTray()")
    if 'L"__default__"' not in txt or txt.count('L"Klara_Game_Overwatch.txt"') < 2:
        fail("game-bind", "Overwatch (and Apex) must auto-bind dedicated presets on both init() migration and addGameProcess() while respecting explicit __default__ override")
    if "if (openNoticeModal_ && !dpiDirty_)" not in txt:
        fail("import-bundle", "openNoticeModal_ must wait for !dpiDirty_ so import success modal is never destroyed by an immediate font-atlas rebuild")
    m_imp = re.search(r"void\s+TrayApp::importFullConfig\s*\(\)(.*?)\nvoid\s+TrayApp::", txt, re.S)
    if not m_imp or "syncActiveOutputDevice(true)" not in m_imp.group(1) or "registerGlobalHotkeys()" not in m_imp.group(1):
        fail("import-bundle", "importFullConfig() must sync active output device EQ and re-register global hotkeys immediately")

    if not any(
        e.startswith(prefix)
        for e in ERRORS
        for prefix in ("[FAIL][defaults]", "[FAIL][eq-order]", "[FAIL][tray]", "[FAIL][voice-pad]", "[FAIL][about-modal]", "[FAIL][hidpi-icon]", "[FAIL][crash-guard]")
    ):
        ok("behavior", "Defaults (false), 6-preset order, tray guard, 2D pad bidirectional sync, About centering, HiDPI icons & mid-frame crash guard verified")


def check_versions_docs_and_release():
    # 1. Version consistency across updater.h and 3 .rc files
    upd_txt = read_utf8(os.path.join(REPO, "src", "updater.h"))
    m_ver = re.search(r'kCurrentVersion\s*=\s*"(\d+\.\d+\.\d+)"', upd_txt)
    if not m_ver:
        fail("version", "Could not parse kCurrentVersion in src/updater.h")
        ver = ""
    else:
        ver = m_ver.group(1)
        ver_comma = ver.replace(".", ",") + ",0"
        for rc_rel in ["src/klara.rc", "apo/klara_apo.rc", "src/uninstaller.rc"]:
            rc_txt = read_utf8(os.path.join(REPO, rc_rel))
            if ver not in rc_txt or ver_comma not in rc_txt:
                fail("version", f"{rc_rel} does not match kCurrentVersion {ver} / {ver_comma}")
        if not any(e.startswith("[FAIL][version]") for e in ERRORS):
            ok("version", f"Version {ver} synchronized across updater.h and all 3 Win32 .rc resources")

    # 2. Neutral BCP 47 naming (zero README_TW / README_JA / README_KO, zero regional flag emojis) & zero broken relative links
    doc_files = [
        os.path.join(REPO, "README.md"),
        os.path.join(REPO, "README_EN.md"),
        os.path.join(REPO, "RELEASE_NOTES.md"),
        os.path.join(REPO, "docs", "README.zh-Hant.md"),
        os.path.join(REPO, "docs", "README.ja.md"),
        os.path.join(REPO, "docs", "README.ko.md"),
        os.path.join(REPO, "docs", "index.html"),
        os.path.join(REPO, "docs", "app.js"),
        os.path.join(REPO, "docs", "style.css"),
    ]
    bad_region_refs = []
    flag_emoji_files = []
    broken_links = []
    for fp in doc_files:
        if not os.path.exists(fp):
            fail("docs", f"Missing required doc/web file: {os.path.relpath(fp, REPO)}")
            continue
        t = read_utf8(fp)
        if re.search(r"README_(?:TW|JA|KO)\.md", t):
            bad_region_refs.append(os.path.relpath(fp, REPO))
        if re.search(r"[\U0001F1E6-\U0001F1FF]", t):
            flag_emoji_files.append(os.path.relpath(fp, REPO))
        base = os.path.dirname(fp)
        for m in re.findall(r'(?:src|href)="([^"]+\.(?:webp|png|svg|css|js|md))"', t):
            if m.startswith("http") or m.startswith("#") or "${" in m:
                continue
            if not os.path.exists(os.path.normpath(os.path.join(base, m))):
                broken_links.append(f"{os.path.relpath(fp, REPO)} -> {m}")
        for m in re.findall(r"\]\(([^)]+\.(?:webp|png|md))\)", t):
            if m.startswith("http") or m.startswith("#"):
                continue
            if not os.path.exists(os.path.normpath(os.path.join(base, m))):
                broken_links.append(f"{os.path.relpath(fp, REPO)} -> {m}")

    if bad_region_refs:
        fail("docs", f"Legacy regional README names found in: {bad_region_refs}")
    if flag_emoji_files:
        fail("docs", f"Regional flag emojis (U+1F1E6..U+1F1FF) forbidden for political neutrality, found in: {flag_emoji_files}")
    if broken_links:
        fail("docs", f"Broken relative asset/doc links: {broken_links}")

    # 3. Verify all 40 localized Light+Dark WebP assets + game-bg.webp exist
    if not os.path.exists(os.path.join(REPO, "docs", "assets", "game-bg.webp")):
        fail("assets", "Missing docs/assets/game-bg.webp")
    for lang in ["en", "zh-Hans", "zh-Hant", "ja", "ko"]:
        for img in [
            "hero-light.webp", "hero-dark.webp",
            "feature-flyout.webp", "feature-flyout-dark.webp",
            "feature-autogame.webp", "feature-autogame-dark.webp",
            "guide-vbcable.webp", "guide-vbcable-dark.webp",
        ]:
            p = os.path.join(REPO, "docs", "assets", lang, img)
            if not os.path.exists(p):
                fail("assets", f"Missing localized asset: docs/assets/{lang}/{img}")

    # 3b. Website Auto Game EQ horizontal wave must track the dedicated corridor between .sec-desc & .clean-list,
    #     run synchronized blue-in/orange-out linear pulse train (pathLength=1000), keep .li-check optically centered,
    #     and keep top consumer-facing feature cards free of raw engineering jargon (reserved for bottom #tech-specs).
    idx_html = read_utf8(os.path.join(REPO, "docs", "index.html"))
    sty_css = read_utf8(os.path.join(REPO, "docs", "style.css"))
    app_js = read_utf8(os.path.join(REPO, "docs", "app.js"))
    if 'class="game-wave-svg" viewBox="0 0 1440 320"' not in idx_html:
        fail("docs", "docs/index.html .game-wave-svg must use high-amplitude horizontal wave viewBox=\"0 0 1440 320\"")
    if 'wave-pulse-in' not in idx_html or 'wave-pulse-out' not in idx_html or 'pathLength="1000"' not in idx_html or 'gradientUnits="userSpaceOnUse"' not in idx_html:
        fail("docs", "docs/index.html must define synced wave-pulse-in & wave-pulse-out (pathLength=\"1000\" + userSpaceOnUse gradient)")
    if "startGameWavePulse" not in app_js:
        fail("docs", "docs/app.js must define startGameWavePulse() for synchronized blue-in/orange-out pulses with calm randomized rest intervals")
    if "syncGameWaveChannel" not in app_js:
        fail("docs", "docs/app.js must define syncGameWaveChannel() to center the wave cleanly between .sec-desc and .clean-list across all 5 languages")
    m_corr = re.search(r"\.game-stage-section\s+\.clean-list\s*\{[^}]*margin-top:\s*(\d+)px", sty_css, re.S)
    if not m_corr or int(m_corr.group(1)) < 56:
        fail("docs", "docs/style.css .game-stage-section .clean-list must keep >= 56px top margin corridor for the horizontal audio wave")
    m_chk = re.search(r"\.li-check\s*\{[^}]*margin-top:\s*([0-9.]+)px", sty_css, re.S)
    if not m_chk or float(m_chk.group(1)) >= 2.5:
        fail("docs", "docs/style.css .li-check margin-top must be < 2.5px so the bullet checkmark stays optically centered with line 1")

    # Consumer-first copy check: top website features & top README highlights must stay jargon-free; geek specs live in #tech-specs / <details>
    if 'id="tech-specs"' not in idx_html:
        fail("docs", "docs/index.html missing collapsible bottom #tech-specs section for power users")
    m_feat = re.search(r'<section id="features".*?<section id="flyout"', idx_html, re.S)
    jargon_tokens = ["DeepFilterNet3", "RNNoise", "RegisterHotKey", "Direct2D", "C++20", "机械键盘", "機械鍵盤", "mechanical keyboard"]
    if m_feat:
        feat_txt = m_feat.group(0)
        leaked_jargon = [tok for tok in jargon_tokens if tok in feat_txt]
        if leaked_jargon:
            fail("docs", f"docs/index.html top #features cards contain geek jargon (move to #tech-specs): {leaked_jargon}")
    for rm_rel in ["README.md", "README_EN.md", "docs/README.zh-Hant.md", "docs/README.ja.md", "docs/README.ko.md"]:
        rm_txt = read_utf8(os.path.join(REPO, rm_rel))
        if "<details>" not in rm_txt:
            fail("docs", f"{rm_rel} missing collapsible <details> geek tech-specs section at bottom")
        rm_top = rm_txt.split("<details>")[0]
        leaked_rm = [tok for tok in jargon_tokens if tok in rm_top]
        if leaked_rm:
            fail("docs", f"{rm_rel} top consumer section contains geek jargon (move inside <details>): {leaked_rm}")

    # Verify crisp vector logo + SVG favicon, zero Chinese em-dash (——) in hero copy, zero dark hairline seam on game-stage-section, and balanced orphan-free text wrapping
    if not os.path.exists(os.path.join(REPO, "docs", "assets", "klara-logo.svg")):
        fail("docs", "Missing crisp vector logo docs/assets/klara-logo.svg")
    if 'src="assets/klara-logo.svg"' not in idx_html:
        fail("docs", "docs/index.html must use vector assets/klara-logo.svg instead of downscaled raster PNG")
    if 'rel="icon" type="image/svg+xml" href="assets/klara-logo.svg"' not in idx_html:
        fail("docs", "docs/index.html should provide crisp SVG favicon assets/klara-logo.svg")
    if "——" in idx_html or "——" in app_js:
        fail("docs", "Chinese em-dash '——' found in docs/index.html or docs/app.js (causes ugly dangling line-end dashes)")
    if ":lang(ja)" not in sty_css or "word-break: auto-phrase;" not in sty_css or ":lang(ko)" not in sty_css or "word-break: keep-all;" not in sty_css:
        fail("docs", "docs/style.css must define :lang(ja) { word-break: auto-phrase; } and :lang(ko) { word-break: keep-all; } to prevent mid-word breaks")
    if ".t-gap" not in sty_css or '<span class="t-gap"></span>' not in idx_html:
        fail("docs", "CJK two-clause display titles must use semantic <span class=\"t-gap\"></span> spacer (never collapsed narrow ASCII space)")
    if re.search(r"\.game-stage-section\s*\{[^}]*border-top:\s*1px", sty_css, re.S):
        fail("docs", "docs/style.css .game-stage-section must use border-top: none (no black hairline seam)")
    if sty_css.count("text-wrap: balance;") < 3:
        fail("docs", "docs/style.css must apply text-wrap: balance; on .hero-sub, .sec-title, and .sec-desc to prevent orphan CJK line breaks")
    if 'id="demoEqPin"' not in idx_html or 'vector-effect="non-scaling-stroke"' not in idx_html:
        fail("docs", "Card 3 EQ chart must use HTML #demoEqPin + vector-effect=\"non-scaling-stroke\" so the focus dot stays circular across Desktop/Tablet/Mobile")
    if "@media (max-width: 960px)" not in sty_css or "@media (max-width: 680px)" not in sty_css:
        fail("docs", "docs/style.css must maintain dedicated Tablet (<=960px) and Mobile (<=680px) responsive rules")
    # /correct guards: (1) transparent-corner WebPs must use drop-shadow (never CSS border-radius + overflow:hidden clipping logo/corners on mobile),
    # (2) Portrait Auto Game EQ must put scaled modal between header and bullets so Blue-In -> Modal -> Orange-Out stays unbroken,
    # (3) Normal vs Game EQ demo curves must have clearly distinct peak positions (|dx| >= 30)
    if re.search(r"\.showcase-stage\s*\{[^}]*overflow:\s*hidden", sty_css, re.S) or re.search(r"\.framed-shot\s*\{[^}]*border-radius:", sty_css, re.S):
        fail("docs", "Transparent-corner WebP screenshots (.showcase-stage / .framed-shot) must NOT clip with CSS border-radius/overflow:hidden (use filter: drop-shadow instead)")
    if 'grid-template-areas:' not in sty_css or '"media"' not in sty_css or 'querySelector(".game-media")' not in app_js:
        fail("docs", "Portrait Auto Game EQ must center scaled .game-media between header & bullets and sync wave vertically to .game-media")
    if "biquadDb" not in app_js or "2850.0" not in app_js or "4800.0" not in app_js or "12500.0" not in app_js:
        fail("docs", "Card 3 EQ chart must compute authentic RBJ biquad curves from real Klara_Normal.txt & Klara_Game_Footstep.txt filters")
    if ":lang(zh-Hans) .hero-title" not in sty_css or "letter-spacing: 0.045em" not in sty_css:
        fail("docs", "CJK .hero-title must use positive letter-spacing (>= 0.04em) and weight 700 instead of cramped negative Latin tracking")
    # Modern SEO & Open Graph / Twitter Card checks
    if not os.path.exists(os.path.join(REPO, "docs", "assets", "og-cover.png")):
        fail("docs", "Missing 1200x630 Open Graph preview image docs/assets/og-cover.png")
    for seo_tok in [
        'rel="canonical"',
        'hreflang="x-default"',
        'property="og:image"',
        'og-cover.png',
        'name="twitter:card" content="summary_large_image"',
        'application/ld+json',
        '"SoftwareApplication"',
        '"FAQPage"',
    ]:
        if seo_tok not in idx_html:
            fail("docs", f"docs/index.html missing modern SEO / Open Graph tag: {seo_tok}")
    for seo_file in ["robots.txt", "sitemap.xml"]:
        if not os.path.exists(os.path.join(REPO, "docs", seo_file)):
            fail("docs", f"Missing required SEO file docs/{seo_file}")
    # Parse & validate JSON-LD structured data and sitemap.xml structurally
    m_ld = re.search(r'<script type="application/ld\+json">(.*?)</script>', idx_html, re.S)
    if m_ld:
        try:
            import json as _json
            _ld = _json.loads(m_ld.group(1))
            _types = [n.get("@type") for n in _ld.get("@graph", [])]
            if "SoftwareApplication" not in _types or "FAQPage" not in _types:
                fail("docs", f"JSON-LD @graph missing SoftwareApplication/FAQPage, got: {_types}")
        except Exception as _e:
            fail("docs", f"Invalid JSON-LD syntax in docs/index.html: {_e}")
    sm_path = os.path.join(REPO, "docs", "sitemap.xml")
    if os.path.exists(sm_path):
        try:
            import xml.etree.ElementTree as _ET
            _ET.parse(sm_path)
        except Exception as _e:
            fail("docs", f"Invalid XML syntax in docs/sitemap.xml: {_e}")

    # Verify every CSS custom property var(--xxx) used in docs/index.html or docs/style.css is actually defined in style.css
    defined_vars = set(re.findall(r"(--[a-zA-Z0-9_-]+)\s*:", sty_css))
    used_vars = set(re.findall(r"var\((--[a-zA-Z0-9_-]+)\)", sty_css + "\n" + idx_html))
    undef_vars = sorted(used_vars - defined_vars)
    if undef_vars:
        fail("docs", f"Undefined CSS variables referenced in docs/: {undef_vars}")

    # Verify every data-i18n key in docs/index.html exists in all 5 language blocks of docs/app.js,
    # AND enforce Apple/Xiaomi minimal punctuation & zero em-dash across all 5 languages' display titles & heroSub
    web_keys = sorted(set(re.findall(r'data-i18n="([^"]+)"', idx_html)))
    display_title_keys = ["heroTitle", "featTitle", "flyTitle", "gameTitle", "vbTitle", "faqTitle", "supTitle"]
    for lang_code in ["zh-Hans", "zh-Hant", "en", "ja", "ko"]:
        m_blk = re.search(rf'"{re.escape(lang_code)}"\s*:\s*\{{(.*?)\n  \}}', app_js, re.S)
        if not m_blk:
            fail("docs", f"Missing language block '{lang_code}' in docs/app.js")
            continue
        blk = m_blk.group(1)
        miss_w = [k for k in web_keys if not re.search(rf"\b{re.escape(k)}\s*:", blk)]
        if miss_w:
            fail("docs", f"docs/app.js '{lang_code}' missing data-i18n keys: {miss_w[:8]}")
        for tk in display_title_keys:
            m_val = re.search(rf"""\b{tk}\s*:\s*(?:"([^"]*)"|'([^']*)')""", blk)
            if m_val:
                val = m_val.group(1) if m_val.group(1) is not None else m_val.group(2)
                if "—" in val or "——" in val:
                    fail("docs", f"docs/app.js '{lang_code}.{tk}' contains em-dash '—': {val}")
                if re.search(r"[。，、.,：:]$", val):
                    fail("docs", f"docs/app.js '{lang_code}.{tk}' has trailing display punctuation: {val}")
        m_sub = re.search(r'\bheroSub\s*:\s*"([^"]*)"', blk)
        if m_sub:
            sub_plain = re.sub(r"<[^>]+>", "", m_sub.group(1))
            punct_cnt = len(re.findall(r"[，。、；：！？,.;:!?—]", sub_plain))
            if punct_cnt > 2:
                fail("docs", f"docs/app.js '{lang_code}.heroSub' has too many punctuation marks ({punct_cnt} > 2): {sub_plain}")

    if not any(e.startswith("[FAIL][docs]") or e.startswith("[FAIL][assets]") for e in ERRORS):
        ok("docs/assets", "All 5 BCP-47 READMEs, consumer-first copy + geek specs, synced wave pulse, optical checkmarks & 40 2x WebP assets verified")

    # 4. Release ZIP & Installer strict cleanliness guard (.github/workflows/release.yml, installer/klara.iss) & .gitignore official EQ check
    rel_yml = read_utf8(os.path.join(REPO, ".github", "workflows", "release.yml"))
    for forbidden in ['Copy-Item "docs', 'Copy-Item "README', 'Copy-Item ".agents', 'Copy-Item "scripts']:
        if forbidden in rel_yml:
            fail("release", f"Forbidden non-runtime item found in release.yml: {forbidden}")
    if "download_deepfilter.ps1" not in rel_yml:
        fail("release", "release.yml must run scripts/download_deepfilter.ps1 to bundle DeepFilterNet3")
    if "body_path: RELEASE_NOTES.md" not in rel_yml:
        fail("release", "release.yml must use body_path: RELEASE_NOTES.md for 5-language release notes")
    if "dist\\Klara\\Klara.exe" in rel_yml:
        fail("release", "release.yml should only publish Setup.exe, Win64.zip, and SHA256SUMS.txt (no standalone bare Klara.exe)")
    iss_txt = read_utf8(os.path.join(REPO, "installer", "klara.iss"))
    if "Uninstall.exe" not in iss_txt or "{localappdata}\\Programs\\Klara" not in iss_txt:
        fail("release", "installer/klara.iss must install to {localappdata}\\Programs\\Klara and delegate uninstall to Uninstall.exe")
    if "external '" in iss_txt or 'external "' in iss_txt:
        fail("release", "installer/klara.iss must use Inno Setup built-in FindWindowByClassName/PostMessage (no raw external Win32 FFI that can corrupt stdcall stack)")
    if "SetupLogging=yes" not in iss_txt:
        fail("release", "installer/klara.iss must enable SetupLogging=yes so install failures automatically produce a diagnostic log")
    if "[InstallDelete]" in iss_txt:
        fail("release", "installer/klara.iss must NOT use [InstallDelete] (never wipe user eq_profiles, voice_profiles, or settings on upgrade!)")
    for forbidden_user_data in ["voice_profiles", "settings.ini"]:
        if forbidden_user_data in rel_yml:
            fail("release", f"release.yml must NEVER package or overwrite user data '{forbidden_user_data}'")
    if "/VERYSILENT" not in rel_yml:
        fail("release", "release.yml must run a real /VERYSILENT installer smoke test before publishing Setup.exe")
    gi_txt = read_utf8(os.path.join(REPO, ".gitignore"))
    for p in ["Klara_Normal.txt", "Klara_Normal_Beat.txt", "Klara_Game_Balanced.txt", "Klara_Game_Footstep.txt", "Klara_Game_APEX.txt", "Klara_Game_Overwatch.txt"]:
        if f"!eq_profiles/{p}" not in gi_txt:
            fail("release", f"Official EQ preset missing negation rule '!eq_profiles/{p}' in .gitignore")
        if not os.path.exists(os.path.join(REPO, "eq_profiles", p)):
            fail("release", f"Official EQ preset missing on disk: eq_profiles/{p}")
        if f"{p}\"; DestDir: \"{{app}}\\eq_profiles\"; Flags: ignoreversion onlyifdoesntexist" not in iss_txt:
            fail("release", f"Official EQ preset must use 'onlyifdoesntexist' in installer/klara.iss so user edits are never overwritten: {p}")

    # 4b. APO installer err=5 resilience & taskbar dark-icon sync checks
    apo_inst = read_utf8(os.path.join(REPO, "src", "klara_apo_installer.cpp"))
    for tok in ["REG_OPTION_BACKUP_RESTORE", "SET_ACCESS", "openFxPropertiesForEdit", "rotateAndSaveInstallLog"]:
        if tok not in apo_inst:
            fail("behavior", f"src/klara_apo_installer.cpp missing err=5 / diagnostic guard: {tok}")
    tray_txt2 = read_utf8(os.path.join(REPO, "src", "tray_app.cpp"))
    if "GCLP_HICON" not in tray_txt2 or "DWMWA_USE_IMMERSIVE_DARK_MODE" not in tray_txt2:
        fail("behavior", "src/tray_app.cpp addOrUpdateTrayIcon must update GCLP_HICON and DWMWA_USE_IMMERSIVE_DARK_MODE for Win11 Taskbar dark-mode sync")
    if "drawMicAuditionModal" in tray_txt2:
        fail("behavior", "A/B audition & ambient noise controls must live inline inside 1st-level AI Denoise pane (no 2nd-level drawMicAuditionModal)")
    # /correct guards: (1) forbid msjh.ttc-missing ▶/■ glyphs in UI strings, (2) 1st-level inline AI Denoise audition strip
    # with static ### IDs on ticking timer buttons, native ##AudAbSeg segmented switch, releaseTempMonitorIfNeeded, and onboarding VB-Cable link
    i18n_txt2 = read_utf8(os.path.join(REPO, "src", "i18n.cpp"))
    for bad_glyph in ["▶", "■"]:
        if bad_glyph in tray_txt2 or bad_glyph in i18n_txt2:
            fail("glyphs", f"Forbidden font-unsafe symbol '{bad_glyph}' found in tray_app.cpp or i18n.cpp (renders as '?' in msjh.ttc zh-Hant!)")
    for tok in ["###AudRecBtn", "###AudPlayBtn", "###AudNoiseBtn", "##AudAbSeg", "releaseTempMonitorIfNeeded", "missingVirtualCable"]:
        if tok not in tray_txt2:
            fail("behavior", f"Missing required 1st-level inline audition / onboarding guard token in src/tray_app.cpp: {tok}")
    # /correct guards: (1) Per-device EQ isolation & USB replug resilience (no GS5->Focusrite leak!),
    # (2) Zero-rewind delay-aligned 6ms crossfade A/B audition, (3) Klara Adaptive Hybrid engine
    app_cfg_cpp = read_utf8(os.path.join(REPO, "src", "app_config.cpp"))
    wasapi_cpp  = read_utf8(os.path.join(REPO, "src", "wasapi_router.cpp"))
    dsp_h       = read_utf8(os.path.join(REPO, "src", "dsp_engine.h"))
    for tok in ["dev_eq_name", "deviceEqNameBindings", "std::clamp(std::stoi(val), 0, 2)"]:
        if tok not in app_cfg_cpp:
            fail("behavior", f"src/app_config.cpp missing per-device friendly-name fallback / KlaraHybrid load guard: {tok}")
    for tok in ["deviceEqNameBindings", "!config_.deviceEqBindings.empty()", "liveDefId == targetOutputFullId_", "if (shotExportMode_) return;", "draftGuid != ConfigStore::toLower(activeOutputGuid_)"]:
        if tok not in tray_txt2:
            fail("behavior", f"src/tray_app.cpp missing per-device EQ cross-contamination guard: {tok}")
    # Verify 1st-level inline audition block NEVER silently mutates user's saved AI Denoise config
    m_aud = re.search(r"// 4b\. 1st-Level Inline A/B Audition(.*?)// 5\. Studio Voice FX", tray_txt2, re.S)
    if not m_aud:
        fail("behavior", "Could not locate 1st-level inline audition block (4b -> 5) in src/tray_app.cpp")
    else:
        aud_blk = m_aud.group(1)
        for bad_mut in ["config_.aiDenoiseStrength =", "config_.aiEngine =", "saveConfig("]:
            if bad_mut in aud_blk:
                fail("behavior", f"Inline audition block must NEVER silently mutate user config ({bad_mut} found in 4b block)")
    for tok in ["auditionDryDelayBuf_", "auditionBypassMix_", "getAuditionLatencySamples", "timeBeginPeriod(1)", "timeEndPeriod(1)"]:
        if tok not in wasapi_cpp:
            fail("behavior", f"src/wasapi_router.cpp missing delay-aligned A/B audition or 1ms DF3 timer guard: {tok}")
    df_cpp = read_utf8(os.path.join(REPO, "src", "deepfilter_loader.cpp"))
    for tok in ["targetAtten", "targetPf", ">= 1.5f", ">= 0.004f"]:
        if tok not in df_cpp:
            fail("behavior", f"src/deepfilter_loader.cpp missing DF3 control-port debounce guard (prevents Rust worker RTF>1.0 panic 0xc0000409): {tok}")
    for tok in ["KlaraHybrid", "getAuditionLatencySamples", "kHybridLatencySamples", "hybridUseRnn_"]:
        if tok not in dsp_h:
            fail("behavior", f"src/dsp_engine.h missing Klara pure single-engine Hybrid / 960-sample latency guard: {tok}")
    # /correct guards: (1) Zero 'isEnglish ?' 2-language leaks in backend C++ files, (2) Zero legacy '监听测试' / 'Monitor (Instant Test)' wording,
    # (3) VB-Cable instructions must include Reboot step, (4) Batch APO install 'all' & virtual cable filtering in APO modal
    for rel_src in ["src/wasapi_router.cpp", "src/klara_apo_installer.cpp", "src/eq_engine.cpp", "src/tray_app.cpp"]:
        s_txt = read_utf8(os.path.join(REPO, rel_src))
        if "isEnglish ?" in s_txt or "isEnglish?" in s_txt:
            fail("i18n", f"Forbidden 2-language branch 'isEnglish ?' found in {rel_src} (leaks zh-Hans in zh-Hant/ja/ko — must use AppLang + trW!)")
        for legacy_term in ["监听测试", "監聽測試", "Monitor (Instant Test)"]:
            if legacy_term in s_txt:
                fail("i18n", f"Legacy inconsistent terminology '{legacy_term}' found in {rel_src} (must unify to Sidetone / 监听耳返 toggle across all 5 languages)")
    if "重启电脑" not in tray_txt2 or "Reboot your PC" not in tray_txt2:
        fail("behavior", "VB-Cable setup instructions in src/tray_app.cpp must include the required Reboot step")
    if "uninstalledPhysCount" not in tray_txt2 or 'runApoAction(true, L"all")' not in tray_txt2:
        fail("behavior", "drawApoEngineModal must hide virtual cables and offer 1-click Install All Devices (all)")
    if "--install-engine all" not in iss_txt:
        fail("release", "installer/klara.iss must offer optional 1-click '--install-engine all' on post-install finish page")
    # /correct guard: Native Shared-Mode WASAPI cue player (forbid legacy PlaySoundW which swallows 28ms volume droplets & chops mic chime tails on USB DACs!)
    if "PlaySoundW(" in tray_txt2:
        fail("behavior", "src/tray_app.cpp must NOT use legacy WinMM PlaySoundW (swallows 28ms droplets & truncates mic chimes on USB DACs); use native WASAPI IAudioClient cue worker")
    for tok in ["IAudioRenderClient", "volPopSeq_", "leadSilence"]:
        if tok not in tray_txt2:
            fail("behavior", f"src/tray_app.cpp missing native WASAPI audio cue player guard: {tok}")
    if not any(e.startswith("[FAIL][release]") for e in ERRORS):
        ok("release", "release.yml (Setup+Portable+DeepFilter+5-lang notes), installer/klara.iss & .gitignore verified for all 6 presets")

    # 5. Clean build dir check
    if os.path.exists(os.path.join(REPO, "build")):
        warn("workspace", "Temporary build/ directory still exists (remove after building)")


def main():
    print(f"=== Klara Anti-Regression Verification ({REPO}) ===")
    check_i18n_and_glyphs()
    check_tray_app_safety()
    check_versions_docs_and_release()

    if WARNINGS:
        print("\n--- WARNINGS ---")
        for w in WARNINGS:
            print(w)

    if ERRORS:
        print("\n--- FAILURES ---")
        for e in ERRORS:
            print(e)
        print(f"\nRESULT: FAILED ({len(ERRORS)} error(s))")
        return 1

    print("\nRESULT: ALL CHECKS PASSED (0 errors)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
