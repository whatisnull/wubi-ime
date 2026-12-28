#pragma once
// 输入逻辑内核（无 TSF 依赖）：按键状态机 + 词库 + 学习 + 候选分页
// 由引擎进程(WubiEngine.exe)持有；壳(WubiIME.dll)通过 IPC 调用。
#include "common.h"
#include "dict.h"
#include "learner.h"
#include "ranker.h"
#include "discovery.h"
#include "pinyin.h"
#include "candidate.h"
#include "ipc.h"
#include <string>
#include <vector>

class InputCore {
public:
    // 初始化：加载词库/用户词典/设置
    // warm 非空时（引擎进程里那份共享词库）直接引用它的索引，不再重读 20 万行词库；
    // 之后词库文件被换掉，ensureFresh 会自动切到引擎重载后的新索引。
    bool init(const std::wstring& dataDir, DictionaryHolder* warm = nullptr);
    // 每次按键前调用：词库/设置文件变化则热重载
    void ensureFresh();

    size_t dictEntries() const { return dict_.size(); }
    bool   zhMode() const { return zhMode_; }
    void   setZhMode(bool v) { zhMode_ = v; }

    // 光标离开：取消未上屏编码
    void onFocusLost(wubi_ipc::KeyReply& out);

    // 处理一次按键（test / down / up），把需要壳执行的动作写进 out
    void handleKey(const wubi_ipc::KeyRequest& req, wubi_ipc::KeyReply& out);

    // 鼠标点选第 index 个候选（全局下标）
    void pick(int index, wubi_ipc::KeyReply& out);

    // 用户词典落盘
    void saveUserDict();

private:
    // ---- 状态机 ----
    void resetCode();
    void refreshCandidates();
    void refreshPinyinCandidates();
    void handlePinyinKey(const wubi_ipc::KeyRequest& req, wubi_ipc::KeyReply& out);
    void refreshPinyin();
    int  activeMode() const;
    void fillReply(wubi_ipc::KeyReply& out, bool eaten);
    void toggleZh(wubi_ipc::KeyReply& out);
    void commitIndex(int index, wubi_ipc::KeyReply& out);
    void commitRaw(wubi_ipc::KeyReply& out);
    void afterCommit(const std::wstring& word);

    bool hasPrefix(const std::string& code) const { return dict_.hasPrefix(code); }
    bool isWubiCodeUsable(const std::string& code) const {
        return code.size() <= (size_t)WUBI_MAX_CODE && dict_.hasPrefix(code);
    }
    std::wstring pinyinUserDictPath() const;
    static bool isPinyinLetter(uint32_t vk) { return vk >= 'A' && vk <= 'Z'; }
    const std::vector<Candidate>& items() const { return model_.items; }

    static bool isWubiLetter(uint32_t vk) { return vk >= 'A' && vk <= 'Z'; }
    static bool isModifier(uint32_t vk);
    static std::string vkToCode(uint32_t vk);
    static const wchar_t* punctFor(uint32_t vk, bool shift);

    // ---- 数据 ----
    Dictionary      dict_;
    DictionaryHolder* warm_ = nullptr;   // 引擎共享词库（非空时词库由引擎统一加载/重载）
    Learner         learner_;
    Learner         pyLearner_;          // 拼音学习独立存放，不污染五笔 user.dict
    DiscoveryState  discovery_;
    CandidateModel  model_;

    std::string code_;
    UiSettings  settings_;

    bool zhMode_    = true;
    bool shiftDown_ = false;
    bool shiftUsed_ = false;
    bool inited_    = false;

    std::wstring dictPath_, dataDir_, userDictPath_, settingsPath_, pyPath_;
    uint64_t     dictStamp_ = 0, dictSize_ = 0;
    uint64_t     setStamp_ = 0, setSize_ = 0;
    bool         dictLoaded_ = false;

    // 拼音词库（同源派生；缺失/与五笔不同源时自动回退纯五笔）
    std::shared_ptr<const PinyinLexicon> pyLex_;
    uint64_t pyStamp_ = 0, pyBytes_ = 0, pyDictStamp_ = 0, pyDictSize_ = 0;
    bool     pyAvailable_ = false;
    bool     pyLearnerLoaded_ = false;
};
