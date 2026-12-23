// WubiEngine.exe —— 五笔输入法引擎进程（常驻）
// 职责：持有词库/用户词典/输入状态机，通过命名管道为所有宿主进程提供按键裁决。
// 这样升级引擎（逻辑/词库/排序）只需重启本进程，不必重启用户的每个程序。
#include "ipc.h"
#include "core.h"
#include <thread>
#include <atomic>
#include <cstring>

using namespace wubi_ipc;

static std::atomic<int> g_active{ 0 };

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

static void clientThread(HANDLE h, std::wstring dataDir) {
    InputCore core;
    core.init(dataDir);

    for (;;) {
        uint32_t type = 0;
        std::string payload;
        if (!readFrame(h, type, payload)) break;

        switch (type) {
        case MSG_HELLO: {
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
            if (!writeFrame(h, MSG_ACK_KEY, encodeKeyReply(rep))) goto done;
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
            if (!writeFrame(h, MSG_ACK_KEY, encodeKeyReply(rep))) goto done;
            break;
        }
        case MSG_PICK: {
            Reader rd(payload.data(), payload.size());
            uint32_t idx = 0;
            if (!rd.u32(idx)) break;
            KeyReply rep;
            core.pick((int)idx, rep);
            if (!writeFrame(h, MSG_ACK_KEY, encodeKeyReply(rep))) goto done;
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
