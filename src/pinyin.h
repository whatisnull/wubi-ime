#pragma once
// 拼音词库：由 data/wubi86.txt 同源派生（tools/build_pinyin_dict.py）。
// 与五笔词库分开索引：全拼、首字母简拼、全简混合、多段组合（整句）都在这里算，
// 纯五笔模式完全不会加载本文件。
#include "common.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class PinyinLexicon {
public:
    struct Match {
        std::wstring word;
        int          score = 0;
    };

    // 从 data/pinyin86.txt 加载；文件缺失/截断/头信息不全返回 false
    bool load(const std::wstring& path);

    bool   loaded() const { return totalRows_ > 0; }
    size_t entries() const { return totalRows_; }      // 与五笔词库一致的全部词条数
    size_t supported() const { return words_.size(); } // 有有效拼音音节的词条数
    const std::string& sourceHash() const { return sourceHash_; }
    uint64_t stamp() const { return stamp_; }
    uint64_t bytes() const { return bytes_; }

    // input 只含小写 a-z。结果按「全拼整词 → 简拼整词 → 全简混合整词 → 多段组合」排序，
    // 同一词只出现一次；最多 maxOut 条。
    size_t lookup(const std::string& input, size_t maxOut, std::vector<Match>& out) const;

private:
    struct WordInfo {
        std::wstring word;
        int          freq = 0;
        std::string  syl;      // 音节以空格分隔：shu ru fa
        int          score = 0; // 拼音排序分（常用字权重 + 词频）
        uint8_t      nSyl = 0;
    };
    struct Combo {
        std::wstring text;
        int          score = 0;
        int          segs  = 0;
    };

    bool matchMixedWord(const WordInfo& w, const std::string& input) const;
    std::vector<Match> mixedMatches(const std::string& input, size_t cap) const;
    std::vector<Match> combineSegments(const std::string& input, size_t cap) const;

    std::vector<WordInfo> words_;
    std::unordered_map<std::string, std::vector<int>> full_;     // 全拼（无声调、无空格）-> 词下标
    std::unordered_map<std::string, std::vector<int>> initial_;  // 首字母简拼（>=2字词）-> 词下标
    std::unordered_set<std::string> syllables_;                  // 合法拼音音节集合
    std::vector<std::vector<int>> byLenFirst_;                   // [音节数*26+首字母] -> 词下标
    size_t      totalRows_ = 0;
    std::string sourceHash_;
    uint64_t    stamp_ = 0;
    uint64_t    bytes_ = 0;
};

// 进程内共享缓存：Windows 引擎多宿主连接共用一份；文件变化（stamp/size）时重载。
// 返回空表示文件不存在或加载失败。
std::shared_ptr<const PinyinLexicon> loadPinyinShared(const std::wstring& path);

// 计算文件 FNV-1a 64（与生成脚本头里的 source_fnv1a64 对齐，用于运行时同源校验）
uint64_t fnv1a64File(const std::wstring& path, bool* ok = nullptr);
