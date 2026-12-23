#pragma once
#include "pch.h"

// ---------------------------------------------------------------------------
// 设置入口（TSF 标准做法）
//
// Windows「设置 → 时间和语言 → 语言和区域 → 中文(简体) → 语言选项 →
// 王的五笔 86 → 选项」这个按钮，系统回调链路是：
//   1. ITfThreadMgr::GetFunctionProvider(<输入法 CLSID>)     拿功能提供者
//   2. ITfFunctionProvider::GetFunction(GUID_NULL, IID_ITfFnConfigure)
//   3. ITfFnConfigure::Show(hwndParent, langid, guidProfile)  打开设置界面
// 而功能提供者由输入法自己在 Activate 里用
//   ITfSource::AdviseSink(IID_ITfFunctionProvider, provider, &cookie)
// 挂到线程管理器上。
//
// 项目自带的 msctf.h（mingw-w64）收了 ITfFunctionProvider / ITfFunction，
// 但缺 ITfFnConfigure，这里按 Windows SDK 的 msctf.idl 补齐。
// ---------------------------------------------------------------------------

extern const IID IID_ITfFnConfigure;

MIDL_INTERFACE("88aad31d-3ed6-4d3a-a5b1-5b9f0b1a1a1a")
ITfFnConfigure : public ITfFunction
{
    virtual HRESULT STDMETHODCALLTYPE Show(HWND hwndParent,
                                           LANGID langid,
                                           REFGUID rguidProfile) = 0;
};

// 创建功能提供者（返回 ITfFunctionProvider，引用计数 1，调用方负责 Release）
IUnknown* CreateWubiFunctionProvider();
