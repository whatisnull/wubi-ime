// 王的五笔 86 —— macOS 输入法进程入口
#import <Cocoa/Cocoa.h>
#import <InputMethodKit/InputMethodKit.h>

int main(int argc, const char *argv[]) {
    (void)argc;
    (void)argv;
    @autoreleasepool {
        NSString *connName = [[NSBundle mainBundle] objectForInfoDictionaryKey:@"InputMethodConnectionName"];
        NSString *bundleId = [[NSBundle mainBundle] bundleIdentifier];
        if (connName == nil || bundleId == nil) {
            NSLog(@"[WangWubi] Info.plist missing InputMethodConnectionName or bundle id");
            return 1;
        }
        // 输入法进程由系统的 imklaunchagent 直接拉起，不走 LaunchServices，
        // 光在 Info.plist 里写 LSUIElement 压不住：Dock 里会多出一个没有窗口的图标。
        // 这里显式降为辅助程序（无 Dock 图标、无菜单栏），候选窗照常能显示。
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];

        IMKServer *server = [[IMKServer alloc] initWithName:connName bundleIdentifier:bundleId];
        if (server == nil) {
            NSLog(@"[WangWubi] IMKServer init failed");
            return 1;
        }
        [app run];
    }
    return 0;
}
