#include "pch.h"
#include "common.h"
#include <string>

extern HINSTANCE g_hInst;

// GUID 转注册表字符串 {XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}
static std::wstring guidToRegStr(REFGUID g) {
    wchar_t buf[64];
    swprintf_s(buf, 64, L"{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
        g.Data1, g.Data2, g.Data3,
        g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
        g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return std::wstring(buf);
}

static bool setRegValue(HKEY hk, const wchar_t* sub, const wchar_t* name, const wchar_t* value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(hk, sub, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    bool ok = RegSetValueExW(key, name, 0, REG_SZ,
        (const BYTE*)value, (DWORD)((wcslen(value) + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}

static std::wstring modulePath() {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(g_hInst, path, MAX_PATH);
    return std::wstring(path);
}

// 输入法图标：用与本 DLL 同目录的 logo.ico（升级脚本会把 assets\logo.ico 一起部署到
// 版本目录）。语言栏、输入法列表、任务栏的输入指示器读的都是这条路径；为空时系统
// 会退回到默认的字母图标——这就是之前列表里显示成「中/英」方块的原因。
static std::wstring iconPath() {
    std::wstring dll = modulePath();
    size_t slash = dll.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return std::wstring();
    std::wstring ico = dll.substr(0, slash + 1) + L"logo.ico";
    if (GetFileAttributesW(ico.c_str()) == INVALID_FILE_ATTRIBUTES) return std::wstring();
    return ico;
}

// 把 langid 格式化为 TSF 注册表需要的 "0x00000804" 形式
static std::wstring langidStr(LANGID lang) {
    wchar_t buf[16];
    swprintf_s(buf, 16, L"0x%08X", (unsigned)lang);
    return std::wstring(buf);
}

// 写 DWORD 注册表值
static bool setRegDword(HKEY hk, const wchar_t* sub, const wchar_t* name, DWORD value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(hk, sub, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    bool ok = RegSetValueExW(key, name, 0, REG_DWORD,
        (const BYTE*)&value, sizeof(value)) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}

// 把整套注册表项写入指定根（HKLM=系统级，HKCU=按用户回退）。
// Windows 10/11 的语言列表（Win+Space / 设置→添加键盘）与 InstallLayoutOrTip
// 只承认 HKLM 下的 TSF TIP 注册，因此管理员安装时必须成功写入 HKLM。
static bool writeRegistration(HKEY root, const std::wstring& clsid, const std::wstring& profile,
                             const std::wstring& dll) {
    std::wstring clsRoot = L"Software\\Classes\\CLSID\\" + clsid;
    std::wstring tipRoot = L"Software\\Microsoft\\CTF\\TIP\\" + clsid;
    std::wstring lpRoot = tipRoot + L"\\LanguageProfile\\" + langidStr(WUBI_LANGID) + L"\\" + profile;
    std::wstring catKeyboard = guidToRegStr(GUID_TFCAT_TIP_KEYBOARD);
    std::wstring catDisplay  = guidToRegStr(GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER);
    // 能力分类：Chromium / Electron / UWP 这类沉浸式宿主只有在 TIP 下看到
    // IMMERSIVESUPPORT 才会把本输入法当作可用键盘输入法激活。只注册 KEYBOARD +
    // DISPLAYATTRIBUTEPROVIDER 时，输入法列表里能看见它，但切不过去（豆包、
    // Kiro、Chrome 里都选不上）。
    std::wstring catImm      = guidToRegStr(GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT);
    std::wstring catUiElem   = guidToRegStr(GUID_TFCAT_TIPCAP_UIELEMENTENABLED);
    std::wstring catSystray  = guidToRegStr(GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT);
    std::wstring catBase = clsRoot + L"\\Category\\";

    bool ok = true;
    // 1) COM 组件
    ok &= setRegValue(root, clsRoot.c_str(), nullptr, WUBI_NAME);
    ok &= setRegValue(root, (clsRoot + L"\\InprocServer32").c_str(), nullptr, dll.c_str());
    ok &= setRegValue(root, (clsRoot + L"\\InprocServer32").c_str(), L"ThreadingModel", L"Apartment");
    const std::wstring cats[] = { catKeyboard, catDisplay, catImm, catUiElem, catSystray };
    for (const std::wstring& c : cats) {
        HKEY k = nullptr;
        if (RegCreateKeyExW(root, (catBase + c).c_str(), 0, nullptr, 0,
                            KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
            ok = false;
        if (k) RegCloseKey(k);
    }

    // 2) TSF TIP + 语言配置（默认值即系统设置/语言栏里显示的名称）
    ok &= setRegValue(root, tipRoot.c_str(), nullptr, WUBI_TIP_NAME);
    ok &= setRegDword(root, tipRoot.c_str(), L"Flags", 0);
    ok &= setRegValue(root, lpRoot.c_str(), nullptr, WUBI_TIP_NAME);
    ok &= setRegValue(root, lpRoot.c_str(), L"DisplayName", WUBI_TIP_NAME);
    ok &= setRegDword(root, lpRoot.c_str(), L"Enable", 1);

    // 图标：语言栏 / 输入法列表 / 任务栏输入指示器都读这里。指向版本目录里的 logo.ico。
    std::wstring ico = iconPath();
    if (!ico.empty()) {
        ok &= setRegValue(root, lpRoot.c_str(), L"IconFile", ico.c_str());
        ok &= setRegDword(root, lpRoot.c_str(), L"IconIndex", 0);
        // CLSID 的 DefaultIcon 供部分宿主（任务栏图标、设置页列表）取值
        std::wstring di = ico + L",0";
        setRegValue(root, (clsRoot + L"\\DefaultIcon").c_str(), nullptr, di.c_str());
    }
    return ok;
}

STDAPI DllRegisterServer() {
    std::wstring clsid = guidToRegStr(CLSID_WubiIME);
    std::wstring profile = guidToRegStr(GUID_WubiProfile);
    std::wstring dll = modulePath();

    // 优先系统级 HKLM（提权安装时成功）；无管理员权限时退回 HKCU（仅本机开发/测试可用）
    bool machine = writeRegistration(HKEY_LOCAL_MACHINE, clsid, profile, dll);
    if (machine) {
        // 清理早期按用户写入的重复项，保证系统里只有一份权威注册
        std::wstring clsRoot = L"Software\\Classes\\CLSID\\" + clsid;
        std::wstring tipRoot = L"Software\\Microsoft\\CTF\\TIP\\" + clsid;
        RegDeleteTreeW(HKEY_CURRENT_USER, clsRoot.c_str());
        RegDeleteTreeW(HKEY_CURRENT_USER, tipRoot.c_str());
    } else {
        writeRegistration(HKEY_CURRENT_USER, clsid, profile, dll);
    }

    // 3) 官方 API 补充注册（提权时写入 HKLM；未提权时写入失败忽略，注册表已写）
    ComPtr<ITfInputProcessorProfiles> profiles;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr,
                                   CLSCTX_ALL, IID_PPV_ARGS(&profiles)))) {
        profiles->Register(CLSID_WubiIME);
        {
            // 第三个参数是图标：传空串时语言栏只能画字母方块，这里给出 logo.ico
            std::wstring ico = iconPath();
            profiles->AddLanguageProfile(CLSID_WubiIME, WUBI_LANGID, GUID_WubiProfile,
                WUBI_TIP_NAME, (ULONG)wcslen(WUBI_TIP_NAME),
                ico.empty() ? L"" : ico.c_str(), (ULONG)ico.size(), 0);
        }
    }
    ComPtr<ITfCategoryMgr> catMgr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr,
                                   CLSCTX_ALL, IID_PPV_ARGS(&catMgr)))) {
        catMgr->RegisterCategory(CLSID_WubiIME, GUID_TFCAT_TIP_KEYBOARD, CLSID_WubiIME);
        catMgr->RegisterCategory(CLSID_WubiIME, GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER, CLSID_WubiIME);
        catMgr->RegisterCategory(CLSID_WubiIME, GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT, CLSID_WubiIME);
        catMgr->RegisterCategory(CLSID_WubiIME, GUID_TFCAT_TIPCAP_UIELEMENTENABLED, CLSID_WubiIME);
        catMgr->RegisterCategory(CLSID_WubiIME, GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT, CLSID_WubiIME);
    }
    return S_OK;
}

STDAPI DllUnregisterServer() {
    ComPtr<ITfInputProcessorProfiles> profiles;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr,
                                   CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles)))) {
        profiles->Unregister(CLSID_WubiIME);
    }
    std::wstring clsid = guidToRegStr(CLSID_WubiIME);
    std::wstring clsRoot = L"Software\\Classes\\CLSID\\" + clsid;
    std::wstring tipRoot = L"Software\\Microsoft\\CTF\\TIP\\" + clsid;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsRoot.c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, tipRoot.c_str());
    RegDeleteTreeW(HKEY_CURRENT_USER, clsRoot.c_str());
    RegDeleteTreeW(HKEY_CURRENT_USER, tipRoot.c_str());
    return S_OK;
}
