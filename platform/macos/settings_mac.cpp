// macOS 版 settings：用户目录、user.dict / settings.ini 读写、文件时间戳。
// 对应 Windows 的 src/settings.cpp（那边是 SHGetFolderPathW + GetPrivateProfileStringW），
// 这里用 POSIX + 手写 INI 解析，对外接口（settings.h）逐字一致，
// 于是 core.cpp / dict.cpp / learner.cpp 一行都不用改。
#include "settings.h"

#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

namespace {

void ensureDirTree(const std::wstring& dir) {
    if (dir.empty()) return;
    const std::string p = wideToUtf8(dir);
    struct stat st;
    if (::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) return;
    const size_t pos = dir.find_last_of(L"/");
    if (pos != std::wstring::npos && pos > 0) ensureDirTree(dir.substr(0, pos));
    ::mkdir(p.c_str(), 0755);
}

std::string trimRight(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
        s.pop_back();
    return s;
}

// 极简 INI 读取：只认 [section] 与 key=value，'#' 开头为注释。
// 与 Windows 的 GetPrivateProfileStringW 行为对齐到本项目实际用到的程度。
std::string iniValue(const std::string& path, const std::string& section,
                     const std::string& key) {
    std::ifstream in(path);
    if (!in.is_open()) return std::string();
    std::string line, cur;
    while (std::getline(in, line)) {
        const size_t a = line.find_first_not_of(" \t\r");
        if (a == std::string::npos) continue;
        if (line[a] == '#' || line[a] == ';') continue;
        if (line[a] == '[') {
            const size_t b = line.find(']', a);
            cur = (b == std::string::npos) ? std::string() : line.substr(a + 1, b - a - 1);
            continue;
        }
        if (!section.empty() && cur != section) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        if (trimRight(line.substr(a, eq - a)) != key) continue;
        std::string v = line.substr(eq + 1);
        const size_t s2 = v.find_first_not_of(" \t");
        return (s2 == std::string::npos) ? std::string() : trimRight(v.substr(s2));
    }
    return std::string();
}

} // namespace

std::wstring wubiUserDir() {
    // 与 Windows 版一致：WUBI_HOME 可覆盖（便携/测试），默认落用户配置目录
    if (const char* env = std::getenv("WUBI_HOME")) {
        if (*env) return utf8ToWide(env);
    }
    const char* home = std::getenv("HOME");
    std::string base = (home && *home) ? std::string(home) : std::string("/tmp");
    base += "/Library/Application Support/WubiIME";
    return utf8ToWide(base);
}

std::wstring userDictPath()     { return wubiUserDir() + L"/user.dict"; }
std::wstring userSettingsPath() { return wubiUserDir() + L"/settings.ini"; }

uint64_t fileStamp(const std::wstring& path, uint64_t* sizeOut) {
    struct stat st;
    const std::string p = wideToUtf8(path);
    if (::stat(p.c_str(), &st) != 0) {
        if (sizeOut) *sizeOut = 0;
        return 0;
    }
    if (sizeOut) *sizeOut = (uint64_t)st.st_size;
    // 秒 + 纳秒 合成单调递增的"修改时间戳"，语义与 Windows 的 ftLastWriteTime 等价：
    // 只用于「文件是否变了」的判断，绝对值无意义。
    const uint64_t stamp = (uint64_t)st.st_mtimespec.tv_sec * 1000000000ull +
                           (uint64_t)st.st_mtimespec.tv_nsec;
    return stamp ? stamp : 1;   // 0 保留表示"文件不存在"
}

UiSettings loadUiSettings(const std::wstring& path) {
    UiSettings s;
    if (path.empty()) return s;
    const std::string p = wideToUtf8(path);

    const std::string scaleStr = iniValue(p, "ui", "scale");
    int scale = scaleStr.empty() ? 100 : std::atoi(scaleStr.c_str());
    if (scale < 85) scale = 85;
    if (scale > 160) scale = 160;
    s.fontScale = scale / 100.0;

    const std::string theme = iniValue(p, "ui", "theme");
    if (theme == "light")      s.theme = 1;
    else if (theme == "dark")  s.theme = 2;
    else                       s.theme = 0;   // auto = 跟随系统

    const std::string punct = iniValue(p, "ui", "punct");
    s.punct = (punct == "en" || punct == "0") ? 0 : 1;

    const std::string mode = iniValue(p, "ui", "input_mode");
    if (mode == "mixed" || mode == "1")       s.inputMode = 1;
    else if (mode == "pinyin" || mode == "2") s.inputMode = 2;
    else                                      s.inputMode = 0;
    return s;
}

UpdateConfig loadUpdateConfig(const std::wstring& path) {
    UpdateConfig c;
    if (path.empty()) return c;
    const std::string p = wideToUtf8(path);
    c.dictUrl = utf8ToWide(iniValue(p, "update", "dictUrl"));
    c.appUrl  = utf8ToWide(iniValue(p, "update", "appUrl"));
    return c;
}

bool saveUiSettings(const std::wstring& path, const UiSettings& s) {
    if (path.empty()) return false;
    const size_t slash = path.find_last_of(L"/");
    if (slash != std::wstring::npos) ensureDirTree(path.substr(0, slash));

    int scale = (int)(s.fontScale * 100.0 + 0.5);
    if (scale < 85) scale = 85;
    if (scale > 160) scale = 160;
    const wchar_t* theme = s.theme == 1 ? L"light" : (s.theme == 2 ? L"dark" : L"auto");
    const wchar_t* mode  = s.inputMode == 1 ? L"mixed" : (s.inputMode == 2 ? L"pinyin" : L"wubi");

    // 保留用户在 [update] 里配置的地址，避免只改外观就把更新源清掉
    const UpdateConfig uc = loadUpdateConfig(path);

    std::wstring body =
        L"# 王的五笔 外观/行为设置（修改后下一次按键自动生效）\n"
        L"[ui]\n"
        L"scale=" + std::to_wstring(scale) + L"\n"
        L"theme=" + theme + L"\n"
        L"punct=" + (s.punct ? L"cn" : L"en") + L"\n"
        L"input_mode=" + mode + L"\n";
    if (!uc.dictUrl.empty() || !uc.appUrl.empty()) {
        body += L"\n[update]\n";
        if (!uc.dictUrl.empty()) body += L"dictUrl=" + uc.dictUrl + L"\n";
        if (!uc.appUrl.empty())  body += L"appUrl=" + uc.appUrl + L"\n";
    }

    // 原子写：先写 .tmp 再 rename，与 Windows 版策略一致，避免写坏配置
    const std::wstring tmp = path + L".tmp";
    {
        std::ofstream out(wideToUtf8(tmp), std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        const std::string utf8 = wideToUtf8(body);
        out.write(utf8.data(), (std::streamsize)utf8.size());
        if (!out.good()) {
            out.close();
            ::unlink(wideToUtf8(tmp).c_str());
            return false;
        }
    }
    if (::rename(wideToUtf8(tmp).c_str(), wideToUtf8(path).c_str()) != 0) {
        ::unlink(wideToUtf8(tmp).c_str());
        return false;
    }
    return true;
}
