#include "ranker.h"
#include <algorithm>

std::vector<RankedCandidate> rankCandidates(const Dictionary& dict,
                                            const Learner& learner,
                                            const std::string& code) {
    std::vector<RankedCandidate> out;
    if (code.empty()) return out;

    // 1) 静态词库候选：静态权重 + 用户点击调权加成
    //    这一段是 lookup(code) 的结果，编码与输入码完全相等，标记为 exact —— 它们
    //    是"这个字/词已经打完了"的候选，排序时必须压过剩下的前缀扩展词。
    const auto* entries = dict.lookup(code);
    if (entries) {
        out.reserve(entries->size() + 4);
        for (auto const& e : *entries) {
            out.push_back({ e.word, (double)e.freq + learner.bonus(code, e.word), false, true });
        }
    }

    // 2) 自造新词：基础分 + 点击调权加成；初始排在同码候选后部，选中越多越靠前
    for (auto const& w : learner.customWords(code)) {
        // 基础词库同码已有该词时不重复加入
        bool dup = false;
        if (entries) {
            for (auto const& e : *entries) {
                if (e.word == w) { dup = true; break; }
            }
        }
        if (dup) continue;
        out.push_back({ w, CUSTOM_WORD_BASE_SCORE + learner.bonus(code, w), true, false });
    }

    // 3) 只按了一个字母时，把这个键能打出的高频单字一并列出来
    //    （一级简码 + 字根字 + 其余常用字，按词频排，去重）。
    //    只按一个键就只弹一个候选，用户没法判断这个键到底有哪些字。
    if (code.size() == 1) {
        for (auto const& e : dict.firstCharSingles(code[0])) {
            bool dup = false;
            for (auto const& o : out) {
                if (o.word == e.word) { dup = true; break; }
            }
            if (dup) continue;
            out.push_back({ e.word, (double)e.freq, false, false });
        }
    }

    // 4) 前缀预览（2~3 码）：列出词库里所有以当前码开头的**真实词条**。
    //    这就是微软五笔「打 avl 就列出 切图t/切回k/切边p」的来源——用真实词，
    //    而不是现拼（现拼在 3 码时会产生「切力/切车」这种根本不存在的东西）。
    if (code.size() == 2 || code.size() == 3) {
        size_t cap = (code.size() == 2) ? 120 : 240;
        for (auto const& e : dict.prefixPreview(code, cap)) {
            bool dup = false;
            for (auto const& o : out) {
                if (o.word == e.word) { dup = true; break; }
            }
            if (dup) continue;
            out.push_back({ e.word, (double)e.freq + learner.bonus(code, e.word), false, false });
        }
    }

    // 5) 两字词自动组词（仅 4 码）：词库查不到、或只查到生僻条目时，补上组合词。
    //    「切回」avlk 任何词表都不收，靠这条兜底；选中一次后由 Learner 记住。
    if (code.size() == 4) {
        int added = 0;
        for (auto const& e : dict.combineTwoChar(code, 8)) {
            bool dup = false;
            for (auto const& o : out) {
                if (o.word == e.word) { dup = true; break; }
            }
            if (dup) continue;
            // 基础分 5.0：略高于词库最低档(4，多为「切圆」这类生僻/碎片词)，
            // 低于常用词(8~50)。这样「切回」能压过生僻条目，又不会盖住真正的常用词；
            // 用户选一次后靠 Learner bonus 继续前移。
            // exact=true：组合出来的词编码就是完整的 4 码，和其它 4 码词同属"打完"的候选。
            out.push_back({ e.word, 5.0 + learner.bonus(code, e.word), false, true });
            if (++added >= 60) break;
        }
    }

    // 排序：先看"是否打完了这个码"（exact），同组内再比分数。
    // 五笔的正常逻辑是——输入 vb，第一候选是「好」（二级简码全码），
    // 而不是「好用/好吧」这些还差第 3、4 码的前缀词；输入 uqw 同理，「次」在前。
    std::stable_sort(out.begin(), out.end(),
        [](const RankedCandidate& a, const RankedCandidate& b) {
            if (a.exact != b.exact) return a.exact;   // 精确全码恒在前缀扩展之前
            return a.score > b.score;
        });

    if ((int)out.size() > CAND_STORE_MAX) out.resize(CAND_STORE_MAX);
    return out;
}
