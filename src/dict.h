#pragma once
#include "common.h"
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

// 词库：编码 -> 候选词列表，含静态词频
// 磁盘格式由 tools/build_dict.py 生成：
//   每行: UTF-8文本<TAB>编码<TAB>权重
// 加载后建立 unordered_map<编码, vector<Entry>>，并按权重降序。
// 另维护：全部词文本集合（新词发现判重）、单字全码映射（合成自造词组编码）。
//
// 1.7.30 起索引收进 Data 并用 shared_ptr 共享：
// 引擎是单进程多连接（每个宿主程序一条管道），以前每条连接都新建一个
// InputCore、各自把 20 万行词库重读一遍 —— 用户体感就是"装好后每个程序
// 第一次打字都要卡几秒"。现在引擎启动时解析一份，所有连接 bind 同一份。
class Dictionary {
public:
    struct Entry {
        std::wstring word;
        int          freq;   // 静态词频（越大越靠前）
    };

    struct Data {
        std::unordered_map<std::string, std::vector<Entry>> table;
        // 编码前缀标记：五笔编码只由 a-z 组成、长度 1~4，直接按 base-26 编号存进一
        // 张 475KB 的位图。以前是 70 万次 std::string 构造 + unordered_set 插入，
        // 单这一项就吃掉秒级 —— 这也是"装完第一次打字卡"的大头之一。
        std::vector<uint8_t> prefixBits;
        std::vector<std::string> longPrefixes;  // >4 码的脏编码前缀（全库只有 1 条）
        std::unordered_set<std::wstring> words;     // 全部词文本，判重
        std::unordered_map<wchar_t, std::string> singleCodes;      // 单字 -> 全码
        std::unordered_map<char, std::vector<Entry>> firstSingles; // 首字母 -> 高频单字
        std::unordered_map<std::string, std::vector<Entry>> prefixSingles; // 1~2 码前缀 -> 常用单字
        // 2~3 码前缀 -> 该前缀开头的词条（真实词，用于「打 3 码列出四码词」预览）
        std::unordered_map<std::string, std::vector<Entry>> prefixWords;
        // 组词倾向：某个字在词库里作词首 / 词尾的累计权重。
        // 没有全局字频表，用这个近似 bigram：组词时首字用 headFreq、尾字用 tailFreq 排序，
        // 才能让「切回」这种真实搭配浮上来，而不是一堆同分字里随机截断。
        std::unordered_map<wchar_t, int> headFreq;
        std::unordered_map<wchar_t, int> tailFreq;
        size_t   totalEntries = 0;
        uint64_t stamp        = 0;   // 加载时源文件的 fileStamp（判断是否要热重载）
        uint64_t bytes        = 0;   // 加载时源文件字节数
    };
    using DataPtr = std::shared_ptr<const Data>;

    Dictionary() : d_(std::make_shared<Data>()) {}

    // 从文本码表加载（原子替换：解析失败或 0 条时保留旧词库）
    bool load(const std::wstring& path);

    // 直接引用一份已解析好的索引（引擎预热后共享给所有连接）
    void bind(const DataPtr& d) { if (d && d->totalEntries) d_ = d; }
    const DataPtr& data() const { return d_; }

    uint64_t stamp() const { return d_->stamp; }
    uint64_t bytes() const { return d_->bytes; }
    bool     loaded() const { return d_->totalEntries > 0; }

    // 查询某编码的候选（按静态权重降序，调用方再叠加用户权重）
    const std::vector<Entry>* lookup(const std::string& code) const;

    // 判断是否为合法单字编码前缀（用于 z 反查/编码提示）
    bool hasPrefix(const std::string& code) const;

    // 基础词库里是否已有这个文本（任意编码）
    bool hasWord(const std::wstring& word) const;

    // 某单字的完整编码（取码表中最长的编码，如 中=khk、国=lgyi）
    std::string singleCode(wchar_t ch) const;

    // 以某个字母打头的高频单字（按词频降序，已去重、已截断）。
    // 用途：只按了一个字母时，候选里除了该键的一级简码和字根字，
    // 还能顺带列出"这个键能打出哪些常用字"，不用让用户自己去猜。
    std::vector<Entry> firstCharSingles(char c) const;

    // 按五笔86 词组规则合成编码（2~4 个汉字）：
    //   2字：每字前 2 码；3字：前两字各 1 码 + 末字前 2 码；
    //   4字：每字第 1 码。任一字无全码/码长不足返回空串。
    std::string phraseCode(const std::wstring& text) const;

    // 两字词自动组词（大厂输入法的"编码组词"）：
    // 4 码在词库里查不到词时，取前 2 码能打出的字 × 后 2 码能打出的字，
    // 拼成两字词候选。词库永远收不全（如「切回」=avlk，连 jieba 词典都没有），
    // 只能靠这条兜底；用户选中一次后由 Learner 记住，下次自然排前。
    // 每个位置最多取 perSide 个字，按字频降序返回。
    // 3 码也支持：前 2 码的字 × 第 3 码的字，用于"提前预览四码词"。
    std::vector<Entry> combineTwoChar(const std::string& code, int perSide = 3) const;

    // 编码前缀预览：列出词库中所有以 code 开头的**词**（长度≥2），按词频降序。
    // 这是微软五笔「打 avl 就列出 切图t/切回k/切边p」的实现方式——不是现拼，
    // 而是词库里真实存在的前缀词。2 码、3 码都可用。
    std::vector<Entry> prefixPreview(const std::string& code, size_t maxCount = 20) const;

    size_t size() const { return d_->totalEntries; }

private:
    DataPtr d_;
};

// 线程安全的词库句柄：引擎侧持有唯一一份，多个连接线程各自 get() 拿同一份索引。
// 词库文件被换掉时由引擎调用 load() 换掉内部指针 —— 已有连接手里的旧索引由
// shared_ptr 保活，不会读到半成品；下一次 ensureFresh 自动切到新索引。
class DictionaryHolder {
public:
    typedef Dictionary::DataPtr DataPtr;

    bool load(const std::wstring& path) {
        Dictionary nd;
        if (!nd.load(path)) return false;
        std::lock_guard<std::mutex> lk(mx_);
        d_ = nd.data();
        return true;
    }
    void store(const DataPtr& d) {
        if (!d) return;
        std::lock_guard<std::mutex> lk(mx_);
        d_ = d;
    }
    DataPtr get() const {
        std::lock_guard<std::mutex> lk(mx_);
        return d_;
    }
    uint64_t stamp() const {
        std::lock_guard<std::mutex> lk(mx_);
        return d_ ? d_->stamp : 0;
    }
    uint64_t bytes() const {
        std::lock_guard<std::mutex> lk(mx_);
        return d_ ? d_->bytes : 0;
    }
    size_t size() const {
        std::lock_guard<std::mutex> lk(mx_);
        return d_ ? d_->totalEntries : 0;
    }

private:
    mutable std::mutex mx_;
    DataPtr            d_;
};
