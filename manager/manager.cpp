// 王的五笔 设置中心 v1.5.2（安装后随程序一起安装的图形化管理界面）
// 功能：概览 / 外观设置（候选字号、配色、实时预览）/ 词库更新（一键在线检查与合并、本地导入）/
//       软件更新（检查新版本、本地安装包）/ 版本说明 / 个人说明（结构化阅读版式）
// GDI+ 自绘不透明窗口 + ClearType 亚像素渲染，仅依赖 Windows 系统组件。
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
#include <commdlg.h>
#include <winhttp.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include <memory>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <algorithm>
#include <unordered_map>
#include "../src/settings.h"
#include "../src/brand.h"
#include "../src/common.h"

using namespace Gdiplus;

static const wchar_t* APP_TITLE = L"王的五笔 设置 v1.5.2";

// 内置在线词库源：五笔与拼音必须成对下载、成对校验、成对写入。
// 只使用本仓库的 20.7 万条完整词库（含 jieba 扩容与古诗词）；第三方码表没有
// 同源拼音编码，更新后会破坏「两边词库一致」，因此不再作为在线更新的兜底源。
static const wchar_t* const DICT_MIRRORS[] = {
    L"https://raw.githubusercontent.com/whatisnull/wubi-ime/main/data/wubi86.txt",
    L"https://cdn.jsdelivr.net/gh/whatisnull/wubi-ime@main/data/wubi86.txt",
    L"https://fastly.jsdelivr.net/gh/whatisnull/wubi-ime@main/data/wubi86.txt",
};
static const wchar_t* const PINYIN_MIRRORS[] = {
    L"https://raw.githubusercontent.com/whatisnull/wubi-ime/main/data/pinyin86.txt",
    L"https://cdn.jsdelivr.net/gh/whatisnull/wubi-ime@main/data/pinyin86.txt",
    L"https://fastly.jsdelivr.net/gh/whatisnull/wubi-ime@main/data/pinyin86.txt",
};
static const wchar_t* const DICT_SOURCE_NAME =
    L"本仓库 wubi86.txt + pinyin86.txt（同源 20.7 万条，成对校验更新）";

static std::string fnv1a64Hex(const std::string& data) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : data) {
        if (c == '\r') continue;   // CRLF / LF 归一化后再比对
        h ^= c; h *= 1099511628211ULL;
    }
    char buf[24] = {};
    std::snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)h);
    return std::string(buf);
}
static bool pinyinHeaderValid(const std::string& py, const std::string& wubiPayload,
                              size_t remoteEntries, std::wstring& why) {
    const size_t lineEnd = py.find('\n');
    const std::string head = py.substr(0, lineEnd == std::string::npos ? py.size() : lineEnd);
    const size_t hp = head.find("source_fnv1a64=");
    if (hp == std::string::npos || hp + 15 + 16 > head.size()) {
        why = L"拼音词库头缺少 source_fnv1a64";
        return false;
    }
    const std::string expect = head.substr(hp + 15, 16);
    const std::string actual = fnv1a64Hex(wubiPayload);
    if (expect != actual) {
        why = L"五笔词库与拼音词库不同源（hash 不一致）";
        return false;
    }
    const size_t ep = head.find("entries=");
    if (ep != std::string::npos) {
        const size_t n = strtoull(head.c_str() + ep + 8, nullptr, 10);
        if (n != 0 && n != remoteEntries) {
            why = L"词条数与拼音词库头不一致";
            return false;
        }
    }
    return true;
}

enum { IDR_LOGO_PNG = 2, IDR_AVATAR_JPG = 3 };

enum {
    R_NONE = 0,
    R_CLOSE = 1,
    R_NAV0 = 10,
    R_SYS = 20, R_REPAIR, R_OPENDATA, R_UNINSTALL, R_ENABLE,
    R_SCALE0 = 30, R_THEME0 = 34, R_RESET = 38,
    R_MODE0 = 42, R_MODE1, R_MODE2,
    R_PICKDICT = 40, R_ONLINEDICT,
    R_CHECKUPD = 50, R_DOWNLOADNEW
};

enum { PAGE_OVERVIEW = 0, PAGE_LOOK, PAGE_DICT, PAGE_UPDATE, PAGE_NOTES, PAGE_ABOUT, PAGE_COUNT };

static const int CW = 800, CH = 580, SIDEBAR_W = 196, MARGIN = 0;

static HINSTANCE  g_hInst = nullptr;
static HWND       g_hwnd = nullptr;
static double     g_s = 1.0;
static int        g_cardW = 0, g_cardH = 0, g_winW = 0, g_winH = 0;
static int        g_posX = 0, g_posY = 0;
static Bitmap*    g_logo = nullptr;
static Bitmap*    g_avatar = nullptr;   // 作者头像（个人说明页顶部）

static RECT rcClose{}, rcNav[6]{}, rcTextView{};
static RECT rcSys{}, rcRepair{}, rcOpenData{}, rcUninstall{}, rcEnable{};
static RECT rcReset{}, rcScale[3]{}, rcTheme[3]{}, rcMode[3]{}, rcPreview{};
static RECT rcPickDict{}, rcOnlineDict{};
static RECT rcCheckUpd{}, rcDownloadNew{};

static int    g_page = PAGE_OVERVIEW;
static int    g_hover = R_NONE, g_pressed = R_NONE;
static bool   g_dragging = false;
static POINT  g_dragCursor{}, g_dragWin{};
static bool   g_tracking = false;
static bool   g_installed = false;
static std::wstring g_installedVer;          // 真正装在机器上的版本（读卸载项 DisplayVersion）
static bool   g_inList = false;              // 是否已在当前用户“输入法列表”（Win+Space 可见）
static std::wstring g_installDir;
static UiSettings   g_settings;
static UpdateConfig g_updateCfg;
static std::wstring g_msg;
static int          g_msgKind = 0;          // 0 普通 1 成功 2 错误
static std::wstring g_newVer, g_newUrl;
static bool         g_hasNew = false;
static bool         g_updatingDict = false; // 在线词库检查/下载进行中（后台线程）
static int          g_scroll[2] = { 0, 0 };
static int          g_maxScroll = 0;

// 后台任务结果（工作线程 new，UI 线程 delete）
enum { ASYNC_DICT = 1, ASYNC_APP = 2 };
struct AsyncResult {
    int          kind = 0;
    int          level = 0;   // 0 普通 1 成功 2 错误
    std::wstring text;
    std::wstring path;        // ASYNC_APP：下载好的安装包落地路径
};
static const UINT WM_APP_ASYNC_DONE = WM_APP + 1;
static void setMsg(int kind, const std::wstring& m);
static void render();

struct DictInfo {
    int count = 0;
    uint64_t size = 0;
    uint64_t stamp = 0;
    std::wstring path;
};
static DictInfo g_dict;

static int R0(double v) { return (int)std::lround(v); }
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
static int uiScaleDpi() {
    HDC dc = GetDC(nullptr);
    int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(nullptr, dc);
    return dpi > 0 ? dpi : 96;
}
static bool systemDark() {
    DWORD v = 1, sz = sizeof(v), type = 0;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"AppsUseLightTheme", nullptr, &type, (LPBYTE)&v, &sz);
        RegCloseKey(k);
    }
    return v == 0;
}

// ---------- 界面配色（设置程序自身也跟随主题） ----------
// 设置程序原来把浅色值硬编码在 132 处绘制调用里，theme 只作用于「候选窗预览」，
// 自己的界面永远是一张白脸 —— 用户要求「主题跟随系统在设置里也要生效」。
// 收敛成一套语义调色板：render() 开头按 theme 赋值，绘制函数只读 g_pal。
struct UiPalette {
    Color bg;            // 窗口底色
    Color card;          // 主卡片
    Color cardSoft;      // 次级卡片（略灰）
    Color side;          // 侧栏
    Color border;        // 常规描边
    Color borderStrong;  // 强调描边
    Color text;          // 主文字
    Color textSub;       // 次级文字
    Color textMuted;     // 说明文字
    Color textFaint;     // 最弱（路径、时间戳）
    Color accent;        // 品牌蓝
    Color accentDeep;    // 按下/强调
    Color accentSoft;    // 浅蓝底
    Color accentBorder;  // 蓝色描边
    Color success, successSoft;
    Color warn, warnSoft;
    Color danger, dangerSoft;
    Color chipBg;        // 未选中胶囊底
    Color closeHover;    // 关闭按钮悬停
    Color scrollTrack, scrollThumb;
    Color shadow;        // 投影基色
    Color btnBg, btnBgHover, btnBgPress, btnFg, btnBorder, btnFgDisabled, btnBgDisabled;
    Color btnPriBg, btnPriBgHover, btnPriBgPress, btnPriFg, btnPriBgDisabled;
};
static UiPalette g_pal;
static void buildUiPalette(bool dark) {
    if (!dark) {
        g_pal.bg            = Col(248, 250, 252);
        g_pal.card          = Col(255, 255, 255);
        g_pal.cardSoft      = Col(248, 250, 252);
        g_pal.side          = Col(248, 250, 252);
        g_pal.border        = Col(226, 232, 240);
        g_pal.borderStrong  = Col(203, 213, 225);
        g_pal.text          = Col(15, 23, 42);
        g_pal.textSub       = Col(51, 65, 85);
        g_pal.textMuted     = Col(100, 116, 139);
        g_pal.textFaint     = Col(148, 163, 184);
        g_pal.accent        = Col(37, 99, 235);
        g_pal.accentDeep    = Col(29, 78, 216);
        g_pal.accentSoft    = Col(239, 246, 255);
        g_pal.accentBorder  = Col(191, 219, 254);
        g_pal.success       = Col(4, 120, 87);
        g_pal.successSoft   = Col(236, 253, 245);
        g_pal.warn          = Col(180, 83, 9);
        g_pal.warnSoft      = Col(255, 247, 237);
        g_pal.danger        = Col(220, 38, 38);
        g_pal.dangerSoft    = Col(254, 242, 242);
        g_pal.chipBg        = Col(241, 245, 249);
        g_pal.closeHover    = Col(226, 232, 240);
        g_pal.scrollTrack   = Col(241, 245, 249);
        g_pal.scrollThumb   = Col(203, 213, 225);
        g_pal.shadow        = Col(15, 23, 42);
        g_pal.btnBg         = Col(255, 255, 255);
        g_pal.btnBgHover    = Col(248, 250, 252);
        g_pal.btnBgPress    = Col(226, 232, 240);
        g_pal.btnFg         = Col(51, 65, 85);
        g_pal.btnBorder     = Col(203, 213, 225);
        g_pal.btnFgDisabled = Col(148, 163, 184);
        g_pal.btnBgDisabled = Col(248, 250, 252);
        g_pal.btnPriBg        = Col(37, 99, 235);
        g_pal.btnPriBgHover   = Col(29, 78, 216);
        g_pal.btnPriBgPress   = Col(29, 78, 216);
        g_pal.btnPriFg        = Col(255, 255, 255);
        g_pal.btnPriBgDisabled= Col(191, 219, 254);
    } else {
        g_pal.bg            = Col(23, 25, 29);
        g_pal.card          = Col(30, 32, 37);
        g_pal.cardSoft      = Col(36, 38, 44);
        g_pal.side          = Col(26, 28, 33);
        g_pal.border        = Col(56, 61, 70);
        g_pal.borderStrong  = Col(72, 78, 88);
        g_pal.text          = Col(238, 240, 245);
        g_pal.textSub       = Col(198, 205, 216);
        g_pal.textMuted     = Col(152, 161, 176);
        g_pal.textFaint     = Col(116, 125, 140);
        g_pal.accent        = Col(96, 148, 255);
        g_pal.accentDeep    = Col(128, 170, 255);
        g_pal.accentSoft    = Col(36, 47, 68);
        g_pal.accentBorder  = Col(58, 80, 118);
        g_pal.success       = Col(74, 222, 128);
        g_pal.successSoft   = Col(24, 46, 34);
        g_pal.warn          = Col(250, 190, 80);
        g_pal.warnSoft      = Col(52, 42, 22);
        g_pal.danger        = Col(248, 113, 113);
        g_pal.dangerSoft    = Col(58, 30, 30);
        g_pal.chipBg        = Col(40, 43, 50);
        g_pal.closeHover    = Col(52, 56, 64);
        g_pal.scrollTrack   = Col(34, 36, 42);
        g_pal.scrollThumb   = Col(72, 78, 88);
        g_pal.shadow        = Col(0, 0, 0);
        g_pal.btnBg         = Col(36, 38, 44);
        g_pal.btnBgHover    = Col(44, 47, 54);
        g_pal.btnBgPress    = Col(52, 56, 64);
        g_pal.btnFg         = Col(214, 220, 230);
        g_pal.btnBorder     = Col(64, 70, 80);
        g_pal.btnFgDisabled = Col(110, 118, 132);
        g_pal.btnBgDisabled = Col(34, 36, 42);
        g_pal.btnPriBg        = Col(64, 118, 235);
        g_pal.btnPriBgHover   = Col(80, 132, 245);
        g_pal.btnPriBgPress   = Col(52, 100, 210);
        g_pal.btnPriFg        = Col(255, 255, 255);
        g_pal.btnPriBgDisabled= Col(46, 62, 96);
    }
}

// ---------- 路径 / 注册表 ----------
static std::wstring defaultInstallDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buf)))
            wcscpy(buf, L"C:\\");
    }
    return std::wstring(buf) + L"\\WubiIME";
}
static std::wstring selfPath() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return buf;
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
// 已安装版本：读卸载项里的 DisplayVersion（安装程序写入的就是安装包自身版本）。
// 早于 1.7.36 的安装包没写这个值时返回空串，调用方退回只显示程序版本。
static std::wstring installedVersion() {
    static const wchar_t* kUninst = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WubiIME";
    std::wstring v = regGetStr(HKEY_CURRENT_USER, kUninst, L"DisplayVersion");
    if (v.empty()) v = regGetStr(HKEY_LOCAL_MACHINE, kUninst, L"DisplayVersion");
    return v;
}
static std::wstring installerExePath() {
    // 安装程序本体：依次在 当前版本目录 → 安装根目录（%LOCALAPPDATA%\WubiIME）→ 设置程序所在目录 找。
    // 1.7 起 DLL 放在版本子目录里，安装包只在根目录，必须兜底，否则「重新安装」按钮直接失效。
    static const wchar_t* names[] = { L"\\王的五笔安装程序.exe", L"\\WubiSetup.exe", L"\\卸载五笔86.exe" };
    std::vector<std::wstring> dirs;
    dirs.push_back(g_installDir);
    dirs.push_back(defaultInstallDir());
    std::wstring nearExe = selfPath();
    size_t pos = nearExe.find_last_of(L"\\/");
    if (pos != std::wstring::npos) dirs.push_back(nearExe.substr(0, pos));
    for (auto& d : dirs) {
        if (d.empty()) continue;
        for (auto nm : names) {
            std::wstring p = d + nm;
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
        }
    }
    return L"";
}

// ---------- 词库统计 / 文件校验 ----------
static bool readAllBytes(const std::wstring& path, std::string& out, uint64_t maxBytes = 16ull << 20) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER li = {};
    if (!GetFileSizeEx(h, &li) || li.QuadPart <= 0 || (uint64_t)li.QuadPart > maxBytes) {
        CloseHandle(h);
        return false;
    }
    out.resize((size_t)li.QuadPart);
    DWORD rd = 0, total = 0;
    while (total < out.size() && ReadFile(h, &out[total], (DWORD)(out.size() - total), &rd, nullptr) && rd) {
        total += rd;
    }
    CloseHandle(h);
    return total == out.size();
}
static int countDictEntries(const std::string& data, bool* wellFormed = nullptr) {
    int n = 0;
    bool ok = true;
    size_t i = 0, len = data.size();
    if (len >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB &&
        (unsigned char)data[2] == 0xBF) i = 3;
    while (i <= len) {
        size_t j = data.find('\n', i);
        if (j == std::string::npos) j = len;
        size_t e = j;
        if (e > i && data[e - 1] == '\r') --e;
        if (e > i && data[i] != '#') {
            // 至少 文本<TAB>编码 两列
            size_t tab = data.find('\t', i);
            if (tab != std::string::npos && tab < e) {
                size_t tab2 = data.find('\t', tab + 1);
                bool codeOk = (tab2 == std::string::npos || tab2 > tab + 1);
                if (tab > i && codeOk) ++n;
                else ok = false;
            } else {
                ok = false;
            }
        }
        if (j == len) break;
        i = j + 1;
    }
    if (wellFormed) *wellFormed = ok;
    return n;
}
static void refreshDictInfo() {
    g_dict = DictInfo{};
    g_dict.path = g_installDir + L"\\data\\wubi86.txt";
    std::string data;
    if (readAllBytes(g_dict.path, data)) {
        g_dict.count = countDictEntries(data);
        g_dict.size = data.size();
        g_dict.stamp = fileStamp(g_dict.path);
    }
}
static std::wstring formatBytes(uint64_t n) {
    wchar_t buf[64] = {};
    if (n >= 1024 * 1024) swprintf(buf, 64, L"%.2f MB", (double)n / (1024.0 * 1024.0));
    else if (n >= 1024) swprintf(buf, 64, L"%.1f KB", (double)n / 1024.0);
    else swprintf(buf, 64, L"%llu B", (unsigned long long)n);
    return buf;
}
static std::wstring formatInt(uint64_t n) {
    std::wstring s = std::to_wstring(n), out;
    int c = 0;
    for (auto it = s.rbegin(); it != s.rend(); ++it) {
        if (c && c % 3 == 0) out.push_back(L',');
        out.push_back(*it);
        ++c;
    }
    std::reverse(out.begin(), out.end());
    return out;
}
static std::wstring formatTime(uint64_t stamp) {
    FILETIME ft = {};
    ft.dwLowDateTime = (DWORD)(stamp & 0xFFFFFFFFull);
    ft.dwHighDateTime = (DWORD)(stamp >> 32);
    SYSTEMTIME st = {}, lt = {};
    if (!FileTimeToSystemTime(&ft, &st)) return L"未知";
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &st, &lt)) lt = st;
    wchar_t buf[64] = {};
    swprintf(buf, 64, L"%04u-%02u-%02u %02u:%02u", lt.wYear, lt.wMonth, lt.wDay, lt.wHour, lt.wMinute);
    return buf;
}
static bool writeBytesAtomic(const std::wstring& dst, const void* data, size_t len, std::wstring& err) {
    std::wstring tmp = dst + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { err = L"无法写入安装目录（权限不足或被占用）"; return false; }
    DWORD wr = 0;
    BOOL ok = WriteFile(h, data, (DWORD)len, &wr, nullptr);
    CloseHandle(h);
    if (!ok || wr != len) { DeleteFileW(tmp.c_str()); err = L"写入临时文件失败"; return false; }
    if (!MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        err = L"替换目标文件失败（文件可能被占用）";
        return false;
    }
    return true;
}

// ---------- HTTP（WinHTTP，GET，8MB 上限） ----------
static bool httpGet(const std::wstring& url, std::string& out, std::wstring& err, int timeoutMs = 9000) {
    out.clear();
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (url.rfind(L"http://", 0) != 0 && url.rfind(L"https://", 0) != 0) {
        err = L"仅支持 http:// 或 https:// 地址";
        return false;
    }
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) { err = L"更新地址格式无效"; return false; }
    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path;
    if (uc.lpszUrlPath && uc.dwUrlPathLength) path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength) path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    if (path.empty()) path = L"/";

    HINTERNET ses = WinHttpOpen(L"WangWubi-Setup/1.3", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) { err = L"初始化网络组件失败"; return false; }
    WinHttpSetTimeouts(ses, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    HINTERNET con = WinHttpConnect(ses, host.c_str(), uc.nPort, 0);
    if (!con) { WinHttpCloseHandle(ses); err = L"无法连接更新服务器"; return false; }
    HINTERNET req = WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    bool ok = false;
    if (req) {
#ifdef WINHTTP_OPTION_REDIRECT_POLICY
        DWORD pol = 2;   // ALWAYS follow redirects
        WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &pol, sizeof(pol));
#endif
        if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
            DWORD status = 0, sz = sizeof(status);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
            if (status == 200) {
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(req, &avail) && avail > 0) {
                    // 安装包带引擎 + 薄壳 + 设置程序 + 完整词库，实测 11.6 MB；
                    // 原上限 8MB 会让一键下载必然报「内容过大」，现放到 64MB 留足余量
                    if (out.size() + avail > (64u << 20)) { err = L"下载内容过大（超过 64MB）"; break; }
                    size_t old = out.size();
                    out.resize(old + avail);
                    DWORD got = 0;
                    if (!WinHttpReadData(req, &out[old], avail, &got) || got == 0) {
                        out.resize(old);
                        break;
                    }
                    out.resize(old + got);
                    if (got < avail) break;
                }
                if (err.empty()) ok = true;
            } else {
                err = L"服务器返回 HTTP " + std::to_wstring(status);
            }
        } else {
            err = L"请求失败（请检查网络或更新地址）";
        }
        WinHttpCloseHandle(req);
    } else {
        err = L"创建网络请求失败";
    }
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    if (ok && out.empty()) { err = L"服务器返回内容为空"; return false; }
    // 去掉 UTF-8 BOM
    if (out.size() >= 3 && (unsigned char)out[0] == 0xEF && (unsigned char)out[1] == 0xBB &&
        (unsigned char)out[2] == 0xBF) {
        out.erase(0, 3);
    }
    return ok;
}
static std::wstring trimW(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}
static std::vector<std::wstring> splitLines(const std::string& utf8) {
    std::wstring w = utf8ToWide(utf8);
    std::vector<std::wstring> lines;
    size_t i = 0;
    while (i <= w.size()) {
        size_t j = w.find('\n', i);
        if (j == std::wstring::npos) j = w.size();
        lines.push_back(trimW(w.substr(i, j - i)));
        if (j == w.size()) break;
        i = j + 1;
    }
    return lines;
}
static bool newerVersion(const std::wstring& a, const std::wstring& b) {
    auto parse = [](const std::wstring& s) {
        std::vector<int> v;
        size_t i = 0;
        while (i <= s.size()) {
            size_t j = s.find(L'.', i);
            if (j == std::wstring::npos) j = s.size();
            std::wstring part = s.substr(i, j - i);
            int n = 0;
            for (wchar_t ch : part) if (ch >= L'0' && ch <= L'9') n = n * 10 + (ch - L'0'); else break;
            v.push_back(n);
            if (j == s.size()) break;
            i = j + 1;
        }
        return v;
    };
    std::vector<int> x = parse(a), y = parse(b);
    size_t n = std::max(x.size(), y.size());
    for (size_t i = 0; i < n; ++i) {
        int xv = i < x.size() ? x[i] : 0, yv = i < y.size() ? y[i] : 0;
        if (xv != yv) return xv > yv;
    }
    return false;
}

// ---------- 在线词库：下载、解析、与本地词库智能合并 ----------
struct DictEntry {
    std::wstring word, code;
    int weight = 10;
};
// 同时支持：① 本程序格式（词<TAB>编码<TAB>权重）；
//           ② Rime 码表 YAML（... 之后的 词<TAB>编码<TAB>权重<TAB>词干）；
//           ③ 两列纯文本（词<TAB>编码，权重按 10）。
static bool parseDictText(const std::string& raw, std::vector<DictEntry>& out, std::wstring& err) {
    out.clear();
    std::vector<std::wstring> lines;
    size_t i = 0, n = raw.size();
    if (n >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB &&
        (unsigned char)raw[2] == 0xBF) i = 3;
    while (i <= n) {
        size_t j = raw.find('\n', i);
        if (j == std::string::npos) j = n;
        std::string ln = raw.substr(i, j - i);
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        lines.push_back(utf8ToWide(ln));
        if (j == n) break;
        i = j + 1;
    }
    // Rime 码表头部（YAML 元信息）以单独一行 "..." 结束；普通文本词库从头解析
    size_t start = 0;
    for (size_t k = 0; k < lines.size() && k < 160; ++k) {
        if (trimW(lines[k]) == L"...") { start = k + 1; break; }
    }
    std::unordered_map<std::wstring, size_t> idx;
    size_t bad = 0;
    for (size_t k = start; k < lines.size(); ++k) {
        const std::wstring& line = lines[k];
        std::wstring t = trimW(line);
        if (t.empty() || t[0] == L'#') continue;
        std::vector<std::wstring> parts;
        size_t p = 0;
        while (true) {
            size_t q = line.find(L'\t', p);
            if (q == std::wstring::npos) { parts.push_back(trimW(line.substr(p))); break; }
            parts.push_back(trimW(line.substr(p, q - p)));
            p = q + 1;
            if (parts.size() >= 4) break;
        }
        bool ok = parts.size() >= 2 && !parts[0].empty() && !parts[1].empty() &&
                  parts[1].size() <= 8;
        if (ok) {
            for (wchar_t ch : parts[1]) if (ch < L'a' || ch > L'z') { ok = false; break; }
        }
        if (!ok) { ++bad; continue; }
        double wd = 10.0;
        if (parts.size() >= 3 && !parts[2].empty()) {
            wchar_t* endp = nullptr;
            wd = wcstod(parts[2].c_str(), &endp);
            if (!endp || endp == parts[2].c_str()) wd = 10.0;
        }
        int w = (int)std::lround(wd);
        if (w < 1) w = 10;
        if (w > 100000) w = 100000;
        DictEntry e;
        e.word = parts[0];
        e.code = parts[1];
        e.weight = w;
        std::wstring key = e.word + L"\t" + e.code;
        auto it = idx.find(key);
        if (it == idx.end()) { idx[key] = out.size(); out.push_back(e); }
        else if (w > out[it->second].weight) out[it->second].weight = w;
    }
    if (out.size() < 1000) {
        err = L"有效词条不足 1000 条（当前 " + std::to_wstring(out.size()) + L" 条）";
        return false;
    }
    if (bad * 5 > out.size()) {
        err = L"存在过多无法识别的行";
        return false;
    }
    return true;
}
// 校验并部署词库（备份 .bak、原子替换）。成功返回 true 并更新统计。
static bool deployDictFile(const std::wstring& srcFile, std::wstring& err) {
    if (g_installDir.empty()) { err = L"未找到安装目录"; return false; }
    std::string data;
    if (!readAllBytes(srcFile, data)) { err = L"无法读取所选文件（过大或不是文本文件）"; return false; }
    std::vector<DictEntry> entries;
    if (!parseDictText(data, entries, err)) {
        err = L"词库格式无效：" + err;
        return false;
    }
    std::string out = "# wubi86 IME dict | text\tcode\tweight\n";
    out.reserve(out.size() + entries.size() * 28);
    for (const auto& e : entries) {
        out += wideToUtf8(e.word);
        out.push_back('\t');
        out += wideToUtf8(e.code);
        out.push_back('\t');
        out += std::to_string(e.weight);
        out.push_back('\n');
    }
    std::wstring dataDir = g_installDir + L"\\data";
    CreateDirectoryW(g_installDir.c_str(), nullptr);
    CreateDirectoryW(dataDir.c_str(), nullptr);
    std::wstring dst = dataDir + L"\\wubi86.txt";
    if (GetFileAttributesW(dst.c_str()) != INVALID_FILE_ATTRIBUTES)
        CopyFileW(dst.c_str(), (dst + L".bak").c_str(), FALSE);
    if (!writeBytesAtomic(dst, out.data(), out.size(), err)) return false;
    // 本地导入只能替换五笔词库，没有对应拼音编码：移除旧拼音词库，
    // 让混合/纯拼音明确回退纯五笔，避免拿不匹配的两份词库混跑。
    std::wstring pyDst = dataDir + L"\\pinyin86.txt";
    if (GetFileAttributesW(pyDst.c_str()) != INVALID_FILE_ATTRIBUTES) {
        CopyFileW(pyDst.c_str(), (pyDst + L".bak").c_str(), FALSE);
        DeleteFileW(pyDst.c_str());
    }
    refreshDictInfo();
    return true;
}

// 将远端词库合并进当前词库：只增不删、权重取大——保留本机词频调校、自造新词与扩展词。
static bool mergeDictWithLocal(const std::wstring& localPath, const std::vector<DictEntry>& remote,
                               std::string& mergedOut, int& added, int& upgraded, int& total,
                               std::wstring& err) {
    std::vector<DictEntry> local;
    std::unordered_map<std::wstring, size_t> idx;
    if (GetFileAttributesW(localPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::string old;
        if (!readAllBytes(localPath, old)) { err = L"无法读取当前词库文件"; return false; }
        std::wstring ignore;
        parseDictText(old, local, ignore);
    }
    for (size_t k = 0; k < local.size(); ++k) idx[local[k].word + L"\t" + local[k].code] = k;
    added = upgraded = 0;
    for (const auto& e : remote) {
        std::wstring key = e.word + L"\t" + e.code;
        auto it = idx.find(key);
        if (it == idx.end()) {
            idx[key] = local.size();
            local.push_back(e);
            ++added;
        } else if (e.weight > local[it->second].weight) {
            local[it->second].weight = e.weight;
            ++upgraded;
        }
    }
    total = (int)local.size();
    if (added == 0 && upgraded == 0) { mergedOut.clear(); return true; }
    std::string s = "# wubi86 IME dict | text\tcode\tweight\n";
    s.reserve(s.size() + local.size() * 28);
    for (const auto& e : local) {
        s += wideToUtf8(e.word);
        s.push_back('\t');
        s += wideToUtf8(e.code);
        s.push_back('\t');
        s += std::to_string(e.weight);
        s.push_back('\n');
    }
    mergedOut.swap(s);
    return true;
}

struct DictJob {
    HWND         hwnd = nullptr;
    std::wstring installDir;
    std::wstring customUrl;   // 兼容旧版高级配置；留空时只使用内置开源镜像
};
static DWORD WINAPI dictUpdateWorker(LPVOID param) {
    std::unique_ptr<DictJob> job((DictJob*)param);
    std::unique_ptr<AsyncResult> res(new AsyncResult());
    res->kind = ASYNC_DICT;
    res->level = 2;
    auto finish = [&](int level, const std::wstring& text) -> DWORD {
        res->level = level;
        res->text = text;
        PostMessageW(job->hwnd, WM_APP_ASYNC_DONE, 0, (LPARAM)res.release());
        return 0;
    };
    std::vector<std::wstring> urls;
    if (!job->customUrl.empty()) urls.push_back(job->customUrl);
    for (auto u : DICT_MIRRORS) {
        bool dup = false;
        for (auto& x : urls) if (_wcsicmp(x.c_str(), u) == 0) dup = true;
        if (!dup) urls.push_back(u);
    }
    std::string payload, pyPayload;
    std::wstring lastErr = L"未知错误", lastPyErr = L"未知错误";
    bool fetched = false, pyFetched = false;
    for (const auto& u : urls) {
        std::wstring e;
        if (httpGet(u, payload, e, 20000) && payload.size() > 1024) { fetched = true; break; }
        lastErr = e.empty() ? L"响应内容为空" : e;
    }
    if (!fetched) return finish(2, L"在线更新失败：" + lastErr + L"（请检查网络，或改用本地导入）");

    for (auto u : PINYIN_MIRRORS) {
        std::wstring e;
        if (httpGet(u, pyPayload, e, 20000) && pyPayload.size() > 1000 * 1024) { pyFetched = true; break; }
        lastPyErr = e.empty() ? L"响应内容为空" : e;
    }
    if (!pyFetched)
        return finish(2, L"拼音词库获取失败：" + lastPyErr + L"，已保留当前词库（五笔/拼音必须成对更新）");

    std::vector<DictEntry> remote;
    std::wstring perr;
    if (!parseDictText(payload, remote, perr))
        return finish(2, L"在线词库校验未通过：" + perr + L"，已保留当前词库");
    std::wstring why;
    if (!pinyinHeaderValid(pyPayload, payload, remote.size(), why))
        return finish(2, L"词库校验未通过：" + why + L"，已保留当前词库");

    std::wstring dataDir = job->installDir + L"\\data";
    std::wstring dst = dataDir + L"\\wubi86.txt";
    std::wstring pyDst = dataDir + L"\\pinyin86.txt";

    std::string oldW, oldP;
    const bool sameW = readAllBytes(dst, oldW) && oldW == payload;
    const bool sameP = readAllBytes(pyDst, oldP) && oldP == pyPayload;
    if (sameW && sameP)
        return finish(1, L"当前已是最新词库（共 " + formatInt((uint64_t)remote.size()) +
                           L" 条，五笔+拼音同源），无需更新");

    std::vector<DictEntry> local;
    int oldCount = 0;
    if (readAllBytes(dst, oldW)) {
        std::wstring ignore;
        parseDictText(oldW, local, ignore);
        oldCount = (int)local.size();
    }

    CreateDirectoryW(job->installDir.c_str(), nullptr);
    CreateDirectoryW(dataDir.c_str(), nullptr);
    if (GetFileAttributesW(dst.c_str()) != INVALID_FILE_ATTRIBUTES)
        CopyFileW(dst.c_str(), (dst + L".bak").c_str(), FALSE);
    if (GetFileAttributesW(pyDst.c_str()) != INVALID_FILE_ATTRIBUTES)
        CopyFileW(pyDst.c_str(), (pyDst + L".bak").c_str(), FALSE);

    std::wstring werr;
    if (!writeBytesAtomic(dst, payload.data(), payload.size(), werr))
        return finish(2, L"写入五笔词库失败：" + werr + L"，已保留原词库");
    if (!writeBytesAtomic(pyDst, pyPayload.data(), pyPayload.size(), werr)) {
        // 拼音写失败就回滚五笔，绝不留下一对不匹配的词库
        if (GetFileAttributesW((dst + L".bak").c_str()) != INVALID_FILE_ATTRIBUTES)
            CopyFileW((dst + L".bak").c_str(), dst.c_str(), FALSE);
        return finish(2, L"写入拼音词库失败：" + werr + L"，已回滚并保留原词库");
    }

    const int added = (int)remote.size() - oldCount;
    std::wstring msg = L"词库已更新：五笔+拼音同源校验通过，共 " + formatInt((uint64_t)remote.size()) + L" 条";
    if (added > 0) msg += L"（新增 " + std::to_wstring(added) + L" 条）";
    msg += L"；下一次按键自动生效";
    return finish(1, msg);
}
static bool startDictUpdate() {
    if (g_updatingDict) return false;
    if (!g_installed) {
        setMsg(2, L"尚未安装「王的五笔」，请先安装后再更新词库");
        return false;
    }
    auto* job = new DictJob();
    job->hwnd = g_hwnd;
    job->installDir = g_installDir;
    job->customUrl = g_updateCfg.dictUrl;
    g_updatingDict = true;
    setMsg(0, L"正在连接开源词库源，检查并获取最新词条…");
    render();
    HANDLE th = CreateThread(nullptr, 0, dictUpdateWorker, job, 0, nullptr);
    if (!th) {
        delete job;
        g_updatingDict = false;
        setMsg(2, L"无法启动更新任务，请重试");
        render();
        return false;
    }
    CloseHandle(th);
    return true;
}

// ---------- 软件更新：安装包后台下载 ----------
// 原来这段是同步跑在 UI 线程上的：15 MB 下完之前窗口不响应任何消息，
// 鼠标指针一直转圈，用户以为程序卡死。改成和词库更新一样丢到工作线程，
// 下载期间窗口照常可拖动、可滚动、可切页面。
struct AppJob {
    HWND         hwnd = nullptr;
    std::wstring url;
    std::wstring ver;
};
static bool g_downloadingApp = false;

static DWORD WINAPI appDownloadWorker(LPVOID param) {
    std::unique_ptr<AppJob> job((AppJob*)param);
    std::unique_ptr<AsyncResult> res(new AsyncResult());
    res->kind = ASYNC_APP;
    auto finish = [&](int level, const std::wstring& text) -> DWORD {
        res->level = level;
        res->text = text;
        PostMessageW(job->hwnd, WM_APP_ASYNC_DONE, 0, (LPARAM)res.release());
        return 0;
    };
    std::string data;
    std::wstring err;
    if (!httpGet(job->url, data, err, 60000)) return finish(2, L"下载失败：" + err);
    if (data.size() < 100000 || data[0] != 'M' || data[1] != 'Z')
        return finish(2, L"下载的文件不是有效的 Windows 安装程序");
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring path = std::wstring(tmp) + L"WangWubiSetup-" + job->ver + L".exe";
    std::wstring werr;
    if (!writeBytesAtomic(path, data.data(), data.size(), werr))
        return finish(2, L"保存安装程序失败：" + werr);
    res->path = path;
    return finish(1, L"新版本 v" + job->ver + L" 已下载，正在启动安装程序…");
}

static bool startAppDownload() {
    if (g_downloadingApp || g_newUrl.empty()) return false;
    auto* job = new AppJob();
    job->hwnd = g_hwnd;
    job->url = g_newUrl;
    job->ver = g_newVer;
    g_downloadingApp = true;
    setMsg(0, L"正在后台下载 v" + g_newVer + L" 安装程序…（期间可正常操作本窗口）");
    render();
    HANDLE th = CreateThread(nullptr, 0, appDownloadWorker, job, 0, nullptr);
    if (!th) {
        delete job;
        g_downloadingApp = false;
        setMsg(2, L"无法启动下载任务，请重试");
        render();
        return false;
    }
    CloseHandle(th);
    return true;
}

// ---------- 输入法列表（当前用户） ----------
// 这里原来是硬编码的旧 GUID，跟 register.cpp 用的 common.h 完全脱钩：
// 升级一换 CLSID，设置程序就会把新装的输入法判成「未安装」，
// 「添加到输入法列表」还会把废弃的旧 CLSID 写回注册表。
// 现在统一从 common.h 的 CLSID_WubiIME / GUID_WubiProfile 生成。
static std::wstring CLSID_STR;
static std::wstring PROFILE_STR;
static std::wstring IME_PROFILE_ID;

static void initIdentity() {
    if (!CLSID_STR.empty()) return;
    wchar_t c[64] = {}, p[64] = {};
    StringFromGUID2(CLSID_WubiIME, c, 64);
    StringFromGUID2(GUID_WubiProfile, p, 64);
    CLSID_STR = c;
    PROFILE_STR = p;
    IME_PROFILE_ID = std::wstring(L"0804:") + CLSID_STR + PROFILE_STR;
}

static const wchar_t* USER_PROFILE_KEY = L"Control Panel\\International\\User Profile\\zh-Hans-CN";
static const wchar_t* SORT_ORDER_KEY = L"Software\\Microsoft\\CTF\\SortOrder\\AssemblyItem\\0x00000804\\{34745C63-B2F0-4784-8B67-5E12C8701A31}";
typedef BOOL (CALLBACK *PFN_InstallLayoutOrTip)(LPCWSTR, DWORD);

static bool regValueExists(HKEY hk, const wchar_t* sub, const wchar_t* name) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(hk, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    DWORD type = 0, sz = 0;
    LONG r = RegQueryValueExW(k, name, nullptr, &type, nullptr, &sz);
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
static bool regSetStr(HKEY hk, const wchar_t* sub, const wchar_t* name, const std::wstring& val) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(hk, sub, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    LONG r = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)val.c_str(),
                            (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
static bool regSetDword(HKEY hk, const wchar_t* sub, const wchar_t* name, DWORD val) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(hk, sub, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    LONG r = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&val, sizeof(val));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
static bool inUserLanguageList() {
    initIdentity();
    return regValueExists(HKEY_CURRENT_USER, USER_PROFILE_KEY, IME_PROFILE_ID.c_str());
}
static bool addToUserLanguageList() {
    initIdentity();
    HMODULE m = LoadLibraryW(L"input.dll");
    if (m) {
        auto fn = (PFN_InstallLayoutOrTip)GetProcAddress(m, "InstallLayoutOrTip");
        if (fn) fn(IME_PROFILE_ID.c_str(), 0);
        FreeLibrary(m);
    }
    if (!inUserLanguageList()) {
        regSetDword(HKEY_CURRENT_USER, USER_PROFILE_KEY, IME_PROFILE_ID.c_str(), 1);
        int slot = -1;
        for (int i = 0; i < 32; ++i) {
            wchar_t nm[16];
            swprintf(nm, 16, L"%08X", i);
            std::wstring sub = std::wstring(SORT_ORDER_KEY) + L"\\" + nm;
            if (!regKeyExists(HKEY_CURRENT_USER, sub.c_str())) { slot = i; break; }
            if (_wcsicmp(regGetStr(HKEY_CURRENT_USER, sub.c_str(), L"CLSID").c_str(), CLSID_STR.c_str()) == 0) { slot = i; break; }
        }
        if (slot < 0) slot = 31;
        wchar_t nm[16];
        swprintf(nm, 16, L"%08X", slot);
        std::wstring sub = std::wstring(SORT_ORDER_KEY) + L"\\" + nm;
        regSetStr(HKEY_CURRENT_USER, sub.c_str(), L"CLSID", CLSID_STR);
        regSetDword(HKEY_CURRENT_USER, sub.c_str(), L"KeyboardLayout", 0);
        regSetStr(HKEY_CURRENT_USER, sub.c_str(), L"Profile", PROFILE_STR);
    }
    return inUserLanguageList();
}

// ---------- 状态刷新 ----------
// 当前 CLSID 注册的 DLL 真实路径：注册表是唯一真相源，
// 不能猜 %LOCALAPPDATA%\WubiIME（1.7 起 DLL 在版本子目录里，猜错就判成「未安装」）
static std::wstring activeDllPath() {
    initIdentity();
    std::wstring key = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + CLSID_STR + L"\\InprocServer32";
    std::wstring dll = regGetStr(HKEY_LOCAL_MACHINE, key.c_str(), nullptr);
    if (dll.empty()) dll = regGetStr(HKEY_CURRENT_USER, key.c_str(), nullptr);
    return dll;
}
static std::wstring parentDir(const std::wstring& p) {
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? p : p.substr(0, pos);
}

static void refreshState() {
    initIdentity();
    std::wstring dll = activeDllPath();
    g_installDir = dll.empty() ? defaultInstallDir() : parentDir(dll);
    std::wstring tip = std::wstring(L"Software\\Microsoft\\CTF\\TIP\\") + CLSID_STR;
    g_installed = (regKeyExists(HKEY_LOCAL_MACHINE, tip.c_str()) || regKeyExists(HKEY_CURRENT_USER, tip.c_str())) &&
                  !dll.empty() &&
                  GetFileAttributesW(dll.c_str()) != INVALID_FILE_ATTRIBUTES;
    g_installedVer = g_installed ? installedVersion() : std::wstring();
    g_inList = inUserLanguageList();
    g_settings = loadUiSettings(userSettingsPath());
    g_updateCfg = loadUpdateConfig(userSettingsPath());
    // 更新地址默认走本仓库 Release 里的 latest.txt；配置里显式写了才以配置为准。
    // 写成 off / none 表示关闭在线检查（内网或不想联网的机器）。
    if (g_updateCfg.appUrl.empty()) g_updateCfg.appUrl = WUBI_APP_UPDATE_URL;
    else if (_wcsicmp(g_updateCfg.appUrl.c_str(), L"off") == 0 ||
             _wcsicmp(g_updateCfg.appUrl.c_str(), L"none") == 0)
        g_updateCfg.appUrl.clear();
    refreshDictInfo();
}
static void setMsg(int kind, const std::wstring& m) { g_msgKind = kind; g_msg = m; }

// ---------- GDI+ 形状 / 文本 / 按钮 ----------
static void makeRoundRect(GraphicsPath& p, const RectF& r, REAL radius) {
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
static void fillRound(Graphics& g, const RectF& r, REAL radius, const Color& c) {
    GraphicsPath p; makeRoundRect(p, r, radius);
    SolidBrush br(c); g.FillPath(&br, &p);
}
static void strokeRound(Graphics& g, const RectF& r, REAL radius, const Color& c, REAL width) {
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
                       bool primary, bool enabled, int id, double fontSize = 12.5) {
    RectF r = RF(rc);
    bool hover = enabled && g_hover == id;
    bool press = enabled && g_pressed == id;
    REAL rad = (REAL)S(9);
    Color bg, fg, border;
    if (primary) {
        border = Col(0, 0, 0, 0);
        bg = !enabled ? g_pal.btnPriBgDisabled : (press ? g_pal.btnPriBgPress : (hover ? g_pal.btnPriBgHover : g_pal.btnPriBg));
        // 禁用态原来是白字配浅蓝底，等于看不见；改成主蓝字，保证可读
        fg = !enabled ? g_pal.accentDeep : g_pal.btnPriFg;
    } else {
        border = g_pal.btnBorder;
        bg = !enabled ? g_pal.btnBgDisabled : (press ? g_pal.btnBgPress : (hover ? g_pal.btnBgHover : g_pal.btnBg));
        fg = enabled ? g_pal.btnFg : g_pal.btnFgDisabled;
    }
    fillRound(g, r, rad, bg);
    if (border.GetA() > 0) strokeRound(g, r, rad, border, 1.0f);
    StringFormat f;
    f.SetAlignment(StringAlignmentCenter);
    f.SetLineAlignment(StringAlignmentCenter);
    f.SetFormatFlags(StringFormatFlagsNoWrap);
    SolidBrush br(fg);
    g.DrawString(label.c_str(), (INT)label.size(), &fc.get(fontSize * g_s, primary), r, &f, &br);
}

// 外观设置页的候选窗预览（与真实候选窗同款视觉：圆角卡片、阴影、页码、更多 +、绿色「新」）
static void drawMiniCandidate(Graphics& g, FontCache& fc, const RectF& area, double fontScale, int theme,
                              bool sysDark, double uiScale) {
    const bool dark = (theme == 2) || (theme == 0 && sysDark);
    const double ms = 0.88 * (fontScale > 0.95 ? fontScale : 1.0);
    const double q = ms * uiScale;
    const REAL padX = (REAL)(10 * q);
    const REAL cellW = (REAL)(80 * q);
    const REAL itemH = (REAL)(28 * q);
    const REAL headerH = (REAL)(28 * q);
    const REAL cardW = padX * 2 + cellW * 5;
    const REAL cardH = headerH + itemH + (REAL)(8 * q);
    REAL x = area.X + (area.Width - cardW) / 2.0f;
    REAL y = area.Y + (area.Height - cardH) / 2.0f;

    Color card   = dark ? Col(30, 32, 36)   : Col(255, 255, 255);
    Color border = dark ? Col(55, 60, 68)   : Col(226, 232, 240);
    Color brand  = dark ? Col(140, 148, 160) : Col(148, 163, 184);
    Color code   = dark ? Col(122, 162, 255) : Col(37, 99, 235);
    Color text   = dark ? Col(229, 231, 235) : Col(31, 41, 55);
    Color index  = dark ? Col(107, 114, 128) : Col(148, 163, 184);
    Color selBg  = dark ? Col(40, 68, 112)  : Col(232, 241, 255);
    Color selTx  = dark ? Col(255, 255, 255) : Col(29, 78, 216);
    Color selIdx = dark ? Col(191, 219, 254) : Col(59, 130, 246);
    Color chipBg = dark ? Col(43, 58, 85)   : Col(238, 244, 255);
    Color chipTx = dark ? Col(147, 197, 253) : Col(37, 99, 235);
    Color page   = dark ? Col(148, 163, 184) : Col(100, 116, 139);
    Color newBg  = dark ? Col(22, 101, 52)  : Col(220, 252, 231);
    Color newTx  = dark ? Col(134, 239, 172) : Col(22, 163, 74);

    REAL rad = (REAL)(10 * q);
    for (int k = 6; k >= 1; --k) {
        REAL grow = (REAL)k * (REAL)q;
        fillRound(g, RectF(x - grow, y - grow + 2.0f * (REAL)q, cardW + grow * 2, cardH + grow * 2),
                  rad + grow, dark ? Col(0, 0, 0, 10 + (6 - k) * 5) : Col(15, 23, 42, 5 + (6 - k) * 2));
    }
    fillRound(g, RectF(x, y, cardW, cardH), rad, card);
    strokeRound(g, RectF(x, y, cardW, cardH), rad, border, 1.0f);

    auto t = [&](const std::wstring& s, double px, bool bold, const Color& c, const RectF& rc,
                 StringAlignment h) {
        StringFormat fmt;
        fmt.SetAlignment(h);
        fmt.SetLineAlignment(StringAlignmentCenter);
        fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        SolidBrush br(c);
        g.DrawString(s.c_str(), (INT)s.size(), &fc.get(px, bold), rc, &fmt, &br);
    };
    auto meas = [&](const std::wstring& s, double px, bool bold) {
        RectF lay(0, 0, 2000, 200), out;
        g.MeasureString(s.c_str(), (INT)s.size(), &fc.get(px, bold), lay, &out);
        return out;
    };

    // 顶栏与真实候选窗一致：只有编码，右上只有 < 1 / 2 > 翻页
    REAL brandPx = (REAL)(11 * q), codePx = (REAL)(13.5 * q), chipPx = (REAL)(10 * q);
    t(L"khlg", codePx, true, code,
      RectF(x + padX, y, 100.0f * (REAL)q, headerH), StringAlignmentNear);
    REAL navBox = (REAL)(17 * q);
    RectF nextRc(x + cardW - padX - navBox, y + (headerH - navBox) / 2.0f, navBox, navBox);
    RectF prevRc(nextRc.X - (REAL)(34 * q) - navBox, nextRc.Y, navBox, navBox);
    t(L">", (REAL)(9 * q), false, page, nextRc, StringAlignmentCenter);
    t(L"<", (REAL)(9 * q), false, page, prevRc, StringAlignmentCenter);
    t(L"1 / 2", chipPx, false, page,
      RectF(prevRc.GetRight(), y, nextRc.X - prevRc.GetRight(), headerH), StringAlignmentCenter);

    const wchar_t* words[5] = { L"中国", L"跨国", L"跑车", L"中", L"国" };
    REAL candPx = (REAL)(13 * q), numPx = (REAL)(9.5 * q);
    for (int i = 0; i < 5; ++i) {
        REAL cx = x + padX + (REAL)i * cellW;
        REAL cy = y + headerH;
        if (i == 0) {
            fillRound(g, RectF(cx + (REAL)q, cy + 2.0f * (REAL)q, cellW - 2.0f * (REAL)q, itemH - 4.0f * (REAL)q),
                      (REAL)(7 * q), selBg);
        }
        bool sel = (i == 0);
        t(std::to_wstring(i + 1), numPx, false, sel ? selIdx : index,
          RectF(cx + 6.0f * (REAL)q, cy, 12.0f * (REAL)q, itemH), StringAlignmentFar);
        t(words[i], candPx, sel, sel ? selTx : text,
          RectF(cx + 23.0f * (REAL)q, cy, cellW - 26.0f * (REAL)q, itemH), StringAlignmentNear);
    }
    // 自造新词提示（预览第二行：紧凑单行示意）
    if (cardH + 40 * q < area.Height) {
        REAL ny = y + cardH + 8.0f * (REAL)q;
        RectF tag(x + padX, ny, (REAL)(112 * q), (REAL)(20 * q));
        fillRound(g, tag, (REAL)(6 * q), newBg);
        t(L"新词「碳氢」会自动记住", (REAL)(9.5 * q), false, newTx, tag, StringAlignmentCenter);
    }
}

// ---------- 布局 ----------
static void computeGeom() {
    g_s = uiScaleDpi() / 96.0;
    if (g_s < 0.75) g_s = 0.75;
    g_cardW = S(CW);
    g_cardH = S(CH);
    g_winW = g_cardW + S(MARGIN) * 2;
    g_winH = g_cardH + S(MARGIN) * 2;

    rcClose = SRect(752, 16, 32, 32);
    for (int i = 0; i < 6; ++i) rcNav[i] = SRect(14, 100 + i * 46, 168, 38);

    rcEnable = SRect(224, 210, 130, 38);
    rcSys = SRect(364, 210, 104, 38);
    rcRepair = SRect(478, 210, 100, 38);
    rcOpenData = SRect(588, 210, 96, 38);
    rcUninstall = SRect(694, 210, 60, 38);

    rcReset = SRect(612, 22, 104, 30);
    for (int i = 0; i < 3; ++i) {
        rcScale[i] = SRect(228 + i * 138, 116, 136, 32);
        rcTheme[i] = SRect(228 + i * 138, 192, 136, 32);
        rcMode[i]  = SRect(228 + i * 138, 268, 136, 32);
    }
    rcPreview = SRect(224, 344, 548, 168);

    // 本地词库只剩「导入」一个入口：「打开目录」已按用户要求移除
    // （打开资源管理器选中一个 txt 对普通用户没有意义，只有「导入」是真正的操作）
    rcPickDict = SRect(596, 450, 160, 38);
    rcOnlineDict = SRect(244, 342, 192, 40);

    rcCheckUpd = SRect(224, 220, 150, 38);
    rcDownloadNew = SRect(582, 286, 170, 34);

    rcTextView = SRect(220, 96, 530, 452);
}

static RECT regionRect(int id) {
    if (id == R_CLOSE) return rcClose;
    if (id >= R_NAV0 && id < R_NAV0 + 6) return rcNav[id - R_NAV0];
    if (id >= R_SCALE0 && id < R_SCALE0 + 3) return rcScale[id - R_SCALE0];
    if (id >= R_THEME0 && id < R_THEME0 + 3) return rcTheme[id - R_THEME0];
    if (id >= R_MODE0 && id < R_MODE0 + 3) return rcMode[id - R_MODE0];
    switch (id) {
    case R_SYS: return rcSys;
    case R_REPAIR: return rcRepair;
    case R_OPENDATA: return rcOpenData;
    case R_UNINSTALL: return rcUninstall;
    case R_ENABLE: return rcEnable;
    case R_RESET: return rcReset;
    case R_PICKDICT: return rcPickDict;
    case R_ONLINEDICT: return rcOnlineDict;
    case R_CHECKUPD: return rcCheckUpd;
    case R_DOWNLOADNEW: return rcDownloadNew;
    default: return RECT{ 0, 0, 0, 0 };
    }
}
static bool regionEnabled(int id) {
    if (id == R_UNINSTALL) return g_installed;
    if (id == R_REPAIR) return true;
    if (id == R_ONLINEDICT) return !g_updatingDict && g_installed;
    if (id == R_DOWNLOADNEW) return g_hasNew && !g_newUrl.empty();
    if (id == R_CHECKUPD) return true;
    return true;
}
static int hitTest(int x, int y) {
    // 输入为卡片坐标（已减去阴影边距）
    std::vector<int> ids;
    ids.push_back(R_CLOSE);
    for (int i = 0; i < 6; ++i) ids.push_back(R_NAV0 + i);
    switch (g_page) {
    case PAGE_OVERVIEW:
        ids.insert(ids.end(), { R_ENABLE, R_SYS, R_REPAIR, R_OPENDATA, R_UNINSTALL });
        break;
    case PAGE_LOOK:
        ids.push_back(R_RESET);
        for (int i = 0; i < 3; ++i) ids.push_back(R_SCALE0 + i);
        for (int i = 0; i < 3; ++i) ids.push_back(R_THEME0 + i);
        for (int i = 0; i < 3; ++i) ids.push_back(R_MODE0 + i);
        break;
    case PAGE_DICT:
        ids.insert(ids.end(), { R_PICKDICT, R_ONLINEDICT });
        break;
    case PAGE_UPDATE:
        ids.insert(ids.end(), { R_CHECKUPD });
        if (g_hasNew && !g_newUrl.empty()) ids.push_back(R_DOWNLOADNEW);
        break;
    default: break;
    }
    POINT p = { x, y };
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) {
        RECT r = regionRect(*it);
        if (PtInRect(&r, p)) return *it;
    }
    return R_NONE;
}

// ---------- 各页面绘制 ----------
static void drawSidebar(Graphics& g, FontCache& fc) {
    const double s = g_s;
    // 侧栏背景（裁切到卡片圆角）
    {
        GraphicsPath card;
        makeRoundRect(card, RectF(0, 0, (REAL)g_cardW, (REAL)g_cardH), (REAL)S(18));
        g.SetClip(&card, CombineModeReplace);
        SolidBrush sb(g_pal.side);
        g.FillRectangle(&sb, (REAL)0, (REAL)0, (REAL)S(SIDEBAR_W), (REAL)g_cardH);
        g.ResetClip();
    }
    // 品牌区
    if (g_logo) {
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.DrawImage(g_logo, RF2(20, 20, 40, 40));
    }
    txt(g, fc, WUBI_BRAND, 16.5, true, g_pal.text, 70, 18, 120, 24);
    txt(g, fc, L"五笔86 · v" + std::wstring(WUBI_VERSION_STR), 10.5, false, g_pal.textMuted,
        70, 40, 120, 18);

    // 导航
    const wchar_t* navs[6] = { L"概览", L"外观设置", L"词库更新", L"软件更新", L"版本说明", L"个人说明" };
    for (int i = 0; i < 6; ++i) {
        RectF r = RF(rcNav[i]);
        bool active = (g_page == i);
        if (active) {
            fillRound(g, r, (REAL)S(9), g_pal.accent);
        } else if (g_hover == R_NAV0 + i) {
            fillRound(g, r, (REAL)S(9), g_pal.chipBg);
        }
        SolidBrush br(active ? g_pal.btnPriFg : g_pal.textSub);
        StringFormat f;
        f.SetAlignment(StringAlignmentNear);
        f.SetLineAlignment(StringAlignmentCenter);
        f.SetFormatFlags(StringFormatFlagsNoWrap);
        g.DrawString(navs[i], -1, &fc.get((active ? 12.8 : 12.5) * s, active),
                     RF2(30, 100 + i * 46, 140, 38), &f, &br);
    }

    // 底部说明
    txt(g, fc, L"本地离线 · 不上传输入内容", 10.0, false, g_pal.textFaint, 20, 520, 160, 18);
    txt(g, fc, L"WANG'S WUBI 86", 9.5, false, g_pal.textFaint, 20, 540, 160, 18);

    // 分隔线
    Pen sep(g_pal.border, 1.0f);
    g.DrawLine(&sep, (REAL)S(SIDEBAR_W), (REAL)0, (REAL)S(SIDEBAR_W), (REAL)g_cardH);
}
static void drawHeader(Graphics& g, FontCache& fc, const wchar_t* title, const wchar_t* sub) {
    txt(g, fc, title, 19, true, g_pal.text, 224, 22, 380, 28);
    txt(g, fc, sub, 11.2, false, g_pal.textMuted, 224, 52, 470, 18);
    RectF cr = RF(rcClose);
    if (g_hover == R_CLOSE) fillRound(g, cr, cr.Height / 2, g_pal.closeHover);
    REAL cx = cr.X + cr.Width / 2, cy = cr.Y + cr.Height / 2;
    REAL d = 6.0f * (REAL)S(1);
    Pen xp(g_pal.textMuted, 1.7f * (REAL)S(1));
    xp.SetStartCap(LineCapRound);
    xp.SetEndCap(LineCapRound);
    g.DrawLine(&xp, cx - d, cy - d, cx + d, cy + d);
    g.DrawLine(&xp, cx + d, cy - d, cx - d, cy + d);
}
static void drawMsg(Graphics& g, FontCache& fc, double y = 520) {
    if (g_msg.empty()) return;
    Color c = g_msgKind == 1 ? g_pal.success : (g_msgKind == 2 ? g_pal.danger : g_pal.textMuted);
    RectF r = RF2(224, y, 548, 22);
    StringFormat f;
    f.SetAlignment(StringAlignmentNear);
    f.SetLineAlignment(StringAlignmentCenter);
    f.SetFormatFlags(StringFormatFlagsNoWrap);
    f.SetTrimming(StringTrimmingEllipsisCharacter);
    SolidBrush br(c);
    g.DrawString(g_msg.c_str(), (INT)g_msg.size(), &fc.get(11.2 * g_s, false), r, &f, &br);
}

static void drawOverview(Graphics& g, FontCache& fc) {
    // 状态卡
    {
        RectF r = RF2(224, 92, 548, 96);
        fillRound(g, r, (REAL)S(12), g_pal.cardSoft);
        strokeRound(g, r, (REAL)S(12), g_pal.border, 1.0f);
        REAL cx = (REAL)S(248), cy = (REAL)S(92 + 34);
        SolidBrush dot(g_installed ? (g_pal.success) : g_pal.warn);
        g.FillEllipse(&dot, cx - 5.0f * S(1), cy - 5.0f * S(1), 10.0f * S(1), 10.0f * S(1));
        txt(g, fc, g_installed ? L"已安装" : L"未安装", 15, true, g_pal.text, 262, 102, 160, 24);
        // 副标题讲清“哪个版本”：已装版本读卸载项，程序版本另标，避免把本程序版本误读成已装版本
        std::wstring verLine;
        if (g_installed) {
            if (!g_installedVer.empty() && g_installedVer != WUBI_VERSION_STR)
                verLine = L"已装 v" + g_installedVer + L" · 本程序 v" + WUBI_VERSION_STR;
            else if (!g_installedVer.empty())
                verLine = L"已装 v" + g_installedVer;
            else
                verLine = std::wstring(WUBI_BRAND) + L" v" + WUBI_VERSION_STR;
        } else {
            verLine = std::wstring(L"本程序 v") + WUBI_VERSION_STR;
        }
        txt(g, fc, verLine, 11.5, false, g_pal.textMuted,
            262, 126, 250, 18);
        txt(g, fc, L"安装位置", 10.5, false, g_pal.textFaint, 248, 154, 70, 18);
        txt(g, fc, g_installDir, 11.2, false, g_pal.textSub, 320, 154, 436, 18);
        // 右侧状态胶囊：安装状态 + 是否已在输入法列表
        double px = 548 + 224 - 16 - 112;
        RectF pill((REAL)S(px), (REAL)S(108), (REAL)S(112), (REAL)S(26));
        bool okState = g_installed && g_inList;
        fillRound(g, pill, pill.Height / 2,
                  okState ? g_pal.successSoft : (g_installed ? g_pal.warnSoft : g_pal.chipBg));
        txt(g, fc, !g_installed ? L"待安装" : (g_inList ? L"已在输入法列表" : L"未在输入法列表"), 10.5, true,
            okState ? g_pal.success : (g_installed ? g_pal.warn : g_pal.textMuted),
            px, 108, 112, 26, StringAlignmentCenter);
    }

    // 操作按钮
    drawButton(g, fc, rcEnable, g_inList ? L"已在输入法列表" : L"添加到输入法列表",
               !g_inList, g_installed && !g_inList, R_ENABLE, 11.8);
    drawButton(g, fc, rcSys, L"输入法设置", false, true, R_SYS, 11.8);
    drawButton(g, fc, rcRepair, g_installed ? L"重新安装" : L"安装输入法", false, true, R_REPAIR, 11.8);
    drawButton(g, fc, rcOpenData, L"数据目录", false, true, R_OPENDATA, 11.8);
    drawButton(g, fc, rcUninstall, L"卸载", false, g_installed, R_UNINSTALL, 11.8);

    // 三步开始使用
    {
        RectF r = RF2(224, 262, 548, 174);
        fillRound(g, r, (REAL)S(12), g_pal.card);
        strokeRound(g, r, (REAL)S(12), g_pal.border, 1.0f);
        txt(g, fc, L"三步开始使用", 13.5, true, g_pal.text, 246, 276, 200, 22);
        const wchar_t* steps[3] = {
            g_inList ? L"按 Win+Space 或点任务栏右下角输入指示器，选择「王的五笔」即可打字"
                     : L"点上方「添加到输入法列表」，再按 Win+Space 选择「王的五笔」",
            L"在记事本输入 khlg，候选窗出现「1.中国」；空格 / 数字选词上屏",
            L"常用词会自动前移；候选字号与配色可在「外观设置」里即时调整"
        };
        for (int i = 0; i < 3; ++i) {
            double y = 312 + i * 40;
            RectF badge = RF2(246, y, 22, 22);
            fillRound(g, badge, 11.0f * S(1), g_pal.accentSoft);
            txt(g, fc, std::to_wstring(i + 1), 11.0, true, g_pal.accent, 246, y, 22, 22,
                StringAlignmentCenter);
            txt(g, fc, steps[i], 11.5, false, g_pal.textSub, 278, y - 2, 474, 26);
        }
    }

    // 底部两张信息卡
    {
        RectF r = RF2(224, 448, 268, 84);
        fillRound(g, r, (REAL)S(12), g_pal.cardSoft);
        strokeRound(g, r, (REAL)S(12), g_pal.border, 1.0f);
        txt(g, fc, L"当前词库", 11.5, true, g_pal.text, 240, 458, 120, 20);
        txt(g, fc, formatInt(g_dict.count) + L" 条 · " + formatBytes(g_dict.size), 15, true,
            g_pal.accent, 240, 478, 240, 26);
        txt(g, fc, L"更新于 " + formatTime(g_dict.stamp), 10.2, false, g_pal.textFaint, 240, 506, 240, 18);
    }
    {
        RectF r = RF2(504, 448, 268, 84);
        fillRound(g, r, (REAL)S(12), g_pal.cardSoft);
        strokeRound(g, r, (REAL)S(12), g_pal.border, 1.0f);
        txt(g, fc, L"本地数据", 11.5, true, g_pal.text, 520, 458, 120, 20);
        txt(g, fc, L"点选调权、自造新词自动保存", 11.0, false, g_pal.textMuted, 520, 478, 240, 18);
        txt(g, fc, L"外观与配色仅保存在本机", 11.0, false, g_pal.textMuted, 520, 496, 240, 18);
        txt(g, fc, wubiUserDir(), 9.8, false, g_pal.textFaint, 520, 514, 240, 14);
    }
    drawMsg(g, fc, 540);
}

static void drawLook(Graphics& g, FontCache& fc) {
    txt(g, fc, L"候选字号", 12.5, true, g_pal.text, 224, 88, 200, 20);
    const wchar_t* scaleLabels[3] = { L"标准 100%", L"较大 115%", L"特大 130%" };
    int selScale = g_settings.fontScale < 1.075 ? 0 : (g_settings.fontScale < 1.225 ? 1 : 2);
    {
        RectF track = RF2(224, 112, 420, 40);
        fillRound(g, track, (REAL)S(10), g_pal.chipBg);
        for (int i = 0; i < 3; ++i) {
            RectF opt = RF(rcScale[i]);
            if (i == selScale) {
                fillRound(g, opt, (REAL)S(8), g_pal.card);
                strokeRound(g, opt, (REAL)S(8), g_pal.accentBorder, 1.0f);
            } else if (g_hover == R_SCALE0 + i) {
                fillRound(g, opt, (REAL)S(8), g_pal.cardSoft);
            }
            StringFormat f;
            f.SetAlignment(StringAlignmentCenter);
            f.SetLineAlignment(StringAlignmentCenter);
            f.SetFormatFlags(StringFormatFlagsNoWrap);
            SolidBrush br(i == selScale ? g_pal.accent : g_pal.textMuted);
            g.DrawString(scaleLabels[i], -1, &fc.get(12.0 * g_s, i == selScale), opt, &f, &br);
        }
    }
    txt(g, fc, L"候选窗配色", 12.5, true, g_pal.text, 224, 168, 200, 20);
    const wchar_t* themeLabels[3] = { L"跟随系统", L"浅色", L"深色" };
    int selTheme = (g_settings.theme >= 0 && g_settings.theme <= 2) ? g_settings.theme : 0;
    {
        RectF track = RF2(224, 188, 420, 40);
        fillRound(g, track, (REAL)S(10), g_pal.chipBg);
        for (int i = 0; i < 3; ++i) {
            RectF opt = RF(rcTheme[i]);
            if (i == selTheme) {
                fillRound(g, opt, (REAL)S(8), g_pal.card);
                strokeRound(g, opt, (REAL)S(8), g_pal.accentBorder, 1.0f);
            } else if (g_hover == R_THEME0 + i) {
                fillRound(g, opt, (REAL)S(8), g_pal.cardSoft);
            }
            StringFormat f;
            f.SetAlignment(StringAlignmentCenter);
            f.SetLineAlignment(StringAlignmentCenter);
            f.SetFormatFlags(StringFormatFlagsNoWrap);
            SolidBrush br(i == selTheme ? g_pal.accent : g_pal.textMuted);
            g.DrawString(themeLabels[i], -1, &fc.get(12.0 * g_s, i == selTheme), opt, &f, &br);
        }
    }
    txt(g, fc, L"输入模式", 12.5, true, g_pal.text, 224, 244, 200, 20);
    const wchar_t* modeLabels[3] = { L"纯五笔（默认）", L"五笔拼音混合", L"纯拼音" };
    int selMode = (g_settings.inputMode >= 0 && g_settings.inputMode <= 2) ? g_settings.inputMode : 0;
    {
        RectF track = RF2(224, 264, 420, 40);
        fillRound(g, track, (REAL)S(10), g_pal.chipBg);
        for (int i = 0; i < 3; ++i) {
            RectF opt = RF(rcMode[i]);
            if (i == selMode) {
                fillRound(g, opt, (REAL)S(8), g_pal.card);
                strokeRound(g, opt, (REAL)S(8), g_pal.accentBorder, 1.0f);
            } else if (g_hover == R_MODE0 + i) {
                fillRound(g, opt, (REAL)S(8), g_pal.cardSoft);
            }
            StringFormat f;
            f.SetAlignment(StringAlignmentCenter);
            f.SetLineAlignment(StringAlignmentCenter);
            f.SetFormatFlags(StringFormatFlagsNoWrap);
            SolidBrush br(i == selMode ? g_pal.accent : g_pal.textMuted);
            g.DrawString(modeLabels[i], -1, &fc.get(11.2 * g_s, i == selMode), opt, &f, &br);
        }
    }
    txt(g, fc, L"效果预览", 12.5, true, g_pal.text, 224, 316, 200, 20);
    txt(g, fc, L"示例 · 实际效果随字号与配色变化", 10.5, false, g_pal.textFaint, 470, 316, 302, 20,
        StringAlignmentFar);
    {
        RectF area = RF(rcPreview);
        bool dark = (g_settings.theme == 2) || (g_settings.theme == 0 && systemDark());
        fillRound(g, area, (REAL)S(14), dark ? Col(30, 41, 59) : Col(241, 245, 249));
        strokeRound(g, area, (REAL)S(14), dark ? Col(51, 65, 85) : Col(226, 232, 240), 1.0f);
        drawMiniCandidate(g, fc, area, g_settings.fontScale, g_settings.theme, systemDark(), g_s);
    }
    txt(g, fc, L"更改立即生效无需重启；拼音词库缺失或不同源时自动回退纯五笔。", 10.8, false,
        g_pal.textMuted, 224, 530, 548, 18);
}

static void drawDict(Graphics& g, FontCache& fc) {
    // 当前词库卡片
    {
        RectF r = RF2(224, 90, 548, 104);
        fillRound(g, r, (REAL)S(12), g_pal.cardSoft);
        strokeRound(g, r, (REAL)S(12), g_pal.border, 1.0f);
        txt(g, fc, L"当前词库", 11.5, true, g_pal.text, 244, 100, 120, 18);
        txt(g, fc, formatInt(g_dict.count) + L" 条", 23, true, g_pal.text, 244, 118, 210, 34);
        txt(g, fc, g_dict.count ? formatBytes(g_dict.size) : L"—", 11.5, true, g_pal.textSub,
            452, 122, 90, 24, StringAlignmentFar);
        txt(g, fc, g_dict.count ? L"更新于 " + formatTime(g_dict.stamp) : L"尚未安装或词库缺失",
            10.5, false, g_pal.textFaint, 556, 122, 200, 24, StringAlignmentFar);
        txt(g, fc, L"位置", 10.5, false, g_pal.textFaint, 244, 160, 40, 18);
        txt(g, fc, g_dict.path, 10.6, false, g_pal.textSub, 284, 160, 472, 18);
    }

    // 在线更新卡片（一键检查并获取，无需手工配置）
    {
        RectF r = RF2(224, 206, 548, 208);
        fillRound(g, r, (REAL)S(12), g_pal.card);
        strokeRound(g, r, (REAL)S(12), g_pal.border, 1.0f);
        txt(g, fc, L"在线更新", 13.5, true, g_pal.text, 244, 218, 140, 22);
        RectF badge = RF2(616, 220, 136, 22);
        fillRound(g, badge, 11.0f * S(1), g_pal.successSoft);
        txt(g, fc, L"完整词库 · 在线同步", 10.0, true, g_pal.success, 616, 220, 136, 22,
            StringAlignmentCenter);
        txt(g, fc, L"自动获取作者维护的五笔+拼音同源词库（20.7 万条），成对校验后更新；",
            11.4, false, g_pal.textSub, 244, 248, 512, 18);
        txt(g, fc, L"自造词与调频保存在用户词库不受影响；线路不可用时自动切换备用源。",
            11.4, false, g_pal.textSub, 244, 268, 512, 18);
        txt(g, fc, L"词库源", 10.5, false, g_pal.textFaint, 244, 298, 44, 18);
        txt(g, fc, DICT_SOURCE_NAME, 10.6, false, g_pal.textMuted, 292, 298, 464, 18);

        bool can = g_installed && !g_updatingDict;
        drawButton(g, fc, rcOnlineDict, g_updatingDict ? L"正在检查更新…" : L"检查并更新词库",
                   true, can, R_ONLINEDICT, 12.0);
        txt(g, fc, g_updatingDict ? L"正在连接词库源，请稍候…" : L"多线路自动容错 · 无需重装",
            10.5, false, g_pal.textFaint, 452, 342, 304, 40);
    }

    // 本地词库文件
    {
        RectF r = RF2(224, 426, 548, 78);
        fillRound(g, r, (REAL)S(12), g_pal.cardSoft);
        strokeRound(g, r, (REAL)S(12), g_pal.border, 1.0f);
        txt(g, fc, L"本地词库文件", 12.0, true, g_pal.text, 244, 436, 180, 20);
        txt(g, fc, L"导入前自动校验格式并备份旧词库", 10.4, false, g_pal.textFaint, 244, 460, 236, 18);
        drawButton(g, fc, rcPickDict, L"导入本地词库…", false, true, R_PICKDICT, 11.5);
    }
    drawMsg(g, fc);
}

static void drawUpdate(Graphics& g, FontCache& fc) {
    {
        RectF r = RF2(224, 92, 548, 112);
        fillRound(g, r, (REAL)S(12), g_pal.cardSoft);
        strokeRound(g, r, (REAL)S(12), g_pal.border, 1.0f);
        if (g_logo) {
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.DrawImage(g_logo, RF2(244, 112, 56, 56));
        }
        txt(g, fc, std::wstring(WUBI_BRAND) + L" v" + WUBI_VERSION_STR, 16, true, g_pal.text,
            314, 112, 300, 26);
        txt(g, fc, L"当前版本 · 五笔86 原生 TSF 输入法", 11, false, g_pal.textMuted, 314, 138, 340, 18);
        txt(g, fc, g_installed ? L"已安装，可使用新版安装程序覆盖升级（保留用户词库与外观设置）。"
                               : L"尚未安装。可先运行安装程序，或选择新版安装包进行安装。",
            10.8, false, g_pal.textMuted, 314, 160, 440, 18);
    }
    drawButton(g, fc, rcCheckUpd, L"检查更新", true, true, R_CHECKUPD, 12.0);

    if (g_hasNew) {
        RectF r = RF2(224, 276, 548, 108);
        fillRound(g, r, (REAL)S(12), g_pal.accentSoft);
        strokeRound(g, r, (REAL)S(12), g_pal.accentBorder, 1.0f);
        txt(g, fc, L"发现新版本 v" + g_newVer, 13.5, true, g_pal.accentDeep, 244, 288, 300, 22);
        txt(g, fc, g_newUrl.empty() ? L"该版本未提供在线下载地址，请手动获取新版安装程序。"
                                    : (g_downloadingApp
                                           ? L"后台下载中，界面可操作，下完自动关窗安装。"
                                           : L"一键下载并启动安装程序，保留词库与外观设置。"),
            10.8, false, g_pal.textSub, 244, 314, 330, 18);
        if (!g_newUrl.empty())
            drawButton(g, fc, rcDownloadNew,
                       g_downloadingApp ? L"正在下载…" : (L"下载并安装 v" + g_newVer),
                       true, true, R_DOWNLOADNEW, 11.5);
    } else {
        RectF r = RF2(224, 276, 548, 168);
        fillRound(g, r, (REAL)S(12), g_pal.cardSoft);
        strokeRound(g, r, (REAL)S(12), g_pal.border, 1.0f);
        txt(g, fc, L"如何升级", 12.5, true, g_pal.text, 244, 290, 200, 22);
        const wchar_t* tips[3] = {
            L"点「检查更新」查是否有新版本，有新版时可一键下载",
            L"也可直接双击新版安装包覆盖安装，词库与设置保留",
            L"开始安装时本窗口会自动关闭，装完从开始菜单打开"
        };
        for (int i = 0; i < 3; ++i) {
            double y = 326 + i * 38;
            RectF badge = RF2(244, y, 22, 22);
            fillRound(g, badge, 11.0f * S(1), g_pal.accentSoft);
            txt(g, fc, std::to_wstring(i + 1), 11.0, true, g_pal.accent, 244, y, 22, 22,
                StringAlignmentCenter);
            txt(g, fc, tips[i], 11.4, false, g_pal.textSub, 276, y, 480, 24);
        }
    }
    drawMsg(g, fc);
}

// ---------- 版本说明 / 个人说明：结构化阅读版式 ----------
enum { RB_VERSION = 0, RB_SECTION = 1, RB_BULLET = 2, RB_PARA = 3 };
struct RichBlock {
    int kind = RB_PARA;
    std::wstring a, b, c;   // 版本块：a=版本号 b=日期 c=标题；其余：a=文本
    REAL y = 0, h = 0;
};
static std::vector<RichBlock> buildRichBlocks(const std::wstring& body) {
    std::vector<RichBlock> out;
    size_t i = 0;
    while (i <= body.size()) {
        size_t j = body.find(L'\n', i);
        if (j == std::wstring::npos) j = body.size();
        std::wstring line = body.substr(i, j - i);
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        line = trimW(line);
        if (!line.empty()) {
            RichBlock b;
            if (line.rfind(L"# ", 0) == 0) {
                std::wstring rest = line.substr(2);
                size_t p1 = rest.find(L'|');
                size_t p2 = (p1 == std::wstring::npos) ? std::wstring::npos : rest.find(L'|', p1 + 1);
                b.kind = RB_VERSION;
                if (p1 != std::wstring::npos && p2 != std::wstring::npos) {
                    b.a = trimW(rest.substr(0, p1));
                    b.b = trimW(rest.substr(p1 + 1, p2 - p1 - 1));
                    b.c = trimW(rest.substr(p2 + 1));
                } else {
                    b.c = rest;
                }
            } else if (line.rfind(L"## ", 0) == 0) {
                b.kind = RB_SECTION;
                b.a = trimW(line.substr(3));
            } else if (line.rfind(L"- ", 0) == 0) {
                b.kind = RB_BULLET;
                b.a = trimW(line.substr(2));
            } else {
                b.kind = RB_PARA;
                b.a = line;
            }
            out.push_back(b);
        }
        if (j == body.size()) break;
        i = j + 1;
    }
    return out;
}
static REAL measureWrapped(Graphics& g, Font& f, const std::wstring& s, REAL w) {
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentNear);
    fmt.SetLineAlignment(StringAlignmentNear);
    fmt.SetTrimming(StringTrimmingNone);
    RectF lay(0, 0, w, 8000.0f), out;
    g.MeasureString(s.c_str(), (INT)s.size(), &f, lay, &fmt, &out);
    return out.Height;
}
static REAL measureTextW(Graphics& g, Font& f, const std::wstring& s) {
    RectF lay(0, 0, 2000.0f, 200.0f), out;
    StringFormat fmt;
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    g.MeasureString(s.c_str(), (INT)s.size(), &f, lay, &fmt, &out);
    return out.Width;
}
static void drawWrapped(Graphics& g, Font& f, const std::wstring& s, const Color& c, REAL x, REAL y, REAL w, REAL h) {
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentNear);
    fmt.SetLineAlignment(StringAlignmentNear);
    fmt.SetTrimming(StringTrimmingNone);
    SolidBrush br(c);
    g.DrawString(s.c_str(), (INT)s.size(), &f, RectF(x, y, w, h + 4.0f), &fmt, &br);
}

static void drawTextPage(Graphics& g, FontCache& fc, int page) {
    const std::wstring body = (page == PAGE_NOTES) ? WUBI_VERSION_TEXT : WUBI_ABOUT_TEXT;
    RectF view = RF(rcTextView);
    const REAL q = (REAL)g_s;
    const REAL contentX = view.X + 2.0f * q;
    const REAL contentW = view.Width - 6.0f * q;

    Font& fVer   = fc.get(19.0 * q, true);
    Font& fTitle = fc.get(13.5 * q, true);
    Font& fDate  = fc.get(10.6 * q, false);
    Font& fSec   = fc.get(13.8 * q, true);
    Font& fBody  = fc.get(12.4 * q, false);
    Font& fChip  = fc.get(9.6 * q, true);
    Font& fAuthor = fc.get(16.6 * q, true);
    Font& fMail   = fc.get(11.4 * q, false);

    std::vector<RichBlock> blocks = buildRichBlocks(body);
    const REAL gapSection = 9.0f * q;
    const REAL gapBullet  = 8.0f * q;
    const REAL gapPara    = 13.0f * q;

    // 个人说明页顶部有作者卡片（头像 + 姓名 + 联系方式），跟正文一起滚动
    const bool withAuthorCard = (page == PAGE_ABOUT);
    const REAL cardH = 84.0f * q;

    // 排版：先测量每块高度与纵向位置
    REAL y = withAuthorCard ? (2.0f * q + cardH + 16.0f * q) : (2.0f * q);
    for (size_t i = 0; i < blocks.size(); ++i) {
        RichBlock& b = blocks[i];
        if (b.kind == RB_VERSION) {
            if (i > 0) y += 10.0f * q;
            b.y = y;
            b.h = 76.0f * q;
            y += b.h + 12.0f * q;
        } else if (b.kind == RB_SECTION) {
            if (i > 0 && blocks[i - 1].kind == RB_PARA) y += 12.0f * q;
            b.y = y;
            b.h = 26.0f * q;
            y += b.h + gapSection;
        } else if (b.kind == RB_BULLET) {
            REAL indent = 18.0f * q;
            REAL h = measureWrapped(g, fBody, b.a, contentW - indent);
            b.y = y;
            b.h = h;
            y += h + gapBullet;
        } else {
            REAL h = measureWrapped(g, fBody, b.a, contentW);
            b.y = y;
            b.h = h;
            y += h + gapPara;
        }
    }
    if (!blocks.empty()) y -= 4.0f * q;
    g_maxScroll = (int)std::max(0.0f, y - view.Height + 8.0f * q);
    int idx = page - PAGE_NOTES;
    if (g_scroll[idx] > g_maxScroll) g_scroll[idx] = g_maxScroll;
    if (g_scroll[idx] < 0) g_scroll[idx] = 0;
    const REAL scroll = (REAL)g_scroll[idx];

    // 设备坐标绘制助手（直接在裁剪视图内按缩放后的像素排版）
    auto dt = [&](const std::wstring& s, Font& f, const Color& c, REAL x, REAL yy, REAL w, REAL h,
                  StringAlignment ha = StringAlignmentNear,
                  StringAlignment va = StringAlignmentCenter, bool ellipsis = false) {
        StringFormat fmt;
        fmt.SetAlignment(ha);
        fmt.SetLineAlignment(va);
        fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        if (ellipsis) fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        SolidBrush br(c);
        g.DrawString(s.c_str(), (INT)s.size(), &f, RectF(x, yy, w, h), &fmt, &br);
    };

    g.SetClip(view, CombineModeReplace);
    if (withAuthorCard) {
        const REAL cy = view.Y + 2.0f * q - scroll;
        if (cy + cardH > view.Y - 2.0f && cy < view.GetBottom() + 2.0f) {
            RectF card(contentX, cy, contentW, cardH);
            fillRound(g, card, 12.0f * q, g_pal.cardSoft);
            strokeRound(g, card, 12.0f * q, g_pal.border, 1.0f);
            const REAL av = 56.0f * q;
            RectF avRect(contentX + 16.0f * q, cy + (cardH - av) / 2.0f, av, av);
            if (g_avatar) {
                GraphicsPath cp;
                cp.AddEllipse(avRect);
                g.SetClip(&cp, CombineModeIntersect);
                // 原图是 480×480「头到胸口」，人脸落在上半；取 y 0~400 的方形窗口
                // 正好把人脸放到圆心，缩到 56px 圆里不变形
                g.DrawImage(g_avatar, avRect, 40.0f, 0.0f, 400.0f, 400.0f, UnitPixel);
                g.SetClip(view, CombineModeReplace);
            } else {
                fillRound(g, avRect, av * 0.5f, g_pal.accentSoft);
                dt(L"王", fAuthor, g_pal.accentDeep, avRect.X, avRect.Y, avRect.Width, avRect.Height,
                   StringAlignmentCenter, StringAlignmentCenter);
            }
            const REAL tx = avRect.GetRight() + 16.0f * q;
            const REAL tw = card.GetRight() - tx - 16.0f * q;
            dt(L"Wang.", fAuthor, g_pal.text, tx, cy + 20.0f * q, tw, 26.0f * q,
               StringAlignmentNear, StringAlignmentCenter);
            dt(L"whatisnull@icloud.com", fMail, g_pal.textMuted, tx, cy + 47.0f * q, tw, 22.0f * q,
               StringAlignmentNear, StringAlignmentCenter);
        }
    }
    bool firstVersion = true;
    for (size_t i = 0; i < blocks.size(); ++i) {
        const RichBlock& b = blocks[i];
        REAL dy = view.Y + b.y - scroll;
        if (dy > view.GetBottom() + 4.0f || dy + b.h < view.Y - 4.0f) {
            if (b.kind == RB_VERSION) firstVersion = false;
            continue;
        }
        if (b.kind == RB_VERSION) {
            // 卡片的「当前版本」要按真实版本号匹配：原来无条件标在第一条上，
            // 结果 v1.5.2 被标成「当前版本」，跟标题栏的 v1.7.4 自相矛盾
            bool latest = (b.a == std::wstring(WUBI_VERSION_STR));
            firstVersion = false;
            RectF card(contentX, dy, contentW, b.h);
            fillRound(g, card, 12.0f * q, latest ? g_pal.accentSoft : g_pal.cardSoft);
            strokeRound(g, card, 12.0f * q, latest ? g_pal.accentBorder : g_pal.border, 1.0f);
            std::wstring ver = b.a.empty() ? L"版本" : L"v" + b.a;
            dt(ver, fVer, latest ? g_pal.accentDeep : g_pal.text,
               contentX + 16.0f * q, dy + 8.0f * q, 170.0f * q, 30.0f * q, StringAlignmentNear, StringAlignmentNear);
            if (latest) {
                REAL vw = measureTextW(g, fVer, ver);
                RectF chip(contentX + 16.0f * q + vw + 10.0f * q, dy + 15.0f * q, 60.0f * q, 19.0f * q);
                fillRound(g, chip, 9.5f * q, g_pal.accentBorder);
                dt(L"当前版本", fChip, g_pal.accentDeep, chip.X, chip.Y, chip.Width, chip.Height,
                   StringAlignmentCenter, StringAlignmentCenter);
            }
            dt(b.b, fDate, g_pal.textFaint, contentX + contentW - 180.0f * q, dy + 14.0f * q,
               164.0f * q, 20.0f * q, StringAlignmentFar, StringAlignmentCenter);
            dt(b.c, fTitle, g_pal.text, contentX + 16.0f * q, dy + 42.0f * q,
               contentW - 32.0f * q, 28.0f * q, StringAlignmentNear, StringAlignmentCenter, true);
        } else if (b.kind == RB_SECTION) {
            fillRound(g, RectF(contentX + 1.0f * q, dy + 6.0f * q, 4.0f * q, 15.0f * q), 2.0f * q,
                      g_pal.accent);
            dt(b.a, fSec, g_pal.text, contentX + 14.0f * q, dy, contentW - 14.0f * q, b.h,
               StringAlignmentNear, StringAlignmentCenter, true);
        } else if (b.kind == RB_BULLET) {
            SolidBrush dot(g_pal.accent);
            REAL d = 5.0f * q;
            g.FillEllipse(&dot, contentX + 6.0f * q - d / 2, dy + 10.5f * q - d / 2, d, d);
            drawWrapped(g, fBody, b.a, g_pal.textSub, contentX + 18.0f * q, dy, contentW - 18.0f * q, b.h);
        } else {
            drawWrapped(g, fBody, b.a, g_pal.textSub, contentX, dy, contentW, b.h);
        }
    }
    g.ResetClip();

    // 滚动条
    if (g_maxScroll > 0) {
        REAL trackX = view.GetRight() + 8.0f * q, trackY = view.Y + 2.0f * q;
        REAL trackH = view.Height - 4.0f * q, trackW = 5.0f * q;
        fillRound(g, RectF(trackX, trackY, trackW, trackH), trackW / 2, g_pal.scrollTrack);
        REAL thumbH = std::max(44.0f * q, trackH * view.Height / (view.Height + (REAL)g_maxScroll));
        REAL thumbY = trackY + (trackH - thumbH) * (scroll / (REAL)g_maxScroll);
        fillRound(g, RectF(trackX, thumbY, trackW, thumbH), trackW / 2, g_pal.scrollThumb);
    }
}

// ---------- 不透明窗口：子像素 ClearType 渲染 ----------
// 分层窗口（WS_EX_LAYERED + UpdateLayeredWindow）只能做灰度抗锯齿，小号中文会发虚；
// 改为普通不透明窗口 + GDI+ ClearType。
// 圆角交给 DWM（Win11）：SetWindowRgn 的区域裁剪是硬边缘、没有抗锯齿，四个角一定是锯齿；
// 另外系统还会给窗口画一圈 1px 灰边，看起来像「贴了个灰框」。这两件事都必须用 DWM 属性解决。
typedef HRESULT (WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
// 只下 DWM 外观属性（圆角 + 边框色），不动窗口区域。可反复调用。
// 与 applyOpaqueFrame 拆开的原因：激活状态每变一次都要重下一遍，
// 但 SetWindowRgn 每次都调会有闪烁风险，只应在建窗时做一次。
static void applyDwmLook(HWND hwnd) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    auto setAttr = (PFN_DwmSetWindowAttribute)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (setAttr) {
        // DWMWA_WINDOW_CORNER_PREFERENCE(33) = DWMWCP_ROUND(2)：系统圆角，自带抗锯齿
        DWORD pref = 2;
        setAttr(hwnd, 33, &pref, sizeof(pref));
        // DWMWA_BORDER_COLOR(34) = DWMWA_COLOR_NONE(0xFFFFFFFE)：去掉系统那圈 1px 灰边。
        // 这条在窗口尚未上屏时下会失效（DWM 还没建 frame），所以激活时要反复补。
        COLORREF none = (COLORREF)0xFFFFFFFE;
        setAttr(hwnd, 34, &none, sizeof(none));
    }
    FreeLibrary(dwm);
}
static void applyOpaqueFrame(HWND hwnd, int w, int h, int radius) {
    bool rounded = false;
    {
        HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        if (dwm) {
            auto setAttr = (PFN_DwmSetWindowAttribute)GetProcAddress(dwm, "DwmSetWindowAttribute");
            if (setAttr) {
                DWORD pref = 2;
                if (SUCCEEDED(setAttr(hwnd, 33, &pref, sizeof(pref)))) rounded = true;
                COLORREF none = (COLORREF)0xFFFFFFFE;
                setAttr(hwnd, 34, &none, sizeof(none));
            }
            FreeLibrary(dwm);
        }
    }
    if (rounded) {
        // DWM 接管圆角后清掉区域，避免两层裁剪叠加导致边缘更毛
        SetWindowRgn(hwnd, nullptr, TRUE);
    } else {
        // 兜底：系统不支持圆角偏好时才退回区域裁剪（有锯齿，但至少是圆角不是直角）
        HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, radius * 2, radius * 2);
        if (rgn) SetWindowRgn(hwnd, rgn, TRUE);
    }
}

// ---------- 渲染 ----------
// 把一帧 Bitmap 存成 PNG（仅调试探针用）
static void dumpFrame(Bitmap& bmp, const wchar_t* path) {
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return;
    std::vector<BYTE> buf(size);
    ImageCodecInfo* info = (ImageCodecInfo*)buf.data();
    if (GetImageEncoders(num, size, info) != Ok) return;
    for (UINT i = 0; i < num; ++i) {
        if (wcscmp(info[i].MimeType, L"image/png") == 0) {
            bmp.Save(path, &info[i].Clsid, nullptr);
            return;
        }
    }
}
static void render() {
    if (!g_hwnd) return;
    computeGeom();
    g_maxScroll = 0;
    // 设置程序自己的界面也跟随「候选窗配色」里选的主题：
    // 0=跟随系统 1=浅色 2=深色。默认值就是 0，所以开箱即是跟随系统。
    const bool darkNow = (g_settings.theme == 2) || (g_settings.theme == 0 && systemDark());
    buildUiPalette(darkNow);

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
        g.Clear(g_pal.bg);
        g.TranslateTransform((REAL)S(MARGIN), (REAL)S(MARGIN));

        double s = g_s;
        const int margin = S(MARGIN);
        for (int k = margin; k >= 1; --k) {
            REAL grow = (REAL)k;
            GraphicsPath sp;
            makeRoundRect(sp, RectF(-grow, -grow + 3.0f * (REAL)s, g_cardW + grow * 2, g_cardH + grow * 2),
                          (REAL)S(18) + grow * 0.6f);
            int alpha = (int)(14.0 * (1.0 - (double)(k - 1) / std::max(1, margin)));
            SolidBrush sb(Color((BYTE)std::max(1, alpha), g_pal.shadow.GetR(),
                                g_pal.shadow.GetG(), g_pal.shadow.GetB()));
            g.FillPath(&sb, &sp);
        }
        fillRound(g, RectF(0, 0, (REAL)g_cardW, (REAL)g_cardH), (REAL)S(18), g_pal.card);
        // 这里不再画 1px 描边：圆角和窗口边缘已经交给 DWM（DWMWCP_ROUND +
        // DWMWA_BORDER_COLOR=NONE），自己再描一条 #E2E8F0 会和系统边框叠成
        // 「外圈一条灰线」，就是用户反复反馈的那个灰边框。

        FontFamily fam1(L"Microsoft YaHei UI");
        FontFamily fam2(L"Microsoft YaHei");
        FontCache fc;
        fc.fam = fam1.IsAvailable() ? &fam1 : &fam2;

        drawSidebar(g, fc);

        switch (g_page) {
        case PAGE_OVERVIEW:
            drawHeader(g, fc, L"概览", L"王的五笔 · 五笔86 原生 TSF 输入法");
            drawOverview(g, fc);
            break;
        case PAGE_LOOK:
            drawHeader(g, fc, L"外观设置", L"候选窗字号、配色与输入模式，实时预览并立即生效");
            drawLook(g, fc);
            drawButton(g, fc, rcReset, L"恢复默认", false, true, R_RESET, 11.2);
            break;
        case PAGE_DICT:
            drawHeader(g, fc, L"词库更新", L"本地导入或在线拉取，无需重装、无需重启");
            drawDict(g, fc);
            break;
        case PAGE_UPDATE:
            drawHeader(g, fc, L"软件更新", L"检查新版本，或使用新版安装程序覆盖升级");
            drawUpdate(g, fc);
            break;
        case PAGE_NOTES:
            drawHeader(g, fc, L"版本说明", L"王的五笔更新记录");
            drawTextPage(g, fc, PAGE_NOTES);
            break;
        case PAGE_ABOUT:
            drawHeader(g, fc, L"个人说明", L"关于王的五笔");
            drawTextPage(g, fc, PAGE_ABOUT);
            break;
        default: break;
        }

        // 渲染探针：设了 WUBI_RENDER_DUMP=<png 路径> 就把这一帧原样存盘。
        // 用途：DWM 合成下屏幕 BitBlt / PrintWindow 都取不到窗口真实内容，
        //      只有让程序把自己画的那张位图交出来，才能客观核对配色与描边。
        // 平时不设这个变量，等于没有这段逻辑，不影响正常使用。
        {
            const wchar_t* dumpPath = _wgetenv(L"WUBI_RENDER_DUMP");
            if (dumpPath && *dumpPath) {
                std::wstring out(dumpPath);
                // 路径里写 {p} 会被替换成当前页号，方便一次把各页各存一张
                size_t at = out.find(L"{p}");
                if (at != std::wstring::npos) out.replace(at, 3, std::to_wstring(g_page));
                dumpFrame(bmp, out.c_str());
            }
        }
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

// ---------- 行为 ----------
static void saveSettings(const std::wstring& okMsg) {
    if (saveUiSettings(userSettingsPath(), g_settings)) {
        g_msgKind = 1;
        g_msg = okMsg;
    } else {
        g_msgKind = 2;
        g_msg = L"保存设置失败，请检查当前用户数据目录的写入权限";
    }
}
static std::wstring pickFile(const wchar_t* title, const wchar_t* filter) {
    wchar_t buf[4096] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 4096;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return L"";
    return buf;
}
static void refreshAfterChange() {
    computeGeom();
    refreshState();
    render();
}

static void act(int id) {
    if (id >= R_NAV0 && id < R_NAV0 + 6) {
        g_page = id - R_NAV0;
        g_msg.clear();
        InvalidateRect(g_hwnd, nullptr, FALSE);
        render();
        return;
    }
    switch (id) {
    case R_CLOSE:
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
        break;
    case R_ENABLE: {
        if (!g_installed) {
            setMsg(2, L"尚未安装，请先点「安装输入法」");
            render();
            break;
        }
        if (g_inList) {
            setMsg(0, L"「王的五笔」已在系统输入法列表中：按 Win+Space 即可切换");
            render();
            break;
        }
        bool ok = addToUserLanguageList();
        refreshState();
        if (ok)
            setMsg(1, L"已加入系统输入法列表：按 Win+Space 或点任务栏输入指示器切换到「王的五笔」");
        else
            setMsg(2, L"添加失败：请尝试「重新安装」，或打开系统输入法设置手动添加");
        render();
        break;
    }
    case R_SYS:
        ShellExecuteW(g_hwnd, L"open", L"ms-settings:regionlanguage", nullptr, nullptr, SW_SHOWNORMAL);
        setMsg(0, L"已打开系统输入法设置；若列表中没有「王的五笔」，请回来点「重新安装」完成系统注册");
        render();
        break;
    case R_REPAIR: {
        std::wstring exe = installerExePath();
        if (exe.empty()) {
            setMsg(2, L"未找到安装程序，请重新运行「王的五笔安装程序.exe」");
            render();
        } else {
            ShellExecuteW(g_hwnd, L"open", exe.c_str(), nullptr,
                          exe.substr(0, exe.find_last_of(L"\\/")).c_str(), SW_SHOWNORMAL);
            setMsg(0, L"已打开安装程序向导，完成或取消后返回本窗口即可刷新状态");
            render();
        }
        break;
    }
    case R_OPENDATA: {
        std::wstring dir = wubiUserDir();
        CreateDirectoryW(dir.c_str(), nullptr);
        ShellExecuteW(g_hwnd, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }
    case R_UNINSTALL: {
        if (!g_installed) break;
        if (MessageBoxW(g_hwnd, L"确定卸载王的五笔？\n\n用户词库与外观设置会保留。",
                        L"王的五笔", MB_YESNO | MB_ICONQUESTION) != IDYES) break;
        std::wstring exe = installerExePath();
        if (exe.empty()) {
            setMsg(2, L"未找到安装目录中的卸载程序");
            render();
            break;
        }
        SHELLEXECUTEINFOW sei = {};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        sei.lpVerb = L"open";
        sei.lpFile = exe.c_str();
        sei.lpParameters = L"--uninstall";
        sei.nShow = SW_HIDE;
        if (ShellExecuteExW(&sei)) {
            if (sei.hProcess) {
                WaitForSingleObject(sei.hProcess, 8000);
                CloseHandle(sei.hProcess);
            }
            refreshState();
            setMsg(1, L"已卸载。用户词库与设置已保留；本程序将在关闭后清理。");
        } else {
            setMsg(2, L"启动卸载失败，请从「设置 → 应用」卸载");
        }
        render();
        break;
    }
    // ----- 外观设置 -----
    case R_SCALE0: case R_SCALE0 + 1: case R_SCALE0 + 2: {
        int i = id - R_SCALE0;
        static const double vals[3] = { 1.0, 1.15, 1.30 };
        g_settings.fontScale = vals[i];
        saveSettings(L"候选字号已更新");
        render();
        break;
    }
    case R_THEME0: case R_THEME0 + 1: case R_THEME0 + 2:
        g_settings.theme = id - R_THEME0;
        saveSettings(std::wstring(L"候选窗配色已切换为「") +
                     (g_settings.theme == 0 ? L"跟随系统" : (g_settings.theme == 1 ? L"浅色" : L"深色")) + L"」");
        render();
        break;
    case R_MODE0: case R_MODE1: case R_MODE2:
        g_settings.inputMode = id - R_MODE0;
        saveSettings(std::wstring(L"输入模式已切换为「") +
                     (g_settings.inputMode == 0 ? L"纯五笔" :
                      (g_settings.inputMode == 1 ? L"五笔拼音混合" : L"纯拼音")) +
                     L"」；下一次按键生效，拼音词库不可用时自动回退纯五笔");
        render();
        break;
    case R_RESET:
        g_settings = UiSettings{};
        saveSettings(L"已恢复默认：纯五笔 · 候选 100% · 跟随系统");
        render();
        break;
    // ----- 词库更新 -----
    case R_PICKDICT: {
        std::wstring f = pickFile(L"选择五笔86词库文件（支持 txt 与 Rime 码表 yaml）",
                                  L"五笔词库 (*.txt;*.yaml;*.yml)\0*.txt;*.yaml;*.yml\0所有文件 (*.*)\0*.*\0\0");
        if (f.empty()) break;
        std::wstring err;
        if (deployDictFile(f, err)) {
            setMsg(1, L"词库已更新为 " + formatInt(g_dict.count) + L" 条，旧词库已自动备份；本地导入暂无对应拼音编码，混合/纯拼音会自动回退纯五笔");
        } else {
            setMsg(2, L"更新失败：" + err);
        }
        render();
        break;
    }
    case R_ONLINEDICT: {
        startDictUpdate();
        break;
    }
    // ----- 软件更新 -----
    case R_CHECKUPD: {
        if (g_updateCfg.appUrl.empty()) {
            g_hasNew = false;
            setMsg(0, L"当前版本 v" + std::wstring(WUBI_VERSION_STR) + L"；在线检查已在 settings.ini 里关闭（appUrl=off），请使用新版安装程序覆盖安装。");
            render();
            break;
        }
        setMsg(0, L"正在检查更新…");
        render();
        std::string data;
        std::wstring err;
        if (!httpGet(g_updateCfg.appUrl, data, err)) {
            g_hasNew = false;
            setMsg(2, L"检查更新失败：" + err);
            render();
            break;
        }
        std::vector<std::wstring> lines = splitLines(data);
        std::wstring ver = lines.size() > 0 ? lines[0] : L"";
        while (!ver.empty() && (ver[0] == L'v' || ver[0] == L'V')) ver.erase(0, 1);
        std::wstring url = lines.size() > 1 ? lines[1] : L"";
        if (ver.empty()) {
            g_hasNew = false;
            setMsg(2, L"更新信息格式无法识别（第 1 行应为版本号）");
            render();
            break;
        }
        if (newerVersion(ver, WUBI_VERSION_STR)) {
            g_hasNew = true;
            g_newVer = ver;
            g_newUrl = url;
            setMsg(1, url.empty() ? L"发现新版本 v" + ver + L"，但未提供下载地址"
                                  : L"发现新版本 v" + ver + L"，可点击下载并安装");
        } else {
            g_hasNew = false;
            setMsg(1, L"当前已是最新版本（v" + std::wstring(WUBI_VERSION_STR) + L"）");
        }
        render();
        break;
    }
    case R_DOWNLOADNEW: {
        if (g_newUrl.empty()) break;
        startAppDownload();
        break;
    }
    default: break;
    }
}

// ---------- 窗口过程 ----------
static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_GETMINMAXINFO: {
        // 窗口尺寸本来就固定（CW×CH 按 DPI 换算），但窗口带 WS_THICKFRAME（为了拿
        // DWM 圆角），系统就把右上角当成「最大化按钮」热区，鼠标划过去会弹出
        // Snap Layouts 浮层，把关闭按钮盖住 —— 用户看到的那个白方块。
        // 把最小/最大尺寸都锁成当前尺寸，窗口既拖不大也最大不了，浮层不再出现。
        MINMAXINFO* mmi = (MINMAXINFO*)lp;
        if (mmi) {
            mmi->ptMinTrackSize.x = g_winW;
            mmi->ptMinTrackSize.y = g_winH;
            mmi->ptMaxTrackSize.x = g_winW;
            mmi->ptMaxTrackSize.y = g_winH;
            mmi->ptMaxSize.x = g_winW;
            mmi->ptMaxSize.y = g_winH;
        }
        return 0;
    }
    case WM_NCCALCSIZE:
        // 客户区覆盖整个窗口，非客户区一律不要。wp==0（窗口位置/尺寸变化）也必须吃掉，
        // 交给 DefWindowProc 会把系统那圈边框重新算回来。
        return 0;
    case WM_NCACTIVATE:
        // 关键：不能落到 DefWindowProc。
        // 窗口是 WS_POPUP|WS_THICKFRAME 自绘、NCCALCSIZE 返回 0；系统在激活状态改变时
        // 会重画一次非客户区，把那圈 1px 灰边画回来 —— 用户「从任务栏点回来就冒灰框」
        // 就是这个时机。先重下一遍 DWM 属性，再返回 TRUE 告诉系统「NC 区没变，别画」。
        if (g_hwnd) applyDwmLook(g_hwnd);
        return TRUE;
    case WM_SETTINGCHANGE:
        // 系统深浅色切换走的是 ImmersiveColorSet 这个区域通知。
        // 限定区域名再重绘，避免插 U 盘、改环境变量之类的 SETTINGCHANGE 也触发一次全量绘制。
        if (g_settings.theme == 0 && lp &&
            wcscmp((const wchar_t*)lp, L"ImmersiveColorSet") == 0) render();
        break;
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        if (g_settings.theme == 0) render();
        break;
    case WM_NCHITTEST:
        return HTCLIENT;
    case WM_APP_ASYNC_DONE: {
        AsyncResult* r = (AsyncResult*)lp;
        if (r) {
            if (r->kind == ASYNC_DICT) {
                g_updatingDict = false;
                if (r->level == 1) refreshDictInfo();
            } else if (r->kind == ASYNC_APP) {
                g_downloadingApp = false;
                if (r->level == 1 && !r->path.empty()) {
                    std::wstring path = r->path;
                    delete r;
                    // 安装程序要覆盖 %LOCALAPPDATA%\WubiIME 下的可执行文件，
                    // 设置中心自己正开着就会占用这些文件，覆盖会失败；
                    // 所以先把安装程序拉起来，再把自己这扇窗关掉。
                    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    return 0;
                }
            }
            setMsg(r->level, r->text);
            delete r;
        }
        render();
        return 0;
    }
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
            // 拖动标题栏：按光标位移移动窗口（原来只置了 g_dragging 标志，没真正移动）
            POINT cp;
            GetCursorPos(&cp);
            int nx = g_dragWin.x + (cp.x - g_dragCursor.x);
            int ny = g_dragWin.y + (cp.y - g_dragCursor.y);
            g_posX = nx;
            g_posY = ny;
            SetWindowPos(hwnd, nullptr, nx, ny, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        int cx = x - S(MARGIN), cy = y - S(MARGIN);
        int id = hitTest(cx, cy);
        bool overTitle = (cy >= 0 && cy < S(64) && cx < S(CW) - S(56));
        // 标题栏区域：侧栏顶部 64 也可拖动
        if (!g_dragging && id != g_hover) {
            g_hover = id;
            render();
        } else if (!g_dragging && id == R_NONE && g_hover != R_NONE) {
            g_hover = R_NONE;
            render();
        }
        if (!g_tracking) {
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            g_tracking = true;
        }
        if (!g_dragging) {
            if (id == R_NONE && overTitle && cy >= 0 && cy < S(56)) {
                SetCursor(LoadCursor(nullptr, IDC_SIZEALL));
            } else if (id != R_NONE && regionEnabled(id)) {
                SetCursor(LoadCursor(nullptr, IDC_HAND));
            } else {
                SetCursor(LoadCursor(nullptr, IDC_ARROW));
            }
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_tracking = false;
        if (g_hover != R_NONE) { g_hover = R_NONE; render(); }
        return 0;
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        int cx = x - S(MARGIN), cy = y - S(MARGIN);
        int id = hitTest(cx, cy);
        if (id != R_NONE) {
            g_pressed = id;
            SetCapture(hwnd);
            render();
            return 0;
        }
        // 空白标题区拖动
        if (cy >= 0 && cy < S(56) && cx >= 0 && cx < S(CW)) {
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
        if (pressed != R_NONE && id == pressed && regionEnabled(pressed)) {
            ReleaseCapture();
            act(pressed);
        } else {
            ReleaseCapture();
            render();
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (g_page == PAGE_NOTES || g_page == PAGE_ABOUT) {
            int idx = g_page - PAGE_NOTES;
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            int step = (delta > 0 ? -1 : 1) * S(58);
            int old = g_scroll[idx];
            int maxS = g_maxScroll > 0 ? g_maxScroll : 0;
            g_scroll[idx] = std::max(0, std::min(maxS, g_scroll[idx] + step));
            if (g_scroll[idx] != old) render();
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { PostMessageW(hwnd, WM_CLOSE, 0, 0); return 0; }
        if (g_page == PAGE_NOTES || g_page == PAGE_ABOUT) {
            int idx = g_page - PAGE_NOTES;
            int old = g_scroll[idx];
            if (wp == VK_PRIOR) g_scroll[idx] -= S(360);
            else if (wp == VK_NEXT) g_scroll[idx] += S(360);
            else if (wp == VK_UP) g_scroll[idx] -= S(64);
            else if (wp == VK_DOWN) g_scroll[idx] += S(64);
            else if (wp == VK_HOME) g_scroll[idx] = 0;
            else if (wp == VK_END) g_scroll[idx] = g_maxScroll;
            g_scroll[idx] = std::max(0, std::min(g_maxScroll, g_scroll[idx]));
            if (g_scroll[idx] != old) render();
        }
        break;
    case WM_SYSCOMMAND:
        // 窗口补了 WS_SYSMENU 之后，Alt 会发 SC_KEYMENU 想弹系统菜单；
        // 这是自绘无边框窗口，没有系统菜单，直接吃掉，避免弹出一个多余的方框。
        if ((wp & 0xFFF0) == SC_KEYMENU) return 0;
        break;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_ACTIVE && g_hwnd) {
            // 每次重新激活都重下一遍 DWM 外观属性。
            // 起因：applyOpaqueFrame 原来只在 CreateWindowExW 之后、ShowWindow 之前调一次，
            // 那时窗口还没真正上屏，DWM 尚未给它建 frame，DWMWA_BORDER_COLOR=NONE 会被丢掉；
            // 之后从任务栏点回来，系统就按默认灰色给窗口画了一圈边框。
            applyDwmLook(g_hwnd);
            // 从安装程序/对话框返回后刷新状态
            UiSettings before = g_settings;
            bool wasInstalled = g_installed;
            refreshState();
            if (wasInstalled != g_installed || before.theme != g_settings.theme ||
                std::abs(before.fontScale - g_settings.fontScale) > 1e-6) {
                render();
            }
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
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

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    g_hInst = hInst;

    // 单实例：设置程序只允许一个窗口。第二次启动（双击图标、重复从输入法菜单点设置）
    // 不再开新进程，只把已有窗口提到前台。互斥体放在 GDI+ 初始化之前，
    // 被挡掉的这次启动不做任何初始化，开销接近零。
    HANDLE hOnce = CreateMutexW(nullptr, FALSE, L"Local\\MoMaWubiCenter_singleton");
    if (hOnce && GetLastError() == ERROR_ALREADY_EXISTS) {
        // 第一个进程可能刚建互斥体、窗口还没 CreateWindowExW，短暂重试拿到句柄
        for (int i = 0; i < 15; ++i) {
            HWND prev = FindWindowW(L"MoMaWubiCenterWindow", nullptr);
            if (prev) {
                if (IsIconic(prev)) ShowWindow(prev, SW_RESTORE);
                if (!SetForegroundWindow(prev)) {
                    // 抢不到前台（系统前台锁），至少让任务栏按钮闪一下，明确提示用户
                    FLASHWINFO fi = { sizeof(FLASHWINFO), prev, FLASHW_ALL | FLASHW_TIMERNOFG, 0, 0 };
                    FlashWindowEx(&fi);
                }
                break;
            }
            Sleep(80);
        }
        CloseHandle(hOnce);
        return 0;
    }

    GdiplusStartupInput gi;
    ULONG_PTR gdipToken = 0;
    if (GdiplusStartup(&gdipToken, &gi, nullptr) != Ok) return 1;
    g_logo = loadPngRes(hInst, IDR_LOGO_PNG);
    g_avatar = loadPngRes(hInst, IDR_AVATAR_JPG);

    refreshState();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInst;
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"MoMaWubiCenterWindow";
    RegisterClassExW(&wc);

    computeGeom();
    RECT work = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    HMONITOR mon = MonitorFromPoint(POINT{ work.right / 2, work.bottom / 2 }, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (mon && GetMonitorInfoW(mon, &mi)) work = mi.rcWork;
    g_posX = work.left + (work.right - work.left - g_cardW) / 2 - S(MARGIN);
    g_posY = work.top + (work.bottom - work.top - g_cardH) / 2 - S(MARGIN);
    if (g_posX < work.left) g_posX = work.left;
    if (g_posY < work.top) g_posY = work.top;

    // WS_MINIMIZEBOX 不是给标题栏用的（标题栏被 NCCALCSIZE 吃掉了），而是给任务栏用的：
    // 没有这个样式位，任务栏按钮点一下只会激活窗口，不会在「显示 / 最小化」之间切换，
    // 用户看到的就是「别的软件点得动，点我们没反应」。
    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, APP_TITLE,
                             WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_SYSMENU,
                             g_posX, g_posY, g_winW, g_winH,
                             nullptr, nullptr, hInst, nullptr);
    if (!g_hwnd) {
        if (g_logo) delete g_logo;
        if (g_avatar) delete g_avatar;
        GdiplusShutdown(gdipToken);
        if (hOnce) CloseHandle(hOnce);
        return 1;
    }
    applyOpaqueFrame(g_hwnd, g_winW, g_winH, S(18));
    render();
    ShowWindow(g_hwnd, nShow == SW_SHOWMINIMIZED ? SW_SHOWMINIMIZED : SW_SHOWNORMAL);
    // 窗口此时才真正上屏，DWM 会给它建 frame —— 之前那次属性设置可能已被丢弃，补一次。
    applyDwmLook(g_hwnd);
    SetForegroundWindow(g_hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (g_logo) delete g_logo;
    if (g_avatar) delete g_avatar;
    GdiplusShutdown(gdipToken);
    if (hOnce) CloseHandle(hOnce);
    return 0;
}
