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

#pragma mark - 引擎单例

static InputCore &coreInstance(void) {
    // 故意不析构：输入法进程随系统存活，退出时由 OS 回收
    static InputCore *core = new InputCore();
    return *core;
}

static std::mutex g_coreMutex;
static BOOL         g_coreReady = NO;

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

#pragma mark - 控制器

@implementation WangWubiInputController

- (id)initWithServer:(IMKServer *)server delegate:(id)delegate client:(id)inputClient {
    self = [super initWithServer:server delegate:delegate client:inputClient];
    if (!self) return nil;

    _currentClient = inputClient;
    _panel = [[WubiCandidatePanel alloc] init];
    _hasMarked = NO;

    __weak WangWubiInputController *weakSelf = self;
    _panel.onPick = ^(NSInteger globalIndex) {
        WangWubiInputController *strongSelf = weakSelf;
        if (!strongSelf) return;
        [strongSelf pickGlobalIndex:globalIndex client:strongSelf->_currentClient];
    };

    ensureCoreLoaded();
    [self refreshUiStyle];
    return self;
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
    _currentClient = sender;
    [self refreshUiStyle];
    NSLog(@"[WangWubi] activated");
}

- (void)deactivateServer:(id)sender {
    (void)sender;
    // 与 Windows 的 Deactivate 一致：取消未上屏编码，收起候选窗
    {
        std::lock_guard<std::mutex> lk(g_coreMutex);
        if (g_coreReady) {
            wubi_ipc::KeyReply dummy;
            coreInstance().onFocusLost(dummy);
        }
    }
    [_panel hidePanel];
    _hasMarked = NO;
    NSLog(@"[WangWubi] deactivated");
}

// 系统要求提交/取消组合（切换输入法、点击别处等）
- (void)commitComposition:(id)sender {
    [self cancelComposition:sender];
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

    // 外观设置热加载：Windows 版每次按键都检查 settings.ini 有没有变，改完下一次按键就生效；
    // macOS 版原来只在切换到本输入法时读一次，用户在设置里改了配色或字号看不到变化。
    [self refreshUiStyleIfChanged];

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
- (BOOL)handleFlagsChanged:(NSEvent *)event client:(id)sender {
    const unsigned short kc = event.keyCode;
    uint32_t vk = 0;
    NSEventModifierFlags mask = 0;

    if (kc == 0x38)      { vk = VK_LSHIFT; mask = NSEventModifierFlagShift; }
    else if (kc == 0x3C) { vk = VK_RSHIFT; mask = NSEventModifierFlagShift; }
    else if (kc == 0x39) { vk = VK_CAPITAL; mask = NSEventModifierFlagCapsLock; }
    else return NO;      // Control / Option / Command 不参与五笔状态机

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
    // Shift 单击切中英会体现在 setConversion 上；这里照常应用（可能清空候选窗）
    [self applyReply:rep client:sender];
    return NO;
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
    } else if (r.cancelPreedit) {
        if (_hasMarked && client) {
            [client setMarkedText:@""
                   selectionRange:NSMakeRange(0, 0)
                replacementRange:NSMakeRange(NSNotFound, NSNotFound)];
        }
        _hasMarked = NO;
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
        }
    }

    // 2) 候选窗
    if (r.showCand) {
        [self showCandidates:r client:client];
    } else {
        [_panel hidePanel];
    }

    // 3) setConversion（中英状态）在 macOS 上不需要写系统隔间：
    //    输入法自身维护 zhMode，界面由候选窗/预编辑体现
}

- (void)showCandidates:(const wubi_ipc::KeyReply &)r client:(id)client {
    NSMutableArray<NSString *> *list = [NSMutableArray arrayWithCapacity:r.candidates.size()];
    for (const auto &w : r.candidates) [list addObject:W2NS(w)];

    NSString *code = W2NS(r.code);
    const NSRect caret = [self caretRectForClient:client];
    const BOOL sameCode = [_panel showForCaret:caret code:code candidates:list];

    if (!sameCode) {
        // 新编码：从引擎给的选中项开始（正常就是第 1 个）
        NSInteger local = (NSInteger)r.selIndex - (NSInteger)r.pageStart;
        if (local < 0) local = 0;
        [_panel selectIndex:local];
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

// 光标矩形（屏幕坐标，左下原点）—— 候选窗据此贴到光标下方
- (NSRect)caretRectForClient:(id)client {
    if (!client) {
        const NSPoint m = [NSEvent mouseLocation];
        return NSMakeRect(m.x, m.y - 20, 2, 20);
    }
    // 一、优先按「当前插入点」取，而不是文档第 0 个字符。
    // 索引 0 是文档开头，长文档里它常常在屏幕外，取到的矩形会把候选窗
    // 拉到别的显示器底部，这就是双屏下候选窗跑错屏的根因。
    NSRange sel = NSMakeRange(NSNotFound, 0);
    if ([client respondsToSelector:@selector(selectedRange)]) {
        sel = [client selectedRange];
    }
    if (sel.location != NSNotFound) {
        if ([client respondsToSelector:@selector(attributesForCharacterIndex:lineHeightRectangle:)]) {
            NSRect lineRect = NSZeroRect;
            [client attributesForCharacterIndex:(NSInteger)sel.location lineHeightRectangle:&lineRect];
            if (WubiCaretRectUsable(lineRect)) return lineRect;
        }
        if ([client respondsToSelector:@selector(firstRectForCharacterRange:actualRange:)]) {
            const NSRect r = [client firstRectForCharacterRange:NSMakeRange(sel.location, 0) actualRange:NULL];
            if (WubiCaretRectUsable(r)) return r;
        }
    }
    // 二、退一步：用正在标记的文本 range 取矩形
    if ([client respondsToSelector:@selector(markedRange)] &&
        [client respondsToSelector:@selector(firstRectForCharacterRange:actualRange:)]) {
        const NSRange probe = [client markedRange];
        if (probe.location != NSNotFound && probe.length > 0) {
            const NSRect r = [client firstRectForCharacterRange:probe actualRange:NULL];
            if (WubiCaretRectUsable(r)) return r;
        }
    }
    // 三、最后退回鼠标位置，保证候选窗至少可见
    const NSPoint m = [NSEvent mouseLocation];
    return NSMakeRect(m.x, m.y - 20, 2, 20);
}

- (void)cancelIfComposing:(id)sender {
    if (!_hasMarked && !_panel.isPanelVisible) return;
    [self cancelComposition:sender];
}

- (void)cancelComposition:(id)sender {
    wubi_ipc::KeyReply rep;
    {
        std::lock_guard<std::mutex> lk(g_coreMutex);
        if (g_coreReady) coreInstance().onFocusLost(rep);
    }
    [self applyReply:rep client:sender];
    [_panel hidePanel];
    _hasMarked = NO;
}

@end
