// 引擎逻辑的 macOS 冒烟测试：验证「词库加载 + 按键状态机 + 候选排序」在
// macOS 上的行为与 Windows 版一致。不涉及任何 UI，纯命令行。
//
// 用法：./test_engine <仓库根目录>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core.h"
#include "settings.h"
#include <unistd.h>
#include <sys/stat.h>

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

    // ---- 用例 9：五笔拼音混输（设置 input_mode=mixed） ----
    std::printf("\n[用例9] 混输模式：全拼/简拼/多段组合/全简混合/第5码不自动上屏\n");
    {
        char tmpl[] = "/tmp/wubi_test_home_XXXXXX";
        char* home = mkdtemp(tmpl);
        if (!home) { std::printf("  !! 无法创建临时 HOME\n"); return 1; }
        setenv("WUBI_HOME", home, 1);
        UiSettings us;
        us.inputMode = 1;   // mixed
        saveUiSettings(userSettingsPath(), us);

        InputCore pc;
        if (!pc.init(dataDir, nullptr)) { std::printf("  !! 混输 init 失败\n"); return 1; }
        int fail = 0;

        auto typeStr = [&](const char* s, wubi_ipc::KeyReply& last) {
            for (const char* p = s; *p; ++p) {
                wubi_ipc::KeyReply r;
                press(pc, (uint32_t)(*p - 'a' + 'A'), r);
                last = r;
            }
        };
        auto expectTop = [&](const char* code, const wchar_t* want) {
            wubi_ipc::KeyReply r;
            press(pc, VK_ESCAPE, r);
            typeStr(code, r);
            const std::wstring top = r.candidates.empty() ? L"" : r.candidates[0];
            const bool ok = (!r.candidates.empty() && top == want);
            std::printf("  %-12s -> top=%s n=%zu (%s)\n", code,
                        wideToUtf8(top.empty() ? L"(empty)" : top).c_str(), r.candidates.size(),
                        ok ? "OK" : "!! BAD");
            if (!ok) fail++;
            wubi_ipc::KeyReply sp;
            press(pc, VK_SPACE, sp);
            if (sp.commit != want) {
                std::printf("     !! space commit=%s want=%s\n",
                            wideToUtf8(sp.commit).c_str(), wideToUtf8(want).c_str());
                fail++;
            }
            return 0;
        };

        expectTop("nihao", L"你好");
        expectTop("zhongguo", L"中国");
        // 混输五笔优先：只要当前码是完整五笔码，五笔候选必须排在拼音前面
        expectTop("nh", L"收");
        expectTop("shrf", L"相持");
        expectTop("sruf", L"棉兰");
        // 没有完整五笔码或第 5 码退出五笔后，仍正常走拼音
        expectTop("zg", L"中国");
        expectTop("nhzg", L"你好中国");
        expectTop("shruf", L"输入法");
        expectTop("shrfa", L"输入法");
        expectTop("woxiangxuehao", L"我想学好");

        // 第 5 码：混输里不能四码自动上屏（wqiy 是五笔「你」，再打 n 应只留缓冲）
        { wubi_ipc::KeyReply esc; press(pc, VK_ESCAPE, esc); }
        {
            wubi_ipc::KeyReply r;
            for (uint32_t k : { 'W', 'Q', 'I', 'Y' }) {
                wubi_ipc::KeyReply t;
                press(pc, k, t);
                r = t;
            }
            // 混输下 4 码同时命中五笔整码与拼音：常见五笔整码（wqiy=你）应排第一，
            // 且 4 码不自动上屏，继续按第 5 码只保留缓冲、也不自动上屏。
            const bool wubiTop = (!r.candidates.empty() && r.candidates[0] == L"你");
            wubi_ipc::KeyReply r5;
            press(pc, 'N', r5);
            const bool noCommit = r5.commit.empty();
            const bool kept = (r5.code == L"wqiyn");
            std::printf("  wqiy top=%s; +n commit=%s code=%s (%s)\n",
                        wideToUtf8(r.candidates.empty() ? L"" : r.candidates[0]).c_str(),
                        wideToUtf8(r5.commit).c_str(), wideToUtf8(r5.code).c_str(),
                        (wubiTop && noCommit && kept) ? "OK" : "!! BAD");
            if (!wubiTop || !noCommit || !kept) fail++;
            press(pc, VK_ESCAPE, r5);
        }

        // 大小写 Shift 在混输里：编码中 Shift 仍应原样上屏并切英文
        {
            wubi_ipc::KeyReply r;
            typeStr("abc", r);
            wubi_ipc::KeyRequest q; q.vk = VK_LSHIFT; q.mods = 0; q.phase = wubi_ipc::PHASE_DOWN;
            wubi_ipc::KeyReply a, b;
            pc.handleKey(q, a);
            q.phase = wubi_ipc::PHASE_UP;
            pc.handleKey(q, b);
            const bool ok = (b.commit == L"abc" && b.setConversion == 1 && b.zhMode == 0);
            std::printf("  mixed Shift commit=%s zhMode=%u (%s)\n",
                        wideToUtf8(b.commit).c_str(), b.zhMode, ok ? "OK" : "!! BAD");
            if (!ok) fail++;
            // 切回中文
            q.phase = wubi_ipc::PHASE_DOWN; pc.handleKey(q, a);
            q.phase = wubi_ipc::PHASE_UP;   pc.handleKey(q, b);
        }

        if (fail) { std::printf("  !! 用例9 失败 %d 项\n", fail); return 1; }
    }

    // ---- 用例 10：纯拼音模式（不查五笔） ----
    std::printf("\n[用例10] 纯拼音模式\n");
    {
        UiSettings us;
        us.inputMode = 2;
        saveUiSettings(userSettingsPath(), us);
        InputCore pc;
        if (!pc.init(dataDir, nullptr)) { std::printf("  !! 纯拼音 init 失败\n"); return 1; }
        int fail = 0;
        auto typeThenSpace = [&](const char* code, const wchar_t* want) {
            wubi_ipc::KeyReply r;
            for (const char* p = code; *p; ++p) {
                wubi_ipc::KeyReply t;
                press(pc, (uint32_t)(*p - 'a' + 'A'), t);
                r = t;
            }
            const std::wstring top = r.candidates.empty() ? L"" : r.candidates[0];
            wubi_ipc::KeyReply sp;
            press(pc, VK_SPACE, sp);
            const bool ok = (top == want && sp.commit == want);
            std::printf("  %-10s -> top=%s commit=%s (%s)\n", code,
                        wideToUtf8(top).c_str(), wideToUtf8(sp.commit).c_str(), ok ? "OK" : "!! BAD");
            if (!ok) fail++;
        };
        typeThenSpace("nihao", L"你好");
        typeThenSpace("zhongguo", L"中国");
        typeThenSpace("nhzg", L"你好中国");

        // 五笔一码 vbg 在纯拼音里不应给出「好」（无拼音候选时保留缓冲，空格落原字母）
        wubi_ipc::KeyReply r;
        for (uint32_t k : { 'V', 'B', 'G' }) { wubi_ipc::KeyReply t; press(pc, k, t); r = t; }
        bool hasHao = false;
        for (const auto& c : r.candidates) if (c == L"好") hasHao = true;
        std::printf("  vbg cands=%zu hasWubiHao=%d (%s)\n", r.candidates.size(),
                    hasHao ? 1 : 0, hasHao ? "!! BAD" : "OK");
        if (hasHao) fail++;
        wubi_ipc::KeyReply sp;
        press(pc, VK_SPACE, sp);
        const bool rawLanded = (sp.commit == L"vbg");
        std::printf("  vbg space commit=%s (%s)\n", wideToUtf8(sp.commit).c_str(), rawLanded ? "OK" : "!! BAD");
        if (!rawLanded) fail++;
        if (fail) { std::printf("  !! 用例10 失败 %d 项\n", fail); return 1; }
    }

    // ---- 用例 11：拼音词库缺失时自动回退纯五笔 ----
    std::printf("\n[用例11] 拼音词库缺失 → 回退纯五笔\n");
    {
        // 构造只有 wubi86.txt 的临时 data 目录
        char dtmp[] = "/tmp/wubi_test_data_XXXXXX";
        char* dhome = mkdtemp(dtmp);
        if (!dhome) { std::printf("  !! 无法创建临时 data 目录\n"); return 1; }
        std::string dataPath = dhome;
        std::string cmd = "mkdir -p '" + dataPath + "/data' && cp '" + wideToUtf8(dataDir) +
                          "/data/wubi86.txt' '" + dataPath + "/data/wubi86.txt'";
        if (system(cmd.c_str()) != 0) { std::printf("  !! 复制五笔词库失败\n"); return 1; }
        UiSettings us;
        us.inputMode = 2;   // 纯拼音，但缺 pinyin86.txt
        saveUiSettings(userSettingsPath(), us);
        InputCore pc;
        if (!pc.init(utf8ToWide(dataPath), nullptr)) { std::printf("  !! 回退 init 失败\n"); return 1; }
        wubi_ipc::KeyReply r;
        for (uint32_t k : { 'V', 'B', 'G' }) { wubi_ipc::KeyReply t; press(pc, k, t); r = t; }
        const std::wstring top = r.candidates.empty() ? L"" : r.candidates[0];
        wubi_ipc::KeyReply sp;
        press(pc, VK_SPACE, sp);
        const bool ok = (top == L"好" && sp.commit == L"好");
        std::printf("  no-pinyin vbg top=%s commit=%s (%s)\n",
                    wideToUtf8(top).c_str(), wideToUtf8(sp.commit).c_str(), ok ? "OK" : "!! BAD");
        if (!ok) return 1;
    }

    // ---- 用例 12：Shift 按下放行，Ctrl+Shift 不被误吞 / 不误切中英 ----
    // Windows 上 TSF 的 Ctrl+Shift 输入法切换依赖原生 Shift 按下事件；若输入法在
    // OnTestKeyDown 吞掉 Shift，先按 Shift 再按 Ctrl 时系统就切不动输入法。
    std::printf("\n[用例12] Shift 按下放行，Ctrl+Shift 任意顺序都不误切中英\n");
    for (int mode = 0; mode <= 1; ++mode) {
        UiSettings us;
        us.inputMode = mode;   // 0 纯五笔，1 混合
        saveUiSettings(userSettingsPath(), us);
        InputCore pc;
        if (!pc.init(dataDir, nullptr)) { std::printf("  !! mode=%d init 失败\n", mode); return 1; }
        int fail = 0;
        const char* label = mode == 0 ? "纯五笔" : "混合";

        // 先 Shift 后 Ctrl：Shift TEST 必须放行；Ctrl 按下后 Shift 抬起不能切中英
        {
            wubi_ipc::KeyRequest s;
            s.vk = VK_LSHIFT; s.mods = 0; s.phase = wubi_ipc::PHASE_TEST;
            wubi_ipc::KeyReply st;
            pc.handleKey(s, st);
            if (st.eaten) {
                std::printf("  [%s] Shift TEST eaten=1 (!! 应放行)\n", label);
                fail++;
            }
            wubi_ipc::KeyRequest c;
            c.vk = VK_CONTROL; c.mods = wubi_ipc::kModShift; c.phase = wubi_ipc::PHASE_TEST;
            wubi_ipc::KeyReply ct;
            pc.handleKey(c, ct);
            s.phase = wubi_ipc::PHASE_UP;
            s.mods = wubi_ipc::kModCtrl;
            wubi_ipc::KeyReply su;
            pc.handleKey(s, su);
            if (su.setConversion != 0 || su.zhMode != 1) {
                std::printf("  [%s] 先 Shift 后 Ctrl → setConversion=%u zhMode=%u (!! 误切)\n",
                            label, su.setConversion, su.zhMode);
                fail++;
            }
        }

        // 先 Ctrl 后 Shift，且先松 Ctrl 再松 Shift：仍不能切中英
        {
            wubi_ipc::KeyRequest c;
            c.vk = VK_CONTROL; c.mods = wubi_ipc::kModCtrl; c.phase = wubi_ipc::PHASE_TEST;
            wubi_ipc::KeyReply ct;
            pc.handleKey(c, ct);
            wubi_ipc::KeyRequest s;
            s.vk = VK_LSHIFT; s.mods = wubi_ipc::kModCtrl; s.phase = wubi_ipc::PHASE_TEST;
            wubi_ipc::KeyReply st;
            pc.handleKey(s, st);
            if (st.eaten) {
                std::printf("  [%s] Ctrl 已按下时 Shift TEST eaten=1 (!! 应放行)\n", label);
                fail++;
            }
            s.phase = wubi_ipc::PHASE_UP; s.mods = 0;
            wubi_ipc::KeyReply su;
            pc.handleKey(s, su);
            if (su.setConversion != 0 || su.zhMode != 1) {
                std::printf("  [%s] 先 Ctrl 后 Shift → setConversion=%u zhMode=%u (!! 误切)\n",
                            label, su.setConversion, su.zhMode);
                fail++;
            }
        }

        // 单独单击 Shift：按下放行，抬起仍应切到英文；再次单击切回中文
        {
            wubi_ipc::KeyRequest s;
            s.vk = VK_LSHIFT; s.mods = 0; s.phase = wubi_ipc::PHASE_TEST;
            wubi_ipc::KeyReply st;
            pc.handleKey(s, st);
            if (st.eaten) fail++;
            s.phase = wubi_ipc::PHASE_UP;
            wubi_ipc::KeyReply su;
            pc.handleKey(s, su);
            const bool toEn = (su.setConversion == 1 && su.zhMode == 0);
            std::printf("  [%s] 单击 Shift → 放行=%d setConversion=%u zhMode=%u (%s)\n",
                        label, st.eaten ? 1 : 0, su.setConversion, su.zhMode,
                        toEn ? "OK" : "!! BAD");
            if (!toEn) fail++;
            s.phase = wubi_ipc::PHASE_TEST;
            wubi_ipc::KeyReply st2;
            pc.handleKey(s, st2);
            if (st2.eaten) fail++;
            s.phase = wubi_ipc::PHASE_UP;
            wubi_ipc::KeyReply su2;
            pc.handleKey(s, su2);
            const bool backZh = (su2.setConversion == 1 && su2.zhMode == 1);
            if (!backZh) fail++;
            std::printf("  [%s] 再单击 Shift → zhMode=%u (%s)\n", label, su2.zhMode,
                        backZh ? "切回中文 OK" : "!! BAD");
        }

        // 切换输入法时 TSF 会 Deactivate 再 Activate，新连接对应全新 InputCore；
        // 系统残留的 Shift 抬起（没有本次 Shift 按下）不能被当成单击 Shift 切英文。
        {
            InputCore fresh;
            if (!fresh.init(dataDir, nullptr)) {
                std::printf("  !! 用例12(%s) fresh init 失败\n", label);
                return 1;
            }
            wubi_ipc::KeyRequest s;
            s.vk = VK_LSHIFT; s.mods = 0; s.phase = wubi_ipc::PHASE_UP;
            wubi_ipc::KeyReply su;
            fresh.handleKey(s, su);
            const bool keptZh = (su.setConversion == 0 && su.zhMode == 1);
            std::printf("  [%s] 孤立 Shift 抬起 → setConversion=%u zhMode=%u (%s)\n",
                        label, su.setConversion, su.zhMode,
                        keptZh ? "保持中文 OK" : "!! BAD");
            if (!keptZh) fail++;
            s.phase = wubi_ipc::PHASE_TEST;
            wubi_ipc::KeyReply st;
            fresh.handleKey(s, st);
            s.phase = wubi_ipc::PHASE_UP;
            wubi_ipc::KeyReply su2;
            fresh.handleKey(s, su2);
            const bool singleOk = (st.eaten == 0 && su2.setConversion == 1 && su2.zhMode == 0);
            std::printf("  [%s] 之后正常单击 Shift → eaten=%u zhMode=%u (%s)\n",
                        label, st.eaten, su2.zhMode, singleOk ? "OK" : "!! BAD");
            if (!singleOk) fail++;
        }

        if (fail) {
            std::printf("  !! 用例12(%s) 失败 %d 项\n", label, fail);
            return 1;
        }
    }

    // ---- 用例 13：拼音/混输选词后，再次输入同码应前移 ----
    std::printf("\n[用例13] 拼音/混输选词后学习排序\n");
    for (int mode : {1, 2}) {
        const char* label = mode == 1 ? "混合" : "纯拼音";
        char tmpl[] = "/tmp/wubi_test_learn_XXXXXX";
        char* home = mkdtemp(tmpl);
        if (!home) { std::printf("  !! 无法创建临时 HOME\n"); return 1; }
        setenv("WUBI_HOME", home, 1);
        UiSettings us;
        us.inputMode = mode;
        saveUiSettings(userSettingsPath(), us);

        InputCore pc;
        if (!pc.init(dataDir, nullptr)) {
            std::printf("  !! 用例13(%s) init 失败\n", label);
            return 1;
        }
        auto typeAndFind = [&](const wchar_t* want) -> std::pair<int, size_t> {
            wubi_ipc::KeyReply r;
            for (uint32_t k : { 'S', 'Y', 'S' }) {
                wubi_ipc::KeyReply t;
                press(pc, k, t);
                r = t;
            }
            int idx = -1;
            for (size_t i = 0; i < r.candidates.size(); ++i) {
                if (r.candidates[i] == want) { idx = (int)i; break; }
            }
            return { idx, r.candidates.size() };
        };

        auto [before, total] = typeAndFind(L"试一试");
        std::printf("  [%s] 选择前 试一试 位置=%d/%zu (%s)\n", label, before + 1, total,
                    before > 0 ? "OK" : "!! BAD");
        int fail = 0;
        if (before <= 0) fail++;
        if (before >= 0) {
            wubi_ipc::KeyReply picked;
            pc.pick(before, picked);
            const bool committed = (picked.commit == L"试一试");
            auto [after, total2] = typeAndFind(L"试一试");
            const bool movedTop = (after == 0);
            std::printf("  [%s] 上屏=试一试:%d 再次输入位置=%d/%zu (%s)\n", label,
                        committed ? 1 : 0, after + 1, total2,
                        (committed && movedTop) ? "移到首位 OK" : "!! BAD");
            if (!committed || !movedTop) fail++;
        }
        if (fail) { std::printf("  !! 用例13(%s) 失败 %d 项\n", label, fail); return 1; }
    }

    std::printf("\n===== 冒烟测试结束 =====\n");
    return 0;
}
