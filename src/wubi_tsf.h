#pragma once
#include "common.h"
#include "com_ptr.h"
#include "candidate.h"
#include "displayattr.h"
#include "ipc.h"
#include <deque>

// ---- ITfTextInputProcessorEx ----
// 项目自带的 msctf.h（MinGW 版本）里没有这个接口，但它对 Chromium/Electron/UWP
// 这类"沉浸式"宿主是必需的：TSF 在沉浸式场景下通过 ActivateEx(dwFlags) 激活文本
// 服务，而不是 ITfTextInputProcessor::Activate。只实现后者时，这类宿主拿不到服务，
// 表现为输入法切过去没反应。
// {6D8DB1E3-5B5C-44A8-8F3C-F4F77DCF6F1B}
#ifndef __ITfTextInputProcessorEx_INTERFACE_DEFINED__
#define __ITfTextInputProcessorEx_INTERFACE_DEFINED__
DEFINE_GUID(IID_ITfTextInputProcessorEx, 0x6d8db1e3, 0x5b5c, 0x44a8, 0x8f,0x3c, 0xf4,0xf7,0x7d,0xcf,0x6f,0x1b);
#if defined(__cplusplus) && !defined(CINTERFACE)
MIDL_INTERFACE("6d8db1e3-5b5c-44a8-8f3c-f4f77dcf6f1b")
ITfTextInputProcessorEx : public ITfTextInputProcessor
{
    virtual HRESULT STDMETHODCALLTYPE ActivateEx(
        ITfThreadMgr *ptim,
        TfClientId tid,
        DWORD dwFlags) = 0;
};
#endif
#endif

// 五笔 TSF 文本服务（薄壳）：
//   · 只做 TSF 胶水：键盘事件采集、内嵌预编辑、提交上屏、候选窗渲染
//   · 所有输入逻辑（词库/编码/学习/排序/分页状态）在引擎进程 WubiEngine.exe 里，
//     通过命名管道 IPC 调用 —— 升级引擎不必重启宿主程序（与大厂输入法同构）
class WubiTextService :
    public ITfTextInputProcessorEx,
    public ITfKeyEventSink,
    public ITfEditSession,
    public ITfCompositionSink,
    public IWubiDisplayAttributeProvider
{
public:
    WubiTextService();
    virtual ~WubiTextService();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfTextInputProcessor
    STDMETHODIMP Activate(ITfThreadMgr* ptim, TfClientId tid) override;
    STDMETHODIMP Deactivate() override;

    // ITfTextInputProcessorEx（沉浸式宿主走这里）
    STDMETHODIMP ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) override;

    // ITfKeyEventSink
    STDMETHODIMP OnSetFocus(BOOL fForeground) override;
    STDMETHODIMP OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) override;
    STDMETHODIMP OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) override;

    // ITfEditSession
    STDMETHODIMP DoEditSession(TfEditCookie ec) override;

    // ITfCompositionSink
    STDMETHODIMP OnCompositionTerminated(TfEditCookie ecWrite, ITfComposition* pComposition) override;

    // ITfDisplayAttributeProvider
    STDMETHODIMP EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** ppEnum) override;
    STDMETHODIMP GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo** ppInfo) override;

private:
    enum class EditOp { None, UpdatePreedit, CommitText, CancelPreedit, SetOpenClose, SetConversion };
    struct PendingEdit {
        EditOp         op = EditOp::None;
        std::wstring   text;
        ComPtr<ITfContext> ctx;
    };

    // 引擎桥接
    bool ensureEngine();
    void requestKey(WPARAM vk, wubi_ipc::KeyPhase phase, wubi_ipc::KeyReply& out, bool* ok);
    void applyReply(const wubi_ipc::KeyReply& r, ITfContext* pic = nullptr);
    void requestFocus(bool gained);
    uint32_t currentMods() const;

    void ensureEditQueueHealthy();   // 异步编辑会话长期未执行时的兜底
    void showCandidateWindow(const wubi_ipc::KeyReply& r);
    bool focusedFallbackAnchor(int& x, int& top, int& bottom);
    // 外观设置（字号/配色）热加载：settings.ini 一变，下一次按键就应用
    void refreshUiSettings();

    // 编辑会话
    bool beginEdit(ITfContext* ctx, EditOp op, const std::wstring& text,
                   bool allowInject = true);
    void doUpdatePreedit(TfEditCookie ec, ITfContext* ctx, const std::wstring& text);
    void doCommitText(TfEditCookie ec, ITfContext* ctx, const std::wstring& text);
    void doCancelPreedit(TfEditCookie ec, ITfContext* ctx);
    void doSetOpenClose(TfEditCookie ec, ITfContext* ctx, const std::wstring& value);
    void doSetConversion(TfEditCookie ec, ITfContext* ctx, const std::wstring& value);
    bool startComposition(TfEditCookie ec, ITfContext* ctx);
    void releaseCompositionRefs();
    void applyDisplayAttr(TfEditCookie ec, ITfContext* ctx, ITfRange* range);
    void clearDisplayAttr(TfEditCookie ec, ITfContext* ctx, ITfRange* range);
    void setSelectionAtRangeEnd(TfEditCookie ec, ITfContext* ctx, ITfRange* range);
    bool captureCaretFromRange(TfEditCookie ec, ITfContext* ctx, ITfRange* range,
                               bool endOfRange = false);
    void captureCaretFromSelection(TfEditCookie ec, ITfContext* ctx);
    ComPtr<ITfContext> focusContext();

    LONG          refCount_ = 1;
    ITfThreadMgr* threadMgr_ = nullptr;
    TfClientId    clientId_ = 0;

    // TSF 功能提供者（系统的「语言选项 → 选项」按钮靠它回调 ITfFnConfigure::Show）
    IUnknown*     funcProvider_ = nullptr;
    DWORD         funcCookie_   = 0;

    wubi_ipc::PipeClient  pipe_;
    CandidateWindow       candWnd_;

    // TSF 内嵌预编辑（ITfComposition）
    ComPtr<ITfComposition> comp_;
    ComPtr<ITfRange>       compRange_;
    ComPtr<ITfContext>     compCtx_;
    bool                   compActive_ = false;
    bool                   compUnsupported_ = false;
    TfGuidAtom             attrAtom_ = 0;

    // 编辑会话队列
    void clearPendingEdits();
    std::deque<PendingEdit> pending_;
    bool                 asyncInFlight_ = false;
    uint64_t             asyncStarted_ = 0;
    bool                 caretValid_ = false;
    int                  caretX_ = 0, caretTop_ = 0, caretBottom_ = 0;
    ComPtr<ITfContext>   caretCtx_;   // 上述光标所属的编辑上下文，换输入框即失效

    // 最近一次引擎裁决（供候选窗点击回填）
    wubi_ipc::KeyReply   lastReply_;

    // settings.ini 的修改戳：用于外观设置热加载（0 表示尚未读取过）
    uint64_t             uiStamp_ = 0;
};

// COM 类工厂
class WubiClassFactory : public IClassFactory {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;
    STDMETHODIMP CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppv) override;
    STDMETHODIMP LockServer(BOOL fLock) override;
private:
    LONG refCount_ = 1;
};

extern LONG g_serverLocks;
extern HINSTANCE g_hInst;
