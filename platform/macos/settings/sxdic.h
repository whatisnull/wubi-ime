// 王的五笔设置（macOS）—— 词库导入 / 在线更新（纯 C++，与 Windows 版 manager 的策略一致）
// 在线更新必须五笔+拼音成对下载、校验同源、成对写入；本地导入只替换五笔并移除旧拼音，
// 让混合/纯拼音自动回退纯五笔。词库写到用户目录，引擎优先读这份，无需管理员权限。
#pragma once
#include <string>
#include <vector>
#include "common.h"

// 设置程序维护的那份词库：~/Library/Application Support/WubiIME/data/wubi86.txt
std::wstring sxDictWritablePath();
std::wstring sxPinyinWritablePath();

// 解析（支持本程序格式、Rime YAML 码表、两列纯文本），有效词条不足 1000 视为无效
struct SXDictStats {
    int added = 0;
    int upgraded = 0;
    int total = 0;
};

bool sxDictParse(const std::string& raw, std::vector<std::wstring>& outWords,
                 std::vector<std::wstring>& outCodes, std::vector<int>& outWeights,
                 std::wstring& err);

// 成对写入下载到的五笔 payload 与拼音拼音 payload；校验同源，changed=false 表示无需更新
bool sxDictMergeAndSave(const std::string& payload, const std::string& pinyinPayload,
                        SXDictStats& stats, bool& changed, std::wstring& err);

// 从任意本地文件导入：先解析校验，再整份替换（与 Windows「导入本地词库」一致）
bool sxDictReplaceFromFile(const std::wstring& srcFile, SXDictStats& stats, std::wstring& err);

// 内置在线词库源（按顺序尝试；五笔与拼音使用同一组线路）
std::vector<std::wstring> sxDictMirrors();
std::vector<std::wstring> sxPinyinMirrors();
std::wstring sxDictSourceName();
