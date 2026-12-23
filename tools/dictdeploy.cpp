// 词库热更新工具：把新的 wubi86.txt 部署到已安装的输入法目录（%LOCALAPPDATA%\WubiIME\data）。
// 输入法内核会在下一次按键时自动检测文件变化并重载，无需重装安装程序、无需重启。
//
// 用法：
//   词库更新.exe <新词库.txt>     指定词库文件
//   词库更新.exe --silent <文件>  静默模式（不弹窗，用退出码表示结果）
//   双击（无参数）                自动找同目录/data 下的 wubi86.txt，找不到则弹出文件选择框
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <cstdint>
#include <string>
#include <vector>

static std::wstring installDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buf)))
            return L"";
    }
    return std::wstring(buf) + L"\\WubiIME";
}

static bool fileExists(const std::wstring& p) {
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static uint64_t fileSize(const std::wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) return 0;
    return ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
}

// 校验词库格式并统计有效词条数（非 # 开头、含 Tab 的行）
static bool validateDict(const std::wstring& path, int& entries, std::wstring& err) {
    entries = 0;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = L"无法读取词库文件（权限不足或文件被占用）";
        return false;
    }
    LARGE_INTEGER sz = {};
    GetFileSizeEx(h, &sz);
    if (sz.QuadPart <= 0 || sz.QuadPart > 64LL * 1024 * 1024) {
        CloseHandle(h);
        err = L"词库文件大小异常（为空或超过 64MB）";
        return false;
    }
    std::string data((size_t)sz.QuadPart, '\0');
    DWORD got = 0;
    BOOL ok = ReadFile(h, &data[0], (DWORD)data.size(), &got, nullptr);
    CloseHandle(h);
    if (!ok) {
        err = L"读取词库失败";
        return false;
    }
    data.resize(got);

    size_t pos = 0;
    // 跳过 UTF-8 BOM
    if (data.size() >= 3 && (unsigned char)data[0] == 0xEF &&
        (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF) pos = 3;
    while (pos < data.size()) {
        size_t end = data.find('\n', pos);
        if (end == std::string::npos) end = data.size();
        size_t len = end - pos;
        if (len > 0 && data[pos + len - 1] == '\r') --len;
        if (len > 0 && data[pos] != '#') {
            // 至少要有 文本<TAB>编码 两段
            size_t tab = data.find('\t', pos);
            if (tab != std::string::npos && tab < pos + len) ++entries;
        }
        pos = end + 1;
    }
    if (entries < 1000) {
        err = L"词库里有效词条只有 " + std::to_wstring(entries) + L" 条，疑似不完整，已中止（旧词库未动）";
        return false;
    }
    return true;
}

static bool deploy(const std::wstring& src, std::wstring& msg) {
    std::wstring dir = installDir();
    std::wstring dataDir = dir + L"\\data";
    std::wstring target = dataDir + L"\\wubi86.txt";

    if (dir.empty() || !fileExists(dataDir)) {
        msg = L"未检测到已安装的五笔86 输入法。\n\n请先运行「五笔86安装程序.exe」完成安装，再更新词库。";
        return false;
    }
    if (!fileExists(src)) {
        msg = L"找不到词库文件：\n" + src;
        return false;
    }
    if (_wcsicmp(src.c_str(), target.c_str()) == 0) {
        msg = L"这个文件已经是安装目录里的词库，无需更新。";
        return true;
    }

    int entries = 0;
    std::wstring err;
    if (!validateDict(src, entries, err)) {
        msg = err;
        return false;
    }
    uint64_t srcSize = fileSize(src);

    // 备份旧词库
    if (fileExists(target)) {
        CopyFileW(target.c_str(), (target + L".bak").c_str(), FALSE);
    }

    // 先复制成临时文件，再原子替换，避免输入法读到写了一半的词库
    std::wstring tmp = target + L".new";
    if (!CopyFileW(src.c_str(), tmp.c_str(), FALSE)) {
        msg = L"写入词库失败（错误码 " + std::to_wstring(GetLastError()) + L"）。\n请检查文件权限或杀毒软件拦截。";
        return false;
    }
    BOOL moved = FALSE;
    for (int i = 0; i < 5 && !moved; ++i) {
        moved = MoveFileExW(tmp.c_str(), target.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (!moved) Sleep(200);
    }
    if (!moved) {
        DWORD e = GetLastError();
        DeleteFileW(tmp.c_str());
        msg = L"替换词库失败（错误码 " + std::to_wstring(e) + L"）。\n可能有程序正在占用词库文件，请稍后重试。";
        return false;
    }
    if (fileSize(target) != srcSize) {
        msg = L"校验失败：替换后的词库大小不一致，请重试。";
        return false;
    }

    msg = L"词库更新成功！\n\n"
          L"有效词条：" + std::to_wstring(entries) + L" 条\n"
          L"安装位置：" + target + L"\n\n"
          L"旧词库已备份为 wubi86.txt.bak。\n"
          L"无需重启或重装，输入法会在下一次按键时自动加载新词库。";
    return true;
}

static std::wstring pickFile() {
    wchar_t buf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"五笔词库 (*.txt)\0*.txt\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = L"选择新的 wubi86.txt 词库文件";
    return GetOpenFileNameW(&ofn) ? std::wstring(buf) : std::wstring();
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool silent = false;
    std::wstring src;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (_wcsicmp(a.c_str(), L"--silent") == 0 || _wcsicmp(a.c_str(), L"/s") == 0) {
            silent = true;
        } else if (a.size() >= 2 &&
                   ((a.front() == L'"' && a.back() == L'"') ||
                    (a.front() == L'\'' && a.back() == L'\''))) {
            src = a.substr(1, a.size() - 2);
        } else if (src.empty()) {
            src = a;
        }
    }
    if (argv) LocalFree(argv);

    if (src.empty()) {
        // 双击启动：依次找 exe 同目录、上级 data 目录、当前目录里的 wubi86.txt
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring exePath(exe);
        size_t slash = exePath.find_last_of(L"\\/");
        std::wstring exeDir = slash == std::wstring::npos ? L"." : exePath.substr(0, slash);
        const std::wstring cands[] = {
            exeDir + L"\\wubi86.txt",
            exeDir + L"\\data\\wubi86.txt",
            exeDir + L"\\..\\data\\wubi86.txt",
        };
        for (auto& c : cands) {
            if (fileExists(c)) { src = c; break; }
        }
        if (src.empty()) {
            if (silent) return 2;
            src = pickFile();
            if (src.empty()) return 2;
        }
    }

    std::wstring msg;
    bool ok = deploy(src, msg);
    if (!silent) {
        MessageBoxW(nullptr, msg.c_str(), L"五笔86 词库更新",
                    MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONWARNING));
    }
    return ok ? 0 : 1;
}
