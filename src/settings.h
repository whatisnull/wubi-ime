#pragma once
// 用户配置目录、user.dict 与 settings.ini 的路径和读写（DLL 与安装程序共用）
#include "common.h"

// 用户数据目录：默认 %APPDATA%\WubiIME；可用环境变量 WUBI_HOME 覆盖（便携/测试）
std::wstring wubiUserDir();
std::wstring userDictPath();
std::wstring userSettingsPath();

// settings.ini: [ui] scale=100 (85..160) / theme=auto|light|dark
//               [update] dictUrl=<在线词库地址> / appUrl=<软件更新信息地址>
UiSettings loadUiSettings(const std::wstring& path);
bool saveUiSettings(const std::wstring& path, const UiSettings& s);

struct UpdateConfig {
    std::wstring dictUrl;   // 可直接下载 wubi86.txt 的地址（http/https）
    std::wstring appUrl;    // 版本信息地址：第 1 行版本号，第 2 行下载地址（可选）
};
UpdateConfig loadUpdateConfig(const std::wstring& path);

// 文件修改时间+大小，用于热加载判断（文件不存在返回 0）
uint64_t fileStamp(const std::wstring& path, uint64_t* sizeOut = nullptr);
