#include "pinyin.h"
#include "settings.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace {

constexpr int kMaxMixedSyllables = 8;
constexpr int kMaxExactBucket    = 160;
constexpr int kMaxTokenLen       = 12;
constexpr int kMaxComboSegs      = 5;
constexpr int kMaxComboKeep      = 12;   // 每个起点保留的组合数


// 拼音排序需要「常用度」：五笔词库里同一词条的权重只有 4~30 这种粗粒度，
// 单看它排序会出现生僻字压过常用字（卧/我同分、相/想不同级）。
// 这里用一张常用汉字顺序表给字本身加权：拼音候选分数 = 各字常用度之和*10 + 词频。
// 它只影响拼音侧排序，不改五笔词库、不改五笔排序。
static const wchar_t* kCommonChars =
    L"的一是了我不人在他有这个上们来到时大地为子中你说生国年着就那和要她出也得里后自以会家可下而过天去能对小多然于心学么之都好看起发当没成只如事把还用第样道想作种开美总从无情己面最女但现前些所同日手又行意动方期它头经长儿回位分爱老因很给名法间斯知世什两次使身者被高已亲其进此话常与活正感见明问力理尔点文几定本公特做外孩相西果走将月十实向声车全信重三机工物气每并别真打太新比才便夫再书部水像眼等体却加电主界门利海受听表德少克代员许先口由死安写性马光白或住难望教命花结乐色更拉东神记处让母父应直字场平报友关放至张认接告入笑内英军候民岁往何度山觉路带万男边风解叫任金快原吃妈变通师立象数四失满战远格士音轻目条呢病始达深完今提求清王化空业思切怎非找片罗钱吗语元喜曾离飞科言干流欢约各即指合反题必该论交终林请医晚制球决传画保读运及则房早院量苦火布品近坐产答星精视五连司巴奇管类未朋且婚台夜青北队久乎越观落尽形影红爸百令周吧识步希亚术留市半热送兴造谈容极随演收首根讲整式取照办强石古华拿计您装似足双妻尼转诉米称丽客南领节衣站黑刻统断福城故历惊脸选包紧争另建维绝树系伤示愿持千史谁准联妇纪基买志静阿诗独复痛消社算义竟确酒需单治卡幸兰念举仅钟怕共毛句息功官待究跟穿室易游程号居考突皮哪费倒价图具刚脑永歌响商礼细专黄块脚味灵改据般破引食仍存众注笔甚某径党族靠馆育哪怀财参议局突兴绿维险传叶讲围双领届游温兰";
int commonCharScore(wchar_t c) {
    static const std::unordered_map<wchar_t, int> table = [] {
        std::unordered_map<wchar_t, int> m;
        const size_t n = std::wcslen(kCommonChars);
        for (size_t i = 0; i < n; ++i) {
            if (!m.count(kCommonChars[i])) m[kCommonChars[i]] = (int)(n - i);
        }
        return m;
    }();
    auto it = table.find(c);
    return it == table.end() ? 0 : it->second;
}

// 常用词优先表：字频之和无法区分「输入法」和「受让方」这类词，真实输入法都有词频表。
// 这里只列最高频的常用词/短语（顺序即优先级），命中时给一个明显高于字频总和的加成；
// 未命中的词仍按字频 + 词频正常排序。它不改变候选是否存在，只影响同码候选顺序。
static const wchar_t* kCommonWords =
    L"我们 你们 他们 她们 中国 什么 怎么 为什么 这个 那个 哪个 这些 那些 现在 时候 时间 今天 明天 昨天 "
    L"知道 觉得 因为 所以 但是 如果 可以 没有 一个 一些 自己 大家 一起 出来 进去 起来 下来 上来 "
    L"过来 回去 回来 开始 结束 完成 进行 方法 方式 情况 结果 原因 意思 感觉 生活 世界 国家 社会 "
    L"公司 电话 手机 电脑 网络 工作 学习 学校 老师 学生 朋友 喜欢 应该 可能 需要 问题 事情 东西 "
    L"地方 这里 那里 哪里 你好 您好 谢谢 对不起 没关系 再见 中国 美国 北京 上海 广州 深圳 输入法 "
    L"五笔 拼音 键盘 汉字 中文 英文 语言 文字 文章 内容 信息 数据 系统 软件 硬件 程序 功能 设置 "
    L"使用 用户 输入 输出 选择 确认 取消 保存 删除 修改 打开 关闭 继续 等待 成功 失败 正确 错误 "
    L"明白 理解 认识 记住 忘记 希望 愿意 同意 反对 支持 帮助 保护 安全 重要 简单 复杂 容易 困难 "
    L"漂亮 好看 好吃 快乐 高兴 开心 幸福 健康 天气 太阳 月亮 星星 空气 我想 你要 他说 她说 学好 学号 "
    L"这个 那个 我们 你们";

int commonWordBoost(const std::wstring& word) {
    static const std::unordered_map<std::wstring, int> table = [] {
        std::unordered_map<std::wstring, int> m;
        std::wstring cur;
        int order = 0;
        auto flush = [&]() {
            if (cur.empty()) return;
            if (!m.count(cur)) m[cur] = order++;
            cur.clear();
        };
        for (const wchar_t* p = kCommonWords; *p; ++p) {
            if (*p == L' ') flush();
            else cur.push_back(*p);
        }
        flush();
        return m;
    }();
    auto it = table.find(word);
    if (it == table.end()) return 0;
    return 60000 - it->second * 100;
}

int pinyinWordScore(const std::wstring& word, int freq) {
    if (word.size() == 1) {
        // 单字：常用字顺序是主要依据，避免同分时生僻字靠字典序排前面
        return commonCharScore(word[0]) * 100 + freq * 10;
    }
    int s = 0;
    for (wchar_t c : word) s += commonCharScore(c);
    s = s * 10 + freq * 4;
    s += commonWordBoost(word);
    // 常用字表/常用词表没覆盖的生僻词至少不要越过常用字
    return s;
}

inline bool isAsciiLower(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s) if (c < 'a' || c > 'z') return false;
    return true;
}


} // namespace

uint64_t fnv1a64File(const std::wstring& path, bool* ok) {
    if (ok) *ok = false;
    std::ifstream in(wideToUtf8(path), std::ios::binary);
    if (!in.is_open()) return 0;
    uint64_t h = 14695981039346656037ULL;
    char buf[65536];
    while (in) {
        in.read(buf, sizeof(buf));
        std::streamsize n = in.gcount();
        for (std::streamsize i = 0; i < n; ++i) {
            // 忽略 CR：同一份词库在 Windows（CRLF）与仓库（LF）下必须得到同一哈希
            if (buf[i] == '\r') continue;
            h ^= (unsigned char)buf[i];
            h *= 1099511628211ULL;
        }
    }
    if (ok) *ok = true;
    return h;
}

bool PinyinLexicon::load(const std::wstring& path) {
    uint64_t sz = 0;
    stamp_ = fileStamp(path, &sz);
    bytes_ = sz;
    if (stamp_ == 0 || sz == 0) return false;

    std::ifstream in(wideToUtf8(path), std::ios::binary);
    if (!in.is_open()) return false;

    std::vector<WordInfo> words;
    std::unordered_map<std::string, std::vector<int>> full;
    std::unordered_map<std::string, std::vector<int>> initial;
    std::unordered_set<std::string> syllables;
    std::vector<std::vector<int>> byLen((kMaxMixedSyllables + 1) * 26);
    size_t rows = 0, headerEntries = 0;
    bool haveHeader = false;
    std::string sourceHash;

    words.reserve(210000);
    full.reserve(300000);
    full.max_load_factor(0.75f);
    initial.reserve(150000);
    initial.max_load_factor(0.75f);

    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (line[0] == '#') {
            if (first) {
                size_t hp = line.find("source_fnv1a64=");
                if (hp != std::string::npos) {
                    std::string h = line.substr(hp + 15, 16);
                    bool allHex = h.size() == 16;
                    for (char c : h) {
                        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                              (c >= 'A' && c <= 'F'))) { allHex = false; break; }
                    }
                    if (allHex) { sourceHash = h; haveHeader = true; }
                }
                size_t ep = line.find("entries=");
                if (ep != std::string::npos) {
                    headerEntries = (size_t)strtoull(line.c_str() + ep + 8, nullptr, 10);
                }
            }
            first = false;
            continue;
        }
        first = false;
        // 文本<TAB>音节(空格分隔)<TAB>权重
        size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string::npos) continue;
        ++rows;

        std::string pys = line.substr(t1 + 1, t2 - t1 - 1);
        if (pys.empty()) continue;   // 无拼音词条：仍计入总条数，保持两边词条集合一致

        std::wstring word = utf8ToWide(line.substr(0, t1));
        if (word.empty()) continue;

        int freq = 10;
        {
            const char* r = line.c_str() + t2 + 1;
            long v = 0;
            bool any = false;
            while (*r >= '0' && *r <= '9') { v = v * 10 + (*r - '0'); ++r; any = true; }
            if (any) freq = (int)v;
        }

        // 解析音节：确保只有小写 a-z 和空格，统计音节数，生成全拼/首字母
        std::string fullCode;
        std::string initials;
        int nSyl = 0;
        bool bad = false;
        size_t p = 0;
        while (p < pys.size()) {
            size_t q = pys.find(' ', p);
            if (q == std::string::npos) q = pys.size();
            if (q > p) {
                std::string s = pys.substr(p, q - p);
                if (!isAsciiLower(s)) { bad = true; break; }
                fullCode += s;
                initials.push_back(s[0]);
                // 英文/符号词条被 errors=list(x) 拆成单个字母，不能把 n/h/z/g 当成音节；
                // 合法单字母音节只有 a/o/e。
                if (s.size() > 1 || s == "a" || s == "o" || s == "e") syllables.insert(s);
                ++nSyl;
            }
            p = q + 1;
        }
        if (bad || nSyl == 0 || fullCode.empty()) continue;

        int idx = (int)words.size();
        WordInfo wi;
        wi.word = std::move(word);
        wi.freq = freq;
        wi.syl  = std::move(pys);
        wi.score = pinyinWordScore(wi.word, freq);
        wi.nSyl = (uint8_t)std::min(nSyl, 255);
        words.push_back(std::move(wi));

        full[fullCode].push_back(idx);
        if (nSyl >= 2) initial[initials].push_back(idx);

        if (nSyl >= 2 && nSyl <= kMaxMixedSyllables) {
            unsigned char c0 = (unsigned char)fullCode[0];
            if (c0 >= 'a' && c0 <= 'z') {
                byLen[(size_t)nSyl * 26 + (c0 - 'a')].push_back(idx);
            }
        }
    }

    if (!haveHeader || rows == 0 || (headerEntries != 0 && rows != headerEntries)) {
        return false;
    }

    // 每个精确码桶按词频降序，截断到 160 条；同词不会在同桶重复
    auto sortBucket = [&](std::vector<int>& v) {
        if (v.empty()) return;
        std::sort(v.begin(), v.end(), [&](int a, int b) {
            if (words[a].score != words[b].score) return words[a].score > words[b].score;
            return words[a].word < words[b].word;
        });
        if (v.size() > (size_t)kMaxExactBucket) v.resize(kMaxExactBucket);
    };
    for (auto& kv : full) sortBucket(kv.second);
    for (auto& kv : initial) sortBucket(kv.second);
    // 混合匹配分组不截断，运行时再按匹配结果排序

    words_ = std::move(words);
    full_ = std::move(full);
    initial_ = std::move(initial);
    syllables_ = std::move(syllables);
    byLenFirst_ = std::move(byLen);
    totalRows_ = rows;
    sourceHash_ = std::move(sourceHash);
    return true;
}

bool PinyinLexicon::matchMixedWord(const WordInfo& w, const std::string& input) const {
    // 每个音节至少消费 1 个输入字母，所以音节数不能超过输入长度
    if (w.nSyl == 0 || w.nSyl > kMaxMixedSyllables || w.nSyl > input.size()) return false;

    // 递归：当前音节可以从输入里取 1..len(音节) 个前缀字母
    // （全拼=整音节，声母简拼=sh/ch/zh 等，首字母=1 个字母，全简混合任意组合）
    struct Rec {
        static bool go(const std::string& syl, size_t sp, int nSyl,
                       const std::string& in, size_t ip, size_t inLen) {
            if (nSyl == 0) return ip == inLen;
            if (ip >= inLen) return false;
            if (inLen - ip < (size_t)nSyl) return false;
            size_t se = syl.find(' ', sp);
            size_t slen = (se == std::string::npos ? syl.size() : se) - sp;
            size_t maxL = std::min(slen, inLen - ip);
            while (maxL >= 1) {
                bool ok = true;
                for (size_t j = 0; j < maxL; ++j) {
                    if (in[ip + j] != syl[sp + j]) { ok = false; break; }
                }
                if (ok) {
                    if (nSyl == 1) {
                        if (ip + maxL == inLen) return true;
                    } else if (se != std::string::npos &&
                               go(syl, se + 1, nSyl - 1, in, ip + maxL, inLen)) {
                        return true;
                    }
                }
                --maxL;
            }
            return false;
        }
    };
    return Rec::go(w.syl, 0, (int)w.nSyl, input, 0, input.size());
}

std::vector<PinyinLexicon::Match> PinyinLexicon::mixedMatches(const std::string& input,
                                                             size_t cap) const {
    std::vector<Match> res;
    if (cap == 0 || input.size() < 2 || !isAsciiLower(input)) return res;
    unsigned char c0 = (unsigned char)input[0];
    if (c0 < 'a' || c0 > 'z') return res;

    int maxK = (int)std::min<size_t>({(size_t)kMaxMixedSyllables, input.size(), 12});
    std::vector<int> hits;
    for (int k = 2; k <= maxK; ++k) {
        const auto& bucket = byLenFirst_[(size_t)k * 26 + (c0 - 'a')];
        for (int idx : bucket) {
            if (matchMixedWord(words_[idx], input)) hits.push_back(idx);
        }
    }
    std::sort(hits.begin(), hits.end(), [&](int a, int b) {
        if (words_[a].score != words_[b].score) return words_[a].score > words_[b].score;
        return words_[a].word < words_[b].word;
    });
    hits.erase(std::unique(hits.begin(), hits.end()), hits.end());
    if (hits.size() > cap) hits.resize(cap);
    res.reserve(hits.size());
    for (int idx : hits) res.push_back({ words_[idx].word, words_[idx].score });
    return res;
}

std::vector<PinyinLexicon::Match> PinyinLexicon::combineSegments(const std::string& input,
                                                                size_t cap) const {
    std::vector<Match> out;
    if (cap == 0 || input.empty() || !isAsciiLower(input)) return out;
    const int n = (int)input.size();
    if (n > 64) return out;

    // 先尝试把整串输入切成合法拼音音节。成功时说明用户打的是完整拼音/声母组合，
    // 后续切词必须落在音节边界上；否则会出现「woxia | ng」这种把 xiang 从中间
    // 劈开、再把 ng 当简拼的怪组合。
    std::vector<uint8_t> fromStart((size_t)n + 1, 0), toEnd((size_t)n + 1, 0);
    fromStart[0] = 1;
    for (int pos = 0; pos < n; ++pos) {
        if (!fromStart[(size_t)pos]) continue;
        for (int len = 1; len <= 6 && pos + len <= n; ++len) {
            if (syllables_.count(input.substr((size_t)pos, (size_t)len)))
                fromStart[(size_t)pos + len] = 1;
        }
    }
    const bool fullSyllableParse = fromStart[(size_t)n] != 0;
    if (fullSyllableParse) {
        toEnd[(size_t)n] = 1;
        for (int pos = n - 1; pos >= 0; --pos) {
            if (!fromStart[(size_t)pos]) continue;
            for (int len = 1; len <= 6 && pos + len <= n; ++len) {
                if (toEnd[(size_t)pos + len] &&
                    syllables_.count(input.substr((size_t)pos, (size_t)len))) {
                    toEnd[(size_t)pos] = 1;
                    break;
                }
            }
        }
    }

    // 整串是合法音节时，统计一个子串覆盖了几个音节，用来挡掉
    // “xiang 只有 1 个音节，却匹配到 2 音节词 西卬（xi ang）”这类同拼串词。
    auto minSylCount = [&](const std::string& t) -> int {
        const int m = (int)t.size();
        const int INF = 999;
        std::vector<int> d((size_t)m + 1, INF);
        d[0] = 0;
        for (int i = 0; i < m; ++i) {
            if (d[(size_t)i] >= INF) continue;
            for (int len = 1; len <= 6 && i + len <= m; ++len) {
                if (syllables_.count(t.substr((size_t)i, (size_t)len)))
                    d[(size_t)i + len] = std::min(d[(size_t)i + len], d[(size_t)i] + 1);
            }
        }
        return d[(size_t)m];
    };

    std::vector<std::vector<Combo>> dp((size_t)n + 1);
    dp[(size_t)n].push_back({ std::wstring(), 0, 0 });

    for (int pos = n - 1; pos >= 0; --pos) {
        if (fullSyllableParse && (!fromStart[(size_t)pos] || !toEnd[(size_t)pos])) continue;
        std::vector<Combo> cand;
        for (int end = pos + 1; end <= n && end - pos <= kMaxTokenLen; ++end) {
            if (fullSyllableParse && (!fromStart[(size_t)end] || !toEnd[(size_t)end])) continue;
            std::string sub = input.substr((size_t)pos, (size_t)(end - pos));
            const auto& sufList = dp[(size_t)end];
            if (sufList.empty()) continue;

            auto takeList = [&](const std::vector<int>& entries) {
                int taken = 0;
                for (int idx : entries) {
                    if (taken++ >= 6) break;   // 每段取排序最靠前的 6 个词即可
                    const WordInfo& w = words_[idx];
                    if (fullSyllableParse && (int)w.nSyl != minSylCount(sub)) continue;
                    for (const Combo& suf : sufList) {
                        if (suf.segs >= kMaxComboSegs) continue;
                        if (w.word.size() + suf.text.size() > 16) continue;
                        Combo c;
                        c.text  = w.word + suf.text;
                        c.score = w.score + suf.score - (suf.segs == 0 ? 0 : 300);
                        c.segs  = suf.segs + 1;
                        cand.push_back(std::move(c));
                    }
                }
            };
            // 优先按「完整拼音词」解释这一段；只有它不是合法音节、也不是已有词时，
            // 才允许按首字母简拼解释。否则 ha 会被拆成「很爱」的简拼，nihao 就会
            // 冒出「你很爱哦」这种怪组合。
            auto itFull = full_.find(sub);
            if (itFull != full_.end()) {
                takeList(itFull->second);
            } else if (!fullSyllableParse && !syllables_.count(sub)) {
                auto itInit = initial_.find(sub);
                if (itInit != initial_.end()) takeList(itInit->second);
            }
        }
        if (cand.empty()) { dp[(size_t)pos].clear(); continue; }
        std::sort(cand.begin(), cand.end(), [](const Combo& a, const Combo& b) {
            if (a.score != b.score) return a.score > b.score;
            return a.text < b.text;
        });
        std::vector<Combo> keep;
        keep.reserve((size_t)kMaxComboKeep);
        for (auto& c : cand) {
            bool dup = false;
            for (const auto& k : keep) if (k.text == c.text) { dup = true; break; }
            if (!dup) keep.push_back(std::move(c));
            if (keep.size() >= (size_t)kMaxComboKeep) break;
        }
        dp[(size_t)pos] = std::move(keep);
    }

    for (const Combo& c : dp[0]) {
        if (out.size() >= cap) break;
        out.push_back({ c.text, c.score });
    }
    return out;
}

size_t PinyinLexicon::lookup(const std::string& input, size_t maxOut,
                             std::vector<Match>& out) const {
    out.clear();
    if (input.empty() || maxOut == 0 || !isAsciiLower(input)) return 0;

    std::unordered_set<int> seenIdx;
    std::unordered_set<std::wstring> seenWords;
    seenIdx.reserve(maxOut * 2 + 8);
    seenWords.reserve(maxOut * 2 + 8);
    out.reserve(std::min<size_t>(maxOut, 300));

    auto addIdx = [&](int idx, int score) {
        if (out.size() >= maxOut) return;
        if (!seenIdx.insert(idx).second) return;
        const WordInfo& w = words_[idx];
        seenWords.insert(w.word);
        out.push_back({ w.word, score });
    };

    // 1) 全拼整词（如 nihao / zhongguo / shurufa）
    if (auto it = full_.find(input); it != full_.end()) {
        for (int idx : it->second) addIdx(idx, words_[idx].score);
    }
    // 2) 首字母简拼整词（如 nh / zg / nhzg）
    if (auto it = initial_.find(input); it != initial_.end()) {
        for (int idx : it->second) addIdx(idx, words_[idx].score);
    }
    // 3) 全简混合整词（如 shrf / sruf / shrfa → 输入法）
    if (out.size() < maxOut && input.size() <= 24) {
        auto mixed = mixedMatches(input, std::min<size_t>(80, maxOut - out.size()));
        for (auto& m : mixed) {
            if (out.size() >= maxOut) break;
            // 通过文本查回 idx 麻烦；mixedMatches 已按 freq 排好，这里用词文本判重
            if (!seenWords.insert(m.word).second) continue;
            out.push_back(std::move(m));
        }
    }
    // 4) 多段组合 / 整句切分（如 nhzg、nihaozhongguo、woxiangxuehao）
    // 只有整词查不到时才做切分：nihao 已经命中「你好」时，不再拼出「你哈哦」之类候选。
    if (out.empty() && out.size() < maxOut) {
        auto combos = combineSegments(input, std::min<size_t>(60, maxOut - out.size()));
        for (auto& m : combos) {
            if (out.size() >= maxOut) break;
            if (!seenWords.insert(m.word).second) continue;
            out.push_back(std::move(m));
        }
    }
    return out.size();
}

// ---- 进程内共享缓存 ----
namespace {
struct CacheEntry {
    uint64_t stamp = 0;
    uint64_t bytes = 0;
    std::shared_ptr<const PinyinLexicon> lex;
};
std::mutex g_pyMx;
std::unordered_map<std::wstring, CacheEntry> g_pyCache;
} // namespace

std::shared_ptr<const PinyinLexicon> loadPinyinShared(const std::wstring& path) {
    uint64_t sz = 0;
    uint64_t st = fileStamp(path, &sz);
    if (st == 0 || sz == 0) return nullptr;

    std::lock_guard<std::mutex> lk(g_pyMx);
    auto it = g_pyCache.find(path);
    if (it != g_pyCache.end() && it->second.stamp == st && it->second.bytes == sz &&
        it->second.lex) {
        return it->second.lex;
    }
    auto lex = std::make_shared<PinyinLexicon>();
    if (!lex->load(path)) return nullptr;
    CacheEntry ce;
    ce.stamp = lex->stamp();
    ce.bytes = lex->bytes();
    ce.lex = lex;
    g_pyCache[path] = ce;
    return lex;
}
