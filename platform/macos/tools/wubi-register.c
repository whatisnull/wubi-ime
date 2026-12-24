// wubi-register —— 把输入法 bundle 注册进 Text Input Sources
// 安装程序（pkg postinstall）调用，避免用户必须重启才能被系统认到。
// 用法: wubi-register "/Library/Input Methods/WangWubi86.app"
#include <Carbon/Carbon.h>
#include <stdio.h>
#include <unistd.h>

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

    // 顺手把该输入法的父 bundle 标成启用（模式级由系统设置里添加时写入）
    CFArrayRef list = TISCreateInputSourceList(NULL, true);
    if (list) {
        CFIndex n = CFArrayGetCount(list);
        for (CFIndex i = 0; i < n; i++) {
            TISInputSourceRef s = (TISInputSourceRef)CFArrayGetValueAtIndex(list, i);
            CFBooleanRef cap = TISGetInputSourceProperty(s, kTISPropertyInputSourceIsEnableCapable);
            if (cap && CFBooleanGetValue(cap)) {
                TISEnableInputSource(s);
            }
        }
        CFRelease(list);
    }
    return st == noErr ? 0 : 1;
}
