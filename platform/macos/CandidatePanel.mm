#import "CandidatePanel.h"
#import <CoreText/CoreText.h>

// ============================================================================
// 几何/配色常量全部照抄 Windows 版（src/common.h + src/candidate.cpp），
// 保证两个平台的候选窗在比例、对齐、留白、配色上完全一致。
// ============================================================================

static const int kCols           = 5;   // 每行 5 个槽位
static const int kRowsCollapsed  = 2;   // 折叠 2 行 = 10 个
static const int kRowsExpanded   = 5;   // 展开 5 行 = 25 个
static const int kCollapsedMax   = kCols * kRowsCollapsed;   // 10
static const int kExpandedMax    = kCols * kRowsExpanded;    // 25
static const int kStoreMax       = 300;

static inline CGFloat R(double v) { return (CGFloat)lround(v); }

// ---------------- 度量 ----------------
typedef struct {
    CGFloat s;                                  // 总缩放
    CGFloat colW, itemH, padX, headerH, padB;   // 槽宽/行高/左右内边距/顶栏高/底部内边距
    CGFloat radius, margin;                     // 卡片圆角 / 阴影外扩
    CGFloat codePx, candPx, numPx, badgePx, pagePx;
    CGFloat chipW, chipH, navBox, navText;
} WubiMetrics;

static WubiMetrics makeMetrics(double fontScale) {
    WubiMetrics m;
    const double s = (fontScale > 0.5) ? fontScale : 1.0;   // macOS 无 DPI 倍率，1.0 即标准
    m.s        = (CGFloat)s;
    m.colW     = R(104 * s);
    m.itemH    = R(38 * s);
    m.padX     = R(14 * s);
    m.headerH  = R(38 * s);
    m.padB     = R(10 * s);
    m.radius   = R(12 * s);
    m.margin   = R(12 * s);
    m.codePx   = R(16 * s);
    m.candPx   = R(16 * s);
    m.numPx    = R(12 * s);
    m.badgePx  = R(10 * s);
    m.pagePx   = R(12 * s);
    m.chipW    = R(58 * s);
    m.chipH    = R(24 * s);
    m.navBox   = R(22 * s);
    m.navText  = R(34 * s);
    return m;
}

// ---------------- 配色（与 makePalette 逐值一致） ----------------
static NSColor *RGB(int r, int g, int b) {
    return [NSColor colorWithSRGBRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:1.0];
}

@interface WubiPalette : NSObject
@property NSColor *card, *border, *shadow;
@property NSColor *code, *text, *index;
@property NSColor *selBg, *selText, *selIndex, *hoverBg;
@property NSColor *customText, *badgeBg, *badgeText;
@property NSColor *pageText, *arrow, *arrowDisabled, *arrowHoverBg;
@end

@implementation WubiPalette
@end

static WubiPalette *makePalette(BOOL dark) {
    WubiPalette *p = [WubiPalette new];
    if (!dark) {
        p.card         = RGB(255, 255, 255);
        p.border       = RGB(216, 223, 233);
        p.shadow       = RGB(15, 23, 42);
        p.code         = RGB(37, 99, 235);
        p.text         = RGB(31, 41, 55);
        p.index        = RGB(124, 138, 155);
        p.selBg        = RGB(232, 241, 255);
        p.selText      = RGB(29, 78, 216);
        p.selIndex     = RGB(59, 130, 246);
        p.hoverBg      = RGB(244, 247, 251);
        p.customText   = RGB(5, 150, 105);
        p.badgeBg      = RGB(209, 250, 229);
        p.badgeText    = RGB(4, 120, 87);
        p.pageText     = RGB(100, 116, 139);
        p.arrow        = RGB(100, 116, 139);
        p.arrowDisabled = RGB(203, 213, 225);
        p.arrowHoverBg = RGB(241, 245, 249);
    } else {
        p.card         = RGB(30, 32, 36);
        p.border       = RGB(62, 68, 77);
        p.shadow       = RGB(0, 0, 0);
        p.code         = RGB(143, 179, 255);
        p.text         = RGB(242, 244, 247);
        p.index        = RGB(152, 162, 179);
        p.selBg        = RGB(40, 68, 112);
        p.selText      = RGB(255, 255, 255);
        p.selIndex     = RGB(191, 219, 254);
        p.hoverBg      = RGB(39, 43, 50);
        p.customText   = RGB(52, 211, 153);
        p.badgeBg      = RGB(6, 78, 59);
        p.badgeText    = RGB(110, 231, 183);
        p.pageText     = RGB(169, 182, 199);
        p.arrow        = RGB(148, 163, 184);
        p.arrowDisabled = RGB(75, 85, 99);
        p.arrowHoverBg = RGB(45, 50, 58);
    }
    return p;
}

// ---------------- 字体（Noto Sans SC 优先，逐级回退） ----------------
static NSString *candFaceName(void) {
    static NSString *cached = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSArray<NSString *> *faces = @[
            @"Noto Sans SC",
            @"Source Han Sans SC",
            @"PingFang SC",
            @"Hiragino Sans GB",   // macOS 自带，简体中文黑体，字形与思源接近
            @"Heiti SC",
            @"Helvetica"
        ];
        for (NSString *name in faces) {
            NSFont *f = [NSFont fontWithName:name size:16.0];
            if (f) { cached = name; return; }
        }
        cached = @"Helvetica";
    });
    return cached;
}

static NSFont *candFont(CGFloat px, BOOL bold) {
    static NSMutableDictionary<NSString *, NSFont *> *cache = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ cache = [NSMutableDictionary dictionary]; });
    NSString *key = [NSString stringWithFormat:@"%.1f|%d", px, bold ? 1 : 0];
    NSFont *f = cache[key];
    if (f) return f;
    NSFont *base = [NSFont fontWithName:candFaceName() size:px];
    if (!base) base = [NSFont systemFontOfSize:px];
    if (bold) {
        NSFont *b = [[NSFontManager sharedFontManager] convertFont:base
                                                       toHaveTrait:NSBoldFontMask];
        if (b) base = b;
    }
    cache[key] = base;
    return base;
}

// 用 CoreText 度量 —— 与绘制同一套 CTLine，量多少画多少（对齐 Windows 的
// 「GetTextExtentPoint32 量、GDI 画」原则，避免 GDI+ MeasureString 的尾部空白误差）
static CTLineRef makeLine(NSString *text, CGFloat px, BOOL bold) {
    NSFont *font = candFont(px, bold);
    // 文字颜色交给上下文的填充色（drawLineTopDown 里按浅色/深色主题和选中态设置）。
    // 不加这个键时 CTLineDraw 默认用黑色前景，深色模式下就是「黑字黑底」看不清。
    NSDictionary *attrs = @{
        NSFontAttributeName: font,
        (__bridge NSString *)kCTForegroundColorFromContextAttributeName: @YES,
    };
    NSAttributedString *as = [[NSAttributedString alloc] initWithString:text attributes:attrs];
    return CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)as);
}

static CGFloat measureText(NSString *text, CGFloat px, BOOL bold) {
    if (text.length == 0) return 0;
    CTLineRef line = makeLine(text, px, bold);
    if (!line) return 0;
    const CGFloat w = (CGFloat)CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    CFRelease(line);
    return w;
}

// 在「左上原点、y 向下」的坐标系里，把一行文字画在 baseline 处
static void drawLineTopDown(CGContextRef cg, CTLineRef line, CGFloat x, CGFloat baselineY,
                            NSColor *color) {
    CGContextSaveGState(cg);
    CGContextTranslateCTM(cg, x, baselineY);
    CGContextScaleCTM(cg, 1.0, -1.0);   // 局部恢复 y 向上，CTLine 才能正立绘制
    CGContextSetTextMatrix(cg, CGAffineTransformIdentity);
    CGContextSetTextPosition(cg, 0, 0);
    CGContextSetFillColorWithColor(cg, color.CGColor);
    CTLineDraw(line, cg);
    CGContextRestoreGState(cg);
}

// 在给定区域内按水平对齐 + 垂直居中画一行字（对应 Windows 的 DrawTextW + DT_VCENTER）
static void drawTextInRect(CGContextRef cg, NSString *text, CGFloat px, BOOL bold,
                           NSColor *color, CGRect rect, NSTextAlignment align) {
    if (text.length == 0 || rect.size.width <= 0) return;
    CTLineRef line = makeLine(text, px, bold);
    if (!line) return;
    CGFloat ascent = 0, descent = 0, leading = 0;
    const CGFloat w = (CGFloat)CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
    CGFloat x = rect.origin.x;
    if (align == NSTextAlignmentCenter)      x = rect.origin.x + (rect.size.width - w) / 2.0;
    else if (align == NSTextAlignmentRight)  x = rect.origin.x + rect.size.width - w;
    // 垂直居中：基线 = 区域中线 + (ascent - descent)/2
    const CGFloat baseline = rect.origin.y + (rect.size.height - (ascent + descent)) / 2.0 + ascent;
    drawLineTopDown(cg, line, x, baseline, color);
    CFRelease(line);
}

static void fillRoundRect(CGContextRef cg, CGRect r, CGFloat radius, NSColor *color) {
    CGPathRef path = CGPathCreateWithRoundedRect(r, radius, radius, NULL);
    CGContextAddPath(cg, path);
    CGContextSetFillColorWithColor(cg, color.CGColor);
    CGContextFillPath(cg);
    CGPathRelease(path);
}

static void strokeRoundRect(CGContextRef cg, CGRect r, CGFloat radius, NSColor *color,
                            CGFloat width) {
    CGPathRef path = CGPathCreateWithRoundedRect(r, radius, radius, NULL);
    CGContextAddPath(cg, path);
    CGContextSetStrokeColorWithColor(cg, color.CGColor);
    CGContextSetLineWidth(cg, width);
    CGContextStrokePath(cg);
    CGPathRelease(path);
}

// 页码箭头（与 Windows 的 drawChevron 同一条折线、同样的端点圆角）
static void drawChevron(CGContextRef cg, CGRect box, BOOL left, NSColor *color, CGFloat s) {
    const CGFloat cx = box.origin.x + box.size.width / 2.0;
    const CGFloat cy = box.origin.y + box.size.height / 2.0;
    const CGFloat dx = left ? 1.8 : -1.8;
    CGContextSetStrokeColorWithColor(cg, color.CGColor);
    CGContextSetLineWidth(cg, 1.7 * s);
    CGContextSetLineCap(cg, kCGLineCapRound);
    CGContextSetLineJoin(cg, kCGLineJoinRound);
    CGContextBeginPath(cg);
    CGContextMoveToPoint(cg, cx + dx * s, cy - 4.2 * s);
    CGContextAddLineToPoint(cg, cx - dx * s, cy);
    CGContextAddLineToPoint(cg, cx + dx * s, cy + 4.2 * s);
    CGContextStrokePath(cg);
}

// ============================================================================
// 画布视图：全部自绘
// ============================================================================
// 视图需要调用面板的绘制/交互入口，先声明出来（实现在本文件下方）
@interface WubiCandidatePanel (Private)
- (void)drawContentsInContext:(CGContextRef)cg bounds:(NSRect)bounds;
- (void)handleMouseAtPoint:(NSPoint)viewPoint;
- (void)handleMouseDownAtPoint:(NSPoint)viewPoint;
- (void)handleMouseDragged:(NSEvent *)event;
@end

@interface WubiCandidateView : NSView
@property (nonatomic, weak) WubiCandidatePanel *panel;
@property NSTrackingArea *trackingArea;
@end

@implementation WubiCandidateView

- (BOOL)isFlipped { return NO; }   // 保持 Cocoa 默认（左下原点），几何在 drawRect 内翻转

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (self.trackingArea) [self removeTrackingArea:self.trackingArea];
    NSTrackingAreaOptions opt = NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited |
                                NSTrackingActiveAlways | NSTrackingInVisibleRect;
    self.trackingArea = [[NSTrackingArea alloc] initWithRect:self.bounds
                                                     options:opt
                                                       owner:self
                                                    userInfo:nil];
    [self addTrackingArea:self.trackingArea];
}

- (void)drawRect:(NSRect)dirtyRect {
    CGContextRef cg = [NSGraphicsContext currentContext].CGContext;
    CGContextClearRect(cg, self.bounds);
    if (self.panel) [self.panel drawContentsInContext:cg bounds:self.bounds];
}

- (void)mouseMoved:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    [self.panel handleMouseAtPoint:p];
}

- (void)mouseExited:(NSEvent *)e {
    [self.panel handleMouseAtPoint:NSMakePoint(-1, -1)];
}

- (void)mouseDown:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    [self.panel handleMouseDownAtPoint:p];
}

- (void)mouseDragged:(NSEvent *)e {
    [self.panel handleMouseDragged:e];
}

- (void)scrollWheel:(NSEvent *)e {
    if (e.scrollingDeltaY > 0)      [self.panel pagePrev];
    else if (e.scrollingDeltaY < 0) [self.panel pageNext];
}

@end

// ============================================================================
// 面板
// ============================================================================
@interface WubiCandidatePanel ()
@property (nonatomic, strong) WubiCandidateView *canvas;

// 状态（对应 Windows 的 CandidateModel）
@property (nonatomic, strong) NSMutableArray<NSString *> *items;
@property (nonatomic) NSInteger sel;
@property (nonatomic) NSInteger page;
@property (nonatomic) BOOL expanded;
@property (nonatomic) BOOL compact;   // 贴近屏幕底部时的单行紧凑条（5 个候选、无头部）
@property (nonatomic, strong) NSMutableArray<NSNumber *> *pageStarts;
@property (nonatomic) NSInteger shownCount;

// 排好的格子（对应 cellIdx_/cellX_/cellW_/cellRow_）
@property (nonatomic, strong) NSMutableArray<NSNumber *> *cellIdx;
@property (nonatomic, strong) NSMutableArray<NSNumber *> *cellX;
@property (nonatomic, strong) NSMutableArray<NSNumber *> *cellW;
@property (nonatomic, strong) NSMutableArray<NSNumber *> *cellRow;

// 布局结果
@property (nonatomic) CGFloat cardW, cardH, winW, winH, margin;
@property (nonatomic) CGRect cardRect;                 // 卡片内坐标（左上原点）
@property (nonatomic) CGRect prevArrowRect, nextArrowRect;

// 锚点与位置（屏幕坐标，左下原点）
@property (nonatomic) NSRect anchorCaret;
@property (nonatomic) NSPoint cardOriginScreen;        // 卡片左下角（屏幕坐标）
@property (nonatomic) BOOL userMoved;
@property (nonatomic) BOOL dragging;
@property (nonatomic) NSPoint dragOffset;

@property (nonatomic, copy) NSString *code;
@property (nonatomic) NSInteger hoverKind;             // 0 无 2 上一页 3 下一页 4 候选
@property (nonatomic) NSInteger hoverIdx;
@property (nonatomic) double fontScale;
@property (nonatomic) NSInteger theme;
@end

@implementation WubiCandidatePanel

- (instancetype)init {
    NSRect frame = NSMakeRect(0, 0, 10, 10);
    self = [super initWithContentRect:frame
                            styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                              backing:NSBackingStoreBuffered
                                defer:NO];
    if (!self) return nil;

    self.opaque = NO;
    self.backgroundColor = [NSColor clearColor];
    self.hasShadow = NO;                 // 阴影自己画，与 Windows 的多层柔边一致
    self.level = NSPopUpMenuWindowLevel;
    self.ignoresMouseEvents = NO;
    self.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
                              NSWindowCollectionBehaviorStationary |
                              NSWindowCollectionBehaviorIgnoresCycle;
    self.hidesOnDeactivate = NO;

    _canvas = [[WubiCandidateView alloc] initWithFrame:frame];
    _canvas.panel = self;
    _canvas.wantsLayer = YES;
    self.contentView = _canvas;

    _items = [NSMutableArray array];
    _pageStarts = [NSMutableArray arrayWithObject:@0];
    _cellIdx = [NSMutableArray array];
    _cellX = [NSMutableArray array];
    _cellW = [NSMutableArray array];
    _cellRow = [NSMutableArray array];
    _sel = 0;
    _page = 0;
    _expanded = NO;
    _fontScale = 1.0;
    _theme = 0;
    _hoverKind = 0;
    _hoverIdx = -1;
    return self;
}

- (BOOL)canBecomeKeyWindow     { return NO; }
- (BOOL)canBecomeMainWindow    { return NO; }

- (void)setFontScale:(double)scale theme:(NSInteger)theme {
    self.fontScale = (scale >= 0.8 && scale <= 1.7) ? scale : 1.0;
    self.theme = (theme >= 0 && theme <= 2) ? theme : 0;
    if (self.isVisible) {
        [self computeLayout];
        [self applyFrameAndRedraw];
    }
}

- (BOOL)isPanelVisible { return self.isVisible; }

- (WubiMetrics)metrics { return makeMetrics(self.fontScale); }

- (BOOL)isDark {
    if (self.theme == 2) return YES;
    if (self.theme == 1) return NO;
    // 跟随系统：读 AppleInterfaceStyle（与 Windows 读 AppsUseLightTheme 同义）
    NSDictionary *g = [[NSUserDefaults standardUserDefaults]
                          persistentDomainForName:NSGlobalDomain];
    NSString *style = g[@"AppleInterfaceStyle"];
    return style != nil;   // "Dark" 存在即深色
}

// ---------------- 分页/选择 ----------------
- (NSInteger)rows { return self.compact ? 1 : (self.expanded ? kRowsExpanded : kRowsCollapsed); }
- (NSInteger)pageSize { return kCols * self.rows; }
- (NSInteger)itemCount { return (NSInteger)self.items.count; }
- (NSInteger)pageCount {
    return self.pageStarts.count ? (NSInteger)self.pageStarts.count : 1;
}
- (NSInteger)pageStart {
    if (self.page >= 0 && self.page < (NSInteger)self.pageStarts.count)
        return self.pageStarts[(NSUInteger)self.page].integerValue;
    return 0;
}
- (NSInteger)visibleCount {
    NSInteger n = (NSInteger)self.items.count - [self pageStart];
    if (n < 0) return 0;
    NSInteger cap = [self pageSize];
    return n > cap ? cap : n;
}
- (NSInteger)currentIndex { return self.sel; }

- (void)selectIndex:(NSInteger)index {
    self.sel = index;
    [self clamp];
    [self computeLayout];
    [self applyFrameAndRedraw];
}

- (void)clamp {
    const NSInteger total = (NSInteger)self.items.count;
    if (total <= 0) { self.sel = 0; self.page = 0; return; }
    if (self.sel < 0) self.sel = 0;
    if (self.sel >= total) self.sel = total - 1;
    if (self.page < 0) self.page = 0;
    if (self.page >= (NSInteger)self.pageStarts.count)
        self.page = (NSInteger)self.pageStarts.count - 1;
    if (self.page < 0) self.page = 0;
}

- (BOOL)pagePrev {
    if (self.page <= 0) return NO;
    self.page -= 1;
    self.sel = [self pageStart];
    self.hoverIdx = -1;
    [self computeLayout];
    [self applyFrameAndRedraw];
    return YES;
}

- (BOOL)pageNext {
    if (self.page + 1 >= (NSInteger)self.pageStarts.count) return NO;
    self.page += 1;
    self.sel = [self pageStart];
    self.hoverIdx = -1;
    [self computeLayout];
    [self applyFrameAndRedraw];
    return YES;
}

- (BOOL)toggleExpand {
    if (self.compact) return NO;
    if ((NSInteger)self.items.count <= kCollapsedMax) return NO;
    self.expanded = !self.expanded;
    [self rebuildPageStarts];
    self.hoverIdx = -1;
    self.hoverKind = 0;
    [self computeLayout];
    [self applyFrameAndRedraw];
    return YES;
}

// 网格移动：在当前页的格子网格里按 (dcol,drow) 走，走出边界则翻页
- (BOOL)moveSelectionByCol:(NSInteger)dCol row:(NSInteger)dRow {
    const NSInteger total = (NSInteger)self.items.count;
    if (total <= 0) return NO;

    if (dRow != 0) {
        NSInteger target = self.sel + dRow * kCols;
        if (target < 0) {                       // 往上越界：翻到上一页末行
            if (self.page > 0) {
                [self pagePrev];
                NSInteger last = [self pageStart] + [self visibleCount] - 1;
                self.sel = MIN(MAX(last, 0), total - 1);
                [self computeLayout];
                [self applyFrameAndRedraw];
                return YES;
            }
            return NO;
        }
        if (target >= total) {                  // 往下越界：翻到下一页首行
            if (self.page + 1 < (NSInteger)self.pageStarts.count) {
                [self pageNext];
                return YES;
            }
            return NO;
        }
        self.sel = target;
    } else if (dCol != 0) {
        NSInteger target = self.sel + dCol;
        if (target < 0) {                       // 行首往左：上一行末
            if (self.sel == [self pageStart]) {
                if (self.page > 0) { [self pagePrev]; }
                else return NO;
            }
            self.sel = MAX(self.sel - 1, 0);
        } else if (target >= total) {
            return NO;
        } else {
            self.sel = target;
        }
    }
    [self clamp];
    // 选择位置变了，同步页码
    [self rebuildPageStarts];
    [self computeLayout];
    [self applyFrameAndRedraw];
    return YES;
}

// ---------------- 排版核心（与 Windows layoutCells 同一套规则） ----------------
// 固定宽度等宽网格，长词按「刚好装得下的整格数」占位：
// 本行剩余格不够就换行；永远是整格跨，列位置逐像素对齐。
// 渲染（fill=YES）与分页预计算（fill=NO）共用这一份规则，保证分页不丢候选。
- (NSInteger)layoutCellsFrom:(NSInteger)start count:(NSInteger)n fill:(BOOL)fill {
    const WubiMetrics m = [self metrics];
    const CGFloat slotW  = m.colW;
    const CGFloat gapL   = R(6 * m.s);
    const CGFloat numW   = R(16 * m.s);
    const CGFloat gapNum = R(6 * m.s);
    const CGFloat padR   = R(8 * m.s);
    const NSInteger maxSlots = kCols;
    const NSInteger maxRows  = [self rows];

    if (fill) {
        [self.cellIdx removeAllObjects];
        [self.cellX removeAllObjects];
        [self.cellW removeAllObjects];
        [self.cellRow removeAllObjects];
    }

    NSInteger count = 0, col = 0, row = 0;
    for (NSInteger i = 0; i < n; ++i) {
        const NSInteger gi = start + i;
        if (gi < 0 || gi >= (NSInteger)self.items.count) break;
        NSString *text = self.items[(NSUInteger)gi];
        const BOOL bold = (gi == self.sel);
        const CGFloat textW = measureText(text, m.candPx, bold);
        const CGFloat need = gapL + numW + gapNum + textW + padR + R(2 * m.s);

        if (need > slotW) {
            NSInteger cells = (NSInteger)ceil((double)need / (double)slotW);
            if (cells > maxSlots) cells = maxSlots;
            if (col + cells > maxSlots) { col = 0; ++row; }
            if (row >= maxRows) break;
            if (fill) {
                [self.cellIdx addObject:@(i)];
                [self.cellX addObject:@(col * slotW)];
                [self.cellW addObject:@(cells * slotW)];
                [self.cellRow addObject:@(row)];
            }
            ++count;
            col += cells;
            if (col >= maxSlots) { col = 0; ++row; }
            continue;
        }

        if (row >= maxRows) break;
        if (fill) {
            [self.cellIdx addObject:@(i)];
            [self.cellX addObject:@(col * slotW)];
            [self.cellW addObject:@(slotW)];
            [self.cellRow addObject:@(row)];
        }
        ++count;
        if (++col >= maxSlots) { col = 0; ++row; }
    }
    return count;
}

// 按实际排版重算全部页起点，并定位到「当前高亮所在的页」
- (void)rebuildPageStarts {
    [self.pageStarts removeAllObjects];
    const NSInteger total = (NSInteger)self.items.count;
    const NSInteger cap = [self pageSize];
    if (total <= 0) {
        [self.pageStarts addObject:@0];
        self.page = 0;
        return;
    }
    NSInteger start = 0;
    while (start < total && (NSInteger)self.pageStarts.count < 200) {
        [self.pageStarts addObject:@(start)];
        NSInteger fit = [self layoutCellsFrom:start count:MIN(cap, total - start) fill:NO];
        if (fit <= 0) fit = 1;                 // 防御：任何情况下都必须前进
        start += fit;
    }
    if (self.pageStarts.count == 0) [self.pageStarts addObject:@0];

    const NSInteger want = self.sel;
    NSInteger p = 0;
    for (NSInteger k = (NSInteger)self.pageStarts.count - 1; k >= 0; --k) {
        if (want >= self.pageStarts[(NSUInteger)k].integerValue) { p = k; break; }
    }
    self.page = p;
    [self clamp];
}

- (NSScreen *)screenForCaretRect:(NSRect)caretRect {
    const NSPoint caretPoint = NSMakePoint(NSMidX(caretRect), NSMidY(caretRect));
    for (NSScreen *s in [NSScreen screens]) {
        if (NSPointInRect(caretPoint, s.frame)) return s;
    }
    return [NSScreen mainScreen];
}

// 光标在屏幕底部、两行候选窗放不下但单行紧凑条放得下时，切到单行并留在下方，
// 不把整块候选窗翻到输入框上方盖住聊天内容。
- (void)updateCompactForCaret:(NSRect)caretRect {
    BOOL want = NO;
    if (!self.expanded) {
        NSScreen *screen = [self screenForCaretRect:caretRect];
        const NSRect vf = screen ? screen.visibleFrame : NSMakeRect(0, 0, 1024, 768);
        const WubiMetrics m = [self metrics];
        const CGFloat gap = R(4 * m.s);
        const CGFloat fullH = m.headerH + kRowsCollapsed * m.itemH + m.padB;
        const CGFloat compactH = m.itemH + m.padB;
        const CGFloat below = NSMinY(caretRect) - gap - NSMinY(vf);
        if (below < fullH && below >= compactH) want = YES;
    }
    if (want != self.compact) {
        self.compact = want;
        [self rebuildPageStarts];
    }
}

- (void)computeLayout {
    const WubiMetrics m = [self metrics];
    self.margin = m.margin;

    const NSInteger start = [self pageStart];
    const NSInteger n = [self visibleCount];
    self.shownCount = [self layoutCellsFrom:start count:n fill:YES];

    // 行数按实际排入的候选决定：只有 3 个候选时不留大片空白
    NSInteger realRows = 1;
    if (self.shownCount > 0)
        realRows = self.cellRow.lastObject.integerValue + 1;
    if (realRows > [self rows]) realRows = [self rows];

    const CGFloat headerH = self.compact ? 0.0 : m.headerH;
    const CGFloat compactNavW = (self.compact && [self pageCount] > 1) ? R(104 * m.s) : 0.0;
    self.cardW = m.padX * 2 + kCols * m.colW + compactNavW;
    self.cardH = headerH + realRows * m.itemH + m.padB;
    self.winW = self.cardW + self.margin * 2;
    self.winH = self.cardH + self.margin * 2;
    self.cardRect = CGRectMake(0, 0, self.cardW, self.cardH);

    // 页码导航（靠最右）
    self.prevArrowRect = CGRectZero;
    self.nextArrowRect = CGRectZero;
    if ([self pageCount] > 1) {
        const CGFloat box = m.navBox;
        const CGFloat navH = self.compact ? self.cardH : headerH;
        const CGFloat by = (navH - box) / 2.0;
        const CGFloat nextX = self.cardW - m.padX - box;
        self.nextArrowRect = CGRectMake(nextX, by, box, box);
        // 页码文字宽度按实际位数算：固定宽度会裁掉「4 / 14」的末位
        NSString *pg = [NSString stringWithFormat:@"%ld / %ld",
                        (long)(self.page + 1), (long)[self pageCount]];
        CGFloat textW = (CGFloat)pg.length * m.pagePx * 0.62 + R(8 * m.s);
        if (textW < m.navText) textW = m.navText;
        CGFloat prevX = nextX - textW - box;
        if (prevX < m.padX) prevX = m.padX;
        self.prevArrowRect = CGRectMake(prevX, by, box, box);
    }

    // ---- 屏幕定位：默认贴光标下方；同屏内依次尝试上方、右侧、左侧 ----
    NSScreen *screen = [self screenForCaretRect:self.anchorCaret];
    if (!screen) screen = [NSScreen mainScreen];
    const NSRect visible = screen.visibleFrame;

    const CGFloat gap = R(4 * m.s);
    const CGFloat minX = NSMinX(visible), maxX = NSMaxX(visible);
    const CGFloat minY = NSMinY(visible), maxY = NSMaxY(visible);
    CGFloat x = 0, bottom = 0;

    if (self.userMoved) {
        x = self.cardOriginScreen.x;
        bottom = self.cardOriginScreen.y;
    } else {
        const CGFloat caretLeft = NSMinX(self.anchorCaret);
        const CGFloat caretRight = NSMaxX(self.anchorCaret);
        const CGFloat caretBottom = NSMinY(self.anchorCaret);   // 左下原点：底边即 y
        const CGFloat caretTop = NSMaxY(self.anchorCaret);
        const BOOL fitsBelow = (caretBottom - gap - self.cardH >= minY);
        const BOOL fitsAbove = (caretTop + gap + self.cardH <= maxY);

        if (fitsBelow) {
            x = caretLeft;
            bottom = caretBottom - gap - self.cardH;
        } else if (fitsAbove) {
            x = caretLeft;
            bottom = caretTop + gap;
        } else {
            // 上下都放不下：右侧优先，其次左侧，垂直方向对齐光标中线
            bottom = NSMidY(self.anchorCaret) - self.cardH / 2.0;
            if (bottom + self.cardH > maxY) bottom = maxY - self.cardH;
            if (bottom < minY) bottom = minY;
            if (caretRight + gap + self.cardW <= maxX) {
                x = caretRight + gap;
            } else if (caretLeft - gap - self.cardW >= minX) {
                x = caretLeft - gap - self.cardW;
            } else {
                x = caretLeft;   // 四周都不够：贴光标左边界，后面统一裁剪
            }
        }
    }

    // 最终限制在当前显示器工作区（排除菜单栏/Dock/任务栏），避免跨屏
    if (x + self.cardW > maxX) x = maxX - self.cardW;
    if (x < minX) x = minX;
    if (bottom + self.cardH > maxY) bottom = maxY - self.cardH;
    if (bottom < minY) bottom = minY;
    self.cardOriginScreen = NSMakePoint(x, bottom);
}

- (void)applyFrameAndRedraw {
    // 窗口框含四周阴影边距
    NSRect frame = NSMakeRect(self.cardOriginScreen.x - self.margin,
                              self.cardOriginScreen.y - self.margin,
                              self.winW, self.winH);
    [self setFrame:frame display:NO];
    self.canvas.frame = NSMakeRect(0, 0, self.winW, self.winH);
    [self.canvas setNeedsDisplay:YES];
    if (!self.isVisible) [self orderFrontRegardless];
}

// ---------------- 显示入口 ----------------
- (BOOL)showForCaret:(NSRect)caretRect
                code:(NSString *)code
          candidates:(NSArray<NSString *> *)candidates {
    const BOOL sameCode = self.isVisible && [self.code isEqualToString:code] &&
                          self.items.count > 0;
    self.code = code ?: @"";
    self.anchorCaret = caretRect;
    [self updateCompactForCaret:caretRect];

    NSMutableArray<NSString *> *list = [candidates mutableCopy];
    if ((NSInteger)list.count > kStoreMax) {
        [list removeObjectsInRange:NSMakeRange((NSUInteger)kStoreMax,
                                               list.count - (NSUInteger)kStoreMax)];
    }

    if (sameCode) {
        // 保留用户当前的高亮与展开状态，页码由 rebuildPageStarts 按高亮重新定位
        const NSInteger keepSel = self.sel;
        const BOOL keepExpanded = self.expanded;
        self.items = list;
        self.expanded = keepExpanded;
        self.sel = keepSel;
        if (self.sel >= (NSInteger)self.items.count)
            self.sel = self.items.count ? (NSInteger)self.items.count - 1 : 0;
    } else {
        self.items = list;
        self.sel = 0;
        self.page = 0;
        self.expanded = NO;
        [self.pageStarts removeAllObjects];
        [self.pageStarts addObject:@0];
        self.userMoved = NO;
    }

    [self rebuildPageStarts];
    self.hoverKind = 0;
    self.hoverIdx = -1;
    [self computeLayout];
    [self applyFrameAndRedraw];
    return sameCode;
}

- (void)updateCaretAnchor:(NSRect)caretRect {
    if (!self.isVisible || self.userMoved) return;
    self.anchorCaret = caretRect;
    [self updateCompactForCaret:caretRect];
    [self computeLayout];
    [self applyFrameAndRedraw];
}

- (void)hidePanel {
    self.userMoved = NO;
    self.dragging = NO;
    [self orderOut:nil];
}

// ---------------- 命中测试 ----------------
// 返回 2=上一页 3=下一页 4=候选 0=无
- (NSInteger)hitTestPoint:(NSPoint)viewPoint outIndex:(NSInteger *)outIndex {
    if (outIndex) *outIndex = -1;
    // view 坐标（左下原点）→ 卡片坐标（左上原点）
    const NSPoint p = NSMakePoint(viewPoint.x - self.margin,
                                  self.winH - viewPoint.y - self.margin);
    const WubiMetrics m = [self metrics];

    if ([self pageCount] > 1) {
        if (self.page > 0 && CGRectContainsPoint(self.prevArrowRect, p)) return 2;
        if (self.page + 1 < [self pageCount] &&
            CGRectContainsPoint(self.nextArrowRect, p)) return 3;
    }

    const CGFloat relX = p.x - m.padX;
    const CGFloat relY = p.y - (self.compact ? 0.0 : m.headerH);
    if (relX < 0 || relY < 0) return 0;

    for (NSInteger k = 0; k < self.shownCount; ++k) {
        const CGFloat cx = self.cellX[(NSUInteger)k].doubleValue;
        const CGFloat cw = self.cellW[(NSUInteger)k].doubleValue;
        const CGFloat cr = self.cellRow[(NSUInteger)k].doubleValue;
        if (relX >= cx && relX < cx + cw &&
            relY >= cr * m.itemH && relY < (cr + 1) * m.itemH) {
            if (outIndex) *outIndex = [self pageStart] + self.cellIdx[(NSUInteger)k].integerValue;
            return 4;
        }
    }
    return 0;
}

- (void)handleMouseAtPoint:(NSPoint)viewPoint {
    if (self.dragging) return;
    NSInteger idx = -1;
    const NSInteger kind = [self hitTestPoint:viewPoint outIndex:&idx];
    const NSInteger newKind = (kind == 4) ? 4 : kind;
    const NSInteger newIdx  = (kind == 4) ? idx : -1;
    if (newKind != self.hoverKind || newIdx != self.hoverIdx) {
        self.hoverKind = newKind;
        self.hoverIdx = newIdx;
        [self.canvas setNeedsDisplay:YES];
    }
}

- (void)handleMouseDownAtPoint:(NSPoint)viewPoint {
    NSInteger idx = -1;
    const NSInteger kind = [self hitTestPoint:viewPoint outIndex:&idx];
    if (kind == 2) { [self pagePrev]; return; }
    if (kind == 3) { [self pageNext]; return; }
    if (kind == 4) {
        if (self.onPick) self.onPick(idx);
        return;
    }
    // 顶栏（编码那一行）左键可拖动候选窗，行为对齐微软五笔 / Windows 版
    const WubiMetrics m = [self metrics];
    const NSPoint p = NSMakePoint(viewPoint.x - self.margin,
                                  self.winH - viewPoint.y - self.margin);
    if (p.x >= 0 && p.x < self.cardW && p.y >= 0 && p.y < (self.compact ? 0.0 : m.headerH)) {
        self.dragging = YES;
        NSPoint mouseScreen = [NSEvent mouseLocation];
        self.dragOffset = NSMakePoint(mouseScreen.x - self.cardOriginScreen.x,
                                      mouseScreen.y - self.cardOriginScreen.y);
    }
}

- (void)handleMouseDragged:(NSEvent *)e {
    if (!self.dragging) return;
    const NSPoint mouseScreen = [NSEvent mouseLocation];
    NSPoint origin = NSMakePoint(mouseScreen.x - self.dragOffset.x,
                                 mouseScreen.y - self.dragOffset.y);
    self.cardOriginScreen = origin;
    self.userMoved = YES;
    NSRect frame = NSMakeRect(origin.x - self.margin, origin.y - self.margin,
                              self.winW, self.winH);
    [self setFrame:frame display:YES];
}

// ---------------- 绘制 ----------------
- (void)drawContentsInContext:(CGContextRef)cg bounds:(NSRect)bounds {
    if (self.cardW <= 0 || self.cardH <= 0) return;

    NSGraphicsContext *nsctx = [NSGraphicsContext currentContext];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:nsctx];

    // 翻转成「左上原点、y 向下」，之后所有几何与 Windows 代码一一对应
    CGContextSaveGState(cg);
    CGContextTranslateCTM(cg, 0, bounds.size.height);
    CGContextScaleCTM(cg, 1.0, -1.0);
    CGContextSetAllowsAntialiasing(cg, true);
    CGContextSetShouldAntialias(cg, true);
    CGContextSetShouldSmoothFonts(cg, true);

    const WubiMetrics m = [self metrics];
    const BOOL dark = [self isDark];
    WubiPalette *pal = makePalette(dark);
    const CGFloat s = m.s;

    CGContextTranslateCTM(cg, self.margin, self.margin);   // 进入卡片坐标

    // ---- 柔和阴影（多层圆角矩形叠加，与 Windows 同一条公式）----
    for (NSInteger k = (NSInteger)self.margin; k >= 1; --k) {
        const CGFloat grow = (CGFloat)k;
        const CGRect sr = CGRectMake(-grow, -grow + 2.0 * s,
                                     self.cardW + grow * 2, self.cardH + grow * 2);
        const CGFloat rr = m.radius + grow * 0.7;
        const CGFloat base = dark ? 40.0 : 26.0;
        const CGFloat alpha = base * (1.0 - (CGFloat)(k - 1) / MAX(1.0, self.margin));
        NSColor *sc = [pal.shadow colorWithAlphaComponent:MAX(1.0, alpha * 1.0) / 255.0];
        fillRoundRect(cg, sr, rr, sc);
    }

    // ---- 卡片底与描边 ----
    fillRoundRect(cg, CGRectMake(0, 0, self.cardW, self.cardH), m.radius, pal.card);
    strokeRoundRect(cg, CGRectMake(0.5, 0.5, self.cardW - 1, self.cardH - 1),
                    m.radius, pal.border, 1.0);

    // ---- 顶栏：只有编码（品牌徽标已按用户要求去掉；紧凑单行条省略顶栏） ----
    if (!self.compact && self.code.length > 0) {
        drawTextInRect(cg, self.code, m.codePx, YES, pal.code,
                       CGRectMake(m.padX, -1.0 * s, 160.0 * s, m.headerH),
                       NSTextAlignmentLeft);
    }

    // ---- 页码导航 ----
    if ([self pageCount] > 1) {
        if (self.hoverKind == 2 && self.page > 0) {
            fillRoundRect(cg, self.prevArrowRect, m.navBox * 0.5, pal.arrowHoverBg);
        }
        if (self.hoverKind == 3 && self.page + 1 < [self pageCount]) {
            fillRoundRect(cg, self.nextArrowRect, m.navBox * 0.5, pal.arrowHoverBg);
        }
        drawChevron(cg, self.prevArrowRect, YES,
                    self.page > 0 ? pal.arrow : pal.arrowDisabled, s);
        drawChevron(cg, self.nextArrowRect, NO,
                    self.page + 1 < [self pageCount] ? pal.arrow : pal.arrowDisabled, s);

        NSString *pg = [NSString stringWithFormat:@"%ld / %ld",
                        (long)(self.page + 1), (long)[self pageCount]];
        const CGRect pgRect = CGRectMake(CGRectGetMaxX(self.prevArrowRect),
                                         CGRectGetMinY(self.prevArrowRect),
                                         CGRectGetMinX(self.nextArrowRect) -
                                             CGRectGetMaxX(self.prevArrowRect),
                                         self.prevArrowRect.size.height);
        drawTextInRect(cg, pg, m.pagePx, NO, pal.pageText, pgRect, NSTextAlignmentCenter);
    }

    // 顶栏分隔线：编码行与候选区之间一道极淡的分隔线
    if (!self.compact && [self visibleCount] > 0) {
        CGContextSetFillColorWithColor(cg, pal.border.CGColor);
        CGContextFillRect(cg, CGRectMake(m.padX, m.headerH - 1,
                                         self.cardW - m.padX * 2, 1.0));
    }

    // ---- 候选网格 ----
    const NSInteger start = [self pageStart];
    const CGFloat numW   = 16.0 * s;
    const CGFloat gapL   = 6.0 * s;
    const CGFloat gapNum = 6.0 * s;
    const CGFloat padR   = 8.0 * s;

    for (NSInteger i = 0; i < self.shownCount; ++i) {
        const NSInteger idx = self.cellIdx[(NSUInteger)i].integerValue;
        const NSInteger gi = start + idx;
        if (gi < 0 || gi >= (NSInteger)self.items.count) continue;
        NSString *text = self.items[(NSUInteger)gi];

        const CGFloat cellX = m.padX + self.cellX[(NSUInteger)i].doubleValue;
        const CGFloat cellW = self.cellW[(NSUInteger)i].doubleValue;
        const CGFloat cellY = (self.compact ? 0.0 : m.headerH) +
                              self.cellRow[(NSUInteger)i].doubleValue * m.itemH;

        const BOOL selected = (gi == self.sel);
        const BOOL hovered = (self.hoverKind == 4 && self.hoverIdx == gi);
        if (selected || hovered) {
            const CGRect sb = CGRectMake(cellX + R(1 * s), cellY + R(2 * s),
                                         cellW - R(2 * s), m.itemH - R(4 * s));
            fillRoundRect(cg, sb, 8.0 * s, selected ? pal.selBg : pal.hoverBg);
        }

        // 序号：本页第 1~9 显示 1~9，第 10 显示 0（对应键盘 1~9/0），其余不显示
        NSString *num = nil;
        if (idx < 9)       num = [NSString stringWithFormat:@"%ld", (long)(idx + 1)];
        else if (idx == 9) num = @"0";
        if (num) {
            drawTextInRect(cg, num, m.numPx, NO, selected ? pal.selIndex : pal.index,
                           CGRectMake(cellX + gapL, cellY, numW, m.itemH),
                           NSTextAlignmentRight);
        }

        const CGFloat wordX = cellX + gapL + numW + gapNum;
        const CGFloat wordW = cellX + cellW - padR - wordX;
        NSColor *wc = selected ? pal.selText : pal.text;
        const CGRect wr = CGRectMake(wordX, cellY, wordW, m.itemH);
        drawTextInRect(cg, text, m.candPx, selected, wc, wr, NSTextAlignmentLeft);
    }

    CGContextRestoreGState(cg);
    [NSGraphicsContext restoreGraphicsState];
}

@end
