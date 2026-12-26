// 王的五笔 —— macOS 图标资源生成器（矢量绘制，各尺寸单独渲染，不靠缩放大图，保证小尺寸也清晰）
//
// 用法：swift platform/macos/tools/gen_icons.swift platform/macos/assets
//
// 产物：
//   AppIcon.icns      应用图标（Dock / 访达 / 系统设置）
//   palette.png       输入法切换器（Ctrl+Space）里显示的 128px 图标
//   menubar.png       菜单栏 / 输入法列表图标 16px
//   menubar@2x.png    同上的 2x 版 32px

import Cocoa
import CoreGraphics
import CoreText

let outDir = CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "platform/macos/assets"

func color(_ hex: UInt32, _ a: CGFloat = 1) -> CGColor {
    CGColor(srgbRed: CGFloat((hex >> 16) & 0xFF) / 255,
            green: CGFloat((hex >> 8) & 0xFF) / 255,
            blue: CGFloat(hex & 0xFF) / 255, alpha: a)
}

// 画一颗图标：蓝色圆角方块 + 白色「五」
// margin：四周留白比例；glyphRatio：「五」字高占方块的比例
func renderIcon(px: Int, margin: CGFloat, glyphRatio: CGFloat) -> CGImage {
    let S = CGFloat(px)
    let ctx = CGContext(data: nil, width: px, height: px, bitsPerComponent: 8, bytesPerRow: 0,
                        space: CGColorSpace(name: CGColorSpace.sRGB)!,
                        bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    ctx.interpolationQuality = .high
    ctx.setShouldAntialias(true)
    ctx.setAllowsAntialiasing(true)

    let m = S * margin
    let body = CGRect(x: m, y: m, width: S - m * 2, height: S - m * 2)
    let radius = body.width * 0.225
    let path = CGPath(roundedRect: body, cornerWidth: radius, cornerHeight: radius, transform: nil)

    // 主体：自上而下的蓝色渐变（上亮下深，和设置界面的主色同一套蓝）
    ctx.saveGState()
    ctx.addPath(path)
    ctx.clip()
    let grad = CGGradient(colorsSpace: CGColorSpace(name: CGColorSpace.sRGB)!,
                          colors: [color(0x4C93FF), color(0x2563EB), color(0x1A48C8)] as CFArray,
                          locations: [0.0, 0.55, 1.0])!
    ctx.drawLinearGradient(grad, start: CGPoint(x: 0, y: body.maxY),
                           end: CGPoint(x: 0, y: body.minY), options: [])
    ctx.restoreGState()

    // 描一圈很淡的内高光，边缘更利落
    ctx.saveGState()
    ctx.addPath(path)
    ctx.setStrokeColor(color(0xFFFFFF, 0.28))
    ctx.setLineWidth(max(0.5, S * 0.012))
    ctx.strokePath()
    ctx.restoreGState()

    // 白色「五」：用干字体的字形轮廓居中绘制（按字形实际边界对齐，不靠行高估算）
    let fontSize = body.height * glyphRatio
    let font = NSFont(name: "PingFangSC-Semibold", size: fontSize)
        ?? NSFont.systemFont(ofSize: fontSize, weight: .semibold)
    let attr = NSAttributedString(string: "五", attributes: [
        .font: font,
        .foregroundColor: NSColor.white
    ])
    let line = CTLineCreateWithAttributedString(attr)
    let bounds = CTLineGetBoundsWithOptions(line, .useGlyphPathBounds)

    // 大尺寸加一点底部投影，小尺寸不加（会糊）
    ctx.saveGState()
    if px >= 128 {
        ctx.setShadow(offset: CGSize(width: 0, height: -S * 0.006),
                      blur: S * 0.02, color: color(0x0B2A6E, 0.35))
    }
    ctx.textPosition = CGPoint(x: body.midX - bounds.midX, y: body.midY - bounds.midY)
    CTLineDraw(line, ctx)
    ctx.restoreGState()

    return ctx.makeImage()!
}

func pngData(_ img: CGImage) -> Data {
    let rep = NSBitmapImageRep(cgImage: img)
    return rep.representation(using: .png, properties: [:])!
}

func write(_ img: CGImage, _ path: String) {
    try! pngData(img).write(to: URL(fileURLWithPath: path))
}

let fm = FileManager.default
try? fm.createDirectory(atPath: outDir, withIntermediateDirectories: true)

// 1) 应用图标：按 macOS 图标网格留白，打包成 .icns
let iconset = outDir + "/AppIcon.iconset"
try? fm.removeItem(atPath: iconset)
try! fm.createDirectory(atPath: iconset, withIntermediateDirectories: true)
let appEntries: [(String, Int)] = [
    ("icon_16x16.png", 16), ("icon_16x16@2x.png", 32),
    ("icon_32x32.png", 32), ("icon_32x32@2x.png", 64),
    ("icon_128x128.png", 128), ("icon_128x128@2x.png", 256),
    ("icon_256x256.png", 256), ("icon_256x256@2x.png", 512),
    ("icon_512x512.png", 512), ("icon_512x512@2x.png", 1024),
]
for (name, px) in appEntries {
    let ratio: CGFloat = px <= 32 ? 0.62 : 0.58
    write(renderIcon(px: px, margin: 0.095, glyphRatio: ratio), iconset + "/" + name)
}
let task = Process()
task.executableURL = URL(fileURLWithPath: "/usr/bin/iconutil")
task.arguments = ["-c", "icns", iconset, "-o", outDir + "/AppIcon.icns"]
try! task.run()
task.waitUntilExit()
try? fm.removeItem(atPath: iconset)

// 2) 输入法切换器（Ctrl+Space）里显示的图标：128px，带一点圆角方块留边
write(renderIcon(px: 128, margin: 0.03, glyphRatio: 0.60), outDir + "/palette.png")

// 3) 菜单栏图标：16 / 32 各自单独渲染
write(renderIcon(px: 16, margin: 0.01, glyphRatio: 0.66), outDir + "/menubar.png")
write(renderIcon(px: 32, margin: 0.01, glyphRatio: 0.64), outDir + "/menubar@2x.png")

// 4) 系统输入源图标（菜单栏 / Ctrl+Space 切换器 / 输入法列表共用）：16pt 矢量 PDF。
//    纯黑圆角方块 + 镂空「五」，系统按模板着色（像百度五笔那样），任意尺寸都锐利。
//    注意：PNG 的 palette.png 在 macOS 26 的切换器里不生效，系统仍拿 16px 菜单栏位图去放大，故走 PDF。
func writeTemplatePDF(_ path: String) {
    var box = CGRect(x: 0, y: 0, width: 16, height: 16)
    let consumer = CGDataConsumer(url: URL(fileURLWithPath: path) as CFURL)!
    let info = [kCGPDFContextTitle as String: "WangWubi86 icon"] as CFDictionary
    guard let ctx = CGContext(consumer: consumer, mediaBox: &box, info) else { fatalError("PDF context failed") }
    ctx.beginPDFPage(nil)

    let body = box.insetBy(dx: 0.5, dy: 0.5)
    let radius = body.width * 0.225
    let shape = CGMutablePath()
    shape.addRoundedRect(in: body, cornerWidth: radius, cornerHeight: radius)

    let font = CTFontCreateWithName("PingFangSC-Semibold" as CFString, 12, nil)
    var chars: [UniChar] = Array("五".utf16)
    var glyphs = [CGGlyph](repeating: 0, count: chars.count)
    if CTFontGetGlyphsForCharacters(font, &chars, &glyphs, chars.count),
       let gp = CTFontCreatePathForGlyph(font, glyphs[0], nil) {
        let b = gp.boundingBoxOfPath
        let s = (body.height * 0.62) / b.height
        var t = CGAffineTransform(a: s, b: 0, c: 0, d: s,
                                  tx: body.midX - b.midX * s,
                                  ty: body.midY - b.midY * s)
        if let scaled = gp.copy(using: &t) { shape.addPath(scaled) }
    }
    ctx.addPath(shape)
    ctx.setFillColor(CGColor(gray: 0, alpha: 1))
    ctx.fillPath(using: .evenOdd)
    ctx.endPDFPage()
    ctx.closePDF()
}
writeTemplatePDF(outDir + "/wangwubi.pdf")

print("icons written to \(outDir)")