// 输入法键盘/预编辑集成自检：
// 用内存 Mock TSF 上下文（ITfContext/ITfContextComposition/ITfComposition/ITfRange/ITfContextView）
// 驱动真实的 WubiTextService：内嵌编码预编辑、上屏、选词调权、翻页、方向键、标点提交、原始字母回退、
// 满 4 码续输、Esc/退格、焦点切换、组合被终止、显示属性提供者。
// 需在 build 目录运行（读取 build/data/wubi86.txt），用户目录通过 WUBI_HOME 指向临时目录。
#include "pch.h"
#include "../src/common.h"
#include "../src/wubi_tsf.h"
#include "../src/displayattr.h"
#include "../src/ranker.h"
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>

// ======================= Mock TSF =======================
struct MockContext;

struct MockRange : public ITfRange {
    LONG ref = 1;
    MockContext* ctx;
    int start, end;
    MockRange(MockContext* c, int s, int e) : ctx(c), start(s), end(e) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ITfRange) {
            *ppv = static_cast<ITfRange*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = InterlockedDecrement(&ref);
        if (r == 0) delete this;
        return r;
    }

    STDMETHODIMP GetText(TfEditCookie, DWORD, WCHAR* pchText, ULONG cchMax, ULONG* pcch) override;
    STDMETHODIMP SetText(TfEditCookie, DWORD, const WCHAR* pchText, LONG cch) override;
    STDMETHODIMP Clone(ITfRange** ppClone) override {
        if (!ppClone) return E_POINTER;
        *ppClone = new MockRange(ctx, start, end);
        return S_OK;
    }
    STDMETHODIMP Collapse(TfEditCookie, TfAnchor aPos) override {
        if (aPos == TF_ANCHOR_START) end = start;
        else start = end;
        return S_OK;
    }
    STDMETHODIMP IsEmpty(TfEditCookie, WINBOOL* pfEmpty) override {
        if (!pfEmpty) return E_POINTER;
        *pfEmpty = (start == end);
        return S_OK;
    }
    STDMETHODIMP GetContext(ITfContext** ppContext) override;

    // 其余方法本测试用不到，返回 E_NOTIMPL
    STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject**) override { return E_NOTIMPL; }
    STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
    STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStart(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEnd(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, WINBOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, WINBOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP IsEqualStart(TfEditCookie, ITfRange*, TfAnchor, WINBOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange*, TfAnchor, WINBOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP CompareStart(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
    STDMETHODIMP CompareEnd(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
    STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, WINBOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetGravity(TfGravity*, TfGravity*) override { return E_NOTIMPL; }
    STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }
};

struct MockView : public ITfContextView {
    LONG ref = 1;
    MockContext* ctx;
    explicit MockView(MockContext* c) : ctx(c) {}
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ITfContextView) {
            *ppv = static_cast<ITfContextView*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = InterlockedDecrement(&ref);
        if (r == 0) delete this;
        return r;
    }
    STDMETHODIMP GetTextExt(TfEditCookie, ITfRange* range, RECT* rect, WINBOOL* clipped) override;
    STDMETHODIMP GetRangeFromPoint(TfEditCookie, const POINT*, DWORD, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetScreenExt(RECT* rect) override {
        if (!rect) return E_POINTER;
        rect->left = 0; rect->top = 0; rect->right = 1280; rect->bottom = 800;
        return S_OK;
    }
    STDMETHODIMP GetWnd(HWND* hwnd) override {
        if (!hwnd) return E_POINTER;
        *hwnd = nullptr;
        return S_OK;
    }
};

struct MockComposition : public ITfComposition {
    LONG ref = 1;
    MockContext* ctx;
    int start, end;
    ITfCompositionSink* sink = nullptr;
    bool ended = false;
    MockComposition(MockContext* c, int s, int e, ITfCompositionSink* sk)
        : ctx(c), start(s), end(e), sink(sk) {}
    ~MockComposition();

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ITfComposition) {
            *ppv = static_cast<ITfComposition*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = InterlockedDecrement(&ref);
        if (r == 0) delete this;
        return r;
    }
    STDMETHODIMP GetRange(ITfRange** ppRange) override {
        if (!ppRange) return E_POINTER;
        *ppRange = new MockRange(ctx, start, end);
        return S_OK;
    }
    STDMETHODIMP ShiftStart(TfEditCookie, ITfRange* r) override {
        MockRange* mr = dynamic_cast<MockRange*>(r);
        if (mr) start = mr->start;
        return S_OK;
    }
    STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange* r) override {
        MockRange* mr = dynamic_cast<MockRange*>(r);
        if (mr) end = mr->end;
        return S_OK;
    }
    STDMETHODIMP EndComposition(TfEditCookie) override;
};

struct MockContext : public ITfContext, public ITfContextComposition {
    LONG ref = 1;
    std::wstring doc;
    int selStart = 0, selEnd = 0;
    MockComposition* activeComp = nullptr;
    int startCompCalls = 0;
    int endCompCalls = 0;
    int editSessions = 0;

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ITfContext) {
            *ppv = static_cast<ITfContext*>(this);
            AddRef();
            return S_OK;
        }
        if (riid == IID_ITfContextComposition) {
            *ppv = static_cast<ITfContextComposition*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = InterlockedDecrement(&ref);
        if (r == 0) delete this;
        return r;
    }

    // ITfContext
    STDMETHODIMP RequestEditSession(TfClientId, ITfEditSession* pes, DWORD, HRESULT* phr) override {
        ++editSessions;
        HRESULT hr = pes ? pes->DoEditSession(0) : E_INVALIDARG;
        if (phr) *phr = hr;
        return S_OK;
    }
    STDMETHODIMP InWriteSession(TfClientId, WINBOOL* pf) override {
        if (pf) *pf = TRUE;
        return S_OK;
    }
    STDMETHODIMP GetSelection(TfEditCookie, ULONG, ULONG ulCount, TF_SELECTION* pSel, ULONG* pcFetched) override {
        if (!pSel || ulCount < 1) return E_INVALIDARG;
        pSel[0].range = new MockRange(this, selStart, selEnd);
        pSel[0].style.ase = TF_AE_END;
        pSel[0].style.fInterimChar = FALSE;
        if (pcFetched) *pcFetched = 1;
        return S_OK;
    }
    STDMETHODIMP SetSelection(TfEditCookie, ULONG ulCount, const TF_SELECTION* pSel) override {
        if (!pSel || ulCount < 1) return E_INVALIDARG;
        MockRange* r = dynamic_cast<MockRange*>(pSel[0].range);
        if (r) { selStart = r->start; selEnd = r->end; }
        return S_OK;
    }
    STDMETHODIMP GetStart(TfEditCookie, ITfRange** ppStart) override {
        if (!ppStart) return E_POINTER;
        *ppStart = new MockRange(this, 0, 0);
        return S_OK;
    }
    STDMETHODIMP GetEnd(TfEditCookie, ITfRange** ppEnd) override {
        if (!ppEnd) return E_POINTER;
        int n = (int)doc.size();
        *ppEnd = new MockRange(this, n, n);
        return S_OK;
    }
    STDMETHODIMP GetActiveView(ITfContextView** ppView) override {
        if (!ppView) return E_POINTER;
        *ppView = new MockView(this);
        return S_OK;
    }
    STDMETHODIMP EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
    STDMETHODIMP GetStatus(TF_STATUS* st) override {
        if (st) { st->dwDynamicFlags = 0; st->dwStaticFlags = 0; }
        return S_OK;
    }
    STDMETHODIMP GetProperty(REFGUID, ITfProperty**) override { return E_NOTIMPL; } // 显示属性可选
    STDMETHODIMP GetAppProperty(REFGUID, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    STDMETHODIMP TrackProperties(const GUID**, ULONG, const GUID**, ULONG, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumProperties(IEnumTfProperties**) override { return E_NOTIMPL; }
    STDMETHODIMP GetDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP CreateRangeBackup(TfEditCookie, ITfRange*, ITfRangeBackup**) override { return E_NOTIMPL; }

    // ITfContextComposition
    STDMETHODIMP StartComposition(TfEditCookie, ITfRange* pRange, ITfCompositionSink* pSink,
                                  ITfComposition** ppComp) override {
        ++startCompCalls;
        MockRange* mr = dynamic_cast<MockRange*>(pRange);
        int s = mr ? mr->start : selStart;
        int e = mr ? mr->end : selEnd;
        MockComposition* c = new MockComposition(this, s, e, pSink);
        activeComp = c;
        if (ppComp) *ppComp = c;
        return S_OK;
    }
    STDMETHODIMP EnumCompositions(IEnumITfCompositionView**) override { return E_NOTIMPL; }
    STDMETHODIMP FindComposition(TfEditCookie, ITfRange*, IEnumITfCompositionView**) override { return E_NOTIMPL; }
    STDMETHODIMP TakeOwnership(TfEditCookie, ITfCompositionView*, ITfCompositionSink*, ITfComposition**) override { return E_NOTIMPL; }
};

// ======================= Mock 实现 =======================
STDMETHODIMP MockRange::GetContext(ITfContext** ppContext) {
    if (!ppContext) return E_POINTER;
    *ppContext = static_cast<ITfContext*>(ctx);
    ctx->AddRef();
    return S_OK;
}

STDMETHODIMP MockRange::GetText(TfEditCookie, DWORD, WCHAR* pchText, ULONG cchMax, ULONG* pcch) {
    int s = start, e = end;
    if (s < 0) s = 0;
    if (e > (int)ctx->doc.size()) e = (int)ctx->doc.size();
    if (e < s) e = s;
    std::wstring seg = ctx->doc.substr(s, e - s);
    ULONG n = (ULONG)seg.size();
    if (pchText && cchMax > 0) {
        ULONG c = n < cchMax ? n : cchMax;
        memcpy(pchText, seg.data(), c * sizeof(WCHAR));
        if (pcch) *pcch = c;
    } else if (pcch) {
        *pcch = n;
    }
    return S_OK;
}

STDMETHODIMP MockRange::SetText(TfEditCookie, DWORD, const WCHAR* pchText, LONG cch) {
    std::wstring ins;
    if (pchText && cch != 0) {
        if (cch < 0) ins.assign(pchText);
        else ins.assign(pchText, (size_t)cch);
    }
    int n = (int)ctx->doc.size();
    int s = start < 0 ? 0 : start;
    int e = end > n ? n : end;
    if (e < s) e = s;
    int oldLen = e - s;
    int delta = (int)ins.size() - oldLen;

    auto adjust = [&](int& pos) {
        if (pos >= e) pos += delta;
        else if (pos > s) pos = s + (int)ins.size();
        else if (pos == s && oldLen > 0) pos = s + (int)ins.size();
    };
    adjust(ctx->selStart);
    adjust(ctx->selEnd);

    ctx->doc = ctx->doc.substr(0, s) + ins + ctx->doc.substr(e);
    start = s;
    end = s + (int)ins.size();
    return S_OK;
}

STDMETHODIMP MockView::GetTextExt(TfEditCookie, ITfRange* range, RECT* rect, WINBOOL* clipped) {
    MockRange* r = dynamic_cast<MockRange*>(range);
    int s = r ? r->start : 0;
    int e = r ? r->end : 0;
    if (rect) {
        rect->left = 120 + s * 8;
        rect->top = 120;
        rect->right = 120 + e * 8 + 12;
        rect->bottom = 140;
    }
    if (clipped) *clipped = FALSE;
    return S_OK;
}

MockComposition::~MockComposition() {
    if (ctx && ctx->activeComp == this) ctx->activeComp = nullptr;
}

STDMETHODIMP MockComposition::EndComposition(TfEditCookie) {
    ended = true;
    if (ctx) {
        ++ctx->endCompCalls;
        if (ctx->activeComp == this) ctx->activeComp = nullptr;
    }
    return S_OK;
}

// ======================= Mock 线程/文档管理器 =======================
struct MockDocMgr : public ITfDocumentMgr {
    LONG ref = 1;
    MockContext* ctx = nullptr;
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ITfDocumentMgr) {
            *ppv = static_cast<ITfDocumentMgr*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = InterlockedDecrement(&ref);
        if (r == 0) delete this;
        return r;
    }
    STDMETHODIMP CreateContext(TfClientId, DWORD, IUnknown*, ITfContext**, TfEditCookie*) override { return E_NOTIMPL; }
    STDMETHODIMP Push(ITfContext*) override { return S_OK; }
    STDMETHODIMP Pop(DWORD) override { return S_OK; }
    STDMETHODIMP GetTop(ITfContext** ppic) override {
        if (!ppic || !ctx) return E_POINTER;
        *ppic = static_cast<ITfContext*>(ctx);
        ctx->AddRef();
        return S_OK;
    }
    STDMETHODIMP GetBase(ITfContext** ppic) override { return GetTop(ppic); }
    STDMETHODIMP EnumContexts(IEnumTfContexts**) override { return E_NOTIMPL; }
};

struct MockThreadMgr : public ITfThreadMgr {
    LONG ref = 1;
    MockDocMgr* focus = nullptr;
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown) {
            *ppv = static_cast<ITfThreadMgr*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;   // 不提供 ITfKeystrokeMgr
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = InterlockedDecrement(&ref);
        if (r == 0) delete this;
        return r;
    }
    STDMETHODIMP Activate(TfClientId*) override { return S_OK; }
    STDMETHODIMP Deactivate() override { return S_OK; }
    STDMETHODIMP CreateDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumDocumentMgrs(IEnumTfDocumentMgrs**) override { return E_NOTIMPL; }
    STDMETHODIMP GetFocus(ITfDocumentMgr** ppdim) override {
        if (!ppdim) return E_POINTER;
        if (!focus) { *ppdim = nullptr; return S_OK; }
        *ppdim = static_cast<ITfDocumentMgr*>(focus);
        focus->AddRef();
        return S_OK;
    }
    STDMETHODIMP SetFocus(ITfDocumentMgr*) override { return S_OK; }
    STDMETHODIMP AssociateFocus(HWND, ITfDocumentMgr*, ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP IsThreadFocus(WINBOOL* pf) override { if (pf) *pf = TRUE; return S_OK; }
    STDMETHODIMP GetFunctionProvider(REFCLSID, ITfFunctionProvider**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumFunctionProviders(IEnumTfFunctionProviders**) override { return E_NOTIMPL; }
    STDMETHODIMP GetGlobalCompartment(ITfCompartmentMgr**) override { return E_NOTIMPL; }
};

extern "C" HRESULT STDAPICALLTYPE DllGetClassObject(REFCLSID, REFIID, void**);

// ======================= 测试辅助 =======================
static int g_pass = 0, g_fail = 0;
static void check(const char* name, bool ok, const std::wstring& detail = L"") {
    if (ok) { ++g_pass; printf("[OK]   %s\n", name); }
    else {
        ++g_fail;
        printf("[FAIL] %s", name);
        if (!detail.empty()) {
            int n = WideCharToMultiByte(CP_UTF8, 0, detail.c_str(), -1, nullptr, 0, nullptr, nullptr);
            std::string u(n > 0 ? n - 1 : 0, '\0');
            if (n > 1) WideCharToMultiByte(CP_UTF8, 0, detail.c_str(), -1, &u[0], n, nullptr, nullptr);
            printf("  (%s)", u.c_str());
        }
        printf("\n");
    }
}

static std::wstring g_home;
static std::wstring g_dictPath;

static bool keyDown(ITfKeyEventSink* sink, MockContext& ctx, WPARAM vk, BOOL expectEaten, const char* name) {
    BOOL eaten = FALSE;
    HRESULT hr = sink->OnKeyDown(static_cast<ITfContext*>(&ctx), vk, 0, &eaten);
    std::wstring expect = std::wstring(L"eaten=") + (expectEaten ? L"1" : L"0");
    std::wstring got = std::wstring(L"eaten=") + (eaten ? L"1" : L"0") + L" doc=" + ctx.doc;
    bool ok = SUCCEEDED(hr) && (eaten == expectEaten);
    check(name, ok, got + L" expect " + expect);
    return ok;
}

static bool windowVisible() {
    HWND h = FindWindowW(L"WubiCandidateWindow", nullptr);
    return h && IsWindowVisible(h);
}

static void typeCode(ITfKeyEventSink* sink, MockContext& ctx, const wchar_t* code) {
    for (const wchar_t* p = code; *p; ++p) {
        BOOL eaten = FALSE;
        sink->OnKeyDown(static_cast<ITfContext*>(&ctx), (WPARAM)*p, 0, &eaten);
    }
}

static std::wstring rankedWord(int idx) {
    Dictionary d;
    d.load(g_dictPath);
    Learner l;
    l.load(g_home + L"\\user.dict");
    auto r = rankCandidates(d, l, "cccc");
    if (idx < 0 || idx >= (int)r.size()) return L"<out-of-range>";
    return r[idx].word;
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    setvbuf(stdout, nullptr, _IONBF, 0);

    wchar_t exePath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring dir(exePath);
    dir = dir.substr(0, dir.find_last_of(L"\\/"));
    g_dictPath = dir + L"\\data\\wubi86.txt";
    g_home = dir + L"\\_probe_home";
    CreateDirectoryW(g_home.c_str(), nullptr);
    DeleteFileW((g_home + L"\\user.dict").c_str());
    DeleteFileW((g_home + L"\\settings.ini").c_str());
    SetEnvironmentVariableW(L"WUBI_HOME", g_home.c_str());

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) { printf("CoInitialize failed 0x%08X\n", (unsigned)hr); return 1; }

    // 直接使用本 exe 内链接的实现（不经过注册表里的旧安装版）
    ComPtr<IClassFactory> cf;
    hr = DllGetClassObject(CLSID_WubiIME, IID_IClassFactory, reinterpret_cast<void**>(&cf));
    if (FAILED(hr) || !cf) { printf("DllGetClassObject failed 0x%08X\n", (unsigned)hr); return 1; }
    ComPtr<IUnknown> unk;
    hr = cf->CreateInstance(nullptr, IID_IUnknown, reinterpret_cast<void**>(&unk));
    if (FAILED(hr) || !unk) { printf("CreateInstance failed 0x%08X\n", (unsigned)hr); return 1; }

    ComPtr<ITfTextInputProcessor> tip;
    ComPtr<ITfKeyEventSink> sink;
    ComPtr<ITfCompositionSink> compSink;
    ComPtr<IWubiDisplayAttributeProvider> provider;
    check("QI ITfTextInputProcessor", SUCCEEDED(unk->QueryInterface(IID_ITfTextInputProcessor, reinterpret_cast<void**>(&tip))) && tip);
    check("QI ITfKeyEventSink", SUCCEEDED(unk->QueryInterface(IID_ITfKeyEventSink, reinterpret_cast<void**>(&sink))) && sink);
    check("QI ITfCompositionSink", SUCCEEDED(unk->QueryInterface(IID_ITfCompositionSink, reinterpret_cast<void**>(&compSink))) && compSink);
    check("QI ITfDisplayAttributeProvider",
          SUCCEEDED(unk->QueryInterface(IID_WubiDisplayAttributeProvider, reinterpret_cast<void**>(&provider))) && provider);

    // 显示属性内容
    if (provider) {
        ComPtr<ITfDisplayAttributeInfo> dai;
        hr = provider->GetDisplayAttributeInfo(GUID_WubiDisplayAttr, reinterpret_cast<ITfDisplayAttributeInfo**>(&dai));
        bool okAttr = false;
        if (SUCCEEDED(hr) && dai) {
            GUID g = {};
            TF_DISPLAYATTRIBUTE da = {};
            dai->GetGUID(&g);
            dai->GetAttributeInfo(&da);
            okAttr = (g == GUID_WubiDisplayAttr) && da.lsStyle == TF_LS_SOLID &&
                     da.bAttr == TF_ATTR_INPUT && da.crText.type == TF_CT_COLORREF;
        }
        check("显示属性：蓝色下划线输入样式", okAttr);
        ComPtr<IEnumTfDisplayAttributeInfo> en;
        ULONG fetched = 0;
        ITfDisplayAttributeInfo* one = nullptr;
        bool okEnum = SUCCEEDED(provider->EnumDisplayAttributeInfo(reinterpret_cast<IEnumTfDisplayAttributeInfo**>(&en))) &&
                      en && SUCCEEDED(en->Next(1, &one, &fetched)) && fetched == 1 && one;
        if (one) one->Release();
        check("显示属性：枚举接口", okEnum);
    }

    MockContext ctx;
    MockDocMgr dm;
    dm.ctx = &ctx;
    MockThreadMgr tm;
    tm.focus = &dm;
    hr = tip->Activate(static_cast<ITfThreadMgr*>(&tm), 1);
    check("Activate", SUCCEEDED(hr));

    BOOL eaten = FALSE;
    sink->OnTestKeyDown(static_cast<ITfContext*>(&ctx), 'z', 0, &eaten);
    check("非编码态非前缀字母不拦截", eaten == FALSE);

    // 1) 内嵌编码预编辑：k -> kh -> khl -> khlg，空格上屏「中国」
    BOOL e = FALSE;
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'k', 0, &e);
    check("输入 k：写入内嵌预编辑", e && ctx.doc == L"k" && ctx.activeComp != nullptr && windowVisible(), ctx.doc);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'h', 0, &e);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'l', 0, &e);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'g', 0, &e);
    check("输入 khlg：预编辑文本随编码更新", e && ctx.doc == L"khlg" && ctx.activeComp != nullptr && windowVisible(), ctx.doc);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_SPACE, 0, &e);
    check("空格上屏首选：中国，组合结束", e && ctx.doc == L"中国" && ctx.activeComp == nullptr && !windowVisible(), ctx.doc);
    check("上屏后组成结束次数", ctx.endCompCalls >= 1);

    // 2) 数字选词 + 点击调权落盘
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'k', 0, &e);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'h', 0, &e);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'l', 0, &e);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'g', 0, &e);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), '2', 0, &e);
    check("数字 2 选第二候选：跨国", e && ctx.doc == L"中国跨国" && ctx.activeComp == nullptr, ctx.doc);
    {
        FILE* f = _wfopen((g_home + L"\\user.dict").c_str(), L"rb");
        bool hasLine = false;
        if (f) {
            char buf[4096] = {};
            size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            fclose(f);
            std::string s(buf, n);
            hasLine = s.find("khlg\t跨国\t") != std::string::npos;
        }
        check("用户词库立即落盘（khlg 跨国）", hasLine);
    }

    // 3) 退格编辑编码 + Esc 取消
    std::wstring base = ctx.doc;
    typeCode(sink.get(), ctx, L"khlg");
    check("再次输入 khlg 预编辑", ctx.doc == base + L"khlg", ctx.doc);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_BACK, 0, &e);
    check("退格删一码：预编辑变 khl", e && ctx.doc == base + L"khl", ctx.doc);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_ESCAPE, 0, &e);
    check("Esc 取消：清除预编辑且不上屏", e && ctx.doc == base && ctx.activeComp == nullptr && !windowVisible(), ctx.doc);

    // 4) 中文标点：先提交候选，标点由输入法直接上屏为全角
    typeCode(sink.get(), ctx, L"khlg");
    e = TRUE;
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_OEM_COMMA, 0, &e);
    check("中文标点：提交候选并上屏全角逗号", e == TRUE && ctx.doc == base + L"中国，"
          && ctx.activeComp == nullptr, ctx.doc);
    base = ctx.doc;

    // 4b) 分号键 => 全角分号
    e = FALSE;
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_OEM_1, 0, &e);
    check("中文标点：分号键上屏全角分号", e == TRUE && ctx.doc == base + L"；", ctx.doc);
    base = ctx.doc;

    // 4c) Shift 单击 => 英文模式：字母直接交给应用，不再被吃
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_SHIFT, 0, &e);
    sink->OnKeyUp(static_cast<ITfContext*>(&ctx), VK_SHIFT, 0, &e);
    e = TRUE;
    sink->OnTestKeyDown(static_cast<ITfContext*>(&ctx), 'k', 0, &e);
    check("Shift 单击切英文：字母放行", e == FALSE, (e ? L"eat" : L"pass"));
    e = FALSE;
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'k', 0, &e);
    check("英文模式下按字母不产生编码", e == FALSE && ctx.doc == base && ctx.activeComp == nullptr, ctx.doc);
    // 切回中文
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_SHIFT, 0, &e);
    sink->OnKeyUp(static_cast<ITfContext*>(&ctx), VK_SHIFT, 0, &e);
    e = TRUE;
    sink->OnTestKeyDown(static_cast<ITfContext*>(&ctx), 'k', 0, &e);
    check("再次 Shift 切回中文：字母重新被接管", e == TRUE, (e ? L"eat" : L"pass"));

    // 5) 无效编码回退原始字母（不吞掉前一个字母）
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'k', 0, &e);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'z', 0, &e);
    check("无候选编码：整串字母原样上屏 kz", e && ctx.doc == base + L"kz" && ctx.activeComp == nullptr && !windowVisible(), ctx.doc);
    base = ctx.doc;

    // 6) 满 4 码继续输入：先上屏当前候选，再以新字母开启下一段编码
    typeCode(sink.get(), ctx, L"khlg");
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), 'k', 0, &e);
    check("满 4 码再按字母：提交后开启新编码 k", e && ctx.doc == base + L"中国k" && ctx.activeComp != nullptr, ctx.doc);
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_ESCAPE, 0, &e);
    check("取消新编码后保持已上屏文字", ctx.doc == base + L"中国", ctx.doc);
    base = ctx.doc;

    // 7) 翻页：cccc 共 41 个候选；PageDown 后按 1 选第 11 个
    {
        std::wstring exp = rankedWord(10);
        typeCode(sink.get(), ctx, L"cccc");
        check("输入 cccc 预编辑", ctx.doc == base + L"cccc", ctx.doc);
        sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_NEXT, 0, &e);
        sink->OnKeyDown(static_cast<ITfContext*>(&ctx), '1', 0, &e);
        check("PageDown 翻页后数字 1 选第 11 个", e && ctx.doc == base + exp, ctx.doc + L" expect " + base + exp);
        base = ctx.doc;
    }

    // 8) 方向键移动高亮：cccc + 右 + 右 + 空格 -> 第 3 个
    {
        std::wstring exp = rankedWord(2);
        typeCode(sink.get(), ctx, L"cccc");
        sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_RIGHT, 0, &e);
        sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_RIGHT, 0, &e);
        sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_SPACE, 0, &e);
        check("方向键移动高亮后空格上屏第 3 个", e && ctx.doc == base + exp, ctx.doc + L" expect " + base + exp);
        base = ctx.doc;
    }

    // 9) 0 选当前页第 10 个
    {
        std::wstring exp = rankedWord(9);
        typeCode(sink.get(), ctx, L"cccc");
        sink->OnKeyDown(static_cast<ITfContext*>(&ctx), '0', 0, &e);
        check("数字 0 选第 10 个候选", e && ctx.doc == base + exp, ctx.doc + L" expect " + base + exp);
        base = ctx.doc;
    }

    // 10) 回车提交高亮候选（等价空格）
    {
        std::wstring exp = L"中国";
        typeCode(sink.get(), ctx, L"khlg");
        sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_RETURN, 0, &e);
        check("回车提交首选", e && ctx.doc == base + exp, ctx.doc + L" expect " + base + exp);
        base = ctx.doc;
    }

    // 11) 焦点切换取消进行中的编码
    typeCode(sink.get(), ctx, L"khl");
    sink->OnSetFocus(FALSE);
    check("失去焦点：取消编码并清除预编辑", ctx.doc == base && ctx.activeComp == nullptr && !windowVisible(), ctx.doc);
    sink->OnTestKeyDown(static_cast<ITfContext*>(&ctx), VK_SPACE, 0, &eaten);
    check("取消后空格不再被输入法拦截", eaten == FALSE);

    // 12) 组合被系统终止：状态复位，后续输入仍可用
    typeCode(sink.get(), ctx, L"khl");
    check("外部终止前预编辑存在", ctx.doc == base + L"khl" && ctx.activeComp != nullptr, ctx.doc);
    compSink->OnCompositionTerminated(0, ctx.activeComp);
    // 模拟应用自行清除组合文字
    ctx.doc = base;
    ctx.selStart = ctx.selEnd = (int)base.size();
    check("外部终止后候选窗隐藏", !windowVisible());
    typeCode(sink.get(), ctx, L"khlg");
    sink->OnKeyDown(static_cast<ITfContext*>(&ctx), VK_SPACE, 0, &e);
    check("外部终止后可继续正常输入", e && ctx.doc == base + L"中国", ctx.doc);
    base = ctx.doc;

    // 13) 用户词库包含学习记录
    {
        FILE* f = _wfopen((g_home + L"\\user.dict").c_str(), L"rb");
        bool has = false;
        if (f) {
            char buf[8192] = {};
            size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            fclose(f);
            std::string s(buf, n);
            has = s.find("khlg\t中国\t") != std::string::npos;
        }
        check("user.dict 持久化学习记录", has);
    }

    tip->Deactivate();
    sink.Release();
    compSink.Release();
    provider.Release();
    tip.Release();
    unk.Release();
    cf.Release();
    CoUninitialize();

    DeleteFileW((g_home + L"\\user.dict").c_str());
    DeleteFileW((g_home + L"\\settings.ini").c_str());
    RemoveDirectoryW(g_home.c_str());

    printf("\n=== input_probe: %d passed, %d failed ===\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
