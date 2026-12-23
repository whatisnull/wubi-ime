#include "pch.h"
#include "common.h"
#include "functionprovider.h"
#include <shellapi.h>
#include <oleauto.h>
#include <new>
#include <string>

extern HINSTANCE g_hInst;

// IID_ITfFnConfigure —— Windows SDK msctf.idl 中的定义。
// 项目自带的 msctf.h 缺这个接口，所以实体在这里给出。
const IID IID_ITfFnConfigure = {
    0x88aad31d, 0x3ed6, 0x4d3a, { 0xa5, 0xb1, 0x5b, 0x9f, 0x0b, 0x1a, 0x1a, 0x1a }
};

namespace {

// 与本 DLL 同目录的设置程序（升级脚本把它和 DLL 一起部署到版本目录）
std::wstring settingsExePath() {
    wchar_t dll[MAX_PATH] = {};
    if (!GetModuleFileNameW(g_hInst, dll, MAX_PATH)) return std::wstring();
    std::wstring p(dll);
    size_t slash = p.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return std::wstring();
    return p.substr(0, slash + 1) + L"王的五笔设置.exe";
}

// ---------------------------------------------------------------------------
// ITfFnConfigure：系统的「选项」按钮最终调到这里
// ---------------------------------------------------------------------------
class ConfigureFunction final : public ITfFnConfigure {
public:
    // ----- IUnknown -----
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfFunction) ||
            IsEqualIID(riid, IID_ITfFnConfigure)) {
            *ppv = static_cast<ITfFnConfigure*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return (ULONG)r;
    }

    // ----- ITfFunction -----
    STDMETHODIMP GetDisplayName(BSTR* name) override {
        if (!name) return E_INVALIDARG;
        *name = SysAllocString(L"王的五笔 86 设置");
        return *name ? S_OK : E_OUTOFMEMORY;
    }

    // ----- ITfFnConfigure -----
    STDMETHODIMP Show(HWND hwndParent, LANGID langid, REFGUID rguidProfile) override {
        (void)hwndParent; (void)langid; (void)rguidProfile;
        std::wstring exe = settingsExePath();
        if (exe.empty()) return E_FAIL;
        HINSTANCE h = ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr,
                                    nullptr, SW_SHOWNORMAL);
        return ((INT_PTR)h > 32) ? S_OK : E_FAIL;
    }

private:
    LONG ref_ = 1;
};

// ---------------------------------------------------------------------------
// ITfFunctionProvider：把 ConfigureFunction 暴露给系统
// ---------------------------------------------------------------------------
class FunctionProvider final : public ITfFunctionProvider {
public:
    // ----- IUnknown -----
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfFunctionProvider)) {
            *ppv = static_cast<ITfFunctionProvider*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return (ULONG)r;
    }

    // ----- ITfFunctionProvider -----
    // 类型返回 GUID_NULL：表示"通用提供者"，系统用 GUID_NULL 来要功能。
    STDMETHODIMP GetType(GUID* guid) override {
        if (!guid) return E_INVALIDARG;
        *guid = GUID_NULL;
        return S_OK;
    }
    STDMETHODIMP GetDescription(BSTR* desc) override {
        if (!desc) return E_INVALIDARG;
        *desc = SysAllocString(L"王的五笔 86");
        return *desc ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP GetFunction(REFGUID guid, REFIID riid, IUnknown** func) override {
        if (!func) return E_INVALIDARG;
        *func = nullptr;
        if (IsEqualGUID(guid, GUID_NULL) && IsEqualIID(riid, IID_ITfFnConfigure)) {
            ConfigureFunction* cfg = new (std::nothrow) ConfigureFunction();
            if (!cfg) return E_OUTOFMEMORY;
            *func = static_cast<IUnknown*>(static_cast<ITfFnConfigure*>(cfg));
            return S_OK;   // cfg 引用计数初始为 1，直接交给调用方
        }
        return E_NOINTERFACE;
    }

private:
    LONG ref_ = 1;
};

} // namespace

IUnknown* CreateWubiFunctionProvider() {
    FunctionProvider* p = new (std::nothrow) FunctionProvider();
    if (!p) return nullptr;
    return static_cast<IUnknown*>(static_cast<ITfFunctionProvider*>(p));
}
