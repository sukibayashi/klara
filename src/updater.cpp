#include "updater.h"
#include "app_config.h"

#include <winhttp.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace klara {

namespace fs = std::filesystem;

namespace {

void parseSemVer(const std::string& s, int& maj, int& min, int& pat) {
    maj = min = pat = 0;
    size_t start = 0;
    while (start < s.size() && (s[start] == 'v' || s[start] == 'V' || s[start] == ' ')) ++start;
    std::sscanf(s.c_str() + start, "%d.%d.%d", &maj, &min, &pat);
}

// Minimal JSON string extractor (handles escaped \n, \r, \", \\, \/)
bool extractJsonString(const std::string& json, const std::string& key, std::string& out, size_t searchFrom = 0) {
    std::string needle = "\"" + key + "\"";
    size_t pos = json.find(needle, searchFrom);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
    if (pos >= json.size() || json[pos] != '"') return false;
    ++pos;

    std::string val;
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '"') {
            out = std::move(val);
            return true;
        }
        if (c == '\\' && pos < json.size()) {
            char esc = json[pos++];
            if (esc == 'n') val.push_back('\n');
            else if (esc == 'r') {}
            else if (esc == 't') val.push_back(' ');
            else if (esc == '"' || esc == '\\' || esc == '/') val.push_back(esc);
            else if (esc == 'u' && pos + 4 <= json.size()) {
                unsigned int cp = 0;
                if (std::sscanf(json.c_str() + pos, "%4x", &cp) == 1) {
                    if (cp < 0x80) {
                        val.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800) {
                        val.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        val.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        val.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        val.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        val.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                }
                pos += 4;
            }
        } else {
            val.push_back(c);
        }
    }
    return false;
}

bool crackHttpsUrl(const std::wstring& url, std::wstring& host, std::wstring& path, INTERNET_PORT& port, bool& isHttps) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256] = {};
    wchar_t pathBuf[2048] = {};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) {
        return false;
    }
    host.assign(uc.lpszHostName, uc.dwHostNameLength);
    path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (path.empty()) path = L"/";
    port = uc.nPort;
    isHttps = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    return true;
}

} // namespace

int AppUpdater::compareVersions(const std::string& a, const std::string& b) {
    int a1, a2, a3, b1, b2, b3;
    parseSemVer(a, a1, a2, a3);
    parseSemVer(b, b1, b2, b3);
    if (a1 != b1) return (a1 > b1) ? 1 : -1;
    if (a2 != b2) return (a2 > b2) ? 1 : -1;
    if (a3 != b3) return (a3 > b3) ? 1 : -1;
    return 0;
}

bool AppUpdater::httpGetToString(const std::wstring& url, std::string& outBody, DWORD timeoutMs) {
    outBody.clear();
    std::wstring host, path;
    INTERNET_PORT port = 443;
    bool isHttps = true;
    if (!crackHttpsUrl(url, host, path, port, isHttps)) return false;

    HINTERNET hSession = WinHttpOpen(L"Klara-Updater/1.4",
                                     WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) { WinHttpCloseHandle(hSession); return false; }

    DWORD flags = isHttps ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));
    WinHttpAddRequestHeaders(hRequest, L"Accept: application/vnd.github+json\r\n", -1L, WINHTTP_ADDREQ_FLAG_ADD);

    bool ok = false;
    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD statusCode = 0;
        DWORD scSize = sizeof(statusCode);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSize, WINHTTP_NO_HEADER_INDEX);
        if (statusCode == 200) {
            std::vector<char> buf(16384);
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                if (outBody.size() > 8 * 1024 * 1024) break; // 8 MB safety cap
                DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(buf.size()));
                DWORD readBytes = 0;
                if (!WinHttpReadData(hRequest, buf.data(), toRead, &readBytes) || readBytes == 0) break;
                outBody.append(buf.data(), readBytes);
            }
            ok = !outBody.empty();
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

bool resolveGithubLatestTagViaRedirect(std::string& outTag, std::string& outReleaseUrl) {
    outTag.clear();
    outReleaseUrl.clear();
    HINTERNET hSession = WinHttpOpen(L"Klara-Updater/1.4",
                                     WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 7000, 7000, 7000, 7000);

    HINTERNET hConnect = WinHttpConnect(hSession, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) { WinHttpCloseHandle(hSession); return false; }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"HEAD", L"/sukibayashi/klara/releases/latest", nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD noRedir = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &noRedir, sizeof(noRedir));

    bool ok = false;
    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        wchar_t locBuf[1024] = {};
        DWORD locSize = sizeof(locBuf);
        if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
                                locBuf, &locSize, WINHTTP_NO_HEADER_INDEX)) {
            std::string loc = ConfigStore::wideToUtf8(locBuf);
            const std::string marker = "/releases/tag/";
            size_t pos = loc.find(marker);
            if (pos != std::string::npos) {
                std::string tag = loc.substr(pos + marker.size());
                while (!tag.empty() && (tag.back() == '/' || tag.back() == '\r' || tag.back() == '\n')) tag.pop_back();
                if (!tag.empty()) {
                    outTag = tag;
                    outReleaseUrl = loc;
                    ok = true;
                }
            }
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

bool AppUpdater::checkLatestRelease(const std::string& currentVersion, UpdateReleaseInfo& outInfo) {
    outInfo = {};
    std::string json;
    if (httpGetToString(L"https://api.github.com/repos/sukibayashi/klara/releases/latest", json, 6500)) {
        std::string tag;
        if (extractJsonString(json, "tag_name", tag) && !tag.empty()) {
            outInfo.tagName = tag;
            outInfo.latestVersion = (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag;
            extractJsonString(json, "html_url", outInfo.releaseUrl);
            extractJsonString(json, "body", outInfo.releaseNotes);
            if (outInfo.releaseUrl.empty()) {
                outInfo.releaseUrl = "https://github.com/sukibayashi/klara/releases/tag/" + tag;
            }

            // Look for direct Klara.exe asset download URL in release assets
            size_t searchPos = 0;
            while (true) {
                size_t pos = json.find("\"browser_download_url\"", searchPos);
                if (pos == std::string::npos) break;
                std::string dlUrl;
                if (extractJsonString(json, "browser_download_url", dlUrl, pos)) {
                    std::string low = dlUrl;
                    std::transform(low.begin(), low.end(), low.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (low.size() >= 9 && low.substr(low.size() - 9) == "klara.exe") {
                        outInfo.exeDownloadUrl = dlUrl;
                        break;
                    }
                }
                searchPos = pos + 22;
            }
            if (outInfo.exeDownloadUrl.empty()) {
                outInfo.exeDownloadUrl = "https://github.com/sukibayashi/klara/releases/download/" + tag + "/Klara.exe";
            }

            outInfo.hasUpdate = (compareVersions(outInfo.latestVersion, currentVersion) > 0);
            return true;
        }
    }

    // Zero-rate-limit fallback: HEAD https://github.com/sukibayashi/klara/releases/latest (works even on shared VPN/proxy IPs!)
    std::string tag, relUrl;
    if (!resolveGithubLatestTagViaRedirect(tag, relUrl)) {
        return false;
    }

    outInfo.tagName = tag;
    outInfo.latestVersion = (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag;
    outInfo.releaseUrl = relUrl;
    outInfo.exeDownloadUrl = "https://github.com/sukibayashi/klara/releases/download/" + tag + "/Klara.exe";

    // Fetch exact bilingual RELEASE_NOTES.md directly from raw GitHub / jsDelivr (ZERO API rate limit!)
    std::wstring wTag = ConfigStore::utf8ToWide(tag);
    std::string rawNotes;
    if (httpGetToString(L"https://raw.githubusercontent.com/sukibayashi/klara/" + wTag + L"/RELEASE_NOTES.md", rawNotes, 6000) ||
        httpGetToString(L"https://cdn.jsdelivr.net/gh/sukibayashi/klara@" + wTag + L"/RELEASE_NOTES.md", rawNotes, 6000)) {
        outInfo.releaseNotes = std::move(rawNotes);
    } else {
        outInfo.releaseNotes = "## 简体中文\n\n发现新版本 " + tag + "，点击下方按钮即可自动下载并重启更新。\n\n---\n\n## English\n\nKlara " + tag + " is ready to install. Click \"Download & Restart\" to upgrade automatically.";
    }
    outInfo.hasUpdate = (compareVersions(outInfo.latestVersion, currentVersion) > 0);
    return true;
}

bool AppUpdater::downloadExeWithProgress(const std::wstring& url,
                                         const std::wstring& destPath,
                                         std::atomic<float>& progress01,
                                         std::atomic<bool>& cancelFlag,
                                         std::wstring& outErr) {
    progress01.store(0.0f);
    std::wstring host, path;
    INTERNET_PORT port = 443;
    bool isHttps = true;
    if (!crackHttpsUrl(url, host, path, port, isHttps)) {
        outErr = L"Invalid update URL.";
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"Klara-Updater/1.4",
                                     WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) { outErr = L"WinHTTP init failed."; return false; }
    WinHttpSetTimeouts(hSession, 12000, 12000, 15000, 30000);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) { WinHttpCloseHandle(hSession); outErr = L"Connection failed."; return false; }

    DWORD flags = isHttps ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outErr = L"Request init failed.";
        return false;
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    bool ok = false;
    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD statusCode = 0;
        DWORD scSize = sizeof(statusCode);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSize, WINHTTP_NO_HEADER_INDEX);
        if (statusCode == 200) {
            wchar_t clBuf[64] = {};
            DWORD clSize = sizeof(clBuf);
            uint64_t totalLen = 0;
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                                    clBuf, &clSize, WINHTTP_NO_HEADER_INDEX)) {
                totalLen = _wcstoui64(clBuf, nullptr, 10);
            }

            std::error_code ec;
            fs::create_directories(fs::path(destPath).parent_path(), ec);
            std::ofstream out(fs::path(destPath), std::ios::binary | std::ios::trunc);
            if (out.is_open()) {
                std::vector<char> buf(32768);
                uint64_t downloaded = 0;
                bool headerChecked = false;
                bool validPe = false;
                DWORD avail = 0;
                while (!cancelFlag.load() && WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                    DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(buf.size()));
                    DWORD readBytes = 0;
                    if (!WinHttpReadData(hRequest, buf.data(), toRead, &readBytes) || readBytes == 0) break;
                    if (!headerChecked) {
                        headerChecked = true;
                        validPe = (readBytes >= 2 && buf[0] == 'M' && buf[1] == 'Z');
                        if (!validPe) break;
                    }
                    out.write(buf.data(), readBytes);
                    downloaded += readBytes;
                    if (totalLen > 0) {
                        progress01.store(std::clamp(static_cast<float>(downloaded) / static_cast<float>(totalLen), 0.0f, 0.99f));
                    }
                }
                out.close();
                if (!cancelFlag.load() && validPe && downloaded >= 150000) {
                    progress01.store(1.0f);
                    ok = true;
                } else {
                    fs::remove(destPath, ec);
                    outErr = cancelFlag.load() ? L"Cancelled." : L"Downloaded file failed PE validation.";
                }
            } else {
                outErr = L"Cannot write temporary update file.";
            }
        } else {
            outErr = L"HTTP " + std::to_wstring(statusCode);
        }
    } else {
        outErr = L"Network request failed (GitHub unreachable).";
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

bool AppUpdater::launchRestartAndApplyUpdate(const std::wstring& downloadedExePath, DWORD currentPid) {
    wchar_t curExe[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, curExe, MAX_PATH)) return false;

    wchar_t tmpDir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmpDir);
    fs::path scriptPath = fs::path(tmpDir) / L"klara_self_update.ps1";

    // Clean atomic updater: waits for old PID to exit, swaps Klara.exe, restarts new Klara.exe, cleans up!
    std::wstring ps =
        L"$oldPid = " + std::to_wstring(currentPid) + L"\r\n"
        L"$src = '" + downloadedExePath + L"'\r\n"
        L"$dst = '" + std::wstring(curExe) + L"'\r\n"
        L"for ($i = 0; $i -lt 40; $i++) {\r\n"
        L"  if (-not (Get-Process -Id $oldPid -ErrorAction SilentlyContinue)) { break }\r\n"
        L"  Start-Sleep -Milliseconds 150\r\n"
        L"}\r\n"
        L"Start-Sleep -Milliseconds 250\r\n"
        L"for ($j = 0; $j -lt 15; $j++) {\r\n"
        L"  try {\r\n"
        L"    Copy-Item -LiteralPath $src -Destination $dst -Force -ErrorAction Stop\r\n"
        L"    break\r\n"
        L"  } catch { Start-Sleep -Milliseconds 250 }\r\n"
        L"}\r\n"
        L"Start-Process -FilePath $dst\r\n"
        L"Remove-Item -LiteralPath $src -Force -ErrorAction SilentlyContinue\r\n"
        L"Remove-Item -LiteralPath $MyInvocation.MyCommand.Path -Force -ErrorAction SilentlyContinue\r\n";

    {
        // Write UTF-8 with BOM so Windows PowerShell 5.1 reads any CJK paths safely!
        std::string utf8 = ConfigStore::wideToUtf8(ps);
        std::ofstream out(scriptPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        const unsigned char bom[3] = {0xEF, 0xBB, 0xBF};
        out.write(reinterpret_cast<const char*>(bom), 3);
        out.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
    }

    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + scriptPath.wstring() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace klara
