// 王的五笔 安装程序 v1.6.0（单文件 exe：内嵌 WubiIME.dll 薄壳、WubiEngine.exe 引擎、词库、设置中心）
// 标准安装向导：① 欢迎 + 最终用户许可协议（同意 / 不同意）→ ② 选择安装目录（默认 + 浏览）
//               → ③ 安装进度（分步执行）→ ④ 完成（可立即运行 王的五笔设置）
// 命令行静默模式：王的五笔安装程序.exe --install [--dir=<目录>] | --uninstall
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlguid.h>
#include <tlhelp32.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include <memory>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include "../src/settings.h"
#include "known_clsids.h"
#include "../src/brand.h"
#include "../src/common.h"   // CLSID_WubiIME / GUID_WubiProfile —— GUID 的唯一权威来源

using namespace Gdiplus;

// 以前这里把 CLSID / Profile / 版本号全部写死，换 GUID 之后安装程序仍在按旧 GUID 干活：
// 卸载时 removeFromUserLanguageList() 删的是旧值名，输入法列表里的新条目纹丝不动。
// 现在改为运行期从 common.h 派生，升级换 GUID 不用再同步这个地方。
static std::wstring g_appTitleBuf, g_clsidBuf, g_profBuf, g_imeBuf;
static const wchar_t* APP_TITLE = L"王的五笔 安装程序";
static const wchar_t* CLSID_STR = L"";
static const wchar_t* PROFILE_STR = L"";
static const wchar_t* IME_PROFILE_ID = L"";

static void initIds() {
    if (!g_clsidBuf.empty()) return;
    wchar_t b1[64] = {}, b2[64] = {};
    StringFromGUID2(CLSID_WubiIME, b1, 64);
    StringFromGUID2(GUID_WubiProfile, b2, 64);
    g_clsidBuf = b1;
    g_profBuf = b2;
    g_imeBuf = std::wstring(L"0804:") + b1 + b2;
    g_appTitleBuf = std::wstring(WUBI_BRAND) + L" 安装程序 v" + WUBI_VERSION_STR;
    CLSID_STR = g_clsidBuf.c_str();
    PROFILE_STR = g_profBuf.c_str();
    IME_PROFILE_ID = g_imeBuf.c_str();
    APP_TITLE = g_appTitleBuf.c_str();
}

static const wchar_t* USER_PROFILE_KEY = L"Control Panel\\International\\User Profile\\zh-Hans-CN";
static const wchar_t* SORT_ORDER_KEY = L"Software\\Microsoft\\CTF\\SortOrder\\AssemblyItem\\0x00000804\\{34745C63-B2F0-4784-8B67-5E12C8701A31}";

enum {
    IDR_PAYLOAD_DLL = 101,
    IDR_PAYLOAD_DICT = 102,
    IDR_PAYLOAD_MANAGER = 103,
    IDR_PAYLOAD_ENGINE = 104,
    IDR_PAYLOAD_ICON = 105,
    IDR_PAYLOAD_DLL_X86 = 106,
    IDR_PAYLOAD_PINYIN = 107
};

static HINSTANCE g_hInst = nullptr;
static int R0(double v) { return (int)std::lround(v); }
static int uiScaleDpi() {
    HDC dc = GetDC(nullptr);
    int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(nullptr, dc);
    return dpi > 0 ? dpi : 96;
}


// ---------- 不透明窗口：子像素 ClearType 渲染 ----------
// 分层窗口（WS_EX_LAYERED + UpdateLayeredWindow）只能做灰度抗锯齿，小号中文会发虚；
// 改为普通不透明窗口 + GDI+ ClearType，圆角用窗口区域裁剪，阴影交给 DWM。
typedef HRESULT (WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
static void applyOpaqueFrame(HWND hwnd, int w, int h, int radius) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (dwm) {
        auto setAttr = (PFN_DwmSetWindowAttribute)GetProcAddress(dwm, "DwmSetWindowAttribute");
        if (setAttr) {
            DWORD pref = 1; // DWMWCP_DONOTROUND：圆角半径按卡片自绘值，由 SetWindowRgn 完成
            setAttr(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &pref, sizeof(pref));
        }
        FreeLibrary(dwm);
    }
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, radius * 2, radius * 2);
    if (rgn) SetWindowRgn(hwnd, rgn, TRUE);
}

// ---------- 路径与注册表工具 ----------
static std::wstring defaultInstallDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buf))) {
            wcscpy(buf, L"C:\\");
        }
    }
    return std::wstring(buf) + L"\\WubiIME";
}
static std::wstring regGetStr(HKEY hk, const wchar_t* sub, const wchar_t* name) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(hk, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) return L"";
    wchar_t buf[1024] = {};
    DWORD type = 0, sz = sizeof(buf);
    std::wstring out;
    if (RegQueryValueExW(k, name, nullptr, &type, (LPBYTE)buf, &sz) == ERROR_SUCCESS && type == REG_SZ)
        out = buf;
    RegCloseKey(k);
    return out;
}
static bool regKeyExists(HKEY hk, const wchar_t* sub) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(hk, sub, 0, KEY_READ, &k) == ERROR_SUCCESS) { RegCloseKey(k); return true; }
    return false;
}
static bool setRegStr(HKEY hk, const wchar_t* sub, const wchar_t* name, const std::wstring& val) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(hk, sub, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    LONG r = RegSetValueExW(k, name, 0, REG_SZ,
        (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
static bool setRegDword(HKEY hk, const wchar_t* sub, const wchar_t* name, DWORD val) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(hk, sub, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    LONG r = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&val, sizeof(val));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
static std::wstring detectInstallDir() {
    std::wstring reg = regGetStr(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WubiIME", L"InstallLocation");
    if (!reg.empty()) return reg;
    std::wstring tip = std::wstring(L"Software\\Microsoft\\CTF\\TIP\\") + CLSID_STR;
    if (regKeyExists(HKEY_CURRENT_USER, tip.c_str()) || regKeyExists(HKEY_LOCAL_MACHINE, tip.c_str()))
        return defaultInstallDir();
    return L"";
}
static bool isInstalled() {
    std::wstring dir = detectInstallDir();
    if (dir.empty()) return false;
    return GetFileAttributesW((dir + L"\\WubiIME.dll").c_str()) != INVALID_FILE_ATTRIBUTES;
}

// ---------- 版本化安装目录 ----------
// Windows 不允许覆盖已被进程加载的 DLL。输入法壳（WubiIME.dll）几乎被每个用过输入法的
// 程序映射着（explorer、浏览器、聊天工具……），所以"原地覆盖升级"只有刚开机、还没人
// 打过字时才可能成功——这就是双击安装包在 0% 报"文件被占用"的根因，也是成熟输入法
// 从不这么升级的原因。
// 做法与搜狗、微软五笔一致：每个版本装进独立子目录，注册表改指向新目录，旧目录原地不动，
// 被映射的旧文件随宿主进程退出自然释放。用户感受：双击安装包直接装好，不关程序、不重启；
// 当前已开的窗口继续用旧版，重开程序即新版。
static bool fileIsWritable(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}
// ...\WubiIME\1.7.56 → ...\WubiIME（用于从旧版本目录回溯安装根目录）
static std::wstring baseRootOf(const std::wstring& dir) {
    size_t pos = dir.find_last_of(L"\\/");
    if (pos == std::wstring::npos || pos <= 2 || pos + 1 >= dir.size()) return dir;
    std::wstring leaf = dir.substr(pos + 1);
    bool verLike = leaf[0] >= L'0' && leaf[0] <= L'9' && leaf.find(L'.') != std::wstring::npos;
    return verLike ? dir.substr(0, pos) : dir;
}
static std::wstring versionedInstallDir(const std::wstring& root) {
    std::wstring base = baseRootOf(root);   // 用户选到已版本化的目录时，回到它的安装根目录
    while (base.size() > 3 && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    std::wstring stem = base + L"\\" + WUBI_VERSION;
    for (int i = 1; i <= 64; ++i) {
        std::wstring d = (i == 1) ? stem : stem + L"_" + std::to_wstring(i);
        std::wstring dll = d + L"\\WubiIME.dll";
        if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) return d;  // 全新目录，不会被占用
        if (fileIsWritable(dll)) return d;                                        // 同版本重装且旧文件没被占用
    }
    return stem;
}
static bool copyFileIfMissing(const std::wstring& src, const std::wstring& dst) {
    if (GetFileAttributesW(dst.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    return CopyFileW(src.c_str(), dst.c_str(), TRUE) != 0;
}
// 跨版本升级时不能把旧版自带的词库和缓存搬进新版本目录：新版本安装包内置了
// 最新的 wubi86.txt / pinyin86.txt，旧词库先落进新目录会让安装步骤误以为
// “已有词库”而跳过内置新词库，导致版本号升级了词库还是旧的。
// data 下其他用户文件（调权、自造词等）仍然照常迁移。
static bool isBundledDictFile(const wchar_t* name) {
    return _wcsicmp(name, L"wubi86.txt") == 0 ||
           _wcsicmp(name, L"pinyin86.txt") == 0 ||
           _wcsicmp(name, L"wubi86.txt.cache") == 0;
}
// 换目录升级时把用户词库数据带过去：在线更新过的词库、字频调权、自造词都在 data 下，
// 不迁移等于每次升级都把用户攒的东西清空。
static bool migrateUserData(const std::wstring& oldDir, const std::wstring& newDir) {
    if (oldDir.empty() || newDir.empty() || _wcsicmp(oldDir.c_str(), newDir.c_str()) == 0) return false;
    if (GetFileAttributesW((oldDir + L"\\data").c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    CreateDirectoryW(newDir.c_str(), nullptr);
    CreateDirectoryW((newDir + L"\\data").c_str(), nullptr);
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW((oldDir + L"\\data\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (isBundledDictFile(fd.cFileName)) continue;   // 交给新安装包释放，避免旧词库遮蔽新词库
        std::wstring src = oldDir + L"\\data\\" + fd.cFileName;
        std::wstring dst = newDir + L"\\data\\" + fd.cFileName;
        if (!copyFileIfMissing(src, dst)) ok = false;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

static std::wstring selfPath() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return buf;
}

// ---------- 系统级注册 / 当前用户输入法列表 ----------
// Windows 10/11：TSF TIP 必须注册到 HKLM\Software\Microsoft\CTF\TIP（系统级），
// 再用 input.dll!InstallLayoutOrTip 把配置加入当前用户“输入法列表”，Win+Space 与
// 设置→添加键盘 才能看到。前者需要一次管理员权限，后者在普通用户进程完成。
typedef BOOL (CALLBACK *PFN_InstallLayoutOrTip)(LPCWSTR, DWORD);
static const DWORD ILOT_UNINSTALL = 0x00000001;

static bool regValueExists(HKEY hk, const wchar_t* sub, const wchar_t* name) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(hk, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    DWORD type = 0, sz = 0;
    LONG r = RegQueryValueExW(k, name, nullptr, &type, nullptr, &sz);
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
static bool machineRegisteredTo(const std::wstring& dllPath) {
    std::wstring sub = std::wstring(L"Software\\Classes\\CLSID\\") + CLSID_STR + L"\\InprocServer32";
    std::wstring cur = regGetStr(HKEY_LOCAL_MACHINE, sub.c_str(), nullptr);
    if (_wcsicmp(cur.c_str(), dllPath.c_str()) != 0) return false;
    std::wstring lp = std::wstring(L"Software\\Microsoft\\CTF\\TIP\\") + CLSID_STR +
                      L"\\LanguageProfile\\0x00000804\\" + PROFILE_STR;
    return regKeyExists(HKEY_LOCAL_MACHINE, lp.c_str());
}

// 32 位视图（WOW6432Node）的注册检查。安装程序是 64 位进程，可以直读 WOW6432Node 路径；
// 而 32 位宿主（企业微信、旧版 Office、部分 Electron 客户端）只看得到这一份。
static bool machineRegisteredToX86(const std::wstring& dllPath) {
    std::wstring sub = std::wstring(L"Software\\Classes\\WOW6432Node\\CLSID\\") + CLSID_STR + L"\\InprocServer32";
    std::wstring cur = regGetStr(HKEY_LOCAL_MACHINE, sub.c_str(), nullptr);
    if (_wcsicmp(cur.c_str(), dllPath.c_str()) != 0) return false;
    std::wstring lp = std::wstring(L"Software\\WOW6432Node\\Microsoft\\CTF\\TIP\\") + CLSID_STR +
                      L"\\LanguageProfile\\0x00000804\\" + PROFILE_STR;
    return regKeyExists(HKEY_LOCAL_MACHINE, lp.c_str());
}

// 用 SysWOW64\regsvr32 注册 / 反注册 32 位壳。
// 本进程是 64 位，LoadLibrary 加载不了 32 位 DLL，只能交给 32 位进程；
// 32 位进程访问 HKLM\Software 会被系统自动重定向到 WOW6432Node，正好落在该去的地方。
// 提权由调用方保证（本函数运行在已提权的 --register-machine 辅助进程里）。
static bool runWow64Regsvr32(const std::wstring& dllPath, bool unregister) {
    if (GetFileAttributesW(dllPath.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    wchar_t sys[MAX_PATH] = {};
    if (!GetSystemWow64DirectoryW(sys, MAX_PATH)) return false;   // 纯 32 位系统没有 WOW64
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\regsvr32.exe\" /s ";
    if (unregister) cmd += L"/u ";
    cmd += L"\"" + dllPath + L"\"";
    std::wstring mutableCmd = cmd;
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, &mutableCmd[0], nullptr, nullptr, FALSE,
                        0, nullptr, nullptr, &si, &pi))
        return false;
    if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code == 0;
}

// ---------- 旧版本（历史 CLSID）残留清理 ----------
// 每次发版壳代码可能变化，CI 会换一对新的 CLSID + Profile GUID，让已经打开的程序
// 重新加载新 DLL（否则进程里缓存的旧壳会一直生效，界面/性能修复都看不到）。
// 换 GUID 后必须把旧 GUID 从系统注册表和用户输入法列表里摘干净，否则 Win+Space 里
// 会出现多个「王的五笔」。下面统一按「InprocServer32 指向 WubiIME.dll」识别自家旧 CLSID。
static bool isWubiDllPath(const std::wstring& p) {
    if (p.empty()) return false;
    std::wstring lo = p;
    for (auto& c : lo) c = (wchar_t)towlower(c);
    size_t pos = lo.find_last_of(L"\\/");
    std::wstring name = (pos == std::wstring::npos) ? lo : lo.substr(pos + 1);
    return name == L"wubiime.dll" || name == L"wubiime_x86.dll";
}

static bool clsidInprocIsWubi(const std::wstring& clsid) {
    if (clsid.empty()) return false;
    const wchar_t* bases[] = {
        L"Software\\Classes\\CLSID\\",
        L"Software\\Classes\\WOW6432Node\\CLSID\\"
    };
    for (auto b : bases) {
        std::wstring sub = std::wstring(b) + clsid + L"\\InprocServer32";
        if (isWubiDllPath(regGetStr(HKEY_LOCAL_MACHINE, sub.c_str(), nullptr))) return true;
    }
    std::wstring sub = std::wstring(L"Software\\Classes\\CLSID\\") + clsid + L"\\InprocServer32";
    return isWubiDllPath(regGetStr(HKEY_CURRENT_USER, sub.c_str(), nullptr));
}

static void collectOtherWubiClsids(std::vector<std::wstring>& out) {
    out.clear();
    struct Base { HKEY hk; const wchar_t* path; };
    Base bases[] = {
        { HKEY_LOCAL_MACHINE, L"Software\\Classes\\CLSID" },
        { HKEY_LOCAL_MACHINE, L"Software\\Classes\\WOW6432Node\\CLSID" },
        { HKEY_CURRENT_USER,  L"Software\\Classes\\CLSID" },
    };
    for (const auto& b : bases) {
        HKEY k = nullptr;
        if (RegOpenKeyExW(b.hk, b.path, 0, KEY_READ | KEY_ENUMERATE_SUB_KEYS, &k) != ERROR_SUCCESS) continue;
        for (DWORD idx = 0;; ++idx) {
            wchar_t name[128] = {};
            DWORD len = 127;
            LONG r = RegEnumKeyExW(k, idx, name, &len, nullptr, nullptr, nullptr, nullptr);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r != ERROR_SUCCESS) continue;
            if (name[0] != L'{') continue;
            if (_wcsicmp(name, CLSID_STR) == 0) continue;
            std::wstring inproc = std::wstring(b.path) + L"\\" + name + L"\\InprocServer32";
            if (!isWubiDllPath(regGetStr(b.hk, inproc.c_str(), nullptr))) continue;
            bool dup = false;
            for (const auto& x : out) if (_wcsicmp(x.c_str(), name) == 0) { dup = true; break; }
            if (!dup) out.push_back(name);
        }
        RegCloseKey(k);
    }
}

static void deleteMachineWubiClsid(const std::wstring& clsid) {
    std::wstring cls64 = std::wstring(L"Software\\Classes\\CLSID\\") + clsid;
    std::wstring tip64 = std::wstring(L"Software\\Microsoft\\CTF\\TIP\\") + clsid;
    std::wstring cls32 = std::wstring(L"Software\\Classes\\WOW6432Node\\CLSID\\") + clsid;
    std::wstring tip32 = std::wstring(L"Software\\WOW6432Node\\Microsoft\\CTF\\TIP\\") + clsid;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, cls64.c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, tip64.c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, cls32.c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, tip32.c_str());
}

static void removeTipValueFromKey(HKEY hk, const wchar_t* key, const std::wstring& tip) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(hk, key, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        RegDeleteValueW(k, tip.c_str());
        RegCloseKey(k);
    }
}

static bool isKnownHistoricalWubiClsid(const std::wstring& c) {
    for (const wchar_t* k : kKnownWubiClsids) {
        if (_wcsicmp(c.c_str(), k) == 0) return true;
    }
    return false;
}

// 从当前用户的输入法列表 / 排序项中移除所有非当前 CLSID 的自家旧条目
static std::vector<std::wstring> g_oldWubiCls;
static void removeOldWubiUserEntries() {
    HMODULE m = LoadLibraryW(L"input.dll");
    PFN_InstallLayoutOrTip fn = m ? (PFN_InstallLayoutOrTip)GetProcAddress(m, "InstallLayoutOrTip") : nullptr;
    std::vector<std::wstring> oldCls = g_oldWubiCls;
    std::vector<std::wstring> more;
    collectOtherWubiClsids(more);
    for (const auto& c : more) {
        bool dup = false;
        for (const auto& x : oldCls) if (_wcsicmp(x.c_str(), c.c_str()) == 0) { dup = true; break; }
        if (!dup) oldCls.push_back(c);
    }
    auto isOld = [&](const std::wstring& c) -> bool {
        for (const auto& x : oldCls) if (_wcsicmp(x.c_str(), c.c_str()) == 0) return true;
        if (isKnownHistoricalWubiClsid(c)) return true;
        return clsidInprocIsWubi(c);
    };

    for (int i = 0; i < 32; ++i) {
        wchar_t nm[16];
        swprintf(nm, 16, L"%08X", i);
        std::wstring sub = std::wstring(SORT_ORDER_KEY) + L"\\" + nm;
        std::wstring c = regGetStr(HKEY_CURRENT_USER, sub.c_str(), L"CLSID");
        std::wstring p = regGetStr(HKEY_CURRENT_USER, sub.c_str(), L"Profile");
        if (c.empty()) continue;
        if (_wcsicmp(c.c_str(), CLSID_STR) == 0) continue;   // 当前条目由原流程单独处理
        if (!isOld(c)) continue;
        std::wstring tip = L"0804:" + c + p;
        if (fn) fn(tip.c_str(), ILOT_UNINSTALL);
        removeTipValueFromKey(HKEY_CURRENT_USER, USER_PROFILE_KEY, tip);
        removeTipValueFromKey(HKEY_CURRENT_USER, L"Control Panel\\International\\User Profile", tip);
        RegDeleteTreeW(HKEY_CURRENT_USER, sub.c_str());
    }

    const wchar_t* pkeys[] = {
        USER_PROFILE_KEY,
        L"Control Panel\\International\\User Profile"
    };
    for (auto pk : pkeys) {
        HKEY k = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, pk, 0, KEY_READ | KEY_SET_VALUE, &k) != ERROR_SUCCESS) continue;
        std::vector<std::wstring> names;
        for (DWORD idx = 0;; ++idx) {
            wchar_t nm[160] = {};
            DWORD len = 159;
            LONG r = RegEnumValueW(k, idx, nm, &len, nullptr, nullptr, nullptr, nullptr);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r != ERROR_SUCCESS) continue;
            names.push_back(nm);
        }
        for (const auto& nm : names) {
            if (nm.size() < 43 || nm.compare(0, 5, L"0804:") != 0) continue;
            std::wstring c = nm.substr(5, 38);
            if (_wcsicmp(c.c_str(), CLSID_STR) == 0) continue;
            if (!isOld(c)) continue;
            if (fn) fn(nm.c_str(), ILOT_UNINSTALL);
            RegDeleteValueW(k, nm.c_str());
        }
        RegCloseKey(k);
    }
    if (m) FreeLibrary(m);
}

// Windows 把用户选择的默认输入法记在 User Profile\InputMethodOverride（形如 0804:{CLSID}{Profile}）。
// 旧版安装器换了 CLSID/Profile 却没维护这个值，升级后会一直指着一个已删除的旧版 GUID，
// 默认输入法与 Ctrl+Shift 切换因此异常。安装时更新成当前版本，卸载时清掉自家条目。
static const wchar_t* PROFILE_ROOT_KEY = L"Control Panel\\International\\User Profile";
static bool isWubiClsidForOverride(const std::wstring& c) {
    if (_wcsicmp(c.c_str(), CLSID_STR) == 0) return true;
    if (isKnownHistoricalWubiClsid(c)) return true;
    return clsidInprocIsWubi(c);
}
static void refreshWubiInputMethodOverride() {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, PROFILE_ROOT_KEY, 0, KEY_READ | KEY_SET_VALUE, &k) != ERROR_SUCCESS)
        return;
    wchar_t buf[300] = {};
    DWORD cb = sizeof(buf), typ = 0;
    if (RegQueryValueExW(k, L"InputMethodOverride", nullptr, &typ, (LPBYTE)buf, &cb) == ERROR_SUCCESS &&
        typ == REG_SZ) {
        std::wstring ov(buf);
        if (ov.size() >= 43 && ov.compare(0, 5, L"0804:") == 0) {
            std::wstring c = ov.substr(5, 38);
            if (isWubiClsidForOverride(c) && _wcsicmp(ov.c_str(), IME_PROFILE_ID) != 0) {
                DWORD bytes = (DWORD)((wcslen(IME_PROFILE_ID) + 1) * sizeof(wchar_t));
                RegSetValueExW(k, L"InputMethodOverride", 0, REG_SZ,
                               (const BYTE*)IME_PROFILE_ID, bytes);
            }
        }
    }
    RegCloseKey(k);
}
static void removeWubiInputMethodOverride() {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, PROFILE_ROOT_KEY, 0, KEY_READ | KEY_SET_VALUE, &k) != ERROR_SUCCESS)
        return;
    wchar_t buf[300] = {};
    DWORD cb = sizeof(buf), typ = 0;
    if (RegQueryValueExW(k, L"InputMethodOverride", nullptr, &typ, (LPBYTE)buf, &cb) == ERROR_SUCCESS &&
        typ == REG_SZ) {
        std::wstring ov(buf);
        if (ov.size() >= 43 && ov.compare(0, 5, L"0804:") == 0 &&
            isWubiClsidForOverride(ov.substr(5, 38))) {
            RegDeleteValueW(k, L"InputMethodOverride");
        }
    }
    RegCloseKey(k);
}

static bool inUserLanguageList() {
    return regValueExists(HKEY_CURRENT_USER, USER_PROFILE_KEY, IME_PROFILE_ID);
}
// 以管理员身份重新启动自身执行辅助命令（--register-machine / --unregister-machine），等待结束
static bool runElevatedSelf(const std::wstring& args, std::wstring& err) {
    std::wstring exe = selfPath();
    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        DWORD e = GetLastError();
        err = (e == ERROR_CANCELLED)
                  ? L"已取消管理员确认，无法注册系统输入法。请重新安装并在弹窗中点“是”。"
                  : L"请求管理员权限失败（错误 " + std::to_wstring(e) + L"）";
        return false;
    }
    DWORD code = 1;
    if (WaitForSingleObject(sei.hProcess, 180000) == WAIT_TIMEOUT) {
        TerminateProcess(sei.hProcess, 1);
        CloseHandle(sei.hProcess);
        err = L"注册系统输入法超时";
        return false;
    }
    GetExitCodeProcess(sei.hProcess, &code);
    CloseHandle(sei.hProcess);
    if (code != 0) {
        err = L"系统级注册输入法失败（写入系统注册表被拒绝或输入法内核无法加载）";
        return false;
    }
    return true;
}
static bool addToUserLanguageList() {
    HMODULE m = LoadLibraryW(L"input.dll");
    if (m) {
        auto fn = (PFN_InstallLayoutOrTip)GetProcAddress(m, "InstallLayoutOrTip");
        if (fn) fn(IME_PROFILE_ID, 0);
        FreeLibrary(m);
    }
    if (!inUserLanguageList()) {
        // 兜底：与系统 API 写入的结构一致（User Profile 值 + SortOrder 顺序项）
        setRegDword(HKEY_CURRENT_USER, USER_PROFILE_KEY, IME_PROFILE_ID, 1);
        int slot = -1;
        for (int i = 0; i < 32; ++i) {
            wchar_t nm[16];
            swprintf(nm, 16, L"%08X", i);
            std::wstring sub = std::wstring(SORT_ORDER_KEY) + L"\\" + nm;
            if (!regKeyExists(HKEY_CURRENT_USER, sub.c_str())) { slot = i; break; }
            if (_wcsicmp(regGetStr(HKEY_CURRENT_USER, sub.c_str(), L"CLSID").c_str(), CLSID_STR) == 0) { slot = i; break; }
        }
        if (slot < 0) slot = 31;
        wchar_t nm[16];
        swprintf(nm, 16, L"%08X", slot);
        std::wstring sub = std::wstring(SORT_ORDER_KEY) + L"\\" + nm;
        setRegStr(HKEY_CURRENT_USER, sub.c_str(), L"CLSID", CLSID_STR);
        setRegDword(HKEY_CURRENT_USER, sub.c_str(), L"KeyboardLayout", 0);
        setRegStr(HKEY_CURRENT_USER, sub.c_str(), L"Profile", PROFILE_STR);
    }
    return inUserLanguageList();
}
static void removeFromUserLanguageList() {
    HMODULE m = LoadLibraryW(L"input.dll");
    if (m) {
        auto fn = (PFN_InstallLayoutOrTip)GetProcAddress(m, "InstallLayoutOrTip");
        if (fn) fn(IME_PROFILE_ID, ILOT_UNINSTALL);
        FreeLibrary(m);
    }
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, USER_PROFILE_KEY, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        RegDeleteValueW(k, IME_PROFILE_ID);
        RegCloseKey(k);
    }
    for (int i = 0; i < 32; ++i) {
        wchar_t nm[16];
        swprintf(nm, 16, L"%08X", i);
        std::wstring sub = std::wstring(SORT_ORDER_KEY) + L"\\" + nm;
        if (_wcsicmp(regGetStr(HKEY_CURRENT_USER, sub.c_str(), L"CLSID").c_str(), CLSID_STR) == 0)
            RegDeleteTreeW(HKEY_CURRENT_USER, sub.c_str());
    }
    // 换 GUID 升级后，旧 CLSID 的条目也一并从列表里摘掉
    removeOldWubiUserEntries();
    removeWubiInputMethodOverride();
}
// 管理员辅助进程：写入系统级注册（HKLM）
static bool doMachineRegister(const std::wstring& dir) {
    std::wstring dllPath = dir + L"\\WubiIME.dll";
    if (GetFileAttributesW(dllPath.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    HMODULE mod = LoadLibraryW(dllPath.c_str());
    if (!mod) { if (SUCCEEDED(hrInit)) CoUninitialize(); return false; }
    typedef HRESULT (STDAPICALLTYPE *REGPROC)(void);
    REGPROC reg = (REGPROC)GetProcAddress(mod, "DllRegisterServer");
    HRESULT hr = reg ? reg() : E_FAIL;
    FreeLibrary(mod);
    if (SUCCEEDED(hrInit)) CoUninitialize();
    if (FAILED(hr)) return false;
    if (!machineRegisteredTo(dllPath)) return false;

    // 32 位视图：64 位的 DllRegisterServer 只写自己那份（HKLM\Software\Classes\CLSID），
    // WOW6432Node 不会自动出现。缺了这份，32 位宿主按 Win+Space 时列表里根本没有本输入法。
    std::wstring dllX86 = dir + L"\\WubiIME_x86.dll";
    if (GetFileAttributesW(dllX86.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (!machineRegisteredToX86(dllX86)) runWow64Regsvr32(dllX86, false);
        if (!machineRegisteredToX86(dllX86)) return false;   // 静默成功才是灾难，这里必须报错
    }
    // 换 CLSID 升级后，把旧 CLSID 的系统级登记一起清掉（只清 InprocServer32 指向
    // 自家 WubiIME*.dll 的条目，绝不碰其他输入法）
    std::vector<std::wstring> oldCls;
    collectOtherWubiClsids(oldCls);
    for (const auto& c : oldCls) deleteMachineWubiClsid(c);
    return true;
}
// 管理员辅助进程：清除系统级注册（HKLM）
static bool doMachineUnregister(const std::wstring& dir) {
    std::wstring dllPath = dir + L"\\WubiIME.dll";
    std::vector<std::wstring> oldCls;
    collectOtherWubiClsids(oldCls);
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    HMODULE mod = LoadLibraryW(dllPath.c_str());
    if (mod) {
        typedef HRESULT (STDAPICALLTYPE *REGPROC)(void);
        REGPROC unreg = (REGPROC)GetProcAddress(mod, "DllUnregisterServer");
        if (unreg) unreg();
        FreeLibrary(mod);
    }
    if (SUCCEEDED(hrInit)) CoUninitialize();

    // 32 位视图：64 位 DllUnregisterServer 只清自己那份，WOW6432Node 留着就是死链接——
    // 卸载后 32 位程序仍会尝试加载已被删除的 WubiIME_x86.dll。先让 32 位进程反注册，
    // 再无条件 RegDeleteTree 兜底（DLL 常已先被删除，regsvr32 那步会直接跳过）。
    runWow64Regsvr32(dir + L"\\WubiIME_x86.dll", true);

    std::wstring cls = std::wstring(L"Software\\Classes\\CLSID\\") + CLSID_STR;
    std::wstring tip = std::wstring(L"Software\\Microsoft\\CTF\\TIP\\") + CLSID_STR;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, cls.c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, tip.c_str());

    std::wstring clsX86 = std::wstring(L"Software\\Classes\\WOW6432Node\\CLSID\\") + CLSID_STR;
    std::wstring tipX86 = std::wstring(L"Software\\WOW6432Node\\Microsoft\\CTF\\TIP\\") + CLSID_STR;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsX86.c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, tipX86.c_str());
    for (const auto& c : oldCls) deleteMachineWubiClsid(c);

    return !regKeyExists(HKEY_LOCAL_MACHINE, cls.c_str()) &&
           !regKeyExists(HKEY_LOCAL_MACHINE, tip.c_str()) &&
           !regKeyExists(HKEY_LOCAL_MACHINE, clsX86.c_str()) &&
           !regKeyExists(HKEY_LOCAL_MACHINE, tipX86.c_str());
}

static std::wstring startMenuLnkPath() {
    wchar_t buf[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, buf))) return L"";
    return std::wstring(buf) + L"\\王的五笔设置.lnk";
}

// ---------- 释放内嵌资源 ----------
static bool extractRes(int id, const std::wstring& dest, DWORD* outErr = nullptr) {
    HRSRC res = FindResourceW(g_hInst, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!res) return false;
    DWORD sz = SizeofResource(g_hInst, res);
    HGLOBAL hg = LoadResource(g_hInst, res);
    void* p = hg ? LockResource(hg) : nullptr;
    if (!p || !sz) return false;

    // 记录最后一次写入失败的真实错误码：以前所有失败都笼统报"文件被占用"，
    // 装到 C:\Program Files 这种要管理员权限的目录时，用户看到的是"被占用"，
    // 而实际是 ERROR_ACCESS_DENIED，完全指错方向。
    DWORD lastErr = ERROR_SUCCESS;
    auto writeOnce = [&](const std::wstring& path) -> bool {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) { lastErr = GetLastError(); return false; }
        DWORD written = 0;
        BOOL ok = WriteFile(f, p, sz, &written, nullptr);
        if (!ok) lastErr = GetLastError();
        CloseHandle(f);
        return ok && written == sz;
    };

    if (writeOnce(dest)) return true;
    // 被占用时尝试替换：先把旧文件改名，再写入
    std::wstring old = dest + L".old";
    DeleteFileW(old.c_str());
    if (MoveFileExW(dest.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        if (writeOnce(dest)) { DeleteFileW(old.c_str()); return true; }
        MoveFileExW(old.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    if (DeleteFileW(dest.c_str()) && writeOnce(dest)) return true;
    if (outErr) *outErr = lastErr;
    return false;
}

// 把写入失败的错误码翻译成人能看懂的话。权限不足和文件占用是两码事，不能混着报。
static std::wstring extractErrText(DWORD e, const std::wstring& dir, const wchar_t* file) {
    if (e == ERROR_ACCESS_DENIED || e == ERROR_WRITE_PROTECT || e == ERROR_PRIVILEGE_NOT_HELD) {
        return std::wstring(L"没有权限写入 ") + dir + L"\\" + file +
               L"。该目录需要管理员权限，请改用默认目录 " + defaultInstallDir() +
               L"，或以管理员身份运行安装程序后重试。";
    }
    if (e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION) {
        return std::wstring(L"文件被占用：") + file +
               L" 正被其他程序使用，请关闭正在使用王的五笔的程序后重试。";
    }
    if (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL) {
        return std::wstring(L"磁盘空间不足，无法写入 ") + file + L"。";
    }
    return std::wstring(L"写入 ") + file + L" 失败（错误 " + std::to_wstring(e) + L"）";
}

// 目标目录能不能写。选到 C:\Program Files 这类受保护路径时会返回 false，
// 安装向导据此提前申请管理员权限，而不是等进度条走到 0% 再报错。
static bool dirWritable(const std::wstring& dir) {
    std::wstring d = dir;
    while (d.size() > 3 && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
    if (d.empty()) return false;
    if (GetFileAttributesW(d.c_str()) == INVALID_FILE_ATTRIBUTES) {
        int r = SHCreateDirectoryExW(nullptr, d.c_str(), nullptr);
        if (r != ERROR_SUCCESS && r != ERROR_ALREADY_EXISTS && r != ERROR_FILE_EXISTS) return false;
    }
    std::wstring probe = d + L"\\.wubi_write_probe";
    HANDLE f = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    CloseHandle(f);   // DELETE_ON_CLOSE，关句柄即消失
    return true;
}

static bool createStartMenuShortcut(const std::wstring& dir, std::wstring& err) {
    std::wstring lnk = startMenuLnkPath();
    if (lnk.empty()) { err = L"无法定位开始菜单目录"; return false; }
    std::wstring target = dir + L"\\王的五笔设置.exe";
    if (GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES) {
        err = L"设置中心程序缺失";
        return false;
    }
    bool ok = false;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkW* sl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, (void**)&sl);
    if (SUCCEEDED(hr) && sl) {
        sl->SetPath(target.c_str());
        sl->SetWorkingDirectory(dir.c_str());
        sl->SetDescription(L"王的五笔 设置");
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf)) && pf) {
            if (SUCCEEDED(pf->Save(lnk.c_str(), TRUE))) ok = true;
            pf->Release();
        }
        sl->Release();
    }
    if (SUCCEEDED(hrInit)) CoUninitialize();
    if (!ok) err = L"创建开始菜单快捷方式失败";
    return ok;
}

// ---------- 安装步骤（UI 向导与静默安装共用） ----------
static std::wstring todayYmd() {
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    wchar_t buf[16] = {};
    swprintf(buf, 16, L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay);
    return buf;
}
static bool writeUninstallRegistry(const std::wstring& dir) {
    const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WubiIME";
    std::wstring installer = dir + L"\\王的五笔安装程序.exe";
    std::wstring manager = dir + L"\\王的五笔设置.exe";
    setRegStr(HKEY_CURRENT_USER, key, L"DisplayName", L"王的五笔（五笔86）");
    setRegStr(HKEY_CURRENT_USER, key, L"DisplayVersion", WUBI_VERSION_STR);
    setRegStr(HKEY_CURRENT_USER, key, L"Publisher", WUBI_BRAND);
    setRegStr(HKEY_CURRENT_USER, key, L"InstallLocation", dir);
    setRegStr(HKEY_CURRENT_USER, key, L"DisplayIcon", manager);
    setRegStr(HKEY_CURRENT_USER, key, L"UninstallString", L"\"" + installer + L"\" --uninstall");
    setRegStr(HKEY_CURRENT_USER, key, L"QuietUninstallString", L"\"" + installer + L"\" --uninstall");
    setRegStr(HKEY_CURRENT_USER, key, L"InstallDate", todayYmd());
    setRegDword(HKEY_CURRENT_USER, key, L"NoModify", 1);
    setRegDword(HKEY_CURRENT_USER, key, L"NoRepair", 1);
    setRegDword(HKEY_CURRENT_USER, key, L"EstimatedSize", 12360);
    return true;
}

// 装完立刻把引擎拉起来预热词库。
// 引擎是独立常驻进程，冷启动要先把 20 万行词库解析成索引（本机实测数秒）。
// 如果等用户第一次按键时才由壳把它拉起来，那几秒就等在他的输入框上 ——
// 这就是"安装完成后首次打字卡"的直接原因。这里提前起好，用户装完再去打字，
// 引擎通常已经读完索引，体感上就没有那一下。
static void startEngineForWarmUp(const std::wstring& dir) {
    std::wstring exe = dir + L"\\WubiEngine.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    // 不用 ShellExecuteExW：它会走 Shell/COM 并泵消息，可能让安装进度定时器重入
    // （g_step 还没递增，同一步被嵌套执行，最终栈溢出 0xc00000fd）。
    std::wstring cmd = L"\"" + exe + L"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    if (CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

// 开机自启引擎：登录后它先把词库读好，之后随打随有，不会再出现"开机后
// 第一次打字卡一下"。输入法引擎常驻是各家通行的做法（微软拼音 ChsIME、
// 搜狗输入法都有常驻进程），而且这里本来就是单实例常驻设计。
static void writeRunEntry(const std::wstring& dir) {
    setRegStr(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
              L"WubiEngine", L"\"" + dir + L"\\WubiEngine.exe\"");
}
static void removeRunEntry() {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        RegDeleteValueW(k, L"WubiEngine");
        RegCloseKey(k);
    }
}

// 旧词库没搬过来时不许删旧 data：宁可留个文件夹，也不能把用户攒的词库清空
static bool g_keepOldData = false;

static void removeDirRecursive(const std::wstring& dir, std::vector<std::wstring>& failed);
static int killEngineProcesses();
static void purgeSupersededInstall(const std::wstring& currentDir);

static bool runInstallStep(const std::wstring& dir, int step, std::wstring& err) {
    switch (step) {
    case 0: {
        std::wstring dataDir = dir + L"\\data";
        if (!CreateDirectoryW(dir.c_str(), nullptr)) {
            DWORD e = GetLastError();
            if (e != ERROR_ALREADY_EXISTS) {
                err = extractErrText(e, dir, L"（创建安装目录）");
                return false;
            }
        }
        CreateDirectoryW(dataDir.c_str(), nullptr);
        DWORD werr = ERROR_SUCCESS;
        if (!extractRes(IDR_PAYLOAD_DLL, dir + L"\\WubiIME.dll", &werr)) {
            err = extractErrText(werr, dir, L"WubiIME.dll");
            return false;
        }
        // 32 位壳：64 位 DLL 无法被 x86 宿主加载，企业微信 / 旧版 Office / 部分 Electron
        // 客户端走的就是这条路。两份 DLL 同名不同名，靠注册表各自指向，互不干扰。
        if (!extractRes(IDR_PAYLOAD_DLL_X86, dir + L"\\WubiIME_x86.dll", &werr)) {
            err = extractErrText(werr, dir, L"WubiIME_x86.dll");
            return false;
        }
        // v1.6.0 起逻辑与词库在独立引擎进程里：壳（DLL）只负责收键/画候选/转发，
        // 升级时只需重启 WubiEngine.exe，不必重启每个宿主程序。
        if (!extractRes(IDR_PAYLOAD_ENGINE, dir + L"\\WubiEngine.exe", &werr)) {
            err = extractErrText(werr, dir, L"WubiEngine.exe");
            return false;
        }
        // 输入法图标必须与 DLL 同目录，注册代码会从这里找 logo.ico 写进 IconFile。
        // 以前安装包没带这个文件，干净机器装完图标是系统默认的。
        if (!extractRes(IDR_PAYLOAD_ICON, dir + L"\\logo.ico", &werr)) {
            err = extractErrText(werr, dir, L"logo.ico");
            return false;
        }
        return true;
    }
    case 1: {
        // 覆盖安装 / 修复时保留已在线更新的词库：用户可能已通过「检查并更新词库」获得新词条，
        // 升级程序不应把它们冲掉；仅当词库缺失或明显损坏（< 200KB）时才释放内置词库。
        std::wstring dst = dir + L"\\data\\wubi86.txt";
        WIN32_FILE_ATTRIBUTE_DATA fad = {};
        const bool dictOk = GetFileAttributesExW(dst.c_str(), GetFileExInfoStandard, &fad) &&
                            fad.nFileSizeHigh == 0 && fad.nFileSizeLow >= 200u * 1024u;
        if (!dictOk) {
            DWORD derr = ERROR_SUCCESS;
            if (!extractRes(IDR_PAYLOAD_DICT, dst, &derr)) {
                err = extractErrText(derr, dir + L"\\data", L"wubi86.txt");
                return false;
            }
        }
        // 同源拼音词库必须和五笔词库一起释放；升级自 1.7.77 时旧词库还在，
        // 只要旧词库与内置词库同源，这份拼音词库就能直接启用。
        std::wstring pyDst = dir + L"\\data\\pinyin86.txt";
        WIN32_FILE_ATTRIBUTE_DATA pyFad = {};
        if (!GetFileAttributesExW(pyDst.c_str(), GetFileExInfoStandard, &pyFad) ||
            pyFad.nFileSizeHigh != 0 || pyFad.nFileSizeLow < 1000u * 1024u) {
            DWORD perr = ERROR_SUCCESS;
            if (!extractRes(IDR_PAYLOAD_PINYIN, pyDst, &perr)) {
                err = extractErrText(perr, dir + L"\\data", L"pinyin86.txt");
                return false;
            }
        }
        return true;
    }
    case 2: {
        DWORD merr = ERROR_SUCCESS;
        if (!extractRes(IDR_PAYLOAD_MANAGER, dir + L"\\王的五笔设置.exe", &merr)) {
            err = extractErrText(merr, dir, L"王的五笔设置.exe");
            return false;
        }
        std::wstring self = selfPath();
        std::wstring inst = dir + L"\\王的五笔安装程序.exe";
        if (_wcsicmp(self.c_str(), inst.c_str()) != 0) {
            if (!CopyFileW(self.c_str(), inst.c_str(), FALSE)) {
                err = L"写入安装/修复入口失败";
                return false;
            }
        }
        DeleteFileW((dir + L"\\卸载五笔86.exe").c_str());   // 清理旧版遗留副本
        DeleteFileW((dir + L"\\墨码五笔设置.exe").c_str()); // 清理旧品牌文件
        DeleteFileW((dir + L"\\墨码五笔安装程序.exe").c_str());
        DeleteFileW((dir + L"\\卸载墨码五笔.exe").c_str());
        return true;
    }
    case 3: {
        // 系统级注册（HKLM）：Win10/11 只承认系统级 TSF 注册；已注册且指向当前 DLL 时跳过，不重复弹 UAC。
        // 64 / 32 两份视图要分别判断：只修好 64 位就跳过提权，会导致 32 位宿主永远注册不上。
        // 先记下旧 CLSID 清单（提权清理后 HKLM 里的旧登记会消失，第 4 步清用户列表还要用），
        // 提权注册新 CLSID 时一并清理旧 CLSID 的系统级登记，已打开的程序切换输入法就会
        // 重新加载新版 DLL，不需要重启程序或注销。
        g_oldWubiCls.clear();
        collectOtherWubiClsids(g_oldWubiCls);
        // 必须在提权清理旧系统登记之前先清用户输入法列表：旧 CLSID 还在注册表里时
        // 才能通过 InprocServer32 认出它们，否则删完系统登记后用户列表里就会留下
        // 没有 CLSID/TIP 的死条目（Ctrl+Shift 要按多次才能跨过）。
        removeOldWubiUserEntries();
        std::wstring dllPath = dir + L"\\WubiIME.dll";
        std::wstring dllX86 = dir + L"\\WubiIME_x86.dll";
        bool need64 = !machineRegisteredTo(dllPath);
        bool need32 = GetFileAttributesW(dllX86.c_str()) != INVALID_FILE_ATTRIBUTES &&
                      !machineRegisteredToX86(dllX86);
        bool needCleanOld = !g_oldWubiCls.empty();
        if (need64 || need32 || needCleanOld) {
            std::wstring args = L"--register-machine --dir=\"" + dir + L"\"";
            std::wstring e2;
            if (!runElevatedSelf(args, e2)) {
                err = e2;
                return false;
            }
            if (!machineRegisteredTo(dllPath)) {
                err = L"注册系统输入法后未能在系统注册表中检出「王的五笔」";
                return false;
            }
            if (GetFileAttributesW(dllX86.c_str()) != INVALID_FILE_ATTRIBUTES && !machineRegisteredToX86(dllX86)) {
                err = L"32 位组件注册失败（WOW6432Node 未写入）：32 位程序里将看不到「王的五笔」";
                return false;
            }
        }
        return true;
    }
    case 4: {
        // 清理旧版按用户注册的残留，避免与系统级注册重复
        removeOldWubiUserEntries();
        for (const auto& c : g_oldWubiCls) {
            RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(L"Software\\Classes\\CLSID\\") + c).c_str());
            RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(L"Software\\Microsoft\\CTF\\TIP\\") + c).c_str());
        }
        {
            std::wstring cls = std::wstring(L"Software\\Classes\\CLSID\\") + CLSID_STR;
            std::wstring tip = std::wstring(L"Software\\Microsoft\\CTF\\TIP\\") + CLSID_STR;
            RegDeleteTreeW(HKEY_CURRENT_USER, cls.c_str());
            RegDeleteTreeW(HKEY_CURRENT_USER, tip.c_str());
        }
        // 把「王的五笔」加入当前用户的输入法列表（Win+Space / 设置→添加键盘 可见）
        if (!addToUserLanguageList()) {
            err = L"未能把「王的五笔」加入系统输入法列表（安装后可在「王的五笔设置」点「添加到输入法列表」重试）";
            return false;
        }
        refreshWubiInputMethodOverride();
        return true;
    }
    case 5: {
        writeUninstallRegistry(dir);
        std::wstring e2;
        if (!createStartMenuShortcut(dir, e2)) {
            err = e2;
            return false;
        }
        {   // 清理旧品牌的开始菜单快捷方式
            wchar_t buf[MAX_PATH] = {};
            if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, buf)))
                DeleteFileW((std::wstring(buf) + L"\\墨码五笔设置.lnk").c_str());
        }
        // 最后一步：停掉旧引擎、清走旧版本目录、启动新引擎预热。
        // 以前刻意不杀旧引擎，结果升级后旧引擎一直常驻，新版引擎和壳的修复都上不来；
        // 旧壳虽然还映射在已打开进程里，但旧 CLSID 的列表条目已在第 3 步摘除，
        // 用户切一下「王的五笔」就会加载新 CLSID 的新 DLL，旧目录可以直接清走。
        killEngineProcesses();
        purgeSupersededInstall(dir);
        killEngineProcesses();
        writeRunEntry(dir);
        startEngineForWarmUp(dir);
        return true;
    }
    default:
        return true;
    }
}
static bool doSilentInstall(const std::wstring& dir) {
    std::wstring err;
    for (int i = 0; i < 6; ++i) {
        if (!runInstallStep(dir, i, err)) return false;
    }
    return true;
}
// ============ 卸载辅助：结束引擎 / 递归删目录 / 自删收尾 ============
// 卸载的第一道坎：引擎是独立进程，不会随安装程序一起结束。
// 它活着时 WubiEngine.exe 和 data\wubi86.txt 都被占用，DeleteFileW 必然失败；
// 旧代码失败后只调 MoveFileEx(MOVEFILE_DELAY_UNTIL_REBOOT)，而这一步要管理员权限，
// 普通用户下静默失败且没检查返回值 —— 表现就是"卸载说完成了，文件夹却删不掉"。
static int killEngineProcesses() {
    int killed = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, L"WubiEngine.exe") != 0) continue;
                HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                if (!h) continue;
                if (TerminateProcess(h, 0)) {
                    ++killed;
                    WaitForSingleObject(h, 3000);   // 等句柄真正释放，否则紧接着的删除还是失败
                }
                CloseHandle(h);
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }
    if (killed) Sleep(200);
    return killed;
}

// TSF 输入法的 DLL 会被每一个支持输入法的程序映射进内存（豆包、飞书、钉钉、浏览器、
// explorer…）。这些进程不退出，DLL 就删不掉，弹窗会说"文件已在 XXX 中打开"。
// 但 Windows 允许对已映射的文件做同卷 MoveFile —— 只改目录项、不碰文件内容，
// 进程照常运行，原目录立刻就能删。挪到 TEMP 后交给系统清理带走。
static bool relocateToTemp(const std::wstring& path) {
    wchar_t tmp[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, tmp)) return false;
    std::wstring base = path;
    size_t p = base.find_last_of(L"\\/");
    if (p != std::wstring::npos) base = base.substr(p + 1);
    // 带上进程号，避免同名文件互相覆盖
    std::wstring dst = std::wstring(tmp) + L"wubi_leftover_" +
                       std::to_wstring(GetCurrentProcessId()) + L"_" + base;
    if (!MoveFileExW(path.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) return false;
    // 有管理员权限时顺手排进重启删除；没有也无所谓，TEMP 本来就会被系统清理
    MoveFileExW(dst.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    return true;
}

// 递归删目录。必须识别 reparse point：旧版本目录里的 data 可能是指向共享词库的 junction，
// 直接进去会把别的版本正在用的词库一起删掉，所以碰到链接只删链接本身。
//
// 注意：必须先把目录项全部读进 vector 再逐个删。以前是在 FindNextFile 循环里直接删，
// 删掉的项会让后续枚举错位，结果只删掉前几个文件 —— 实测就只删了 DLL、剩下四个文件还在。
static void removeDirRecursive(const std::wstring& dir, std::vector<std::wstring>& failed) {
    std::vector<std::wstring> items;
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..") continue;
            items.push_back(dir + L"\\" + name);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (auto& full : items) {
        DWORD attr = GetFileAttributesW(full.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) continue;
        if (attr & FILE_ATTRIBUTE_REPARSE_POINT) {
            RemoveDirectoryW(full.c_str());
            continue;
        }
        if (attr & FILE_ATTRIBUTE_DIRECTORY) {
            removeDirRecursive(full, failed);
            continue;
        }
        SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (DeleteFileW(full.c_str())) continue;
        if (GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES) continue;  // 已经没了
        if (relocateToTemp(full)) continue;   // 被宿主进程映射的 DLL：同卷挪走
        failed.push_back(full);
    }
    RemoveDirectoryW(dir.c_str());
}

// 升级装到新目录后收拾旧东西：更早的版本目录、以及 1.7.55 及以前平铺在根目录的散落文件。
// 被宿主进程映射着的旧 DLL 这一段删不掉，不报错留着，等下次宿主重开后的升级再收。
// 只动安装根目录下已知的文件名与子目录，不碰用户自己的任何东西。
static void purgeSupersededInstall(const std::wstring& currentDir) {
    std::wstring root = baseRootOf(currentDir);
    if (_wcsicmp(root.c_str(), currentDir.c_str()) == 0) return;
    static const wchar_t* kLoose[] = {
        L"WubiIME.dll", L"WubiIME_x86.dll", L"WubiEngine.exe",
        L"王的五笔设置.exe", L"王的五笔安装程序.exe", L"logo.ico", L"engine.log",
        L"WubiIME.dll.old", L"WubiIME_x86.dll.old", L"WubiEngine.exe.old",
        L"王的五笔设置.exe.old", L"王的五笔安装程序.exe.old",
    };
    for (size_t i = 0; i < sizeof(kLoose) / sizeof(kLoose[0]); ++i) {
        std::wstring p = root + L"\\" + kLoose[i];
        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (!DeleteFileW(p.c_str())) relocateToTemp(p);
    }
    std::vector<std::wstring> subs;
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (fd.cFileName[0] == L'.') continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            std::wstring full = root + L"\\" + fd.cFileName;
            if (_wcsicmp(full.c_str(), currentDir.c_str()) == 0) continue;
            if (_wcsicmp(fd.cFileName, L"data") == 0) continue;   // 旧布局词库：迁移完再删
            subs.push_back(full);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (size_t i = 0; i < subs.size(); ++i) {
        std::vector<std::wstring> failed;
        removeDirRecursive(subs[i], failed);
    }
    // 旧布局的词库目录：确认新目录已经把词库接过去了才删，否则宁可留着（用户攒的词库不能丢）
    std::wstring oldData = root + L"\\data";
    std::wstring migrated = currentDir + L"\\data\\wubi86.txt";
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    bool dictReady = GetFileAttributesExW(migrated.c_str(), GetFileExInfoStandard, &fad) &&
                     fad.nFileSizeHigh == 0 && fad.nFileSizeLow >= 200u * 1024u;
    if (dictReady && !g_keepOldData && GetFileAttributesW(oldData.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::vector<std::wstring> failed;
        removeDirRecursive(oldData, failed);
    }
}

// 正在运行的安装程序删不掉自己，所以复制一份到 TEMP，由副本在本进程退出后收尾。
// 这样不用"重启后删除"，用户点完卸载目录就真的没了。
static bool scheduleSelfPurge(const std::wstring& dir) {
    std::wstring self = selfPath();
    wchar_t tmp[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, tmp)) return false;
    std::wstring copy = std::wstring(tmp) + L"wubi_purge_" + std::to_wstring(GetCurrentProcessId()) + L".exe";
    if (!CopyFileW(self.c_str(), copy.c_str(), FALSE)) return false;
    std::wstring args = L"--purge-dir --dir=\"" + dir + L"\"";
    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_FLAG_NO_UI;
    sei.lpFile = copy.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    return ShellExecuteExW(&sei) != FALSE;
}

// 当前进程是否已提权
static bool isElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION te = {};
    DWORD sz = sizeof(te);
    bool res = false;
    if (GetTokenInformation(tok, TokenElevation, &te, sz, &sz)) res = te.TokenIsElevated != 0;
    CloseHandle(tok);
    return res;
}

// 目录存在但当前权限写不进去（如 C:\Program Files）。与 dirWritable 的区别是
// 不会顺手创建目录 —— 卸载时目录不存在属于已清干净，不该被这个判断创建出来。
static bool dirNeedsElevation(const std::wstring& dir) {
    if (GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    std::wstring probe = dir + L"\\.wubi_write_probe";
    HANDLE f = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (f == INVALID_HANDLE_VALUE) return true;
    CloseHandle(f);
    return false;
}

static bool doUninstall(const std::wstring& dirOverride = L"") {
    std::wstring dir = !dirOverride.empty() ? dirOverride : detectInstallDir();
    if (dir.empty()) dir = defaultInstallDir();
    std::wstring dllPath = dir + L"\\WubiIME.dll";

    // 装在 C:\Program Files 这类受保护目录时，普通权限连文件都删不动，
    // 这里先申请管理员权限重跑一遍，免得又出现"卸载完目录还在"。
    if (dirNeedsElevation(dir) && !isElevated()) {
        std::wstring e;
        if (runElevatedSelf(L"--uninstall --dir=\"" + dir + L"\"", e)) return true;
    }

    std::vector<std::wstring> oldClsForUninstall;
    collectOtherWubiClsids(oldClsForUninstall);

    // 0) 先结束引擎，再把壳 DLL 弄掉，最后再杀一次。
    //    只杀引擎不够：宿主程序内存里的旧壳会立刻把引擎重新拉起来（实测 PID 会变、词库又被占住）。
    //    关键动作是让 WubiIME.dll 的目录项先消失 —— 引擎启动时会检查它，不在了就自己退出。
    killEngineProcesses();
    {
        std::wstring shim = dir + L"\\WubiIME.dll";
        if (!DeleteFileW(shim.c_str()) &&
            GetFileAttributesW(shim.c_str()) != INVALID_FILE_ATTRIBUTES) {
            relocateToTemp(shim);   // 被宿主映射删不掉时同卷挪走，同样让目录项消失
        }
    }
    killEngineProcesses();

    // 1) 从当前用户的输入法列表移除（普通权限即可）
    removeFromUserLanguageList();

    // 2) 清理系统级注册（需要管理员权限，会弹出一次确认）
    // 这里以前忽略返回值：UAC 被取消时静默失败，HKLM 里的 CLSID/TIP 全部留着，
    // 而 DLL 已被删掉，切到该输入法必然加载失败。现在必须把结果带出去。
    bool machineClean = true;
    std::wstring machineErr;
    {
        std::wstring cls = std::wstring(L"Software\\Classes\\CLSID\\") + CLSID_STR;
        std::wstring tip = std::wstring(L"Software\\Microsoft\\CTF\\TIP\\") + CLSID_STR;
        if (regKeyExists(HKEY_LOCAL_MACHINE, cls.c_str()) || regKeyExists(HKEY_LOCAL_MACHINE, tip.c_str())) {
            machineClean = runElevatedSelf(L"--unregister-machine --dir=\"" + dir + L"\"", machineErr);
            if (machineClean) {
                machineClean = !regKeyExists(HKEY_LOCAL_MACHINE, cls.c_str()) &&
                               !regKeyExists(HKEY_LOCAL_MACHINE, tip.c_str());
                if (!machineClean) machineErr = L"系统级注册仍然存在（HKLM 未被清理）";
            }
        }
    }

    // 3) 清理按用户注册的旧残留与卸载项
    HMODULE mod = LoadLibraryW(dllPath.c_str());
    if (mod) {
        typedef HRESULT (STDAPICALLTYPE *REGPROC)(void);
        REGPROC unreg = (REGPROC)GetProcAddress(mod, "DllUnregisterServer");
        if (unreg) unreg();
        FreeLibrary(mod);
    }
    std::wstring cls = std::wstring(L"Software\\Classes\\CLSID\\") + CLSID_STR;
    RegDeleteTreeW(HKEY_CURRENT_USER, cls.c_str());
    std::wstring tip = std::wstring(L"Software\\Microsoft\\CTF\\TIP\\") + CLSID_STR;
    RegDeleteTreeW(HKEY_CURRENT_USER, tip.c_str());
    for (const auto& c : oldClsForUninstall) {
        RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(L"Software\\Classes\\CLSID\\") + c).c_str());
        RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(L"Software\\Microsoft\\CTF\\TIP\\") + c).c_str());
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WubiIME");
    removeRunEntry();   // 开机自启项必须一起清掉，否则卸载后登录时还会去找已删除的引擎

    std::wstring lnk = startMenuLnkPath();
    if (!lnk.empty()) DeleteFileW(lnk.c_str());
    {
        // 桌面的那个快捷方式以前漏删，卸载后桌面上还留着图标，点它只会报找不到文件
        wchar_t buf[MAX_PATH] = {};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, buf)))
            DeleteFileW((std::wstring(buf) + L"\\王的五笔设置.lnk").c_str());
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, buf))) {
            DeleteFileW((std::wstring(buf) + L"\\墨码五笔设置.lnk").c_str());
            DeleteFileW((std::wstring(buf) + L"\\王的五笔设置.lnk").c_str());
        }
    }

    // 整个安装目录递归删除。以前是按固定文件名清单逐个删，新增文件就漏；
    // 而且删不掉时只排队到重启，普通权限下那步还会静默失败。
    std::vector<std::wstring> failed;
    removeDirRecursive(dir, failed);
    if (!failed.empty()) {
        // 刚才那一轮里，残留宿主可能又拉起了引擎并占住词库，收掉后重试一轮
        killEngineProcesses();
        std::vector<std::wstring> retry;
        removeDirRecursive(dir, retry);
        failed = retry;
    }
    if (!failed.empty()) {
        // 剩下的基本都是"正在运行的安装程序自己"。交给 TEMP 副本在父进程退出后再收尾一轮，
        // 第三方程序还占着的文件由副本排队到重启删除。
        scheduleSelfPurge(dir);
    }
    // 版本化安装后，安装根目录下还留着别的版本子目录和旧布局散落的文件，一起收干净，
    // 否则卸载完 %LOCALAPPDATA%\WubiIME 里会剩一堆旧版本文件夹。
    {
        std::wstring root = baseRootOf(dir);
        if (_wcsicmp(root.c_str(), dir.c_str()) != 0) {
            purgeSupersededInstall(dir);
            killEngineProcesses();
            std::vector<std::wstring> rootFailed;
            removeDirRecursive(root, rootFailed);
            if (!rootFailed.empty()) {
                std::vector<std::wstring> retry2;
                removeDirRecursive(root, retry2);
                for (size_t i = 0; i < retry2.size(); ++i) failed.push_back(retry2[i]);
            }
        }
    }
    if (!machineClean) {
        // 让调用方把失败明确报出来，不再"看着卸载成功、实际系统里还注册着"
        OutputDebugStringW((L"[uninstall] " + machineErr + L"\n").c_str());
        return false;
    }
    return true;
}

// ======================= 向导界面 =======================
namespace {

static const int CW = 700, CH = 616, MARGIN = 0;

struct Region { RECT r; int id; };

enum {
    R_NONE = 0,
    R_CLOSE = 1,
    R_AGREE = 2, R_DISAGREE,
    R_BROWSE, R_DEFAULTDIR,
    R_BACK, R_NEXT, R_CANCEL, R_INSTALL, R_FINISH, R_OPENSYS, R_RUNCHK, R_FAILCLOSE
};

static HWND        g_hwnd = nullptr;
static double      g_s = 1.0;
static int         g_cardW = 0, g_cardH = 0, g_margin = 0, g_winW = 0, g_winH = 0;
static int         g_posX = 0, g_posY = 0;
static Bitmap*     g_logo = nullptr;

static RECT rcClose{}, rcStep[4]{}, rcLicCard{}, rcRadioAgree{}, rcRadioDisagree{};
static RECT rcDirBox{}, rcBrowse{}, rcDefaultDir{};
static RECT rcProgressTrack{}, rcRunChk{};
static RECT rcBtnLeft{}, rcBtnSec{}, rcBtnPrimary{}, rcBtnTertiary{};
static RECT rcDonePath{}, rcDoneNext{};

static std::vector<Region> g_regions;
static int    g_page = 0;
static int    g_hover = R_NONE, g_pressed = R_NONE;
static bool   g_dragging = false;
static POINT  g_dragCursor{}, g_dragWin{};
static bool   g_tracking = false;
static int    g_agree = 0;            // 0 未选 1 同意 -1 不同意
static std::wstring g_dir;
static std::wstring g_target;         // 本次实际写入的版本目录（g_dir 只是用户看到的根目录）
static bool   g_wasInstalled = false;
static int    g_step = 0;             // 已完成的安装步骤数（0..5）
static bool   g_installing = false;
static bool   g_stepRunning = false;  // 正在同步执行一个安装步骤（防定时器重入）
static bool   g_failed = false;
static std::wstring g_err;
static bool   g_runAfter = true;
static int    g_licScroll = 0, g_licMax = 0;

static void makeRoundRect(GraphicsPath& p, const RectF& r, REAL radius);
static void fillRound(Graphics& g, const RectF& r, REAL radius, const Color& c);
static void strokeRound(Graphics& g, const RectF& r, REAL radius, const Color& c, REAL width);

static int S(double v) { return R0(v * g_s); }
static RECT SRect(double x, double y, double w, double h) {
    RECT r = { S(x), S(y), S(x + w), S(y + h) };
    return r;
}
static RectF RF(const RECT& r) {
    return RectF((REAL)r.left, (REAL)r.top, (REAL)(r.right - r.left), (REAL)(r.bottom - r.top));
}
static RectF RF2(double x, double y, double w, double h) {
    return RectF((REAL)S(x), (REAL)S(y), (REAL)S(w), (REAL)S(h));
}
static Color Col(int r, int g, int b, int a = 255) {
    return Color((BYTE)a, (BYTE)r, (BYTE)g, (BYTE)b);
}

static void computeGeom() {
    g_s = uiScaleDpi() / 96.0;
    if (g_s < 0.75) g_s = 0.75;
    g_cardW = S(CW);
    g_cardH = S(CH);
    g_margin = S(MARGIN);
    g_winW = g_cardW + g_margin * 2;
    g_winH = g_cardH + g_margin * 2;

    rcClose = SRect(634, 20, 32, 32);
    for (int i = 0; i < 4; ++i) rcStep[i] = SRect(34 + i * 158, 102, 148, 28);
    rcLicCard = SRect(34, 206, 632, 236);
    rcRadioAgree = SRect(34, 456, 632, 34);
    rcRadioDisagree = SRect(34, 494, 632, 34);

    rcDirBox = SRect(34, 236, 632, 52);
    rcBrowse = SRect(568, 246, 86, 32);
    rcDefaultDir = SRect(34, 302, 112, 26);
    rcRunChk = SRect(34, 462, 500, 34);
    rcDonePath = SRect(34, 236, 632, 52);
    rcDoneNext = SRect(34, 304, 632, 146);

    rcProgressTrack = SRect(34, 214, 632, 14);
    rcBtnLeft = SRect(34, 558, 108, 42);
    rcBtnSec = SRect(392, 558, 120, 42);
    rcBtnPrimary = SRect(522, 558, 144, 42);
    rcBtnTertiary = SRect(352, 558, 160, 42);
}

static void buildRegions() {
    g_regions.clear();
    auto add = [](const RECT& r, int id) { g_regions.push_back({ r, id }); };
    if (!g_installing) add(rcClose, R_CLOSE);
    if (g_page == 0) {
        add(rcRadioAgree, R_AGREE);
        add(rcRadioDisagree, R_DISAGREE);
        add(rcBtnSec, R_CANCEL);
        add(rcBtnPrimary, R_NEXT);
    } else if (g_page == 1) {
        add(rcBrowse, R_BROWSE);
        add(rcDefaultDir, R_DEFAULTDIR);
        add(rcBtnLeft, R_BACK);
        add(rcBtnSec, R_CANCEL);
        add(rcBtnPrimary, R_INSTALL);
    } else if (g_page == 2) {
        if (g_failed) add(rcBtnPrimary, R_FAILCLOSE);
    } else if (g_page == 3) {
        add(rcRunChk, R_RUNCHK);
        add(rcBtnTertiary, R_OPENSYS);
        add(rcBtnPrimary, R_FINISH);
    }
}
static bool regionEnabled(int id) {
    if (id == R_NEXT) return g_agree == 1;
    return true;
}
static int hitTest(int x, int y) {
    POINT p = { x, y };
    for (auto it = g_regions.rbegin(); it != g_regions.rend(); ++it) {
        if (PtInRect(&it->r, p)) return it->id;
    }
    return R_NONE;
}

// ---------- 绘图基础 ----------
void makeRoundRect(GraphicsPath& p, const RectF& r, REAL radius) {
    REAL rad = radius;
    REAL maxR = std::min(r.Width, r.Height) / 2.0f;
    if (rad > maxR) rad = maxR;
    if (rad <= 0.1f) { p.AddRectangle(r); return; }
    REAL d = rad * 2.0f;
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    p.CloseFigure();
}
void fillRound(Graphics& g, const RectF& r, REAL radius, const Color& c) {
    GraphicsPath p; makeRoundRect(p, r, radius);
    SolidBrush br(c); g.FillPath(&br, &p);
}
void strokeRound(Graphics& g, const RectF& r, REAL radius, const Color& c, REAL width) {
    GraphicsPath p; makeRoundRect(p, r, radius);
    Pen pen(c, width); g.DrawPath(&pen, &p);
}
struct FontCache {
    FontFamily* fam = nullptr;
    std::vector<std::pair<long long, std::unique_ptr<Font>>> items;
    Font& get(double px, bool bold) {
        long long key = (long long)std::llround(px * 100.0) * 2 + (bold ? 1 : 0);
        for (auto& kv : items) if (kv.first == key) return *kv.second;
        items.push_back({ key, std::make_unique<Font>(fam, (REAL)px,
                            bold ? FontStyleBold : FontStyleRegular, UnitPixel) });
        return *items.back().second;
    }
};
static void txt(Graphics& g, FontCache& fc, const std::wstring& s, double px, bool bold,
                const Color& c, double x, double y, double w, double h,
                StringAlignment hAlign = StringAlignmentNear,
                StringAlignment vAlign = StringAlignmentCenter, bool ellipsis = true) {
    StringFormat f;
    f.SetAlignment(hAlign);
    f.SetLineAlignment(vAlign);
    f.SetFormatFlags(StringFormatFlagsNoWrap);
    if (ellipsis) f.SetTrimming(StringTrimmingEllipsisCharacter);
    SolidBrush br(c);
    g.DrawString(s.c_str(), (INT)s.size(), &fc.get(px * g_s, bold), RF2(x, y, w, h), &f, &br);
}
static void drawButton(Graphics& g, FontCache& fc, const RECT& rc, const std::wstring& label,
                       int style, bool enabled, int id, double fontSize = 13.5) {
    // style: 0 次要（白底描边） 1 主要（蓝色）
    RectF r = RF(rc);
    bool hover = enabled && g_hover == id;
    bool press = enabled && g_pressed == id;
    REAL rad = (REAL)S(10);
    Color bg, fg, border;
    if (style == 1) {
        border = Col(0, 0, 0, 0);
        if (!enabled) {
            bg = Col(226, 232, 240);
            fg = Col(100, 116, 139);
        } else {
            bg = press ? Col(30, 64, 175) : (hover ? Col(29, 78, 216) : Col(37, 99, 235));
            fg = Col(255, 255, 255);
        }
    } else {
        border = Col(203, 213, 225);
        bg = !enabled ? Col(248, 250, 252)
                      : (press ? Col(226, 232, 240) : (hover ? Col(241, 245, 249) : Col(255, 255, 255)));
        fg = enabled ? Col(30, 41, 59) : Col(148, 163, 184);
    }
    fillRound(g, r, rad, bg);
    if (border.GetA() > 0) strokeRound(g, r, rad, border, 1.2f);
    StringFormat f;
    f.SetAlignment(StringAlignmentCenter);
    f.SetLineAlignment(StringAlignmentCenter);
    f.SetFormatFlags(StringFormatFlagsNoWrap);
    SolidBrush br(fg);
    g.DrawString(label.c_str(), (INT)label.size(), &fc.get(fontSize * g_s, style == 1), r, &f, &br);
}

// ---------- 头部 / 步骤条 / 页脚 ----------
static void drawHeader(Graphics& g, FontCache& fc) {
    const double s = g_s;
    {
        RectF band(0, 0, (REAL)g_cardW, (REAL)S(88));
        LinearGradientBrush lg(PointF(0, 0), PointF((REAL)g_cardW, (REAL)S(88)),
                               Col(241, 246, 255), Col(255, 255, 255));
        g.FillRectangle(&lg, band);
        Pen sep(Col(226, 232, 240), 1.0f);
        g.DrawLine(&sep, 0.0f, (REAL)S(88), (REAL)g_cardW, (REAL)S(88));
    }
    if (g_logo) {
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.DrawImage(g_logo, RF2(34, 19, 48, 48));
    }
    txt(g, fc, WUBI_BRAND, 23.5, true, Col(15, 23, 42), 96, 16, 360, 34);
    txt(g, fc, std::wstring(L"五笔86 · 原生 TSF 输入法 · 安装程序  v") + WUBI_VERSION_STR, 12.8, false,
        Col(71, 85, 105), 96, 51, 520, 22);

    RectF cr = RF(rcClose);
    if (!g_installing && g_hover == R_CLOSE) fillRound(g, cr, cr.Height / 2, Col(226, 232, 240));
    if (!g_installing) {
        REAL cx = cr.X + cr.Width / 2, cy = cr.Y + cr.Height / 2;
        REAL d = 6.5f * (REAL)s;
        Pen xp(Col(71, 85, 105), 1.9f * (REAL)s);
        xp.SetStartCap(LineCapRound);
        xp.SetEndCap(LineCapRound);
        g.DrawLine(&xp, cx - d, cy - d, cx + d, cy + d);
        g.DrawLine(&xp, cx + d, cy - d, cx - d, cy + d);
    }

    // 步骤条
    const wchar_t* labels[4] = { L"许可协议", L"安装目录", L"正在安装", L"完成" };
    for (int i = 0; i < 4; ++i) {
        bool done = i < g_page;
        bool cur = i == g_page;
        RectF pill = RF(rcStep[i]);
        fillRound(g, pill, pill.Height / 2,
                  cur ? Col(37, 99, 235) : (done ? Col(219, 234, 254) : Col(238, 242, 247)));
        Color tx = cur ? Col(255, 255, 255) : (done ? Col(30, 64, 175) : Col(71, 85, 105));
        txt(g, fc, done ? L"✓" : std::to_wstring(i + 1), 11.6, true, tx,
            34 + i * 158 + 12, 102, 18, 28, StringAlignmentCenter);
        txt(g, fc, labels[i], 12.8, cur || done, tx, 34 + i * 158 + 32, 102, 108, 28);
        if (i < 3) {
            Pen ln(done ? Col(147, 197, 253) : Col(203, 213, 225), 2.0f * (REAL)s);
            REAL y = (REAL)S(116);
            g.DrawLine(&ln, (REAL)S(34 + i * 158 + 150), y, (REAL)S(34 + (i + 1) * 158 - 2), y);
        }
    }
}

static void drawFooter(Graphics& g, FontCache& fc) {
    Pen sep(Col(226, 232, 240), 1.0f);
    g.DrawLine(&sep, (REAL)S(34), (REAL)S(548), (REAL)S(666), (REAL)S(548));
    std::wstring hint;
    if (g_page == 0)
        hint = g_agree == 1 ? L"已同意许可协议，点击「下一步」继续"
             : (g_agree == -1 ? L"已选择不同意，请点击「取消」退出安装"
                              : L"请先阅读协议并选择“我同意”或“我不同意”");
    else if (g_page == 1) hint = L"仅注册输入法时需管理员确认，其余免提权";
    else if (g_page == 2) hint = g_failed ? L"安装失败" : L"安装过程中请勿关闭窗口";
    else hint = L"点击「完成」结束安装";
    double hx = g_page == 1 ? 156 : 34;          // 目录页左侧有「上一步」按钮，提示右移避免压字
    double hw = g_page == 1 ? 236 : 340;
    txt(g, fc, hint, g_page == 1 ? 11.0 : 12.5, false,
        g_page == 0 && g_agree == -1 ? Col(154, 52, 18) : Col(71, 85, 105), hx, 558, hw, 42);

    if (g_page == 0) {
        drawButton(g, fc, rcBtnSec, L"取消", 0, true, R_CANCEL);
        drawButton(g, fc, rcBtnPrimary, L"下一步", 1, g_agree == 1, R_NEXT);
    } else if (g_page == 1) {
        drawButton(g, fc, rcBtnLeft, L"上一步", 0, true, R_BACK);
        drawButton(g, fc, rcBtnSec, L"取消", 0, true, R_CANCEL);
        drawButton(g, fc, rcBtnPrimary, g_wasInstalled ? L"升级 / 重新安装" : L"安装", 1, true, R_INSTALL);
    } else if (g_page == 2) {
        if (g_failed) {
            drawButton(g, fc, rcBtnPrimary, L"关闭", 1, true, R_FAILCLOSE);
        } else {
            txt(g, fc, L"正在安装，请稍候…", 12.5, false, Col(71, 85, 105), 486, 558, 180, 42,
                StringAlignmentFar);
        }
    } else if (g_page == 3) {
        drawButton(g, fc, rcBtnTertiary, L"打开系统输入法设置", 0, true, R_OPENSYS, 12.8);
        drawButton(g, fc, rcBtnPrimary, L"完成", 1, true, R_FINISH);
    }
}

// ---------- 第 1 页：欢迎 + 许可协议 ----------
static void drawLicensePage(Graphics& g, FontCache& fc) {
    txt(g, fc, L"欢迎使用 王的五笔 安装向导", 21.5, true, Col(15, 23, 42), 34, 140, 560, 34);
    txt(g, fc, L"在继续安装之前，请阅读并同意以下最终用户许可协议。", 13.4, false, Col(51, 65, 85),
        34, 178, 620, 20);

    RectF card = RF(rcLicCard);
    fillRound(g, card, (REAL)S(10), Col(248, 250, 252));
    strokeRound(g, card, (REAL)S(10), Col(203, 213, 225), 1.0f);

    REAL pad = (REAL)S(16);
    RectF view(card.X + pad, card.Y + pad, card.Width - pad * 2 - (REAL)S(8), card.Height - pad * 2);
    g.SetClip(view, CombineModeReplace);
    Font& f = fc.get(13.0 * g_s, false);
    RectF layout(0, 0, view.Width - (REAL)S(10), 4000.0f), bounds;
    g.MeasureString(WUBI_LICENSE_TEXT, -1, &f, layout, &bounds);
    g_licMax = (int)std::max(0.0f, bounds.Height - view.Height + (REAL)S(8));
    if (g_licScroll > g_licMax) g_licScroll = g_licMax;
    if (g_licScroll < 0) g_licScroll = 0;
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentNear);
    fmt.SetLineAlignment(StringAlignmentNear);
    SolidBrush tb(Col(15, 23, 42));
    RectF drawRect(view.X, view.Y - (REAL)g_licScroll, view.Width - (REAL)S(10), 4000.0f);
    g.DrawString(WUBI_LICENSE_TEXT, -1, &f, drawRect, &fmt, &tb);
    g.ResetClip();
    if (g_licMax > 0) {
        REAL tx = view.GetRight() + (REAL)S(3);
        fillRound(g, RectF(tx, view.Y, (REAL)S(6), view.Height), (REAL)S(3), Col(226, 232, 240));
        REAL th = std::max((REAL)S(36), view.Height * view.Height / (view.Height + (REAL)g_licMax));
        REAL ty = view.Y + (view.Height - th) * ((REAL)g_licScroll / (REAL)g_licMax);
        fillRound(g, RectF(tx, ty, (REAL)S(6), th), (REAL)S(3), Col(100, 116, 139));
    }

    auto radio = [&](const RECT& rc, bool selected, bool hover, const wchar_t* label) {
        if (hover) {
            RectF hr((REAL)(rc.left - S(6)), (REAL)(rc.top + S(1)),
                     (REAL)(rc.right - rc.left + S(12)), (REAL)(rc.bottom - rc.top - S(2)));
            fillRound(g, hr, (REAL)S(8), Col(239, 246, 255));
        }
        REAL ry = (REAL)rc.top + ((REAL)(rc.bottom - rc.top) - (REAL)S(22)) / 2;
        RectF ring((REAL)rc.left + (REAL)S(4), ry, (REAL)S(22), (REAL)S(22));
        if (selected) {
            fillRound(g, ring, ring.Width / 2, Col(37, 99, 235));
            SolidBrush wb(Col(255, 255, 255));
            g.FillEllipse(&wb, ring.X + ring.Width * 0.30f, ring.Y + ring.Height * 0.30f,
                          ring.Width * 0.40f, ring.Height * 0.40f);
        } else {
            fillRound(g, ring, ring.Width / 2, Col(255, 255, 255));
            strokeRound(g, ring, ring.Width / 2, hover ? Col(37, 99, 235) : Col(148, 163, 184), 1.8f);
        }
        txt(g, fc, label, 13.6, selected, selected ? Col(29, 78, 216) : Col(15, 23, 42),
            (double)rc.left / g_s + 40.0, (double)rc.top / g_s, 580.0,
            (double)(rc.bottom - rc.top) / g_s);
    };
    radio(rcRadioAgree, g_agree == 1, g_hover == R_AGREE, L"我同意以上许可协议的条款，继续安装");
    radio(rcRadioDisagree, g_agree == -1, g_hover == R_DISAGREE, L"我不同意以上许可协议，退出安装");
}

// ---------- 第 2 页：选择安装目录 ----------
static void drawDirPage(Graphics& g, FontCache& fc) {
    txt(g, fc, L"选择安装位置", 21.5, true, Col(15, 23, 42), 34, 140, 560, 34);
    txt(g, fc, L"选择安装位置；注册系统输入法时会请求一次管理员权限（写入系统注册表项）。", 13.4, false,
        Col(51, 65, 85), 34, 178, 632, 20);
    txt(g, fc, L"安装目录", 13.5, true, Col(15, 23, 42), 34, 208, 200, 22);

    RectF box = RF(rcDirBox);
    fillRound(g, box, (REAL)S(10), Col(248, 250, 252));
    strokeRound(g, box, (REAL)S(10), Col(148, 163, 184), 1.2f);
    {
        REAL fx = box.X + (REAL)S(16), fy = box.Y + (REAL)S(17);
        REAL w = (REAL)S(20), h = (REAL)S(17);
        fillRound(g, RectF(fx, fy, w * 0.46f, h * 0.42f), (REAL)S(2), Col(96, 165, 250));
        fillRound(g, RectF(fx, fy + h * 0.26f, w, h * 0.74f), (REAL)S(2.5f), Col(37, 99, 235));
    }
    txt(g, fc, g_dir, 13.4, false, Col(15, 23, 42), 34 + 50, 236, 632 - 50 - 104, 52);
    {
        RectF br = RF(rcBrowse);
        bool hov = g_hover == R_BROWSE, pr = g_pressed == R_BROWSE;
        fillRound(g, br, (REAL)S(8), pr ? Col(226, 232, 240) : (hov ? Col(239, 246, 255) : Col(255, 255, 255)));
        strokeRound(g, br, (REAL)S(8), hov ? Col(37, 99, 235) : Col(148, 163, 184), 1.2f);
        txt(g, fc, L"浏览…", 13.2, false, Col(15, 23, 42), 568, 246, 86, 32, StringAlignmentCenter);
    }
    txt(g, fc, L"恢复默认目录", 13.0, false,
        g_hover == R_DEFAULTDIR ? Col(37, 99, 235) : Col(30, 64, 175), 34, 302, 110, 26);
    txt(g, fc, L"约 7 MB  ·  默认位置：%LOCALAPPDATA%\\WubiIME", 12.5, false, Col(71, 85, 105),
        150, 302, 520, 26);

    {
        RectF r = RF2(34, 344, 310, 106);
        fillRound(g, r, (REAL)S(10), Col(248, 250, 252));
        strokeRound(g, r, (REAL)S(10), Col(203, 213, 225), 1.0f);
        txt(g, fc, L"安装内容", 13.6, true, Col(15, 23, 42), 52, 356, 200, 22);
        txt(g, fc, L"内核、五笔/拼音双词库 20.7 万条、设置中心、", 12.8, false, Col(15, 23, 42), 52, 386, 286, 20);
        txt(g, fc, L"系统注册与输入法列表登记。", 12.8, false, Col(15, 23, 42), 52, 412, 286, 20);
    }
    {
        RectF r = RF2(356, 344, 310, 106);
        fillRound(g, r, (REAL)S(10), Col(248, 250, 252));
        strokeRound(g, r, (REAL)S(10), Col(203, 213, 225), 1.0f);
        txt(g, fc, L"升级与数据保留", 13.6, true, Col(15, 23, 42), 374, 356, 220, 22);
        txt(g, fc, L"覆盖安装 / 升级保留用户数据：", 12.8, false, Col(15, 23, 42), 374, 386, 286, 20);
        txt(g, fc, L"已更新词库、词频记录与外观设置。", 12.8, false, Col(15, 23, 42), 374, 412, 286, 20);
    }
    txt(g, fc, L"文件写入当前用户目录；仅“注册输入法”一步需要管理员确认，其余步骤无需提权。", 12.6, false,
        Col(71, 85, 105), 34, 470, 632, 22);
}

// ---------- 第 3 页：安装进度 ----------
static const wchar_t* STEP_LABELS[6] = {
    L"释放输入法内核与输入引擎（DLL + WubiEngine）",
    L"释放五笔/拼音同源词库（各 20.7 万条，含古诗词整句）",
    L"释放「王的五笔设置」与安装入口",
    L"注册系统输入法（将弹出管理员确认）",
    L"将「王的五笔」加入系统输入法列表",
    L"写入卸载信息与开始菜单快捷方式"
};
static void drawProgressPage(Graphics& g, FontCache& fc) {
    txt(g, fc, L"正在安装 王的五笔", 21.5, true, Col(15, 23, 42), 34, 140, 560, 34);
    txt(g, fc, g_failed ? L"安装过程中遇到问题，请查看下方提示。"
                        : L"正在释放文件、注册输入法并加入输入法列表；若弹出管理员确认请点“是”。", 13.4, false,
        g_failed ? Col(185, 28, 28) : Col(51, 65, 85), 34, 178, 632, 20);

    float ratio = (float)g_step / 6.0f;
    if (!g_failed && ratio < 0.02f) ratio = 0.02f;
    if (ratio > 1.0f) ratio = 1.0f;
    RectF track = RF(rcProgressTrack);
    fillRound(g, track, track.Height / 2, Col(226, 232, 240));
    if (ratio > 0) {
        RectF fill(track.X, track.Y, track.Width * ratio, track.Height);
        fillRound(g, fill, track.Height / 2, g_failed ? Col(220, 38, 38) : Col(37, 99, 235));
    }
    txt(g, fc, std::to_wstring((int)std::lround(ratio * 100)) + L"%", 16.0, true,
        g_failed ? Col(185, 28, 28) : Col(30, 64, 175), 34, 240, 632, 26, StringAlignmentFar);

    for (int i = 0; i < 6; ++i) {
        double y = 262 + i * 39;
        bool done = i < g_step;
        bool cur = (i == g_step) && !g_failed;
        bool failedHere = g_failed && i == g_step;
        RectF ic = RF2(34, y, 26, 26);
        if (done) {
            fillRound(g, ic, 13.0f * S(1), Col(37, 99, 235));
            Pen ck(Col(255, 255, 255), 2.4f * (REAL)g_s);
            ck.SetStartCap(LineCapRound); ck.SetEndCap(LineCapRound);
            g.DrawLine(&ck, ic.X + ic.Width * 0.24f, ic.Y + ic.Height * 0.52f,
                       ic.X + ic.Width * 0.43f, ic.Y + ic.Height * 0.71f);
            g.DrawLine(&ck, ic.X + ic.Width * 0.43f, ic.Y + ic.Height * 0.71f,
                       ic.X + ic.Width * 0.77f, ic.Y + ic.Height * 0.30f);
        } else if (failedHere) {
            fillRound(g, ic, 13.0f * S(1), Col(220, 38, 38));
            txt(g, fc, L"!", 13.5, true, Col(255, 255, 255), 34, y, 26, 26, StringAlignmentCenter);
        } else if (cur) {
            fillRound(g, ic, 13.0f * S(1), Col(219, 234, 254));
            strokeRound(g, ic, 13.0f * S(1), Col(37, 99, 235), 2.0f);
            SolidBrush db(Col(37, 99, 235));
            g.FillEllipse(&db, ic.X + ic.Width * 0.30f, ic.Y + ic.Height * 0.30f,
                          ic.Width * 0.40f, ic.Height * 0.40f);
        } else {
            fillRound(g, ic, 13.0f * S(1), Col(248, 250, 252));
            strokeRound(g, ic, 13.0f * S(1), Col(203, 213, 225), 1.2f);
        }
        Color tc = done ? Col(15, 23, 42)
                        : (cur ? Col(29, 78, 216) : (failedHere ? Col(185, 28, 28) : Col(71, 85, 105)));
        txt(g, fc, STEP_LABELS[i], 13.6, cur || failedHere || done, tc, 74, y, 570, 26);
    }

    if (g_failed) {
        RectF er = RF2(34, 492, 632, 42);
        fillRound(g, er, (REAL)S(8), Col(254, 242, 242));
        strokeRound(g, er, (REAL)S(8), Col(252, 165, 165), 1.2f);
        txt(g, fc, g_err, 12.8, false, Col(153, 27, 27), 48, 492, 604, 42);
    } else {
        txt(g, fc, g_step < 6 ? L"当前步骤：" + std::wstring(STEP_LABELS[g_step]) : L"安装完成，正在收尾…", 12.8, false,
            Col(71, 85, 105), 34, 492, 632, 24);
    }
}

// ---------- 第 4 页：完成 ----------
static void drawDonePage(Graphics& g, FontCache& fc) {
    {
        RectF c = RF2(34, 142, 54, 54);
        fillRound(g, c, 27.0f * (REAL)S(1), Col(220, 252, 231));
        strokeRound(g, c, 27.0f * (REAL)S(1), Col(74, 222, 128), 1.2f);
        Pen ck(Col(5, 122, 85), 3.2f * (REAL)g_s);
        ck.SetStartCap(LineCapRound); ck.SetEndCap(LineCapRound);
        g.DrawLine(&ck, c.X + c.Width * 0.27f, c.Y + c.Height * 0.52f,
                   c.X + c.Width * 0.43f, c.Y + c.Height * 0.68f);
        g.DrawLine(&ck, c.X + c.Width * 0.43f, c.Y + c.Height * 0.68f,
                   c.X + c.Width * 0.74f, c.Y + c.Height * 0.34f);
    }
    txt(g, fc, L"安装完成", 23.0, true, Col(15, 23, 42), 106, 142, 400, 34);
    txt(g, fc, std::wstring(WUBI_BRAND) + L" v" + WUBI_VERSION_STR + L" 已安装，并已加入系统输入法列表：", 13.4, false,
        Col(51, 65, 85), 106, 180, 560, 20);

    {
        RectF r = RF(rcDonePath);
        fillRound(g, r, (REAL)S(10), Col(248, 250, 252));
        strokeRound(g, r, (REAL)S(10), Col(203, 213, 225), 1.0f);
        txt(g, fc, g_dir, 13.4, false, Col(15, 23, 42), 52, 236, 600, 52);
    }

    {
        RectF r = RF(rcDoneNext);
        fillRound(g, r, (REAL)S(10), Col(248, 250, 252));
        strokeRound(g, r, (REAL)S(10), Col(203, 213, 225), 1.0f);
        txt(g, fc, L"接下来", 13.6, true, Col(15, 23, 42), 52, 316, 200, 22);
        const wchar_t* lines[3] = {
            L"按 Win+Space，或点任务栏右下角输入指示器，选择「王的五笔」即可开始打字。",
            L"在记事本输入 khlg，候选窗显示「中国」；空格 / 数字选词上屏。",
            L"外观、字号、配色与词库更新都在「王的五笔设置」里，随时可打开。"
        };
        for (int i = 0; i < 3; ++i) {
            double y = 346 + i * 30;
            RectF dot = RF2(52, y + 8, 7, 7);
            fillRound(g, dot, 3.5f * S(1), Col(37, 99, 235));
            txt(g, fc, lines[i], 12.9, false, Col(15, 23, 42), 70, y, 580, 24);
        }
    }

    {
        bool hov = g_hover == R_RUNCHK;
        RectF box = RF2(36, 468, 22, 22);
        if (g_runAfter) {
            fillRound(g, box, (REAL)S(5), Col(37, 99, 235));
            Pen ck(Col(255, 255, 255), 2.4f * (REAL)g_s);
            ck.SetStartCap(LineCapRound); ck.SetEndCap(LineCapRound);
            g.DrawLine(&ck, box.X + box.Width * 0.22f, box.Y + box.Height * 0.52f,
                       box.X + box.Width * 0.42f, box.Y + box.Height * 0.72f);
            g.DrawLine(&ck, box.X + box.Width * 0.42f, box.Y + box.Height * 0.72f,
                       box.X + box.Width * 0.79f, box.Y + box.Height * 0.28f);
        } else {
            fillRound(g, box, (REAL)S(5), Col(255, 255, 255));
            strokeRound(g, box, (REAL)S(5), hov ? Col(37, 99, 235) : Col(148, 163, 184), 1.8f);
        }
        txt(g, fc, L"立即运行 王的五笔设置（推荐）", 13.6, false,
            g_runAfter ? Col(29, 78, 216) : Col(15, 23, 42), 68, 462, 460, 34);
    }
}

static void render() {
    if (!g_hwnd) return;
    computeGeom();
    buildRegions();

    HDC screenDC = GetDC(nullptr);
    if (!screenDC) return;
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = g_winW;
    bmi.bmiHeader.biHeight = -g_winH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) { if (dib) DeleteObject(dib); ReleaseDC(nullptr, screenDC); return; }
    HDC memDC = CreateCompatibleDC(screenDC);
    HGDIOBJ oldBmp = SelectObject(memDC, dib);

    {
        Bitmap bmp(g_winW, g_winH, g_winW * 4, PixelFormat32bppRGB, (BYTE*)bits);
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        g.Clear(Color(255, 255, 255, 255));
        g.TranslateTransform((REAL)g_margin, (REAL)g_margin);

        const double s = g_s;
        for (int k = g_margin; k >= 1; --k) {
            REAL grow = (REAL)k;
            GraphicsPath sp;
            makeRoundRect(sp, RectF(-grow, -grow + 3.0f * (REAL)s, g_cardW + grow * 2, g_cardH + grow * 2),
                          (REAL)S(18) + grow * 0.6f);
            int alpha = (int)(20.0 * (1.0 - (double)(k - 1) / std::max(1, g_margin)));
            SolidBrush sb(Col(15, 23, 42, std::max(1, alpha)));
            g.FillPath(&sb, &sp);
        }
        fillRound(g, RectF(0, 0, (REAL)g_cardW, (REAL)g_cardH), (REAL)S(16), Col(255, 255, 255));
        strokeRound(g, RectF(0.5f, 0.5f, (REAL)g_cardW - 1.0f, (REAL)g_cardH - 1.0f),
                    (REAL)S(16), Col(203, 213, 225), 1.2f);

        FontFamily fam1(L"Microsoft YaHei UI");
        FontFamily fam2(L"Microsoft YaHei");
        FontCache fc;
        fc.fam = fam1.IsAvailable() ? &fam1 : &fam2;

        {
            GraphicsPath cp;
            makeRoundRect(cp, RectF(0, 0, (REAL)g_cardW, (REAL)g_cardH), (REAL)S(16));
            g.SetClip(&cp, CombineModeReplace);
        }
        drawHeader(g, fc);
        switch (g_page) {
        case 0: drawLicensePage(g, fc); break;
        case 1: drawDirPage(g, fc); break;
        case 2: drawProgressPage(g, fc); break;
        case 3: drawDonePage(g, fc); break;
        default: break;
        }
        drawFooter(g, fc);
        g.ResetClip();
    }

    HDC wdc = GetDC(g_hwnd);
    if (wdc) {
        BitBlt(wdc, 0, 0, g_winW, g_winH, memDC, 0, 0, SRCCOPY);
        ReleaseDC(g_hwnd, wdc);
    }

    SelectObject(memDC, oldBmp);
    DeleteObject(dib);
    DeleteDC(memDC);
    ReleaseDC(nullptr, screenDC);
}

// ---------- 交互 ----------
static void startInstall() {
    // 每个版本落到独立子目录：不去覆盖正被各程序加载的旧 DLL，所以整个升级过程
    // 不需要关闭任何程序、也不需要重启电脑（搜狗、微软五笔都是这么升级的）。
    std::wstring prev = detectInstallDir();
    if (prev.empty()) prev = g_dir;
    g_target = versionedInstallDir(g_dir);
    g_keepOldData = !migrateUserData(prev, g_target);   // 在线更新的词库、调权、自造词跟着搬过去
    g_page = 2;
    g_step = 0;
    g_failed = false;
    g_err.clear();
    g_installing = true;
    SetTimer(g_hwnd, 1, 260, nullptr);
    render();
}
static void finishAndClose() {
    HWND h = g_hwnd;
    if (g_page == 3 && g_runAfter) {
        std::wstring mgr = g_target + L"\\王的五笔设置.exe";
        if (GetFileAttributesW(mgr.c_str()) != INVALID_FILE_ATTRIBUTES) {
            ShellExecuteW(h, L"open", mgr.c_str(), nullptr, g_target.c_str(), SW_SHOWNORMAL);
        }
    }
    DestroyWindow(h);
}
static void act(int id) {
    switch (id) {
    case R_CLOSE:
    case R_CANCEL:
        if (g_page == 2) break;
        DestroyWindow(g_hwnd);
        break;
    case R_AGREE:
        g_agree = 1;
        render();
        break;
    case R_DISAGREE:
        g_agree = -1;
        render();
        break;
    case R_NEXT:
        if (g_agree == 1) { g_page = 1; render(); }
        break;
    case R_BACK:
        g_page = 0;
        render();
        break;
    case R_BROWSE: {
        BROWSEINFOW bi = {};
        bi.hwndOwner = g_hwnd;
        bi.lpszTitle = L"选择王的五笔的安装文件夹";
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
        PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
        if (pidl) {
            wchar_t path[MAX_PATH] = {};
            if (SHGetPathFromIDListW(pidl, path) && path[0]) {
                std::wstring p = path;
                if (p.size() <= 3) {
                    while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
                    p += L"\\WubiIME";
                }
                while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
                g_dir = p;
            }
            CoTaskMemFree(pidl);
        }
        render();
        break;
    }
    case R_DEFAULTDIR:
        g_dir = defaultInstallDir();
        render();
        break;
    case R_INSTALL: {
        // 装到 C:\Program Files 这类受保护目录时，普通权限连 DLL 都写不进去。
        // 与其让进度条停在 0% 报错，不如在这里先探一次写权限，不够就申请管理员权限重开向导。
        if (!dirWritable(g_dir)) {
            std::wstring msg = L"目标目录写入需要管理员权限：\n\n" + g_dir +
                               L"\n\n是否以管理员身份继续安装？\n"
                               L"（选「否」可以改用默认目录 " + defaultInstallDir() + L"）";
            int r = MessageBoxW(g_hwnd, msg.c_str(), APP_TITLE, MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON1);
            if (r != IDYES) break;
            std::wstring exe = selfPath();
            std::wstring args = L"--dir=\"" + g_dir + L"\" --skip-welcome";
            SHELLEXECUTEINFOW sei = {};
            sei.cbSize = sizeof(sei);
            sei.fMask = SEE_MASK_FLAG_NO_UI;
            sei.lpVerb = L"runas";
            sei.lpFile = exe.c_str();
            sei.lpParameters = args.c_str();
            sei.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&sei)) {
                MessageBoxW(g_hwnd, L"申请管理员权限失败（可能取消了确认）。\n"
                                    L"可以直接在安装包上右键「以管理员身份运行」。",
                            APP_TITLE, MB_ICONERROR | MB_OK);
                break;
            }
            DestroyWindow(g_hwnd);   // 新的管理员实例接管，本窗口退出
            break;
        }
        startInstall();
        break;
    }
    case R_FAILCLOSE:
        DestroyWindow(g_hwnd);
        break;
    case R_RUNCHK:
        g_runAfter = !g_runAfter;
        render();
        break;
    case R_OPENSYS:
        ShellExecuteW(g_hwnd, L"open", L"ms-settings:regionlanguage", nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case R_FINISH:
        finishAndClose();
        break;
    default:
        break;
    }
}

static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_NCCALCSIZE:
        if (wp) return 0;   // 客户区覆盖整个窗口（含 WS_THICKFRAME 边框），由 DWM 提供阴影与圆角
        break;
    case WM_NCHITTEST:
        return HTCLIENT;    // 不做系统改大小，拖动与点击都由客户区自绘处理
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        render();
        return 0;
    }
    case WM_MOUSEACTIVATE:
        return MA_ACTIVATE;
    case WM_MOUSEMOVE: {
        if (g_dragging) {
            POINT cur;
            GetCursorPos(&cur);
            g_posX = g_dragWin.x + (cur.x - g_dragCursor.x);
            g_posY = g_dragWin.y + (cur.y - g_dragCursor.y);
            SetWindowPos(hwnd, nullptr, g_posX, g_posY, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        int cx = x - S(MARGIN), cy = y - S(MARGIN);
        int id = hitTest(cx, cy);
        if (id != R_NONE && !regionEnabled(id)) id = R_NONE;
        if (id != g_hover) { g_hover = id; render(); }
        if (!g_tracking) {
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            g_tracking = true;
        }
        if (id != R_NONE)
            SetCursor(LoadCursor(nullptr, IDC_HAND));
        else if (!g_installing && cy >= 0 && cy < S(88) && cx >= 0 && cx < S(CW) - S(56))
            SetCursor(LoadCursor(nullptr, IDC_SIZEALL));
        else
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
        return 0;
    }
    case WM_MOUSELEAVE:
        g_tracking = false;
        if (g_hover != R_NONE && !g_dragging) { g_hover = R_NONE; render(); }
        return 0;
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        int cx = x - S(MARGIN), cy = y - S(MARGIN);
        int id = hitTest(cx, cy);
        if (id != R_NONE && regionEnabled(id)) {
            g_pressed = id;
            SetCapture(hwnd);
            render();
            return 0;
        }
        if (!g_installing && cy >= 0 && cy < S(88) && cx >= 0 && cx < S(CW)) {
            g_dragging = true;
            GetCursorPos(&g_dragCursor);
            RECT wr;
            GetWindowRect(hwnd, &wr);
            g_dragWin.x = wr.left;
            g_dragWin.y = wr.top;
            g_posX = wr.left;
            g_posY = wr.top;
            SetCapture(hwnd);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (g_dragging) {
            g_dragging = false;
            ReleaseCapture();
            return 0;
        }
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        int cx = x - S(MARGIN), cy = y - S(MARGIN);
        int id = hitTest(cx, cy);
        int pressed = g_pressed;
        g_pressed = R_NONE;
        ReleaseCapture();
        if (pressed != R_NONE && id == pressed && regionEnabled(pressed)) {
            act(pressed);
        } else {
            render();
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (g_page == 0) {
            POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
            ScreenToClient(hwnd, &pt);
            int cx = pt.x - S(MARGIN), cy = pt.y - S(MARGIN);
            RECT lic = { rcLicCard.left, rcLicCard.top, rcLicCard.right, rcLicCard.bottom };
            if (PtInRect(&lic, POINT{ cx, cy })) {
                int delta = GET_WHEEL_DELTA_WPARAM(wp);
                int step = (delta > 0 ? -1 : 1) * S(64);
                int old = g_licScroll;
                g_licScroll = std::max(0, std::min(g_licMax, g_licScroll + step));
                if (g_licScroll != old) render();
            }
        }
        return 0;
    }
    case WM_TIMER: {
        if (wp == 1 && g_page == 2 && !g_failed) {
            if (g_stepRunning) return 0;   // 步骤执行中触发的嵌套 WM_TIMER，直接丢弃
            if (g_step < 6) {
                // 先停掉重复定时器再执行步骤：步骤里可能调用会泵消息的系统 API，
                // 否则嵌套消息循环会再次触发 WM_TIMER，而 g_step 尚未递增，
                // 同一步被递归执行，最终栈溢出（0xc00000fd）。
                KillTimer(hwnd, 1);
                g_stepRunning = true;
                std::wstring err;
                bool ok = runInstallStep(g_target, g_step, err);
                g_stepRunning = false;
                if (!ok) {
                    g_failed = true;
                    g_err = err;
                    g_installing = false;
                    render();
                    return 0;
                }
                ++g_step;
                render();
                if (g_step < 6) SetTimer(hwnd, 1, 260, nullptr);
                else SetTimer(hwnd, 2, 380, nullptr);
            } else {
                KillTimer(hwnd, 1);
                SetTimer(hwnd, 2, 380, nullptr);
            }
        } else if (wp == 2) {
            KillTimer(hwnd, 2);
            g_installing = false;
            g_page = 3;
            render();
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE && !g_installing) { DestroyWindow(hwnd); return 0; }
        if (wp == VK_RETURN) {
            if (g_page == 0 && g_agree == 1) act(R_NEXT);
            else if (g_page == 1) act(R_INSTALL);
            else if (g_page == 3) act(R_FINISH);
            return 0;
        }
        break;
    case WM_CLOSE:
        if (g_installing) return 0;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, 1);
        KillTimer(hwnd, 2);
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static Bitmap* loadPngRes(HINSTANCE hi, int id) {
    HRSRC r = FindResourceW(hi, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r) return nullptr;
    DWORD sz = SizeofResource(hi, r);
    HGLOBAL hg = LoadResource(hi, r);
    void* p = hg ? LockResource(hg) : nullptr;
    if (!p || !sz) return nullptr;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!mem) return nullptr;
    void* dst = GlobalLock(mem);
    if (!dst) { GlobalFree(mem); return nullptr; }
    memcpy(dst, p, sz);
    GlobalUnlock(mem);
    IStream* st = nullptr;
    Bitmap* bmp = nullptr;
    if (SUCCEEDED(CreateStreamOnHGlobal(mem, TRUE, &st)) && st) {
        bmp = Bitmap::FromStream(st);
        st->Release();
        if (bmp && bmp->GetLastStatus() != Ok) { delete bmp; bmp = nullptr; }
    } else {
        GlobalFree(mem);
    }
    return bmp;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    initIds();          // CLSID / Profile / 标题全部从 common.h + brand.h 派生，必须先于任何使用
    g_hInst = hInst;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool silentInstall = false, silentUninstall = false, regMachine = false, unregMachine = false,
         purgeDir = false, skipWelcome = false;
    std::wstring cmdDir;
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--install") == 0) silentInstall = true;
        else if (_wcsicmp(argv[i], L"--uninstall") == 0) silentUninstall = true;
        else if (_wcsicmp(argv[i], L"--register-machine") == 0) regMachine = true;
        else if (_wcsicmp(argv[i], L"--unregister-machine") == 0) unregMachine = true;
        else if (_wcsicmp(argv[i], L"--purge-dir") == 0) purgeDir = true;
        else if (_wcsicmp(argv[i], L"--skip-welcome") == 0) skipWelcome = true;
        else if (_wcsnicmp(argv[i], L"--dir=", 6) == 0) cmdDir = argv[i] + 6;
    }
    if (argv) LocalFree(argv);
    // 管理员辅助模式（由安装/卸载流程以 runas 启动，无窗口）
    if (regMachine || unregMachine) {
        std::wstring dir = cmdDir.empty() ? detectInstallDir() : cmdDir;
        if (dir.empty()) dir = defaultInstallDir();
        while (dir.size() > 3 && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
        return (regMachine ? doMachineRegister(dir) : doMachineUnregister(dir)) ? 0 : 1;
    }
    if (silentInstall) {
        std::wstring root = cmdDir.empty() ? defaultInstallDir() : cmdDir;
        std::wstring prev = detectInstallDir();
        if (prev.empty()) prev = root;
        std::wstring dir = versionedInstallDir(root);
        g_keepOldData = !migrateUserData(prev, dir);
        return doSilentInstall(dir) ? 0 : 1;
    }
    if (silentUninstall) return doUninstall(cmdDir) ? 0 : 1;
    if (purgeDir) {
        // 由 scheduleSelfPurge 拉起的收尾副本：原安装程序还在运行时删不掉自己，
        // 这里等它彻底退出后把整个目录再删一轮，仍删不掉的排队到重启。
        std::wstring dir = cmdDir.empty() ? defaultInstallDir() : cmdDir;
        killEngineProcesses();
        for (int i = 0; i < 24; ++i) {
            std::vector<std::wstring> failed;
            removeDirRecursive(dir, failed);
            if (failed.empty()) break;
            if (i == 23) {
                for (auto& f : failed) MoveFileExW(f.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            }
            Sleep(250);
        }
        // 把自己改个名留在 TEMP，下次系统清理或磁盘清理会带走；删不掉也不影响任何功能
        std::wstring me = selfPath();
        std::wstring trash = me + L".del";
        MoveFileExW(me.c_str(), trash.c_str(), MOVEFILE_REPLACE_EXISTING);
        return 0;
    }

    GdiplusStartupInput gi;
    ULONG_PTR gdipToken = 0;
    if (GdiplusStartup(&gdipToken, &gi, nullptr) != Ok) return 1;
    g_logo = loadPngRes(hInst, 2);

    std::wstring existing = detectInstallDir();
    g_wasInstalled = isInstalled();
    // 提权重开时带 --dir= 指定目标，否则沿用已装位置所在的根目录，最后才落到默认目录。
    // 这里只是界面显示的根目录，实际写入的是它下面的版本子目录（g_target，startInstall 里定），
    // 所以升级永远不会去覆盖正在被程序加载的旧文件。
    g_dir = !cmdDir.empty() ? cmdDir
                            : ((!existing.empty() && g_wasInstalled) ? baseRootOf(existing) : defaultInstallDir());
    if (skipWelcome) {
        // 由「需要管理员权限」提示跳转过来：协议已由用户在原窗口确认，直接进目录页
        g_agree = 1;
        g_page = 1;
    }

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInst;
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"MoMaWubiSetupWindow";
    RegisterClassExW(&wc);

    computeGeom();
    RECT work = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    HMONITOR mon = MonitorFromPoint(POINT{ work.right / 2, work.bottom / 2 }, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (mon && GetMonitorInfoW(mon, &mi)) work = mi.rcWork;
    g_posX = work.left + (work.right - work.left - g_cardW) / 2 - g_margin;
    g_posY = work.top + (work.bottom - work.top - g_cardH) / 2 - g_margin;
    if (g_posX < work.left) g_posX = work.left;
    if (g_posY < work.top) g_posY = work.top;

    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, APP_TITLE,
                             WS_POPUP | WS_THICKFRAME, g_posX, g_posY, g_winW, g_winH,
                             nullptr, nullptr, hInst, nullptr);
    if (!g_hwnd) {
        if (g_logo) delete g_logo;
        GdiplusShutdown(gdipToken);
        return 1;
    }
    applyOpaqueFrame(g_hwnd, g_winW, g_winH, S(16));
    render();
    ShowWindow(g_hwnd, nShow == SW_SHOWMINIMIZED ? SW_SHOWMINIMIZED : SW_SHOWNORMAL);
    SetForegroundWindow(g_hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (g_logo) delete g_logo;
    GdiplusShutdown(gdipToken);
    return (int)msg.wParam;
}
