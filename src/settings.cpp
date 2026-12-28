#include "settings.h"
#include <shlobj.h>
#include <cstdlib>

static void ensureDirTree(const std::wstring& dir) {
    if (dir.empty()) return;
    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return;
    size_t pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos && pos > 0) ensureDirTree(dir.substr(0, pos));
    CreateDirectoryW(dir.c_str(), nullptr);
}

std::wstring wubiUserDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"WUBI_HOME", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return std::wstring(buf);
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, buf)) && buf[0]) {
        return std::wstring(buf) + L"\\WubiIME";
    }
    return L"WubiIME";
}

std::wstring userDictPath()   { return wubiUserDir() + L"\\user.dict"; }
std::wstring userSettingsPath() { return wubiUserDir() + L"\\settings.ini"; }

uint64_t fileStamp(const std::wstring& path, uint64_t* sizeOut) {
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        if (sizeOut) *sizeOut = 0;
        return 0;
    }
    if (sizeOut) {
        *sizeOut = ((uint64_t)fad.nFileSizeHigh << 32) | (uint64_t)fad.nFileSizeLow;
    }
    uint64_t stamp = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) |
                     (uint64_t)fad.ftLastWriteTime.dwLowDateTime;
    return stamp ? stamp : 1;   // 0 保留表示“文件不存在”
}

UiSettings loadUiSettings(const std::wstring& path) {
    UiSettings s;
    if (path.empty()) return s;
    wchar_t theme[32] = {};
    GetPrivateProfileStringW(L"ui", L"theme", L"auto", theme, 32, path.c_str());
    int scale = (int)GetPrivateProfileIntW(L"ui", L"scale", 100, path.c_str());
    if (scale < 85) scale = 85;
    if (scale > 160) scale = 160;
    s.fontScale = scale / 100.0;

    if (_wcsicmp(theme, L"light") == 0) s.theme = 1;
    else if (_wcsicmp(theme, L"dark") == 0) s.theme = 2;
    else s.theme = 0;

    wchar_t punct[16] = {};
    GetPrivateProfileStringW(L"ui", L"punct", L"cn", punct, 16, path.c_str());
    s.punct = (_wcsicmp(punct, L"en") == 0 || _wcsicmp(punct, L"0") == 0) ? 0 : 1;

    wchar_t mode[24] = {};
    GetPrivateProfileStringW(L"ui", L"input_mode", L"wubi", mode, 24, path.c_str());
    if (_wcsicmp(mode, L"mixed") == 0 || _wcsicmp(mode, L"1") == 0) s.inputMode = 1;
    else if (_wcsicmp(mode, L"pinyin") == 0 || _wcsicmp(mode, L"2") == 0) s.inputMode = 2;
    else s.inputMode = 0;
    return s;
}

UpdateConfig loadUpdateConfig(const std::wstring& path) {
    UpdateConfig c;
    if (path.empty()) return c;
    wchar_t buf[1024] = {};
    GetPrivateProfileStringW(L"update", L"dictUrl", L"", buf, 1024, path.c_str());
    c.dictUrl = buf;
    buf[0] = 0;
    GetPrivateProfileStringW(L"update", L"appUrl", L"", buf, 1024, path.c_str());
    c.appUrl = buf;
    return c;
}

bool saveUiSettings(const std::wstring& path, const UiSettings& s) {
    if (path.empty()) return false;
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) ensureDirTree(path.substr(0, slash));

    int scale = (int)(s.fontScale * 100.0 + 0.5);
    if (scale < 85) scale = 85;
    if (scale > 160) scale = 160;
    const wchar_t* theme = s.theme == 1 ? L"light" : (s.theme == 2 ? L"dark" : L"auto");
    const wchar_t* mode  = s.inputMode == 1 ? L"mixed" : (s.inputMode == 2 ? L"pinyin" : L"wubi");

    // 保留用户在 [update] 中配置的更新地址，避免改外观时被覆盖
    UpdateConfig uc = loadUpdateConfig(path);

    // 写成 UTF-8（无 BOM）；Win32 INI API 读纯 ASCII 键值即可
    std::wstring body = L"# 王的五笔 外观/行为设置（修改后下一次按键自动生效）\r\n"
                        L"[ui]\r\n"
                        L"scale=" + std::to_wstring(scale) + L"\r\n"
                        L"theme=" + theme + L"\r\n"
                        L"punct=" + (s.punct ? L"cn" : L"en") + L"\r\n"
                        L"input_mode=" + mode + L"\r\n";
    if (!uc.dictUrl.empty() || !uc.appUrl.empty()) {
        body += L"\r\n[update]\r\n";
        if (!uc.dictUrl.empty()) body += L"dictUrl=" + uc.dictUrl + L"\r\n";
        if (!uc.appUrl.empty())  body += L"appUrl=" + uc.appUrl + L"\r\n";
    }

    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string utf8 = wideToUtf8(body);
    DWORD written = 0;
    BOOL ok = WriteFile(h, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
    CloseHandle(h);
    if (!ok || written != utf8.size()) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}
