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
static NSAttributedString *RenderNotes(NSString *raw, CGFloat width, BOOL compactHead) {
    NSMutableAttributedString *out = [[NSMutableAttributedString alloc] init];
    NSMutableParagraphStyle *body = [[NSMutableParagraphStyle alloc] init];
    body.lineSpacing = 3.2;
    body.paragraphSpacing = 6;
    body.lineBreakMode = NSLineBreakByWordWrapping;

    NSMutableParagraphStyle *head = [body mutableCopy];
    head.paragraphSpacingBefore = 14;
    head.paragraphSpacing = 5;

    NSArray<NSString *> *lines = [raw componentsSeparatedByCharactersInSet:
                                   [NSCharacterSet newlineCharacterSet]];
    BOOL firstVersion = YES;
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

static NSTextField *TextBlock(NSAttributedString *attr, CGFloat width) {
    NSTextField *tf = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, width, 10)];
    tf.editable = NO;
    tf.selectable = YES;
    tf.bordered = NO;
    tf.drawsBackground = NO;
    tf.attributedStringValue = attr;
    NSSize sz = [attr boundingRectWithSize:NSMakeSize(width, CGFLOAT_MAX)
                                   options:NSStringDrawingUsesLineFragmentOrigin |
                                           NSStringDrawingUsesFontLeading].size;
    tf.frame = NSMakeRect(0, 0, width, ceil(sz.height) + 4);
    return tf;
}

#pragma mark - 版本说明

@implementation SXNotesPage

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithWidth:width])) {
        const CGFloat inner = width - 48;
        SXStack *stack = [[SXStack alloc] initWithWidth:inner];
        stack.pad = 20;
        stack.card = YES;
        stack.frame = NSMakeRect(24, 24, inner, 10);

        [stack add:TextBlock([[NSAttributedString alloc] initWithString:@"版本说明"
            attributes:@{ NSFontAttributeName: [SXTheme font:15 bold:YES],
                          NSForegroundColorAttributeName: [SXTheme text] }], inner - 40) gap:2];
        [stack add:TextBlock([[NSAttributedString alloc] initWithString:
            [NSString stringWithFormat:@"王的五笔 · 五笔86 输入法　当前版本 v%@", SXVersionShort()]
            attributes:@{ NSFontAttributeName: [SXTheme font:11.5 bold:NO],
                          NSForegroundColorAttributeName: [SXTheme textMuted] }], inner - 40) gap:4];
        [stack add:TextBlock(RenderNotes(W2NS(WUBI_VERSION_TEXT), inner - 40, YES), inner - 40) gap:10];
        CGFloat h = [stack finish];
        [self addSubview:stack];

        NSRect f = self.frame;
        f.size.height = h + 40;
        self.frame = f;
    }
    return self;
}

@end

#pragma mark - 个人说明

@implementation SXAboutPage

- (instancetype)initWithWidth:(CGFloat)width {
    if ((self = [super initWithWidth:width])) {
        const CGFloat inner = width - 48;
        SXStack *stack = [[SXStack alloc] initWithWidth:inner];
        stack.pad = 20;
        stack.card = YES;
        stack.frame = NSMakeRect(24, 24, inner, 10);
        [stack add:TextBlock([[NSAttributedString alloc] initWithString:@"个人说明"
            attributes:@{ NSFontAttributeName: [SXTheme font:15 bold:YES],
                          NSForegroundColorAttributeName: [SXTheme text] }], inner - 40) gap:2];
        [stack add:TextBlock(RenderNotes(W2NS(WUBI_ABOUT_TEXT_MAC), inner - 40, NO), inner - 40) gap:10];
        CGFloat h = [stack finish];
        [self addSubview:stack];

        NSRect f = self.frame;
        f.size.height = h + 40;
        self.frame = f;
    }
    return self;
}

@end
