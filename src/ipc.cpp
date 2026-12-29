#include "ipc.h"
#include <cstring>

namespace wubi_ipc {

// ==================== 序列化 ====================
void putU32(std::string& b, uint32_t v) {
    b.append((const char*)&v, 4);
}

void putWStr(std::string& b, const std::wstring& s) {
    putU32(b, (uint32_t)s.size());
    if (!s.empty())
        b.append((const char*)s.data(), s.size() * sizeof(wchar_t));
}

bool Reader::u32(uint32_t& v) {
    if (off_ + 4 > n_) return false;
    memcpy(&v, p_ + off_, 4);
    off_ += 4;
    return true;
}

bool Reader::wstr(std::wstring& s) {
    uint32_t len = 0;
    if (!u32(len)) return false;
    if (len > (1u << 20)) return false;              // 防御性上限
    if (off_ + (size_t)len * sizeof(wchar_t) > n_) return false;
    s.assign((const wchar_t*)(p_ + off_), len);
    off_ += (size_t)len * sizeof(wchar_t);
    return true;
}

std::string encodeKeyReply(const KeyReply& r) {
    std::string b;
    putU32(b, r.eaten);
    putU32(b, r.cancelPreedit);
    putU32(b, r.showCand);
    putU32(b, r.selIndex);
    putU32(b, r.pageStart);
    putU32(b, r.setConversion);
    putU32(b, r.zhMode);
    putWStr(b, r.commit);
    putWStr(b, r.preedit);
    putWStr(b, r.code);
    putU32(b, (uint32_t)r.candidates.size());
    for (auto& c : r.candidates) putWStr(b, c);
    return b;
}

bool decodeKeyReply(const char* p, size_t n, KeyReply& r) {
    Reader rd(p, n);
    uint32_t cnt = 0;
    if (!rd.u32(r.eaten) || !rd.u32(r.cancelPreedit) || !rd.u32(r.showCand) ||
        !rd.u32(r.selIndex) || !rd.u32(r.pageStart) || !rd.u32(r.setConversion) ||
        !rd.u32(r.zhMode) || !rd.wstr(r.commit) || !rd.wstr(r.preedit) ||
        !rd.wstr(r.code) || !rd.u32(cnt))
        return false;
    // 候选总数上限是 CAND_STORE_MAX=300；协议侧必须留足空间，
    // 否则候选较多（如混合输入 td 有 281 条）时解码失败会被当成管道断开，
    // 输入内核重连后丢掉当前编码。这里只做防御性上限，不再按 200 截断。
    if (cnt > 1024) return false;
    r.candidates.clear();
    r.candidates.reserve(cnt);
    for (uint32_t i = 0; i < cnt; ++i) {
        std::wstring s;
        if (!rd.wstr(s)) return false;
        r.candidates.push_back(std::move(s));
    }
    return true;
}

// ==================== 工具 ====================
static std::wstring moduleDir() {
    HMODULE hm = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)&moduleDir, &hm);
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(hm, buf, MAX_PATH * 2);
    std::wstring s(buf, n);
    size_t p = s.find_last_of(L"\\/");
    return (p == std::wstring::npos) ? std::wstring(L".") : s.substr(0, p);
}

// ==================== 客户端 ====================
bool PipeClient::launchEngine() {
    std::wstring exe = moduleDir() + L"\\" + kEngineExe;
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return false;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe + L"\"";
    BOOL ok = CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE,
                             CREATE_NO_WINDOW, nullptr, moduleDir().c_str(), &si, &pi);
    if (!ok) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool PipeClient::connect(int timeoutMs) {
    if (alive()) return true;
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)timeoutMs;
    bool launched = false;
    for (;;) {
        HANDLE h = CreateFileW(kPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            pipe_ = h;
            return true;
        }
        if (GetTickCount64() >= deadline) return false;
        if (!launched) {
            launched = true;
            launchEngine();
        }
        Sleep(40);
    }
}

void PipeClient::disconnect() {
    if (pipe_ != INVALID_HANDLE_VALUE) {
        CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
    }
}

bool PipeClient::writeAll(const void* p, size_t n) {
    const char* b = (const char*)p;
    size_t off = 0;
    while (off < n) {
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ov.hEvent) return false;
        DWORD written = 0;
        BOOL ok = WriteFile(pipe_, b + off, (DWORD)(n - off), nullptr, &ov);
        bool good = false;
        if (ok) {
            good = GetOverlappedResult(pipe_, &ov, &written, TRUE) != 0;
        } else if (GetLastError() == ERROR_IO_PENDING) {
            if (WaitForSingleObject(ov.hEvent, 500) == WAIT_OBJECT_0)
                good = GetOverlappedResult(pipe_, &ov, &written, FALSE) != 0;
            else
                CancelIo(pipe_);
        }
        CloseHandle(ov.hEvent);
        if (!good || written == 0) return false;
        off += written;
    }
    return true;
}

bool PipeClient::readAll(void* p, size_t n) {
    char* b = (char*)p;
    size_t off = 0;
    while (off < n) {
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ov.hEvent) return false;
        DWORD got = 0;
        BOOL ok = ReadFile(pipe_, b + off, (DWORD)(n - off), nullptr, &ov);
        bool good = false;
        if (ok) {
            good = GetOverlappedResult(pipe_, &ov, &got, TRUE) != 0;
        } else if (GetLastError() == ERROR_IO_PENDING) {
            if (WaitForSingleObject(ov.hEvent, 500) == WAIT_OBJECT_0)
                good = GetOverlappedResult(pipe_, &ov, &got, FALSE) != 0;
            else
                CancelIo(pipe_);
        }
        CloseHandle(ov.hEvent);
        if (!good || got == 0) return false;
        off += got;
    }
    return true;
}

bool PipeClient::call(uint32_t type, const std::string& payload, uint32_t expectAck,
                      std::string& reply, int /*timeoutMs*/) {
    if (!alive()) return false;

    std::string frame;
    putU32(frame, (uint32_t)payload.size());
    putU32(frame, type);
    frame += payload;
    if (!writeAll(frame.data(), frame.size())) { disconnect(); return false; }

    char head[8];
    if (!readAll(head, 8)) { disconnect(); return false; }
    uint32_t len = 0, ackType = 0;
    memcpy(&len, head, 4);
    memcpy(&ackType, head + 4, 4);
    if (len > (16u << 20) || ackType != expectAck) { disconnect(); return false; }
    reply.assign(len, '\0');
    if (len && !readAll(&reply[0], len)) { disconnect(); return false; }
    return true;
}

bool PipeClient::hello(uint32_t* dictEntries) {
    std::string payload;
    putU32(payload, kProtoVersion);
    putU32(payload, kClientCapLargeReply);
    std::string rep;
    if (!call(MSG_HELLO, payload, MSG_ACK_HELLO, rep)) return false;
    Reader rd(rep.data(), rep.size());
    uint32_t proto = 0, entries = 0;
    if (!rd.u32(proto) || !rd.u32(entries)) return false;
    if (proto != kProtoVersion) return false;
    if (dictEntries) *dictEntries = entries;
    return true;
}

bool PipeClient::key(const KeyRequest& req, KeyReply& out, int timeoutMs) {
    std::string payload;
    putU32(payload, req.vk);
    putU32(payload, req.mods);
    putU32(payload, req.phase);
    std::string rep;
    if (!call(MSG_KEY, payload, MSG_ACK_KEY, rep, timeoutMs)) return false;
    return decodeKeyReply(rep.data(), rep.size(), out);
}

bool PipeClient::pick(uint32_t index, KeyReply& out, int timeoutMs) {
    std::string payload;
    putU32(payload, index);
    std::string rep;
    if (!call(MSG_PICK, payload, MSG_ACK_KEY, rep, timeoutMs)) return false;
    return decodeKeyReply(rep.data(), rep.size(), out);
}

bool PipeClient::focus(bool gained, KeyReply* out) {
    std::string payload;
    putU32(payload, gained ? 1u : 0u);
    std::string rep;
    // 失焦时引擎会顺手清掉编码，这个状态必须回传给壳 —— 否则壳还记着
    // 「当前编码 dd」，界面上就会出现「失焦了、按个退格候选窗又冒出来」的怪象。
    if (!call(MSG_FOCUS, payload, MSG_ACK_KEY, rep, 200)) return false;
    if (out) return decodeKeyReply(rep.data(), rep.size(), *out);
    return true;
}

// ==================== 服务端 ====================
bool PipeServer::start() {
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    running_ = (stopEvent_ != nullptr);
    return running_;
}

void PipeServer::stop() {
    running_ = false;
    if (stopEvent_) {
        SetEvent(stopEvent_);
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
}

HANDLE PipeServer::accept() {
    if (!running_) return INVALID_HANDLE_VALUE;

    HANDLE h = CreateNamedPipeW(kPipeName, PIPE_ACCESS_DUPLEX,
                                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                PIPE_UNLIMITED_INSTANCES,
                                64 * 1024, 64 * 1024, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return INVALID_HANDLE_VALUE;

    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    BOOL connected = ConnectNamedPipe(h, &ov);
    if (!connected && GetLastError() == ERROR_PIPE_CONNECTED) connected = TRUE;
    if (!connected && GetLastError() == ERROR_IO_PENDING) {
        HANDLE waits[2] = { ov.hEvent, stopEvent_ };
        DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        if (w == WAIT_OBJECT_0) connected = TRUE;
        else { CancelIo(h); connected = FALSE; }
    }
    if (ov.hEvent) CloseHandle(ov.hEvent);
    if (!connected) { CloseHandle(h); h = INVALID_HANDLE_VALUE; }
    return h;
}
}
