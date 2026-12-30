#pragma once
// macOS 候选窗（Cocoa 自绘）—— 与 Windows 版 CandidateWindow 逐项对齐：
//   每行 5 个等宽槽位、候选一律一格一个绝不跨格、长词按「刚好装得下的整格数」
//   占位（不截断）、折叠 2 行(10 个)/展开 5 行(25 个)、页码 ‹ 1/N › 翻页、
//   序号 1~9/0、「新」徽标、深浅主题、字号倍率、拖顶栏移动、悬停高亮。
//
// 与 Windows 版的差异仅限平台本身：
//   · 坐标：内部统一用「左上原点」的卡片坐标，最后转成 NSWindow 的左下原点 frame
//   · 绘制：CoreText 取代 GDI+ / GDI（度量与绘制用同一个 CTLine，量多少画多少）
#import <Cocoa/Cocoa.h>

NS_ASSUME_NONNULL_BEGIN

@interface WubiCandidatePanel : NSPanel

// 点击候选词（参数为全局候选下标，0 起）
@property (nonatomic, copy, nullable) void (^onPick)(NSInteger globalIndex);

// 外观：fontScale 1.0 标准（0.85~1.6），theme 0=跟随系统 1=浅色 2=深色
- (void)setFontScale:(double)scale theme:(NSInteger)theme;

// 显示候选。caretRect 为光标矩形（屏幕坐标，左下原点，NSTextInputClient 给的那个）。
// 同一编码重复调用保留当前页码与展开状态；编码变了才回到折叠第 1 页。
// 返回 YES 表示「同一编码的刷新」。
- (BOOL)showForCaret:(NSRect)caretRect
                code:(NSString *)code
          candidates:(NSArray<NSString *> *)candidates;

// 异步拿到真实光标位置后，只移动已显示的候选窗（用户手动拖过则不打断）
- (void)updateCaretAnchor:(NSRect)caretRect;

- (void)hidePanel;
- (BOOL)isPanelVisible;

// 键盘交互
- (BOOL)pagePrev;
- (BOOL)pageNext;
- (BOOL)moveSelectionByCol:(NSInteger)dCol row:(NSInteger)dRow;
- (BOOL)toggleExpand;

// 直接指定高亮（新编码时由控制器按引擎给的 selIndex 定位）
- (void)selectIndex:(NSInteger)index;

- (NSInteger)currentIndex;
- (NSInteger)pageStart;
- (NSInteger)itemCount;
- (NSInteger)pageCount;

@end

NS_ASSUME_NONNULL_END
