#include "dict.h"
#include <fstream>
#include <algorithm>

bool Dictionary::load(const std::wstring& pathW) {
    std::string path = wideToUtf8(pathW);
    std::ifstream in(path);
    if (!in.is_open()) return false;

    // 先加载到临时表，解析成功后再原子替换：热重载遇到写了一半的文件时保留旧词库
    std::unordered_map<std::string, std::vector<Entry>> table;
    std::unordered_set<std::string> prefixes;
    std::unordered_set<std::wstring> words;
    std::unordered_map<wchar_t, std::string> singleCodes;
    std::unordered_map<wchar_t, int> singleFreq;
    // 单字出现过的「最短编码长度」。五笔的码长本身就编码了使用频率：
    // 1 码=一级简码(最常用25字)，2 码=常用字，3 码次之，4 码最次。
    // 单键候选要靠这个排，不能拿「同码内相对权重」跨码比较——那样 4 码生僻字
    // （如 璻 gnyf 权重 50）会冲到一级简码前面。
    std::unordered_map<wchar_t, int> minLen;
    size_t total = 0;

    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        // 格式: 文本<TAB>编码<TAB>权重
        size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string::npos) continue;

        std::string wordUtf8 = line.substr(0, t1);
        std::string code    = line.substr(t1 + 1, t2 - t1 - 1);
        std::string freqStr = line.substr(t2 + 1);

        if (wordUtf8.empty() || code.empty()) continue;
        int freq = 1;
        try { freq = std::stoi(freqStr); } catch (...) {}

        std::wstring word = utf8ToWide(wordUtf8);
        table[code].push_back({ word, freq });
        // 建立前缀集合（1..code.length）
        for (size_t i = 1; i <= code.size(); ++i)
            prefixes.insert(code.substr(0, i));
        words.insert(word);

        // 单字全码：同一字有简码/全码多条时取「最长且与更短码构成前缀链」的编码。
        // 极点词库混有脏条目（如 品 cccc、众 cccc），必须靠前缀一致性挡掉，
        // 否则会污染 phraseCode 推导出的词组编码。
        if (word.size() == 1) {
            wchar_t ch = word[0];
            int cl = (int)code.size();
            auto ml = minLen.find(ch);
            if (ml == minLen.end() || cl < ml->second) minLen[ch] = cl;
            auto it = singleCodes.find(ch);
            if (it == singleCodes.end()) {
                singleCodes[ch] = code;
                singleFreq[ch] = freq;
            } else {
                const std::string& cur = it->second;
                if (code.size() > cur.size() && code.compare(0, cur.size(), cur) == 0) {
                    singleCodes[ch] = code;   // 合法升级为更长的全码
                    singleFreq[ch] = freq;
                } else if (code.size() == cur.size() && code != cur && freq > singleFreq[ch]) {
                    // 同长且互不前缀：保留高权重者（脏数据里这种极少）
                    singleCodes[ch] = code;
                    singleFreq[ch] = freq;
                }
                // 其余（互不为前缀的脏编码、更短码）一律忽略
            }
        }
        ++total;
    }

    if (total == 0) return false;

    for (auto& kv : table) {
        auto& v = kv.second;
        std::sort(v.begin(), v.end(), [](const Entry& a, const Entry& b) {
            return a.freq > b.freq;
        });
    }

    // ---- 一级简码：单字母的第一候选必须是它 ----
    // 词库里单字母编码下往往只有字根字（q=金、e=月、i=水…），一级简码字
    // （q=我、e=有、i=不…）根本没收录，于是按一个 q 只弹一个「金」。
    // 微软五笔/搜狗都保证"一级简码字排第一"，这里统一补上，权重压过字根字。
    static const struct { char code; wchar_t ch; } kLevel1[] = {
        {'a', L'工'}, {'b', L'了'}, {'c', L'以'}, {'d', L'在'}, {'e', L'有'},
        {'f', L'地'}, {'g', L'一'}, {'h', L'上'}, {'i', L'不'}, {'j', L'是'},
        {'k', L'中'}, {'l', L'国'}, {'m', L'同'}, {'n', L'民'}, {'o', L'为'},
        {'p', L'这'}, {'q', L'我'}, {'r', L'的'}, {'s', L'要'}, {'t', L'和'},
        {'u', L'产'}, {'v', L'发'}, {'w', L'人'}, {'x', L'经'}, {'y', L'主'},
    };
    // 分数分层（远大于词库原始权重 10~50，避免被生僻字压过）：
    //   一级简码 1,000,000  >  字根字 500,000+  >  2 码字 8,000+  >  3 码字 7,000+
    constexpr int kLevel1Score = 1000000;
    constexpr int kRootScore   = 500000;
    for (auto& s : kLevel1) {
        std::string key(1, s.code);
        auto& v = table[key];
        bool dup = false;
        for (auto& e : v) {
            if (e.word.size() == 1 && e.word[0] == s.ch) {
                e.freq = kLevel1Score;
                dup = true;
                break;
            }
        }
        if (!dup) v.push_back({ std::wstring(1, s.ch), kLevel1Score });
        prefixes.insert(key);
    }
    // 单键下其余条目是字根字（q=金、g=王、e=月…），紧随一级简码之后
    for (char c = 'a'; c <= 'z'; ++c) {
        auto it = table.find(std::string(1, c));
        if (it == table.end()) continue;
        for (auto& e : it->second) {
            if (e.freq < kLevel1Score) e.freq = kRootScore + (e.freq % 1000);
        }
        std::sort(it->second.begin(), it->second.end(),
                  [](const Entry& a, const Entry& b) { return a.freq > b.freq; });
    }

    // ---- 首字母 -> 高频单字（供"只按了一个字母"时列全用）----
    // 只收编码长度 <=3 的字：4 码字是生僻字，不该出现在单键候选里
    // （否则 璻 gnyf 权重 50 会顶掉一级简码）。
    // 分数按最短码长分层：2 码 8000+、3 码 7000+，越短越常用。
    // 同一个字可能在多个编码下都有条目（金 q / qqqq），按字去重保留最高分。
    std::unordered_map<char, std::vector<Entry>> firstSingles;
    for (auto& kv : table) {
        if (kv.first.empty()) continue;
        char lead = kv.first[0];
        if (lead < 'a' || lead > 'z') continue;
        auto& bucket = firstSingles[lead];
        for (auto& e : kv.second) {
            if (e.word.size() != 1) continue;
            auto ml = minLen.find(e.word[0]);
            if (ml == minLen.end()) continue;
            int L = ml->second;
            if (L > 3) continue;
            int f;
            if (e.freq >= kRootScore) {
                f = e.freq;                        // 一级简码 / 字根字，保持最高层
            } else {
                f = ((L <= 2) ? 8000 : 7000) + (e.freq % 1000);
            }
            bool dup = false;
            for (auto& b : bucket) {
                if (b.word == e.word) {
                    if (f > b.freq) b.freq = f;
                    dup = true;
                    break;
                }
            }
            if (!dup) bucket.push_back({ e.word, f });
        }
    }
    for (auto& kv : firstSingles) {
        auto& v = kv.second;
        std::sort(v.begin(), v.end(), [](const Entry& a, const Entry& b) {
            return a.freq > b.freq;
        });
        if (v.size() > 150) v.resize(150);
    }
    firstSingles_.swap(firstSingles);

    // ---- 1~2 码前缀 -> 该前缀下的常用单字（两字词自动组词用）----
    // 例：前缀 "lk" 下要有「回(lkd)」「加(lkg)」，avlk 才能拼出「切回」。
    // 只收最短码长 <=3 的字：4 码生僻字进组词池会拼出满屏垃圾词。
    std::unordered_map<std::string, std::vector<Entry>> prefixSingles;
    for (auto& kv : table) {
        const std::string& code = kv.first;
        if (code.empty() || code.size() > 4) continue;
        for (auto& e : kv.second) {
            if (e.word.size() != 1) continue;
            auto ml = minLen.find(e.word[0]);
            if (ml == minLen.end() || ml->second > 3) continue;
            int f = (e.freq >= kRootScore)
                        ? e.freq
                        : (((ml->second <= 2) ? 8000 : 7000) + (e.freq % 1000));
            for (size_t i = 1; i <= code.size() && i <= 2; ++i) {
                auto& b = prefixSingles[code.substr(0, i)];
                bool dup = false;
                for (auto& x : b) {
                    if (x.word == e.word) {
                        if (f > x.freq) x.freq = f;
                        dup = true;
                        break;
                    }
                }
                if (!dup) b.push_back({ e.word, f });
            }
        }
    }
    for (auto& kv : prefixSingles) {
        auto& v = kv.second;
        std::sort(v.begin(), v.end(), [](const Entry& a, const Entry& b) {
            return a.freq > b.freq;
        });
        if (v.size() > 150) v.resize(150);
    }
    prefixSingles_.swap(prefixSingles);

    // ---- 2~3 码前缀 -> 该前缀开头的真实词条 ----
    // 打 avl 时列出 切边/切回… 等所有 avl? 的词，这是微软五笔的行为。
    // 只索引长度 >=3 的编码（2 码词精确查即可），每条词登记它的 2 码、3 码前缀。
    std::unordered_map<std::string, std::vector<Entry>> prefixWords;
    for (auto& kv : table) {
        const std::string& code = kv.first;
        if (code.size() < 3) continue;
        for (auto& e : kv.second) {
            if (e.word.size() < 2) continue;   // 只要词，不要单字
            for (size_t i = 2; i < code.size(); ++i) {
                prefixWords[code.substr(0, i)].push_back(e);
            }
        }
    }
    for (auto& kv : prefixWords) {
        auto& v = kv.second;
        std::sort(v.begin(), v.end(), [](const Entry& a, const Entry& b) {
            return a.freq > b.freq;
        });
        std::unordered_set<std::wstring> seenW;
        std::vector<Entry> uniq;
        uniq.reserve(std::min<size_t>(v.size(), 150));
        for (auto& e : v) {
            if (!seenW.insert(e.word).second) continue;
            uniq.push_back(e);
            if (uniq.size() >= 150) break;
        }
        v.swap(uniq);
    }
    prefixWords_.swap(prefixWords);

    // ---- 组词倾向：每个字作词首 / 词尾的累计权重 ----
    // 词库权重只是"同码内相对权重"，没有全局字频，导致大量字同分并列。
    // 组两字词时用「首字组词倾向 × 尾字组词倾向」排序，才能让真实的搭配
    // （切|回、返|回）浮到前面，而不是把「切加」这种随机组合排第一。
    std::unordered_map<wchar_t, int> headFreq, tailFreq;
    for (auto& kv : table) {
        for (auto& e : kv.second) {
            if (e.word.size() >= 2) {
                headFreq[e.word.front()] += e.freq;
                tailFreq[e.word.back()]  += e.freq;
            }
        }
    }
    headFreq_.swap(headFreq);
    tailFreq_.swap(tailFreq);

    table_.swap(table);
    prefixes_.swap(prefixes);
    words_.swap(words);
    singleCodes_.swap(singleCodes);
    totalEntries_ = total;
    return true;
}

const std::vector<Dictionary::Entry>* Dictionary::lookup(const std::string& code) const {
    auto it = table_.find(code);
    return it == table_.end() ? nullptr : &it->second;
}

bool Dictionary::hasPrefix(const std::string& code) const {
    if (code.empty()) return true;
    return prefixes_.find(code) != prefixes_.end();
}

bool Dictionary::hasWord(const std::wstring& word) const {
    return words_.find(word) != words_.end();
}

std::string Dictionary::singleCode(wchar_t ch) const {
    auto it = singleCodes_.find(ch);
    return it == singleCodes_.end() ? std::string() : it->second;
}

std::vector<Dictionary::Entry> Dictionary::firstCharSingles(char c) const {
    auto it = firstSingles_.find(c);
    if (it == firstSingles_.end()) return {};
    return it->second;
}

std::vector<Dictionary::Entry> Dictionary::prefixPreview(const std::string& code, size_t maxCount) const {
    auto it = prefixWords_.find(code);
    if (it == prefixWords_.end()) return {};
    std::vector<Entry> out(it->second.begin(), it->second.end());
    if (out.size() > maxCount) out.resize(maxCount);
    return out;
}

// 两字词自动组词：3 码 / 4 码都能拼。
//   4 码 avlk：前 2 码 av 的字 × 后 2 码 lk 的字 → 切回
//   3 码 avl ：前 2 码 av 的字 × 第 3 码 l 的字 → 切回/切边/切加…（提前预览四码词）
// 「切回」这种词任何词表都不收，只能靠这条兜底。
std::vector<Dictionary::Entry> Dictionary::combineTwoChar(const std::string& code, int perSide) const {
    std::vector<Entry> out;
    if (code.size() != 3 && code.size() != 4) return out;
    std::string ka = code.substr(0, 2);
    std::string kb = (code.size() == 4) ? code.substr(2, 2) : code.substr(2, 1);
    auto a = prefixSingles_.find(ka);
    auto b = prefixSingles_.find(kb);
    if (a == prefixSingles_.end() || b == prefixSingles_.end()) return out;

    auto rankOf = [](const std::unordered_map<wchar_t, int>& m, wchar_t ch) {
        auto it = m.find(ch);
        return it == m.end() ? 0 : it->second;
    };
    // 两侧各取候选字：首字按"作词首倾向"、尾字按"作词尾倾向"重排。
    // 必须重排，否则同分字按 unordered_map 遍历顺序随机截断（「回」就被挤出过 lk 桶）。
    std::vector<Entry> left = a->second, right = b->second;
    std::stable_sort(left.begin(), left.end(), [&](const Entry& x, const Entry& y) {
        return rankOf(headFreq_, x.word[0]) > rankOf(headFreq_, y.word[0]);
    });
    std::stable_sort(right.begin(), right.end(), [&](const Entry& x, const Entry& y) {
        return rankOf(tailFreq_, x.word[0]) > rankOf(tailFreq_, y.word[0]);
    });

    int na = std::min((int)left.size(), perSide);
    int nb = std::min((int)right.size(), perSide);
    for (int i = 0; i < na; ++i) {
        int hf = rankOf(headFreq_, left[i].word[0]);
        if (hf <= 0) continue;   // 该字在词库中从不作词首，拼出来必然是臆造词（荨回/艽回）
        for (int j = 0; j < nb; ++j) {
            int tf = rankOf(tailFreq_, right[j].word[0]);
            if (tf <= 0) continue;  // 同理：从不作词尾
            // 两边都要有足够的真实搭配佐证才算词（「荨|回」只有「荨麻疹」一个来源，
            // 低于阈值直接丢掉；「切|回」两边都有几十个词支撑，稳留在前）。
            if (std::min(hf, tf) < 20) continue;
            std::wstring w = left[i].word + right[j].word;
            if (words_.count(w)) continue;  // 词库任意编码里已有该词，不重复造
            // 组合分 = 首字作词首倾向 + 尾字作词尾倾向（加法保留两者差异，
            // 用 min 会让 headFreq[切] 这类相同前缀的组合同分并列，排序被打乱）
            out.push_back({ w, hf + tf });
        }
    }
    std::sort(out.begin(), out.end(), [](const Entry& x, const Entry& y) {
        return x.freq > y.freq;
    });
    return out;
}

std::string Dictionary::phraseCode(const std::wstring& text) const {
    size_t n = text.size();
    if (n < 2 || n > 4) return "";
    std::string c[4];
    for (size_t i = 0; i < n; ++i) {
        c[i] = singleCode(text[i]);
        if (c[i].empty()) return "";
    }
    std::string out;
    if (n == 2) {
        // 二字词：每字前 2 码（中 khk + 国 lgyi -> khlg）
        if (c[0].size() < 2 || c[1].size() < 2) return "";
        out = c[0].substr(0, 2) + c[1].substr(0, 2);
    } else if (n == 3) {
        // 三字词：前两字各第 1 码 + 末字前 2 码（中 k + 国 l + 人 ww -> klww）
        if (c[1].size() < 1 || c[2].size() < 2) return "";
        out.push_back(c[0][0]);
        out.push_back(c[1][0]);
        out += c[2].substr(0, 2);
    } else {
        // 四字词：每字第 1 码（中 k 国 l 人 w 民 n -> klwn）
        for (int i = 0; i < 4; ++i) out.push_back(c[i][0]);
    }
    return out;
}
