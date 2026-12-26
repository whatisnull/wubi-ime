#import "SXTheme.h"

static NSColor *RGB(int r, int g, int b) {
    return [NSColor colorWithSRGBRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:1.0];
}

NSString *SXVersionShort(void) {
    NSString *v = [[NSBundle mainBundle] objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
    return v.length ? v : @"0.0.0";
}

@implementation SXTheme

+ (BOOL)dark {
    NSAppearance *a = [NSApp effectiveAppearance];
    if (a == nil) a = [NSAppearance currentAppearance];
    NSAppearanceName n = [a bestMatchFromAppearancesWithNames:@[
        NSAppearanceNameAqua, NSAppearanceNameDarkAqua
    ]];
    return [n isEqualToString:NSAppearanceNameDarkAqua];
}

+ (NSColor *)bg        { return [self dark] ? RGB(28, 28, 30)    : RGB(245, 246, 248); }
+ (NSColor *)side      { return [self dark] ? RGB(32, 32, 34)    : RGB(255, 255, 255); }
+ (NSColor *)card      { return [self dark] ? RGB(44, 44, 46)    : RGB(255, 255, 255); }
+ (NSColor *)cardSoft  { return [self dark] ? RGB(38, 38, 40)    : RGB(249, 250, 251); }
+ (NSColor *)border    { return [self dark] ? RGB(58, 58, 60)    : RGB(229, 231, 235); }
+ (NSColor *)text      { return [self dark] ? RGB(242, 242, 247) : RGB(31, 41, 55); }
+ (NSColor *)textSub   { return [self dark] ? RGB(174, 174, 178) : RGB(75, 85, 99); }
+ (NSColor *)textMuted { return [self dark] ? RGB(140, 140, 145) : RGB(107, 114, 128); }
+ (NSColor *)accent    { return [self dark] ? RGB(10, 132, 255)  : RGB(37, 99, 235); }
+ (NSColor *)accentDeep{ return [self dark] ? RGB(64, 156, 255)  : RGB(29, 78, 216); }
+ (NSColor *)accentSoft{ return [self dark] ? RGB(28, 48, 78)    : RGB(239, 246, 255); }
+ (NSColor *)success   { return [self dark] ? RGB(50, 215, 75)   : RGB(22, 163, 74); }
+ (NSColor *)danger    { return [self dark] ? RGB(255, 105, 97)  : RGB(220, 38, 38); }
+ (NSColor *)warn      { return [self dark] ? RGB(255, 179, 64)  : RGB(217, 119, 6); }

+ (void)applyWindowTheme:(int)theme {
    // 与 Windows 版对齐：设置界面整体的深浅跟随「候选窗配色」的选择，
    // 不再只变候选窗预览。0=跟随系统（交还给系统外观），1=浅色，2=深色。
    if (theme == 1) {
        NSApp.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    } else if (theme == 2) {
        NSApp.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    } else {
        NSApp.appearance = nil;
    }
}

+ (NSFont *)font:(CGFloat)size bold:(BOOL)bold {
    // 界面是中文的。systemFontOfSize 给的是 SF Pro，字体里没有汉字，于是每个汉字
    // 都要走一次字体回退查找；版本说明那种上万字的长文本会因此慢到十几秒。
    // 直接用系统的中文界面字体「苹方」：汉字西文同属一个字体，排版快，
    // 观感也还是 macOS 原生的那一套。
    NSString *name = bold ? @"PingFangSC-Semibold" : @"PingFangSC-Regular";
    NSFont *f = [NSFont fontWithName:name size:size];
    if (f == nil)
        f = [NSFont systemFontOfSize:size weight:bold ? NSFontWeightSemibold : NSFontWeightRegular];
    return f ?: [NSFont systemFontOfSize:size];
}

@end

#pragma mark - 卡片

@implementation SXCard

- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        _radius = 12.0;
        self.wantsLayer = NO;
    }
    return self;
}

- (BOOL)isFlipped { return YES; }

- (void)drawRect:(NSRect)dirty {
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 0.5, 0.5)
                                                    xRadius:self.radius yRadius:self.radius];
    [(self.soft ? [SXTheme cardSoft] : [SXTheme card]) setFill];
    [p fill];
    [[SXTheme border] setStroke];
    p.lineWidth = 1.0;
    [p stroke];
}

@end

#pragma mark - 按钮

@implementation SXButton

- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.bordered = NO;
        self.bezelStyle = NSBezelStyleRegularSquare;
        self.buttonType = NSButtonTypeMomentaryChange;
        self.font = [SXTheme font:13 bold:NO];
        self.wantsLayer = YES;
        _primary = YES;
    }
    return self;
}

- (BOOL)isFlipped { return YES; }

- (void)drawRect:(NSRect)dirty {
    BOOL enabled = self.enabled;
    NSColor *fill = self.primary ? [SXTheme accent] : [SXTheme cardSoft];
    if (!enabled) fill = [fill colorWithAlphaComponent:0.45];
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds, 0.5, 0.5)
                                                    xRadius:8 yRadius:8];
    [fill setFill];
    [p fill];
    if (!self.primary) {
        [[SXTheme border] setStroke];
        p.lineWidth = 1.0;
        [p stroke];
    }
    NSColor *fg = self.primary ? [NSColor whiteColor] : [SXTheme text];
    if (!enabled) fg = [fg colorWithAlphaComponent:0.55];
    NSDictionary *attrs = @{
        NSFontAttributeName: self.font,
        NSForegroundColorAttributeName: fg
    };
    NSSize ts = [self.title sizeWithAttributes:attrs];
    NSPoint origin = NSMakePoint((self.bounds.size.width - ts.width) / 2.0,
                                 (self.bounds.size.height - ts.height) / 2.0);
    [self.title drawAtPoint:origin withAttributes:attrs];
}

- (void)setTitle:(NSString *)title {
    [super setTitle:title ?: @""];
    CGFloat pad = self.compact ? 28 : 36;
    CGFloat w = [title sizeWithAttributes:@{NSFontAttributeName: self.font}].width + pad;
    NSRect f = self.frame;
    f.size.width = MAX(w, self.compact ? 72 : 96);
    f.size.height = self.compact ? 28 : 34;
    self.frame = f;
    [self setNeedsDisplay:YES];
}

@end

#pragma mark - 侧栏

@implementation SXSidebar {
    NSArray<NSString *> *_items;
}

- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        _items = @[];
        _selected = 0;
    }
    return self;
}

- (BOOL)isFlipped { return YES; }

- (void)setItems:(NSArray<NSString *> *)items {
    _items = [items copy] ?: @[];
    [self setNeedsDisplay:YES];
}

- (NSRect)rectForIndex:(NSInteger)i {
    const CGFloat top = 96, h = 34, gap = 6;
    return NSMakeRect(14, top + i * (h + gap), self.bounds.size.width - 28, h);
}

- (void)drawRect:(NSRect)dirty {
    [[SXTheme side] setFill];
    NSRectFill(self.bounds);

    // 品牌块：图标 + 名称 + 版本
    NSRect icon = NSMakeRect(16, 18, 34, 34);
    NSBezierPath *ip = [NSBezierPath bezierPathWithRoundedRect:icon xRadius:9 yRadius:9];
    [[SXTheme accent] setFill];
    [ip fill];
    NSDictionary *ia = @{ NSFontAttributeName: [SXTheme font:19 bold:YES],
                          NSForegroundColorAttributeName: [NSColor whiteColor] };
    NSString *mark = @"五";
    NSSize ms = [mark sizeWithAttributes:ia];
    [mark drawAtPoint:NSMakePoint(NSMidX(icon) - ms.width / 2, NSMidY(icon) - ms.height / 2)
       withAttributes:ia];

    NSDictionary *na = @{ NSFontAttributeName: [SXTheme font:14 bold:YES],
                          NSForegroundColorAttributeName: [SXTheme text] };
    [@"王的五笔" drawAtPoint:NSMakePoint(58, 20) withAttributes:na];
    NSString *ver = [NSString stringWithFormat:@"五笔86 · v%@", SXVersionShort()];
    NSDictionary *va = @{ NSFontAttributeName: [SXTheme font:10.5 bold:NO],
                          NSForegroundColorAttributeName: [SXTheme textMuted] };
    [ver drawAtPoint:NSMakePoint(58, 38) withAttributes:va];

    for (NSInteger i = 0; i < (NSInteger)_items.count; i++) {
        NSRect r = [self rectForIndex:i];
        if (i == _selected) {
            NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:9 yRadius:9];
            [[SXTheme accent] setFill];
            [p fill];
        }
        NSDictionary *a = @{
            NSFontAttributeName: [SXTheme font:13 bold:(i == _selected)],
            NSForegroundColorAttributeName: (i == _selected ? [NSColor whiteColor] : [SXTheme textSub])
        };
        [_items[(NSUInteger)i] drawAtPoint:NSMakePoint(r.origin.x + 14, r.origin.y + 9) withAttributes:a];
    }

    // 底部说明
    NSDictionary *fa = @{ NSFontAttributeName: [SXTheme font:10 bold:NO],
                          NSForegroundColorAttributeName: [SXTheme textMuted] };
    [@"本地离线 · 不上传输入内容" drawAtPoint:NSMakePoint(16, self.bounds.size.height - 44) withAttributes:fa];
    [@"WANG'S WUBI 86" drawAtPoint:NSMakePoint(16, self.bounds.size.height - 28) withAttributes:fa];
}

- (void)mouseDown:(NSEvent *)event {
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    for (NSInteger i = 0; i < (NSInteger)_items.count; i++) {
        if (NSPointInRect(p, [self rectForIndex:i])) {
            if (i == _selected) return;
            _selected = i;
            [self setNeedsDisplay:YES];
            if (self.onSelect) self.onSelect(i);
            return;
        }
    }
}

@end
