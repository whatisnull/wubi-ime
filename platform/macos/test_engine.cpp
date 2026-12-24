// 引擎逻辑的 macOS 冒烟测试：验证「词库加载 + 按键状态机 + 候选排序」在
// macOS 上的行为与 Windows 版一致。不涉及任何 UI，纯命令行。
//
// 用法：./test_engine <仓库根目录>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core.h"

static const char* phaseName(uint32_t p) {
    return p == wubi_ipc::PHASE_TEST ? "TEST" : (p == wubi_ipc::PHASE_DOWN ? "DOWN" : "UP");
}

// 模拟一次完整按键：先 TEST 判是否接管，再 DOWN 执行
static bool press(InputCore& core, uint32_t vk, wubi_ipc::KeyReply& out) {
    wubi_ipc::KeyRequest req;
    req.vk    = vk;
    req.mods  = 0;
    req.phase = wubi_ipc::PHASE_TEST;
    wubi_ipc::KeyReply t;
    core.handleKey(req, t);
    const bool eaten = t.eaten != 0;
    req.phase = wubi_ipc::PHASE_DOWN;
    core.handleKey(req, out);
    return eaten;
}

static void dump(const wubi_ipc::KeyReply& r, const char* tag) {
    const std::string code = wideToUtf8(r.code);
    const std::string pre  = wideToUtf8(r.preedit);
    const std::string cmt  = wideToUtf8(r.commit);
    std::printf("  [%s] eaten=%u show=%u code=\"%s\" preedit=\"%s\" commit=\"%s\" cands=%zu",
                tag, r.eaten, r.showCand, code.c_str(), pre.c_str(), cmt.c_str(),
                r.candidates.size());
    if (!r.candidates.empty()) {
        std::printf("  前 8:");
        for (size_t i = 0; i < r.candidates.size() && i < 8; ++i)
            std::printf(" %s", wideToUtf8(r.candidates[i]).c_str());
    }
    std::printf("\n");
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "用法: %s <仓库根目录>\n", argv[0]);
        return 2;
    }
    const std::wstring dataDir = utf8ToWide(argv[1]);

    InputCore core;
    const unsigned long long t0 = GetTickCount64();
    const bool ok = core.init(dataDir, nullptr);
    const unsigned long long t1 = GetTickCount64();
    std::printf("init: %s, 词库条目=%zu, 耗时=%llu ms\n",
                ok ? "OK" : "FAILED", core.dictEntries(), t1 - t0);

    if (!ok) return 1;

    // ---- 用例 1：vbg = 好（二级简码），空格上屏 ----
    std::printf("\n[用例1] 输入 V B G，然后空格\n");
    const uint32_t keys1[] = { 'V', 'B', 'G' };
    for (uint32_t k : keys1) {
        wubi_ipc::KeyReply r;
        const bool eaten = press(core, k, r);
        std::printf("  按 %c → eaten=%d\n", (char)k, eaten ? 1 : 0);
        dump(r, phaseName(wubi_ipc::PHASE_DOWN));
    }
    {
        wubi_ipc::KeyReply r;
        press(core, VK_SPACE, r);
        dump(r, "空格");
        if (r.commit.empty()) {
            std::printf("  !! 失败：空格没有上屏任何文字\n");
            return 1;
        }
    }

    // ---- 用例 2：wqiy = 你（全码） ----
    std::printf("\n[用例2] 输入 W Q I Y\n");
    for (uint32_t k : { 'W', 'Q', 'I', 'Y' }) {
        wubi_ipc::KeyReply r;
        press(core, k, r);
        dump(r, "键");
    }
    {
        wubi_ipc::KeyReply r;
        press(core, VK_SPACE, r);
        dump(r, "空格");
    }

    // ---- 用例 3：标点直出（逗号 → 中文逗号） ----
    std::printf("\n[用例3] 直接按逗号\n");
    {
        wubi_ipc::KeyReply r;
        press(core, VK_OEM_COMMA, r);
        dump(r, "逗号");
    }

    // ---- 用例 4：编码中 Backspace 逐码回退 ----
    std::printf("\n[用例4] 输入 A A 后按退格\n");
    for (uint32_t k : { 'A', 'A' }) {
        wubi_ipc::KeyReply r;
        press(core, k, r);
        dump(r, "键");
    }
    {
        wubi_ipc::KeyReply r;
        press(core, VK_BACK, r);
        dump(r, "退格");
    }

    // ---- 用例 5：Escape 取消 ----
    {
        wubi_ipc::KeyReply r;
        press(core, VK_ESCAPE, r);
        dump(r, "Esc");
    }

    // ---- 用例 6：不存在的编码（z 开头反查/无候选） ----
    std::printf("\n[用例6] 输入 Z（z 键行为）\n");
    {
        wubi_ipc::KeyReply r;
        press(core, 'Z', r);
        dump(r, "Z");
        wubi_ipc::KeyReply r2;
        press(core, VK_ESCAPE, r2);
    }

    std::printf("\n===== 冒烟测试结束 =====\n");
    return 0;
}
