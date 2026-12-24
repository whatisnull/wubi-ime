// 王的五笔设置（macOS）—— 概览 / 外观 / 词库 三页
#import "SettingsPages.h"
#import "SettingsWindow.h"
#import "SXTheme.h"
#include <string>
#include <vector>
#include <cstdio>
#include <cwchar>
#include "settings.h"
#include "brand.h"

#pragma mark - 通用小工具

NSString *W2NS(const wchar_t *w) {
    if (w == nullptr) return @"";
    const size_t n = wcslen(w);
    if (n == 0) return @"";
    NSString *s = [[NSString alloc] initWithBytes:w
                                           length:n * sizeof(wchar_t)
                                         encoding:NSUTF32LittleEndianStringEncoding];
    return s ?: @"";
}

NSString *W2NSs(const std::wstring &w) {
    if (w.empty()) return @"";
    NSString *s = [[NSString alloc] initWithBytes:w.data()
                                           length:w.size() * sizeof(wchar_t)
                                         encoding:NSUTF32LittleEndianStringEncoding];
    return s ?: @"";
}

static NSTextField *Label(NSString *text, CGFloat size, BOOL bold, NSColor *color) {
    NSTextField *l = [NSTextField labelWithString:text ?: @""];
    l.font = [SXTheme font:size bold:bold];
    l.textColor = color;
    l.lineBreakMode = NSLineBreakByWordWrapping;
    // 系统给的 fitting 高度比实际行高略小，直接用作排版高度会把字顶切掉
    NSSize sz = l.frame.size;
    l.frame = NSMakeRect(0, 0, sz.width, MAX(sz.height, size + 8));
    return l;
}

static NSTextField *WrapLabel(NSString *text, CGFloat size, NSColor *color, CGFloat width) {
    NSTextField *l = [NSTextField labelWithString:text ?: @""];
    l.font = [SXTheme font:size bold:NO];
    l.textColor = color;
    l.maximumNumberOfLines = 0;
    l.lineBreakMode = NSLineBreakByWordWrapping;
    l.preferredMaxLayoutWidth = width;

    // 多行正文给一点行距，否则两行挤在一起很难读
    NSMutableParagraphStyle *ps = [[NSMutableParagraphStyle alloc] init];
    ps.lineSpacing = 3.5;
    ps.paragraphSpacing = 3.0;
    ps.lineBreakMode = NSLineBreakByWordWrapping;
    l.attributedStringValue = [[NSAttributedString alloc] initWithString:text ?: @"" attributes:@{
        NSFontAttributeName: l.font,
        NSForegroundColorAttributeName: color,
        NSParagraphStyleAttributeName: ps
    }];

    NSTextFieldCell *cell = (NSTextFieldCell *)l.cell;
    NSSize need = [cell cellSizeForBounds:NSMakeRect(0, 0, width, CGFLOAT_MAX)];
    l.frame = NSMakeRect(0, 0, width, ceil(need.height) + 6);
    return l;
}

@implementation SXStack {
    CGFloat _y;
    CGFloat _w;
    NSMutableArray<NSNumber *> *_gaps;
}

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithFrame:NSMakeRect(0, 0, width, 10)])) {
        _pad = 16;
        _radius = 12;
        _w = width;
        _y = _pad;
        _gaps = [NSMutableArray array];
    }
    return self;
}

- (BOOL)isFlipped { return YES; }

- (void)add:(NSView *)v gap:(CGFloat)gap {
    if (v == nil) return;
    _y += gap;
    CGFloat inner = _w - _pad * 2;
    NSRect f = v.frame;
    // 文本一律占满整行（否则 label 会按自身窄宽度折行）；其他控件保留自己的宽度
    if ([v isKindOfClass:[NSTextField class]] || f.size.width <= 0 || f.size.width > inner)
        f.size.width = inner;
    f.origin = NSMakePoint(_pad, _y);
    v.frame = f;
    [self addSubview:v];
    [_gaps addObject:@(gap)];
    _y += f.size.height;
}

- (void)addRow:(NSArray<NSView *> *)views gap:(CGFloat)gap spacing:(CGFloat)spacing {
    if (views.count == 0) return;
    CGFloat x = 0, h = 0;
    for (NSView *v in views) h = MAX(h, v.frame.size.height);
    NSView *row = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, _w - _pad * 2, h)];
    for (NSView *v in views) {
        NSRect f = v.frame;
        f.origin = NSMakePoint(x, 0);
        v.frame = f;
        [row addSubview:v];
        x += f.size.width + spacing;
    }
    [self add:row gap:gap];
}

- (void)relayout {
    CGFloat y = _pad;
    const CGFloat inner = _w - _pad * 2;
    NSArray<NSView *> *subs = self.subviews;
    for (NSInteger i = 0; i < (NSInteger)subs.count; i++) {
        NSView *v = subs[(NSUInteger)i];
        y += (i < (NSInteger)_gaps.count) ? _gaps[(NSUInteger)i].doubleValue : 0;
        NSRect f = v.frame;
        if ([v isKindOfClass:[NSTextField class]] || f.size.width <= 0 || f.size.width > inner)
            f.size.width = inner;
        f.origin = NSMakePoint(_pad, y);
        v.frame = f;
        y += f.size.height;
    }
    NSRect sf = self.frame;
    sf.size.height = y + _pad;
    self.frame = sf;
}

- (void)reset {
    for (NSView *v in [self.subviews copy]) [v removeFromSuperview];
    [_gaps removeAllObjects];
    _y = _pad;
    NSRect f = self.frame;
    f.size.height = 10;
    self.frame = f;
}

- (CGFloat)finish {
    CGFloat h = _y + _pad;
    NSRect f = self.frame;
    f.size.height = h;
    self.frame = f;
    return h;
}

- (void)drawRect:(NSRect)dirty {
    if (!self.card) return;
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 0.5, 0.5)
                                                    xRadius:self.radius yRadius:self.radius];
    [[SXTheme card] setFill];
    [p fill];
    [[SXTheme border] setStroke];
    p.lineWidth = 1;
    [p stroke];
}

@end

#pragma mark - 页基类

@interface SXPage ()
@property (nonatomic, readwrite) CGFloat contentWidth;
@end

@implementation SXPage

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithFrame:NSMakeRect(0, 0, width, 400)])) {
        _contentWidth = width;
        self.autoresizesSubviews = NO;
    }
    return self;
}

- (BOOL)isFlipped { return YES; }
- (void)refresh {}

@end

#pragma mark - 安装状态查询

static NSString *IMBundleVersionAt(NSString *appPath) {
    NSString *plist = [appPath stringByAppendingPathComponent:@"Contents/Info.plist"];
    NSDictionary *d = [NSDictionary dictionaryWithContentsOfFile:plist];
    return d[@"CFBundleShortVersionString"];
}

NSString *SXInputMethodPath(void) {
    NSArray<NSString *> *cands = @[
        [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Input Methods/WangWubi86.app"],
        @"/Library/Input Methods/WangWubi86.app"
    ];
    for (NSString *p in cands) {
        if ([[NSFileManager defaultManager] fileExistsAtPath:p]) return p;
    }
    return nil;
}

NSString *SXInstalledIMVersion(void) {
    NSString *p = SXInputMethodPath();
    return p ? IMBundleVersionAt(p) : nil;
}

NSString *SXDictPathForSettings(void) {
    // 用户目录的这份优先：引擎也会先看它，装了就不用动系统目录里的词库
    NSString *user = [W2NSs(wubiUserDir()) stringByAppendingPathComponent:@"data/wubi86.txt"];
    if ([[NSFileManager defaultManager] fileExistsAtPath:user]) return user;
    NSString *im = SXInputMethodPath();
    if (im) return [im stringByAppendingPathComponent:@"Contents/Resources/data/wubi86.txt"];
    return user;
}

NSInteger SXDictEntryCount(NSString *path, long long *bytesOut) {
    if (bytesOut) *bytesOut = 0;
    NSData *d = [NSData dataWithContentsOfFile:path];
    if (d == nil) return 0;
    if (bytesOut) *bytesOut = (long long)d.length;
    const char *p = (const char *)d.bytes;
    const NSUInteger n = d.length;
    NSInteger lines = 0;
    for (NSUInteger i = 0; i < n; i++) if (p[i] == '\n') lines++;
    if (n > 0 && p[n - 1] != '\n') lines++;
    return lines;
}

static NSString *SizeText(long long bytes) {
    if (bytes <= 0) return @"—";
    if (bytes < 1024) return [NSString stringWithFormat:@"%lld B", bytes];
    if (bytes < 1024 * 1024) return [NSString stringWithFormat:@"%.1f KB", bytes / 1024.0];
    return [NSString stringWithFormat:@"%.1f MB", bytes / (1024.0 * 1024.0)];
}

// 输入法有没有被登记进「输入法列表」。第三方输入法的登记存在
// com.apple.inputsources 的 AppleEnabledThirdPartyInputSources 里，
// 这里只读不写，判断自家那一条在不在。
BOOL SXIMRegisteredInInputSources(void) {
    CFArrayRef arr = (CFArrayRef)CFPreferencesCopyAppValue(
        CFSTR("AppleEnabledThirdPartyInputSources"), CFSTR("com.apple.inputsources"));
    BOOL found = NO;
    if (arr) {
        CFStringRef want = CFSTR("com.whatisnull.inputmethod.WangWubi86");
        CFIndex n = CFArrayGetCount(arr);
        for (CFIndex i = 0; i < n; i++) {
            CFDictionaryRef d = (CFDictionaryRef)CFArrayGetValueAtIndex(arr, i);
            CFStringRef b = (CFStringRef)CFDictionaryGetValue(d, CFSTR("Bundle ID"));
            if (b && CFEqual(b, want)) { found = YES; break; }
        }
        CFRelease(arr);
    }
    return found;
}

// 圆角小徽标（概览页右上的状态标记，与 Windows 版同位置）
static NSTextField *BadgeLabel(NSString *text, NSColor *color) {
    NSTextField *l = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 10, 22)];
    l.stringValue = text;
    l.font = [SXTheme font:11 bold:YES];
    l.textColor = color;
    l.alignment = NSTextAlignmentCenter;
    l.bezeled = NO; l.drawsBackground = NO; l.editable = NO; l.selectable = NO;
    [l sizeToFit];
    NSRect f = l.frame;
    f.size.width = ceil(f.size.width) + 18;
    f.size.height = 22;
    l.frame = f;
    l.wantsLayer = YES;
    l.layer.cornerRadius = 11;
    l.layer.backgroundColor = [color colorWithAlphaComponent:0.14].CGColor;
    return l;
}

#pragma mark - 页面公共小件

static NSTextField *TitleLabel(NSString *t, CGFloat size) {
    return Label(t, size, YES, [SXTheme text]);
}

// 路径这类长串：单行、中间省略，能同时看到开头与结尾
static NSTextField *PathLabel(NSString *s, CGFloat width, CGFloat size) {
    NSTextField *l = [NSTextField labelWithString:s ?: @""];
    l.font = [SXTheme font:size bold:NO];
    l.textColor = [SXTheme textMuted];
    l.lineBreakMode = NSLineBreakByTruncatingMiddle;
    l.maximumNumberOfLines = 1;
    l.frame = NSMakeRect(0, 0, width, size + 5);
    return l;
}

#pragma mark - 概览

@implementation SXOverviewPage {
    SXStack *_outer;
}

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithWidth:width])) {
        const CGFloat inner = width - 48;
        _outer = [[SXStack alloc] initWithWidth:inner];
        _outer.pad = 0;
        _outer.card = NO;
        _outer.frame = NSMakeRect(24, 20, inner, 10);
        [self addSubview:_outer];
        [self rebuild];
    }
    return self;
}

- (void)refresh { [self rebuild]; }

- (void)rebuild {
    [_outer reset];
    const CGFloat inner = _outer.frame.size.width;
    const CGFloat cw = inner - 36;

    NSString *ver = SXInstalledIMVersion();
    NSString *imPath = SXInputMethodPath();

    // 一、状态（右上角状态徽标与 Windows 版一致）
    const BOOL reg = SXIMRegisteredInInputSources();
    SXStack *c1 = [[SXStack alloc] initWithWidth:inner];
    c1.pad = 18;
    c1.card = YES;
    NSString *badgeText = ver ? (reg ? @"已在输入法列表" : @"未加入输入法列表") : @"未安装";
    NSColor *badgeColor = ver ? (reg ? [SXTheme success] : [SXTheme warn]) : [SXTheme textMuted];
    // 标题与状态徽标同处一行：徽标贴右边（与 Windows 版同位）
    NSView *head = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 26)];
    NSTextField *titleL = TitleLabel(SXBrandCN, 19);
    titleL.frame = NSMakeRect(0, 0, MIN(cw, 240), 26);
    [head addSubview:titleL];
    NSTextField *badge = BadgeLabel(badgeText, badgeColor);
    NSRect bf = badge.frame;
    bf.origin = NSMakePoint(MAX(0, cw - bf.size.width), 2);
    badge.frame = bf;
    [head addSubview:badge];
    [c1 add:head gap:0];
    [c1 add:Label([NSString stringWithFormat:@"五笔86 · 原生 macOS 输入法 · 本程序 v%@", SXVersionShort()],
                  11.5, NO, [SXTheme textMuted]) gap:3];
    if (ver) {
        [c1 add:WrapLabel([NSString stringWithFormat:@"输入法已安装 · v%@", ver],
                          12.5, [SXTheme textSub], cw) gap:16];
        if (imPath) [c1 add:PathLabel(imPath, cw, 10.5) gap:4];
    } else {
        [c1 add:WrapLabel(@"还没有安装输入法本体。运行 pkg/dmg 安装包后回到这里即可看到状态。",
                          12.5, [SXTheme warn], cw) gap:16];
    }

    SXButton *b1 = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 104, 32)];
    b1.title = @"输入法设置";
    b1.target = self;
    b1.action = @selector(openKeyboardSettings:);
    SXButton *b2 = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 100, 32)];
    b2.primary = NO;
    b2.title = @"词库文件夹";
    b2.target = self;
    b2.action = @selector(openDictFolder:);
    SXButton *b3 = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 88, 32)];
    b3.primary = NO;
    b3.title = @"安装位置";
    b3.target = self;
    b3.action = @selector(revealInstall:);
    SXButton *b4 = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 76, 32)];
    b4.primary = NO;
    b4.title = @"卸载";
    b4.target = self;
    b4.action = @selector(uninstallIM:);
    [c1 addRow:@[b1, b2, b3, b4] gap:18 spacing:8];
    [c1 finish];
    [_outer add:c1 gap:0];

    // 二、三步开始使用
    SXStack *c2 = [[SXStack alloc] initWithWidth:inner];
    c2.pad = 18;
    c2.card = YES;
    [c2 add:Label(@"三步开始使用", 13, YES, [SXTheme text]) gap:0];
    [c2 add:WrapLabel(@"1. 打开「系统设置 → 键盘 → 输入法」，点「+」添加「王的五笔」", 12, [SXTheme textSub], cw) gap:12];
    [c2 add:WrapLabel(@"2. 用 Control + 空格（或输入法菜单）切换到五笔", 12, [SXTheme textSub], cw) gap:7];
    [c2 add:WrapLabel(@"3. 直接按五笔86 编码打字，空格上屏，数字键选词", 12, [SXTheme textSub], cw) gap:7];
    [c2 finish];
    [_outer add:c2 gap:16];

    // 三、当前词库
    SXStack *c3 = [[SXStack alloc] initWithWidth:inner];
    c3.pad = 18;
    c3.card = YES;
    [c3 add:Label(@"当前词库", 13, YES, [SXTheme text]) gap:0];
    NSString *dp = SXDictPathForSettings();
    long long bytes = 0;
    NSInteger n = SXDictEntryCount(dp, &bytes);
    if (n > 0) {
        [c3 add:Label([NSString stringWithFormat:@"%ld 条 · %@", (long)n, SizeText(bytes)],
                      12, NO, [SXTheme textSub]) gap:8];
        NSDictionary *at = [[NSFileManager defaultManager] attributesOfItemAtPath:dp error:nil];
        NSDate *md = at[NSFileModificationDate];
        if (md) {
            NSDateFormatter *df = [[NSDateFormatter alloc] init];
            df.dateFormat = @"yyyy-MM-dd HH:mm";
            [c3 add:Label([NSString stringWithFormat:@"更新于 %@", [df stringFromDate:md]],
                          11, NO, [SXTheme textMuted]) gap:4];
        }
        [c3 add:PathLabel(dp, cw, 10.5) gap:4];
    } else {
        [c3 add:WrapLabel(@"没有找到词库文件。", 12, [SXTheme warn], cw) gap:8];
    }
    [c3 finish];
    [_outer add:c3 gap:16];

    // 四、本地数据（与 Windows 版同位置同内容）
    SXStack *c4 = [[SXStack alloc] initWithWidth:inner];
    c4.pad = 18;
    c4.card = YES;
    [c4 add:Label(@"本地数据", 13, YES, [SXTheme text]) gap:0];
    [c4 add:WrapLabel(@"点选调权、自造词自动保存；外观与配色仅保存在本机，不会上传。",
                      11.5, [SXTheme textSub], cw) gap:8];
    [c4 add:PathLabel(W2NSs(wubiUserDir()), cw, 10.5) gap:4];
    [c4 finish];
    [_outer add:c4 gap:16];

    [_outer relayout];
    NSRect f = self.frame;
    f.size.height = NSMaxY(_outer.frame) + 20;
    self.frame = f;
}

- (void)openKeyboardSettings:(id)sender {
    [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:
        @"x-apple.systempreferences:com.apple.Keyboard-Settings.extension"]];
}

- (void)openDictFolder:(id)sender {
    NSString *p = SXDictPathForSettings();
    [[NSWorkspace sharedWorkspace] selectFile:p inFileViewerRootedAtPath:[p stringByDeletingLastPathComponent]];
}

- (void)revealInstall:(id)sender {
    NSString *p = SXInputMethodPath();
    if (p == nil) {
        NSAlert *a = [[NSAlert alloc] init];
        a.messageText = @"输入法尚未安装";
        a.informativeText = @"请先运行 pkg/dmg 安装包完成安装。";
        [a runModal];
        return;
    }
    [[NSWorkspace sharedWorkspace] selectFile:p inFileViewerRootedAtPath:[p stringByDeletingLastPathComponent]];
}

// 卸载：与 Windows 版同名按钮对齐。只删程序本体，用户词库与外观设置保留；
// 输入源登记在本体消失后由系统清掉，这里不去动别人的条目。
- (void)uninstallIM:(id)sender {
    NSAlert *a = [[NSAlert alloc] init];
    a.messageText = @"卸载「王的五笔」？";
    a.informativeText = @"会删除输入法本体和这个设置程序。\n用户词库、自造词与外观设置保留在 ~/Library/Application Support/WubiIME，不会删除。";
    [a addButtonWithTitle:@"卸载"];
    [a addButtonWithTitle:@"取消"];
    if ([a runModal] != NSAlertFirstButtonReturn) return;

    NSMutableString *sh = [NSMutableString stringWithString:@"#!/bin/sh\n"];
    [sh appendString:@"rm -rf '/Library/Input Methods/WangWubi86.app'\n"];
    [sh appendString:@"rm -rf '/Applications/王的五笔设置.app'\n"];
    [sh appendString:@"/usr/bin/killall imklaunchagent 2>/dev/null\n"];
    [sh appendString:@"/usr/bin/killall TextInputMenuAgent 2>/dev/null\n"];
    [sh appendString:@"exit 0\n"];
    NSString *tmp = @"/tmp/wubi-uninstall.sh";
    [sh writeToFile:tmp atomically:YES encoding:NSUTF8StringEncoding error:nil];
    [[NSFileManager defaultManager] setAttributes:@{ NSFilePosixPermissions: @0755 }
                                     ofItemAtPath:tmp error:nil];

    NSAppleScript *as = [[NSAppleScript alloc] initWithSource:
        [NSString stringWithFormat:@"do shell script \"/bin/sh %@\" with administrator privileges", tmp]];
    NSDictionary *err = nil;
    [as executeAndReturnError:&err];
    if (err) {
        NSAlert *e = [[NSAlert alloc] init];
        e.messageText = @"卸载没有完成";
        e.informativeText = err[NSAppleScriptErrorMessage] ?: @"可能取消了管理员授权。";
        [e runModal];
        return;
    }
    [self rebuild];

    NSAlert *ok = [[NSAlert alloc] init];
    ok.messageText = @"已卸载";
    ok.informativeText = @"输入法本体与设置程序已删除，这个窗口可以关掉了。";
    [ok runModal];
}

@end

#pragma mark - 外观设置

@implementation SXLookPage {
    SXStack *_outer;
    SXStack *_card;
    NSTextField *_hint;
    BOOL _ready;
    double _pendingScale;   // 0 = 还没手动改
    int _pendingTheme;      // -1 = 还没手动改
}

static const int kScales[3] = {100, 115, 130};

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithWidth:width])) {
        const CGFloat inner = width - 48;
        _outer = [[SXStack alloc] initWithWidth:inner];
        _outer.pad = 0;
        _outer.card = NO;
        _outer.frame = NSMakeRect(24, 20, inner, 10);
        _pendingTheme = -1;
        [self addSubview:_outer];
        [self rebuild];
    }
    return self;
}

- (void)refresh { [self rebuild]; }

- (void)rebuild {
    [_outer reset];
    const CGFloat inner = _outer.frame.size.width;
    const CGFloat cw = inner - 36;
    UiSettings st = loadUiSettings(userSettingsPath());
    const int scale = (int)(st.fontScale * 100.0 + 0.5);

    _card = [[SXStack alloc] initWithWidth:inner];
    _card.pad = 18;
    _card.card = YES;
    [_card add:Label(@"候选字号", 13, YES, [SXTheme text]) gap:0];
    [_card add:WrapLabel(@"候选窗文字大小，按 100% / 115% / 130% 三档。", 11.5, [SXTheme textMuted], cw) gap:7];

    NSMutableArray *row = [NSMutableArray array];
    NSArray *titles = @[@"100%", @"115%", @"130%"];
    for (int i = 0; i < 3; i++) {
        SXButton *b = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 80, 30)];
        b.primary = (scale == kScales[i]);
        b.compact = YES;
        b.title = titles[i];
        b.tag = i;
        b.target = self;
        b.action = @selector(pickScale:);
        [row addObject:b];
    }
    [_card addRow:row gap:12 spacing:8];

    [_card add:Label(@"配色", 13, YES, [SXTheme text]) gap:20];
    [_card add:WrapLabel(@"只影响候选窗（设置程序自己跟随系统外观）。", 11.5, [SXTheme textMuted], cw) gap:7];
    NSMutableArray *row2 = [NSMutableArray array];
    NSArray *t2 = @[@"跟随系统", @"浅色", @"深色"];
    for (int i = 0; i < 3; i++) {
        SXButton *b = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 92, 30)];
        b.primary = (st.theme == i);
        b.compact = YES;
        b.title = t2[(NSUInteger)i];
        b.tag = i;
        b.target = self;
        b.action = @selector(pickTheme:);
        [row2 addObject:b];
    }
    [_card addRow:row2 gap:12 spacing:8];

    _hint = WrapLabel(@"修改会立即写入本机配置，下一次按键自动生效，不需要重启输入法。",
                      11.5, [SXTheme textMuted], cw);
    [_card add:_hint gap:18];
    [_card finish];
    [_outer add:_card gap:0];
    [_outer relayout];

    NSRect f = self.frame;
    f.size.height = NSMaxY(_outer.frame) + 20;
    self.frame = f;
    _ready = YES;
}

- (void)saveWithMessage:(NSString *)msg color:(NSColor *)c {
    _hint.stringValue = msg;
    _hint.textColor = c;
    [_hint sizeToFit];
    // 文案换了可能换成两行：按新高度重排，避免压住下面的内容
    [_card relayout];
    [_outer relayout];
    NSRect f = self.frame;
    f.size.height = NSMaxY(_outer.frame) + 20;
    self.frame = f;
}

- (BOOL)save {
    UiSettings st = loadUiSettings(userSettingsPath());
    st.fontScale = _pendingScale > 0 ? _pendingScale : st.fontScale;
    if (_pendingTheme >= 0) st.theme = _pendingTheme;
    BOOL ok = saveUiSettings(userSettingsPath(), st);
    if (ok) {
        [self saveWithMessage:[NSString stringWithFormat:@"已保存：候选 %d%% · %@，下一次按键生效",
                               (int)(st.fontScale * 100 + 0.5),
                               @[@"跟随系统", @"浅色", @"深色"][(NSUInteger)MAX(0, MIN(2, st.theme))]]
                        color:[SXTheme success]];
    } else {
        [self saveWithMessage:@"写入失败：请检查用户配置目录权限。" color:[SXTheme danger]];
    }
    return ok;
}

- (void)pickScale:(SXButton *)sender {
    _pendingScale = kScales[sender.tag] / 100.0;
    [self rebuildButtonsOnly];
    [self save];
}

- (void)pickTheme:(SXButton *)sender {
    _pendingTheme = (int)sender.tag;
    [self rebuildButtonsOnly];
    [self save];
}

// 只更新按钮的选中态，不重建整页（避免闪烁与跳动）
- (void)rebuildButtonsOnly {
    for (NSView *row in _card.subviews) {
        for (NSView *v in row.subviews) {
            if (![v isKindOfClass:[SXButton class]]) continue;
            SXButton *b = (SXButton *)v;
            if (b.action == @selector(pickScale:)) {
                b.primary = (_pendingScale > 0 && (int)(_pendingScale * 100 + 0.5) == kScales[b.tag]);
            } else if (b.action == @selector(pickTheme:)) {
                b.primary = (_pendingTheme == (int)b.tag);
            }
            [b setNeedsDisplay:YES];
        }
    }
}

@end

#pragma mark - 在线词库抓取（串行试镜像，全部在后台线程）

#import "sxdic.h"
#include "SettingsUpdate.h"

void SXFetchAny(NSArray<NSString *> *urls, NSUInteger i,
                       void (^done)(NSData *data, NSString *usedURL, NSString *err)) {
    if (i >= urls.count) {
        if (done) done(nil, nil, @"所有词库源都连不上（检查网络或代理）");
        return;
    }
    NSURL *u = [NSURL URLWithString:urls[i]];
    if (u == nil) { SXFetchAny(urls, i + 1, done); return; }
    NSURLSessionConfiguration *c = [NSURLSessionConfiguration ephemeralSessionConfiguration];
    c.timeoutIntervalForRequest = 20;
    c.timeoutIntervalForResource = 120;
    NSURLSession *s = [NSURLSession sessionWithConfiguration:c];
    NSURLSessionDataTask *t = [s dataTaskWithURL:u completionHandler:^(NSData *d, NSURLResponse *r, NSError *e) {
        NSString *err = nil;
        if (e) err = e.localizedDescription;
        else if (d.length < 1024) err = @"响应内容为空";
        if (err == nil) {
            if (done) done(d, urls[i], nil);
            [s finishTasksAndInvalidate];
            return;
        }
        [s finishTasksAndInvalidate];
        SXFetchAny(urls, i + 1, done);
    }];
    [t resume];
}

static NSString *sxDictWritablePath_NS(void) {
    return W2NSs(sxDictWritablePath());
}

NSArray<NSString *> *SXMirrorStrings(void) {
    NSMutableArray *a = [NSMutableArray array];
    for (const auto &u : sxDictMirrors()) a[ a.count ] = W2NSs(u);
    return a;
}

#pragma mark - 词库更新

@implementation SXDictPage {
    SXStack *_outer;
    SXStack *_card;
    NSTextField *_info;
    NSTextField *_pathLine;
    NSTextField *_status;
    SXButton *_onlineBtn;
    NSString *_statusText;
    NSColor *_statusColor;
    BOOL _busy;
}

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithWidth:width])) {
        const CGFloat inner = width - 48;
        _outer = [[SXStack alloc] initWithWidth:inner];
        _outer.pad = 0;
        _outer.card = NO;
        _outer.frame = NSMakeRect(24, 20, inner, 10);
        [self addSubview:_outer];
        [self rebuild];
    }
    return self;
}

- (void)refresh { if (!_busy) [self rebuild]; }

- (void)rebuild {
    [_outer reset];
    const CGFloat inner = _outer.frame.size.width;
    const CGFloat cw = inner - 36;

    _card = [[SXStack alloc] initWithWidth:inner];
    _card.pad = 18;
    _card.card = YES;
    [_card add:TitleLabel(@"词库", 15) gap:0];

    NSString *p = SXDictPathForSettings();
    long long bytes = 0;
    NSInteger n = SXDictEntryCount(p, &bytes);
    if (n > 0) {
        [_card add:Label([NSString stringWithFormat:@"当前 %ld 条 · %@", (long)n, SizeText(bytes)],
                         12, NO, [SXTheme textSub]) gap:10];
        _pathLine = PathLabel(p, cw, 10.5);
        [_card add:_pathLine gap:4];
    } else {
        [_card add:WrapLabel(@"还没有可读的词库文件。", 12, [SXTheme warn], cw) gap:10];
    }

    _onlineBtn = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 132, 32)];
    _onlineBtn.title = @"检查并更新词库";
    _onlineBtn.enabled = !_busy;
    _onlineBtn.target = self;
    _onlineBtn.action = @selector(updateOnline:);
    SXButton *imp = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 118, 32)];
    imp.primary = NO;
    imp.title = @"导入本地词库…";
    imp.target = self;
    imp.action = @selector(importLocal:);
    SXButton *open = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 112, 32)];
    open.primary = NO;
    open.title = @"打开词库文件夹";
    open.target = self;
    open.action = @selector(openFolder:);
    [_card addRow:@[_onlineBtn, imp, open] gap:16 spacing:8];

    if (_statusText.length) {
        _status = WrapLabel(_statusText, 12, _statusColor ?: [SXTheme textSub], cw);
        [_card add:_status gap:14];
    } else {
        _status = nil;
    }
    [_card finish];
    [_outer add:_card gap:0];

    SXStack *note = [[SXStack alloc] initWithWidth:inner];
    note.pad = 18;
    note.card = YES;
    [note add:Label(@"更新规则", 12.5, YES, [SXTheme text]) gap:0];
    [note add:WrapLabel(@"在线更新按「只增不删、权重取大」合并：本机调过的词频、自造词、扩展词都保留，只补新词条。\n词库写在你的用户目录（下面这个路径），引擎启动时会优先读它——所以更新词库不需要管理员权限，也不会改动系统目录里的原始词库。",
                        11.5, [SXTheme textMuted], cw) gap:8];
    [note add:PathLabel(W2NSs(sxDictWritablePath()), cw, 10.5) gap:6];
    [note add:WrapLabel([NSString stringWithFormat:@"来源：%@", W2NSs(sxDictSourceName())],
                        11, [SXTheme textMuted], cw) gap:8];
    [note finish];
    [_outer add:note gap:16];

    [_outer relayout];
    NSRect f = self.frame;
    f.size.height = NSMaxY(_outer.frame) + 20;
    self.frame = f;
}

- (void)setStatus:(NSString *)text color:(NSColor *)c {
    BOOL had = _statusText.length > 0;
    _statusText = [text copy];
    _statusColor = c;
    if (had && _statusText.length && _status) {
        // 已经有状态行：只换文字，避免整页重排闪烁
        _status.stringValue = text ?: @"";
        _status.textColor = c;
        NSTextFieldCell *cell = (NSTextFieldCell *)_status.cell;
        NSSize need = [cell cellSizeForBounds:NSMakeRect(0, 0, _status.frame.size.width, CGFLOAT_MAX)];
        NSRect r = _status.frame;
        r.size.height = ceil(need.height) + 6;
        _status.frame = r;
        [_card relayout];
        [_outer relayout];
        NSRect f = self.frame;
        f.size.height = NSMaxY(_outer.frame) + 20;
        self.frame = f;
    } else {
        [self rebuild];
    }
}

- (void)updateOnline:(id)sender {
    if (_busy) return;
    _busy = YES;
    _onlineBtn.enabled = NO;
    [self setStatus:@"正在连接词库源…" color:[SXTheme textSub]];

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        // 网络 + 解析 + 写盘全在后台线程，主线程只更新文案
        __block NSData *payload = nil;
        __block NSString *ferr = nil;
        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        SXFetchAny(SXMirrorStrings(), 0, ^(NSData *d, NSString *u, NSString *e) {
            payload = d; ferr = e;
            dispatch_semaphore_signal(sem);
        });
        dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);

        NSString *msg = nil;
        NSColor *col = [SXTheme textSub];
        if (payload == nil) {
            msg = [NSString stringWithFormat:@"在线更新失败：%@", ferr ?: @"未知错误"];
            col = [SXTheme danger];
        } else {
            std::string raw((const char *)payload.bytes, (size_t)payload.length);
            SXDictStats st;
            bool changed = false;
            std::wstring err;
            if (!sxDictMergeAndSave(raw, st, changed, err)) {
                msg = [NSString stringWithFormat:@"词库校验未通过：%@，已保留当前词库", W2NSs(err)];
                col = [SXTheme danger];
            } else if (!changed) {
                msg = [NSString stringWithFormat:@"当前已是最新词库（共 %d 条），无需更新", st.total];
                col = [SXTheme success];
            } else {
                NSMutableString *m = [NSMutableString stringWithString:@"词库已更新："];
                if (st.added > 0) [m appendFormat:@"新增 %d 条", st.added];
                if (st.upgraded > 0) [m appendFormat:@"%@优化 %d 条",
                                      st.added > 0 ? @"、" : @"", st.upgraded];
                [m appendFormat:@"，共 %d 条；下一次按键自动生效", st.total];
                msg = m;
                col = [SXTheme success];
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            self->_busy = NO;
            self->_statusText = [msg copy];
            self->_statusColor = col;
            [self rebuild];
        });
    });
}

- (void)importLocal:(id)sender {
    NSOpenPanel *p = [NSOpenPanel openPanel];
    p.canChooseFiles = YES;
    p.canChooseDirectories = NO;
    p.allowsMultipleSelection = NO;
    p.message = @"选择词库文件（本程序格式、Rime 码表或两列文本都可以）";
    if ([p runModal] != NSModalResponseOK) return;
    NSString *path = p.URL.path;
    [self setStatus:@"正在校验并导入…" color:[SXTheme textSub]];

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        std::wstring src = utf8ToWide(path.UTF8String ?: "");
        SXDictStats st;
        std::wstring err;
        bool ok = sxDictReplaceFromFile(src, st, err);
        NSString *msg = ok ? [NSString stringWithFormat:@"已导入：共 %d 条，下一次按键自动生效", st.total]
                           : [NSString stringWithFormat:@"导入失败：%@", W2NSs(err)];
        dispatch_async(dispatch_get_main_queue(), ^{
            self->_statusText = [msg copy];
            self->_statusColor = ok ? [SXTheme success] : [SXTheme danger];
            [self rebuild];
        });
    });
}

- (void)openFolder:(id)sender {
    NSString *dir = [W2NSs(sxDictWritablePath()) stringByDeletingLastPathComponent];
    [[NSFileManager defaultManager] createDirectoryAtPath:dir
                              withIntermediateDirectories:YES attributes:nil error:nil];
    [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:dir]];
}

@end

#pragma mark - 软件更新

@implementation SXUpdatePage {
    SXStack *_outer;
    SXStack *_card;
    NSTextField *_status;
    SXButton *_checkBtn;
    NSString *_statusText;
    NSColor *_statusColor;
    BOOL _found;
    BOOL _busy;
}

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithWidth:width])) {
        const CGFloat inner = width - 48;
        _outer = [[SXStack alloc] initWithWidth:inner];
        _outer.pad = 0;
        _outer.card = NO;
        _outer.frame = NSMakeRect(24, 20, inner, 10);
        [self addSubview:_outer];
        [self rebuild];
    }
    return self;
}

- (void)refresh {
    // 更新结果留在本页状态里，切走再回来不丢
    SXUpdater *u = [SXUpdater shared];
    if (!_busy && _found == NO && u.latestVersion.length &&
        SXVersionOlder(SXVersionShort(), u.latestVersion)) {
        _found = YES;
        _statusText = [NSString stringWithFormat:@"发现新版本 v%@", u.latestVersion];
        _statusColor = [SXTheme textSub];
    }
    [self rebuild];
}

- (void)rebuild {
    [_outer reset];
    const CGFloat inner = _outer.frame.size.width;
    const CGFloat cw = inner - 36;
    NSString *im = SXInstalledIMVersion();

    _card = [[SXStack alloc] initWithWidth:inner];
    _card.pad = 18;
    _card.card = YES;
    [_card add:TitleLabel(@"软件更新", 15) gap:0];
    [_card add:Label([NSString stringWithFormat:@"本程序 v%@　·　输入法本体 %@",
                      SXVersionShort(), im ? [@"v" stringByAppendingString:im] : @"未安装"],
                     12, NO, [SXTheme textSub]) gap:8];

    _checkBtn = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 104, 32)];
    _checkBtn.title = @"检查更新";
    _checkBtn.enabled = !_busy;
    _checkBtn.target = self;
    _checkBtn.action = @selector(check:);
    [_card addRow:@[_checkBtn] gap:14 spacing:8];

    if (_statusText.length) {
        _status = WrapLabel(_statusText, 12, _statusColor ?: [SXTheme textSub], cw);
        [_card add:_status gap:12];
    } else {
        _status = nil;
    }
    [_card finish];
    [_outer add:_card gap:0];

    if (_found) {
        SXUpdater *u = [SXUpdater shared];
        SXStack *found = [[SXStack alloc] initWithWidth:inner];
        found.pad = 18;
        found.card = YES;
        [found add:Label(@"有新版本可以安装", 12.5, YES, [SXTheme text]) gap:0];
        [found add:WrapLabel([NSString stringWithFormat:
            @"点下面的按钮会把这个版本（v%@）的 macOS 安装包下到「下载」文件夹，然后自动打开系统安装器。\n下载在后台进行，窗口可以照常用；安装器起来之前本窗口会自动关闭，因为安装会替换正在运行的设置程序。",
            u.latestVersion ?: @""], 11.5, [SXTheme textMuted], cw) gap:8];
        SXButton *go = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 160, 32)];
        go.title = [NSString stringWithFormat:@"下载并安装 v%@", u.latestVersion ?: @""];
        go.enabled = !_busy;
        go.target = self;
        go.action = @selector(install:);
        [found addRow:@[go] gap:14 spacing:8];
        [found finish];
        [_outer add:found gap:16];
    }

    SXStack *how = [[SXStack alloc] initWithWidth:inner];
    how.pad = 18;
    how.card = YES;
    [how add:Label(@"如何升级", 12.5, YES, [SXTheme text]) gap:0];
    [how add:WrapLabel(@"1. 点「检查更新」，有新版本时会出现安装按钮，点它即可；装的时候需要输入一次管理员密码。\n2. 安装过程会替换「应用程序」里的设置程序和系统目录里的输入法本体，所以本窗口会自动关闭，这是正常的。\n3. 装完重新打开「王的五笔设置」就是新版本；输入法不需要重新添加，词库和设置都保留。",
                        11.5, [SXTheme textMuted], cw) gap:8];
    [how finish];
    [_outer add:how gap:16];

    [_outer relayout];
    NSRect f = self.frame;
    f.size.height = NSMaxY(_outer.frame) + 20;
    self.frame = f;
}

- (void)setStatus:(NSString *)text color:(NSColor *)c {
    _statusText = [text copy];
    _statusColor = c;
    [self rebuild];
}

- (void)check:(id)sender {
    _busy = YES;
    [self setStatus:@"正在检查更新…" color:[SXTheme textSub]];
    [[SXUpdater shared] check:^(NSError *e) {
        self->_busy = NO;
        if (e) {
            self->_found = NO;
            [self setStatus:[NSString stringWithFormat:@"检查失败：%@（可以稍后再试）", e.localizedDescription]
                      color:[SXTheme danger]];
            return;
        }
        SXUpdater *u = [SXUpdater shared];
        if (SXVersionOlder(SXVersionShort(), u.latestVersion)) {
            self->_found = YES;
            [self setStatus:[NSString stringWithFormat:@"发现新版本 v%@", u.latestVersion]
                      color:[SXTheme textSub]];
        } else {
            self->_found = NO;
            [self setStatus:[NSString stringWithFormat:@"当前已是最新版本（v%@）", SXVersionShort()]
                      color:[SXTheme success]];
        }
    }];
}

- (void)install:(id)sender {
    if ([SXUpdater shared].downloading) return;
    _busy = YES;
    [[SXUpdater shared] downloadAndInstall:^(double p, NSString *s) {
        [self setStatus:s color:[SXTheme textSub]];
    } completion:^(NSError *e) {
        self->_busy = NO;
        if (e) {
            [self setStatus:[NSString stringWithFormat:@"安装包下载失败：%@", e.localizedDescription]
                      color:[SXTheme danger]];
        }
    }];
}

@end
