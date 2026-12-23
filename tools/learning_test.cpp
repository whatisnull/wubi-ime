// 核心逻辑单元测试：词组编码合成、点击调权、自造新词合并排序、user.dict 读写/目录创建
// 用法: learning_test.exe [wubi86.txt 路径]
#include "../src/common.h"
#include "../src/dict.h"
#include "../src/learner.h"
#include "../src/ranker.h"
#include "../src/discovery.h"
#include <cstdio>
#include <cmath>
#include <string>
#include <vector>

static int g_pass = 0, g_fail = 0;

static std::string u8(const std::wstring& w) { return wideToUtf8(w); }

static void check(const char* name, bool ok, const std::string& detail = "") {
    if (ok) ++g_pass; else ++g_fail;
    printf("[%s] %s%s%s\n", ok ? "OK" : "FAIL", name,
           detail.empty() ? "" : "  | ", detail.c_str());
}

static int findRank(const std::vector<RankedCandidate>& v, const std::wstring& w) {
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].word == w) return (int)i;
    return -1;
}

static std::string dump(const std::vector<RankedCandidate>& v, int n = 6) {
    std::string s;
    for (int i = 0; i < (int)v.size() && i < n; ++i) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%s(%.2f%s) ", u8(v[i].word).c_str(), v[i].score,
                 v[i].custom ? "*" : "");
        s += buf;
    }
    return s;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::wstring dictPath = (argc > 1) ? utf8ToWide(argv[1]) : L"data/wubi86.txt";

    // ---------- 1. 词库加载与词组编码 ----------
    Dictionary dict;
    bool loaded = dict.load(dictPath);
    check("load wubi86 dict", loaded, "entries=" + std::to_string(dict.size()));
    if (!loaded) return 1;

    check("singleCode(中)=khk", dict.singleCode(L'中') == "khk");
    check("singleCode(国)=lgyi", dict.singleCode(L'国') == "lgyi");
    check("singleCode(人)=wwww", dict.singleCode(L'人') == "wwww");
    check("phraseCode(中国)=khlg", dict.phraseCode(L"中国") == "khlg",
          dict.phraseCode(L"中国"));
    check("phraseCode(中国人)=klww", dict.phraseCode(L"中国人") == "klww",
          dict.phraseCode(L"中国人"));
    check("phraseCode(中国人民)=klwn", dict.phraseCode(L"中国人民") == "klwn",
          dict.phraseCode(L"中国人民"));
    check("phraseCode(碳氢)=dmrn", dict.phraseCode(L"碳氢") == "dmrn",
          dict.phraseCode(L"碳氢"));
    check("hasWord(中国)=true", dict.hasWord(L"中国"));
    check("hasWord(碳氢)=false", !dict.hasWord(L"碳氢"));

    // ---------- 2. 点击调权：选一次即提升，多次选择稳定靠前 ----------
    {
        Learner lr;
        auto before = rankCandidates(dict, lr, "a");
        check("rank a before: 工 first", before.size() >= 2 && before[0].word == L"工" &&
              before[1].word == L"戈", dump(before));

        lr.observe("a", L"戈");
        auto after1 = rankCandidates(dict, lr, "a");
        check("observe(戈) once -> 戈 first", after1[0].word == L"戈", dump(after1));
        check("调权后 戈 score > 工 score", after1[0].score > after1[1].score,
              "戈=" + std::to_string(after1[0].score) + " 工=" + std::to_string(after1[1].score));

        lr.observe("a", L"工");
        auto after2 = rankCandidates(dict, lr, "a");
        check("observe(工) once -> 工 back first", after2[0].word == L"工", dump(after2));

        for (int i = 0; i < 3; ++i) lr.observe("a", L"戈");
        auto afterMany = rankCandidates(dict, lr, "a");
        check("戈 常用(4次) -> 戈 first again", afterMany[0].word == L"戈", dump(afterMany));
        check("戈 commits=4 bonus grows", lr.bonus("a", L"戈") > 18.0,
              "bonus=" + std::to_string(lr.bonus("a", L"戈")));
    }

    // ---------- 3. 自造新词：低初始分 -> 每次选中逐步前移 ----------
    {
        Learner lr;
        // 在已有 3 个候选（中国30/跨国20/跑车10）的 khlg 下加入自造新词“碳氢”
        bool added = lr.addCustomWord("khlg", L"碳氢");
        check("addCustomWord first -> true", added);
        check("addCustomWord duplicate -> false", !lr.addCustomWord("khlg", L"碳氢"));
        check("isCustomWord -> true", lr.isCustomWord("khlg", L"碳氢"));
        check("customCount=1", lr.customCount() == 1);

        auto r0 = rankCandidates(dict, lr, "khlg");
        int idx0 = findRank(r0, L"碳氢");
        check("new word appears in code candidates", idx0 >= 0, dump(r0));
        check("new word starts low (last among 4)", r0.size() == 4 && idx0 == 3, dump(r0));
        check("new word flagged custom", idx0 >= 0 && r0[idx0].custom);
        check("new word initial score=6.00", idx0 >= 0 && std::fabs(r0[idx0].score - 6.0) < 1e-6,
              idx0 >= 0 ? std::to_string(r0[idx0].score) : "");

        int prev = idx0;
        bool neverLowers = true;
        printf("    gradual ranking: ");
        for (int i = 1; i <= 5; ++i) {
            lr.observe("khlg", L"碳氢");
            auto r = rankCandidates(dict, lr, "khlg");
            int idx = findRank(r, L"碳氢");
            printf("#%d -> pos %d (%.2f)  ", i, idx, idx >= 0 ? r[idx].score : -1.0);
            if (idx < 0 || idx > prev) neverLowers = false;
            prev = idx;
        }
        printf("\n");
        check("ranking never moves backwards while selecting", neverLowers);
        auto r5 = rankCandidates(dict, lr, "khlg");
        check("after 5 selections custom word reaches top", findRank(r5, L"碳氢") == 0 && r5[0].custom,
              dump(r5));
        check("no duplicate candidates with same word", [&]() {
            auto r = rankCandidates(dict, lr, "khlg");
            int cnt = 0;
            for (auto& x : r) if (x.word == L"碳氢") ++cnt;
            return cnt == 1;
        }());
    }

    // ---------- 4. user.dict 保存/加载（自动建目录，TSV 可读） ----------
    {
        std::wstring dir = L"tools/_test_user_data";
        std::wstring path = dir + L"/user.dict";
        DeleteFileW(path.c_str());
        RemoveDirectoryW(dir.c_str());

        Learner lr;
        lr.addCustomWord("dmrn", L"碳氢");
        lr.observe("a", L"戈");
        lr.observe("khlg", L"碳氢");
        bool saved = lr.save(path);
        check("save creates missing directory tree", saved &&
              GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES);
        double b1 = lr.bonus("dmrn", L"碳氢");

        // 文本可读性检查
        FILE* f = _wfopen(path.c_str(), L"rb");
        std::string raw;
        if (f) {
            char buf[4096]; size_t n;
            while ((n = fread(buf, 1, sizeof(buf), f)) > 0) raw.append(buf, n);
            fclose(f);
        }
        bool hasHeader = raw.find("# wubi user dict v2") != std::string::npos;
        bool hasRow = raw.find("dmrn\t\xe7\xa2\xb3\xe6\xb0\xa2\t0\t0\t") != std::string::npos &&
                      raw.find("\t1\n") != std::string::npos;
        check("user.dict is readable TSV with custom flag", hasHeader && hasRow);

        Learner l2;
        bool ld = l2.load(path);
        check("reload user.dict", ld);
        check("custom word persisted", l2.isCustomWord("dmrn", L"碳氢") && l2.customCount() == 1);
        check("bonus persisted", std::fabs(l2.bonus("dmrn", L"碳氢") - b1) < 1e-6,
              std::to_string(l2.bonus("dmrn", L"碳氢")) + " vs " + std::to_string(b1));
        check("ranking after reload keeps learned order", [&]() {
            auto r = rankCandidates(dict, l2, "a");
            return !r.empty() && r[0].word == L"戈";
        }());
        check("custom candidate after reload appears at dmrn", findRank(rankCandidates(dict, l2, "dmrn"), L"碳氢") >= 0,
              dump(rankCandidates(dict, l2, "dmrn")));

        DeleteFileW(path.c_str());
        RemoveDirectoryW(dir.c_str());
    }

    // ---------- 5. 新词发现：连续逐字上屏 -> 合成编码 -> 保存 -> 选用调权 ----------
    {
        Learner lr;
        DiscoveryState st;
        std::wstring aw; std::string ac;

        // 逐字输入“碳”“氢”：基础词库没有“碳氢”，应自动记为 dmrn
        bool r1 = recordCommitForDiscovery(st, L"碳", 1000, dict, lr, aw, ac);
        bool r2 = recordCommitForDiscovery(st, L"氢", 2000, dict, lr, aw, ac);
        check("discovery: first char no new word", !r1);
        check("discovery: 碳+氢 -> new word 碳氢 @dmrn", r2 && aw == L"碳氢" && ac == "dmrn",
              u8(aw) + " @ " + ac);
        check("discovery: saved into learner (custom=1)", lr.isCustomWord("dmrn", L"碳氢"));
        auto rk0 = rankCandidates(dict, lr, "dmrn");
        check("discovery: new word visible in dmrn candidates (low rank)",
              findRank(rk0, L"碳氢") == 1 && rk0.size() == 2 && rk0[1].custom, dump(rk0));
        lr.observe("dmrn", L"碳氢");
        auto rk1 = rankCandidates(dict, lr, "dmrn");
        check("discovery: select once -> new word moves to top",
              !rk1.empty() && rk1[0].word == L"碳氢" && rk1[0].custom, dump(rk1));

        // 常见词组合不重复造词（中国/中国人/中国人民 都在词库）
        Learner lr2;
        DiscoveryState st2;
        bool anyAdded = false;
        for (const wchar_t* ch : { L"中", L"国", L"人", L"民" }) {
            if (recordCommitForDiscovery(st2, ch, 1000, dict, lr2, aw, ac)) anyAdded = true;
        }
        check("discovery: existing dict words not re-created", !anyAdded && lr2.customCount() == 0);
        check("discovery: window resets after 4 chars", st2.recent.empty());

        // 间隔超过 6 秒不组词
        Learner lr3;
        DiscoveryState st3;
        recordCommitForDiscovery(st3, L"碳", 1000, dict, lr3, aw, ac);
        bool rGap = recordCommitForDiscovery(st3, L"氢", 8000, dict, lr3, aw, ac);
        check("discovery: gap >6s breaks phrase", !rGap && lr3.customCount() == 0 && st3.recent == L"氢");

        // 多字词/非汉字打断窗口
        Learner lr4;
        DiscoveryState st4;
        recordCommitForDiscovery(st4, L"碳", 1000, dict, lr4, aw, ac);
        bool rMulti = recordCommitForDiscovery(st4, L"中国", 1100, dict, lr4, aw, ac);
        check("discovery: multi-char commit resets window", !rMulti && st4.recent.empty());
        recordCommitForDiscovery(st4, L"碳", 1200, dict, lr4, aw, ac);
        recordCommitForDiscovery(st4, L"氢", 1300, dict, lr4, aw, ac);
        check("discovery: continues after reset (碳氢)", lr4.isCustomWord("dmrn", L"碳氢"));

        // 4 字新词：逐字输入 碳氢燃料 -> 依次发现 碳氢(2)/碳氢燃(3)/碳氢燃料(4)，满 4 字重置
        Learner lr5;
        DiscoveryState st5;
        recordCommitForDiscovery(st5, L"碳", 1000, dict, lr5, aw, ac);
        recordCommitForDiscovery(st5, L"氢", 1100, dict, lr5, aw, ac);
        recordCommitForDiscovery(st5, L"燃", 1200, dict, lr5, aw, ac);
        check("discovery: 3-char word prefix remembered", aw == L"碳氢燃" && ac == dict.phraseCode(L"碳氢燃"),
              u8(aw) + " @ " + ac);
        bool r4 = recordCommitForDiscovery(st5, L"料", 1300, dict, lr5, aw, ac);
        check("discovery: 4-char phrase 碳氢燃料 saved", r4 && aw == L"碳氢燃料" &&
              ac == dict.phraseCode(L"碳氢燃料") && lr5.isCustomWord(ac, L"碳氢燃料"),
              u8(aw) + " @ " + ac);
        check("discovery: state reset after 4-char phrase", st5.recent.empty());
        check("discovery: 2/3/4 custom words all persisted in learner", lr5.customCount() == 3,
              std::to_string(lr5.customCount()));

        resetDiscovery(st);
        check("resetDiscovery clears window", st.recent.empty() && st.lastMs == 0);
    }

    printf("\n=== learning_test: %d passed, %d failed ===\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
