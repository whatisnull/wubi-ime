// 王的五笔设置（macOS）—— 配色、字体与通用绘制组件
// 语义与 Windows 版 manager.cpp 的 UiPalette 对齐：同一套字段名、同一组色值，
// 深浅色由系统外观决定（theme=auto 时跟随系统）。
#pragma once
#import <Cocoa/Cocoa.h>

// 设置程序自身版本（读 Info.plist），用于侧栏与概览页显示
NSString *SXVersionShort(void);

@interface SXTheme : NSObject
@property (class, readonly) BOOL dark;@property (class, readonly) NSColor *bg;          // 窗口底色
@property (class, readonly) NSColor *side;        // 侧栏底色
@property (class, readonly) NSColor *card;        // 卡片
@property (class, readonly) NSColor *cardSoft;    // 次级卡片
@property (class, readonly) NSColor *border;      // 描边
@property (class, readonly) NSColor *text;        // 主文字
@property (class, readonly) NSColor *textSub;     // 次要文字
@property (class, readonly) NSColor *textMuted;   // 更淡
@property (class, readonly) NSColor *accent;      // 主色
@property (class, readonly) NSColor *accentDeep;
@property (class, readonly) NSColor *accentSoft;
@property (class, readonly) NSColor *success;
@property (class, readonly) NSColor *danger;
@property (class, readonly) NSColor *warn;
+ (NSFont *)font:(CGFloat)size bold:(BOOL)bold;
// 设置窗口自身的外观跟随「候选窗配色」：0 跟随系统 / 1 浅色 / 2 深色（与 Windows 版一致）
+ (void)applyWindowTheme:(int)theme;
@end

// 圆角卡片：自带底色与 1px 描边
@interface SXCard : NSView
@property (nonatomic) CGFloat radius;
@property (nonatomic) BOOL soft;      // YES = 次级卡片底色
@end

// 主按钮 / 次按钮：完全自绘，配色跟随主题
@interface SXButton : NSButton
@property (nonatomic) BOOL primary;
@property (nonatomic) BOOL compact;
@end

// 侧栏
@interface SXSidebar : NSView
@property (nonatomic, copy) void (^onSelect)(NSInteger index);
@property (nonatomic) NSInteger selected;
- (void)setItems:(NSArray<NSString *> *)items;
@end
