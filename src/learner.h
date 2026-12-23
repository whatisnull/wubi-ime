#pragma once
#include "common.h"
#include <unordered_map>
#include <vector>

// 用户词典：点击调权（贝叶斯式计数 + 指数新鲜度衰减）+ 自造新词持久化。
//
// 调权模型：最终分 = 静态词频 + 9*ln(1+commits) + 2*近期使用强度(fresh)
//   · 选中一次约 +10 分（词库同码权重差中位数约 10），选一次即可超一档候选；
//   · 经常选的词持续累加，稳定排前；久不使用（后续选择次数增多）fresh 衰减；
//   · 自造新词初始基础分 CUSTOM_WORD_BASE_SCORE(=4)，随每次选中逐步前移。
//
// 磁盘文件：%APPDATA%\WubiIME\user.dict（UTF-8，TSV，可直接打开查看/备份）
//   code<TAB>word<TAB>commits<TAB>dee<TAB>tick<TAB>custom(1=自造新词)
class Learner {
public:
    struct Rec {
        int      commits = 0;   // 累计上屏次数
        double   dee     = 0.0;  // 衰减后的近期使用强度
        uint64_t tick    = 0;    // 上次使用的时间戳（逻辑 tick）
        bool     custom  = false; // true = 用户逐字输入发现的自造新词
    };

    // 加载/保存用户词典（兼容旧版控制字符格式）
    bool load(const std::wstring& path);
    bool save(const std::wstring& path) const;

    // 选中一次候选，更新其用户权重
    void observe(const std::string& code, const std::wstring& word);

    // 计算某候选的用户权重加成（用于叠加到静态权重上排序）
    double bonus(const std::string& code, const std::wstring& word) const;

    // 删除某用户词条
    void forget(const std::string& code, const std::wstring& word);

    // 自造新词：加入用户词组（已存在返回 false）
    bool addCustomWord(const std::string& code, const std::wstring& word);
    bool isCustomWord(const std::string& code, const std::wstring& word) const;
    // 某编码下所有自造新词（无则返回空 vector 的引用）
    const std::vector<std::wstring>& customWords(const std::string& code) const;

    size_t size() const { return recs_.size(); }
    size_t customCount() const;

private:
    // key = code + "\x1f" + word (UTF-8)
    static std::string makeKey(const std::string& code, const std::wstring& word);
    static void splitKey(const std::string& key, std::string& code, std::string& wordUtf8);

    // 依据 commits/tick 折算当前新鲜度
    double currentDee(const Rec& r) const;

    std::unordered_map<std::string, Rec> recs_;
    std::unordered_map<std::string, std::vector<std::wstring>> customByCode_;
    uint64_t tick_ = 0;
};
