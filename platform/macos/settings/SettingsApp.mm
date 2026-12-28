// 王的五笔设置（macOS）—— 程序入口、菜单栏图标、显示/隐藏
#import <Cocoa/Cocoa.h>
#import "SettingsWindow.h"
#import "SettingsPages.h"
#import "SettingsUpdate.h"
#import "SXTheme.h"
#include <string>
#include "sxdic.h"
#include "settings.h"

@interface SXAppDelegate : NSObject <NSApplicationDelegate>
@property (nonatomic, strong) NSStatusItem *statusItem;
@end

@implementation SXAppDelegate

- (void)applicationDidFinishLaunching:(NSNotification *)note {
    [self buildMenu];
    [self buildStatusItem];

    // 自检 / 出图模式：WangWubi86Settings -shot <目录>
    // 不依赖屏幕录制权限，直接把窗口内容离屏渲染成 PNG，用于验证每一页的排版。
    NSArray<NSString *> *args = [[NSProcessInfo processInfo] arguments];
    NSUInteger shotIdx = [args indexOfObject:@"-shot"];
    if (shotIdx != NSNotFound && shotIdx + 1 < args.count) {
        [self renderShotsInto:args[shotIdx + 1]];
        [NSApp terminate:nil];
        return;
    }

    // 主题联动自检：WangWubi86Settings -themecheck <目录>
    // 真按外观设置页上的「深色 / 浅色 / 跟随系统」按钮，逐次截图，核对整个设置界面是否跟着变
    NSUInteger tcIdx = [args indexOfObject:@"-themecheck"];
    if (tcIdx != NSNotFound && tcIdx + 1 < args.count) {
        [self runThemeCheckInto:args[tcIdx + 1]];
        [NSApp terminate:nil];
        return;
    }

    // 命令行自检：-check（联网比对版本）、-dictcheck（在线合并词库）
    // 用来在没有图形交互的情况下验证这两条链路是不是真的通，结果打到 stderr。
    if ([args containsObject:@"-cleanprefs"]) {
        // 与「卸载」按钮后半段同一个函数：只清自家输入源登记，用来在命令行实测
        SXCleanOwnInputSourceRegistrations();
        fprintf(stderr, "cleanprefs: done\n");
        [NSApp terminate:nil];
        return;
    }
    if ([args containsObject:@"-check"]) {
        [self runVersionCheck];
        return;
    }
    if ([args containsObject:@"-dictcheck"]) {
        [self runDictCheck];
        return;
    }

    // 带 -silent 启动时只驻留菜单栏（登录项用），否则直接亮窗口
    BOOL silent = [args containsObject:@"-silent"];
    if (!silent) [[SXSettingsController shared] showWindow];
}

- (NSButton *)themeButtonTag:(NSInteger)tag inView:(NSView *)v {
    if ([v isKindOfClass:[SXButton class]] && v.tag == tag &&
        [NSStringFromSelector(((NSButton *)v).action) isEqualToString:@"pickTheme:"])
        return (NSButton *)v;
    for (NSView *c in v.subviews) {
        NSButton *b = [self themeButtonTag:tag inView:c];
        if (b) return b;
    }
    return nil;
}

- (void)snapshotWindow:(NSWindow *)w to:(NSString *)dir name:(NSString *)name {
    NSView *v = w.contentView;
    [v layoutSubtreeIfNeeded];
    [w displayIfNeeded];
    NSBitmapImageRep *rep = [v bitmapImageRepForCachingDisplayInRect:v.bounds];
    [v cacheDisplayInRect:v.bounds toBitmapImageRep:rep];
    NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    [png writeToFile:[dir stringByAppendingPathComponent:name] atomically:YES];
}

- (void)runThemeCheckInto:(NSString *)dir {
    [[NSFileManager defaultManager] createDirectoryAtPath:dir
                              withIntermediateDirectories:YES attributes:nil error:nil];
    SXSettingsController *c = [SXSettingsController shared];
    [c showWindow];
    [c selectPage:1];

    UiSettings orig = loadUiSettings(userSettingsPath());
    NSArray<NSNumber *> *seq = @[@2, @1, @0];   // 深色、浅色、跟随系统
    NSArray<NSString *> *names = @[@"0-before.png", @"1-after-dark.png",
                                   @"2-after-light.png", @"3-after-auto.png"];
    [self snapshotWindow:c.window to:dir name:names[0]];
    for (NSUInteger i = 0; i < seq.count; i++) {
        NSInteger tag = seq[i].integerValue;
        NSButton *b = [self themeButtonTag:tag inView:c.window.contentView];
        if (b == nil) {
            fprintf(stderr, "themecheck: 找不到配色按钮 tag=%ld\n", (long)tag);
            continue;
        }
        [b performClick:nil];
        UiSettings now = loadUiSettings(userSettingsPath());
        fprintf(stderr, "themecheck: 点击 tag=%ld 后配置 theme=%d\n", (long)tag, now.theme);
        [self snapshotWindow:c.window to:dir name:names[i + 1]];
    }
    saveUiSettings(userSettingsPath(), orig);
    fprintf(stderr, "themecheck: 已还原原配置 theme=%d\n", orig.theme);
}

- (void)runVersionCheck {
    fprintf(stderr, "selfcheck: 本程序版本 %s\n", SXVersionShort().UTF8String);
    __block BOOL finished = NO;
    void (^bail)(void) = ^{
        if (finished) return;
        finished = YES;
        [NSApp terminate:nil];
    };
    [[SXUpdater shared] check:^(NSError *e) {
        if (e) {
            fprintf(stderr, "selfcheck: 检查失败 %s\n", e.localizedDescription.UTF8String);
        } else {
            SXUpdater *u = [SXUpdater shared];
            fprintf(stderr, "selfcheck: 线上版本 %s\n", u.latestVersion.UTF8String ?: "(空)");
            fprintf(stderr, "selfcheck: 安装包地址 %s\n", u.packageURL.UTF8String ?: "(空)");
            fprintf(stderr, "selfcheck: 是否需要更新 %s\n",
                    SXVersionOlder(SXVersionShort(), u.latestVersion) ? "是" : "否");
        }
        bail();
    }];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(30 * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), ^{
        fprintf(stderr, "selfcheck: 超时\n");
        bail();
    });
}

- (void)runDictCheck {
    fprintf(stderr, "selfcheck: 准备在线合并词库\n");
    __block BOOL finished = NO;
    void (^bail)(void) = ^{
        if (finished) return;
        finished = YES;
        [NSApp terminate:nil];
    };
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        __block NSData *payload = nil;
        __block NSString *ferr = nil;
        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        SXFetchAny(SXMirrorStrings(), 0, ^(NSData *d, NSString *u, NSString *e) {
            payload = d; ferr = e;
            if (u) fprintf(stderr, "selfcheck: 命中源 %s\n", u.UTF8String);
            dispatch_semaphore_signal(sem);
        });
        dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
        if (payload == nil) {
            fprintf(stderr, "selfcheck: 词库全部源不可达 %s\n", ferr.UTF8String ?: "");
            dispatch_async(dispatch_get_main_queue(), bail);
            return;
        }
        __block NSData *pyPayload = nil;
        __block NSString *pyErr = nil;
        dispatch_semaphore_t sem2 = dispatch_semaphore_create(0);
        SXFetchAny(SXPinyinMirrorStrings(), 0, ^(NSData *d, NSString *u, NSString *e) {
            pyPayload = d; pyErr = e;
            dispatch_semaphore_signal(sem2);
        });
        dispatch_semaphore_wait(sem2, DISPATCH_TIME_FOREVER);
        if (pyPayload == nil) {
            fprintf(stderr, "selfcheck: 拼音词库源不可达 %s\n", pyErr.UTF8String ?: "");
            dispatch_async(dispatch_get_main_queue(), bail);
            return;
        }
        std::string raw((const char *)payload.bytes, (size_t)payload.length);
        std::string pyRaw((const char *)pyPayload.bytes, (size_t)pyPayload.length);
        SXDictStats st;
        bool changed = false;
        std::wstring err;
        bool ok = sxDictMergeAndSave(raw, pyRaw, st, changed, err);
        fprintf(stderr, "selfcheck: 合并 ok=%d changed=%d 新增=%d 优化=%d 合计=%d err=%s\n",
                ok, changed, st.added, st.upgraded, st.total,
                wideToUtf8(err).c_str());
        fprintf(stderr, "selfcheck: 落盘位置 %s\n", wideToUtf8(sxDictWritablePath()).c_str());
        dispatch_async(dispatch_get_main_queue(), bail);
    });
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(120 * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), ^{
        fprintf(stderr, "selfcheck: 超时\n");
        bail();
    });
}

- (void)renderShotsInto:(NSString *)dir {
    [[NSFileManager defaultManager] createDirectoryAtPath:dir
                              withIntermediateDirectories:YES attributes:nil error:nil];
    SXSettingsController *c = [SXSettingsController shared];
    double tApp = [NSDate timeIntervalSinceReferenceDate] * 1000.0;
    [c showWindow];
    [c.window displayIfNeeded];
    fprintf(stderr, "shot 启动+首窗构建: %.0fms\n",
            [NSDate timeIntervalSinceReferenceDate] * 1000.0 - tApp);

    NSArray<NSString *> *names = @[@"01-overview", @"02-look", @"03-dict",
                                   @"04-update", @"05-notes", @"06-about"];
    for (NSInteger i = 0; i < 6; i++) {
        double t0 = [NSDate timeIntervalSinceReferenceDate] * 1000.0;
        [c selectPage:i];
        double t1 = [NSDate timeIntervalSinceReferenceDate] * 1000.0;
        NSView *v = c.window.contentView;
        [v layoutSubtreeIfNeeded];
        [c.window displayIfNeeded];
        double t2 = [NSDate timeIntervalSinceReferenceDate] * 1000.0;
        NSScrollView *sv = nil;
        for (NSView *sub in c.window.contentView.subviews)
            if ([sub isKindOfClass:[NSScrollView class]]) { sv = (NSScrollView *)sub; break; }
        // 先量「首屏可见区」绘制：这才是用户切到这一页时真金白银等的时间
        NSView *clip = sv.contentView;
        double t5 = [NSDate timeIntervalSinceReferenceDate] * 1000.0;
        NSBitmapImageRep *frep = [clip bitmapImageRepForCachingDisplayInRect:clip.bounds];
        [clip cacheDisplayInRect:clip.bounds toBitmapImageRep:frep];
        double t6 = [NSDate timeIntervalSinceReferenceDate] * 1000.0;
        NSBitmapImageRep *rep = [v bitmapImageRepForCachingDisplayInRect:v.bounds];
        [v cacheDisplayInRect:v.bounds toBitmapImageRep:rep];
        double t3 = [NSDate timeIntervalSinceReferenceDate] * 1000.0;
        NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        double t4 = [NSDate timeIntervalSinceReferenceDate] * 1000.0;
        NSString *path = [dir stringByAppendingPathComponent:
                          [NSString stringWithFormat:@"%@.png", names[(NSUInteger)i]]];
        [png writeToFile:path atomically:YES];
        fprintf(stderr, "shot %s -> %s | 切页=%.0fms 首屏=%.0fms 整页绘制=%.0fms 编码=%.0fms 页高=%.0f\n",
                names[(NSUInteger)i].UTF8String, path.UTF8String,
                t1 - t0, t6 - t5, t3 - t6, t4 - t3, sv.documentView.frame.size.height);
    }

    // 顺带自检「点图标切换显示 / 隐藏」这条逻辑
    BOOL before = [c isVisible];
    [c toggleWindow];
    BOOL afterHide = [c isVisible];
    [c toggleWindow];
    BOOL afterShow = [c isVisible];
    fprintf(stderr, "toggle self-check: before=%d afterToggle=%d afterToggleAgain=%d\n",
            before, afterHide, afterShow);
}


- (void)buildMenu {
    NSMenu *bar = [[NSMenu alloc] init];

    NSMenuItem *appItem = [[NSMenuItem alloc] init];
    [bar addItem:appItem];
    NSMenu *appMenu = [[NSMenu alloc] init];
    [appMenu addItemWithTitle:@"关于王的五笔设置" action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [appMenu addItem:[NSMenuItem separatorItem]];
    NSMenuItem *hide = [[NSMenuItem alloc] initWithTitle:@"隐藏王的五笔设置"
                                                 action:@selector(hide:) keyEquivalent:@"h"];
    [hide setTarget:NSApp];
    [appMenu addItem:hide];
    [appMenu addItem:[NSMenuItem separatorItem]];
    NSMenuItem *quit = [[NSMenuItem alloc] initWithTitle:@"退出王的五笔设置"
                                                  action:@selector(terminate:) keyEquivalent:@"q"];
    [quit setTarget:NSApp];
    [appMenu addItem:quit];
    appItem.submenu = appMenu;

    NSMenuItem *winItem = [[NSMenuItem alloc] init];
    [bar addItem:winItem];
    NSMenu *winMenu = [[NSMenu alloc] initWithTitle:@"窗口"];
    NSMenuItem *show = [[NSMenuItem alloc] initWithTitle:@"显示主窗口"
                                                  action:@selector(showMain:) keyEquivalent:@"0"];
    show.target = self;
    [winMenu addItem:show];
    NSMenuItem *close = [[NSMenuItem alloc] initWithTitle:@"收起主窗口"
                                                   action:@selector(closeMain:) keyEquivalent:@"w"];
    close.target = self;
    [winMenu addItem:close];
    winItem.submenu = winMenu;

    NSApp.mainMenu = bar;
}

- (void)buildStatusItem {
    NSStatusBar *sb = [NSStatusBar systemStatusBar];
    NSStatusItem *item = [sb statusItemWithLength:NSVariableStatusItemLength];
    // 菜单栏用模板单色图：优先用输入法同款矢量 PDF（圆角方块镂空「五」），
    // 系统会按菜单栏深浅色自动着色；位图 menubar.png 是蓝底白字，套模板会压成一块纯白方块，只作兜底。
    NSImage *img = nil;
    NSString *pdfPath = [[NSBundle mainBundle] pathForResource:@"wangwubi" ofType:@"pdf"];
    if (pdfPath) img = [[NSImage alloc] initWithContentsOfFile:pdfPath];
    if (img == nil) {
        NSString *path = [[NSBundle mainBundle] pathForResource:@"menubar" ofType:@"png"];
        if (path) img = [[NSImage alloc] initWithContentsOfFile:path];
    }
    if (img == nil) img = [NSImage imageNamed:NSImageNameActionTemplate];
    img.size = NSMakeSize(18, 18);
    [img setTemplate:YES];
    item.button.image = img;
    item.button.toolTip = @"王的五笔设置：点一下显示，再点一下收起";
    item.button.target = self;
    item.button.action = @selector(toggleFromStatusItem:);
    self.statusItem = item;
}

// 菜单栏图标：显示 / 收起 之间切换（mac 上「点图标切换」的常规位置）
- (void)toggleFromStatusItem:(id)sender {
    [[SXSettingsController shared] toggleWindow];
}

- (void)showMain:(id)sender { [[SXSettingsController shared] showWindow]; }
- (void)closeMain:(id)sender { [[SXSettingsController shared] hideWindow]; }

// 点 Dock 图标：窗口在就前置，不在就亮出来
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)flag {
    if (!flag) [[SXSettingsController shared] showWindow];
    else [[SXSettingsController shared] showWindow];
    return YES;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender {
    return NO;   // 关窗只是收起，菜单栏图标还在
}

@end

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];

        // 单实例：已经有一个在跑就直接把它叫到前面，避免开出第二个窗口
        // （-shot 自检模式不参与，否则宿主机上有实例时会直接退出、不出图）
        NSArray<NSString *> *a0 = [[NSProcessInfo processInfo] arguments];
        BOOL shotMode = [a0 containsObject:@"-shot"] || [a0 containsObject:@"-check"] ||
                        [a0 containsObject:@"-dictcheck"] || [a0 containsObject:@"-themecheck"] ||
                        [a0 containsObject:@"-cleanprefs"];
        NSString *bid = shotMode ? nil : [[NSBundle mainBundle] bundleIdentifier];
        if (bid.length) {
            BOOL other = NO;
            for (NSRunningApplication *r in [NSRunningApplication runningApplicationsWithBundleIdentifier:bid]) {
                if (r.processIdentifier != [NSProcessInfo processInfo].processIdentifier) {
                    other = YES;
                    [r activateWithOptions:NSApplicationActivateIgnoringOtherApps];
                    break;
                }
            }
            if (other) return 0;
        }

        SXAppDelegate *delegate = [[SXAppDelegate alloc] init];
        app.delegate = delegate;
        [app run];
    }
    return 0;
}
