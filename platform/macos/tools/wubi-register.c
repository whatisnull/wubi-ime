// wubi-register —— 只把「王的五笔」自己注册进输入源列表
// 重要：绝不能遍历系统全部输入源去启用。macOS 里可选输入源有几百个，
// 逐个启用会让安装脚本卡住好几分钟，还会把捷克语、爱沙尼亚语等一大堆
// 键盘布局塞进用户的输入法列表。这里只按 bundle id 取自己那一个。
#include <Carbon/Carbon.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define WUBI_BUNDLE_ID "com.whatisnull.inputmethod.WangWubi86"


// 只取自家输入源（限定 bundle id，绝不碰其它输入法）
static CFArrayRef copyOwnInputSources(void) {
    const void *keys[] = { kTISPropertyBundleID };
    const void *vals[] = { CFSTR(WUBI_BUNDLE_ID) };
    CFDictionaryRef filter = CFDictionaryCreate(NULL, keys, vals, 1,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef mine = TISCreateInputSourceList(filter, true);
    CFRelease(filter);
    return mine;
}

// --deactivate：卸载前先切到一个系统自带键盘布局（优先 ABC），再停用自家输入源。
// 顺序很重要：先切换，系统会通知所有 App 正常结束当前输入法会话（微信等不会被硬断），
// 再停用，菜单栏/切换器会收到系统通知自动刷新，无需强杀 imklaunchagent 或菜单代理。
static int deactivateOwnSources(void) {
    CFArrayRef mine = copyOwnInputSources();
    CFIndex n = mine ? CFArrayGetCount(mine) : 0;
    if (n == 0) {
        printf("自家输入源 0 个\n");
        if (mine) CFRelease(mine);
        return 0;
    }

    TISInputSourceRef fallback = NULL;
    // 1) 优先 ABC
    {
        const void *k[] = { kTISPropertyInputSourceID };
        const void *v[] = { CFSTR("com.apple.keylayout.ABC") };
        CFDictionaryRef f = CFDictionaryCreate(NULL, k, v, 1,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFArrayRef a = TISCreateInputSourceList(f, false);
        CFRelease(f);
        if (a && CFArrayGetCount(a) > 0)
            fallback = (TISInputSourceRef)CFRetain(CFArrayGetValueAtIndex(a, 0));
        if (a) CFRelease(a);
    }
    // 2) 退而求其次：任何已启用、非自家的系统键盘布局
    if (!fallback) {
        CFArrayRef all = TISCreateInputSourceList(NULL, false);
        for (CFIndex i = 0; all && i < CFArrayGetCount(all); i++) {
            TISInputSourceRef s = (TISInputSourceRef)CFArrayGetValueAtIndex(all, i);
            CFStringRef bid = TISGetInputSourceProperty(s, kTISPropertyBundleID);
            if (bid && CFStringFind(bid, CFSTR("whatisnull"), 0).location != kCFNotFound) continue;
            CFBooleanRef sel = TISGetInputSourceProperty(s, kTISPropertyInputSourceIsSelectCapable);
            if (sel && !CFBooleanGetValue(sel)) continue;
            CFStringRef type = TISGetInputSourceProperty(s, kTISPropertyInputSourceType);
            if (type && CFStringCompare(type, kTISTypeKeyboardLayout, 0) == kCFCompareEqualTo) {
                fallback = (TISInputSourceRef)CFRetain(s);
                break;
            }
        }
        if (all) CFRelease(all);
    }
    if (fallback) {
        OSStatus st = TISSelectInputSource(fallback);
        printf("切换离开王五笔 -> %d\n", (int)st);
        CFRelease(fallback);
    } else {
        printf("未找到可切换的系统键盘布局\n");
    }

    int disabled = 0;
    for (CFIndex i = 0; i < n; i++) {
        TISInputSourceRef s = (TISInputSourceRef)CFArrayGetValueAtIndex(mine, i);
        if (TISDisableInputSource(s) == noErr) disabled++;
    }
    printf("停用自家输入源 %d/%ld 个\n", disabled, (long)n);
    if (mine) CFRelease(mine);
    return 0;
}

// --is-enabled：查询自家输入源当前是否已被用户加入键盘输入源列表（已启用）。
// 仅用于安装脚本判断升级时要不要预热启动新版；不修改任何配置。
static int isEnabled(void) {
    const void *keys[] = { kTISPropertyBundleID };
    const void *vals[] = { CFSTR(WUBI_BUNDLE_ID) };
    CFDictionaryRef filter = CFDictionaryCreate(NULL, keys, vals, 1,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef enabled = TISCreateInputSourceList(filter, false);
    CFRelease(filter);
    CFIndex n = enabled ? CFArrayGetCount(enabled) : 0;
    if (enabled) CFRelease(enabled);
    return n > 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--deactivate") == 0) {
        return deactivateOwnSources();
    }
    if (argc >= 2 && strcmp(argv[1], "--is-enabled") == 0) {
        return isEnabled();
    }
    if (argc < 2) {
        fprintf(stderr, "usage: %s <bundle-path> | --deactivate | --is-enabled\n", argv[0]);
        return 2;
    }
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        NULL, (const UInt8 *)argv[1], (CFIndex)strlen(argv[1]), true);
    if (!url) {
        fprintf(stderr, "bad path: %s\n", argv[1]);
        return 3;
    }
    // 只做「登记」：让系统知道 /Library/Input Methods 里有这个输入法（这样用户在
    // 系统设置 → 键盘 → 输入源 → + 里能找到并手动添加；升级时也靠它刷新登记，
    // 新版才能按新包生效）。绝不在这里调用 TISEnableInputSource，也不写
    // AppleEnabledThirdPartyInputSources —— 是否把输入法加进键盘列表完全由用户
    // 自己在系统设置里决定，装完不替用户改输入法配置。
    OSStatus st = TISRegisterInputSource(url);
    CFRelease(url);
    printf("TISRegisterInputSource -> %d\n", (int)st);

    // 只统计登记结果（最多等 5 秒），不启用。
    const void *keys[] = { kTISPropertyBundleID };
    const void *vals[] = { CFSTR(WUBI_BUNDLE_ID) };
    CFDictionaryRef filter = CFDictionaryCreate(NULL, keys, vals, 1,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef mine = NULL;
    for (int t = 0; t < 25; t++) {
        mine = TISCreateInputSourceList(filter, true);
        if (mine && CFArrayGetCount(mine) > 0) break;
        if (mine) { CFRelease(mine); mine = NULL; }
        usleep(200000);
    }
    CFIndex n = mine ? CFArrayGetCount(mine) : 0;
    printf("已登记输入源 %ld 个（不自动启用，请在键盘设置里手动添加）\n", (long)n);
    if (mine) CFRelease(mine);
    if (filter) CFRelease(filter);
    return n > 0 ? 0 : 1;
}
