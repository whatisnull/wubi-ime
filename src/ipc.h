#pragma once
// 五笔引擎 IPC：命名管道 + 定长头 + 变长负载（UTF-16）
// 壳(WubiIME.dll) 与 引擎(WubiEngine.exe) 共用本协议。
#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>

namespace wubi_ipc {

constexpr uint32_t kProtoVersion = 1;
// HELLO 请求在 proto 之后可选附带的能力位：旧版壳只发 proto，
// 引擎识别到没有能力位时按旧壳的 200 条候选上限回包。
constexpr uint32_t kClientCapLargeReply = 1u << 0;
constexpr wchar_t  kPipeName[]   = L"\\\\.\\pipe\\WubiEngine_v1";
constexpr wchar_t  kEngineExe[]  = L"WubiEngine.exe";

enum MsgType : uint32_t {
    MSG_HELLO     = 1,   // c->s {u32 proto}
    MSG_KEY       = 2,   // c->s {u32 vk, u32 mods, u32 phase}
    MSG_FOCUS     = 3,   // c->s {u32 gained}
    MSG_PING      = 4,
    MSG_PICK      = 5,   // c->s {u32 index} 鼠标点选候选
    MSG_ACK_HELLO = 101, // s->c {u32 proto, u32 dictEntries}
    MSG_ACK_KEY   = 102, // s->c KeyReply
    MSG_ACK_PONG  = 103,
};

enum ModBits : uint32_t { kModShift = 1, kModCtrl = 2, kModAlt = 4, kModWin = 8, kModCaps = 16 };
enum KeyPhase : uint32_t { PHASE_TEST = 0, PHASE_DOWN = 1, PHASE_UP = 2 };

struct KeyRequest {
    uint32_t vk    = 0;
    uint32_t mods  = 0;
    uint32_t phase = PHASE_DOWN;
};

// 引擎对一次按键的裁决 + 壳需要执行的渲染/提交动作
struct KeyReply {
    uint32_t eaten         = 0;  // 1=输入法接管该键
    uint32_t cancelPreedit = 0;  // 1=撤掉内嵌预编辑
    uint32_t showCand      = 0;  // 1=显示候选窗（内容见 candidates）
    uint32_t selIndex      = 0;  // 候选高亮（全局下标）
    uint32_t pageStart     = 0;  // 当前页起始下标
    uint32_t setConversion = 0;  // 1=需要把 zhMode 写入系统转换模式隔间
    uint32_t zhMode        = 1;
    std::wstring              commit;      // 需要上屏的文本
    std::wstring              preedit;     // 内嵌预编辑（编码串）
    std::vector<std::wstring> candidates;  // 当前页可见候选
    std::wstring              code;        // 完整编码（候选窗标题用）
};

// ---------- 序列化 ----------
void putU32(std::string& b, uint32_t v);
void putWStr(std::string& b, const std::wstring& s);

class Reader {
public:
    Reader(const char* p, size_t n) : p_(p), n_(n) {}
    bool u32(uint32_t& v);
    bool wstr(std::wstring& s);
    bool eof() const { return off_ >= n_; }
private:
    const char* p_;
    size_t n_;
    size_t off_ = 0;
};

std::string encodeKeyReply(const KeyReply& r);
bool        decodeKeyReply(const char* p, size_t n, KeyReply& r);

// ---------- 客户端（壳使用） ----------
class PipeClient {
public:
    ~PipeClient() { disconnect(); }

    bool connect(int timeoutMs = 1500);   // 必要时拉起引擎进程后重连
    void disconnect();
    bool alive() const { return pipe_ != INVALID_HANDLE_VALUE; }

    bool call(uint32_t type, const std::string& payload, uint32_t expectAck,
              std::string& reply, int timeoutMs = 500);

    // 高层封装
    bool hello(uint32_t* dictEntries);
    bool key(const KeyRequest& req, KeyReply& out, int timeoutMs = 500);
    bool pick(uint32_t index, KeyReply& out, int timeoutMs = 500);
    bool focus(bool gained, KeyReply* out = nullptr);

private:
    bool launchEngine();
    bool writeAll(const void* p, size_t n);
    bool readAll(void* p, size_t n);

    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    uint32_t seq_ = 0;
};

// ---------- 服务端（引擎使用） ----------
class PipeServer {
public:
    bool start();
    void stop();
    // 阻塞等待一个客户端；返回 INVALID_HANDLE_VALUE 表示已停止
    HANDLE accept();
private:
    HANDLE stopEvent_ = nullptr;
    bool   running_   = false;
};
}
