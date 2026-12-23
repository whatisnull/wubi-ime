#pragma once
#include "common.h"

// 编码预编辑显示属性：蓝色文字 + 下划线（与主流输入法一致）
// {E4B1C6D2-3A7F-4B58-9C1D-2F6E8A0B4C71}
static const GUID GUID_WubiDisplayAttr = {
    0xe4b1c6d2, 0x3a7f, 0x4b58, {0x9c, 0x1d, 0x2f, 0x6e, 0x8a, 0x0b, 0x4c, 0x71}
};

// ITfDisplayAttributeProvider 的官方 IID 与 vtable（mingw 的 msctf.h 未声明该接口，按官方 IDL 补充）
// {FEE477DD-1F96-4CFD-9560-6C7F2F0E5A4B}
static const IID IID_WubiDisplayAttributeProvider = {
    0xfee477dd, 0x1f96, 0x4cfd, {0x95, 0x60, 0x6c, 0x7f, 0x2f, 0x0e, 0x5a, 0x4b}
};

struct IWubiDisplayAttributeProvider : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE EnumDisplayAttributeInfo(
        IEnumTfDisplayAttributeInfo** ppEnum) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDisplayAttributeInfo(
        REFGUID guid, ITfDisplayAttributeInfo** ppInfo) = 0;
};

ITfDisplayAttributeInfo* createWubiDisplayAttrInfo();
IEnumTfDisplayAttributeInfo* createWubiDisplayAttrEnum();
