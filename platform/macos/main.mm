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
        IMKServer *server = [[IMKServer alloc] initWithName:connName bundleIdentifier:bundleId];
        if (server == nil) {
            NSLog(@"[WangWubi] IMKServer init failed");
            return 1;
        }
        [[NSApplication sharedApplication] run];
    }
    return 0;
}
