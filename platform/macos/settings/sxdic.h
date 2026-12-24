// 王的五笔设置（macOS）—— 词库导入 / 在线合并（纯 C++，与 Windows 版 manager 的策略一致）
// 规则：只增不删、权重取大；保留本机调权与自造词。词库写到用户目录，
// 引擎启动时优先读这份，所以不用管理员权限、也不去改 /Library 里的东西。
#pragma once
#include <string>
#include <vector>
#include "common.h"

// 设置程序维护的那份词库：~/Library/Application Support/WubiIME/data/wubi86.txt
std::wstring sxDictWritablePath();

// 解析（支持本程序格式、Rime YAML 码表、两列纯文本），有效词条不足 1000 视为无效
struct SXDictStats {
    int added = 0;
    int upgraded = 0;
    int total = 0;
};

bool sxDictParse(const std::string& raw, std::vector<std::wstring>& outWords,
                 std::vector<std::wstring>& outCodes, std::vector<int>& outWeights,
                 std::wstring& err);

// 把 payload（下载到的整份词库文本）合并进本地词库并原子写入；changed=false 表示无需更新
bool sxDictMergeAndSave(const std::string& payload, SXDictStats& stats, bool& changed,
                        std::wstring& err);

// 从任意本地文件导入：先解析校验，再整份替换（与 Windows「导入本地词库」一致）
bool sxDictReplaceFromFile(const std::wstring& srcFile, SXDictStats& stats, std::wstring& err);

// 内置在线词库源（按顺序尝试）
std::vector<std::wstring> sxDictMirrors();
std::wstring sxDictSourceName();
