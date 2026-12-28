#pragma once
// 五笔86 TSF 输入法 —— 公共定义
#include <windows.h>
#include <objbase.h>
#include <string>
#include <vector>
#include <cstdint>

// UTF-8 <-> 宽字符互转（用 Win32 API，跨 MSVC/MinGW，规避 codecvt 差异）
inline std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
inline std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

// 组件 GUID（自行生成，全局唯一）
// 注意：每次改动「壳」（WubiIME.dll 里的收键/上屏/候选窗代码）都必须换一对新的
// CLSID + Profile GUID，让系统把它当成一个全新的输入法：已打开的程序里没有这个
// CLSID 的实例，切换输入法时会重新 CoCreateInstance → 重新 LoadLibrary 新 DLL，
// 于是**不需要重启任何已经打开的程序**。逻辑/词库的改动则在 WubiEngine 里，连
// CLSID 都不用换（只重启引擎进程即可）。
// 换 GUID 的完整流程见 tools\upgrade.ps1。
// {5BA8DF07-08DC-4C6B-B4C9-10F301590C57}
static const CLSID CLSID_WubiIME = {
    0x5ba8df07, 0x08dc, 0x4c6b, {0xb4, 0xc9, 0x10, 0xf3, 0x01, 0x59, 0x0c, 0x57}
};
// {09262683-DB15-4F43-BAC8-01E4583B6592}
static const GUID GUID_WubiProfile = {
    0x09262683, 0xdb15, 0x4f43, {0xba, 0xc8, 0x01, 0xe4, 0x58, 0x3b, 0x65, 0x92}
};
// 候选 UI 元素 GUID（我们自己画窗口，仅注册占位用）
// {B1F6C2D8-4A73-4E19-9C05-7D2E8A1F4B36}
static const GUID  GUID_WubiCandidateUI = {
    0xb1f6c2d8, 0x4a73, 0x4e19, {0x9c, 0x05, 0x7d, 0x2e, 0x8a, 0x1f, 0x4b, 0x36}
};

// ---- TSF TIP 能力分类（caps）----
// 大厂输入法（微软五笔/搜狗）在 CTF\TIP\{clsid}\Category\Category 下都会声明这些，
// 缺了它们，Chromium/Electron（豆包、Kiro、Chrome）和 UWP 这类"沉浸式"宿主
// 不会把该 TIP 当作可用键盘输入法激活 —— 表现就是输入法列表里能看见，但切不过去。
// GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT
static const GUID GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT = {
    0x13a016df, 0x560b, 0x46cd, {0x94, 0x7a, 0x4c, 0x3a, 0xf1, 0xe0, 0xe3, 0x5d}
};
// GUID_TFCAT_TIPCAP_UIELEMENTENABLED
static const GUID GUID_TFCAT_TIPCAP_UIELEMENTENABLED = {
    0x49d2f9ce, 0x1f5e, 0x11d7, {0xa6, 0xd3, 0x00, 0x06, 0x5b, 0x84, 0x43, 0x5c}
};
// GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT
static const GUID GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT = {
    0x25504fb4, 0x7bab, 0x4bc1, {0x9c, 0x69, 0xcf, 0x81, 0x89, 0x0f, 0x0e, 0xf5}
};

// 简体中文 langid
static const LANGID WUBI_LANGID = 0x0804;

// 注册表中输入法显示名
static const wchar_t* WUBI_NAME      = L"王的五笔";
static const wchar_t* WUBI_PROFILE   = L"五笔86";
// 进 Win+Space / 语言列表里显示的名字；带版本号便于和旧 CLSID 的条目区分
static const wchar_t* WUBI_TIP_NAME  = L"王的五笔 86";
static const wchar_t* WUBI_VERSION   = L"1.7.57";

// 自造新词的初始基础分：低于多数静态候选（词库权重中位数约 10），
// 用户每选中一次按 Learner 调权公式增加，逐步往前排。
static const double CUSTOM_WORD_BASE_SCORE = 4.0;

// 编码最大长度（五笔4码 + z 反查可扩展）
static const int WUBI_MAX_CODE = 4;

// 候选窗口：每行 5 个；折叠每页 2 行（10 个），点「更多 +」展开每页 5 行（25 个）
static const int CAND_COLS             = 5;
static const int CAND_ROWS_COLLAPSED   = 2;
static const int CAND_ROWS_EXPANDED    = 5;
static const int CAND_COLLAPSED_MAX    = CAND_COLS * CAND_ROWS_COLLAPSED; // 10
static const int CAND_EXPANDED_MAX     = CAND_COLS * CAND_ROWS_EXPANDED;  // 25
static const int CAND_STORE_MAX        = 300;

// 候选窗外观设置（%APPDATA%\WubiIME\settings.ini，可热加载）
struct UiSettings {
    double fontScale = 1.0;   // 0.85 ~ 1.6
    int    theme     = 0;     // 0=跟随系统 1=浅色 2=深色
    int    punct     = 1;     // 1=中文标点（，。） 0=英文标点 (,.)
    int    inputMode = 0;     // 0=纯五笔（默认，等价 1.7.77） 1=五笔拼音混合 2=纯拼音
};

// 词库二进制文件头魔数
static const uint32_t DICT_MAGIC = 0x31424957; // "WBI1" 小端

struct DictHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t entryCount;
    uint32_t reserved;
};

// 一条候选
struct Candidate {
    std::wstring text;   // 词条
    double       weight; // 综合权重（静态词频 + 用户学习）
    bool         custom = false; // true = 用户逐字输入发现的自造新词
};
