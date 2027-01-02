#include "klara_apo_installer.h"
#include "app_config.h"
#include "i18n.h"
#include "updater.h"
#include "wasapi_router.h"
#include "../apo/klara_apo_common.h"

#include <windows.h>
#include <aclapi.h>
#include <audioenginebaseapo.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <sddl.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace klara {

namespace fs = std::filesystem;

namespace {

constexpr const wchar_t* kRenderRegBase =
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render\\";

// Property value names inside FxProperties
constexpr const wchar_t* kPropLfx           = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},1";
constexpr const wchar_t* kPropGfx           = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},2";
constexpr const wchar_t* kPropSfx           = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},5";
constexpr const wchar_t* kPropMfx           = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},6";
constexpr const wchar_t* kPropEfx           = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},7";
constexpr const wchar_t* kPropCompositeEfx  = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},15";
constexpr const wchar_t* kPropEfxModes      = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b},7";
constexpr const wchar_t* kPropDisableSysFx  = L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";

bool iequalsW(const std::wstring& a, const std::wstring& b) {
    return ConfigStore::toLower(a) == ConfigStore::toLower(b);
}

bool containsClsidCaseInsensitive(const std::wstring& haystack, const wchar_t* needle) {
    return ConfigStore::toLower(haystack).find(ConfigStore::toLower(needle)) != std::wstring::npos;
}

std::vector<std::wstring> readRegMultiSz(HKEY hKey, const wchar_t* valName) {
    std::vector<std::wstring> out;
    DWORD type = 0;
    DWORD bytes = 0;
    if (RegQueryValueExW(hKey, valName, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS || bytes == 0) {
        return out;
    }
    if (type == REG_SZ || type == REG_EXPAND_SZ) {
        std::wstring s(bytes / sizeof(wchar_t), L'\0');
        if (RegQueryValueExW(hKey, valName, nullptr, &type, reinterpret_cast<LPBYTE>(s.data()), &bytes) == ERROR_SUCCESS) {
            while (!s.empty() && s.back() == L'\0') s.pop_back();
            if (!s.empty()) out.push_back(s);
        }
        return out;
    }
    if (type == REG_MULTI_SZ) {
        std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 2, L'\0');
        if (RegQueryValueExW(hKey, valName, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &bytes) == ERROR_SUCCESS) {
            const wchar_t* p = buf.data();
            while (*p) {
                std::wstring item(p);
                if (!item.empty()) out.push_back(item);
                p += item.size() + 1;
            }
        }
    }
    return out;
}

bool writeRegSz(HKEY hKey, const wchar_t* valName, const std::wstring& val) {
    return RegSetValueExW(
        hKey, valName, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(val.c_str()),
        static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool writeRegMultiSz(HKEY hKey, const wchar_t* valName, const std::vector<std::wstring>& items) {
    std::vector<wchar_t> buf;
    for (const auto& s : items) {
        buf.insert(buf.end(), s.begin(), s.end());
        buf.push_back(L'\0');
    }
    buf.push_back(L'\0');
    if (buf.size() == 1) buf.push_back(L'\0');
    return RegSetValueExW(
        hKey, valName, 0, REG_MULTI_SZ,
        reinterpret_cast<const BYTE*>(buf.data()),
        static_cast<DWORD>(buf.size() * sizeof(wchar_t))) == ERROR_SUCCESS;
}

EndpointApoState detectEndpointState(const std::wstring& guid) {
    std::wstring fxPath = std::wstring(kRenderRegBase) + guid + L"\\FxProperties";
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return EndpointApoState::NoneOrOem;
    }

    auto checkVals = [&](const wchar_t* prop) -> std::wstring {
        auto list = readRegMultiSz(hKey, prop);
        std::wstring joined;
        for (const auto& s : list) joined += s + L" ";
        return joined;
    };

    std::wstring allFx = checkVals(kPropEfx) + checkVals(kPropCompositeEfx) +
                         checkVals(kPropLfx) + checkVals(kPropGfx) +
                         checkVals(kPropSfx) + checkVals(kPropMfx);
    RegCloseKey(hKey);

    if (containsClsidCaseInsensitive(allFx, klara_apo::kClsidStr)) {
        return EndpointApoState::KlaraInstalled;
    }
    if (containsClsidCaseInsensitive(allFx, klara_apo::kEapoPreMixClsid) ||
        containsClsidCaseInsensitive(allFx, klara_apo::kEapoPostMixClsid)) {
        return EndpointApoState::EqualizerApoInstalled;
    }
    return EndpointApoState::NoneOrOem;
}

bool enablePrivilege(const wchar_t* privName) {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) {
        return false;
    }
    LUID luid{};
    bool ok = false;
    if (LookupPrivilegeValueW(nullptr, privName, &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = (AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr) != FALSE) &&
             (GetLastError() == ERROR_SUCCESS);
    }
    CloseHandle(hToken);
    return ok;
}

std::wstring formatWinErr(DWORD err) {
    wchar_t* msgBuf = nullptr;
    DWORD len = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, err, MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
        reinterpret_cast<LPWSTR>(&msgBuf), 0, nullptr);
    std::wstring out;
    if (len > 0 && msgBuf) {
        out.assign(msgBuf, len);
        LocalFree(msgBuf);
        while (!out.empty() && (out.back() == L'\r' || out.back() == L'\n' || out.back() == L' ')) {
            out.pop_back();
        }
    }
    return out.empty() ? (L"err=" + std::to_wstring(err)) : (L"err=" + std::to_wstring(err) + L" (" + out + L")");
}

std::wstring queryRealWindowsVersion() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOEXW*);
    OSVERSIONINFOEXW osi{};
    osi.dwOSVersionInfoSize = sizeof(osi);
    HMODULE hNt = GetModuleHandleW(L"ntdll.dll");
    if (hNt) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(hNt, "RtlGetVersion"));
        if (fn && fn(&osi) == 0) {
            const wchar_t* osName = (osi.dwMajorVersion >= 10 && osi.dwBuildNumber >= 22000) ? L"Windows 11" : L"Windows 10";
            std::wostringstream ss;
            ss << osName << L" " << osi.dwMajorVersion << L"." << osi.dwMinorVersion
               << L" Build " << osi.dwBuildNumber;
            return ss.str();
        }
    }
    return L"Windows (unknown build)";
}

std::wstring queryEndpointFriendlyNameFromReg(const std::wstring& endpointGuid) {
    std::wstring propPath = std::wstring(kRenderRegBase) + endpointGuid + L"\\Properties";
    HKEY hProp = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, propPath.c_str(), 0, KEY_READ, &hProp) != ERROR_SUCCESS) {
        return L"(unknown device)";
    }
    auto devDesc = readRegMultiSz(hProp, L"{a45c254e-df1c-4efd-8020-67d146a850e0},2");
    auto ifaceName = readRegMultiSz(hProp, L"{b3f8fa53-0004-438e-9003-51a46e139bfc},6");
    RegCloseKey(hProp);
    std::wstring d = devDesc.empty() ? L"" : devDesc[0];
    std::wstring i = ifaceName.empty() ? L"" : ifaceName[0];
    if (!d.empty() && !i.empty()) return d + L" (" + i + L")";
    if (!d.empty()) return d;
    if (!i.empty()) return i;
    return L"(unnamed endpoint)";
}

std::wstring queryKeyOwnerName(HKEY hKey) {
    PSID ownerSid = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetSecurityInfo(hKey, SE_REGISTRY_KEY, OWNER_SECURITY_INFORMATION,
                        &ownerSid, nullptr, nullptr, nullptr, &sd) != ERROR_SUCCESS) {
        return L"(unknown)";
    }
    std::wstring out = L"(sid)";
    if (ownerSid) {
        wchar_t name[128] = {}, dom[128] = {};
        DWORD cchName = 128, cchDom = 128;
        SID_NAME_USE use{};
        if (LookupAccountSidW(nullptr, ownerSid, name, &cchName, dom, &cchDom, &use)) {
            out = (dom[0] ? (std::wstring(dom) + L"\\") : L"") + name;
        } else {
            LPWSTR sidStr = nullptr;
            if (ConvertSidToStringSidW(ownerSid, &sidStr) && sidStr) {
                out = sidStr;
                LocalFree(sidStr);
            }
        }
    }
    if (sd) LocalFree(sd);
    return out;
}

void writeLogHeader(std::wostringstream& log, const wchar_t* opName, const std::wstring& targetGuid) {
    std::time_t now = std::time(nullptr);
    std::tm tmLocal{};
    localtime_s(&tmLocal, &now);
    log << L"=== Klara Engine " << opName << L" Log ===\n";
    log << L"Timestamp: " << std::put_time(&tmLocal, L"%Y-%m-%d %H:%M:%S")
        << L" | Klara v" << ConfigStore::utf8ToWide(AppUpdater::kCurrentVersion) << L" (x64)\n";
    log << L"OS: " << queryRealWindowsVersion() << L" | Elevated=" << (KlaraApoInstaller::isProcessElevated() ? 1 : 0) << L"\n";
    bool pTake = enablePrivilege(SE_TAKE_OWNERSHIP_NAME);
    bool pRest = enablePrivilege(SE_RESTORE_NAME);
    bool pBack = enablePrivilege(SE_BACKUP_NAME);
    log << L"Privileges: SeTakeOwnership=" << (pTake ? 1 : 0)
        << L", SeRestore=" << (pRest ? 1 : 0)
        << L", SeBackup=" << (pBack ? 1 : 0) << L"\n";
    if (!targetGuid.empty() && !iequalsW(targetGuid, L"all")) {
        log << L"Target Endpoint: " << targetGuid << L" | Name: " << queryEndpointFriendlyNameFromReg(targetGuid) << L"\n";
    } else {
        log << L"Target Endpoint: " << targetGuid << L"\n";
    }
}

void rotateAndSaveInstallLog(const std::wstring& content) {
    std::error_code ec;
    fs::path curLog = fs::path(klara_apo::kProgramDataDir) / L"install.log";
    fs::path prevLog = fs::path(klara_apo::kProgramDataDir) / L"install_prev.log";
    if (fs::exists(curLog, ec)) {
        fs::copy_file(curLog, prevLog, fs::copy_options::overwrite_existing, ec);
    }
    std::ofstream lf(curLog, std::ios::binary | std::ios::trunc);
    if (lf.is_open()) lf << ConfigStore::wideToUtf8(content);
}

// Take ownership of a TrustedInstaller/SYSTEM-owned registry key and grant BUILTIN\Administrators full access.
// Uses REG_OPTION_BACKUP_RESTORE (activating SE_RESTORE/SE_BACKUP) + SET_ACCESS + strips any explicit DENY ACEs.
bool takeRegistryKeyOwnership(HKEY root, const std::wstring& subKey, std::wostringstream* log = nullptr) {
    enablePrivilege(SE_TAKE_OWNERSHIP_NAME);
    enablePrivilege(SE_RESTORE_NAME);
    enablePrivilege(SE_BACKUP_NAME);

    SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
    PSID adminSid = nullptr;
    if (!AllocateAndInitializeSid(&ntAuth, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                  0, 0, 0, 0, 0, 0, &adminSid)) {
        return false;
    }

    bool ownerOk = false;
    HKEY hOwner = nullptr;
    LONG rcOwnerOpen = RegCreateKeyExW(
        root, subKey.c_str(), 0, nullptr, REG_OPTION_BACKUP_RESTORE,
        WRITE_OWNER | READ_CONTROL, nullptr, &hOwner, nullptr);
    if (rcOwnerOpen != ERROR_SUCCESS) {
        rcOwnerOpen = RegCreateKeyExW(
            root, subKey.c_str(), 0, nullptr, REG_OPTION_BACKUP_RESTORE,
            WRITE_OWNER, nullptr, &hOwner, nullptr);
    }
    if (rcOwnerOpen != ERROR_SUCCESS) {
        rcOwnerOpen = RegOpenKeyExW(root, subKey.c_str(), 0, WRITE_OWNER, &hOwner);
    }
    if (rcOwnerOpen == ERROR_SUCCESS && hOwner) {
        if (log) {
            *log << L"  ACL[" << subKey.substr(subKey.find_last_of(L'\\') + 1) << L"] prevOwner=" << queryKeyOwnerName(hOwner);
        }
        DWORD rcSetOwner = SetSecurityInfo(
            hOwner, SE_REGISTRY_KEY, OWNER_SECURITY_INFORMATION,
            adminSid, nullptr, nullptr, nullptr);
        ownerOk = (rcSetOwner == ERROR_SUCCESS);
        if (log) {
            *log << L", setOwner=" << (ownerOk ? L"OK" : formatWinErr(rcSetOwner)) << L"\n";
        }
        RegCloseKey(hOwner);
    } else if (log) {
        *log << L"  ACL[" << subKey.substr(subKey.find_last_of(L'\\') + 1) << L"] open(WRITE_OWNER) failed: "
             << formatWinErr(static_cast<DWORD>(rcOwnerOpen)) << L"\n";
    }

    bool daclOk = false;
    HKEY hDacl = nullptr;
    LONG rcDaclOpen = RegCreateKeyExW(
        root, subKey.c_str(), 0, nullptr, REG_OPTION_BACKUP_RESTORE,
        READ_CONTROL | WRITE_DAC, nullptr, &hDacl, nullptr);
    if (rcDaclOpen != ERROR_SUCCESS) {
        rcDaclOpen = RegOpenKeyExW(root, subKey.c_str(), 0, READ_CONTROL | WRITE_DAC, &hDacl);
    }
    if (rcDaclOpen == ERROR_SUCCESS && hDacl) {
        PACL oldDacl = nullptr;
        PSECURITY_DESCRIPTOR sd = nullptr;
        DWORD rcGetSec = GetSecurityInfo(
            hDacl, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION,
            nullptr, nullptr, &oldDacl, nullptr, &sd);
        if (rcGetSec == ERROR_SUCCESS) {
            // Strip any explicit ACCESS_DENIED ACE targeting Administrators or Everyone before granting SET_ACCESS
            PSID everyoneSid = nullptr;
            ConvertStringSidToSidW(L"S-1-1-0", &everyoneSid);
            if (oldDacl) {
                ACL_SIZE_INFORMATION asi{};
                if (GetAclInformation(oldDacl, &asi, sizeof(asi), AclSizeInformation)) {
                    for (int i = static_cast<int>(asi.AceCount) - 1; i >= 0; --i) {
                        void* acePtr = nullptr;
                        if (GetAce(oldDacl, static_cast<DWORD>(i), &acePtr) && acePtr) {
                            auto* hdr = reinterpret_cast<PACE_HEADER>(acePtr);
                            if (hdr->AceType == ACCESS_DENIED_ACE_TYPE) {
                                auto* denied = reinterpret_cast<PACCESS_DENIED_ACE>(acePtr);
                                PSID aceSid = reinterpret_cast<PSID>(&denied->SidStart);
                                if (EqualSid(aceSid, adminSid) || (everyoneSid && EqualSid(aceSid, everyoneSid))) {
                                    DeleteAce(oldDacl, static_cast<DWORD>(i));
                                }
                            }
                        }
                    }
                }
            }
            if (everyoneSid) LocalFree(everyoneSid);

            EXPLICIT_ACCESSW ea{};
            ea.grfAccessPermissions = KEY_ALL_ACCESS;
            ea.grfAccessMode = SET_ACCESS;
            ea.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
            ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
            ea.Trustee.TrusteeType = TRUSTEE_IS_GROUP;
            ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(adminSid);

            PACL newDacl = nullptr;
            DWORD rcAcl = SetEntriesInAclW(1, &ea, oldDacl, &newDacl);
            if (rcAcl == ERROR_SUCCESS && newDacl) {
                DWORD rcSetDacl = SetSecurityInfo(
                    hDacl, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION,
                    nullptr, nullptr, newDacl, nullptr);
                daclOk = (rcSetDacl == ERROR_SUCCESS);
                if (log && !daclOk) {
                    *log << L"  ACL setDacl failed: " << formatWinErr(rcSetDacl) << L"\n";
                }
                LocalFree(newDacl);
            } else if (log) {
                *log << L"  ACL SetEntriesInAcl failed: " << formatWinErr(rcAcl) << L"\n";
            }
            if (sd) LocalFree(sd);
        } else if (log) {
            *log << L"  ACL GetSecurityInfo failed: " << formatWinErr(rcGetSec) << L"\n";
        }
        RegCloseKey(hDacl);
    } else if (log) {
        *log << L"  ACL open(WRITE_DAC) failed: " << formatWinErr(static_cast<DWORD>(rcDaclOpen)) << L"\n";
    }

    FreeSid(adminSid);
    return ownerOk && daclOk;
}

// Resilient least-privilege opener for MMDevices\...\FxProperties (shared by Install & Uninstall).
// 1) Try direct KEY_READ|KEY_WRITE; 2) Take ownership/DACL with REG_OPTION_BACKUP_RESTORE;
// 3) Fallback direct REG_OPTION_BACKUP_RESTORE open (bypasses stubborn OEM/Win11 DACLs).
LONG openFxPropertiesForEdit(const std::wstring& epKeyPath,
                             const std::wstring& fxKeyPath,
                             bool createIfMissing,
                             HKEY& outKey,
                             std::wostringstream& log) {
    outKey = nullptr;
    constexpr REGSAM kDesired = KEY_READ | KEY_WRITE;
    auto tryOpen = [&](DWORD options) -> LONG {
        if (createIfMissing || options == REG_OPTION_BACKUP_RESTORE) {
            return RegCreateKeyExW(HKEY_LOCAL_MACHINE, fxKeyPath.c_str(), 0, nullptr, options, kDesired, nullptr, &outKey, nullptr);
        }
        return RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxKeyPath.c_str(), 0, kDesired, &outKey);
    };

    LONG rc = tryOpen(0);
    if (rc == ERROR_SUCCESS && outKey) return ERROR_SUCCESS;

    log << L"FxProperties direct open failed (" << formatWinErr(static_cast<DWORD>(rc)) << L"), taking ownership...\n";
    takeRegistryKeyOwnership(HKEY_LOCAL_MACHINE, epKeyPath, &log);
    takeRegistryKeyOwnership(HKEY_LOCAL_MACHINE, fxKeyPath, &log);

    rc = tryOpen(0);
    if (rc == ERROR_SUCCESS && outKey) return ERROR_SUCCESS;

    log << L"FxProperties post-ACL open failed (" << formatWinErr(static_cast<DWORD>(rc))
        << L"), trying REG_OPTION_BACKUP_RESTORE...\n";
    rc = tryOpen(REG_OPTION_BACKUP_RESTORE);
    if (rc == ERROR_SUCCESS && outKey) {
        log << L"FxProperties opened cleanly via REG_OPTION_BACKUP_RESTORE.\n";
        return ERROR_SUCCESS;
    }

    log << L"ERROR: Failed to open FxProperties (" << formatWinErr(static_cast<DWORD>(rc)) << L")\n";
    if (rc == ERROR_ACCESS_DENIED) {
        log << L"Hint: Access was still denied even with SE_RESTORE/REG_OPTION_BACKUP_RESTORE. "
            << L"This usually indicates a third-party security/HIPS driver (e.g., 360/Huorong/antivirus registry shield) "
            << L"blocking writes to HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices.\n";
    }
    return rc;
}

// Configure C:\ProgramData\Klara permissions so:
// - BUILTIN\Users can read/write live_eq.txt without Admin
// - NT AUTHORITY\LOCAL SERVICE (audiodg.exe) can load KlaraAPO.dll, read live_eq.txt, write apo_status.txt
// - ALL APPLICATION PACKAGES (S-1-15-2-1) can read/execute KlaraAPO.dll (required by Win10/11 APO host)
bool configureProgramDataPermissions(const std::wstring& dirPath) {
    PSID sidUsers = nullptr;
    PSID sidLocalService = nullptr;
    PSID sidAppPackages = nullptr;
    PSID sidAdmins = nullptr;

    ConvertStringSidToSidW(L"S-1-5-32-545", &sidUsers);        // BUILTIN\Users
    ConvertStringSidToSidW(L"S-1-5-19", &sidLocalService);     // NT AUTHORITY\LOCAL SERVICE
    ConvertStringSidToSidW(L"S-1-15-2-1", &sidAppPackages);    // ALL APPLICATION PACKAGES
    ConvertStringSidToSidW(L"S-1-5-32-544", &sidAdmins);       // BUILTIN\Administrators

    EXPLICIT_ACCESSW eas[4]{};
    int count = 0;

    auto addAce = [&](PSID sid, DWORD perms) {
        if (!sid) return;
        EXPLICIT_ACCESSW& ea = eas[count++];
        ea.grfAccessPermissions = perms;
        ea.grfAccessMode = GRANT_ACCESS;
        ea.grfInheritance = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
        ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        ea.Trustee.TrusteeType = TRUSTEE_IS_UNKNOWN;
        ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(sid);
    };

    addAce(sidAdmins, FILE_ALL_ACCESS);
    addAce(sidUsers, FILE_GENERIC_READ | FILE_GENERIC_WRITE | FILE_GENERIC_EXECUTE | DELETE);
    addAce(sidLocalService, FILE_GENERIC_READ | FILE_GENERIC_WRITE | FILE_GENERIC_EXECUTE | DELETE);
    addAce(sidAppPackages, FILE_GENERIC_READ | FILE_GENERIC_EXECUTE);

    PACL newDacl = nullptr;
    bool ok = false;
    if (count > 0 && SetEntriesInAclW(count, eas, nullptr, &newDacl) == ERROR_SUCCESS) {
        std::wstring mutablePath = dirPath;
        DWORD rc = SetNamedSecurityInfoW(
            mutablePath.data(), SE_FILE_OBJECT,
            DACL_SECURITY_INFORMATION, nullptr, nullptr, newDacl, nullptr);
        ok = (rc == ERROR_SUCCESS);
        LocalFree(newDacl);
    }

    if (sidUsers) LocalFree(sidUsers);
    if (sidLocalService) LocalFree(sidLocalService);
    if (sidAppPackages) LocalFree(sidAppPackages);
    if (sidAdmins) LocalFree(sidAdmins);
    return ok;
}

bool backupFxProperties(HKEY hFxKey, const std::wstring& backupFile) {
    if (fs::exists(backupFile)) {
        return true; // Never overwrite original pre-Klara backup!
    }

    DWORD valCount = 0, maxNameLen = 0, maxDataLen = 0;
    if (RegQueryInfoKeyW(hFxKey, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                         &valCount, &maxNameLen, &maxDataLen, nullptr, nullptr) != ERROR_SUCCESS) {
        return false;
    }

    std::ofstream out(backupFile, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    const char magic[4] = {'K', 'A', 'P', 'O'};
    const uint32_t ver = 1;
    out.write(magic, 4);
    out.write(reinterpret_cast<const char*>(&ver), sizeof(ver));

    struct SavedVal {
        std::wstring name;
        DWORD type = 0;
        std::vector<BYTE> data;
    };
    std::vector<SavedVal> entries;

    std::vector<wchar_t> nameBuf(maxNameLen + 2);
    std::vector<BYTE> dataBuf(maxDataLen + 4);
    for (DWORD i = 0; i < valCount; ++i) {
        DWORD nLen = static_cast<DWORD>(nameBuf.size());
        DWORD dLen = static_cast<DWORD>(dataBuf.size());
        DWORD type = 0;
        if (RegEnumValueW(hFxKey, i, nameBuf.data(), &nLen, nullptr, &type, dataBuf.data(), &dLen) == ERROR_SUCCESS) {
            SavedVal sv;
            sv.name.assign(nameBuf.data(), nLen);
            sv.type = type;
            sv.data.assign(dataBuf.begin(), dataBuf.begin() + dLen);
            entries.push_back(std::move(sv));
        }
    }

    uint32_t count = static_cast<uint32_t>(entries.size());
    out.write(reinterpret_cast<const char*>(&count), sizeof(count));
    for (const auto& sv : entries) {
        uint32_t nChars = static_cast<uint32_t>(sv.name.size());
        uint32_t dBytes = static_cast<uint32_t>(sv.data.size());
        out.write(reinterpret_cast<const char*>(&nChars), sizeof(nChars));
        if (nChars > 0) out.write(reinterpret_cast<const char*>(sv.name.data()), nChars * sizeof(wchar_t));
        out.write(reinterpret_cast<const char*>(&sv.type), sizeof(sv.type));
        out.write(reinterpret_cast<const char*>(&dBytes), sizeof(dBytes));
        if (dBytes > 0) out.write(reinterpret_cast<const char*>(sv.data.data()), dBytes);
    }
    return out.good();
}

bool restoreFxProperties(HKEY hFxKey, const std::wstring& backupFile) {
    std::ifstream in(backupFile, std::ios::binary);
    if (!in.is_open()) return false;

    char magic[4] = {};
    uint32_t ver = 0, count = 0;
    in.read(magic, 4);
    in.read(reinterpret_cast<char*>(&ver), sizeof(ver));
    in.read(reinterpret_cast<char*>(&count), sizeof(count));
    if (!in.good() || std::memcmp(magic, "KAPO", 4) != 0 || ver != 1 || count > 2048) {
        return false;
    }

    // Clear all current values first
    DWORD valCount = 0, maxNameLen = 0;
    if (RegQueryInfoKeyW(hFxKey, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                         &valCount, &maxNameLen, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        std::vector<std::wstring> toDelete;
        std::vector<wchar_t> nameBuf(maxNameLen + 2);
        for (DWORD i = 0; i < valCount; ++i) {
            DWORD nLen = static_cast<DWORD>(nameBuf.size());
            if (RegEnumValueW(hFxKey, i, nameBuf.data(), &nLen, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
                toDelete.emplace_back(nameBuf.data(), nLen);
            }
        }
        for (const auto& n : toDelete) {
            RegDeleteValueW(hFxKey, n.c_str());
        }
    }

    for (uint32_t i = 0; i < count; ++i) {
        uint32_t nChars = 0, dBytes = 0;
        DWORD type = 0;
        in.read(reinterpret_cast<char*>(&nChars), sizeof(nChars));
        std::wstring name(nChars, L'\0');
        if (nChars > 0) in.read(reinterpret_cast<char*>(name.data()), nChars * sizeof(wchar_t));
        in.read(reinterpret_cast<char*>(&type), sizeof(type));
        in.read(reinterpret_cast<char*>(&dBytes), sizeof(dBytes));
        std::vector<BYTE> data(dBytes);
        if (dBytes > 0) in.read(reinterpret_cast<char*>(data.data()), dBytes);
        if (!in.good()) return false;

        RegSetValueExW(hFxKey, name.c_str(), 0, type,
                       data.empty() ? nullptr : data.data(), dBytes);
    }
    return true;
}

struct AudioServiceRestartContext {
    std::vector<std::wstring> stoppedDependents;
};

bool stopSingleService(SC_HANDLE scm, const wchar_t* svcName, int maxWaitMs = 8000) {
    SC_HANDLE svc = OpenServiceW(scm, svcName, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!svc) return false;
    SERVICE_STATUS_PROCESS ssp{};
    DWORD needed = 0;
    bool stopped = false;
    if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed)) {
        if (ssp.dwCurrentState == SERVICE_STOPPED) {
            stopped = true;
        } else {
            SERVICE_STATUS st{};
            ControlService(svc, SERVICE_CONTROL_STOP, &st);
            const int loops = maxWaitMs / 150;
            for (int i = 0; i < loops; ++i) {
                Sleep(150);
                if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed) &&
                    ssp.dwCurrentState == SERVICE_STOPPED) {
                    stopped = true;
                    break;
                }
            }
        }
    }
    CloseServiceHandle(svc);
    return stopped;
}

bool startSingleService(SC_HANDLE scm, const wchar_t* svcName, int maxWaitMs = 8000) {
    SC_HANDLE svc = OpenServiceW(scm, svcName, SERVICE_START | SERVICE_QUERY_STATUS);
    if (!svc) return false;
    StartServiceW(svc, 0, nullptr);
    SERVICE_STATUS_PROCESS ssp{};
    DWORD needed = 0;
    bool running = false;
    const int loops = maxWaitMs / 150;
    for (int i = 0; i < loops; ++i) {
        Sleep(150);
        if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed) &&
            ssp.dwCurrentState == SERVICE_RUNNING) {
            running = true;
            break;
        }
    }
    CloseServiceHandle(svc);
    return running;
}

bool stopAudioService(AudioServiceRestartContext& ctx, std::wostringstream& log) {
    ctx.stoppedDependents.clear();
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE);
    if (!scm) {
        log << L"WARN: OpenSCManagerW failed err=" << GetLastError() << L"\n";
        return false;
    }

    SC_HANDLE svc = OpenServiceW(scm, L"Audiosrv", SERVICE_STOP | SERVICE_QUERY_STATUS | SERVICE_ENUMERATE_DEPENDENTS);
    if (!svc) {
        log << L"WARN: OpenService(Audiosrv) failed err=" << GetLastError() << L"\n";
        CloseServiceHandle(scm);
        return false;
    }

    // Stop all running dependent services (e.g. RtkAudioUniversalService, AarSvc_*)
    // so ControlService(Audiosrv, STOP) succeeds instead of ERROR_DEPENDENT_SERVICES_RUNNING!
    DWORD bytesNeeded = 0;
    DWORD svcCount = 0;
    EnumDependentServicesW(svc, SERVICE_ACTIVE, nullptr, 0, &bytesNeeded, &svcCount);
    if (bytesNeeded > 0) {
        std::vector<BYTE> buf(bytesNeeded);
        auto* deps = reinterpret_cast<LPENUM_SERVICE_STATUSW>(buf.data());
        if (EnumDependentServicesW(svc, SERVICE_ACTIVE, deps, bytesNeeded, &bytesNeeded, &svcCount)) {
            for (DWORD i = 0; i < svcCount; ++i) {
                std::wstring depName = deps[i].lpServiceName;
                log << L"Stopping dependent service: " << depName << L"\n";
                if (stopSingleService(scm, depName.c_str(), 5000)) {
                    ctx.stoppedDependents.push_back(depName);
                }
            }
        }
    }
    CloseServiceHandle(svc);

    bool stopped = stopSingleService(scm, L"Audiosrv", 8000);
    log << L"Audiosrv stopped=" << (stopped ? 1 : 0) << L"\n";
    CloseServiceHandle(scm);

    Sleep(350);
    return stopped;
}

bool startAudioService(const AudioServiceRestartContext& ctx, std::wostringstream& log) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    bool running = startSingleService(scm, L"Audiosrv", 8000);
    log << L"Audiosrv started=" << (running ? 1 : 0) << L"\n";
    for (const auto& dep : ctx.stoppedDependents) {
        startSingleService(scm, dep.c_str(), 3000);
    }
    CloseServiceHandle(scm);
    return running;
}

bool registerOneKlaraClsid(const CLSID& clsid, const wchar_t* clsidStr, const wchar_t* friendlyName, const std::wstring& dllPath) {
    std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + clsidStr;
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, clsidKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    writeRegSz(hKey, nullptr, friendlyName);

    HKEY hInproc = nullptr;
    if (RegCreateKeyExW(hKey, L"InprocServer32", 0, nullptr, 0, KEY_WRITE, nullptr, &hInproc, nullptr) != ERROR_SUCCESS) {
        RegCloseKey(hKey);
        return false;
    }
    writeRegSz(hInproc, nullptr, dllPath);
    writeRegSz(hInproc, L"ThreadingModel", L"Both");
    RegCloseKey(hInproc);
    RegCloseKey(hKey);

    // Call official Windows Audio Engine RegisterAPO() (exact same API Equalizer APO uses!)
    APO_REG_PROPERTIES reg{};
    reg.clsid = clsid;
    reg.Flags = static_cast<APO_FLAG>(APO_FLAG_INPLACE | APO_FLAG_FRAMESPERSECOND_MUST_MATCH | APO_FLAG_BITSPERSAMPLE_MUST_MATCH);
    wcscpy_s(reg.szFriendlyName, friendlyName);
    wcscpy_s(reg.szCopyrightInfo, klara_apo::kCopyright);
    reg.u32MajorVersion = 1;
    reg.u32MinorVersion = 0;
    reg.u32MinInputConnections = 1;
    reg.u32MaxInputConnections = 1;
    reg.u32MinOutputConnections = 1;
    reg.u32MaxOutputConnections = 1;
    reg.u32MaxInstances = 0xFFFFFFFF;
    reg.u32NumAPOInterfaces = 1;
    reg.iidAPOInterfaceList[0] = __uuidof(IAudioProcessingObject);
    HRESULT hr = RegisterAPO(&reg);
    return SUCCEEDED(hr);
}

bool registerKlaraApoComAndAudioEngine(const std::wstring& dllPath) {
    bool ok1 = registerOneKlaraClsid(klara_apo::CLSID_KlaraAPO, klara_apo::kClsidStr, klara_apo::kFriendlyName, dllPath);
    bool ok2 = registerOneKlaraClsid(klara_apo::CLSID_KlaraAPO_PreMix, klara_apo::kPreMixClsidStr, klara_apo::kPreMixFriendlyName, dllPath);
    return ok1 && ok2;
}

void unregisterKlaraApoComAndAudioEngine() {
    UnregisterAPO(klara_apo::CLSID_KlaraAPO);
    UnregisterAPO(klara_apo::CLSID_KlaraAPO_PreMix);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + klara_apo::kClsidStr).c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + klara_apo::kPreMixClsidStr).c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\") + klara_apo::kClsidStr).c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\") + klara_apo::kPreMixClsidStr).c_str());
}

} // namespace

std::wstring KlaraApoInstaller::extractEndpointGuid(const std::wstring& fullDeviceId) {
    // Device ID looks like "{0.0.0.00000000}.{9428828b-806d-447d-bbbb-5c811528d5c9}"
    size_t dot = fullDeviceId.rfind(L".{");
    if (dot != std::wstring::npos) {
        return fullDeviceId.substr(dot + 1);
    }
    if (!fullDeviceId.empty() && fullDeviceId.front() == L'{') {
        return fullDeviceId;
    }
    return {};
}

std::vector<RenderEndpointInfo> KlaraApoInstaller::enumerateRenderEndpoints() {
    std::vector<RenderEndpointInfo> result;

    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
    if (FAILED(hr) || !enumerator) return result;

    std::wstring defaultId;
    IMMDevice* defDev = nullptr;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &defDev)) && defDev) {
        LPWSTR idStr = nullptr;
        if (SUCCEEDED(defDev->GetId(&idStr)) && idStr) {
            defaultId = idStr;
            CoTaskMemFree(idStr);
        }
        defDev->Release();
    }

    IMMDeviceCollection* col = nullptr;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
        UINT count = 0;
        col->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* dev = nullptr;
            if (FAILED(col->Item(i, &dev)) || !dev) continue;

            RenderEndpointInfo info;
            LPWSTR idStr = nullptr;
            if (SUCCEEDED(dev->GetId(&idStr)) && idStr) {
                info.fullId = idStr;
                info.guid = extractEndpointGuid(info.fullId);
                info.isDefault = iequalsW(info.fullId, defaultId);
                CoTaskMemFree(idStr);
            }

            IPropertyStore* store = nullptr;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store)) && store) {
                PROPVARIANT pv;
                PropVariantInit(&pv);
                if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
                    info.friendlyName = pv.pwszVal;
                }
                PropVariantClear(&pv);
                store->Release();
            }

            if (!info.guid.empty()) {
                info.apoState = detectEndpointState(info.guid);
                result.push_back(std::move(info));
            }
            dev->Release();
        }
        col->Release();
    }
    enumerator->Release();

    // Put default playback device first
    std::stable_sort(result.begin(), result.end(), [](const RenderEndpointInfo& a, const RenderEndpointInfo& b) {
        if (a.isDefault != b.isDefault) return a.isDefault > b.isDefault;
        return a.friendlyName < b.friendlyName;
    });
    return result;
}

KlaraApoLiveStatus KlaraApoInstaller::queryStatus() {
    KlaraApoLiveStatus st{};

    // 1. Check COM registration
    std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + klara_apo::kClsidStr + L"\\InprocServer32";
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, clsidKey.c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        std::error_code ec;
        st.dllRegistered = fs::exists(klara_apo::kInstalledDllPath, ec) ||
                           fs::exists(klara_apo::kLegacyInstalledDllPath, ec);
        RegCloseKey(hKey);
    }

    // 2. Check if any active render endpoint has KlaraAPO attached
    auto endpoints = enumerateRenderEndpoints();
    for (const auto& ep : endpoints) {
        if (ep.apoState == EndpointApoState::KlaraInstalled) {
            st.anyEndpointInstalled = true;
            break;
        }
    }

    // 3. Read live heartbeat written by KlaraAPO.dll inside audiodg.exe
    std::ifstream in(klara_apo::kStatusPath);
    if (in.is_open()) {
        std::string line;
        int active = 0;
        DWORD apoPid = 0;
        while (std::getline(in, line)) {
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            try {
                if (k == "active") active = std::stoi(v);
                else if (k == "sample_rate") st.sampleRate = std::stoi(v);
                else if (k == "channels") st.channels = std::stoi(v);
                else if (k == "filters") st.filterCount = std::stoi(v);
                else if (k == "preamp_db") st.preampDb = std::stod(v);
                else if (k == "bypass") st.bypassed = (std::stoi(v) != 0);
                else if (k == "pid") apoPid = static_cast<DWORD>(std::stoul(v));
            } catch (...) {}
        }
        if (active == 1 && st.anyEndpointInstalled && apoPid != 0) {
            // Confirm that audiodg process is still alive (or simply trust fresh status when installed)
            HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, apoPid);
            if (hProc) {
                DWORD exitCode = 0;
                if (GetExitCodeProcess(hProc, &exitCode) && exitCode == STILL_ACTIVE) {
                    st.engineActiveInAudiodg = true;
                }
                CloseHandle(hProc);
            } else if (GetLastError() == ERROR_ACCESS_DENIED) {
                // audiodg.exe is PPL (Protected Process Light) -> ACCESS_DENIED proves the PID IS alive!
                st.engineActiveInAudiodg = true;
            }
        }
    }

    return st;
}

bool KlaraApoInstaller::isProcessElevated() {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) return false;
    TOKEN_ELEVATION elev{};
    DWORD cb = sizeof(elev);
    bool elevated = false;
    if (GetTokenInformation(hToken, TokenElevation, &elev, sizeof(elev), &cb)) {
        elevated = (elev.TokenIsElevated != 0);
    }
    CloseHandle(hToken);
    return elevated;
}

bool KlaraApoInstaller::runElevatedInstall(const std::wstring& endpointGuidOrAll, AppLang lang, std::wstring& outMessage) {
    if (endpointGuidOrAll.empty()) {
        outMessage = trW(lang, "请先选择一个播放设备。", "No playback device selected.");
        return false;
    }

    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring params = L"--install-apo \"" + endpointGuidOrAll + L"\"";

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = exePath;
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei)) {
        DWORD err = GetLastError();
        if (err == ERROR_CANCELLED) {
            outMessage = trW(lang, "已取消管理员授权。", "Administrator authorization cancelled.");
        } else {
            outMessage = trW(lang, "无法启动管理员安装进程。", "Failed to launch elevated installer.");
        }
        return false;
    }

    WaitForSingleObject(sei.hProcess, 35000);
    DWORD exitCode = 1;
    GetExitCodeProcess(sei.hProcess, &exitCode);
    CloseHandle(sei.hProcess);

    if (exitCode == 0) {
        outMessage = iequalsW(endpointGuidOrAll, L"all")
            ? trW(lang, "已为所有物理播放设备一键安装 Klara 音频引擎！独立系统调音已就绪。",
                        "Klara Engine installed for all physical playback devices! Standalone system EQ is ready.")
            : trW(lang, "Klara 音频引擎已安装并生效！独立系统调音已就绪。",
                        "Klara Engine installed! Standalone system EQ is now active.");
        return true;
    }

    outMessage = trW(lang, "Klara 音频引擎安装失败，请查看 C:\\ProgramData\\Klara\\install.log。",
                           "Klara Engine installation failed. Check C:\\ProgramData\\Klara\\install.log.");
    return false;
}

bool KlaraApoInstaller::runElevatedUninstall(const std::wstring& endpointGuidOrAll, AppLang lang, std::wstring& outMessage) {
    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring params = L"--uninstall-apo \"" + endpointGuidOrAll + L"\"";

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = exePath;
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei)) {
        DWORD err = GetLastError();
        outMessage = (err == ERROR_CANCELLED)
            ? trW(lang, "已取消管理员授权。", "Administrator authorization cancelled.")
            : trW(lang, "无法启动管理员卸载进程。", "Failed to launch elevated uninstaller.");
        return false;
    }

    WaitForSingleObject(sei.hProcess, 35000);
    DWORD exitCode = 1;
    GetExitCodeProcess(sei.hProcess, &exitCode);
    CloseHandle(sei.hProcess);

    if (exitCode == 0) {
        outMessage = trW(lang, "Klara 音频引擎已卸载，并已无损还原该播放设备的原始音频管线。",
                               "Klara Engine uninstalled and original audio pipeline restored.");
        return true;
    }

    outMessage = trW(lang, "Klara 音频引擎卸载失败，请查看 C:\\ProgramData\\Klara\\install.log。",
                           "Klara Engine uninstall failed. Check C:\\ProgramData\\Klara\\install.log.");
    return false;
}

bool KlaraApoInstaller::performInstallElevated(const std::wstring& endpointGuidOrAll, std::wstring& outLog) {
    std::wostringstream log;
    auto saveLog = [&]() {
        outLog = log.str();
        rotateAndSaveInstallLog(outLog);
    };

    std::error_code ec;
    fs::create_directories(klara_apo::kInstallDir, ec);
    fs::create_directories(klara_apo::kProgramDataDir, ec);
    fs::create_directories(klara_apo::kBackupDir, ec);

    writeLogHeader(log, L"Install", endpointGuidOrAll);

    // Resolve target physical playback endpoint GUIDs BEFORE stopping Audiosrv
    std::vector<std::wstring> targetGuids;
    if (iequalsW(endpointGuidOrAll, L"all")) {
        auto allEps = enumerateRenderEndpoints();
        for (const auto& ep : allEps) {
            if (!ep.guid.empty() && !WasapiRouter::isVirtualAudioDeviceName(ep.friendlyName)) {
                targetGuids.push_back(ep.guid);
            }
        }
        if (targetGuids.empty()) {
            for (const auto& ep : allEps) {
                if (!ep.guid.empty()) targetGuids.push_back(ep.guid);
            }
        }
    } else if (!endpointGuidOrAll.empty()) {
        targetGuids.push_back(endpointGuidOrAll);
    }

    if (targetGuids.empty()) {
        log << L"ERROR: No target playback endpoints found.\n";
        saveLog();
        return false;
    }

    // Find source KlaraEngine.dll next to Klara.exe
    fs::path srcDll = fs::path(ConfigStore::getExeDirectory()) / L"KlaraEngine.dll";
    if (!fs::exists(srcDll, ec)) {
        fs::path legacySrc = fs::path(ConfigStore::getExeDirectory()) / L"KlaraAPO.dll";
        if (fs::exists(legacySrc, ec)) srcDll = legacySrc;
    }
    if (!fs::exists(srcDll, ec)) {
        log << L"ERROR: Source KlaraEngine.dll not found at: " << srcDll.wstring() << L"\n";
        saveLog();
        return false;
    }

    // Configure ProgramData\Klara ACLs (for live_eq.txt & apo_status.txt ONLY — DLL lives in read-only Program Files!)
    if (!configureProgramDataPermissions(klara_apo::kProgramDataDir)) {
        log << L"WARN: Failed to set ACLs on ProgramData\\Klara (continuing)\n";
    }

    // Stop AudioSrv + dependent services ONCE for all target endpoints
    AudioServiceRestartContext svcCtx;
    log << L"Stopping Audiosrv and dependents...\n";
    stopAudioService(svcCtx, log);

    // Clean up any legacy KlaraAPO.dll copies from earlier builds
    fs::remove(std::wstring(klara_apo::kProgramDataDir) + L"\\KlaraAPO.dll", ec);
    fs::remove(klara_apo::kLegacyInstalledDllPath, ec);

    // Copy KlaraEngine.dll to trusted read-only C:\Program Files\Klara\KlaraEngine.dll
    fs::path dstDll(klara_apo::kInstalledDllPath);
    if (!fs::copy_file(srcDll, dstDll, fs::copy_options::overwrite_existing, ec)) {
        fs::path oldDll = dstDll;
        oldDll += L".old";
        fs::remove(oldDll, ec);
        fs::rename(dstDll, oldDll, ec);
        if (!fs::copy_file(srcDll, dstDll, fs::copy_options::overwrite_existing, ec)) {
            log << L"ERROR: Failed to copy KlaraEngine.dll to Program Files: " << ConfigStore::utf8ToWide(ec.message()) << L"\n";
            startAudioService(svcCtx, log);
            saveLog();
            return false;
        }
    }
    log << L"Installed trusted DLL: " << dstDll.wstring() << L"\n";

    if (!registerKlaraApoComAndAudioEngine(klara_apo::kInstalledDllPath)) {
        log << L"ERROR: Failed to register Klara Engine COM component.\n";
        startAudioService(svcCtx, log);
        saveLog();
        return false;
    }

    if (!fs::exists(klara_apo::kLiveEqPath, ec)) {
        std::ofstream f(klara_apo::kLiveEqPath, std::ios::binary | std::ios::trunc);
        f << "# Klara Engine Initial Live EQ\r\n";
    }

    int installedCount = 0;
    for (const auto& endpointGuid : targetGuids) {
        log << L"--- Configuring Endpoint " << endpointGuid
            << L" (" << queryEndpointFriendlyNameFromReg(endpointGuid) << L") ---\n";
        std::wstring epKeyPath = std::wstring(kRenderRegBase) + endpointGuid;
        std::wstring fxKeyPath = epKeyPath + L"\\FxProperties";

        HKEY hFx = nullptr;
        LONG rc = openFxPropertiesForEdit(epKeyPath, fxKeyPath, true, hFx, log);
        if (rc != ERROR_SUCCESS || !hFx) {
            continue;
        }

        // Record existing APO bindings for instant conflict diagnosis (Dolby / Nahimic / Equalizer APO / OEM)
        {
            auto joinVec = [](const std::vector<std::wstring>& v) {
                std::wstring s;
                for (size_t i = 0; i < v.size(); ++i) { if (i) s += L","; s += v[i]; }
                return s.empty() ? std::wstring(L"none") : s;
            };
            log << L"Existing APOs: LFX=" << joinVec(readRegMultiSz(hFx, kPropLfx))
                << L" | GFX=" << joinVec(readRegMultiSz(hFx, kPropGfx))
                << L" | SFX=" << joinVec(readRegMultiSz(hFx, kPropSfx))
                << L" | MFX=" << joinVec(readRegMultiSz(hFx, kPropMfx))
                << L" | EFX=" << joinVec(readRegMultiSz(hFx, kPropEfx))
                << L" | CompEFX=" << joinVec(readRegMultiSz(hFx, kPropCompositeEfx)) << L"\n";
        }

        std::wstring bakPath = std::wstring(klara_apo::kBackupDir) + L"\\" + endpointGuid + L".fxbin";
        if (!backupFxProperties(hFx, bakPath)) {
            log << L"ERROR: Failed to back up original FxProperties.\n";
            RegCloseKey(hFx);
            continue;
        }

        const bool hasOemSfxMfx =
            !readRegMultiSz(hFx, kPropSfx).empty() ||
            !readRegMultiSz(hFx, kPropMfx).empty() ||
            !readRegMultiSz(hFx, L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},13").empty() ||
            !readRegMultiSz(hFx, L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},14").empty();

        if (hasOemSfxMfx) {
            log << L"Pipeline mode: Modern EFX (preserving OEM SFX/MFX)\n";
            RegDeleteValueW(hFx, kPropLfx);
            RegDeleteValueW(hFx, kPropGfx);

            auto existingCompEfx = readRegMultiSz(hFx, kPropCompositeEfx);
            auto existingSingleEfx = readRegMultiSz(hFx, kPropEfx);

            if (!existingCompEfx.empty()) {
                bool already = false;
                for (const auto& c : existingCompEfx) {
                    if (iequalsW(c, klara_apo::kClsidStr)) already = true;
                }
                if (!already) existingCompEfx.push_back(klara_apo::kClsidStr);
                writeRegMultiSz(hFx, kPropCompositeEfx, existingCompEfx);
                RegDeleteValueW(hFx, kPropEfx);
            } else if (!existingSingleEfx.empty() &&
                       !iequalsW(existingSingleEfx[0], klara_apo::kClsidStr) &&
                       !iequalsW(existingSingleEfx[0], klara_apo::kEapoPreMixClsid) &&
                       !iequalsW(existingSingleEfx[0], klara_apo::kEapoPostMixClsid)) {
                std::vector<std::wstring> chain = {existingSingleEfx[0], klara_apo::kClsidStr};
                writeRegMultiSz(hFx, kPropCompositeEfx, chain);
                RegDeleteValueW(hFx, kPropEfx);
            } else {
                writeRegSz(hFx, kPropEfx, klara_apo::kClsidStr);
            }

            auto efxModes = readRegMultiSz(hFx, kPropEfxModes);
            bool hasDefaultMode = false;
            for (const auto& m : efxModes) {
                if (iequalsW(m, klara_apo::kModeDefaultGuid)) hasDefaultMode = true;
            }
            if (!hasDefaultMode) {
                efxModes.push_back(klara_apo::kModeDefaultGuid);
                writeRegMultiSz(hFx, kPropEfxModes, efxModes);
            }
        } else {
            log << L"Pipeline mode: Paired PreMix (,1) + PostMix GFX (,2) matching Equalizer APO on USB/WDM\n";
            RegDeleteValueW(hFx, kPropEfx);
            RegDeleteValueW(hFx, kPropCompositeEfx);
            writeRegSz(hFx, kPropLfx, klara_apo::kPreMixClsidStr);
            writeRegSz(hFx, kPropGfx, klara_apo::kClsidStr);
        }

        DWORD disableSysFx = 0;
        RegSetValueExW(hFx, kPropDisableSysFx, 0, REG_DWORD,
                       reinterpret_cast<const BYTE*>(&disableSysFx), sizeof(DWORD));
        RegCloseKey(hFx);
        ++installedCount;
    }

    fs::remove(klara_apo::kStatusPath, ec);
    fs::remove(std::wstring(klara_apo::kProgramDataDir) + L"\\apo_debug.log", ec);

    log << L"Starting Audiosrv and dependents...\n";
    bool started = startAudioService(svcCtx, log);
    log << L"Install complete: " << installedCount << L"/" << targetGuids.size()
        << L" endpoints configured (Audiosrv running=" << (started ? 1 : 0) << L")\n";
    saveLog();
    return (installedCount > 0) && started;
}

bool KlaraApoInstaller::performUninstallElevated(const std::wstring& endpointGuidOrAll, std::wstring& outLog, bool wipeProgramData) {
    std::wostringstream log;
    auto saveLog = [&]() {
        outLog = log.str();
        if (wipeProgramData) return;
        rotateAndSaveInstallLog(outLog);
    };

    writeLogHeader(log, L"Uninstall", endpointGuidOrAll);

    std::error_code ec;
    // Collect installed endpoints BEFORE stopping Audiosrv (MMDeviceEnumerator needs Audiosrv)
    std::vector<std::wstring> targetGuids;
    if (iequalsW(endpointGuidOrAll, L"all")) {
        for (const auto& ep : enumerateRenderEndpoints()) {
            if (ep.apoState == EndpointApoState::KlaraInstalled) {
                targetGuids.push_back(ep.guid);
            }
        }
        if (fs::is_directory(klara_apo::kBackupDir, ec)) {
            for (const auto& entry : fs::directory_iterator(klara_apo::kBackupDir, ec)) {
                if (entry.path().extension() == L".fxbin") {
                    std::wstring g = entry.path().stem().wstring();
                    if (std::find(targetGuids.begin(), targetGuids.end(), g) == targetGuids.end()) {
                        targetGuids.push_back(g);
                    }
                }
            }
        }
    } else if (!endpointGuidOrAll.empty()) {
        targetGuids.push_back(endpointGuidOrAll);
    }

    AudioServiceRestartContext svcCtx;
    log << L"Stopping Audiosrv and dependents...\n";
    stopAudioService(svcCtx, log);

    auto uninstallOne = [&](const std::wstring& guid) {
        std::wstring epKeyPath = std::wstring(kRenderRegBase) + guid;
        std::wstring fxKeyPath = epKeyPath + L"\\FxProperties";
        HKEY hFx = nullptr;
        if (openFxPropertiesForEdit(epKeyPath, fxKeyPath, false, hFx, log) != ERROR_SUCCESS || !hFx) {
            log << L"WARN: Could not open FxProperties for " << guid << L"\n";
            return;
        }

        std::wstring bakPath = std::wstring(klara_apo::kBackupDir) + L"\\" + guid + L".fxbin";
        if (fs::exists(bakPath, ec) && restoreFxProperties(hFx, bakPath)) {
            fs::remove(bakPath, ec);
            log << L"Restored original FxProperties from backup for " << guid << L"\n";
        } else {
            auto comp = readRegMultiSz(hFx, kPropCompositeEfx);
            if (!comp.empty()) {
                comp.erase(std::remove_if(comp.begin(), comp.end(), [](const std::wstring& s) {
                    return iequalsW(s, klara_apo::kClsidStr);
                }), comp.end());
                if (comp.empty()) RegDeleteValueW(hFx, kPropCompositeEfx);
                else writeRegMultiSz(hFx, kPropCompositeEfx, comp);
            }
            auto single = readRegMultiSz(hFx, kPropEfx);
            if (!single.empty() && iequalsW(single[0], klara_apo::kClsidStr)) {
                RegDeleteValueW(hFx, kPropEfx);
            }
            auto gfx = readRegMultiSz(hFx, kPropGfx);
            if (!gfx.empty() && iequalsW(gfx[0], klara_apo::kClsidStr)) {
                RegDeleteValueW(hFx, kPropGfx);
            }
            auto lfx = readRegMultiSz(hFx, kPropLfx);
            if (!lfx.empty() && iequalsW(lfx[0], klara_apo::kPreMixClsidStr)) {
                RegDeleteValueW(hFx, kPropLfx);
            }
            log << L"Removed KlaraAPO entries from " << guid << L"\n";
        }
        RegCloseKey(hFx);
    };

    for (const auto& g : targetGuids) {
        uninstallOne(g);
    }

    // Check registry directly (works while Audiosrv is stopped) to see if any render endpoint still references KlaraAPO
    bool stillUsed = false;
    HKEY hRenderRoot = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render",
                      0, KEY_READ, &hRenderRoot) == ERROR_SUCCESS) {
        wchar_t subName[128];
        for (DWORD idx = 0; ; ++idx) {
            DWORD len = 128;
            if (RegEnumKeyExW(hRenderRoot, idx, subName, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            if (detectEndpointState(subName) == EndpointApoState::KlaraInstalled) {
                stillUsed = true;
                break;
            }
        }
        RegCloseKey(hRenderRoot);
    }
    if (!stillUsed) {
        unregisterKlaraApoComAndAudioEngine();
        fs::remove(klara_apo::kInstalledDllPath, ec);
        fs::remove(std::wstring(klara_apo::kInstalledDllPath) + L".old", ec);
        fs::remove(klara_apo::kLegacyInstalledDllPath, ec);
        fs::remove(std::wstring(klara_apo::kLegacyInstalledDllPath) + L".old", ec);
        fs::remove(klara_apo::kInstallDir, ec); // Removes C:\Program Files\Klara if empty
        fs::remove(klara_apo::kStatusPath, ec);
        if (wipeProgramData) {
            fs::remove_all(klara_apo::kProgramDataDir, ec);
        }
        log << L"Unregistered Klara Engine COM & removed DLL.\n";
    }

    log << L"Starting Audiosrv and dependents...\n";
    bool started = startAudioService(svcCtx, log);
    saveLog();
    return started;
}

namespace {
// Standard Windows IPolicyConfig interface (Vista/Win7/Win10/Win11) for switching default audio playback endpoint
struct DECLSPEC_UUID("f8679f50-850a-41cf-9c72-430f290290c8") IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR wszDeviceId, ERole eRole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};
} // namespace

bool KlaraApoInstaller::setDefaultPlaybackEndpoint(const std::wstring& fullDeviceId) {
    if (fullDeviceId.empty()) return false;
    static const CLSID kClsidPolicyConfig = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};
    IPolicyConfig* pPolicy = nullptr;
    HRESULT hr = CoCreateInstance(kClsidPolicyConfig, nullptr, CLSCTX_ALL, __uuidof(IPolicyConfig), reinterpret_cast<void**>(&pPolicy));
    if (FAILED(hr) || !pPolicy) return false;
    HRESULT h1 = pPolicy->SetDefaultEndpoint(fullDeviceId.c_str(), eConsole);
    pPolicy->SetDefaultEndpoint(fullDeviceId.c_str(), eMultimedia);
    pPolicy->SetDefaultEndpoint(fullDeviceId.c_str(), eCommunications);
    pPolicy->Release();
    return SUCCEEDED(h1);
}

} // namespace klara
