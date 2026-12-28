// 王的五笔设置（macOS）—— 页面基类与六个页面
#pragma once
#import <Cocoa/Cocoa.h>

// 纵向堆叠容器：flipped，子视图自上而下排列，可画成圆角卡片
@interface SXStack : NSView
@property (nonatomic) CGFloat pad;
@property (nonatomic) BOOL card;
@property (nonatomic) BOOL soft;   // 次级卡片底色（比 card 更淡，与 Windows 版同款）
@property (nonatomic) CGFloat radius;
- (instancetype)initWithWidth:(CGFloat)width;
- (void)add:(NSView *)v gap:(CGFloat)gap;
// 一排并排的控件（按钮并排，不各占一行）
- (void)addRow:(NSArray<NSView *> *)views gap:(CGFloat)gap spacing:(CGFloat)spacing;
- (CGFloat)finish;
// 内容变化后按原有间距重新排布（文本换行导致高度变化时用）
- (void)relayout;
// 清空子视图，回到初始状态（页面重建用）
- (void)reset;
@end

@interface SXPage : NSView
@property (nonatomic, readonly) CGFloat contentWidth;
- (instancetype)initWithWidth:(CGFloat)width;
// 每次切到本页时调用：刷新状态（安装状态、词库统计、更新结果等）
- (void)refresh;
@end

@interface SXOverviewPage : SXPage @end
@interface SXLookPage     : SXPage @end
@interface SXDictPage     : SXPage @end
@interface SXUpdatePage   : SXPage @end
@interface SXNotesPage    : SXPage @end
@interface SXAboutPage    : SXPage @end

// 外观切换后，页面里创建时按旧配色定色的静态元素（页头标题、副标题、固定按钮）按新配色重设并重画
void SXRecolorPage(SXPage *p);

// 在线抓取（串行试镜像；回调在后台线程）——设置程序自检也用它
NSArray<NSString *> *SXPinyinMirrorStrings(void);
void SXFetchAny(NSArray<NSString *> *urls, NSUInteger i,
                void (^done)(NSData *data, NSString *usedURL, NSString *err));
NSArray<NSString *> *SXMirrorStrings(void);

// 页面之间共享的小工具
NSString *SXInstalledIMVersion(void);   // 已安装输入法版本，未安装返回 nil
NSString *SXInputMethodPath(void);      // 输入法安装位置（用户级优先）
NSString *SXDictPathForSettings(void);  // 设置程序读写的那份词库（用户目录优先）
NSInteger SXDictEntryCount(NSString *path, long long *bytesOut);

// 卸载用：以当前用户身份经 cfprefsd 清掉自家（whatisnull）在输入法列表 / 输入历史里的登记，
// 其它输入法（百度五笔等）的条目原样保留。不碰任何文件本体。
void SXCleanOwnInputSourceRegistrations(void);
