// wubi-register —— 只把「王的五笔」自己注册进输入源列表
// 重要：绝不能遍历系统全部输入源去启用。macOS 里可选输入源有几百个，
// 逐个启用会让安装脚本卡住好几分钟，还会把捷克语、爱沙尼亚语等一大堆
// 键盘布局塞进用户的输入法列表。这里只按 bundle id 取自己那一个。
#include <Carbon/Carbon.h>
#include <stdio.h>
#include <string.h>

#define WUBI_BUNDLE_ID "com.whatisnull.inputmethod.WangWubi86"

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <bundle-path>\n", argv[0]);
        return 2;
    }
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        NULL, (const UInt8 *)argv[1], (CFIndex)strlen(argv[1]), true);
    if (!url) {
        fprintf(stderr, "bad path: %s\n", argv[1]);
        return 3;
    }
    OSStatus st = TISRegisterInputSource(url);
    CFRelease(url);
    printf("TISRegisterInputSource -> %d\n", (int)st);

    // 只取我们自己的输入源（过滤条件限定 bundle id），逐个启用。
    const void *keys[] = { kTISPropertyBundleID };
    const void *vals[] = { CFSTR(WUBI_BUNDLE_ID) };
    CFDictionaryRef filter = CFDictionaryCreate(NULL, keys, vals, 1,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef mine = TISCreateInputSourceList(filter, false);
    CFIndex n = mine ? CFArrayGetCount(mine) : 0;
    int enabled = 0;
    for (CFIndex i = 0; i < n; i++) {
        TISInputSourceRef s = (TISInputSourceRef)CFArrayGetValueAtIndex(mine, i);
        CFBooleanRef cap = TISGetInputSourceProperty(s, kTISPropertyInputSourceIsEnableCapable);
        if (!cap || !CFBooleanGetValue(cap)) continue;
        if (TISEnableInputSource(s) == noErr) enabled++;
    }
    printf("自家输入源 %ld 个，启用 %d 个\n", (long)n, enabled);
    if (mine) CFRelease(mine);
    if (filter) CFRelease(filter);
    return 0;
}
