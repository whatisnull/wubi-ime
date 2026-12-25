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
        // 这里**不要**调用 setActivationPolicy：
        // 1.7.48 为了让输入法不出现在 Dock 上，曾把进程显式降为 Accessory，
        // 结果输入法进程被系统拉起后无法正常挂上输入法栈，切换过去打不出字。
        // 输入法进程的可见性由 Info.plist 的 LSUIElement 控制，代码里别再插手。
        IMKServer *server = [[IMKServer alloc] initWithName:connName bundleIdentifier:bundleId];
        if (server == nil) {
            NSLog(@"[WangWubi] IMKServer init failed");
            return 1;
        }
        [[NSApplication sharedApplication] run];
    }
    return 0;
}
