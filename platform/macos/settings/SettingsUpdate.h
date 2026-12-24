// 王的五笔设置（macOS）—— 软件更新：检查版本、后台下载、交给系统安装器
#pragma once
#import <Cocoa/Cocoa.h>

@interface SXUpdater : NSObject

+ (instancetype)shared;

@property (nonatomic, readonly) NSString *latestVersion;   // 线上版本号（nil = 还没查过）
@property (nonatomic, readonly) NSString *packageURL;      // 对应的 macOS pkg 地址
@property (nonatomic, readonly) BOOL checking;
@property (nonatomic, readonly) BOOL downloading;

// 版本比较：YES = a 比 b 旧
BOOL SXVersionOlder(NSString *a, NSString *b);

// 异步检查；回调回到主线程。error 为 nil 表示成功。
- (void)check:(void (^)(NSError *error))done;

// 后台下载 + 下载完交给系统安装器（会先通知设置程序退出，见 SettingsWindow.h）
- (void)downloadAndInstall:(void (^)(double progress, NSString *status))progress
                completion:(void (^)(NSError *error))done;

@end
