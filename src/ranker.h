#pragma once
#include "common.h"
#include "dict.h"
#include "learner.h"
#include <vector>

// 一条排好序的候选（含分数与是否自造新词）
struct RankedCandidate {
    std::wstring word;
    double       score  = 0.0;
    bool         custom = false;
    // exact = 该条目的编码长度与当前输入码**完全相等**，也就是"这个字/词打完了"。
    // 五笔里它必须排在前缀扩展词之前：输入 vb，第一候选必须是「好」（二级简码），
    // 而不是「好用/好吧」这些还差第 3、4 码的词。
    bool         exact  = false;
};

// 综合排序：静态词库候选 + 用户自造新词，叠加点击调权分数，
// 排序键为 (exact, score) 降序（同分保持静态顺序），最多返回 CAND_STORE_MAX 条。
std::vector<RankedCandidate> rankCandidates(const Dictionary& dict,
                                            const Learner& learner,
                                            const std::string& code);
