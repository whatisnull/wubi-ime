#include "pch.h"
#include "wubi_tsf.h"
#include "functionprovider.h"
#include "settings.h"
#include <algorithm>
#include <string>
#include <new>
#include <stdarg.h>

LONG g_serverLocks = 0;
HINSTANCE g_hInst = nullptr;

// 候选翻页键：'=' / '+'、PageDown 下一页；'-' / '_'、PageUp 上一页。
// VK_OEM_PLUS / VK_OEM_MINUS 不带 Shift 就是 '=' / '-'，带 Shift 就是 '+' / '_'，
// 两种都算 —— 编码状态下用户按它们只可能是想翻页（微软五笔、搜狗五笔一致）。
static inline bool isPageKey(WPARAM vk) {
    return vk == VK_OEM_PLUS || vk == VK_OEM_MINUS ||
           vk == VK_NEXT     || vk == VK_PRIOR;
}

// 数字选词键 -> 页内格位（1..9 -> 0..8，0 -> 9）
static inline int digitSlot(WPARAM vk) {
    if (vk >= '1' && vk <= '9') return (int)(vk - '1');
    if (vk == '0')              return 9;
    return -1;
}

static inline bool isArrowKey(WPARAM vk) {
    return vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN;
}

// msctf.h（WIDL 生成）没有声明这个隔间 GUID，只在 msctf.idl 里有；实体在 guids.cpp
EXTERN_C const GUID GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION;

// ---------- 调试跟踪（WUBI_TRACE=1 或 HKCU\Software\WubiIME\Trace=1 时写 %TEMP%\wubi_trace.log）----------
// 输入法跑在宿主进程里，改不到它的环境变量，所以另给一个注册表开关，
// 随时能开能关，不必碰宿主进程的启动环境。
static bool wubiTraceEnabled() {
    // 注册表开关每次现读：可以随时开/关，不用重启宿主应用（宿主进程的环境变量改不了）。
    // 一次 RegQueryValueEx 是微秒级，按键路径上完全可以接受。
    HKEY hk = nullptr;
    DWORD v = 0, cb = (DWORD)sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\WubiIME", 0, KEY_READ, &hk) == ERROR_SUCCESS) {
        bool on = (RegQueryValueExW(hk, L"Trace", nullptr, nullptr, (LPBYTE)&v, &cb) == ERROR_SUCCESS && v == 1);
        RegCloseKey(hk);
        if (on) return true;
    }
    static int envCached = -1;
    if (envCached < 0) {
        wchar_t buf[8] = {};
        envCached = (GetEnvironmentVariableW(L"WUBI_TRACE", buf, 8) > 0 && buf[0] == L'1') ? 1 : 0;
    }
    return envCached == 1;
}

static void wubiTrace(const char* fmt, ...) {
    if (!wubiTraceEnabled()) return;

    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnprintf(line, sizeof(line) - 4, fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    line[n] = '\r';
    line[n + 1] = '\n';

    wchar_t tmp[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, tmp)) return;
    std::wstring path = std::wstring(tmp) + L"wubi_trace.log";
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(h, line, (DWORD)(n + 2), &written, nullptr);
    CloseHandle(h);
}

// ---------- 上屏兜底 ----------
// CommitText 投递后若 150ms 内编辑会话仍未执行（部分 Chromium/Electron 宿主会丢队列），
// 用 SendInput 注入 Unicode 保证字一定落进文档；会话正常执行则撤销注入，避免重复。
namespace {

SRWLOCK      g_injectLock = SRWLOCK_INIT;
std::wstring g_pendingInject;
uint64_t     g_pendingTick = 0;
HANDLE       g_injectEvent = nullptr;

void injectUnicodeNow(const std::wstring& s) {
    for (wchar_t ch : s) {
        INPUT in[2] = {};
        in[0].type = INPUT_KEYBOARD;
        in[0].ki.wScan = ch;
        in[0].ki.dwFlags = KEYEVENTF_UNICODE;
        in[1] = in[0];
        in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
    }
}

DWORD WINAPI injectorThreadProc(LPVOID) {
    for (;;) {
        WaitForSingleObject(g_injectEvent, INFINITE);
        Sleep(150);
        std::wstring text;
        AcquireSRWLockExclusive(&g_injectLock);
        if (!g_pendingInject.empty() && GetTickCount64() - g_pendingTick >= 140)
            text.swap(g_pendingInject);
        ReleaseSRWLockExclusive(&g_injectLock);
        if (!text.empty()) injectUnicodeNow(text);
    }
    return 0;
}

void armInjectText(const std::wstring& text) {
    if (text.empty()) return;
    static bool started = false;
    if (!started) {
        started = true;
        g_injectEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (g_injectEvent) CreateThread(nullptr, 0, injectorThreadProc, nullptr, 0, nullptr);
    }
    if (!g_injectEvent) return;
    AcquireSRWLockExclusive(&g_injectLock);
    g_pendingInject = text;
    g_pendingTick = GetTickCount64();
    ReleaseSRWLockExclusive(&g_injectLock);
    SetEvent(g_injectEvent);
}

void confirmInjectText() {
    AcquireSRWLockExclusive(&g_injectLock);
    g_pendingInject.clear();
    ReleaseSRWLockExclusive(&g_injectLock);
}

}  // namespace

// ================= WubiTextService =================
WubiTextService::WubiTextService() {}
WubiTextService::~WubiTextService() {}

STDMETHODIMP WubiTextService::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown)
        *ppv = static_cast<IUnknown*>(static_cast<ITfTextInputProcessorEx*>(this));
    else if (riid == IID_ITfTextInputProcessorEx) *ppv = static_cast<ITfTextInputProcessorEx*>(this);
    else if (riid == IID_ITfTextInputProcessor) *ppv = static_cast<ITfTextInputProcessor*>(this);
    else if (riid == IID_ITfKeyEventSink)       *ppv = static_cast<ITfKeyEventSink*>(this);
    else if (riid == IID_ITfEditSession)        *ppv = static_cast<ITfEditSession*>(this);
    else if (riid == IID_ITfCompositionSink)    *ppv = static_cast<ITfCompositionSink*>(this);
    else if (riid == IID_WubiDisplayAttributeProvider)
        *ppv = static_cast<IWubiDisplayAttributeProvider*>(this);
    else return E_NOINTERFACE;
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) WubiTextService::AddRef() { return InterlockedIncrement(&refCount_); }
STDMETHODIMP_(ULONG) WubiTextService::Release() {
    ULONG r = InterlockedDecrement(&refCount_);
    if (r == 0) delete this;
    return r;
}

uint32_t WubiTextService::currentMods() const {
    uint32_t m = 0;
    if (GetKeyState(VK_SHIFT) & 0x8000)   m |= wubi_ipc::kModShift;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= wubi_ipc::kModCtrl;
    if (GetKeyState(VK_MENU) & 0x8000)    m |= wubi_ipc::kModAlt;
    if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000))
        m |= wubi_ipc::kModWin;
    // 大写锁定（CapsLock 灯亮）：必须传给引擎，否则锁定状态下仍然往五笔编码里塞字母。
    // VK_CAPITAL 的低位是"锁定"状态，与按下/抬起无关，切窗口后依然有效。
    if (GetKeyState(VK_CAPITAL) & 1) m |= wubi_ipc::kModCaps;
    return m;
}

// 外观设置热加载。原来 CandidateWindow::setSettings() 全项目没有任何调用者，
// 于是「外观设置」里的字号和配色从来没进过候选窗——界面上改了，候选窗不变。
// 这里用文件修改戳做热加载：设置程序一保存，下一次按键就生效，不需要重装或重启。
void WubiTextService::refreshUiSettings() {
    const std::wstring path = userSettingsPath();
    const uint64_t stamp = fileStamp(path);
    if (stamp != 0 && stamp == uiStamp_) return;
    uiStamp_ = stamp;
    UiSettings s = loadUiSettings(path);
    candWnd_.setSettings(s.fontScale, s.theme);
}

bool WubiTextService::ensureEngine() {
    if (pipe_.alive()) return true;
    if (!pipe_.connect(1500)) {
        wubiTrace("ENGINE connect failed");
        return false;
    }
    uint32_t entries = 0;
    if (!pipe_.hello(&entries)) {
        pipe_.disconnect();
        wubiTrace("ENGINE hello failed");
        return false;
    }
    wubiTrace("ENGINE connected entries=%u", entries);
    return true;
}

// 沉浸式宿主（Chromium/Electron/UWP）走 ActivateEx。dwFlags 目前只有
// TF_TMF_IMMERSIVEMODE 一种语义；候选窗是我们自绘的普通窗口，不依赖 TSF 的
// UIElement，所以沉浸式与普通模式激活后的行为一致，直接转调 Activate。
STDMETHODIMP WubiTextService::ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) {
    (void)dwFlags;
    return Activate(ptim, tid);
}

STDMETHODIMP WubiTextService::Activate(ITfThreadMgr* ptim, TfClientId tid) {
    threadMgr_ = ptim;
    clientId_ = tid;
    if (!ptim) return E_INVALIDARG;

    ComPtr<ITfKeystrokeMgr> keystroke;
    if (SUCCEEDED(ptim->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&keystroke))) &&
        keystroke) {
        keystroke->AdviseKeyEventSink(tid, static_cast<ITfKeyEventSink*>(this), TRUE);
    }

    attrAtom_ = 0;
    {
        ComPtr<ITfCategoryMgr> cat;
        if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&cat))) && cat) {
            TfGuidAtom atom = 0;
            if (SUCCEEDED(cat->RegisterGUID(GUID_WubiDisplayAttr, &atom))) attrAtom_ = atom;
        }
    }

    compUnsupported_ = false;
    releaseCompositionRefs();
    compActive_ = false;
    asyncStarted_ = 0;

    // 功能提供者：挂到线程管理器上。系统的「语言选项 → 王的五笔 86 → 选项」
    // 会 GetFunctionProvider(CLSID_WubiIME) 取到它，再要 ITfFnConfigure 打开设置。
    if (!funcProvider_) funcProvider_ = CreateWubiFunctionProvider();
    if (funcProvider_ && !funcCookie_) {
        ComPtr<ITfSource> src;
        if (SUCCEEDED(ptim->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&src))) && src) {
            DWORD cookie = 0;
            if (SUCCEEDED(src->AdviseSink(IID_ITfFunctionProvider, funcProvider_, &cookie)))
                funcCookie_ = cookie;
        }
    }

    // 连接引擎进程（逻辑与词库都在那边）
    ensureEngine();

    candWnd_.create(g_hInst ? g_hInst : GetModuleHandleW(nullptr));
    uiStamp_ = 0;              // 每次激活都重新读一次外观设置
    refreshUiSettings();
    candWnd_.onPick = [this](int idx) {
        if (!pipe_.alive()) return;
        uint32_t global = lastReply_.pageStart + (uint32_t)(idx < 0 ? 0 : idx);
        wubi_ipc::KeyReply rep;
        if (pipe_.pick(global, rep, 500)) {
            ComPtr<ITfContext> ctx = focusContext();
            applyReply(rep, ctx.get());
        }
    };
    return S_OK;
}

STDMETHODIMP WubiTextService::Deactivate() {
    wubiTrace("DEACTIVATE");
    if (pipe_.alive()) {
        pipe_.focus(false);
        pipe_.disconnect();
    }
    if (threadMgr_) {
        ComPtr<ITfKeystrokeMgr> keystroke;
        if (SUCCEEDED(threadMgr_->QueryInterface(IID_ITfKeystrokeMgr,
                                                 reinterpret_cast<void**>(&keystroke))) && keystroke) {
            keystroke->UnadviseKeyEventSink(clientId_);
        }
        // 摘掉功能提供者
        if (funcCookie_) {
            ComPtr<ITfSource> src;
            if (SUCCEEDED(threadMgr_->QueryInterface(IID_ITfSource,
                                                     reinterpret_cast<void**>(&src))) && src) {
                src->UnadviseSink(funcCookie_);
            }
            funcCookie_ = 0;
        }
    }
    if (funcProvider_) { funcProvider_->Release(); funcProvider_ = nullptr; }
    clearPendingEdits();
    candWnd_.destroy();
    releaseCompositionRefs();
    caretValid_ = false;
    caretCtx_.Release();
    compActive_ = false;
    threadMgr_ = nullptr;
    clientId_ = 0;
    return S_OK;
}

STDMETHODIMP WubiTextService::OnSetFocus(BOOL fg) {
    wubiTrace("SETFOCUS fg=%d preedit=%u compActive=%d", fg ? 1 : 0,
              (unsigned)lastReply_.preedit.size(), compActive_ ? 1 : 0);
    if (fg) {
        // 这里不清 pending：刚排队的提交（上屏文字 / 编码落地）还要执行，清掉就等于
        // 把用户打的字扔了。队列卡死由 ensureEditQueueHealthy 的 1.5s 超时兜底。
        if (pipe_.alive()) pipe_.focus(true);
        return S_OK;
    }

    // 光标离开：结束本次输入，未上屏的编码作废 —— 与微软五笔一致。
    // 光标缓存一并清掉，下一次输入重新取光标，避免把旧窗口的位置带过去。
    caretValid_ = false;
    caretCtx_.Release();
    // 两件事都要做全，缺一个就会「状态没结束」：
    //   ① 让引擎清编码，并把它的新状态接回来（否则壳还记着 code=dd，
    //      之后按个退格，候选窗又会冒出来）；
    //   ② 显式 CancelPreedit 收掉文档里的组合（不能只丢引用等 TSF 事后回收，
    //      那样时机不确定，会出现编码残影或焦点切回来编码又冒出来）。
    wubi_ipc::KeyReply rep;
    bool gotRep = false;
    if (pipe_.alive()) gotRep = pipe_.focus(false, &rep);
    if (gotRep) lastReply_ = rep;          // 同步为引擎的新状态（编码已清空）
    else        lastReply_.preedit.clear(); // 通道没回：至少别留着旧编码文本

    if (compActive_) {
        ComPtr<ITfContext> ctx = compCtx_;
        if (!ctx) ctx = focusContext();
        if (ctx) {
            beginEdit(ctx, EditOp::CancelPreedit, L"");
        } else {
            releaseCompositionRefs();
            compActive_ = false;
        }
    }
    candWnd_.hide();
    return S_OK;
}

void WubiTextService::ensureEditQueueHealthy() {
    if (!asyncInFlight_) return;
    if (GetTickCount64() - asyncStarted_ < 1500) return;
    // 异步会话长期未执行：放弃它，避免输入法「哑死」。
    // 但绝不能顺带 releaseCompositionRefs()：组合一旦成了孤儿，TSF 终止它时会把
    // 里面的编码文字一起回滚，用户打的字母就凭空少掉（点一下鼠标丢几个字符就是这来的）。
    // 组合引用留着没有副作用 —— 下一次 preedit 更新会 SetText 覆盖同一段，正常复用。
    asyncInFlight_ = false;
    pending_.clear();
}

void WubiTextService::requestKey(WPARAM vk, wubi_ipc::KeyPhase phase,
                                 wubi_ipc::KeyReply& out, bool* ok) {
    *ok = false;
    if (!ensureEngine()) return;
    wubi_ipc::KeyRequest req;
    req.vk    = (uint32_t)vk;
    req.mods  = currentMods();
    req.phase = (uint32_t)phase;
    *ok = pipe_.key(req, out, 500);
    if (!*ok) pipe_.disconnect();
}

// 光标矩形没拿到时的兜底：从系统焦点控件/前台窗口/屏幕工作区取参照，
// 绝不使用鼠标坐标（鼠标停在屏幕另一角时候选窗不能跟着跑）。
bool WubiTextService::focusedFallbackAnchor(int& x, int& top, int& bottom) {
    HWND fg = GetForegroundWindow();
    if (fg) {
        GUITHREADINFO gti = {};
        gti.cbSize = sizeof(gti);
        const DWORD tid = GetWindowThreadProcessId(fg, nullptr);
        HWND target = nullptr;
        if (tid && GetGUIThreadInfo(tid, &gti)) {
            if (gti.hwndCaret) {
                RECT rc = gti.rcCaret;
                POINT a = { rc.left, rc.top };
                POINT b = { rc.right, rc.bottom };
                if (ClientToScreen(gti.hwndCaret, &a) && ClientToScreen(gti.hwndCaret, &b) &&
                    b.y > a.y && b.x >= a.x) {
                    x = a.x;
                    top = a.y;
                    bottom = b.y;
                    return true;
                }
            }
            if (gti.hwndFocus) target = gti.hwndFocus;
        }
        if (!target) target = fg;
        RECT wr = {};
        if (GetWindowRect(target, &wr) && wr.right > wr.left && wr.bottom > wr.top) {
            const int h = wr.bottom - wr.top;
            const int lineH = h < 24 ? (h > 1 ? h : 20) : 24;
            x = wr.left + 8;
            bottom = wr.bottom - 4;
            top = bottom - lineH;
            if (top < wr.top) top = wr.top;
            if (bottom > top) return true;
        }
    }
    RECT wa = {};
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0) &&
        wa.right > wa.left && wa.bottom > wa.top) {
        x = wa.left + 16;
        bottom = wa.bottom - 16;
        top = bottom > wa.top + 20 ? bottom - 20 : wa.top;
        return true;
    }
    return false;
}

void WubiTextService::showCandidateWindow(const wubi_ipc::KeyReply& r) {
    if (r.candidates.empty()) { candWnd_.hide(); return; }

    int x, top, bottom;
    if (caretValid_) {
        x = caretX_; top = caretTop_; bottom = caretBottom_;
    } else if (!focusedFallbackAnchor(x, top, bottom)) {
        x = 16; top = 0; bottom = 20;
    }

    std::vector<Candidate> items;
    items.reserve(r.candidates.size());
    for (auto& w : r.candidates) {
        Candidate c;
        c.text   = w;
        c.weight = 0.0;
        items.push_back(std::move(c));
    }
    const bool sameCode = candWnd_.show(x, top, bottom, wideToUtf8(r.code), items);

    if (!sameCode) {
        // 新编码：从引擎给的选中项开始（正常就是第 1 个）
        int local = (int)r.selIndex - (int)r.pageStart;
        if (local < 0) local = 0;
        candWnd_.model().sel = local;
        candWnd_.model().clamp();
    }
    // 同一编码：保留壳自己的页码和展开状态，不再被引擎的 selIndex 拉回第 1 页
    candWnd_.refresh();
}

ComPtr<ITfContext> WubiTextService::focusContext() {
    ComPtr<ITfContext> out;
    if (!threadMgr_) return out;
    ComPtr<ITfDocumentMgr> dm;
    if (SUCCEEDED(threadMgr_->GetFocus(&dm)) && dm) {
        ComPtr<ITfContext> ctx;
        if (SUCCEEDED(dm->GetTop(&ctx)) && ctx) out = ctx;
    }
    return out;
}

void WubiTextService::applyReply(const wubi_ipc::KeyReply& r, ITfContext* pic) {
    ComPtr<ITfContext> ctx;
    if (pic) ctx = pic;
    else     ctx = focusContext();
    ITfContext* c = ctx.get();

    // 换到另一个输入框/上下文：旧光标位置不能再用
    if (caretValid_ && c && caretCtx_.get() != c) {
        caretValid_ = false;
        caretCtx_.Release();
    }

    wubiTrace("REPLY commit=%u preedit=%u code=%u cancel=%d eat=%d cand=%d pg=%u",
              (unsigned)r.commit.size(), (unsigned)r.preedit.size(),
              (unsigned)r.code.size(), (int)r.cancelPreedit, (int)r.eaten,
              (int)r.showCand, (unsigned)r.pageStart);

    // 1) 上屏 / 取消 / 更新内嵌预编辑
    if (!r.commit.empty()) {
        // 组合的结束交给 doCommitText：它会先把预编辑原地换成上屏文字，再 EndComposition。
        // 这里绝不能提前 releaseCompositionRefs() —— 那会让组合变成孤儿，TSF 在终止
        // 孤儿组合时会把里面的编码文字一并回滚。异步会话还没排到就丢引用的话，
        // 用户看到的就是「刚打的几个字母凭空少掉」。
        if (c) beginEdit(c, EditOp::CommitText, r.commit);
        // 没有焦点时不动组合引用：保留下来，下次 preedit 直接覆盖同一段。
        // 这里 release 会让组合变孤儿，TSF 回收时连编码文字一起抹掉。
        caretValid_ = false;
        caretCtx_.Release();
    } else if (r.cancelPreedit) {
        // 同上：取消也由 doCancelPreedit 自己 SetText 空串 + EndComposition
        if (compActive_ && c) beginEdit(c, EditOp::CancelPreedit, L"");
        caretValid_ = false;
        caretCtx_.Release();
    } else if (!r.preedit.empty()) {
        if (c) beginEdit(c, EditOp::UpdatePreedit, r.preedit);
        // 这里不能立刻把 caretValid_ 清掉：编辑会话在部分 Chromium/Electron
        // 宿主中是异步执行的，候选窗马上要定位，应该先用同一输入框上次的
        // 光标矩形，等 doUpdatePreedit 拿到新矩形后再 updateAnchor 校正。
    }

    // 2) 候选窗
    if (r.showCand) showCandidateWindow(r);
    else            candWnd_.hide();

    // 3) 系统「中文/英文」状态
    if (r.setConversion && c)
        beginEdit(c, EditOp::SetConversion, r.zhMode ? L"1" : L"0");

    lastReply_ = r;
}

STDMETHODIMP WubiTextService::OnTestKeyDown(ITfContext*, WPARAM wParam, LPARAM, BOOL* pfEaten) {
    if (!pfEaten) return E_POINTER;
    *pfEaten = FALSE;
    // 注入的 Unicode 事件必须原样放行，否则上屏兜底会自锁
    if (wParam == VK_PACKET) return S_OK;

    // 翻页键优先接管，对齐微软五笔 / 搜狗五笔：
    //   '=' 或 '+'（VK_OEM_PLUS）、PageDown  → 下一页
    //   '-' 或 '_'（VK_OEM_MINUS）、PageUp   → 上一页
    // 必须在 Test 阶段就返回 TRUE：TSF 若在此放行，键会直接交给应用，
    // 后面的 OnKeyDown 根本不会回调，翻页就没机会执行。
    // 候选窗显示期间，翻页 / 方向 / 数字选词都由壳接管，先在 Test 阶段答复"已吃"，
    // 否则 TSF 会把键直接交给应用，OnKeyDown 根本不会回调。
    if (candWnd_.isVisible() &&
        (isPageKey(wParam) || isArrowKey(wParam) || digitSlot(wParam) >= 0)) {
        *pfEaten = TRUE;
        return S_OK;
    }

    ensureEditQueueHealthy();

    wubi_ipc::KeyReply rep;
    bool ok = false;
    requestKey(wParam, wubi_ipc::PHASE_TEST, rep, &ok);
    if (!ok) return S_OK;                     // 引擎不可用：放行，绝不阻塞打字

    *pfEaten = rep.eaten ? TRUE : FALSE;
    wubiTrace("TEST vk=%u -> %s", (unsigned)wParam, rep.eaten ? "EAT" : "pass");
    return S_OK;
}

STDMETHODIMP WubiTextService::OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM, BOOL* pfEaten) {
    if (!pfEaten) return E_POINTER;
    *pfEaten = FALSE;
    if (!pic) return S_OK;

    refreshUiSettings();   // 改完外观设置，下一次按键就应用

    // ---- 候选窗显示期间，这些键全部由壳处理：只改候选窗状态，不动编码、不写文档 ----
    // 分页、展开、高亮都属于壳的状态（引擎只下发全量候选并按索引上屏）。
    // 交给引擎就会出问题：引擎不维护页号（pageStart 恒 0），翻过页再按 1..0 或空格，
    // 会选到第一页的字。
    if (candWnd_.isVisible()) {
        // 翻页：'=' / '+' / PageDown 下一页，'-' / '_' / PageUp 上一页（微软五笔、搜狗一致）
        if (isPageKey(wParam)) {
            const bool next  = (wParam == VK_OEM_PLUS || wParam == VK_NEXT);
            const bool moved = next ? candWnd_.pageNext() : candWnd_.pagePrev();
            *pfEaten = TRUE;                 // 到头也吞，编码状态下不该把 '-' '=' 打进输入框
            wubiTrace("PAGE vk=%u %s moved=%d", (unsigned)wParam, next ? "next" : "prev", (int)moved);
            return S_OK;
        }
        // 方向键：在候选网格里移动高亮（自动跨页）
        if (isArrowKey(wParam)) {
            const int dc = (wParam == VK_LEFT) ? -1 : (wParam == VK_RIGHT ? 1 : 0);
            const int dr = (wParam == VK_UP)   ? -1 : (wParam == VK_DOWN  ? 1 : 0);
            candWnd_.moveSel(dc, dr);
            *pfEaten = TRUE;
            return S_OK;
        }
        // 数字选词：必须用壳的页码换算全局索引
        const int slot = digitSlot(wParam);
        if (slot >= 0) {
            *pfEaten = TRUE;                 // 该格没有候选也吞掉，别让数字落进文档
            const int global = candWnd_.model().pageStart() + slot;
            if (global >= 0 && global < (int)candWnd_.model().items.size() && pipe_.alive()) {
                wubi_ipc::KeyReply pickRep;
                if (pipe_.pick((uint32_t)global, pickRep, 500)) {
                    ComPtr<ITfContext> ctx = focusContext();
                    applyReply(pickRep, ctx.get());
                }
            }
            return S_OK;
        }
        // 空格 / 回车：上屏当前高亮，同样由壳算索引
        if (wParam == VK_SPACE || wParam == VK_RETURN) {
            *pfEaten = TRUE;
            const int global = candWnd_.model().sel;
            if (global >= 0 && global < (int)candWnd_.model().items.size() && pipe_.alive()) {
                wubi_ipc::KeyReply pickRep;
                if (pipe_.pick((uint32_t)global, pickRep, 500)) {
                    ComPtr<ITfContext> ctx = focusContext();
                    applyReply(pickRep, ctx.get());
                }
            }
            return S_OK;
        }
    }

    ensureEditQueueHealthy();

    wubi_ipc::KeyReply rep;
    bool ok = false;
    requestKey(wParam, wubi_ipc::PHASE_DOWN, rep, &ok);
    if (!ok) return S_OK;

    *pfEaten = rep.eaten ? TRUE : FALSE;
    applyReply(rep, pic);
    wubiTrace("DOWN vk=%u eaten=%d commit=%d cand=%d", (unsigned)wParam,
              rep.eaten, rep.commit.empty() ? 0 : 1, (int)rep.candidates.size());
    return S_OK;
}

STDMETHODIMP WubiTextService::OnTestKeyUp(ITfContext*, WPARAM wParam, LPARAM, BOOL* pfEaten) {
    if (!pfEaten) return E_POINTER;
    *pfEaten = FALSE;
    // Shift 抬起必须接管，否则 TSF 不回调 OnKeyUp，Shift 单击切中英不生效
    if (wParam == VK_SHIFT || wParam == VK_LSHIFT || wParam == VK_RSHIFT) *pfEaten = TRUE;
    return S_OK;
}

STDMETHODIMP WubiTextService::OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM, BOOL* pfEaten) {
    if (!pfEaten) return E_POINTER;
    *pfEaten = FALSE;
    if (wParam != VK_SHIFT && wParam != VK_LSHIFT && wParam != VK_RSHIFT) return S_OK;

    wubi_ipc::KeyReply rep;
    bool ok = false;
    requestKey(wParam, wubi_ipc::PHASE_UP, rep, &ok);
    if (!ok) return S_OK;

    applyReply(rep, pic);
    wubiTrace("UP vk=%u zh=%d", (unsigned)wParam, (int)rep.zhMode);
    return S_OK;
}

STDMETHODIMP WubiTextService::OnPreservedKey(ITfContext*, REFGUID, BOOL* pfEaten) {
    if (!pfEaten) return E_POINTER;
    *pfEaten = FALSE;
    return S_OK;
}

// ---------- 编辑会话 ----------
// 说明：同步编辑会话（TF_ES_SYNC）在按键回调内最快；但某些应用/上下文会拒绝
// 同步会话（返回 TF_E_SYNCHRONOUS），或从鼠标点选候选等非按键消息触发时也拿不到
// 同步会话。此时必须回退到异步编辑会话（TF_ES_ASYNCDONTCARE），否则“确认候选”
// 只会关掉候选窗而文字落不到应用里。
bool WubiTextService::beginEdit(ITfContext* ctx, EditOp op, const std::wstring& text,
                                bool allowInject) {
    if (!ctx) ctx = focusContext();
    if (!ctx) return false;

    PendingEdit pe;
    pe.op = op;
    pe.text = text;
    pe.ctx = ctx;

    // 已有待执行的异步会话：排队（连续的预编辑更新只保留最新一条）
    if (!pending_.empty() || asyncInFlight_) {
        if (op == EditOp::UpdatePreedit && !pending_.empty() &&
            pending_.back().op == EditOp::UpdatePreedit) {
            pending_.back().text = text;
            pending_.back().ctx = ctx;
        } else {
            pending_.push_back(pe);
        }
        return false;
    }

    // 先尝试同步会话（必须传入非空的 phrSession：部分 TSF 实现（如 Chromium）
    // 对 phrSession == nullptr 直接返回参数错误，导致所有编辑会话失败）
    pending_.push_back(pe);
    HRESULT hrSession = S_OK;
    HRESULT hr = ctx->RequestEditSession(clientId_, static_cast<ITfEditSession*>(this),
                                         TF_ES_SYNC | TF_ES_READWRITE, &hrSession);
    if (pending_.empty()) {
        wubiTrace("EDIT sync op=%d len=%u hr=0x%08X ses=0x%08X -> ran",
                  (int)op, (unsigned)text.size(), (unsigned)hr, (unsigned)hrSession);
        return SUCCEEDED(hr);
    }

    // 同步会话未执行：改用异步编辑会话（TSF 会在可写文档锁内回调 DoEditSession）
    asyncInFlight_ = true;
    asyncStarted_ = GetTickCount64();
    HRESULT hrSession2 = S_OK;
    hr = ctx->RequestEditSession(clientId_, static_cast<ITfEditSession*>(this),
                                 TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hrSession2);
    wubiTrace("EDIT async op=%d len=%u hr=0x%08X ses=0x%08X sync=0x%08X",
              (int)op, (unsigned)text.size(), (unsigned)hr, (unsigned)hrSession2,
              (unsigned)hrSession);
    // 提交类操作同时挂上注入兜底：异步会话在部分宿主里根本不回调，
    // 若 360ms 内没被 DoEditSession 确认，就把文字直接注入前台应用，保证一定上屏。
    if (op == EditOp::CommitText && allowInject) armInjectText(text);
    if (FAILED(hr)) {
        // 异步请求也失败：放弃会话队列（注入兜底已挂上，提交文字仍会落下）
        asyncInFlight_ = false;
        pending_.clear();
        return false;
    }
    return false;
}

STDMETHODIMP WubiTextService::DoEditSession(TfEditCookie ec) {
    if (pending_.empty()) return S_OK;

    PendingEdit pe = pending_.front();
    pending_.pop_front();
    const bool wasAsync = asyncInFlight_;
    if (wasAsync) asyncInFlight_ = false;
    wubiTrace("EDS enter op=%d", (int)pe.op);

    ComPtr<ITfContext> ctx = pe.ctx;
    if (!ctx) ctx = focusContext();
    if (ctx) {
        switch (pe.op) {
        case EditOp::UpdatePreedit: doUpdatePreedit(ec, ctx.get(), pe.text); break;
        case EditOp::CommitText:    doCommitText(ec, ctx.get(), pe.text); break;
        case EditOp::CancelPreedit: doCancelPreedit(ec, ctx.get()); break;
        case EditOp::SetOpenClose:  doSetOpenClose(ec, ctx.get(), pe.text); break;
    case EditOp::SetConversion: doSetConversion(ec, ctx.get(), pe.text); break;
        default: break;
        }
    }

    // 异步队列还有待处理项：继续投递下一个异步会话
    if (wasAsync && !pending_.empty()) {
        ComPtr<ITfContext> nextCtx = pending_.front().ctx;
        if (nextCtx) {
            HRESULT hrS = S_OK;
            asyncInFlight_ = true;
            HRESULT hr = nextCtx->RequestEditSession(clientId_, static_cast<ITfEditSession*>(this),
                                                     TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hrS);
            if (FAILED(hr)) {
                asyncInFlight_ = false;
                pending_.clear();
            }
        } else {
            pending_.clear();
        }
    }
    return S_OK;
}

void WubiTextService::clearPendingEdits() {
    pending_.clear();
    asyncInFlight_ = false;
}

void WubiTextService::releaseCompositionRefs() {
    compRange_.Release();
    compCtx_.Release();
    comp_.Release();
}

bool WubiTextService::startComposition(TfEditCookie ec, ITfContext* ctx) {
    if (compUnsupported_ || !ctx) return false;

    ComPtr<ITfContextComposition> cc;
    HRESULT hr = ctx->QueryInterface(IID_ITfContextComposition, reinterpret_cast<void**>(&cc));
    if (FAILED(hr) || !cc) { compUnsupported_ = true; return false; }

    TF_SELECTION sel = {};
    ULONG got = 0;
    if (FAILED(ctx->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &got)) || got == 0 || !sel.range) {
        compUnsupported_ = true;
        return false;
    }
    ComPtr<ITfRange> range;
    hr = sel.range->Clone(&range);
    sel.range->Release();
    if (FAILED(hr) || !range) { compUnsupported_ = true; return false; }
    // 组合从选区末端开始，避免预编辑覆盖/吞掉选中的原文
    range->Collapse(ec, TF_ANCHOR_END);

    ComPtr<ITfComposition> comp;
    hr = cc->StartComposition(ec, range.get(), static_cast<ITfCompositionSink*>(this), &comp);
    if (FAILED(hr) || !comp) { compUnsupported_ = true; return false; }

    ComPtr<ITfRange> cr;
    hr = comp->GetRange(&cr);
    if (FAILED(hr) || !cr) {
        comp->EndComposition(ec);
        compUnsupported_ = true;
        return false;
    }
    comp_ = comp;
    compRange_ = cr;
    compCtx_ = ctx;
    compActive_ = true;
    return true;
}

void WubiTextService::applyDisplayAttr(TfEditCookie ec, ITfContext* ctx, ITfRange* range) {
    if (!attrAtom_ || !ctx || !range) return;
    ComPtr<ITfProperty> prop;
    if (FAILED(ctx->GetProperty(GUID_PROP_ATTRIBUTE, &prop)) || !prop) return;
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = (LONG)attrAtom_;
    prop->SetValue(ec, range, &v);
}

void WubiTextService::clearDisplayAttr(TfEditCookie ec, ITfContext* ctx, ITfRange* range) {
    if (!ctx || !range) return;
    ComPtr<ITfProperty> prop;
    if (FAILED(ctx->GetProperty(GUID_PROP_ATTRIBUTE, &prop)) || !prop) return;
    prop->Clear(ec, range);
}

void WubiTextService::setSelectionAtRangeEnd(TfEditCookie ec, ITfContext* ctx, ITfRange* range) {
    if (!ctx || !range) return;
    ComPtr<ITfRange> r;
    if (FAILED(range->Clone(&r)) || !r) return;
    r->Collapse(ec, TF_ANCHOR_END);
    TF_SELECTION ts = {};
    ts.range = r.get();
    ts.style.ase = TF_AE_END;
    ctx->SetSelection(ec, 1, &ts);
}

bool WubiTextService::captureCaretFromRange(TfEditCookie ec, ITfContext* ctx,
                                                ITfRange* range, bool endOfRange) {
    if (!ctx || !range) return false;
    ComPtr<ITfContextView> view;
    if (FAILED(ctx->GetActiveView(&view)) || !view) return false;
    RECT rc = {};
    BOOL clipped = FALSE;
    if (FAILED(view->GetTextExt(ec, range, &rc, &clipped))) return false;
    if (rc.bottom <= rc.top) return false;
    const int x = endOfRange ? rc.right : rc.left;
    const int cy = (rc.top + rc.bottom) / 2;
    RECT vr = {
        GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
        GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
        GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN)
    };
    POINT center = { x, cy };
    if (!PtInRect(&vr, center)) return false;   // 忽略滚出屏幕/空矩形

    caretValid_ = true;
    caretCtx_ = ctx;
    caretX_ = x;
    caretTop_ = rc.top;
    caretBottom_ = rc.bottom;
    // 异步编辑会话里候选窗可能已先用窗口兜底显示过：拿到真实光标后立刻贴回去
    candWnd_.updateAnchor(caretX_, caretTop_, caretBottom_);
    return true;
}

void WubiTextService::captureCaretFromSelection(TfEditCookie ec, ITfContext* ctx) {
    if (!ctx) return;
    TF_SELECTION sel = {};
    ULONG got = 0;
    if (SUCCEEDED(ctx->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &got)) && got > 0 && sel.range) {
        captureCaretFromRange(ec, ctx, sel.range);
        sel.range->Release();
    }
}

void WubiTextService::doUpdatePreedit(TfEditCookie ec, ITfContext* ctx, const std::wstring& text) {
    bool haveComp = false;
    wubiTrace("DO preedit len=%u", (unsigned)text.size());

    if (compActive_ && compCtx_.get() == ctx && compRange_) {
        haveComp = true;
    } else if (compActive_) {
        // 编辑上下文已变化：释放旧上下文组合引用（TSF 通常已终止旧组合）
        releaseCompositionRefs();
        compActive_ = false;
        compUnsupported_ = false;
    }

    if (!haveComp) haveComp = startComposition(ec, ctx);

    if (haveComp && compRange_) {
        compRange_->SetText(ec, 0, text.c_str(), (LONG)text.size());
        applyDisplayAttr(ec, ctx, compRange_.get());
        ComPtr<ITfRange> endR;
        if (SUCCEEDED(compRange_->Clone(&endR)) && endR) {
            endR->Collapse(ec, TF_ANCHOR_END);
            TF_SELECTION ts = {};
            ts.range = endR.get();
            ts.style.ase = TF_AE_END;
            ctx->SetSelection(ec, 1, &ts);
            // 优先取折叠到末尾的光标矩形；部分 Chromium/Electron 宿主对折叠
            // range 返回 E_FAIL，退而取整段预编辑矩形并用右边界作为光标 x。
            if (!captureCaretFromRange(ec, ctx, endR.get()))
                captureCaretFromRange(ec, ctx, compRange_.get(), true);
        } else {
            captureCaretFromSelection(ec, ctx);
        }
    } else {
        // 应用不支持 TSF 组合：退化为仅在候选窗顶栏显示编码
        captureCaretFromSelection(ec, ctx);
    }
}

void WubiTextService::doCommitText(TfEditCookie ec, ITfContext* ctx, const std::wstring& text) {
    bool replaced = false;
    // 组合属于旧上下文（例如切换窗口后提交）：先丢弃旧引用，避免把上屏文字写进旧文档、
    // 或让旧上下文残留“khlg”这类编码文字。
    if (compActive_ && compCtx_.get() != ctx) {
        releaseCompositionRefs();
        compActive_ = false;
        compUnsupported_ = false;
    }
    wubiTrace("DO commit len=%u compActive=%d sameCtx=%d",
              (unsigned)text.size(), compActive_ ? 1 : 0,
              (compActive_ && compCtx_.get() == ctx) ? 1 : 0);

    if (compActive_ && compCtx_.get() == ctx && compRange_ && comp_) {
        // 预编辑文本原地替换为上屏文字，再结束组合：无闪烁、无多余字符
        HRESULT hrSet = compRange_->SetText(ec, 0, text.c_str(), (LONG)text.size());
        clearDisplayAttr(ec, ctx, compRange_.get());
        ComPtr<ITfRange> endR;
        if (SUCCEEDED(compRange_->Clone(&endR)) && endR) {
            endR->Collapse(ec, TF_ANCHOR_END);
            TF_SELECTION ts = {};
            ts.range = endR.get();
            ts.style.ase = TF_AE_END;
            ctx->SetSelection(ec, 1, &ts);
        }
        ComPtr<ITfComposition> local = comp_;
        local->EndComposition(ec);
        releaseCompositionRefs();
        compActive_ = false;
        compUnsupported_ = false;
        replaced = SUCCEEDED(hrSet);
        wubiTrace("DO commit via composition hrSet=0x%08X", (unsigned)hrSet);
    }

    if (replaced) {
        confirmInjectText();   // 会话已把文字写进文档：撤销注入兜底，避免重复上屏
    } else {
        // 无组合或组合内写入失败（应用不支持组合 / 上下文已变化）：
        // 直接在当前光标或选区处写入上屏文字，保证任何 TSF 应用都能落下字符
        TF_SELECTION sel = {};
        ULONG got = 0;
        HRESULT hg = ctx->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &got);
        if (SUCCEEDED(hg) && got > 0 && sel.range) {
            HRESULT hrSet2 = sel.range->SetText(ec, 0, text.c_str(), (LONG)text.size());
            if (SUCCEEDED(hrSet2)) {
                setSelectionAtRangeEnd(ec, ctx, sel.range);
                confirmInjectText();   // 已写入文档：撤销注入兜底
            }
            sel.range->Release();
            wubiTrace("DO commit via selection hg=0x%08X set=0x%08X", (unsigned)hg, (unsigned)hrSet2);
        } else {
            wubiTrace("DO commit FAILED: no selection hg=0x%08X got=%u", (unsigned)hg, (unsigned)got);
        }
    }
}

void WubiTextService::doCancelPreedit(TfEditCookie ec, ITfContext* ctx) {
    if (compActive_ && compCtx_.get() == ctx && compRange_ && comp_) {
        // 清空编码文字并结束组合
        compRange_->SetText(ec, 0, L"", 0);
        clearDisplayAttr(ec, ctx, compRange_.get());
        ComPtr<ITfComposition> local = comp_;
        local->EndComposition(ec);
    }
    releaseCompositionRefs();
    compActive_ = false;
    compUnsupported_ = false;
}

// 把“中文/英文模式”写进系统转换模式隔间：任务栏输入指示器、其它应用读到的
// 输入法状态与我们对齐（否则切到英文后系统仍显示“中”）。
// 注意：这里只能用 INPUTMODE_CONVERSION，绝不能把 KEYBOARD_OPENCLOSE 置 0，
// 那是“关闭输入法”，一置 0 本输入法就收不到按键，Shift 再也切不回中文。
void WubiTextService::doSetOpenClose(TfEditCookie ec, ITfContext* ctx, const std::wstring& value) {
    if (!ctx) return;
    ComPtr<ITfCompartmentMgr> mgr;
    if (FAILED(ctx->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&mgr))) || !mgr)
        return;
    ComPtr<ITfCompartment> comp;
    if (FAILED(mgr->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &comp)) || !comp) return;
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = (value == L"1") ? 1 : 0;
    comp->SetValue(ec, &v);
    wubiTrace("DO openclose=%d", (int)v.lVal);
}

void WubiTextService::doSetConversion(TfEditCookie ec, ITfContext* ctx, const std::wstring& value) {
    if (!ctx) return;
    ComPtr<ITfCompartmentMgr> mgr;
    if (FAILED(ctx->QueryInterface(IID_ITfCompartmentMgr, reinterpret_cast<void**>(&mgr))) || !mgr)
        return;
    ComPtr<ITfCompartment> comp;
    if (FAILED(mgr->GetCompartment(GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION, &comp)) || !comp)
        return;
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    // TF_CONVERSIONMODE_NATIVE=0（中文），TF_CONVERSIONMODE_ALPHANUMERIC=1（英文）
    v.lVal = (value == L"1") ? 0 : 1;
    comp->SetValue(ec, &v);
    wubiTrace("DO conversion=%d", (int)v.lVal);
}

// ---------- 组合被系统终止 ----------
STDMETHODIMP WubiTextService::OnCompositionTerminated(TfEditCookie, ITfComposition*) {
    // 应用或系统强行结束了组合（在输入框里点一下、应用重排文本等都会触发）。
    // 组合已经被终止，引用只需释放即可，不用也不能再 EndComposition。
    //
    // 但引擎那边并不知道，它的编码还留在 code_ 里。这就造出了最诡异的那一幕：
    // 界面上输入状态已经结束、候选窗也收了，可用户接着按个退格，引擎仍按旧编码
    // 解释这次按键，候选窗又「复活」成没结束的样子。所以这里必须把状态同步给引擎。
    compActive_ = false;
    compUnsupported_ = false;
    releaseCompositionRefs();
    candWnd_.hide();

    if (pipe_.alive()) {
        wubi_ipc::KeyReply rep;
        if (pipe_.focus(false, &rep)) lastReply_ = rep;   // 引擎清码后的新状态
        else                          lastReply_.preedit.clear();
    } else {
        lastReply_.preedit.clear();
    }
    return S_OK;
}

// ---------- 显示属性提供者 ----------
STDMETHODIMP WubiTextService::EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** ppEnum) {
    if (!ppEnum) return E_POINTER;
    *ppEnum = createWubiDisplayAttrEnum();
    return *ppEnum ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP WubiTextService::GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo** ppInfo) {
    if (!ppInfo) return E_POINTER;
    *ppInfo = nullptr;
    if (guid == GUID_WubiDisplayAttr) {
        *ppInfo = createWubiDisplayAttrInfo();
        return *ppInfo ? S_OK : E_OUTOFMEMORY;
    }
    return E_INVALIDARG;
}

// ================= 类工厂 =================
STDMETHODIMP WubiClassFactory::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == IID_IClassFactory) *ppv = static_cast<IClassFactory*>(this);
    else return E_NOINTERFACE;
    AddRef();
    return S_OK;
}
STDMETHODIMP_(ULONG) WubiClassFactory::AddRef() { return InterlockedIncrement(&refCount_); }
STDMETHODIMP_(ULONG) WubiClassFactory::Release() {
    ULONG r = InterlockedDecrement(&refCount_);
    if (r == 0) delete this;
    return r;
}
STDMETHODIMP WubiClassFactory::CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (pUnkOuter) return CLASS_E_NOAGGREGATION;
    WubiTextService* obj = new (std::nothrow) WubiTextService();
    if (!obj) return E_OUTOFMEMORY;
    HRESULT hr = obj->QueryInterface(riid, ppv);
    obj->Release();
    return hr;
}
STDMETHODIMP WubiClassFactory::LockServer(BOOL fLock) {
    if (fLock) InterlockedIncrement(&g_serverLocks);
    else InterlockedDecrement(&g_serverLocks);
    return S_OK;
}

// ================= COM 导出 =================
STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (rclsid != CLSID_WubiIME) return CLASS_E_CLASSNOTAVAILABLE;
    WubiClassFactory* factory = new (std::nothrow) WubiClassFactory();
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow() {
    return (g_serverLocks == 0) ? S_OK : S_FALSE;
}
