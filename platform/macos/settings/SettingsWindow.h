// 王的五笔设置（macOS）—— 窗口骨架：侧栏 + 内容区 + 页面切换
#import <Cocoa/Cocoa.h>
#import "SXTheme.h"
#import "SettingsPages.h"

extern NSString *const SXAppName;
extern NSString *const SXBrandCN;

@interface SXSettingsController : NSObject

@property (nonatomic, strong, readonly) NSWindow *window;

+ (instancetype)shared;

- (void)showWindow;
- (void)hideWindow;
- (BOOL)isVisible;
- (void)toggleWindow;

// 安装新版本前调用：先关掉自己再拉起安装器，避免安装时目标程序正在运行
- (void)prepareForInstallAndRun:(void (^)(void))launch;

// 供菜单栏与页面调用
- (void)selectPage:(NSInteger)index;

// 按已保存的「候选窗配色」应用整个设置界面的深浅（选浅色→界面浅色，选深色→界面深色，跟随系统→随系统）
- (void)applyUserTheme;

@end
