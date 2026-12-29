// WubiEngine.exe —— 五笔输入法引擎进程（常驻）
// 职责：持有词库/用户词典/输入状态机，通过命名管道为所有宿主进程提供按键裁决。
// 这样升级引擎（逻辑/词库/排序）只需重启本进程，不必重启用户的每个程序。
#include "ipc.h"
#include "core.h"
#include "settings.h"
#include <thread>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <mutex>
#include <condition_variable>

using namespace wubi_ipc;

static std::atomic<int> g_active{ 0 };

// ---- 共享词库 ----
// 引擎是单进程、多连接：每个宿主程序（豆包/Chrome/钉钉…）都有一条管道连接。
// 以前 clientThread 里每个连接都新建 InputCore 并各自 load 一遍 20 万行词库，
// 结果是"装好之后每个程序第一次打字都要卡几秒"，还白占 N 份内存。
// 现在启动时在后台解析一份，所有连接 bind 同一份只读索引。
static DictionaryHolder        g_warm;
static std::mutex              g_warmMx;
static std::condition_variable g_warmCv;
static bool                    g_warmDone = false;

// 引擎日志：%LOCALAPPDATA%\WubiIME\engine.log，用来核对启动/预热/热重载耗时。
// 装机目录可能在 Program Files 不可写，所以固定写到 LOCALAPPDATA。
static void appendLog(const std::wstring& line) {
    wchar_t base[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    std::wstring dir = std::wstring(base) + L"\\WubiIME";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring p = dir + L"\\engine.log";
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad) &&
        fad.nFileSizeHigh == 0 && fad.nFileSizeLow > 256u * 1024u) {
        DeleteFileW(p.c_str());   // 超过 256KB 重开，防止无限增长
    }
    HANDLE f = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t head[64] = {};
    swprintf(head, 64, L"[%04d-%02d-%02d %02d:%02d:%02d] ", st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond);
    std::wstring full = std::wstring(head) + line + L"\r\n";
    int need = WideCharToMultiByte(CP_UTF8, 0, full.c_str(), (int)full.size(), nullptr, 0, nullptr, nullptr);
    if (need > 0) {
        std::string u((size_t)need, '\0');
        WideCharToMultiByte(CP_UTF8, 0, full.c_str(), (int)full.size(), &u[0], need, nullptr, nullptr);
        DWORD wrote = 0;
        WriteFile(f, u.data(), (DWORD)u.size(), &wrote, nullptr);
    }
    CloseHandle(f);
}

static void warmUpThread(std::wstring dictPath) {
    ULONGLONG t0 = GetTickCount64();
    bool ok = g_warm.load(dictPath);
    ULONGLONG ms = GetTickCount64() - t0;
    wchar_t buf[320];
    swprintf(buf, 320, L"词库预热%ls：%llu ms，%u 条",
             ok ? L"完成" : L"失败", (unsigned long long)ms, (unsigned)g_warm.size());
    appendLog(buf);
    {
        std::lock_guard<std::mutex> lk(g_warmMx);
        g_warmDone = true;
    }
    g_warmCv.notify_all();
}

// 词库文件被换掉（用户点了「检查并更新词库」）时统一在这里重载一次，
// 之后新建立的连接自动用新词库；已有连接握着自己的旧索引，不会读到半成品。
static void watchDictThread(std::wstring dictPath) {
    // 必须等预热完成再开始比对：预热期间 g_warm 还是空的（stamp 为 0），
    // 提前比对会误判成"词库变了"，白搭一次完整解析（实测多花 7 秒）。
    {
        std::unique_lock<std::mutex> lk(g_warmMx);
        g_warmCv.wait(lk, [] { return g_warmDone; });
    }
    for (;;) {
        Sleep(3000);
        uint64_t size = 0;
        uint64_t st = fileStamp(dictPath, &size);
        if (st == 0) continue;
        uint64_t curStamp = g_warm.stamp();
        if (curStamp == 0) continue;
        if (st == curStamp && size == g_warm.bytes()) continue;
        Dictionary nd;
        if (!nd.load(dictPath)) continue;
        g_warm.store(nd.data());
        appendLog(L"词库已热重载（新连接生效）");
    }
}

static std::wstring exeDir() {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    std::wstring s(buf, n);
    size_t p = s.find_last_of(L"\\/");
    return (p == std::wstring::npos) ? std::wstring(L".") : s.substr(0, p);
}

static bool readAll(HANDLE h, void* p, size_t n) {
    char* b = (char*)p;
    size_t off = 0;
    while (off < n) {
        DWORD got = 0;
        if (!ReadFile(h, b + off, (DWORD)(n - off), &got, nullptr) || got == 0) return false;
        off += got;
    }
    return true;
}

static bool writeAll(HANDLE h, const void* p, size_t n) {
    const char* b = (const char*)p;
    size_t off = 0;
    while (off < n) {
        DWORD wrote = 0;
        if (!WriteFile(h, b + off, (DWORD)(n - off), &wrote, nullptr) || wrote == 0) return false;
        off += wrote;
    }
    return true;
}

static bool readFrame(HANDLE h, uint32_t& type, std::string& payload) {
    char head[8];
    if (!readAll(h, head, 8)) return false;
    uint32_t len = 0;
    memcpy(&len, head, 4);
    memcpy(&type, head + 4, 4);
    if (len > (16u << 20)) return false;
    payload.assign(len, '\0');
    if (len && !readAll(h, &payload[0], len)) return false;
    return true;
}

static bool writeFrame(HANDLE h, uint32_t type, const std::string& payload) {
    std::string f;
    putU32(f, (uint32_t)payload.size());
    putU32(f, type);
    f += payload;
    return writeAll(h, f.data(), f.size());
}

// 旧版壳（v1.7.80 及更早）的 decodeKeyReply 把候选数 > 200 当解码失败，
// 而混合输入 td 会有 281 条候选，导致壳误以为管道断开并重连，当前编码丢失。
// 对面 HELLO 没带能力位时就是旧壳：回包时把候选截到 200 条，让它也能正常连打。
static const size_t kLegacyMaxCandidates = 200;
static bool writeKeyReply(HANDLE h, const KeyReply& rep, bool legacyCandLimit) {
    if (!legacyCandLimit || rep.candidates.size() <= kLegacyMaxCandidates)
        return writeFrame(h, MSG_ACK_KEY, encodeKeyReply(rep));
    KeyReply trimmed = rep;
    trimmed.candidates.resize(kLegacyMaxCandidates);
    return writeFrame(h, MSG_ACK_KEY, encodeKeyReply(trimmed));
}

static void clientThread(HANDLE h, std::wstring dataDir) {
    // 等后台预热完成再建 Core：这条连接的用户按键会稍等一下（首次约 1~3 秒），
    // 但词库只解析这一次，后续所有宿主程序都是秒开。
    {
        std::unique_lock<std::mutex> lk(g_warmMx);
        g_warmCv.wait(lk, [] { return g_warmDone; });
    }
    InputCore core;
    core.init(dataDir, &g_warm);
    bool legacyCandLimit = true;   // 没收到新版能力位之前按旧壳处理

    for (;;) {
        uint32_t type = 0;
        std::string payload;
        if (!readFrame(h, type, payload)) break;

        switch (type) {
        case MSG_HELLO: {
            uint32_t proto = 0, caps = 0;
            Reader hr(payload.data(), payload.size());
            if (hr.u32(proto) && hr.u32(caps) && (caps & kClientCapLargeReply))
                legacyCandLimit = false;
            core.ensureFresh();
            std::string rep;
            putU32(rep, kProtoVersion);
            putU32(rep, (uint32_t)core.dictEntries());
            if (!writeFrame(h, MSG_ACK_HELLO, rep)) goto done;
            break;
        }
        case MSG_KEY: {
            Reader rd(payload.data(), payload.size());
            uint32_t vk = 0, mods = 0, phase = 0;
            if (!rd.u32(vk) || !rd.u32(mods) || !rd.u32(phase)) break;
            KeyRequest req;
            req.vk = vk;
            req.mods = mods;
            req.phase = phase;
            KeyReply rep;
            core.handleKey(req, rep);
            if (!writeKeyReply(h, rep, legacyCandLimit)) goto done;
            break;
        }
        case MSG_FOCUS: {
            Reader rd(payload.data(), payload.size());
            uint32_t gained = 1;
            rd.u32(gained);
            KeyReply rep;   // 各字段默认 0：不失焦时就是「什么都不用做」
            if (!gained) {
                // 失焦即结束本次输入：清编码、撤候选、并要求壳清掉预编辑。
                // 生成的状态必须回传（以前只回 PONG，壳那边仍留着旧编码，
                // 于是出现「失焦后按退格，候选窗又冒出来」）。
                core.onFocusLost(rep);
            }
            if (!writeKeyReply(h, rep, legacyCandLimit)) goto done;
            break;
        }
        case MSG_PICK: {
            Reader rd(payload.data(), payload.size());
            uint32_t idx = 0;
            if (!rd.u32(idx)) break;
            KeyReply rep;
            core.pick((int)idx, rep);
            if (!writeKeyReply(h, rep, legacyCandLimit)) goto done;
            break;
        }
        case MSG_PING: {
            std::string rep;
            putU32(rep, 1);
            if (!writeFrame(h, MSG_ACK_PONG, rep)) goto done;
            break;
        }
        default:
            break;
        }
    }

done:
    core.saveUserDict();
    FlushFileBuffers(h);
    DisconnectNamedPipe(h);
    CloseHandle(h);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    // 卸载后，还没退出的宿主程序（豆包、浏览器、钉钉…）内存里仍留着旧壳，
    // 用户一敲键盘它就会把引擎重新拉起来，然后占住 data\wubi86.txt，
    // 导致卸载永远删不干净。这里做个自检：同目录的 WubiIME.dll 不在了，
    // 说明程序已经被卸载，直接退出，不建管道、不读词库。
    {
        wchar_t self[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, self, MAX_PATH)) {
            std::wstring shim = self;
            size_t cut = shim.find_last_of(L"\\/");
            if (cut != std::wstring::npos) {
                shim = shim.substr(0, cut + 1) + L"WubiIME.dll";
                if (GetFileAttributesW(shim.c_str()) == INVALID_FILE_ATTRIBUTES) return 0;
            }
        }
    }

    // 单实例：多个宿主共用同一个引擎
    HANDLE mtx = CreateMutexW(nullptr, FALSE, L"Local\\WubiEngine_v1_singleton");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    std::wstring dir = exeDir();

    PipeServer srv;
    if (!srv.start()) return 1;

    // 管道先就绪（宿主马上能连上），词库在后台解析。第一条连接会等这份索引，
    // 但只等这一次；安装完成和开机时引擎就已经在跑，用户真正开始打字时通常已预热完。
    std::wstring dictPath = dir + L"\\data\\wubi86.txt";
    appendLog(L"引擎启动，开始预热词库");
    std::thread(warmUpThread, dictPath).detach();
    std::thread(watchDictThread, dictPath).detach();

    for (;;) {
        HANDLE h = srv.accept();
        if (h == INVALID_HANDLE_VALUE) break;
        g_active.fetch_add(1);
        std::thread([h, dir]() {
            clientThread(h, dir);
            g_active.fetch_sub(1);
        }).detach();
    }
    return 0;
}
