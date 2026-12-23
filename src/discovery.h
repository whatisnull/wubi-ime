#pragma once
#include "common.h"
#include "dict.h"
#include "learner.h"
#include <string>

// 新词发现状态：最近连续逐字上屏的汉字（最多 4 个）与上次上屏时刻
struct DiscoveryState {
    std::wstring recent;
    uint64_t     lastMs = 0;
};

// 清空逐字造词窗口（切换焦点、取消输入、词库热重载、标点/方向键等场景）
void resetDiscovery(DiscoveryState& state);

// 记录一次上屏并执行新词发现：
//   · 只有单字汉字参与；间隔 > 6 秒、多字词、字母/标点会重置窗口；
//   · 连续 2~4 个单字组成窗口文本，若基础词库没有该词，按五笔86词组规则合成编码，
//     存入 Learner（custom=1）并返回 true（addedWord/addedCode 为新增词与编码）；
//   · 窗口满 4 字后重置，避免跨词连续打字产生噪音。
bool recordCommitForDiscovery(DiscoveryState& state, const std::wstring& word,
                              uint64_t nowMs, const Dictionary& dict, Learner& learner,
                              std::wstring& addedWord, std::string& addedCode);
