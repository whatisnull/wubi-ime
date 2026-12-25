// 王的五笔设置（macOS）—— 版本说明 / 个人说明（直接渲染 brand.h 里的文案）
#import "SettingsPages.h"
#import "SXTheme.h"
#include <cwchar>
#include "brand.h"

NSString *W2NS(const wchar_t *w);

// 把 brand.h 的标记文本排成富文本：
//   # 版本|日期|标题   版本块
//   ## 小节            小节标题
//   - 项目             项目
//   其他非空行          正文
static NSAttributedString *RenderNoteLines(NSArray<NSString *> *lines, CGFloat width, BOOL firstVersion) {
    NSMutableAttributedString *out = [[NSMutableAttributedString alloc] init];
    NSMutableParagraphStyle *body = [[NSMutableParagraphStyle alloc] init];
    body.lineSpacing = 3.2;
    body.paragraphSpacing = 6;
    body.lineBreakMode = NSLineBreakByWordWrapping;

    NSMutableParagraphStyle *head = [body mutableCopy];
    head.paragraphSpacingBefore = 14;
    head.paragraphSpacing = 5;

    for (NSString *line in lines) {
        NSString *s = [line stringByTrimmingCharactersInSet:
                        [NSCharacterSet whitespaceAndNewlineCharacterSet]];
        if (s.length == 0) continue;

        if ([s hasPrefix:@"## "]) {
            NSString *t = [s substringFromIndex:3];
            [out appendAttributedString:[[NSAttributedString alloc] initWithString:
                [NSString stringWithFormat:@"%@\n", t]
                attributes:@{
                    NSFontAttributeName: [SXTheme font:12.5 bold:YES],
                    NSForegroundColorAttributeName: [SXTheme text],
                    NSParagraphStyleAttributeName: head
                }]];
            continue;
        }
        if ([s hasPrefix:@"# "]) {
            NSString *rest = [s substringFromIndex:2];
            NSArray<NSString *> *parts = [rest componentsSeparatedByString:@"|"];
            NSString *ver = parts.count > 0 ? parts[0] : rest;
            NSString *date = parts.count > 1 ? parts[1] : @"";
            NSString *title = parts.count > 2 ? parts[2] : @"";
            NSMutableString *block = [NSMutableString string];
            [block appendFormat:@"v%@", ver];
            if (date.length) [block appendFormat:@"　%@", date];
            NSMutableParagraphStyle *vs = [head mutableCopy];
            vs.paragraphSpacingBefore = firstVersion ? 2 : 18;
            [out appendAttributedString:[[NSAttributedString alloc] initWithString:
                [NSString stringWithFormat:@"%@\n", block]
                attributes:@{
                    NSFontAttributeName: [SXTheme font:13.5 bold:YES],
                    NSForegroundColorAttributeName: [SXTheme accent],
                    NSParagraphStyleAttributeName: vs
                }]];
            if (title.length) {
                [out appendAttributedString:[[NSAttributedString alloc] initWithString:
                    [NSString stringWithFormat:@"%@\n", title]
                    attributes:@{
                        NSFontAttributeName: [SXTheme font:12.5 bold:YES],
                        NSForegroundColorAttributeName: [SXTheme text],
                        NSParagraphStyleAttributeName: head
                    }]];
            }
            firstVersion = NO;
            continue;
        }
        if ([s hasPrefix:@"- "]) {
            NSString *t = [s substringFromIndex:2];
            NSMutableParagraphStyle *ps = [body mutableCopy];
            ps.headIndent = 14;
            ps.firstLineHeadIndent = 0;
            ps.paragraphSpacing = 3.5;
            [out appendAttributedString:[[NSAttributedString alloc] initWithString:
                [NSString stringWithFormat:@"· %@\n", t]
                attributes:@{
                    NSFontAttributeName: [SXTheme font:12 bold:NO],
                    NSForegroundColorAttributeName: [SXTheme textSub],
                    NSParagraphStyleAttributeName: ps
                }]];
            continue;
        }
        [out appendAttributedString:[[NSAttributedString alloc] initWithString:
            [NSString stringWithFormat:@"%@\n", s]
            attributes:@{
                NSFontAttributeName: [SXTheme font:12 bold:NO],
                NSForegroundColorAttributeName: [SXTheme textSub],
                NSParagraphStyleAttributeName: body
            }]];
    }
    (void)width;
    return out;
}

// 版本说明整页近万字：按版本切成若干块，每块单独一个文本框。
// 这样滚动时系统只排版、绘制进入视口的那一块，不会每次把整页重排一遍。
static NSArray<NSAttributedString *> *RenderNoteBlocks(NSString *raw, CGFloat width) {
    NSArray<NSString *> *lines = [raw componentsSeparatedByCharactersInSet:
                                   [NSCharacterSet newlineCharacterSet]];
    NSMutableArray<NSAttributedString *> *blocks = [NSMutableArray array];
    NSMutableArray<NSString *> *buf = [NSMutableArray array];
    for (NSString *line in lines) {
        NSString *s = [line stringByTrimmingCharactersInSet:
                        [NSCharacterSet whitespaceAndNewlineCharacterSet]];
        if ([s hasPrefix:@"# "] && buf.count > 0) {
            [blocks addObject:RenderNoteLines(buf, width, YES)];
            [buf removeAllObjects];
        }
        [buf addObject:line];
    }
    if (buf.count > 0) [blocks addObject:RenderNoteLines(buf, width, YES)];
    return blocks;
}

static NSAttributedString *RenderNotes(NSString *raw, CGFloat width, BOOL compactHead) {
    (void)compactHead;
    NSArray<NSString *> *lines = [raw componentsSeparatedByCharactersInSet:
                                   [NSCharacterSet newlineCharacterSet]];
    return RenderNoteLines(lines, width, YES);
}

static NSTextField *TextBlock(NSAttributedString *attr, CGFloat width) {
    NSTextField *tf = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, width, 10)];
    tf.editable = NO;
    tf.selectable = YES;
    tf.bordered = NO;
    tf.drawsBackground = NO;
    // 版本说明一整页近万字，渲染出来有一万多像素高。不给它图层缓存的话，
    // 每次滚动 AppKit 都要把整段文本重新排一遍版，滚一下卡一下。
    tf.wantsLayer = YES;
    tf.attributedStringValue = attr;
    NSSize sz = [attr boundingRectWithSize:NSMakeSize(width, CGFLOAT_MAX)
                                   options:NSStringDrawingUsesLineFragmentOrigin |
                                           NSStringDrawingUsesFontLeading].size;
    tf.frame = NSMakeRect(0, 0, width, ceil(sz.height) + 4);
    return tf;
}

#pragma mark - 版本说明

// 页面标题（与 Windows 版 drawHeader 同版式：19pt 粗体 + 11.2pt 灰副标题）
static NSView *NotePageHeader(NSString *title, NSString *sub, CGFloat width) {
    NSView *v = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, width, 54)];
    NSTextField *t = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 26, width, 26)];
    t.stringValue = title ?: @"";
    t.font = [SXTheme font:19 bold:YES];
    t.textColor = [SXTheme text];
    t.bezeled = NO; t.drawsBackground = NO; t.editable = NO; t.selectable = NO;
    [v addSubview:t];
    NSTextField *s = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 2, width, 18)];
    s.stringValue = sub ?: @"";
    s.font = [SXTheme font:11.2 bold:NO];
    s.textColor = [SXTheme textMuted];
    s.bezeled = NO; s.drawsBackground = NO; s.editable = NO; s.selectable = NO;
    [v addSubview:s];
    return v;
}

@implementation SXNotesPage

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithWidth:width])) [self rebuild];
    return self;
}

- (void)refresh { [self rebuild]; }

- (void)rebuild {
    const CGFloat width = self.contentWidth;
    const CGFloat inner = width - 48;
    for (NSView *v in [self.subviews copy]) [v removeFromSuperview];

    NSView *h = NotePageHeader(@"版本说明", @"王的五笔更新记录", inner);
    h.frame = NSMakeRect(24, 16, inner, 54);
    [self addSubview:h];

    SXStack *stack = [[SXStack alloc] initWithWidth:inner];
    stack.pad = 20;
    stack.card = YES;
    stack.frame = NSMakeRect(24, 78, inner, 10);

    NSArray<NSAttributedString *> *blocks = RenderNoteBlocks(W2NS(WUBI_VERSION_TEXT), inner - 40);
    for (NSUInteger i = 0; i < blocks.count; i++)
        [stack add:TextBlock(blocks[i], inner - 40) gap:(i == 0 ? 0 : 16)];
    CGFloat hh = [stack finish];
    [self addSubview:stack];

    NSRect f = self.frame;
    f.size.height = hh + 98;
    self.frame = f;
}

@end

#pragma mark - 个人说明：作者卡片

// Windows 版「个人说明」页顶部是一张「头像 + 姓名 + 联系方式」的卡片，macOS 版
// 之前只有标题加正文，缺了这张卡。这里补上，头像与 Windows 用同一张图
// （manager/res/about_w.jpg，打包时拷进 Resources）。
@interface SXAuthorCard : NSView
@end

@implementation SXAuthorCard

- (BOOL)isFlipped { return YES; }

- (instancetype)initWithWidth:(CGFloat)width {
    const CGFloat H = 96;
    const CGFloat A = 64;
    if ((self = [super initWithFrame:NSMakeRect(0, 0, width, H)])) {
        self.wantsLayer = YES;
        self.layer.cornerRadius = 12;
        self.layer.backgroundColor = [SXTheme cardSoft].CGColor;
        self.layer.borderWidth = 1;
        self.layer.borderColor = [SXTheme border].CGColor;

        NSImage *img = nil;
        NSString *p = [[NSBundle mainBundle] pathForResource:@"about_w" ofType:@"jpg"];
        if (p) img = [[NSImage alloc] initWithContentsOfFile:p];
        NSImageView *av = [[NSImageView alloc] initWithFrame:NSMakeRect(20, (H - A) / 2, A, A)];
        av.image = img;
        av.imageScaling = NSImageScaleProportionallyUpOrDown;
        av.wantsLayer = YES;
        av.layer.cornerRadius = A / 2;
        av.layer.masksToBounds = YES;
        av.layer.borderWidth = 1;
        av.layer.borderColor = [SXTheme border].CGColor;
        [self addSubview:av];

        const CGFloat tx = 20 + A + 16;
        NSTextField *name = [[NSTextField alloc] initWithFrame:NSMakeRect(tx, 24, width - tx - 20, 24)];
        name.stringValue = @"Wang.";
        name.font = [SXTheme font:17 bold:YES];
        name.textColor = [SXTheme text];
        name.bezeled = NO; name.drawsBackground = NO; name.editable = NO; name.selectable = NO;
        [self addSubview:name];

        NSTextField *line = [[NSTextField alloc] initWithFrame:NSMakeRect(tx, 52, width - tx - 20, 20)];
        line.stringValue = @"独立开发 · whatisnull@icloud.com";
        line.font = [SXTheme font:12 bold:NO];
        line.textColor = [SXTheme textSub];
        line.bezeled = NO; line.drawsBackground = NO; line.editable = NO; line.selectable = NO;
        [self addSubview:line];
    }
    return self;
}

@end

#pragma mark - 个人说明

@implementation SXAboutPage

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithWidth:width])) [self rebuild];
    return self;
}

- (void)refresh { [self rebuild]; }

- (void)rebuild {
    const CGFloat width = self.contentWidth;
    const CGFloat inner = width - 48;
    for (NSView *v in [self.subviews copy]) [v removeFromSuperview];

    NSView *hv = NotePageHeader(@"个人说明", @"关于王的五笔", inner);
    hv.frame = NSMakeRect(24, 16, inner, 54);
    [self addSubview:hv];

    SXStack *stack = [[SXStack alloc] initWithWidth:inner];
    stack.pad = 20;
    stack.card = YES;
    stack.frame = NSMakeRect(24, 78, inner, 10);
    [stack add:[[SXAuthorCard alloc] initWithWidth:inner - 40] gap:0];
    [stack add:TextBlock(RenderNotes(W2NS(WUBI_ABOUT_TEXT_MAC), inner - 40, NO), inner - 40) gap:14];
    CGFloat h = [stack finish];
    [self addSubview:stack];

    NSRect f = self.frame;
    f.size.height = h + 98;
    self.frame = f;
}

@end
