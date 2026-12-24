#import <Cocoa/Cocoa.h>
#import <Carbon/Carbon.h>

static NSString *gTarget = @"com.whatisnull.inputmethod.WangWubi86.Wubi86";

static void SwitchTo(NSString *want) {
    CFArrayRef arr = TISCreateInputSourceList(NULL, true);
    for (CFIndex i = 0; i < CFArrayGetCount(arr); i++) {
        TISInputSourceRef s = (TISInputSourceRef)CFArrayGetValueAtIndex(arr, i);
        CFStringRef sid = TISGetInputSourceProperty(s, kTISPropertyInputSourceID);
        if (sid && [(__bridge NSString *)sid isEqualToString:want]) {
            OSStatus st = TISSelectInputSource(s);
            printf("[probe] select %s -> %d\n", want.UTF8String, (int)st);
            fflush(stdout);
            break;
        }
    }
    CFRelease(arr);
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc > 1) gTarget = [NSString stringWithUTF8String:argv[1]];
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSRect r = NSMakeRect(60, 60, 360, 110);
        NSWindow *w = [[NSWindow alloc] initWithContentRect:r
            styleMask:(NSWindowStyleMaskTitled|NSWindowStyleMaskClosable)
            backing:NSBackingStoreBuffered defer:NO];
        [w setTitle:@"输入法自检（8秒后自动关闭）"];
        NSTextField *tf = [[NSTextField alloc] initWithFrame:NSMakeRect(20, 50, 320, 26)];
        [tf setPlaceholderString:@"这里是真实输入框"];
        [w.contentView addSubview:tf];
        NSTextField *hint = [[NSTextField alloc] initWithFrame:NSMakeRect(20, 18, 320, 20)];
        [hint setStringValue:@"正在切换到王的五笔…"];
        [hint setBezeled:NO]; [hint setEditable:NO]; [hint setDrawsBackground:NO];
        [hint setSelectable:NO];
        [w.contentView addSubview:hint];
        [w makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        [w makeFirstResponder:tf];

        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.2*NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            SwitchTo(@"com.apple.keylayout.ABC");
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.0*NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                SwitchTo(gTarget);
                printf("[probe] focused=%d keyWindow=%d\n",
                       (int)[w isKeyWindow], (int)[NSApp isActive]);
                fflush(stdout);
            });
        });
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(8.0*NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            printf("[probe] done\n"); fflush(stdout);
            [NSApp terminate:nil];
        });
        [NSApp run];
    }
    return 0;
}
