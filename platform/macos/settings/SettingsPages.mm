// 王的五笔设置（macOS）—— 概览 / 外观 / 词库 三页
#import "SettingsPages.h"
#import "SettingsWindow.h"
#import "SXTheme.h"
#include <string>
#include <vector>
#include <cstdio>
#include <cwchar>
#include <unistd.h>
#import <dispatch/dispatch.h>
#include "settings.h"
#include "brand.h"
#include "pinyin.h"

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
    NSColor *fillC = self.soft ? [SXTheme cardSoft] : [SXTheme card];
    [fillC setFill];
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

static NSString *SXPinyinPathForSettings(void) {
    NSString *user = [W2NSs(wubiUserDir()) stringByAppendingPathComponent:@"data/pinyin86.txt"];
    if ([[NSFileManager defaultManager] fileExistsAtPath:user]) return user;
    NSString *im = SXInputMethodPath();
    if (im) return [im stringByAppendingPathComponent:@"Contents/Resources/data/pinyin86.txt"];
    return user;
}

// 返回输入模式旁的词库状态：只有拼音词库存在且头里的五笔源哈希与当前五笔词库一致才算就绪。
static BOOL SXPinyinPairReady(void) {
    NSString *py = SXPinyinPathForSettings();
    NSString *wb = SXDictPathForSettings();
    NSFileHandle *fh = [NSFileHandle fileHandleForReadingAtPath:py];
    if (fh == nil) return NO;
    NSData *head = [fh readDataOfLength:512];
    [fh closeFile];
    if (head.length == 0) return NO;
    NSString *hs = [[NSString alloc] initWithData:head encoding:NSISOLatin1StringEncoding];
    NSRange r = [hs rangeOfString:@"source_fnv1a64="];
    if (r.location == NSNotFound || r.location + 15 + 16 > hs.length) return NO;
    NSString *expect = [hs substringWithRange:NSMakeRange(r.location + 15, 16)];
    if (expect.length != 16) return NO;
    bool ok = false;
    uint64_t h = fnv1a64File(utf8ToWide(wb.UTF8String ?: ""), &ok);
    if (!ok) return NO;
    char buf[24] = {};
    std::snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)h);
    return [expect isEqualToString:[NSString stringWithUTF8String:buf]];
}

static NSString *SXPinyinModeStatus(void) {
    return SXPinyinPairReady()
        ? @"拼音词库已就绪（与当前五笔词库同源）"
        : @"未找到同源拼音词库：混合/纯拼音会自动回退纯五笔，可在「词库更新」重新获取。";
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

// 页面标题：与 Windows 版 drawHeader 同版式（19pt 粗体标题 + 11.2pt 灰副标题）
// 标题栏只在页面创建时搭一次，不随 rebuild 重建；打上标记，切换外观时按新配色重设文字色。
static const NSInteger kTagPageTitle = 1001;
static const NSInteger kTagPageSubtitle = 1002;

static NSView *PageHeader(NSString *title, NSString *sub, CGFloat width) {
    NSView *v = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, width, 54)];
    NSTextField *t = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 26, width, 26)];
    t.tag = kTagPageTitle;
    t.stringValue = title ?: @"";
    t.font = [SXTheme font:19 bold:YES];
    t.textColor = [SXTheme text];
    t.bezeled = NO; t.drawsBackground = NO; t.editable = NO; t.selectable = NO;
    [v addSubview:t];
    NSTextField *s = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 2, width, 18)];
    s.tag = kTagPageSubtitle;
    s.stringValue = sub ?: @"";
    s.font = [SXTheme font:11.2 bold:NO];
    s.textColor = [SXTheme textMuted];
    s.bezeled = NO; s.drawsBackground = NO; s.editable = NO; s.selectable = NO;
    [v addSubview:s];
    return v;
}

static void SXRecolorTree(NSView *v) {
    if ([v isKindOfClass:[NSTextField class]]) {
        if (v.tag == kTagPageTitle) ((NSTextField *)v).textColor = [SXTheme text];
        else if (v.tag == kTagPageSubtitle) ((NSTextField *)v).textColor = [SXTheme textMuted];
    }
    [v setNeedsDisplay:YES];
    for (NSView *c in v.subviews) SXRecolorTree(c);
}

void SXRecolorPage(SXPage *p) {
    SXRecolorTree(p);
}

// 数字圆点行：与 Windows 版三步/如何升级同款（浅蓝圆 + 序号 + 正文）
static NSView *StepRow(NSString *text, int index, CGFloat width) {
    NSTextField *body = WrapLabel(text, 11.5, [SXTheme textSub], width - 32);
    const CGFloat h = MAX(24, body.frame.size.height);
    NSView *row = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, width, h)];
    NSTextField *badge = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 22, 22)];
    badge.stringValue = [NSString stringWithFormat:@"%d", index + 1];
    badge.font = [SXTheme font:11 bold:YES];
    badge.textColor = [SXTheme accent];
    badge.alignment = NSTextAlignmentCenter;
    badge.bezeled = NO; badge.drawsBackground = NO; badge.editable = NO; badge.selectable = NO;
    badge.wantsLayer = YES;
    badge.layer.cornerRadius = 11;
    badge.layer.backgroundColor = [SXTheme accentSoft].CGColor;
    [row addSubview:badge];
    NSRect bf = body.frame;
    bf.origin = NSMakePoint(30, 0);
    body.frame = bf;
    [row addSubview:body];
    return row;
}

// 数字加千分位（与 Windows 版 formatInt 同款：207,537）
static NSString *SXGroupInt(long long v) {
    NSNumberFormatter *f = [[NSNumberFormatter alloc] init];
    f.numberStyle = NSNumberFormatterDecimalStyle;
    f.usesGroupingSeparator = YES;
    f.groupingSeparator = @",";
    f.groupingSize = 3;
    return [f stringFromNumber:@(v)] ?: [NSString stringWithFormat:@"%lld", v];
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
        NSView *h = PageHeader(@"概览", @"王的五笔 · 五笔86 · 原生 macOS 输入法", inner);
        h.frame = NSMakeRect(24, 16, inner, 54);
        [self addSubview:h];
        _outer = [[SXStack alloc] initWithWidth:inner];
        _outer.pad = 0;
        _outer.card = NO;
        _outer.frame = NSMakeRect(24, 78, inner, 10);
        [self addSubview:_outer];
        [self rebuild];
    }
    return self;
}

- (void)refresh { [self rebuild]; }

- (void)openAccessibilitySettings:(id)sender {
    (void)sender;
    NSURL *u = [NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility"];
    if (u) [[NSWorkspace sharedWorkspace] openURL:u];
}

- (void)rebuild {
    [_outer reset];
    const CGFloat inner = _outer.frame.size.width;
    const CGFloat cw = inner - 36;

    NSString *ver = SXInstalledIMVersion();
    NSString *imPath = SXInputMethodPath();
    const BOOL reg = SXIMRegisteredInInputSources();
    const BOOL installed = (ver != nil);

    // 一、状态卡：与 Windows 版同版式（状态点 + 已安装 + 版本行 + 安装位置，右上状态胶囊）
    SXStack *c1 = [[SXStack alloc] initWithWidth:inner];
    c1.pad = 18;
    c1.soft = YES;
    c1.card = YES;
    {
        NSView *head = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 26)];
        NSView *dot = [[NSView alloc] initWithFrame:NSMakeRect(0, 8, 10, 10)];
        dot.wantsLayer = YES;
        dot.layer.cornerRadius = 5;
        dot.layer.backgroundColor = (installed ? [SXTheme success] : [SXTheme warn]).CGColor;
        [head addSubview:dot];
        NSTextField *t = Label(installed ? @"已安装" : @"未安装", 15, YES, [SXTheme text]);
        t.frame = NSMakeRect(18, 0, 200, 26);
        [head addSubview:t];
        NSString *badgeText = !installed ? @"待安装" : (reg ? @"已在输入法列表" : @"未在输入法列表");
        NSColor *badgeColor = (installed && reg) ? [SXTheme success]
                              : (installed ? [SXTheme warn] : [SXTheme textMuted]);
        NSTextField *badge = BadgeLabel(badgeText, badgeColor);
        NSRect bf = badge.frame;
        bf.origin = NSMakePoint(MAX(0, cw - bf.size.width), 2);
        badge.frame = bf;
        [head addSubview:badge];
        [c1 add:head gap:0];
    }
    NSString *verLine;
    if (installed) {
        if (ver && ![ver isEqualToString:SXVersionShort()])
            verLine = [NSString stringWithFormat:@"已装 v%@ · 本程序 v%@", ver, SXVersionShort()];
        else
            verLine = [NSString stringWithFormat:@"已装 v%@", ver ?: SXVersionShort()];
    } else {
        verLine = [NSString stringWithFormat:@"本程序 v%@", SXVersionShort()];
    }
    [c1 add:Label(verLine, 11.5, NO, [SXTheme textMuted]) gap:4];
    {
        NSView *row = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 18)];
        NSTextField *k = Label(@"安装位置", 10.5, NO, [SXTheme textMuted]);
        k.frame = NSMakeRect(0, 0, 58, 18);
        [row addSubview:k];
        NSTextField *v = PathLabel(installed ? (imPath ?: @"/Library/Input Methods") : @"未安装",
                                   cw - 62, 10.6);
        v.frame = NSMakeRect(62, 0, cw - 62, 18);
        [row addSubview:v];
        [c1 add:row gap:6];
    }
    [c1 finish];
    [_outer add:c1 gap:0];

    // 操作按钮：与 Windows 版同五个，排在状态卡下方一行（次要按钮走描边样式）
    {
        SXButton *bEnable = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 120, 30)];
        bEnable.compact = YES;
        bEnable.primary = (installed && !reg);
        bEnable.title = reg ? @"已在输入法列表" : @"添加到输入法列表";
        bEnable.target = self;
        bEnable.action = @selector(enableInInputList:);
        SXButton *bSys = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 90, 30)];
        bSys.compact = YES;
        bSys.primary = NO;
        bSys.title = @"输入法设置";
        bSys.target = self;
        bSys.action = @selector(openKeyboardSettings:);
        SXButton *bRe = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 80, 30)];
        bRe.compact = YES;
        bRe.primary = NO;
        bRe.title = installed ? @"重新安装" : @"安装输入法";
        bRe.target = self;
        bRe.action = @selector(reinstallIM:);
        SXButton *bData = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 80, 30)];
        bData.compact = YES;
        bData.primary = NO;
        bData.title = @"数据目录";
        bData.target = self;
        bData.action = @selector(openDataDir:);
        SXButton *bUn = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 58, 30)];
        bUn.compact = YES;
        bUn.primary = NO;
        bUn.title = @"卸载";
        bUn.target = self;
        bUn.action = @selector(uninstallIM:);
        [_outer addRow:@[bEnable, bSys, bRe, bData, bUn] gap:14 spacing:8];
    }

    // 辅助功能权限：用于在 Electron/Chromium 应用里读取输入框真实光标位置
    {
        SXStack *ca = [[SXStack alloc] initWithWidth:inner];
        ca.pad = 16;
        ca.soft = YES;
        ca.card = YES;
        [ca add:Label(@"辅助功能权限", 11.5, YES, [SXTheme text]) gap:0];
        [ca add:WrapLabel(@"在豆包、微信等应用里，开启辅助功能权限后可直接读取输入框的真实光标位置，候选窗会更贴合光标。到 系统设置 → 隐私与安全性 → 辅助功能，打开「王的五笔」。",
                          11, [SXTheme textMuted], cw) gap:5];
        SXButton *bA11y = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 140, 30)];
        bA11y.compact = YES;
        bA11y.primary = NO;
        bA11y.title = @"打开辅助功能设置";
        bA11y.target = self;
        bA11y.action = @selector(openAccessibilitySettings:);
        [ca addRow:@[bA11y] gap:10 spacing:0];
        [ca finish];
        [_outer add:ca gap:12];
    }

    // 二、三步开始使用（数字圆点，与 Windows 版同款）
    SXStack *c2 = [[SXStack alloc] initWithWidth:inner];
    c2.pad = 18;
    c2.card = YES;
    [c2 add:Label(@"三步开始使用", 13.5, YES, [SXTheme text]) gap:0];
    NSString *s1 = reg
        ? @"点菜单栏输入法图标（或按 Control + 空格），选择「王的五笔」即可打字"
        : @"点上方「添加到输入法列表」，再按 Control + 空格选择「王的五笔」";
    NSArray *steps = @[s1,
                       @"在任意输入框输入 khlg，候选窗出现「1 中国」；空格 / 数字选词上屏",
                       @"常用词会自动前移；候选字号与配色可在「外观设置」里即时调整"];
    for (int i = 0; i < 3; i++) {
        [c2 add:StepRow(steps[(NSUInteger)i], i, cw) gap:(i == 0 ? 12 : 8)];
    }
    [c2 finish];
    [_outer add:c2 gap:16];

    // 三、底部两张信息卡并排（当前词库 / 本地数据，与 Windows 版同排布）
    {
        const CGFloat halfW = (inner - 16) / 2.0;
        SXStack *k1 = [[SXStack alloc] initWithWidth:halfW];
        k1.pad = 16;
        k1.soft = YES;
        k1.card = YES;
        [k1 add:Label(@"当前词库", 11.5, YES, [SXTheme text]) gap:0];
        NSString *dp = SXDictPathForSettings();
        long long bytes = 0;
        NSInteger n = SXDictEntryCount(dp, &bytes);
        if (n > 0) {
            [k1 add:Label([NSString stringWithFormat:@"%@ 条 · %@", SXGroupInt(n), SizeText(bytes)],
                          15, YES, [SXTheme accent]) gap:6];
            NSDictionary *at = [[NSFileManager defaultManager] attributesOfItemAtPath:dp error:nil];
            NSDate *md = at[NSFileModificationDate];
            if (md) {
                NSDateFormatter *df = [[NSDateFormatter alloc] init];
                df.dateFormat = @"yyyy-MM-dd HH:mm";
                [k1 add:Label([NSString stringWithFormat:@"更新于 %@", [df stringFromDate:md]],
                              10.2, NO, [SXTheme textMuted]) gap:4];
            }
        } else {
            [k1 add:WrapLabel(@"尚未安装或词库缺失", 12, [SXTheme warn], halfW - 32) gap:6];
        }
        [k1 finish];

        SXStack *k2 = [[SXStack alloc] initWithWidth:halfW];
        k2.pad = 16;
        k2.soft = YES;
        k2.card = YES;
        [k2 add:Label(@"本地数据", 11.5, YES, [SXTheme text]) gap:0];
        [k2 add:WrapLabel(@"点选调权、自造新词自动保存", 11, [SXTheme textMuted], halfW - 32) gap:5];
        [k2 add:WrapLabel(@"外观与配色仅保存在本机", 11, [SXTheme textMuted], halfW - 32) gap:3];
        [k2 add:PathLabel(W2NSs(wubiUserDir()), halfW - 32, 9.8) gap:5];
        [k2 finish];

        const CGFloat hh = MAX(k1.frame.size.height, k2.frame.size.height);
        NSRect f1 = k1.frame; f1.size.height = hh; k1.frame = f1;
        NSRect f2 = k2.frame; f2.size.height = hh; k2.frame = f2;
        [_outer addRow:@[k1, k2] gap:16 spacing:16];
    }

    [_outer relayout];
    NSRect f = self.frame;
    f.size.height = NSMaxY(_outer.frame) + 20;
    self.frame = f;
}

// 添加到输入法列表：跑包内的登记工具（只写自家条目），跑完刷新
- (void)enableInInputList:(id)sender {
    if (SXIMRegisteredInInputSources()) {
        [self openKeyboardSettings:sender];
        return;
    }
    NSString *tool = [[NSBundle mainBundle] pathForResource:@"wubi-register" ofType:nil];
    if (tool == nil) {
        tool = [SXInputMethodPath() stringByAppendingPathComponent:@"Contents/MacOS/wubi-register"];
    }
    if (tool && [[NSFileManager defaultManager] isExecutableFileAtPath:tool]) {
        NSTask *t = [[NSTask alloc] init];
        t.launchPath = tool;
        @try { [t launch]; [t waitUntilExit]; } @catch (NSException *e) {}
    }
    [self rebuild];
}

// 重新安装：把桌面上的安装包交给系统安装器
- (void)reinstallIM:(id)sender {
    NSString *desk = [NSHomeDirectory() stringByAppendingPathComponent:@"Desktop"];
    NSArray *names = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:desk error:nil];
    NSString *pkg = nil;
    for (NSString *n in [names sortedArrayUsingSelector:@selector(compare:)]) {
        if ([n hasPrefix:@"WangWubi86-"] && [n hasSuffix:@".pkg"]) pkg = n;   // 取最后一个（版本最高）
    }
    if (pkg) {
        [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:
            [desk stringByAppendingPathComponent:pkg]]];
        return;
    }
    NSAlert *a = [[NSAlert alloc] init];
    a.messageText = @"没有找到安装包";
    a.informativeText = @"请把 WangWubi86-版本号.pkg 放到桌面，再点这个按钮；或直接双击 pkg 安装。";
    [a runModal];
}

- (void)openDataDir:(id)sender {
    [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:W2NSs(wubiUserDir())]];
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

// 卸载：彻底清理一切，不做任何保留——删程序本体、输入源登记、用户词库/自造词/外观设置/
// 缓存/偏好，删完把自己这个进程也结束掉（否则「应用程序」/Dock 里还留着设置程序）。
static BOOL SXIsOwnSourceEntry(id item) {
    if (![item isKindOfClass:[NSDictionary class]]) return NO;
    NSDictionary *d = (NSDictionary *)item;
    for (NSString *k in @[@"Bundle ID", @"Input Mode"]) {
        id v = d[k];
        if ([v isKindOfClass:[NSString class]] &&
            [(NSString *)v rangeOfString:@"whatisnull"].location != NSNotFound) return YES;
    }
    return NO;
}

static id SXStripOwnSourceEntries(id obj) {
    if ([obj isKindOfClass:[NSArray class]]) {
        NSMutableArray *out = [NSMutableArray array];
        for (id it in (NSArray *)obj) {
            if (SXIsOwnSourceEntry(it)) continue;
            [out addObject:SXStripOwnSourceEntries(it)];
        }
        return out;
    }
    if ([obj isKindOfClass:[NSDictionary class]]) {
        NSMutableDictionary *out = [NSMutableDictionary dictionary];
        [(NSDictionary *)obj enumerateKeysAndObjectsUsingBlock:^(id k, id v, BOOL *stop) {
            if ([k isKindOfClass:[NSString class]] &&
                [(NSString *)k rangeOfString:@"whatisnull"].location != NSNotFound) return;
            out[k] = SXStripOwnSourceEntries(v);
        }];
        return out;
    }
    return obj;
}

// 必须经 CFPreferences（cfprefsd）改：直接改 plist 文件会被 cfprefsd 内存里的旧值回滚。
static void SXCleanPrefDomain(CFStringRef domain) {
    CFArrayRef keyListRef = CFPreferencesCopyKeyList(domain, kCFPreferencesCurrentUser,
                                                     kCFPreferencesAnyHost);
    if (keyListRef == NULL) return;
    NSArray *keyList = (__bridge_transfer NSArray *)keyListRef;
    for (NSString *key in keyList) {
        CFPropertyListRef v = CFPreferencesCopyAppValue((__bridge CFStringRef)key, domain);
        if (v == NULL) continue;
        id val = (__bridge_transfer id)v;
        if (![val isKindOfClass:[NSArray class]] && ![val isKindOfClass:[NSDictionary class]]) continue;
        id cleaned = SXStripOwnSourceEntries(val);
        if (![cleaned isEqual:val]) {
            CFPreferencesSetAppValue((__bridge CFStringRef)key,
                                     (__bridge CFPropertyListRef)cleaned, domain);
        }
    }
    CFPreferencesAppSynchronize(domain);
}

void SXCleanOwnInputSourceRegistrations(void) {
    SXCleanPrefDomain(CFSTR("com.apple.inputsources"));
    SXCleanPrefDomain(CFSTR("com.apple.HIToolbox"));
    SXCleanPrefDomain(CFSTR("com.apple.corespotlightui"));
}

// 在用户会话里删掉自家偏好域（走 cfprefsd，避免直接删文件后被内存里的旧值写回）
static void SXDeleteOwnPrefDomain(NSString *domain) {
    NSTask *t = [[NSTask alloc] init];
    t.launchPath = @"/usr/bin/defaults";
    t.arguments = @[@"delete", domain];
    t.standardOutput = [NSFileHandle fileHandleWithNullDevice];
    t.standardError = [NSFileHandle fileHandleWithNullDevice];
    @try { [t launch]; [t waitUntilExit]; } @catch (NSException *e) {}
}

static void SXRmOwnUserFile(NSString *path) {
    if (path.length == 0) return;
    [[NSFileManager defaultManager] removeItemAtPath:path error:nil];
}

- (void)uninstallIM:(id)sender {
    NSAlert *a = [[NSAlert alloc] init];
    a.messageText = @"彻底卸载「王的五笔」？";
    a.informativeText = @"会删除输入法本体、设置程序、输入法列表里的登记，以及用户词库、自造词、外观设置和全部缓存数据。\n卸载不做任何保留，删除后无法恢复。";
    [a addButtonWithTitle:@"彻底卸载"];
    [a addButtonWithTitle:@"取消"];
    if ([a runModal] != NSAlertFirstButtonReturn) return;

    // 管理员权限脚本：注销 LaunchServices 登记（必须在删文件之前，删完再注销扫不到）、
    // 删除两个 app、删除用户目录下的全部自家数据（词库/设置/缓存/偏好）、注销 pkg 收据。
    // 输入源偏好属于当前用户，由本进程下面经 CFPreferences 清，不能在这个 root 脚本里写，
    // 否则会落到 root 的域里或被 cfprefsd 回滚。
    NSString *lsreg = @"/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister";
    NSMutableString *sh = [NSMutableString stringWithString:@"#!/bin/sh\n"];

    // 卸载前先对正在使用输入法的客户端做兼容处理（拿到管理员授权后才执行）：
    //   1) 切到系统自带键盘布局（ABC），让微信等客户端收到正常的输入源切换通知、
    //      结束当前输入法会话并提交预编辑文字，而不是被硬杀进程直接打断；
    //   2) 停用自家输入源（TISDisableInputSource），系统会通知菜单栏/切换器自动刷新。
    // 等 1 秒让通知送达各客户端，再温和结束自家进程、删除文件。
    // 绝不碰 imklaunchagent / TextInputMenuAgent 等系统公共输入法代理：重启它们会
    // 把系统里所有输入法的会话一并拆掉（微信等客户端会被带崩），菜单栏也会闪断。
    [sh appendString:@"CU=$(/usr/bin/stat -f '%Su' /dev/console 2>/dev/null)\n"];
    [sh appendString:@"if [ -n \"$CU\" ] && [ \"$CU\" != root ] && [ -x '/Library/Input Methods/WangWubi86.app/Contents/MacOS/wubi-register' ]; then\n"];
    [sh appendString:@"  CUID=$(/usr/bin/id -u \"$CU\" 2>/dev/null)\n"];
    [sh appendString:@"  if [ -n \"$CUID\" ]; then /bin/launchctl asuser \"$CUID\" /usr/bin/sudo -u \"$CU\" '/Library/Input Methods/WangWubi86.app/Contents/MacOS/wubi-register' --deactivate >/dev/null 2>&1 || true; fi\n"];
    [sh appendString:@"  /bin/sleep 1\n"];
    [sh appendString:@"fi\n"];

    [sh appendString:@"/usr/bin/pkill -TERM -f '/Library/Input Methods/WangWubi86.app/Contents/MacOS/WangWubi86' 2>/dev/null\n"];
    [sh appendString:@"/usr/bin/killall -TERM WangWubi86 2>/dev/null\n"];
    [sh appendString:@"i=0\n"];
    [sh appendString:@"while [ $i -lt 15 ] && /usr/bin/pgrep -f '/Library/Input Methods/WangWubi86.app/Contents/MacOS/WangWubi86' >/dev/null 2>&1; do /bin/sleep 0.1; i=$((i+1)); done\n"];
    [sh appendString:@"/usr/bin/pkill -9 -f '/Library/Input Methods/WangWubi86.app/Contents/MacOS/WangWubi86' 2>/dev/null\n"];
    [sh appendString:@"/usr/bin/killall -9 WangWubi86 2>/dev/null\n"];
    [sh appendFormat:@"[ -x '%@' ] && '%@' -u '/Library/Input Methods/WangWubi86.app' >/dev/null 2>&1\n", lsreg, lsreg];
    [sh appendFormat:@"[ -x '%@' ] && '%@' -u '/Applications/王的五笔设置.app' >/dev/null 2>&1\n", lsreg, lsreg];
    [sh appendString:@"if [ -n \"$CU\" ] && [ \"$CU\" != root ]; then UH=$(/usr/bin/dscl . -read \"/Users/$CU\" NFSHomeDirectory 2>/dev/null | /usr/bin/awk '{print $2}'); if [ -n \"$UH\" ]; then\n"];
    [sh appendFormat:@"  [ -x '%@' ] && '%@' -u \"$UH/Library/Input Methods/WangWubi86.app\" >/dev/null 2>&1\n", lsreg, lsreg];
    [sh appendString:@"  rm -rf \"$UH/Library/Input Methods/WangWubi86.app\"\n"];
    [sh appendString:@"  rm -rf \"$UH/Library/Application Support/WubiIME\"\n"];
    [sh appendString:@"  rm -rf \"$UH\"/Library/Application\\ Support/com.whatisnull.inputmethod.WangWubi86*\n"];
    [sh appendString:@"  rm -rf \"$UH\"/Library/Caches/com.whatisnull.inputmethod.WangWubi86*\n"];
    [sh appendString:@"  rm -rf \"$UH\"/Library/Saved\\ Application\\ State/com.whatisnull.inputmethod.WangWubi86*\n"];
    [sh appendString:@"  rm -rf \"$UH\"/Library/HTTPStorages/com.whatisnull.inputmethod.WangWubi86*\n"];
    [sh appendString:@"  rm -rf \"$UH\"/Library/WebKit/com.whatisnull.inputmethod.WangWubi86*\n"];
    [sh appendString:@"  rm -rf \"$UH/Library/Logs/WubiIME\" \"$UH\"/Library/Logs/WangWubi86*\n"];
    [sh appendString:@"  rm -f \"$UH\"/Library/Preferences/com.whatisnull.inputmethod.WangWubi86*.plist\n"];
    [sh appendString:@"  rm -f \"$UH\"/Library/Preferences/ByHost/com.whatisnull.inputmethod.WangWubi86*.plist\n"];
    [sh appendString:@"fi; fi\n"];
    [sh appendString:@"rm -rf '/Library/Input Methods/WangWubi86.app'\n"];
    [sh appendString:@"rm -rf '/Applications/王的五笔设置.app'\n"];
    [sh appendString:@"/usr/sbin/pkgutil --forget com.whatisnull.inputmethod.WangWubi86 >/dev/null 2>&1\n"];
    [sh appendString:@"/bin/rm -f /tmp/wubi-register.log /tmp/wubi-clean-*.py\n"];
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

    // 清当前用户的偏好域与输入源残留登记。输入源已经在删除前通过 TIS 接口切走并停用，
    // 系统已通知菜单栏/切换器刷新，这里不再强杀任何系统代理。
    NSString *bid = @"com.whatisnull.inputmethod.WangWubi86";
    NSString *sid = @"com.whatisnull.inputmethod.WangWubi86.settings";
    SXDeleteOwnPrefDomain(bid);
    SXDeleteOwnPrefDomain(sid);
    NSString *home = NSHomeDirectory();
    SXRmOwnUserFile([home stringByAppendingPathComponent:@"Library/Preferences/com.whatisnull.inputmethod.WangWubi86.plist"]);
    SXRmOwnUserFile([home stringByAppendingPathComponent:@"Library/Preferences/com.whatisnull.inputmethod.WangWubi86.settings.plist"]);
    SXCleanOwnInputSourceRegistrations();
    [[NSFileManager defaultManager] removeItemAtPath:tmp error:nil];

    NSAlert *ok = [[NSAlert alloc] init];
    ok.messageText = @"已彻底卸载";
    ok.informativeText = @"输入法本体、设置程序、输入源登记，以及用户词库、自造词、外观设置和全部缓存都已删除，窗口会自动关闭。";
    [ok runModal];

    // 程序文件已删但进程还在跑：不退出的话 Dock 和应用程序切换器里还挂着「王的五笔设置」
    [NSApp terminate:nil];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.5 * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), ^{ _exit(0); });
}

@end

#pragma mark - 外观设置

#pragma mark - 外观页：候选窗实时预览（与 Windows 版 drawMiniCandidate 同款视觉）

static NSColor *SXC(NSInteger r, NSInteger g, NSInteger b) {
    return [NSColor colorWithCalibratedRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:1.0];
}

@interface SXPreviewCandidate : NSView
@property (nonatomic) double scale;   // 1.0 / 1.15 / 1.30
@property (nonatomic) int theme;      // 0 跟随系统 1 浅色 2 深色
@end

@implementation SXPreviewCandidate

- (BOOL)isFlipped { return YES; }

- (void)drawRect:(NSRect)dirty {
    const BOOL dark = (self.theme == 2) || (self.theme == 0 && [SXTheme dark]);
    const double s = (self.scale > 0.5 ? self.scale : 1.0);

    // 预览底：与 Windows 版同色（深 30,41,59 / 浅 241,245,249）
    NSRect b = NSInsetRect(self.bounds, 0.5, 0.5);
    NSBezierPath *area = [NSBezierPath bezierPathWithRoundedRect:b xRadius:14 yRadius:14];
    [(dark ? SXC(30, 41, 59) : SXC(241, 245, 249)) setFill];
    [area fill];
    [(dark ? SXC(51, 65, 85) : SXC(226, 232, 240)) setStroke];
    area.lineWidth = 1.0;
    [area stroke];

    // 候选窗本体（居中，随字号变化）
    const CGFloat cw = MIN(NSWidth(b) - 56, 420);
    const CGFloat ch = 62 * s + 34;
    NSRect cr = NSMakeRect(NSMidX(b) - cw / 2, NSMidY(b) - ch / 2, cw, ch);
    NSBezierPath *card = [NSBezierPath bezierPathWithRoundedRect:cr xRadius:10 yRadius:10];
    [(dark ? SXC(23, 32, 46) : SXC(255, 255, 255)) setFill];
    [card fill];
    [(dark ? SXC(71, 85, 105) : SXC(226, 232, 240)) setStroke];
    card.lineWidth = 1.0;
    [card stroke];

    // 编码
    NSFont *codeF = [NSFont fontWithName:@"Menlo" size:12.0 * s];
    if (codeF == nil) codeF = [NSFont systemFontOfSize:12.0 * s];
    [@"khIg" drawAtPoint:NSMakePoint(NSMinX(cr) + 14, NSMinY(cr) + 9)
          withAttributes:@{NSFontAttributeName: codeF,
                           NSForegroundColorAttributeName: dark ? SXC(96, 165, 250) : SXC(37, 99, 235)}];

    // 翻页
    NSDictionary *pgA = @{NSFontAttributeName: [SXTheme font:10 bold:NO],
                          NSForegroundColorAttributeName: dark ? SXC(148, 163, 184) : SXC(148, 163, 184)};
    NSString *pg = @"‹  1 / 2  ›";
    NSSize pgs = [pg sizeWithAttributes:pgA];
    [pg drawAtPoint:NSMakePoint(NSMaxX(cr) - pgs.width - 12, NSMinY(cr) + 11) withAttributes:pgA];

    // 候选词：第一个选中态
    const CGFloat wordY = NSMinY(cr) + NSHeight(cr) - 46 * s;
    CGFloat x = NSMinX(cr) + 14;
    {
        NSDictionary *wa = @{NSFontAttributeName: [SXTheme font:12.5 * s bold:NO],
                             NSForegroundColorAttributeName: [NSColor whiteColor]};
        NSString *t = @"1 中国";
        NSSize ts = [t sizeWithAttributes:wa];
        NSRect chip = NSMakeRect(x, wordY - 4, ts.width + 18, ts.height + 8);
        [(dark ? SXC(37, 99, 235) : SXC(37, 99, 235)) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:chip xRadius:6 yRadius:6] fill];
        [t drawAtPoint:NSMakePoint(chip.origin.x + 9, chip.origin.y + 4) withAttributes:wa];
        x = NSMaxX(chip) + 16;
    }
    NSArray *rest = @[@"跨国", @"跑车", @"中", @"国"];
    for (NSUInteger i = 0; i < rest.count; i++) {
        NSDictionary *wa = @{NSFontAttributeName: [SXTheme font:12.5 * s bold:NO],
                             NSForegroundColorAttributeName: dark ? SXC(203, 213, 225) : SXC(51, 65, 85)};
        NSString *t = [NSString stringWithFormat:@"%lu %@", (unsigned long)i + 2, rest[i]];
        [t drawAtPoint:NSMakePoint(x, wordY) withAttributes:wa];
        x += [t sizeWithAttributes:wa].width + 16;
        if (x > NSMaxX(cr) - 30) break;
    }

    // 新词提示（绿标签）
    {
        NSDictionary *ga = @{NSFontAttributeName: [SXTheme font:10 * s bold:NO],
                             NSForegroundColorAttributeName: SXC(22, 163, 74)};
        NSString *g = @"新词「碳氢」会自动记住";
        NSSize gs = [g sizeWithAttributes:ga];
        NSRect gr = NSMakeRect(NSMinX(cr) + 14, NSMinY(cr) + NSHeight(cr) - 22, gs.width + 14, gs.height + 6);
        [(dark ? SXC(20, 44, 34) : SXC(220, 252, 231)) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:gr xRadius:5 yRadius:5] fill];
        [g drawAtPoint:NSMakePoint(gr.origin.x + 7, gr.origin.y + 3) withAttributes:ga];
    }
}

@end

@implementation SXLookPage {
    SXStack *_outer;
    SXStack *_card;
    NSTextField *_hint;
    BOOL _ready;
    double _pendingScale;   // 0 = 还没手动改
    int _pendingTheme;      // -1 = 还没手动改
    int _pendingMode;       // -1 = 还没手动改
    NSString *_msg;         // 上一次保存结果（重排后仍要显示）
    NSColor *_msgColor;
}

static const int kScales[3] = {100, 115, 130};

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithWidth:width])) {
        const CGFloat inner = width - 48;
        NSView *h = PageHeader(@"外观设置", @"候选窗字号、配色与输入模式，实时预览并立即生效", inner);
        h.frame = NSMakeRect(24, 16, inner, 54);
        [self addSubview:h];
        SXButton *rst = [[SXButton alloc] initWithFrame:NSMakeRect(24 + inner - 92, 18, 92, 26)];
        rst.compact = YES;
        rst.primary = NO;
        rst.title = @"恢复默认";
        rst.target = self;
        rst.action = @selector(resetDefaults:);
        [self addSubview:rst];
        _outer = [[SXStack alloc] initWithWidth:inner];
        _outer.pad = 0;
        _outer.card = NO;
        _outer.frame = NSMakeRect(24, 78, inner, 10);
        _pendingTheme = -1;
        _pendingMode = -1;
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

    // 一、字号 + 配色（同一个卡，与 Windows 版顺序、文案一致）
    _card = [[SXStack alloc] initWithWidth:inner];
    _card.pad = 18;
    _card.card = YES;
    [_card add:Label(@"候选字号", 12.5, YES, [SXTheme text]) gap:0];
    {
        NSArray *titles = @[@"标准 100%", @"较大 115%", @"特大 130%"];
        NSMutableArray *row = [NSMutableArray array];
        for (int i = 0; i < 3; i++) {
            SXButton *b = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 100, 30)];
            b.primary = (scale == kScales[i]);
            b.compact = YES;
            b.title = titles[(NSUInteger)i];
            b.tag = i;
            b.target = self;
            b.action = @selector(pickScale:);
            [row addObject:b];
        }
        [_card addRow:row gap:10 spacing:8];
    }
    [_card add:Label(@"候选窗配色", 12.5, YES, [SXTheme text]) gap:20];
    {
        NSArray *t2 = @[@"跟随系统", @"浅色", @"深色"];
        NSMutableArray *row2 = [NSMutableArray array];
        for (int i = 0; i < 3; i++) {
            SXButton *b = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 96, 30)];
            b.primary = (st.theme == i);
            b.compact = YES;
            b.title = t2[(NSUInteger)i];
            b.tag = i;
            b.target = self;
            b.action = @selector(pickTheme:);
            [row2 addObject:b];
        }
        [_card addRow:row2 gap:10 spacing:8];
    }
    const int mode = (st.inputMode >= 0 && st.inputMode <= 2) ? st.inputMode : 0;
    [_card add:Label(@"输入模式", 12.5, YES, [SXTheme text]) gap:20];
    {
        NSArray *t3 = @[@"纯五笔（默认）", @"五笔拼音混合", @"纯拼音"];
        NSMutableArray *row3 = [NSMutableArray array];
        for (int i = 0; i < 3; i++) {
            SXButton *b = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 118, 30)];
            b.primary = (mode == i);
            b.compact = YES;
            b.title = t3[(NSUInteger)i];
            b.tag = i;
            b.target = self;
            b.action = @selector(pickMode:);
            [row3 addObject:b];
        }
        [_card addRow:row3 gap:10 spacing:8];
    }
    {
        BOOL ready = SXPinyinPairReady();
        NSTextField *status = WrapLabel(ready ? @"拼音词库已就绪：与当前五笔词库同源，可随时切换。"
                                               : SXPinyinModeStatus(),
                                        10.6, ready ? [SXTheme textMuted] : [SXTheme danger], cw);
        [_card add:status gap:8];
    }
    [_card finish];
    [_outer add:_card gap:0];

    // 二、效果预览：标题 + 右侧示例说明 + 预览底（真实候选窗同款绘制）
    SXStack *c2 = [[SXStack alloc] initWithWidth:inner];
    c2.pad = 18;
    c2.card = YES;
    {
        NSView *head = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 20)];
        NSTextField *t = Label(@"效果预览", 12.5, YES, [SXTheme text]);
        t.frame = NSMakeRect(0, 0, 150, 20);
        [head addSubview:t];
        NSTextField *s2 = Label(@"示例 · 实际效果随字号与配色变化", 10.5, NO, [SXTheme textMuted]);
        NSRect sf = s2.frame;
        s2.frame = NSMakeRect(MAX(0, cw - sf.size.width - 2), 2, sf.size.width + 2, 18);
        [head addSubview:s2];
        [c2 add:head gap:0];
    }
    SXPreviewCandidate *pv = [[SXPreviewCandidate alloc] initWithFrame:NSMakeRect(0, 0, cw, 148)];
    pv.scale = st.fontScale;
    pv.theme = st.theme;
    [c2 add:pv gap:12];
    _hint = WrapLabel(_msg ?: @"更改会立即保存并生效，无需重装或重启；候选窗随后按下的按键即为新外观。",
                      10.8, _msgColor ?: [SXTheme textMuted], cw);
    [c2 add:_hint gap:12];
    [c2 finish];
    [_outer add:c2 gap:16];

    [_outer relayout];
    NSRect f = self.frame;
    f.size.height = NSMaxY(_outer.frame) + 20;
    self.frame = f;
    _ready = YES;
}

- (void)resetDefaults:(id)sender {
    _pendingScale = 0;
    _pendingTheme = 0;
    _pendingMode = 0;
    UiSettings st = loadUiSettings(userSettingsPath());
    st.fontScale = 1.0;
    st.theme = 0;
    st.inputMode = 0;
    if (saveUiSettings(userSettingsPath(), st)) {
        [self saveWithMessage:@"已恢复默认：候选 100% · 跟随系统 · 纯五笔。" color:[SXTheme success]];
        [[SXSettingsController shared] applyUserTheme];
    } else {
        [self saveWithMessage:@"写入失败：请检查用户配置目录权限。" color:[SXTheme danger]];
    }
}

- (void)saveWithMessage:(NSString *)msg color:(NSColor *)c {
    _msg = msg;
    _msgColor = c;
    [self rebuild];   // 文案与预览一起刷新（预览要跟着新字号/配色变）
}

- (BOOL)save {
    UiSettings st = loadUiSettings(userSettingsPath());
    st.fontScale = _pendingScale > 0 ? _pendingScale : st.fontScale;
    if (_pendingTheme >= 0) st.theme = _pendingTheme;
    if (_pendingMode >= 0) st.inputMode = _pendingMode;
    BOOL ok = saveUiSettings(userSettingsPath(), st);
    if (ok) {
        static NSArray *modeNames = @[@"纯五笔", @"五笔拼音混合", @"纯拼音"];
        [self saveWithMessage:[NSString stringWithFormat:@"已保存：候选 %d%% · %@ · %@，下一次按键生效",
                               (int)(st.fontScale * 100 + 0.5),
                               @[@"跟随系统", @"浅色", @"深色"][(NSUInteger)MAX(0, MIN(2, st.theme))],
                               modeNames[(NSUInteger)MAX(0, MIN(2, st.inputMode))]]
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
    // 选浅色/深色/跟随系统后，设置界面本身也跟着变（与 Windows 版一致）
    [[SXSettingsController shared] applyUserTheme];
}

- (void)pickMode:(SXButton *)sender {
    _pendingMode = (int)sender.tag;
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
            } else if (b.action == @selector(pickMode:)) {
                b.primary = (_pendingMode == (int)b.tag);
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

NSArray<NSString *> *SXPinyinMirrorStrings(void) {
    NSMutableArray *a = [NSMutableArray array];
    for (const auto &u : sxPinyinMirrors()) a[ a.count ] = W2NSs(u);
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
        NSView *h = PageHeader(@"词库更新", @"本地导入或在线拉取，无需重装，无需重启", inner);
        h.frame = NSMakeRect(24, 16, inner, 54);
        [self addSubview:h];
        _outer = [[SXStack alloc] initWithWidth:inner];
        _outer.pad = 0;
        _outer.card = NO;
        _outer.frame = NSMakeRect(24, 78, inner, 10);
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

    NSString *p = SXDictPathForSettings();
    long long bytes = 0;
    NSInteger n = SXDictEntryCount(p, &bytes);

    // 一、当前词库：大数字 + 右侧体积/更新时间 + 位置路径（与 Windows 版同版式）
    SXStack *c1 = [[SXStack alloc] initWithWidth:inner];
    c1.pad = 18;
    c1.soft = YES;
    c1.card = YES;
    [c1 add:Label(@"当前词库", 11.5, YES, [SXTheme text]) gap:0];
    {
        NSView *row = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 36)];
        NSTextField *num = Label([NSString stringWithFormat:@"%@ 条", SXGroupInt(n)],
                                 23, YES, [SXTheme text]);
        num.frame = NSMakeRect(0, 0, 210, 36);
        [row addSubview:num];

        NSTextField *bys = Label(n > 0 ? SizeText(bytes) : @"—", 11.5, YES, [SXTheme textSub]);
        bys.frame = NSMakeRect(cw - 300, 11, 90, 20);
        bys.alignment = NSTextAlignmentRight;
        [row addSubview:bys];

        NSString *timeText = @"尚未安装或词库缺失";
        if (n > 0) {
            NSDictionary *at = [[NSFileManager defaultManager] attributesOfItemAtPath:p error:nil];
            NSDate *md = at[NSFileModificationDate];
            NSDateFormatter *df = [[NSDateFormatter alloc] init];
            df.dateFormat = @"yyyy-MM-dd HH:mm";
            timeText = md ? [NSString stringWithFormat:@"更新于 %@", [df stringFromDate:md]] : @"更新于 —";
        }
        NSTextField *ts = Label(timeText, 10.5, NO, [SXTheme textMuted]);
        ts.frame = NSMakeRect(cw - 206, 13, 206, 18);
        ts.alignment = NSTextAlignmentRight;
        [row addSubview:ts];
        [c1 add:row gap:8];
    }
    {
        NSView *row = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 18)];
        NSTextField *k = Label(@"位置", 10.5, NO, [SXTheme textMuted]);
        k.frame = NSMakeRect(0, 0, 34, 18);
        [row addSubview:k];
        NSTextField *v = PathLabel(p, cw - 34, 10.6);
        v.frame = NSMakeRect(34, 0, cw - 34, 18);
        [row addSubview:v];
        [c1 add:row gap:4];
    }
    [c1 finish];
    [_outer add:c1 gap:0];

    // 二、在线更新：标题 + 右上绿胶囊 + 说明 + 词库源 + 主按钮
    SXStack *c2 = [[SXStack alloc] initWithWidth:inner];
    c2.pad = 18;
    c2.card = YES;
    {
        NSView *head = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 24)];
        NSTextField *t = Label(@"在线更新", 13.5, YES, [SXTheme text]);
        t.frame = NSMakeRect(0, 0, 150, 24);
        [head addSubview:t];
        NSTextField *badge = BadgeLabel(@"完整词库 · 在线同步", [SXTheme success]);
        NSRect bf = badge.frame;
        badge.frame = NSMakeRect(MAX(0, cw - bf.size.width), 1, bf.size.width, bf.size.height);
        [head addSubview:badge];
        [c2 add:head gap:0];
    }
    [c2 add:WrapLabel(@"自动获取作者维护的五笔+拼音同源词库（20.7 万条），成对校验后更新；", 11.4, [SXTheme textSub], cw) gap:12];
    [c2 add:WrapLabel(@"自造词与调频保存在用户词库不受影响；线路不可用时自动切换备用源。", 11.4, [SXTheme textSub], cw) gap:4];
    {
        NSView *row = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 18)];
        NSTextField *k = Label(@"词库源", 10.5, NO, [SXTheme textMuted]);
        k.frame = NSMakeRect(0, 0, 46, 18);
        [row addSubview:k];
        NSTextField *v = Label(W2NSs(sxDictSourceName()), 10.6, NO, [SXTheme textSub]);
        v.frame = NSMakeRect(46, 0, cw - 46, 18);
        [row addSubview:v];
        [c2 add:row gap:10];
    }
    {
        NSView *row = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 34)];
        _onlineBtn = [[SXButton alloc] initWithFrame:NSMakeRect(0, 2, 138, 30)];
        _onlineBtn.title = _busy ? @"正在检查更新…" : @"检查并更新词库";
        _onlineBtn.enabled = !_busy;
        _onlineBtn.target = self;
        _onlineBtn.action = @selector(updateOnline:);
        [row addSubview:_onlineBtn];
        NSTextField *hint = Label(_busy ? @"正在连接词库源，请稍候…" : @"多线路自动容错 · 无需重装",
                                  10.5, NO, [SXTheme textMuted]);
        hint.frame = NSMakeRect(152, 8, cw - 152, 18);
        [row addSubview:hint];
        [c2 add:row gap:16];
    }
    [c2 finish];
    [_outer add:c2 gap:16];

    // 三、本地词库文件：说明左 + 按钮右
    SXStack *c3 = [[SXStack alloc] initWithWidth:inner];
    c3.pad = 18;
    c3.soft = YES;
    c3.card = YES;
    [c3 add:Label(@"本地词库文件", 12.0, YES, [SXTheme text]) gap:0];
    {
        NSView *row = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 32)];
        NSTextField *d = Label(@"导入前自动校验格式并备份旧词库", 10.4, NO, [SXTheme textMuted]);
        d.frame = NSMakeRect(0, 8, MAX(80, cw - 150), 18);
        [row addSubview:d];
        SXButton *imp = [[SXButton alloc] initWithFrame:NSMakeRect(MAX(0, cw - 136), 1, 136, 30)];
        imp.primary = NO;
        imp.compact = YES;
        imp.title = @"导入本地词库…";
        imp.target = self;
        imp.action = @selector(importLocal:);
        [row addSubview:imp];
        [c3 add:row gap:6];
    }
    [c3 finish];
    [_outer add:c3 gap:16];

    // 四、底部状态行（绿字/红字，与 Windows 版 drawMsg 同位）
    if (_statusText.length) {
        _status = WrapLabel(_statusText, 11.2, _statusColor ?: [SXTheme textSub], inner);
        [_outer add:_status gap:6];
    } else {
        _status = nil;
    }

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

        __block NSData *pyPayload = nil;
        __block NSString *pyErr = nil;
        if (payload != nil) {
            dispatch_semaphore_t sem2 = dispatch_semaphore_create(0);
            SXFetchAny(SXPinyinMirrorStrings(), 0, ^(NSData *d, NSString *u, NSString *e) {
                pyPayload = d; pyErr = e;
                dispatch_semaphore_signal(sem2);
            });
            dispatch_semaphore_wait(sem2, DISPATCH_TIME_FOREVER);
        }

        NSString *msg = nil;
        NSColor *col = [SXTheme textSub];
        if (payload == nil) {
            msg = [NSString stringWithFormat:@"在线更新失败：%@", ferr ?: @"未知错误"];
            col = [SXTheme danger];
        } else if (pyPayload == nil || pyPayload.length < 1000 * 1024) {
            msg = [NSString stringWithFormat:@"拼音词库获取失败：%@，已保留当前词库（五笔/拼音必须成对更新）",
                   pyErr ?: @"响应内容为空"];
            col = [SXTheme danger];
        } else {
            std::string raw((const char *)payload.bytes, (size_t)payload.length);
            std::string pyRaw((const char *)pyPayload.bytes, (size_t)pyPayload.length);
            SXDictStats st;
            bool changed = false;
            std::wstring err;
            if (!sxDictMergeAndSave(raw, pyRaw, st, changed, err)) {
                msg = [NSString stringWithFormat:@"词库校验未通过：%@，已保留当前词库", W2NSs(err)];
                col = [SXTheme danger];
            } else if (!changed) {
                msg = [NSString stringWithFormat:@"当前已是最新词库（共 %d 条，五笔+拼音同源），无需更新", st.total];
                col = [SXTheme success];
            } else {
                NSMutableString *m = [NSMutableString stringWithString:@"词库已更新：五笔+拼音同源校验通过，共 "];
                [m appendFormat:@"%d 条", st.total];
                if (st.added > 0) [m appendFormat:@"（新增 %d 条）", st.added];
                [m appendString:@"；下一次按键自动生效"];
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
        NSString *msg = ok ? [NSString stringWithFormat:@"已导入：共 %d 条，下一次按键自动生效；本地导入暂无对应拼音编码，混合/纯拼音会自动回退纯五笔", st.total]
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
        NSView *h = PageHeader(@"软件更新", @"检查新版本，或使用新版安装程序覆盖升级", inner);
        h.frame = NSMakeRect(24, 16, inner, 54);
        [self addSubview:h];
        _outer = [[SXStack alloc] initWithWidth:inner];
        _outer.pad = 0;
        _outer.card = NO;
        _outer.frame = NSMakeRect(24, 78, inner, 10);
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

    // 一、版本卡：应用图标 + 名称 + 当前版本 + 状态说明（与 Windows 版同版式）
    SXStack *c1 = [[SXStack alloc] initWithWidth:inner];
    c1.pad = 18;
    c1.soft = YES;
    c1.card = YES;
    {
        NSView *row = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, cw, 60)];
        NSImage *icon = [[NSWorkspace sharedWorkspace] iconForFile:[[NSBundle mainBundle] bundlePath]];
        NSImageView *iv = [[NSImageView alloc] initWithFrame:NSMakeRect(0, 4, 52, 52)];
        iv.image = icon;
        iv.imageScaling = NSImageScaleProportionallyUpOrDown;
        [row addSubview:iv];

        NSTextField *t = Label([NSString stringWithFormat:@"王的五笔 v%@", SXVersionShort()],
                               16, YES, [SXTheme text]);
        t.frame = NSMakeRect(66, 36, cw - 66, 22);
        [row addSubview:t];

        NSTextField *s2 = Label(@"当前版本 · 五笔86 原生 macOS 输入法", 11, NO, [SXTheme textMuted]);
        s2.frame = NSMakeRect(66, 19, cw - 66, 17);
        [row addSubview:s2];

        NSTextField *s3 = Label(im ? @"已安装，可使用新版安装程序覆盖升级（保留用户词库与外观设置）。"
                                   : @"尚未安装。可先运行安装程序，或选择新版安装包进行安装。",
                                10.8, NO, [SXTheme textMuted]);
        s3.frame = NSMakeRect(66, 1, cw - 66, 17);
        [row addSubview:s3];
        [c1 add:row gap:0];
    }
    [c1 finish];
    [_outer add:c1 gap:0];

    // 二、检查更新
    _checkBtn = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 110, 30)];
    _checkBtn.title = _busy ? @"正在检查…" : @"检查更新";
    _checkBtn.enabled = !_busy;
    _checkBtn.target = self;
    _checkBtn.action = @selector(check:);
    [_outer addRow:@[_checkBtn] gap:14 spacing:8];

    // 三、发现新版本
    if (_found) {
        SXUpdater *u = [SXUpdater shared];
        SXStack *found = [[SXStack alloc] initWithWidth:inner];
        found.pad = 18;
        found.card = YES;
        [found add:Label([NSString stringWithFormat:@"发现新版本 v%@", u.latestVersion ?: @""],
                         13, YES, [SXTheme accentDeep]) gap:0];
        [found add:WrapLabel(@"一键下载并启动安装程序，保留词库与外观设置。",
                             11.2, [SXTheme textSub], cw) gap:8];
        SXButton *go = [[SXButton alloc] initWithFrame:NSMakeRect(0, 0, 160, 30)];
        go.title = [NSString stringWithFormat:@"下载并安装 v%@", u.latestVersion ?: @""];
        go.enabled = !_busy;
        go.target = self;
        go.action = @selector(install:);
        [found addRow:@[go] gap:12 spacing:8];
        [found finish];
        [_outer add:found gap:16];
    }

    // 四、如何升级（数字圆点三步，与 Windows 版同款）
    SXStack *how = [[SXStack alloc] initWithWidth:inner];
    how.pad = 18;
    how.card = YES;
    [how add:Label(@"如何升级", 12.5, YES, [SXTheme text]) gap:0];
    NSArray *tips = @[@"点「检查更新」查是否有新版本，有新版时可一键下载",
                      @"也可直接双击新版安装包覆盖安装，词库与设置保留",
                      @"开始安装时本窗口会自动关闭，装完从启动台重新打开"];
    for (int i = 0; i < 3; i++) {
        [how add:StepRow(tips[(NSUInteger)i], i, cw) gap:(i == 0 ? 12 : 8)];
    }
    [how finish];
    [_outer add:how gap:16];

    // 五、底部状态行
    if (_statusText.length) {
        _status = WrapLabel(_statusText, 11.2, _statusColor ?: [SXTheme textSub], inner);
        [_outer add:_status gap:6];
    } else {
        _status = nil;
    }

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
