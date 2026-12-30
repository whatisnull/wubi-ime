// 王的五笔 86 —— macOS 输入控制器（完整实现）
//
// 与 Windows 侧 WubiTextService（TSF）的行为逐条对齐：
//   1. 候选窗可见时，翻页键 / 方向键 / 数字选词 / 空格回车全部由「壳」处理，
//      不送引擎 —— 引擎不维护页号，交给它会让翻页后选错字。
//   2. 其余按键先走 PHASE_TEST 判断是否接管，放行则绝不调 DOWN（与 TSF 的
//      OnTestKeyDown → OnKeyDown 两段式完全同构）。
//   3. Shift 单击切中英：按下记 shiftDown，抬起时若没被组合使用则切换。
//   4. 编码串以「内嵌预编辑」显示（setMarkedText），上屏时整段替换。
//
// 平台差异（不可避免，均已注释说明）：
//   · macOS 的修饰键走 flagsChanged 而不是 keyDown/keyUp，需要手动折算成 DOWN/UP；
//     且修饰键事件不吞（否则应用会丢失 Shift 状态，影响选区/快捷键）。
//   · macOS 没有 IPC：引擎（InputCore）直接跑在输入法进程内，省掉一次进程往返。

#import "WangWubiIM.h"
#import "CandidatePanel.h"

#include "core.h"
#include "settings.h"

#include <mutex>
#include <sys/stat.h>
#include <string>
#include <vector>
#include <Carbon/Carbon.h>
#import <ApplicationServices/ApplicationServices.h>
#import <CoreText/CoreText.h>

#pragma mark - 引擎单例

static InputCore &coreInstance(void) {
    // 故意不析构：输入法进程随系统存活，退出时由 OS 回收
    static InputCore *core = new InputCore();
    return *core;
}

static std::mutex g_coreMutex;
static BOOL         g_coreReady = NO;

// IMK 会为每个客户端应用各创建一个控制器实例，但进程内只有一份引擎。
// 这里登记所有存活控制器并记录当前真正持有焦点的那个：全局只允许活动控制器
// 的候选窗留在屏幕上。否则旧控制器没收到 deactivateServer 时，它的候选窗会
// 永久卡在桌面上、不响应任何按键，而按键其实已经路由给另一个控制器/客户端。
static NSHashTable<WangWubiInputController *> *allControllers(void) {
    static NSHashTable *table = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ table = [NSHashTable weakObjectsHashTable]; });
    return table;
}

static __weak WangWubiInputController *gActiveController = nil;

static void resetSharedEngineState(void) {
    std::lock_guard<std::mutex> lk(g_coreMutex);
    if (g_coreReady) {
        wubi_ipc::KeyReply dummy;
        coreInstance().onFocusLost(dummy);
    }
}

static void ensureCoreLoaded(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSBundle *bundle = [NSBundle bundleForClass:[WangWubiInputController class]];
        NSString *res = [bundle resourcePath];
        if (res == nil) {
            NSLog(@"[WangWubi] 找不到 Resources 目录，词库无法加载");
            return;
        }
        std::wstring dir = utf8ToWide([res UTF8String]);

        // 用户目录里如果有更新过的词库（设置程序「词库更新」写的那份），优先用它：
        // 系统目录里的原始词库普通用户不可写，改不动；引擎 init 之后每次按键前还会
        // ensureFresh()，所以这里换了目录，词库一更新下一键就生效，不用重启输入法。
        const std::wstring userRoot = wubiUserDir();
        const std::string userDict = wideToUtf8(userRoot + L"/data/wubi86.txt");
        struct stat stt;
        if (::stat(userDict.c_str(), &stt) == 0 && stt.st_size >= 64 * 1024) {
            dir = userRoot;
            NSLog(@"[WangWubi] 使用用户目录词库: %s", userDict.c_str());
            // 旧版只更新过五笔词库时，用户目录还没有拼音词库：把安装包里的同源
            // 拼音词库补到用户目录一份；同源校验在 InputCore 里做，不匹配会自动回退纯五笔。
            NSString *userRootNS = [NSString stringWithUTF8String:wideToUtf8(userRoot).c_str()];
            NSString *userPy = [userRootNS stringByAppendingPathComponent:@"data/pinyin86.txt"];
            NSString *bundledPy = [res stringByAppendingPathComponent:@"data/pinyin86.txt"];
            NSFileManager *fm = [NSFileManager defaultManager];
            if (![fm fileExistsAtPath:userPy] && [fm fileExistsAtPath:bundledPy]) {
                NSString *userData = [userRootNS stringByAppendingPathComponent:@"data"];
                [fm createDirectoryAtPath:userData withIntermediateDirectories:YES attributes:nil error:nil];
                [fm copyItemAtPath:bundledPy toPath:userPy error:nil];
            }
        }

        const unsigned long long t0 = GetTickCount64();
        {
            std::lock_guard<std::mutex> lk(g_coreMutex);
            g_coreReady = coreInstance().init(dir, nullptr);
        }
        const unsigned long long t1 = GetTickCount64();
        NSLog(@"[WangWubi] 引擎初始化 %@，词库 %zu 条，耗时 %llu ms",
              g_coreReady ? @"成功" : @"失败",
              coreInstance().dictEntries(), t1 - t0);
    });
}

#pragma mark - 字符串转换

// wstring（内部可能是 UTF-16 代理对）→ NSString。
// 用垫片的 wideToUtf8：它会把代理对合并成真正的码点，中文与 emoji 都能正确显示。
static NSString *W2NS(const std::wstring &w) {
    if (w.empty()) return @"";
    const std::string u = wideToUtf8(w);
    NSString *s = [NSString stringWithUTF8String:u.c_str()];
    return s ?: @"";
}

#pragma mark - 按键映射（macOS 硬件码 → Win32 虚拟键码）

// 必须用**硬件码**（keyCode）而不是字符：五笔按物理键位编码，
// 用户若装了非美式键盘布局，按字符映射会让键位整体错乱。
static uint32_t vkFromKeyCode(unsigned short kc) {
    switch (kc) {
        case 0x00: return 'A';   case 0x01: return 'S';   case 0x02: return 'D';
        case 0x03: return 'F';   case 0x04: return 'H';   case 0x05: return 'G';
        case 0x06: return 'Z';   case 0x07: return 'X';   case 0x08: return 'C';
        case 0x09: return 'V';   case 0x0B: return 'B';   case 0x0C: return 'Q';
        case 0x0D: return 'W';   case 0x0E: return 'E';   case 0x0F: return 'R';
        case 0x10: return 'Y';   case 0x11: return 'T';
        case 0x12: return '1';   case 0x13: return '2';   case 0x14: return '3';
        case 0x15: return '4';   case 0x16: return '6';   case 0x17: return '5';
        case 0x18: return VK_OEM_PLUS;      // '='
        case 0x19: return '9';   case 0x1A: return '7';   case 0x1B: return VK_OEM_MINUS;
        case 0x1C: return '8';   case 0x1D: return '0';
        case 0x1E: return VK_OEM_6;         // ']'
        case 0x1F: return 'O';   case 0x20: return 'U';
        case 0x21: return VK_OEM_4;         // '['
        case 0x22: return 'I';   case 0x23: return 'P';
        case 0x24: return VK_RETURN;
        case 0x25: return 'L';   case 0x26: return 'J';
        case 0x27: return VK_OEM_7;         // '\''
        case 0x28: return 'K';
        case 0x29: return VK_OEM_1;         // ';'
        case 0x2A: return VK_OEM_5;         // '\\'
        case 0x2B: return VK_OEM_COMMA;     // ','
        case 0x2C: return VK_OEM_2;         // '/'
        case 0x2D: return 'N';   case 0x2E: return 'M';
        case 0x2F: return VK_OEM_PERIOD;    // '.'
        case 0x30: return VK_TAB;
        case 0x31: return VK_SPACE;
        case 0x32: return VK_OEM_3;         // '`'
        case 0x33: return VK_BACK;          // Delete ←
        case 0x35: return VK_ESCAPE;
        case 0x36: return VK_RWIN;          // 右 Command
        case 0x37: return VK_LWIN;          // 左 Command
        case 0x38: return VK_LSHIFT;
        case 0x39: return VK_CAPITAL;
        case 0x3A: return VK_LMENU;         // 左 Option
        case 0x3B: return VK_LCONTROL;
        case 0x3C: return VK_RSHIFT;
        case 0x3D: return VK_RMENU;         // 右 Option
        case 0x3E: return VK_RCONTROL;
        case 0x74: return VK_PRIOR;         // PageUp
        case 0x79: return VK_NEXT;          // PageDown
        case 0x7B: return VK_LEFT;
        case 0x7C: return VK_RIGHT;
        case 0x7D: return VK_DOWN;
        case 0x7E: return VK_UP;
        default:   return 0;
    }
}

static uint32_t modsFromFlags(NSEventModifierFlags f) {
    uint32_t m = 0;
    if (f & NSEventModifierFlagShift)    m |= wubi_ipc::kModShift;
    if (f & NSEventModifierFlagControl)  m |= wubi_ipc::kModCtrl;
    if (f & NSEventModifierFlagOption)   m |= wubi_ipc::kModAlt;
    if (f & NSEventModifierFlagCommand)  m |= wubi_ipc::kModWin;
    if (f & NSEventModifierFlagCapsLock) m |= wubi_ipc::kModCaps;
    return m;
}

static BOOL isShiftVk(uint32_t vk) {
    return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT;
}

// IMK 客户端代理（IMKTextInput）没有 hasMarkedText，只有 markedRange。
static BOOL clientHasMarkedText(id client) {
    if (!client || ![client respondsToSelector:@selector(markedRange)]) return NO;
    const NSRange mr = [client markedRange];
    return mr.location != NSNotFound && mr.length > 0;
}

#pragma mark - 控制器

@interface WangWubiInputController ()
- (void)hideOtherControllers;
- (void)abandonPanelOnly;
- (void)startWatchdog;
- (void)stopWatchdog;
- (void)validateComposition;
- (void)resetForDroppedComposition;
- (void)handlePolledShift:(BOOL)pressed flags:(NSEventModifierFlags)flags;
- (void)requestAsyncAXCaret:(NSUInteger)pref code:(NSString *)code;
@end

#pragma mark - 系统 Shift 状态轮询（Electron/Chromium 兼容）

// 为什么需要它：
//   咱们原来的 Shift 单击切中英靠 IMK 的 handleEvent(NSEventTypeFlagsChanged)。
//   Electron/Chromium 客户端（如 WorkBuddy）不会把 flagsChanged 转给输入法，
//   那个回调压根不触发，所以在这些应用里 Shift 按了没反应。
//   这里由输入法进程自己定时读系统的修饰键状态，不依赖客户端转发。
// 只在「当前系统输入源是王的五笔」且「有活动控制器」时生效，避免在别的输入法下误切。
static BOOL isOurInputSourceCurrent(void) {
    TISInputSourceRef src = TISCopyCurrentKeyboardInputSource();
    if (!src) return NO;
    CFStringRef sid = (CFStringRef)TISGetInputSourceProperty(src, kTISPropertyInputSourceID);
    NSString *ident = sid ? (__bridge NSString *)sid : nil;
    const BOOL ours = [ident hasPrefix:@"com.whatisnull.inputmethod.WangWubi86"];
    CFRelease(src);
    return ours;
}

static NSTimer *gShiftPollTimer = nil;
static BOOL     gShiftMonitorArmed = NO;
static BOOL     gShiftMonitorDown  = NO;

static void startShiftMonitorIfNeeded(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        // 30ms 一次：普通 Shift 单击也有 60~150ms，足够抓到按下和抬起两个边沿；
        // 只读修饰键状态，开销极小。
        gShiftPollTimer = [NSTimer timerWithTimeInterval:0.03 repeats:YES block:^(NSTimer *timer) {
            (void)timer;
            @autoreleasepool {
                WangWubiInputController *ctrl = gActiveController;
                if (!isOurInputSourceCurrent() || ctrl == nil) {
                    // 不是我们的输入源或没有焦点：丢弃状态，切回来时重新对基线，
                    // 不把切换输入源时按着的 Shift 当成一次单击。
                    gShiftMonitorArmed = NO;
                    gShiftMonitorDown  = NO;
                    return;
                }
                const CGEventFlags gf = CGEventSourceFlagsState(kCGEventSourceStateCombinedSessionState);
                const BOOL down = (gf & kCGEventFlagMaskShift) != 0;
                if (!gShiftMonitorArmed) {
                    gShiftMonitorArmed = YES;
                    gShiftMonitorDown  = down;
                    return;
                }
                if (down == gShiftMonitorDown) return;
                gShiftMonitorDown = down;
                [ctrl handlePolledShift:down flags:(NSEventModifierFlags)gf];
            }
        }];
        [[NSRunLoop mainRunLoop] addTimer:gShiftPollTimer forMode:NSRunLoopCommonModes];
    });
}

@implementation WangWubiInputController

- (id)initWithServer:(IMKServer *)server delegate:(id)delegate client:(id)inputClient {
    self = [super initWithServer:server delegate:delegate client:inputClient];
    if (!self) return nil;

    _currentClient = inputClient;
    _panel = [[WubiCandidatePanel alloc] init];
    _hasMarked = NO;
    _clientSawMarked = NO;
    _watchdog = nil;
    [allControllers() addObject:self];

    __weak WangWubiInputController *weakSelf = self;
    _panel.onPick = ^(NSInteger globalIndex) {
        WangWubiInputController *strongSelf = weakSelf;
        if (!strongSelf) return;
        [strongSelf pickGlobalIndex:globalIndex client:strongSelf->_currentClient];
    };

    ensureCoreLoaded();
    startShiftMonitorIfNeeded();
    [self refreshUiStyle];
    return self;
}

- (void)dealloc {
    [_watchdog invalidate];
    _watchdog = nil;
    [_panel hidePanel];
    [allControllers() removeObject:self];
}

// 读取外观设置并应用到候选窗（对应 Windows 的 refreshUiSettings）
- (void)refreshUiStyle {
    const UiSettings s = loadUiSettings(userSettingsPath());
    [_panel setFontScale:s.fontScale theme:s.theme];
}

// 只在 settings.ini 的修改时间变化时才重读，平常用键盘不会反复读文件。
- (void)refreshUiStyleIfChanged {
    static bool loaded = false;
    static NSTimeInterval stamp = 0;
    NSDictionary *a = [[NSFileManager defaultManager]
                        attributesOfItemAtPath:W2NS(userSettingsPath()) error:nil];
    NSTimeInterval now = a ? [[a fileModificationDate] timeIntervalSince1970] : 0;
    if (loaded && now == stamp) return;
    loaded = true;
    stamp = now;
    [self refreshUiStyle];
}

- (void)activateServer:(id)sender {
    const BOOL wasActive = (gActiveController == self);
    const BOOL sameClient = (sender == nil) || (sender == _currentClient);
    const BOOL composing = _hasMarked || _panel.isPanelVisible;
    _currentClient = sender ?: _currentClient;

    // 新焦点从空组合开始；但 Chromium/Electron 会在编码过程中重复发
    // activateServer（有时 sender 还是新的代理对象）。组合尚未上屏时绝不能
    // 因为一次重复激活就把共享引擎里的编码清掉，否则前几个字母会被吃掉，
    // 出现「输入 tdut 却只剩 ut」这种候选与预编辑对不上的情况。
    if (!wasActive || (!sameClient && !composing)) {
        [self hideOtherControllers];
        resetSharedEngineState();
        _hasMarked = NO;
        _clientSawMarked = NO;
        _droppedStrikes = 0;
        _lastKeyTime = 0;
        [self stopWatchdog];
        [_panel hidePanel];
    } else if (!sameClient) {
        [self hideOtherControllers];
        NSLog(@"[WangWubi] activateServer 换了 sender 但仍在组合中，保留当前编码 (%p)", self);
    }
    gActiveController = self;
    [self refreshUiStyle];
    NSLog(@"[WangWubi] activated (%p)", self);
}

- (void)deactivateServer:(id)sender {
    (void)sender;
    const BOOL wasActive = (gActiveController == self);

    // 自己的窗和校验计时器无论如何都先收掉
    [self stopWatchdog];
    [_panel hidePanel];
    _hasMarked = NO;
    _clientSawMarked = NO;

    // 只有当前活动控制器失活时才清共享引擎；否则一个迟到的旧控制器失活
    // 会把新活动控制器刚开始的组合状态清掉。
    if (wasActive) {
        gActiveController = nil;
        resetSharedEngineState();
    }
    NSLog(@"[WangWubi] deactivated (%p)%@", self, wasActive ? @"" : @" [stale]");
}

// 系统要求提交/取消组合（切换输入法、点击别处等）
- (void)commitComposition:(id)sender {
    if (gActiveController == self || gActiveController == nil) {
        [self cancelComposition:sender];
    } else {
        [self abandonPanelOnly];
    }
}

// IMK 默认只往 handleEvent 转发 keyDown（recognizedEvents 默认返回 NSKeyDownMask）。
// 不声明 NSFlagsChangedMask 的话，Shift 按下/抬起根本不会送进来，handleFlagsChanged
// 永远是死代码——表现就是「Shift 单击切英文」完全没反应。
// 声明了鼠标事件后，系统不再代管「输入中点击别处」的取消组合，由 handleEvent 自己做。
- (NSUInteger)recognizedEvents:(id)sender {
    (void)sender;
    return NSEventMaskKeyDown | NSEventMaskFlagsChanged | NSEventMaskLeftMouseDown;
}

#pragma mark - 事件入口

- (BOOL)handleEvent:(NSEvent *)event client:(id)sender {
    if (!g_coreReady) return NO;

    if (sender) _currentClient = sender;

    // 能收到按键，说明本控制器此刻才是真正活动的那个。若记录对不上，说明焦点
    // 切换时系统漏发了 activate/deactivate（Chromium 类客户端常见）：收掉其它
    // 控制器的残留候选窗，复位共享引擎，让当前按键从干净状态开始。
    if (gActiveController != self) {
        [self hideOtherControllers];
        resetSharedEngineState();
        _hasMarked = NO;
        _clientSawMarked = NO;
        [self stopWatchdog];
        [_panel hidePanel];
        gActiveController = self;
        NSLog(@"[WangWubi] 接管活动控制器 (%p)", self);
    }

    // 连打期间不在这里核对 markedRange：Chromium/Electron 更新预编辑是异步的，
    // 按键间隙里 markedRange 可能短暂返回空，按这个信号清引擎会直接吃掉前面的
    // 编码（例如 tdut 变成 ut）。客户端真正丢预编辑的情况交给空闲后的 watchdog。

    // 外观设置热加载：Windows 版每次按键都检查 settings.ini 有没有变，改完下一次按键就生效；
    // macOS 版原来只在切换到本输入法时读一次，用户在设置里改了配色或字号看不到变化。
    [self refreshUiStyleIfChanged];

    if (event.type == NSEventTypeKeyDown) {
        _lastKeyTime = CFAbsoluteTimeGetCurrent();
        _droppedStrikes = 0;
    }

    switch (event.type) {
        case NSEventTypeFlagsChanged:
            return [self handleFlagsChanged:event client:sender];

        case NSEventTypeLeftMouseDown:
            // 点击别处：取消未上屏的编码并收起候选窗，鼠标事件照常放行给应用
            [self cancelIfComposing:sender];
            return NO;

        case NSEventTypeKeyDown:
        case NSEventTypeKeyUp:
            break;

        default:
            return NO;   // 其它事件不拦
    }

    const uint32_t vk = vkFromKeyCode(event.keyCode);
    const uint32_t mods = modsFromFlags(event.modifierFlags);

    // 未映射的按键：确保不残留编码，原样放行
    if (vk == 0) {
        [self cancelIfComposing:sender];
        return NO;
    }

    // Command 组合键（复制/粘贴/切换输入法等）一律放行并取消组合，
    // 与 Windows 上「Ctrl/Alt/Win 组合键放行且清编码」一致
    if (mods & wubi_ipc::kModWin) {
        [self cancelIfComposing:sender];
        return NO;
    }

    // ---- 抬起：只有 Shift 有意义（单击切中英）----
    if (event.type == NSEventTypeKeyUp) {
        if (!isShiftVk(vk)) return NO;
        wubi_ipc::KeyRequest req;
        req.vk = vk;
        req.mods = mods;
        req.phase = wubi_ipc::PHASE_UP;
        wubi_ipc::KeyReply rep;
        {
            std::lock_guard<std::mutex> lk(g_coreMutex);
            coreInstance().handleKey(req, rep);
        }
        [self applyReply:rep client:sender];
        return rep.eaten != 0;
    }

    // ---- 按下 ----
    // 1) 候选窗可见时，渡让给「壳」处理的键（与 Windows OnKeyDown 顺序一致）
    if (_panel.isPanelVisible && [self handleCandidateKey:vk client:sender]) {
        return YES;
    }

    // 2) TEST：只判断是否接管，不产生上屏动作
    wubi_ipc::KeyRequest testReq;
    testReq.vk = vk;
    testReq.mods = mods;
    testReq.phase = wubi_ipc::PHASE_TEST;
    wubi_ipc::KeyReply testRep;
    {
        std::lock_guard<std::mutex> lk(g_coreMutex);
        coreInstance().handleKey(testReq, testRep);
    }
    if (!testRep.eaten) {
        // 放行给应用：这时不能调 DOWN（与 TSF 一致），但要保证候选窗不残留
        if (_panel.isPanelVisible) [_panel hidePanel];
        return NO;
    }

    // 3) DOWN：真正的状态推进与上屏
    wubi_ipc::KeyRequest downReq;
    downReq.vk = vk;
    downReq.mods = mods;
    downReq.phase = wubi_ipc::PHASE_DOWN;
    wubi_ipc::KeyReply downRep;
    {
        std::lock_guard<std::mutex> lk(g_coreMutex);
        coreInstance().handleKey(downReq, downRep);
    }
    [self applyReply:downRep client:sender];
    return downRep.eaten != 0;
}

// 修饰键：只用来维护引擎的 Shift / CapsLock 状态，**不吞事件**
// （吞掉 flagsChanged 会让应用丢失修饰键状态，破坏选区、快捷键等）
// Shift 不在这里处理：Electron/Chromium 客户端根本不会转发 flagsChanged，
// 统一交给进程内的系统修饰键轮询（handlePolledShift）驱动，避免两条路径重复切换。
- (BOOL)handleFlagsChanged:(NSEvent *)event client:(id)sender {
    const unsigned short kc = event.keyCode;
    uint32_t vk = 0;
    NSEventModifierFlags mask = 0;

    if (kc == 0x38)      { vk = VK_LSHIFT; mask = NSEventModifierFlagShift; }
    else if (kc == 0x3C) { vk = VK_RSHIFT; mask = NSEventModifierFlagShift; }
    else if (kc == 0x39) { vk = VK_CAPITAL; mask = NSEventModifierFlagCapsLock; }
    else return NO;      // Control / Option / Command 不参与五笔状态机

    if (vk == VK_LSHIFT || vk == VK_RSHIFT) return NO;  // 由轮询统一处理

    const BOOL pressed = (event.modifierFlags & mask) != 0;
    const uint32_t mods = modsFromFlags(event.modifierFlags);

    wubi_ipc::KeyRequest req;
    req.vk = vk;
    req.mods = mods;
    req.phase = pressed ? wubi_ipc::PHASE_DOWN : wubi_ipc::PHASE_UP;

    wubi_ipc::KeyReply rep;
    {
        std::lock_guard<std::mutex> lk(g_coreMutex);
        coreInstance().handleKey(req, rep);
    }
    // 照常应用（可能清空候选窗）
    [self applyReply:rep client:sender];
    return NO;
}

// 轮询到系统 Shift 按下/抬起（含左右键，统一按左 Shift 语义喂给引擎）。
// 只在当前输入源是王的五笔且有活动控制器时被调用，不会影响别的输入法。
- (void)handlePolledShift:(BOOL)pressed flags:(NSEventModifierFlags)flags {
    if (gActiveController != self) return;
    wubi_ipc::KeyRequest req;
    req.vk = VK_LSHIFT;
    req.mods = modsFromFlags(flags);
    req.phase = pressed ? wubi_ipc::PHASE_DOWN : wubi_ipc::PHASE_UP;

    wubi_ipc::KeyReply rep;
    {
        std::lock_guard<std::mutex> lk(g_coreMutex);
        coreInstance().handleKey(req, rep);
    }
    [self applyReply:rep client:_currentClient];
}

#pragma mark - 候选窗期间的按键（壳侧状态）

- (BOOL)handleCandidateKey:(uint32_t)vk client:(id)sender {
    // 翻页：'=' / '+' / PageDown → 下一页；'-' / '_' / PageUp → 上一页
    if (vk == VK_OEM_PLUS || vk == VK_NEXT)  { [_panel pageNext]; return YES; }
    if (vk == VK_OEM_MINUS || vk == VK_PRIOR) { [_panel pagePrev]; return YES; }

    // 方向键：候选网格内移动高亮（自动跨页）
    if (vk == VK_LEFT)  { [_panel moveSelectionByCol:-1 row:0]; return YES; }
    if (vk == VK_RIGHT) { [_panel moveSelectionByCol: 1 row:0]; return YES; }
    if (vk == VK_UP)    { [_panel moveSelectionByCol: 0 row:-1]; return YES; }
    if (vk == VK_DOWN)  { [_panel moveSelectionByCol: 0 row: 1]; return YES; }

    // 数字选词：必须用「壳的页码」换算全局下标（引擎侧 pageStart 恒 0）
    NSInteger slot = -1;
    if (vk >= '1' && vk <= '9')      slot = (NSInteger)(vk - '1');
    else if (vk == '0')              slot = 9;
    if (slot >= 0) {
        [self pickGlobalIndex:(_panel.pageStart + slot) client:sender];
        return YES;   // 该格没有候选也吞掉，别让数字落进文档
    }

    // 空格 / 回车：上屏当前高亮
    if (vk == VK_SPACE || vk == VK_RETURN) {
        [self pickGlobalIndex:_panel.currentIndex client:sender];
        return YES;
    }
    return NO;
}

- (void)pickGlobalIndex:(NSInteger)index client:(id)sender {
    if (index < 0) return;
    wubi_ipc::KeyReply rep;
    BOOL ok = NO;
    {
        std::lock_guard<std::mutex> lk(g_coreMutex);
        if (g_coreReady) {
            coreInstance().pick((int)index, rep);
            ok = YES;
        }
    }
    if (ok) [self applyReply:rep client:sender];
}

#pragma mark - 应用引擎裁决

- (void)applyReply:(const wubi_ipc::KeyReply &)r client:(id)sender {
    id client = sender ?: _currentClient;

    // 1) 上屏 / 取消 / 更新预编辑
    if (!r.commit.empty()) {
        NSString *text = W2NS(r.commit);
        if (client) {
            // 有 marked text 时 insertText 会自动整段替换，等价于 Windows 的
            // 「预编辑原地换成上屏文字，再结束组合」
            [client insertText:text replacementRange:NSMakeRange(NSNotFound, NSNotFound)];
        }
        _hasMarked = NO;
        _clientSawMarked = NO;
        _droppedStrikes = 0;
        [self stopWatchdog];
    } else if (r.cancelPreedit) {
        if (_hasMarked && client) {
            [client setMarkedText:@""
                   selectionRange:NSMakeRange(0, 0)
                replacementRange:NSMakeRange(NSNotFound, NSNotFound)];
        }
        _hasMarked = NO;
        _clientSawMarked = NO;
        _droppedStrikes = 0;
        [self stopWatchdog];
    } else if (!r.preedit.empty()) {
        NSString *pre = W2NS(r.preedit);
        if (client) {
            NSDictionary *attrs = @{
                NSUnderlineStyleAttributeName: @(NSUnderlineStyleSingle),
                NSForegroundColorAttributeName: [NSColor labelColor]
            };
            NSAttributedString *as = [[NSAttributedString alloc] initWithString:pre
                                                                     attributes:attrs];
            [client setMarkedText:as
                   selectionRange:NSMakeRange(pre.length, 0)
                replacementRange:NSMakeRange(NSNotFound, NSNotFound)];
            _hasMarked = YES;
            // 组合期间只要客户端报告过一次有预编辑，就保持为 YES，不能因为
            // 快速连打时某次 markedRange 查询暂时为空而把它降回 NO。
            if (clientHasMarkedText(client)) _clientSawMarked = YES;
            _droppedStrikes = 0;
            [self startWatchdog];
        }
    }

    // 2) 候选窗
    if (r.showCand) {
        [self showCandidates:r client:client];
    } else {
        [_panel hidePanel];
        [self stopWatchdog];
    }

    // 3) setConversion（中英状态）在 macOS 上不需要写系统隔间：
    //    输入法自身维护 zhMode，界面由候选窗/预编辑体现
}

static BOOL gAsyncAXInFlight = NO;

// 按键事件返回后，在后台线程查真实光标位置，再回主线程移动候选窗。
// 这样目标应用此时已处理完本次按键、主线程空闲，AX 能正常响应；
// 同时输入法主线程和按键处理路径永远不会被 AX 阻塞。
- (void)requestAsyncAXCaret:(NSUInteger)pref code:(NSString *)code {
    if (gAsyncAXInFlight || !AXIsProcessTrusted() || WubiAXCircuitOpen()) return;
    NSRunningApplication *front = [[NSWorkspace sharedWorkspace] frontmostApplication];
    const pid_t pid = front ? front.processIdentifier : 0;
    if (pid <= 0) return;
    gAsyncAXInFlight = YES;
    NSString *wantCode = [code copy];
    __weak WangWubiInputController *weakSelf = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
        @autoreleasepool {
            const NSRect ax = WubiAccessibilityCaretRectForPID(pid, pref);
            dispatch_async(dispatch_get_main_queue(), ^{
                gAsyncAXInFlight = NO;
                WangWubiInputController *strongSelf = weakSelf;
                if (!strongSelf || strongSelf != gActiveController) return;
                NSLog(@"[WWax] async code=%@ pref=%ld ax=%.1f,%.1f %.1fx%.1f",
                      wantCode, (long)pref, ax.origin.x, ax.origin.y, ax.size.width, ax.size.height);
                if (!strongSelf->_hasMarked || !strongSelf->_panel.isPanelVisible) return;
                if (WubiCaretRectLooksLikeInsertion(ax)) {
                    strongSelf->_lastCaretRect = ax;
                    strongSelf->_lastCaretClient = strongSelf->_currentClient;
                    [strongSelf->_panel updateCaretAnchor:ax];
                }
                // 查询期间用户又敲了键：按最新编码再补查一次，不让候选窗停在旧位置。
                if (strongSelf->_lastShownCode &&
                    ![strongSelf->_lastShownCode isEqualToString:wantCode]) {
                    [strongSelf requestAsyncAXCaret:strongSelf->_lastAsyncPref
                                               code:strongSelf->_lastShownCode];
                }
            });
        }
    });
}

- (void)showCandidates:(const wubi_ipc::KeyReply &)r client:(id)client {
    // 全局只允许一个候选窗：显示自己之前，先收起其它控制器可能残留的窗口
    [self hideOtherControllers];

    NSMutableArray<NSString *> *list = [NSMutableArray arrayWithCapacity:r.candidates.size()];
    for (const auto &w : r.candidates) [list addObject:W2NS(w)];

    NSString *code = W2NS(r.code);
    const NSRect caret = [self caretRectForClient:client];
    _lastShownCode = code;
    const BOOL sameCode = [_panel showForCaret:caret code:code candidates:list];

    if (!sameCode) {
        // 新编码：从引擎给的选中项开始（正常就是第 1 个）
        NSInteger local = (NSInteger)r.selIndex - (NSInteger)r.pageStart;
        if (local < 0) local = 0;
        [_panel selectIndex:local];
    }
    [self startWatchdog];
    if (_needAsyncAX) {
        _needAsyncAX = NO;
        _lastAsyncPref = _asyncAXPref;
        [self requestAsyncAXCaret:_asyncAXPref code:code];
    }
    // 同一编码：保留壳自己的页码与展开状态，不再被引擎的 selIndex 拉回第 1 页
}

// 判断一个光标矩形是否可信：必须有高度，且中心落在某块屏幕内。
// 不可信的矩形（典型是 {0,0,w,h} 这种屏幕原点、或滚出屏幕的历史位置）
// 会让候选窗跑到另一块显示器的最下面。
static BOOL WubiCaretRectUsable(NSRect r) {
    if (r.size.height < 0.5) return NO;
    const NSPoint c = NSMakePoint(NSMidX(r), NSMidY(r));
    for (NSScreen *s in [NSScreen screens]) {
        if (NSPointInRect(c, s.frame)) return YES;
    }
    return NO;
}

// 真正的插入光标很窄（宽度 0~几 pt）；Electron/微信这类客户端有时会
// 把整行或整个输入框的矩形当成“光标”返回，宽度可达几百 pt。
static BOOL WubiCaretRectLooksLikeInsertion(NSRect r) {
    if (!WubiCaretRectUsable(r)) return NO;
    const CGFloat h = r.size.height;
    if (h < 4.0 || h > 96.0) return NO;
    return r.size.width <= MAX((CGFloat)3.0, h * 0.25);
}

// 预编辑文本（markedRange）的矩形：可能是几个字母/汉字的宽度，
// 但不能是整行/整个输入框。超宽时调用方会改取预编辑首字符的矩形。
static BOOL WubiCaretRectLooksLikeMarked(NSRect r) {
    if (!WubiCaretRectUsable(r)) return NO;
    const CGFloat h = r.size.height;
    if (h < 4.0 || h > 96.0) return NO;
    if (r.size.width <= 0.0) return NO;
    const CGFloat limit = MIN((CGFloat)360.0, MAX((CGFloat)120.0, h * 8.0));
    return r.size.width <= limit;
}

// 单个字符的矩形（用于辅助功能 AXBoundsForRange 取光标前的字符）
static BOOL WubiCaretRectLooksLikeGlyph(NSRect r) {
    if (!WubiCaretRectUsable(r)) return NO;
    const CGFloat h = r.size.height;
    if (h < 4.0 || h > 96.0) return NO;
    if (r.size.width <= 0.0) return NO;
    return r.size.width <= h * 3.0;
}

// 客户端 attributesForCharacterIndex:lineHeightRectangle: 返回的“字符行高矩形”：
// 宽度可能是预编辑文本或整行文字的宽度（不是 1pt 光标），但左上角就是
// 当前预编辑字符所在位置；只排除整框/整窗级别的假矩形。
static BOOL WubiCaretRectLooksLikeTextAnchor(NSRect r) {
    if (!WubiCaretRectUsable(r)) return NO;
    const CGFloat h = r.size.height;
    if (h < 4.0 || h > 96.0) return NO;
    return r.size.width <= 600.0;
}

// 辅助功能 API 返回左上原点（主屏左上为 0,0），Cocoa 是左下原点，这里统一换算。
static NSRect WubiCocoaRectFromCG(CGRect b) {
    const CGRect primary = CGDisplayBounds(CGMainDisplayID());
    return NSMakeRect(b.origin.x, primary.size.height - (b.origin.y + b.size.height),
                      b.size.width, b.size.height);
}

// 兜底时拿到的是整个输入框/窗口矩形：收成靠左下角的“插入点锚点”，
// 候选窗再按 this anchor 的下方/上方/右侧/左侧找空位。
static NSRect WubiAnchorFromBox(NSRect box) {
    if (box.size.width < 1.0 || box.size.height < 1.0) return NSZeroRect;
    const CGFloat h = MIN((CGFloat)22.0, MAX((CGFloat)12.0, box.size.height));
    return NSMakeRect(box.origin.x + 8.0, box.origin.y + 4.0, 1.0, h);
}

// AXBoundsForRange：对聚焦的输入框按字符范围取屏幕矩形（左上原点）。
static BOOL WubiAXBoundsForRange(AXUIElementRef el, CFRange range, NSRect *out) {
    if (!el || !out) return NO;
    AXValueRef val = AXValueCreate((AXValueType)kAXValueCFRangeType, &range);
    if (!val) return NO;
    CFTypeRef box = nullptr;
    const AXError err = AXUIElementCopyParameterizedAttributeValue(
        el, kAXBoundsForRangeParameterizedAttribute, val, &box);
    CFRelease(val);
    if (err != kAXErrorSuccess || !box) return NO;
    CGRect cg = CGRectZero;
    const BOOL ok = AXValueGetValue((AXValueRef)box, (AXValueType)kAXValueCGRectType, &cg);
    CFRelease(box);
    if (!ok) return NO;
    *out = WubiCocoaRectFromCG(cg);
    return YES;
}

// 用辅助功能的 AXSelectedTextRange + AXBoundsForRange 求真实插入光标。
// 微信/豆包等 Chromium 系客户端不返回可用的 firstRect 时，这条路径最稳。
static NSRect WubiAXInsertionCaretRect(AXUIElementRef el) {
    if (!el) return NSZeroRect;
    CFTypeRef selVal = nullptr;
    if (AXUIElementCopyAttributeValue(el, kAXSelectedTextRangeAttribute, &selVal) != kAXErrorSuccess || !selVal) {
        return NSZeroRect;
    }
    CFRange sel = {0, 0};
    const BOOL ok = AXValueGetValue((AXValueRef)selVal, (AXValueType)kAXValueCFRangeType, &sel);
    CFRelease(selVal);
    if (!ok || sel.location < 0) return NSZeroRect;

    NSRect r = NSZeroRect;
    // 首选零长度插入点范围；有的客户端对零长度返回占位矩形，再用相邻字符修正。
    if (WubiAXBoundsForRange(el, CFRangeMake(sel.location, 0), &r) &&
        WubiCaretRectLooksLikeInsertion(r)) {
        return NSMakeRect(NSMinX(r), NSMinY(r), 1.0, r.size.height);
    }
    if (sel.location > 0 &&
        WubiAXBoundsForRange(el, CFRangeMake(sel.location - 1, 1), &r) &&
        WubiCaretRectLooksLikeGlyph(r)) {
        return NSMakeRect(NSMaxX(r), NSMinY(r), 1.0, r.size.height);
    }
    if (WubiAXBoundsForRange(el, CFRangeMake(sel.location, 1), &r) &&
        WubiCaretRectLooksLikeGlyph(r)) {
        return NSMakeRect(NSMinX(r), NSMinY(r), 1.0, r.size.height);
    }
    return NSZeroRect;
}

// 一个进程只弹一次辅助功能授权提示（系统设置里打开后立即生效）。
static void WubiPromptAccessibilityOnce(void) {
    if (AXIsProcessTrusted()) return;
    static BOOL prompted = NO;
    if (prompted) return;
    prompted = YES;
    NSDictionary *opts = @{(__bridge NSString *)kAXTrustedCheckOptionPrompt: @YES};
    AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)opts);
}

// 校验 AX 聚焦元素确实是文本输入框。Chromium（豆包等）在没有打开
// AXEnhancedUserInterface 时会返回 AXWebArea 整页节点，拿它算光标只会得到 0。
static BOOL WubiAXElementLooksLikeTextInput(AXUIElementRef el) {
    if (!el) return NO;
    CFTypeRef roleVal = nullptr;
    const AXError err = AXUIElementCopyAttributeValue(el, kAXRoleAttribute, &roleVal);
    BOOL ok = NO;
    if (err == kAXErrorSuccess && roleVal && CFGetTypeID(roleVal) == CFStringGetTypeID()) {
        NSString *role = (__bridge NSString *)roleVal;
        ok = [role isEqualToString:@"AXTextArea"] ||
             [role isEqualToString:@"AXTextField"] ||
             [role isEqualToString:@"AXComboBox"];
    }
    if (roleVal) CFRelease(roleVal);
    return ok;
}

// AX 熔断保护：某些应用不响应辅助功能查询时，即使单次有 0.15s 超时，
// 也不该让用户每个按键都等一次。一次查询耗时超过 120ms 就暂停 AX 60 秒，
// 连续第二次超时就停用到输入法进程重启；退回客户端/窗口锚点，不再反复卡键。
static CFAbsoluteTime gAxCooldownUntil = 0.0;
static int gAxSlowStrikes = 0;
static BOOL WubiAXCircuitOpen(void) {
    return CFAbsoluteTimeGetCurrent() < gAxCooldownUntil;
}
static void WubiAXRecordLatency(CFAbsoluteTime started) {
    const CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    const CFAbsoluteTime elapsed = now - started;
    if (elapsed > 0.12) {
        ++gAxSlowStrikes;
        const CFAbsoluteTime cooldown = (gAxSlowStrikes >= 2) ? 3600.0 : 60.0;
        gAxCooldownUntil = now + cooldown;
        NSLog(@"[WWax] slow %.3fs, circuit open %.0fs (strike=%d)", elapsed, cooldown, gAxSlowStrikes);
    }
}

// 取当前聚焦的辅助功能元素：先给前台应用打开无障碍树，再查系统级/应用级聚焦元素。
// Chromium/Electron 应用（豆包等）必须先设置 AXEnhancedUserInterface 才会建文本输入框节点。
static AXUIElementRef WubiCopyFocusedAXElement(pid_t targetPid) {
    // AX 调用默认超时约 6 秒：微信等不响应辅助功能的应用会把输入法主线程
    // 卡住，表现为整台电脑输入卡死。所有查询先压到极短超时，拿不到就立刻退回。
    const float axTimeout = 0.15f;
    const CFAbsoluteTime started = CFAbsoluteTimeGetCurrent();
    auto overBudget = [&](double limit) {
        return CFAbsoluteTimeGetCurrent() - started > limit;
    };
    NSRunningApplication *front = nil;
    if (targetPid > 0) front = [NSRunningApplication runningApplicationWithProcessIdentifier:targetPid];
    if (!front) front = [[NSWorkspace sharedWorkspace] frontmostApplication];
    AXUIElementRef app = nullptr;
    if (front) {
        app = AXUIElementCreateApplication(front.processIdentifier);
        if (app) {
            AXUIElementSetMessagingTimeout(app, axTimeout);
            AXUIElementSetAttributeValue(app, CFSTR("AXEnhancedUserInterface"), kCFBooleanTrue);
            if (overBudget(0.12)) { CFRelease(app); return nullptr; }
            AXUIElementSetAttributeValue(app, CFSTR("AXManualAccessibility"), kCFBooleanTrue);
            if (overBudget(0.20)) { CFRelease(app); return nullptr; }
        }
    }

    AXUIElementRef sys = AXUIElementCreateSystemWide();
    if (sys) {
        AXUIElementSetMessagingTimeout(sys, axTimeout);
        CFTypeRef foc = nullptr;
        if (AXUIElementCopyAttributeValue(sys, kAXFocusedUIElementAttribute, &foc) == kAXErrorSuccess &&
            foc && CFGetTypeID(foc) == AXUIElementGetTypeID()) {
            AXUIElementSetMessagingTimeout((AXUIElementRef)foc, axTimeout);
            if (WubiAXElementLooksLikeTextInput((AXUIElementRef)foc)) {
                if (app) CFRelease(app);
                CFRelease(sys);
                return (AXUIElementRef)foc;
            }
        }
        if (foc) CFRelease(foc);
        CFRelease(sys);
    }
    if (overBudget(0.22)) { if (app) CFRelease(app); return nullptr; }

    if (app) {
        CFTypeRef foc = nullptr;
        if (AXUIElementCopyAttributeValue(app, kAXFocusedUIElementAttribute, &foc) == kAXErrorSuccess &&
            foc && CFGetTypeID(foc) == AXUIElementGetTypeID()) {
            AXUIElementSetMessagingTimeout((AXUIElementRef)foc, axTimeout);
            if (WubiAXElementLooksLikeTextInput((AXUIElementRef)foc)) {
                CFRelease(app);
                return (AXUIElementRef)foc;
            }
        }
        if (foc) CFRelease(foc);
        CFRelease(app);
    }
    return nullptr;
}

// 从输入框的辅助功能属性（文本、选中范围、字体、输入框位置）重算插入点/预编辑起点。
// 豆包这类 Chromium 客户端的 AXBoundsForRange 只返回 0x0 或整行矩形，但 AXValue、
// AXSelectedTextRange、AXFrame、AXAttributedStringForRange 都是准确的，用 CoreText
// 按同一字体排版就能得到真实字符位置。
static NSRect WubiAXTextLayoutCaretRect(AXUIElementRef el, NSUInteger preferredIndex) {
    if (!el) return NSZeroRect;
    CFTypeRef v = nullptr;
    if (AXUIElementCopyAttributeValue(el, kAXPositionAttribute, &v) != kAXErrorSuccess || !v) {
        return NSZeroRect;
    }
    CGPoint pos = CGPointZero;
    const BOOL okPos = AXValueGetValue((AXValueRef)v, (AXValueType)kAXValueCGPointType, &pos);
    CFRelease(v);
    v = nullptr;
    if (!okPos || AXUIElementCopyAttributeValue(el, kAXSizeAttribute, &v) != kAXErrorSuccess || !v) {
        return NSZeroRect;
    }
    CGSize sz = CGSizeZero;
    const BOOL okSz = AXValueGetValue((AXValueRef)v, (AXValueType)kAXValueCGSizeType, &sz);
    CFRelease(v);
    v = nullptr;
    if (!okSz || sz.width < 8.0 || sz.height < 4.0) return NSZeroRect;

    if (AXUIElementCopyAttributeValue(el, kAXValueAttribute, &v) != kAXErrorSuccess || !v) {
        return NSZeroRect;
    }
    NSString *text = nil;
    if (CFGetTypeID(v) == CFStringGetTypeID()) text = (__bridge_transfer NSString *)v;
    else { CFRelease(v); return NSZeroRect; }
    if (text.length == 0) return NSZeroRect;

    NSUInteger idx = preferredIndex;
    if (idx == NSNotFound || idx > text.length) {
        CFRange sel = {0, 0};
        CFTypeRef selVal = nullptr;
        if (AXUIElementCopyAttributeValue(el, kAXSelectedTextRangeAttribute, &selVal) == kAXErrorSuccess && selVal) {
            AXValueGetValue((AXValueRef)selVal, (AXValueType)kAXValueCFRangeType, &sel);
            CFRelease(selVal);
        }
        idx = (sel.location >= 0) ? MIN((NSUInteger)sel.location, text.length) : text.length;
    }

    // 取光标附近的字体大小（Chromium 在 AXAttributedStringForRange 里给出 AXFontSize）。
    CGFloat fontSize = 16.0;
    NSUInteger rloc = (idx < text.length) ? idx : (text.length > 0 ? text.length - 1 : 0);
    CFRange cr = CFRangeMake((CFIndex)rloc, 1);
    AXValueRef rv = AXValueCreate((AXValueType)kAXValueCFRangeType, &cr);
    if (rv) {
        CFTypeRef abox = nullptr;
        if (AXUIElementCopyParameterizedAttributeValue(el, CFSTR("AXAttributedStringForRange"), rv, &abox) == kAXErrorSuccess && abox) {
            if (CFGetTypeID(abox) == CFAttributedStringGetTypeID()) {
                NSAttributedString *as = (__bridge NSAttributedString *)abox;
                if (as.length > 0) {
                    NSDictionary *attrs = [as attributesAtIndex:0 effectiveRange:NULL];
                    id f = attrs[@"AXFont"];
                    if ([f isKindOfClass:[NSDictionary class]]) {
                        NSNumber *n = ((NSDictionary *)f)[@"AXFontSize"];
                        if ([n isKindOfClass:[NSNumber class]]) fontSize = n.doubleValue;
                    }
                }
            }
            CFRelease(abox);
        }
        CFRelease(rv);
    }
    if (fontSize < 6.0 || fontSize > 72.0) fontSize = 16.0;

    NSFont *font = [NSFont systemFontOfSize:fontSize];
    NSAttributedString *mas = [[NSAttributedString alloc] initWithString:text
                                                              attributes:@{NSFontAttributeName: font}];
    CTFramesetterRef fs = CTFramesetterCreateWithAttributedString((__bridge CFAttributedStringRef)mas);
    if (!fs) return NSZeroRect;
    CGSize fit = CTFramesetterSuggestFrameSizeWithConstraints(fs, CFRangeMake(0, 0), NULL,
                                                              CGSizeMake(sz.width, CGFLOAT_MAX), NULL);
    const CGFloat frameH = MAX(sz.height, ceil(fit.height) + 2.0);
    const CGRect pathRect = CGRectMake(0, 0, sz.width, frameH);
    CGPathRef path = CGPathCreateWithRect(pathRect, NULL);
    CTFrameRef frame = CTFramesetterCreateFrame(fs, CFRangeMake(0, 0), path, NULL);
    CGPathRelease(path);
    CFRelease(fs);
    if (!frame) return NSZeroRect;

    CFArrayRef lines = CTFrameGetLines(frame);
    const CFIndex nLines = lines ? CFArrayGetCount(lines) : 0;
    if (nLines <= 0) { CFRelease(frame); return NSZeroRect; }
    CGPoint *origins = (CGPoint *)calloc((size_t)nLines, sizeof(CGPoint));
    if (!origins) { CFRelease(frame); return NSZeroRect; }
    CTFrameGetLineOrigins(frame, CFRangeMake(0, 0), origins);

    // 找光标所在行；恰好在行尾时优先落到下一行行首。
    CFIndex chosen = -1;
    for (CFIndex i = 0; i < nLines; ++i) {
        CTLineRef ln = (CTLineRef)CFArrayGetValueAtIndex(lines, i);
        CFRange lr = CTLineGetStringRange(ln);
        if ((CFIndex)idx >= lr.location && (CFIndex)idx < lr.location + lr.length) { chosen = i; break; }
        if ((CFIndex)idx == lr.location + lr.length && i == nLines - 1) { chosen = i; break; }
    }
    if (chosen < 0) chosen = nLines - 1;
    CTLineRef line = (CTLineRef)CFArrayGetValueAtIndex(lines, chosen);
    CFRange lr = CTLineGetStringRange(line);
    CFIndex lineIdx = (CFIndex)idx;
    if (lineIdx < lr.location) lineIdx = lr.location;
    if (lineIdx > lr.location + lr.length) lineIdx = lr.location + lr.length;

    CGFloat ascent = 0, descent = 0, leading = 0;
    CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
    const CGFloat offX = (CGFloat)CTLineGetOffsetForStringIndex(line, lineIdx, NULL);
    const CGFloat fromTop = frameH - (origins[chosen].y + ascent);
    const CGFloat lineH = MAX(12.0, ascent + descent + leading);
    const NSRect cg = NSMakeRect(pos.x + origins[chosen].x + offX, pos.y + fromTop, 1.0, lineH);
    free(origins);
    CFRelease(frame);
    return WubiCocoaRectFromCG(cg);
}

// 辅助功能取真正插入点（需系统设置里给王的五笔开启辅助功能权限）。
// preferredIndex 为预编辑文本在输入框里的字符下标（NSNotFound 表示按当前选区取）。
// 必须在按键事件返回之后、在后台线程调用：豆包等应用在等待输入法回复按键事件时
// 自身主线程被占住，此时同步查 AX 只会超时拿到 0，还会拖慢每个按键。
static NSRect WubiAccessibilityCaretRectForPID(pid_t targetPid, NSUInteger preferredIndex) {
    if (!AXIsProcessTrusted() || WubiAXCircuitOpen()) return NSZeroRect;
    const CFAbsoluteTime started = CFAbsoluteTimeGetCurrent();
    AXUIElementRef el = WubiCopyFocusedAXElement(targetPid);
    if (el && CFAbsoluteTimeGetCurrent() - started > 0.12) {
        CFRelease(el);
        el = nullptr;
    }
    NSRect out = NSZeroRect;
    if (el) {
        out = WubiAXInsertionCaretRect(el);
        if (!WubiCaretRectLooksLikeInsertion(out)) {
            out = WubiAXTextLayoutCaretRect(el, preferredIndex);
        }
        CFRelease(el);
    }
    WubiAXRecordLatency(started);
    return out;
}

// 兜底 2：当前前台应用的最大可见窗口（无辅助功能权限时至少别跟鼠标跑）。
static NSRect WubiFrontWindowAnchorRect(void) {
    NSRunningApplication *front = [[NSWorkspace sharedWorkspace] frontmostApplication];
    if (!front) return NSZeroRect;
    const pid_t pid = front.processIdentifier;
    CFArrayRef arr = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly |
                                                kCGWindowListExcludeDesktopElements,
                                                kCGNullWindowID);
    if (!arr) return NSZeroRect;
    NSArray *wins = CFBridgingRelease(arr);
    NSRect best = NSZeroRect;
    CGFloat bestArea = 0;
    for (NSDictionary *d in wins) {
        if ([d[(id)kCGWindowLayer] intValue] != 0) continue;
        if ([d[(id)kCGWindowOwnerPID] intValue] != pid) continue;
        CGRect b = CGRectZero;
        if (!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)d[(id)kCGWindowBounds], &b)) continue;
        if (b.size.width < 120.0 || b.size.height < 80.0) continue;
        const CGFloat area = b.size.width * b.size.height;
        if (area > bestArea) {
            bestArea = area;
            best = WubiCocoaRectFromCG(b);
        }
    }
    if (bestArea <= 0) return NSZeroRect;
    return WubiAnchorFromBox(best);
}

- (NSRect)caretRectForClient:(id)client {
    _needAsyncAX = NO;
    if (client) {
        NSRange marked = NSMakeRange(NSNotFound, 0);
        if ([client respondsToSelector:@selector(markedRange)]) {
            marked = [client markedRange];
        }
        NSRange sel = NSMakeRange(NSNotFound, 0);
        if ([client respondsToSelector:@selector(selectedRange)]) {
            sel = [client selectedRange];
        }

        // 一、优先用客户端自己给出的预编辑/插入点矩形。必须先于 AX：
        // 微信等客户端能直接给准位置，而对其做 AX 查询会超时阻塞键盘处理。
        if (marked.location != NSNotFound && marked.length > 0) {
            NSRect firstMarked = NSZeroRect;
            NSRect firstChar = NSZeroRect;
            NSRect attrMarked = NSZeroRect;
            if ([client respondsToSelector:@selector(firstRectForCharacterRange:actualRange:)]) {
                firstMarked = [client firstRectForCharacterRange:marked actualRange:NULL];
                // 有的 Chromium 客户端对多字符 markedRange 返回整行；改取预编辑首字符。
                firstChar = [client firstRectForCharacterRange:NSMakeRange(marked.location, 1) actualRange:NULL];
            }
            if ([client respondsToSelector:@selector(attributesForCharacterIndex:lineHeightRectangle:)]) {
                [client attributesForCharacterIndex:(NSInteger)marked.location lineHeightRectangle:&attrMarked];
            }
            NSLog(@"[WWrect] m=%ld,%ld s=%ld,%ld fm=%.1f,%.1f %.1fx%.1f fc=%.1f,%.1f %.1fx%.1f am=%.1f,%.1f %.1fx%.1f",
                  (long)marked.location, (long)marked.length, (long)sel.location, (long)sel.length,
                  firstMarked.origin.x, firstMarked.origin.y, firstMarked.size.width, firstMarked.size.height,
                  firstChar.origin.x, firstChar.origin.y, firstChar.size.width, firstChar.size.height,
                  attrMarked.origin.x, attrMarked.origin.y, attrMarked.size.width, attrMarked.size.height);
            if (WubiCaretRectLooksLikeMarked(firstMarked)) {
                _lastCaretRect = firstMarked;
                _lastCaretClient = client;
                return firstMarked;
            }
            if (WubiCaretRectLooksLikeGlyph(firstChar)) {
                _lastCaretRect = firstChar;
                _lastCaretClient = client;
                return firstChar;
            }
            // Electron/Chromium 客户端的 firstRect 常给整行/整框，
            // 但 attributesForCharacterIndex 按 markedRange 起点能取到预编辑字符的矩形。
            if (WubiCaretRectLooksLikeTextAnchor(attrMarked)) {
                const NSRect anchor = NSMakeRect(NSMinX(attrMarked), NSMinY(attrMarked), 1.0, attrMarked.size.height);
                _lastCaretRect = anchor;
                _lastCaretClient = client;
                return anchor;
            }
        }

        // 二、当前插入点：索引 0 是文档开头，长文档里常常在屏幕外，不能当作光标。
        // 组合期间 selectedRange 应落在 markedRange 内；落到 0 说明客户端给了假值。
        BOOL selTrusted = (sel.location != NSNotFound);
        if (selTrusted && marked.location != NSNotFound && marked.length > 0) {
            const NSUInteger end = marked.location + marked.length;
            if (sel.location < marked.location || sel.location > end) selTrusted = NO;
        }
        if (selTrusted) {
            if ([client respondsToSelector:@selector(attributesForCharacterIndex:lineHeightRectangle:)]) {
                NSRect lineRect = NSZeroRect;
                [client attributesForCharacterIndex:(NSInteger)sel.location lineHeightRectangle:&lineRect];
                if (WubiCaretRectLooksLikeInsertion(lineRect)) {
                    _lastCaretRect = lineRect;
                    _lastCaretClient = client;
                    return lineRect;
                }
            }
            if ([client respondsToSelector:@selector(firstRectForCharacterRange:actualRange:)]) {
                const NSRect r = [client firstRectForCharacterRange:NSMakeRange(sel.location, 0) actualRange:NULL];
                if (WubiCaretRectLooksLikeInsertion(r)) {
                    _lastCaretRect = r;
                    _lastCaretClient = client;
                    return r;
                }
            }
        }

        // 三、同一客户端上次可信的光标位置（输入框没变时比跳到窗口边缘更准）。
        // 同时仍排队一次异步 AX 查询，让候选窗继续跟着光标前进。
        if (client == _lastCaretClient && WubiCaretRectUsable(_lastCaretRect)) {
            if (AXIsProcessTrusted()) {
                _needAsyncAX = YES;
                _asyncAXPref = (marked.location != NSNotFound && marked.length > 0)
                                   ? marked.location : NSNotFound;
            }
            return _lastCaretRect;
        }

        // 四、客户端矩形都不可用：先返回已有锚点，AX 放到按键事件返回后的后台线程查。
        // 不能在 handleEvent 里同步查 AX：目标应用正等输入法回复，AX 不会响应。
        if (AXIsProcessTrusted()) {
            _needAsyncAX = YES;
            _asyncAXPref = (marked.location != NSNotFound && marked.length > 0)
                               ? marked.location : NSNotFound;
        } else {
            // 没权限时提示一次，用户到系统设置里打开后立即生效。
            WubiPromptAccessibilityOnce();
        }
    }
    // 五、前台窗口左下角（异步 AX 结果到达后会把候选窗移到真实输入光标）
    NSRect fb = WubiFrontWindowAnchorRect();
    if (WubiCaretRectUsable(fb)) return fb;
    // 七、最后兜底：主屏工作区左下角固定锚点，绝不退回鼠标
    NSScreen *s = [NSScreen mainScreen];
    const NSRect vf = s ? s.visibleFrame : NSMakeRect(0, 0, 1024, 768);
    return NSMakeRect(NSMinX(vf) + 20.0, NSMinY(vf) + 20.0, 1.0, 20.0);
}

#pragma mark - 候选窗归属与自愈

// 只收窗和本地状态，不碰共享引擎、不回调任何客户端（供其它控制器调用）
- (void)abandonPanelOnly {
    [self stopWatchdog];
    _hasMarked = NO;
    _clientSawMarked = NO;
    [_panel hidePanel];
}

- (void)hideOtherControllers {
    NSArray<WangWubiInputController *> *list = [allControllers() allObjects];
    for (WangWubiInputController *c in list) {
        if (c != self) [c abandonPanelOnly];
    }
}

- (void)startWatchdog {
    if (_watchdog) return;
    __weak WangWubiInputController *weakSelf = self;
    _watchdog = [NSTimer timerWithTimeInterval:0.2
                                       repeats:YES
                                         block:^(NSTimer *timer) {
        (void)timer;
        [weakSelf validateComposition];
    }];
    [[NSRunLoop mainRunLoop] addTimer:_watchdog forMode:NSRunLoopCommonModes];
}

- (void)stopWatchdog {
    [_watchdog invalidate];
    _watchdog = nil;
}

// 候选窗可见期间每 0.2 秒核对一次：
//  1. 自己不是当前活动控制器了（焦点已转走但没收到 deactivateServer）→ 收窗；
//  2. 客户端已经丢掉了预编辑（hasMarkedText 从 YES 变成 NO，典型是网页输入框
//     被页面重渲染/清空）→ 取消残留编码并收窗，避免窗口永久卡住不动。
- (void)validateComposition {
    @autoreleasepool {
        if (!_panel.isPanelVisible) {
            [self stopWatchdog];
            return;
        }
        if (gActiveController != self) {
            _hasMarked = NO;
            _clientSawMarked = NO;
            [_panel hidePanel];
            [self stopWatchdog];
            NSLog(@"[WangWubi] 自愈：候选窗已不属于当前活动控制器，收起残留窗口 (%p)", self);
            return;
        }
        id client = _currentClient;
        if (!_hasMarked || !client) return;
        if (![client respondsToSelector:@selector(markedRange)]) return;

        // 只有停手一段时间（至少 0.9 秒没有按键）仍然连续查不到预编辑，
        // 才认定客户端真的丢掉了预编辑；连打过程中的异步刷新一律不打断。
        const NSTimeInterval now = CFAbsoluteTimeGetCurrent();
        if (_lastKeyTime > 0 && now - _lastKeyTime < 0.9) {
            _droppedStrikes = 0;
            return;
        }
        if (clientHasMarkedText(client)) {
            _clientSawMarked = YES;
            _droppedStrikes = 0;
        } else if (_clientSawMarked) {
            if (++_droppedStrikes >= 3) {
                _droppedStrikes = 0;
                [self resetForDroppedComposition];
            }
        }
    }
}

// 客户端曾经报告过预编辑、现在却没有了 → 说明它没通知输入法就自己清掉了组合
- (void)resetForDroppedComposition {
    id client = _currentClient;
    if (_hasMarked && client) {
        // 无论客户端是否还肯报告 markedRange，都先把可能残留的预编辑清掉，
        // 避免引擎已清空但输入框里还留着旧字母。
        [client setMarkedText:@""
               selectionRange:NSMakeRange(0, 0)
            replacementRange:NSMakeRange(NSNotFound, NSNotFound)];
    }
    resetSharedEngineState();
    _hasMarked = NO;
    _clientSawMarked = NO;
    _droppedStrikes = 0;
    _lastKeyTime = 0;
    [self stopWatchdog];
    [_panel hidePanel];
    NSLog(@"[WangWubi] 自愈：客户端已丢弃预编辑，取消残留编码并收起候选窗 (%p)", self);
}

- (void)cancelIfComposing:(id)sender {
    if (!_hasMarked && !_panel.isPanelVisible) return;
    [self cancelComposition:sender];
}

- (void)cancelComposition:(id)sender {
    wubi_ipc::KeyReply rep;
    // 只有当前活动控制器（或尚无活动控制器）才清共享引擎，避免旧控制器误清
    if (gActiveController == self || gActiveController == nil) {
        std::lock_guard<std::mutex> lk(g_coreMutex);
        if (g_coreReady) coreInstance().onFocusLost(rep);
    }
    [self applyReply:rep client:sender];
    [self stopWatchdog];
    _hasMarked = NO;
    _clientSawMarked = NO;
    [_panel hidePanel];
}

@end
