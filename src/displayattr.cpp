#include "pch.h"
#include "displayattr.h"
#include <new>

namespace {

class WubiDisplayAttrInfo : public ITfDisplayAttributeInfo {
public:
    WubiDisplayAttrInfo() : ref_(1) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_ITfDisplayAttributeInfo) {
            *ppv = static_cast<ITfDisplayAttributeInfo*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return r;
    }

    STDMETHODIMP GetGUID(GUID* pguid) override {
        if (!pguid) return E_POINTER;
        *pguid = GUID_WubiDisplayAttr;
        return S_OK;
    }
    STDMETHODIMP GetDescription(BSTR* pbstrDesc) override {
        if (!pbstrDesc) return E_POINTER;
        *pbstrDesc = SysAllocString(L"五笔86 输入编码");
        return *pbstrDesc ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP GetAttributeInfo(TF_DISPLAYATTRIBUTE* pda) override {
        if (!pda) return E_POINTER;
        pda->crText.type = TF_CT_COLORREF;
        pda->crText.cr = RGB(37, 99, 235);
        pda->crBk.type = TF_CT_NONE;
        pda->crBk.cr = 0;
        pda->lsStyle = TF_LS_SOLID;
        pda->fBoldLine = FALSE;
        pda->crLine.type = TF_CT_COLORREF;
        pda->crLine.cr = RGB(37, 99, 235);
        pda->bAttr = TF_ATTR_INPUT;
        return S_OK;
    }
    STDMETHODIMP SetAttributeInfo(const TF_DISPLAYATTRIBUTE* pda) override {
        (void)pda;
        return S_OK;
    }
    STDMETHODIMP Reset() override { return S_OK; }

private:
    LONG ref_;
};

class WubiDisplayAttrEnum : public IEnumTfDisplayAttributeInfo {
public:
    explicit WubiDisplayAttrEnum(ULONG index = 0) : ref_(1), index_(index) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IEnumTfDisplayAttributeInfo) {
            *ppv = static_cast<IEnumTfDisplayAttributeInfo*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return r;
    }

    STDMETHODIMP Clone(IEnumTfDisplayAttributeInfo** ppEnum) override {
        if (!ppEnum) return E_POINTER;
        *ppEnum = new (std::nothrow) WubiDisplayAttrEnum(index_);
        return *ppEnum ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP Next(ULONG ulCount, ITfDisplayAttributeInfo** rgInfo, ULONG* pcFetched) override {
        if (!rgInfo) return E_POINTER;
        if (ulCount == 0) {
            if (pcFetched) *pcFetched = 0;
            return S_OK;
        }
        ULONG fetched = 0;
        if (index_ == 0) {
            rgInfo[0] = createWubiDisplayAttrInfo();
            if (!rgInfo[0]) {
                if (pcFetched) *pcFetched = 0;
                return E_OUTOFMEMORY;
            }
            fetched = 1;
            index_ = 1;
        }
        if (pcFetched) *pcFetched = fetched;
        return (fetched == ulCount) ? S_OK : S_FALSE;
    }
    STDMETHODIMP Reset() override {
        index_ = 0;
        return S_OK;
    }
    STDMETHODIMP Skip(ULONG ulCount) override {
        index_ += ulCount;
        return index_ <= 1 ? S_OK : S_FALSE;
    }

private:
    LONG  ref_;
    ULONG index_;
};

} // namespace

ITfDisplayAttributeInfo* createWubiDisplayAttrInfo() {
    return new (std::nothrow) WubiDisplayAttrInfo();
}

IEnumTfDisplayAttributeInfo* createWubiDisplayAttrEnum() {
    return new (std::nothrow) WubiDisplayAttrEnum();
}
