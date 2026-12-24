#import "SettingsUpdate.h"
#import "SettingsWindow.h"
#include <string>
#include "settings.h"
#include "brand.h"

BOOL SXVersionOlder(NSString *a, NSString *b) {
    if (a.length == 0) return YES;
    if (b.length == 0) return NO;
    NSArray<NSString *> *x = [a componentsSeparatedByString:@"."];
    NSArray<NSString *> *y = [b componentsSeparatedByString:@"."];
    NSUInteger n = MAX(x.count, y.count);
    for (NSUInteger i = 0; i < n; i++) {
        NSInteger xi = i < x.count ? x[i].integerValue : 0;
        NSInteger yi = i < y.count ? y[i].integerValue : 0;
        if (xi != yi) return xi < yi;
    }
    return NO;
}

@interface SXUpdater ()
@property (nonatomic, readwrite) NSString *latestVersion;
@property (nonatomic, readwrite) NSString *packageURL;
@property (nonatomic, readwrite) BOOL checking;
@property (nonatomic, readwrite) BOOL downloading;
@property (nonatomic, strong) NSURLSession *session;
@end

@implementation SXUpdater

+ (instancetype)shared {
    static SXUpdater *s = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        s = [[SXUpdater alloc] init];
        NSURLSessionConfiguration *c = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        c.timeoutIntervalForRequest = 15;
        c.timeoutIntervalForResource = 600;
        c.HTTPAdditionalHeaders = @{ @"User-Agent": @"WangWubi86-Settings" };
        s.session = [NSURLSession sessionWithConfiguration:c];
    });
    return s;
}

- (NSString *)infoURL {
    // 用户可以在 settings.ini 的 [update] appUrl 覆盖；默认走项目固定更新源
    UpdateConfig uc = loadUpdateConfig(userSettingsPath());
    NSString *u = @"";
    if (uc.appUrl.length() > 0) {
        NSString *tmp = [[NSString alloc] initWithBytes:uc.appUrl.data()
                                                 length:uc.appUrl.size() * sizeof(wchar_t)
                                               encoding:NSUTF32LittleEndianStringEncoding];
        if (tmp.length) u = tmp;
    }
    if (u.length == 0) {
        u = [[NSString alloc] initWithBytes:WUBI_APP_UPDATE_URL
                                    length:wcslen(WUBI_APP_UPDATE_URL) * sizeof(wchar_t)
                                  encoding:NSUTF32LittleEndianStringEncoding];
    }
    return u ?: @"";
}

- (void)check:(void (^)(NSError *))done {
    if (self.checking) return;
    NSString *info = [self infoURL];
    NSURL *url = [NSURL URLWithString:info];
    if (url == nil) {
        if (done) done([NSError errorWithDomain:@"sx.update" code:1
                                       userInfo:@{NSLocalizedDescriptionKey: @"更新地址无效"}]);
        return;
    }
    self.checking = YES;
    NSURLSessionDataTask *t = [self.session dataTaskWithURL:url
        completionHandler:^(NSData *data, NSURLResponse *resp, NSError *err) {
            dispatch_async(dispatch_get_main_queue(), ^{
                self.checking = NO;
                if (err) { if (done) done(err); return; }
                if (data.length == 0) {
                    if (done) done([NSError errorWithDomain:@"sx.update" code:2
                                                   userInfo:@{NSLocalizedDescriptionKey: @"更新信息为空"}]);
                    return;
                }
                NSString *text = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
                NSMutableArray<NSString *> *lines = [NSMutableArray array];
                for (NSString *raw in [text componentsSeparatedByCharactersInSet:
                                        [NSCharacterSet newlineCharacterSet]]) {
                    NSString *s = [raw stringByTrimmingCharactersInSet:
                                    [NSCharacterSet whitespaceAndNewlineCharacterSet]];
                    if (s.length) [lines addObject:s];
                }
                if (lines.count == 0) {
                    if (done) done([NSError errorWithDomain:@"sx.update" code:3
                                                   userInfo:@{NSLocalizedDescriptionKey: @"更新信息格式不对"}]);
                    return;
                }
                self.latestVersion = lines[0];

                // 第 3 行是 macOS pkg；只有两行时（旧格式）按命名规则拼一个地址
                NSString *pkg = lines.count >= 3 ? lines[2] : nil;
                if (pkg.length == 0) {
                    pkg = [NSString stringWithFormat:
                        @"https://github.com/whatisnull/wubi-ime/releases/download/v%@/WangWubi86-%@-macos.pkg",
                        self.latestVersion, self.latestVersion];
                }
                self.packageURL = pkg;
                if (done) done(nil);
            });
        }];
    [t resume];
}

- (void)downloadAndInstall:(void (^)(double, NSString *))progress
                completion:(void (^)(NSError *))done {
    if (self.downloading) return;
    if (self.packageURL.length == 0) {
        if (done) done([NSError errorWithDomain:@"sx.update" code:4
                                       userInfo:@{NSLocalizedDescriptionKey: @"还没有可下载的安装包地址"}]);
        return;
    }
    NSURL *url = [NSURL URLWithString:self.packageURL];
    if (url == nil) {
        if (done) done([NSError errorWithDomain:@"sx.update" code:5
                                       userInfo:@{NSLocalizedDescriptionKey: @"下载地址无效"}]);
        return;
    }

    self.downloading = YES;
    if (progress) progress(0.0, @"正在连接…");

    NSURLSessionDownloadTask *t = [self.session downloadTaskWithURL:url
        completionHandler:^(NSURL *location, NSURLResponse *resp, NSError *err) {
            // 网络与磁盘动作都在后台线程，主线程只更新文案与进度
            if (err) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    self.downloading = NO;
                    if (done) done(err);
                });
                return;
            }
            NSFileManager *fm = [NSFileManager defaultManager];
            NSString *name = [NSString stringWithFormat:@"WangWubi86-%@-macos.pkg",
                              self.latestVersion ?: @"latest"];
            NSString *dest = [NSSearchPathForDirectoriesInDomains(NSDownloadsDirectory,
                                    NSUserDomainMask, YES).firstObject
                              stringByAppendingPathComponent:name];
            if ([fm fileExistsAtPath:dest]) [fm removeItemAtPath:dest error:nil];
            NSError *mvErr = nil;
            [fm moveItemAtURL:location toURL:[NSURL fileURLWithPath:dest] error:&mvErr];
            if (mvErr) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    self.downloading = NO;
                    if (done) done(mvErr);
                });
                return;
            }
            NSDictionary *attr = [fm attributesOfItemAtPath:dest error:nil];
            unsigned long long size = [attr fileSize];
            dispatch_async(dispatch_get_main_queue(), ^{
                self.downloading = NO;
                if (size < 100 * 1024) {
                    if (done) done([NSError errorWithDomain:@"sx.update" code:6
                        userInfo:@{NSLocalizedDescriptionKey: @"下载下来的安装包不完整（太小），已中止安装"}]);
                    return;
                }
                if (progress) progress(1.0, @"下载完成，正在打开系统安装器…");
                // 关键：先关掉设置程序再拉起安装器。安装包会替换 /Applications 里的本程序，
                // 自己还开着就会替换失败，用户看到的就是「装完还是老版本」。
                [[SXSettingsController shared] prepareForInstallAndRun:^{
                    [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:dest]];
                    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.2 * NSEC_PER_SEC)),
                                   dispatch_get_main_queue(), ^{
                        [NSApp terminate:nil];
                    });
                }];
                if (done) done(nil);
            });
        }];

    // 进度回调（KVO 更啰嗦，这里用系统的 progress 通知）
    __weak SXUpdater *weakSelf = self;
    __block NSMutableData *ignored = nil; (void)ignored;
    (void)weakSelf;

    NSURLSessionTask *task = t;
    // 用 dispatch_source 定时读取进度，避免 KVO 样板
    __block dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
                                                             dispatch_get_main_queue());
    dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, 200ull * NSEC_PER_MSEC, 100ull * NSEC_PER_MSEC);
    dispatch_source_set_event_handler(timer, ^{
        if (!self.downloading) { dispatch_source_cancel(timer); return; }
        double total = (double)task.countOfBytesExpectedToReceive;
        double got = (double)task.countOfBytesReceived;
        if (total > 0 && progress) {
            progress(got / total, [NSString stringWithFormat:@"正在下载… %.1f MB / %.1f MB",
                                   got / 1048576.0, total / 1048576.0]);
        }
    });
    dispatch_resume(timer);
    [t resume];
}

@end
