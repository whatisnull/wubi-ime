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

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--deactivate") == 0) {
        return deactivateOwnSources();
    }
    if (argc < 2) {
        fprintf(stderr, "usage: %s <bundle-path> | --deactivate\n", argv[0]);
        return 2;
    }
    // 只取我们自己的输入源（过滤条件限定 bundle id），逐个启用。
    // 第二个参数必须是 true：false 表示「只要当前已启用的」，那正好是我们想要的
    // 结果的补集，永远查不到自己（1.7.43 的日志里就是「自家输入源 0 个」）。
    const void *keys[] = { kTISPropertyBundleID };
    const void *vals[] = { CFSTR(WUBI_BUNDLE_ID) };
    CFDictionaryRef filter = CFDictionaryCreate(NULL, keys, vals, 1,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    // 已登记过（覆盖安装/升级）时不再调 TISRegisterInputSource：
    // 这个系统调用在 macOS 新版本上会顺带把系统设置窗口拉到前台，抢走用户正在用的
    // 应用的焦点，升级时完全没必要。只有首次安装、系统里还没有我们时才登记。
    CFArrayRef mine = TISCreateInputSourceList(filter, true);
    if (mine && CFArrayGetCount(mine) > 0) {
        printf("输入源已登记，跳过重复登记（%ld 个）\n", (long)CFArrayGetCount(mine));
    } else {
        if (mine) { CFRelease(mine); mine = NULL; }
        CFURLRef url = CFURLCreateFromFileSystemRepresentation(
            NULL, (const UInt8 *)argv[1], (CFIndex)strlen(argv[1]), true);
        if (!url) {
            fprintf(stderr, "bad path: %s\n", argv[1]);
            CFRelease(filter);
            return 3;
        }
        OSStatus st = TISRegisterInputSource(url);
        CFRelease(url);
        printf("TISRegisterInputSource -> %d\n", (int)st);

        // 刚注册完系统不一定立刻枚举得到，最多等 5 秒。
        for (int t = 0; t < 25; t++) {
            mine = TISCreateInputSourceList(filter, true);
            if (mine && CFArrayGetCount(mine) > 0) break;
            if (mine) { CFRelease(mine); mine = NULL; }
            usleep(200000);
        }
    }
    CFIndex n = mine ? CFArrayGetCount(mine) : 0;
    int enabled = 0;
    for (CFIndex i = 0; i < n; i++) {
        TISInputSourceRef s = (TISInputSourceRef)CFArrayGetValueAtIndex(mine, i);
        CFBooleanRef cap = TISGetInputSourceProperty(s, kTISPropertyInputSourceIsEnableCapable);
        if (!cap || !CFBooleanGetValue(cap)) continue;
        if (TISEnableInputSource(s) == noErr) enabled++;
    }
    printf("自家输入源 %ld 个，启用 %d 个\n", (long)n, enabled);

    // 关键一步：第三方输入法必须登记到 ~/Library/Preferences/com.apple.inputsources.plist
    // 的 AppleEnabledThirdPartyInputSources 里（与百度五笔同格式的两条：一条 Keyboard
    // Input Method、一条 Input Mode）。只调 TISEnableInputSource 是运行时状态，重启就没了，
    // 而且系统设置里能看到、菜单栏里却不出现、TISSelectInputSource 还返回 -50。
    // 必须走 CFPreferences（即 cfprefsd）来写：直接改 plist 文件会被 cfprefsd 的内存值回滚。
    CFStringRef app = CFSTR("com.apple.inputsources");
    CFStringRef key = CFSTR("AppleEnabledThirdPartyInputSources");
    CFMutableArrayRef arr = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    CFArrayRef cur = CFPreferencesCopyAppValue(key, app);
    CFIndex curN = cur ? CFArrayGetCount(cur) : 0;
    for (CFIndex i = 0; i < curN; i++) {
        CFDictionaryRef d = (CFDictionaryRef)CFArrayGetValueAtIndex(cur, i);
        CFStringRef bid = CFDictionaryGetValue(d, CFSTR("Bundle ID"));
        // 保留其它输入法（百度等），只丢掉自家旧条目，避免重复堆积
        if (bid && CFStringFind(bid, CFSTR("whatisnull"), 0).location != kCFNotFound) continue;
        CFArrayAppendValue(arr, d);
    }
    if (cur) CFRelease(cur);

    const void *k1[] = { CFSTR("Bundle ID"), CFSTR("InputSourceKind") };
    const void *v1[] = { CFSTR(WUBI_BUNDLE_ID), CFSTR("Keyboard Input Method") };
    CFDictionaryRef d1 = CFDictionaryCreate(NULL, k1, v1, 2,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void *k2[] = { CFSTR("Bundle ID"), CFSTR("Input Mode"), CFSTR("InputSourceKind") };
    const void *v2[] = { CFSTR(WUBI_BUNDLE_ID), CFSTR(WUBI_BUNDLE_ID ".Wubi86"), CFSTR("Input Mode") };
    CFDictionaryRef d2 = CFDictionaryCreate(NULL, k2, v2, 3,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayAppendValue(arr, d1);
    CFArrayAppendValue(arr, d2);

    CFPreferencesSetAppValue(key, arr, app);
    Boolean synced = CFPreferencesAppSynchronize(app);
    printf("登记第三方输入源 -> %s，共 %ld 条\n",
           synced ? "ok" : "failed", (long)CFArrayGetCount(arr));
    CFRelease(d1); CFRelease(d2); CFRelease(arr);

    // 主动广播「已启用输入源列表已变化」：菜单栏输入法列表和 Ctrl+Space 切换器
    // 收到系统通知后自己刷新，不需要杀掉重启任何系统代理（杀代理会破坏当前会话，
    // 表现为装完切不过去、必须注销重登）。
    CFNotificationCenterPostNotification(
        CFNotificationCenterGetDistributedCenter(),
        kTISNotifyEnabledKeyboardInputSourcesChanged, NULL, NULL, true);

    if (mine) CFRelease(mine);
    if (filter) CFRelease(filter);
    return 0;
}
