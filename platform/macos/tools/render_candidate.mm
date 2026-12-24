// 候选窗离屏渲染 —— 给 README 出「真图」用，不是设计稿。
//
// 候选词来自真实词库查询（InputCore 走一遍按键状态机），绘制走 WubiCandidatePanel
// 的同一套 drawRect 代码，所以截出来的字宽、对齐、配色、页码、徽标都和运行时一致。
//
// 用法：./render_candidate <仓库根目录> <输出目录>
#import <Cocoa/Cocoa.h>

#include <cstdio>
#include <string>
#include <vector>

#include "core.h"
#import "CandidatePanel.h"

static NSString *W2S(const std::wstring &w) {
    if (w.empty()) return @"";
    NSString *s = [[NSString alloc] initWithBytes:w.data()
                                            length:w.size() * sizeof(wchar_t)
                                          encoding:NSUTF32LittleEndianStringEncoding];
    return s ?: @"";
}

static void pressKey(InputCore &core, uint32_t vk, wubi_ipc::KeyReply &out) {
    wubi_ipc::KeyRequest req;
    req.vk   = vk;
    req.mods = 0;

    req.phase = wubi_ipc::PHASE_TEST;
    wubi_ipc::KeyReply test;
    core.handleKey(req, test);

    req.phase = wubi_ipc::PHASE_DOWN;
    core.handleKey(req, out);
}

// 把 view 的当前绘制内容落成 PNG（2x 出图，README 里缩放后仍清晰）
static BOOL savePNG(NSView *view, NSString *path, CGFloat scale) {
    const NSRect b = view.bounds;
    if (NSWidth(b) < 2 || NSHeight(b) < 2) return NO;

    NSData *pdf = [view dataWithPDFInsideRect:b];
    NSImage *img = pdf ? [[NSImage alloc] initWithData:pdf] : nil;
    if (!img) return NO;

    NSBitmapImageRep *rep =
        [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
                                               pixelsWide:(NSInteger)lround(NSWidth(b) * scale)
                                               pixelsHigh:(NSInteger)lround(NSHeight(b) * scale)
                                            bitsPerSample:8
                                          samplesPerPixel:4
                                                 hasAlpha:YES
                                                 isPlanar:NO
                                           colorSpaceName:NSCalibratedRGBColorSpace
                                              bytesPerRow:0
                                             bitsPerPixel:0];
    if (!rep) return NO;

    NSGraphicsContext *ctx = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:ctx];
    [[NSColor clearColor] set];
    NSRectFill(NSMakeRect(0, 0, NSWidth(b) * scale, NSHeight(b) * scale));
    [img drawInRect:NSMakeRect(0, 0, NSWidth(b) * scale, NSHeight(b) * scale)
           fromRect:NSZeroRect
          operation:NSCompositingOperationSourceOver
           fraction:1.0];
    [NSGraphicsContext restoreGraphicsState];

    NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    return png && [png writeToFile:path atomically:YES];
}

// 跑一段按键序列，返回最后一次的 KeyReply
static wubi_ipc::KeyReply typeCode(InputCore &core, const std::vector<uint32_t> &keys) {
    wubi_ipc::KeyReply r;
    for (uint32_t k : keys) pressKey(core, k, r);
    return r;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 3) {
            std::fprintf(stderr, "用法: %s <仓库根目录> <输出目录>\n", argv[0]);
            return 2;
        }
        [NSApplication sharedApplication];

        const std::string root = argv[1];
        NSString *outDir = [NSString stringWithUTF8String:argv[2]];
        [[NSFileManager defaultManager] createDirectoryAtPath:outDir
                                  withIntermediateDirectories:YES
                                                   attributes:nil
                                                        error:nil];

        {
            InputCore probe;
            if (!probe.init(utf8ToWide(root), nullptr)) {
                std::fprintf(stderr, "词库加载失败: %s\n", root.c_str());
                return 1;
            }
            std::printf("词库条目: %zu\n", probe.dictEntries());
        }

        // 场景定义：编码 → 主题 → 字号 → 是否展开
        struct Shot {
            const char *file;
            std::vector<uint32_t> keys;
            NSInteger theme;    // 1=浅色 2=深色
            double scale;
            bool expand;
        };
        const Shot shots[] = {
            {"cand-light.png",     {'V','B','G'},                     1, 1.0, false},  // vbg → 好
            {"cand-light-25.png",  {'A','A','A','A','A','A','A'},     1, 1.0, true },  // 长码 → 多候选展开
            {"cand-dark.png",      {'W','Q','I','Y'},                 2, 1.0, false},  // wqiy → 你
            {"cand-large.png",     {'V','B','G'},                     1, 1.3, false},  // 大字号
        };

        int ok = 0;
        for (const Shot &s : shots) {
            InputCore core;   // 每个场景一份干净状态
            core.init(utf8ToWide(root), nullptr);
            const wubi_ipc::KeyReply r = typeCode(core, s.keys);
            if (!r.showCand || r.candidates.empty()) {
                std::fprintf(stderr, "跳过 %s：引擎没给候选\n", s.file);
                continue;
            }

            NSMutableArray<NSString *> *cands = [NSMutableArray array];
            for (const std::wstring &c : r.candidates) [cands addObject:W2S(c)];

            WubiCandidatePanel *panel = [[WubiCandidatePanel alloc] init];
            [panel setFontScale:s.scale theme:s.theme];
            [panel showForCaret:NSMakeRect(400, 600, 2, 20)
                           code:W2S(r.code)
                     candidates:cands];
            if (s.expand) [panel toggleExpand];
            [panel displayIfNeeded];

            NSString *path = [outDir stringByAppendingPathComponent:
                                 [NSString stringWithUTF8String:s.file]];
            const NSRect f = panel.frame;
            if (savePNG(panel.contentView, path, 2.0)) {
                NSString *codeStr = W2S(r.code);
                std::printf("[OK]   %-18s code=%-6s 候选=%zu  画布=%.0fx%.0f\n",
                            s.file, [codeStr UTF8String], r.candidates.size(),
                            NSWidth(f), NSHeight(f));
                ++ok;
            } else {
                std::fprintf(stderr, "[FAIL] %s\n", s.file);
            }
            [panel hidePanel];
            [panel close];
        }
        std::printf("输出 %d 张到 %s\n", ok, argv[2]);
        return ok > 0 ? 0 : 1;
    }
}
