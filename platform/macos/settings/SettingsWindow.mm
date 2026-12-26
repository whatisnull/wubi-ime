#import "SettingsWindow.h"
#include "settings.h"

NSString *const SXAppName = @"王的五笔设置";
NSString *const SXBrandCN = @"王的五笔";

static const CGFloat kWinW = 800;
static const CGFloat kWinH = 580;
static const CGFloat kSideW = 200;

@interface SXWindow : NSWindow
@end

@implementation SXWindow
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
@end

@interface SXSettingsController () <NSWindowDelegate>
@property (nonatomic, strong) SXWindow *win;
@property (nonatomic, strong) SXSidebar *sidebar;
@property (nonatomic, strong) NSScrollView *scroll;
@property (nonatomic, strong) NSBox *sepLine;
@property (nonatomic, strong) NSMutableArray<SXPage *> *pages;
@property (nonatomic) NSInteger current;
@end

@implementation SXSettingsController

+ (instancetype)shared {
    static SXSettingsController *s = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ s = [[SXSettingsController alloc] init]; });
    return s;
}

- (instancetype)init {
    if ((self = [super init])) {
        _pages = [NSMutableArray array];
        [self buildWindow];
        // 打开时即按用户选过的配色定下界面深浅（上次选了浅色/深色，本次打开也保持一致）
        [self applyUserTheme];
        // 系统深浅色切换时要整体重画：主题色是固定 RGB（不是动态系统色），
        // 不重画的话窗口、侧栏、候选窗预览都会停在旧配色上。
        [[NSDistributedNotificationCenter defaultCenter]
            addObserver:self
               selector:@selector(systemAppearanceChanged:)
                   name:@"AppleInterfaceThemeChangedNotification"
                 object:nil];
    }
    return self;
}

- (void)applyUserTheme {
    UiSettings st = loadUiSettings(userSettingsPath());
    [SXTheme applyWindowTheme:st.theme];
    [self refreshForAppearance];
}

// 外观变化后的整体重画：窗口、侧栏、分隔线、所有已建页面、候选窗预览
- (void)refreshForAppearance {
    NSPoint keep = self.scroll.contentView.bounds.origin;
    self.win.backgroundColor = [SXTheme bg];
    self.win.contentView.wantsLayer = YES;
    self.win.contentView.layer.backgroundColor = [SXTheme bg].CGColor;
    self.sepLine.fillColor = [SXTheme border];
    [self.sidebar setNeedsDisplay:YES];
    for (SXPage *p in self.pages) { [p refresh]; SXRecolorPage(p); }
    [self selectPage:self.current];
    SXRecolorPage(self.scroll.documentView);
    // 重建会回到页顶，这里把用户原来盯的位置还回去
    [self.scroll.contentView scrollToPoint:keep];
    [self.scroll reflectScrolledClipView:self.scroll.contentView];
}

- (void)systemAppearanceChanged:(NSNotification *)note {
    // 该通知可能从非主线程发出，先回主线程再动界面
    dispatch_async(dispatch_get_main_queue(), ^{
        [self refreshForAppearance];
    });
}

- (void)buildWindow {
    NSRect frame = NSMakeRect(0, 0, kWinW, kWinH);
    NSWindowStyleMask mask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                             NSWindowStyleMaskMiniaturizable;
    SXWindow *w = [[SXWindow alloc] initWithContentRect:frame
                                             styleMask:mask
                                               backing:NSBackingStoreBuffered
                                                 defer:NO];
    w.title = SXAppName;
    w.releasedWhenClosed = NO;
    w.delegate = self;
    w.backgroundColor = [SXTheme bg];
    [w center];

    NSView *root = [[NSView alloc] initWithFrame:frame];
    root.wantsLayer = YES;
    root.layer.backgroundColor = [SXTheme bg].CGColor;
    w.contentView = root;

    SXSidebar *side = [[SXSidebar alloc] initWithFrame:NSMakeRect(0, 0, kSideW, kWinH)];
    [side setItems:@[@"概览", @"外观设置", @"词库更新", @"软件更新", @"版本说明", @"个人说明"]];
    __weak SXSettingsController *weakSelf = self;
    side.onSelect = ^(NSInteger i) { [weakSelf selectPage:i]; };
    [root addSubview:side];

    NSScrollView *sv = [[NSScrollView alloc] initWithFrame:NSMakeRect(kSideW, 0, kWinW - kSideW, kWinH)];
    sv.hasVerticalScroller = YES;
    sv.hasHorizontalScroller = NO;
    sv.drawsBackground = NO;
    sv.autohidesScrollers = YES;
    sv.borderType = NSNoBorder;
    [root addSubview:sv];

    // 侧栏右侧分隔线
    NSBox *line = [[NSBox alloc] initWithFrame:NSMakeRect(kSideW - 0.5, 0, 1, kWinH)];
    line.boxType = NSBoxCustom;
    line.borderType = NSNoBorder;
    line.fillColor = [SXTheme border];
    [root addSubview:line];

    _win = w;
    _sidebar = side;
    _scroll = sv;
    _sepLine = line;
    [self selectPage:0];
}

- (NSWindow *)window { return _win; }

- (CGFloat)pageWidth { return kWinW - kSideW; }

- (SXPage *)pageAt:(NSInteger)index {
    while ((NSInteger)_pages.count <= index) {
        NSInteger i = (NSInteger)_pages.count;
        CGFloat w = [self pageWidth];
        SXPage *p = nil;
        switch (i) {
            case 0: p = [[SXOverviewPage alloc] initWithWidth:w]; break;
            case 1: p = [[SXLookPage alloc] initWithWidth:w]; break;
            case 2: p = [[SXDictPage alloc] initWithWidth:w]; break;
            case 3: p = [[SXUpdatePage alloc] initWithWidth:w]; break;
            case 4: p = [[SXNotesPage alloc] initWithWidth:w]; break;
            default: p = [[SXAboutPage alloc] initWithWidth:w]; break;
        }
        [_pages addObject:p];
    }
    return _pages[(NSUInteger)index];
}

- (void)selectPage:(NSInteger)index {
    if (index < 0 || index > 5) return;
    _current = index;
    _sidebar.selected = index;
    [_sidebar setNeedsDisplay:YES];

    SXPage *p = [self pageAt:index];
    [p refresh];
    CGFloat w = [self pageWidth];
    CGFloat h = MAX(p.frame.size.height, kWinH - 40);
    p.frame = NSMakeRect(0, 0, w, h);
    _scroll.documentView = p;
    [_scroll.contentView scrollToPoint:NSZeroPoint];
    [_scroll reflectScrolledClipView:_scroll.contentView];
    [_win makeFirstResponder:p];
}

- (void)showWindow {
    [_win makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    [self selectPage:_current];
}

- (void)hideWindow {
    [_win orderOut:nil];
}

- (BOOL)isVisible { return _win.isVisible; }

- (void)toggleWindow {
    // 菜单栏图标的语义就是「点一下显示、再点一下收起」：
    // 只看窗口是否在屏幕上，不看是不是当前活动窗口——否则窗口被别的窗口挡住时
    // 点了没反应，用户会以为坏了。
    if (_win.isVisible) [self hideWindow];
    else [self showWindow];
}

- (void)prepareForInstallAndRun:(void (^)(void))launch {
    // 安装包会替换 /Applications 里的本程序与输入法本体；先把自己收起来再交给系统安装器
    [self hideWindow];
    [self.window orderOut:nil];
    if (launch) launch();
}

#pragma mark - NSWindowDelegate

- (BOOL)windowShouldClose:(NSWindow *)sender {
    // 关闭 = 收起窗口，程序留在 Dock 上，点图标再回来
    [sender orderOut:nil];
    return NO;
}

@end
