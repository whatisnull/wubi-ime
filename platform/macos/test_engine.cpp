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

    // ---- 用例 7：Shift 单击切中英（macOS 上 Shift 走 flagsChanged，直接折算成 DOWN/UP）----
    // 这一条对应「切到本输入法后按 Shift 切不回英文」：macOS 壳必须实现 recognizedEvents
    // 才会收到 flagsChanged；引擎这侧的状态机用 DOWN/UP 两段验证。
    std::printf("\n[用例7] Shift 单击切英文，再单击切回中文\n");
    {
        int fail = 0;
        wubi_ipc::KeyRequest q;
        q.vk = VK_LSHIFT;
        q.mods = 0;
        q.phase = wubi_ipc::PHASE_DOWN;
        wubi_ipc::KeyReply r1;
        core.handleKey(q, r1);
        q.phase = wubi_ipc::PHASE_UP;
        wubi_ipc::KeyReply r2;
        core.handleKey(q, r2);
        const bool toEn = (r2.setConversion == 1 && r2.zhMode == 0);
        std::printf("  单击 Shift → setConversion=%u zhMode=%u (%s)\n",
                    r2.setConversion, r2.zhMode, toEn ? "切到英文 OK" : "!! 没切到英文");
        if (!toEn) fail++;

        wubi_ipc::KeyReply r3;
        const bool eatenEn = press(core, 'A', r3);
        std::printf("  英文态按 A → eaten=%d (%s)\n", eatenEn ? 1 : 0,
                    eatenEn ? "!! 应放行给应用" : "放行 OK");
        if (eatenEn) fail++;

        q.phase = wubi_ipc::PHASE_DOWN;
        wubi_ipc::KeyReply r4;
        core.handleKey(q, r4);
        q.phase = wubi_ipc::PHASE_UP;
        wubi_ipc::KeyReply r5;
        core.handleKey(q, r5);
        const bool backZh = (r5.setConversion == 1 && r5.zhMode == 1);
        std::printf("  再单击 Shift → setConversion=%u zhMode=%u (%s)\n",
                    r5.setConversion, r5.zhMode, backZh ? "切回中文 OK" : "!! 没切回中文");
        if (!backZh) fail++;

        wubi_ipc::KeyReply r6;
        const bool eatenZh = press(core, 'A', r6);
        std::printf("  中文态按 A → eaten=%d (%s)\n", eatenZh ? 1 : 0,
                    eatenZh ? "接管 OK" : "!! 应接管");
        if (!eatenZh) fail++;
        wubi_ipc::KeyReply r7;
        press(core, VK_ESCAPE, r7);

        // Shift+字母（大写）不能误切中英
        q.phase = wubi_ipc::PHASE_DOWN;
        wubi_ipc::KeyReply s1;
        core.handleKey(q, s1);
        wubi_ipc::KeyReply a1;
        wubi_ipc::KeyRequest lk;
        lk.vk = 'A'; lk.mods = wubi_ipc::kModShift; lk.phase = wubi_ipc::PHASE_TEST;
        core.handleKey(lk, a1);
        q.phase = wubi_ipc::PHASE_UP;
        wubi_ipc::KeyReply s2;
        core.handleKey(q, s2);
        const bool keepZh = (s2.setConversion == 0 && s2.zhMode == 1);
        std::printf("  Shift+A 后抬起 → setConversion=%u zhMode=%u (%s)\n",
                    s2.setConversion, s2.zhMode, keepZh ? "未误切 OK" : "!! 误切了中英");
        if (!keepZh) fail++;

        if (fail) {
            std::printf("  !! 用例7 失败 %d 项\n", fail);
            return 1;
        }
    }

    // ---- 用例 8：编码中单击 Shift，当前编码原样上屏并切英文 ----
    std::printf("\n[用例8] 打 ghdh 时单击 Shift，应直接落成 ghdh 并切英文\n");
    {
        int fail = 0;
        wubi_ipc::KeyReply r;
        press(core, VK_ESCAPE, r);   // 清掉前面可能残留的编码
        for (uint32_t k : { 'G', 'H', 'D', 'H' }) {
            wubi_ipc::KeyReply kk;
            press(core, k, kk);
        }
        wubi_ipc::KeyRequest q;
        q.vk = VK_LSHIFT;
        q.mods = 0;
        q.phase = wubi_ipc::PHASE_DOWN;
        wubi_ipc::KeyReply r1;
        core.handleKey(q, r1);
        q.phase = wubi_ipc::PHASE_UP;
        wubi_ipc::KeyReply r2;
        core.handleKey(q, r2);
        const bool landed = (r2.commit == L"ghdh");
        const bool toEn = (r2.setConversion == 1 && r2.zhMode == 0);
        std::printf("  Shift 上屏 → commit=%ls setConversion=%u zhMode=%u (%s)\n",
                    r2.commit.c_str(), r2.setConversion, r2.zhMode,
                    (landed && toEn) ? "OK" : "!! 失败");
        if (!landed || !toEn) fail++;

        wubi_ipc::KeyReply r3;
        const bool eatenEn = press(core, 'A', r3);
        std::printf("  之后英文态按 A → eaten=%d (%s)\n", eatenEn ? 1 : 0,
                    eatenEn ? "!! 应放行" : "放行 OK");
        if (eatenEn) fail++;

        // 再按一次 Shift 应回到中文，而不是继续停在英文
        wubi_ipc::KeyReply r4;
        q.phase = wubi_ipc::PHASE_DOWN;
        core.handleKey(q, r4);
        q.phase = wubi_ipc::PHASE_UP;
        wubi_ipc::KeyReply r5;
        core.handleKey(q, r5);
        std::printf("  再单击 Shift → zhMode=%u (%s)\n", r5.zhMode,
                    (r5.zhMode == 1) ? "回到中文 OK" : "!! 没回中文");
        if (r5.zhMode != 1) fail++;
        if (fail) {
            std::printf("  !! 用例8 失败 %d 项\n", fail);
            return 1;
        }
    }

    std::printf("\n===== 冒烟测试结束 =====\n");
    return 0;
}
