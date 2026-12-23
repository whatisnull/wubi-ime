#include "discovery.h"

void resetDiscovery(DiscoveryState& state) {
    state.recent.clear();
    state.lastMs = 0;
}

bool recordCommitForDiscovery(DiscoveryState& state, const std::wstring& word,
                              uint64_t nowMs, const Dictionary& dict, Learner& learner,
                              std::wstring& addedWord, std::string& addedCode) {
    addedWord.clear();
    addedCode.clear();

    const uint64_t kGapMs = 6000;   // 超过 6 秒视为新的一组
    const size_t   kMaxLen = 4;

    bool isHan = word.size() == 1 && word[0] >= 0x4E00 && word[0] <= 0x9FFF;
    if (!isHan) {
        // 多字词/字母/标点：打断逐字序列，重新开始
        state.recent.clear();
        state.lastMs = nowMs;
        return false;
    }
    if (state.lastMs == 0 || nowMs < state.lastMs || nowMs - state.lastMs > kGapMs)
        state.recent.clear();
    state.lastMs = nowMs;
    state.recent.push_back(word[0]);
    if (state.recent.size() > kMaxLen)
        state.recent.erase(0, state.recent.size() - kMaxLen);

    size_t len = state.recent.size();
    if (len < 2) return false;

    if (dict.hasWord(state.recent)) {
        // 基础词库已有该词，无需自造；满 4 字重置窗口
        if (len >= kMaxLen) state.recent.clear();
        return false;
    }

    std::string pcode = dict.phraseCode(state.recent);
    bool added = false;
    if (!pcode.empty() && !learner.isCustomWord(pcode, state.recent)) {
        if (learner.addCustomWord(pcode, state.recent)) {
            added = true;
            addedWord = state.recent;
            addedCode = pcode;
        }
    }
    if (len >= kMaxLen) state.recent.clear();
    return added;
}
