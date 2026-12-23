# -*- coding: utf-8 -*-
"""把 AI 生成的 Logo 原图（assets/ai/wang-wubi-logo-v2.png，2048px）处理成图标资源：
   assets/logo.png（512，透明圆角）、assets/logo_256.png、assets/logo.ico（16~256 多尺寸）、
   assets/logo_preview.png（浅色/深色背景多尺寸预览）。
   图形本身由 AI 图像模型生成，本脚本只做圆角裁切、缩放与打包。
"""
import os
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, "assets")
SRC = os.path.join(ASSETS, "ai", "wang-wubi-logo-v2.png")
RADIUS_RATIO = 0.225  # 圆角半径 / 边长（Win11 风格）


def rounded_mask(size, radius):
    # 4x 超采样让圆角平滑
    k = 4
    big = Image.new("L", (size * k, size * k), 0)
    ImageDraw.Draw(big).rounded_rectangle(
        [0, 0, size * k - 1, size * k - 1], radius=int(radius * k), fill=255)
    return big.resize((size, size), Image.LANCZOS)


def main():
    im = Image.open(SRC).convert("RGB")
    w, h = im.size
    side = min(w, h)
    im = im.crop(((w - side) // 2, (h - side) // 2, (w + side) // 2, (h + side) // 2))
    im = im.convert("RGBA")
    im.putalpha(rounded_mask(side, side * RADIUS_RATIO))

    logo512 = im.resize((512, 512), Image.LANCZOS)
    logo512.save(os.path.join(ASSETS, "logo.png"))
    im.resize((256, 256), Image.LANCZOS).save(os.path.join(ASSETS, "logo_256.png"))

    ico_sizes = [(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (24, 24), (16, 16)]
    im.resize((256, 256), Image.LANCZOS).save(
        os.path.join(ASSETS, "logo.ico"), format="ICO", sizes=ico_sizes)

    # 预览图：浅色条 + 深色条，多尺寸同台展示
    sizes = [160, 96, 64, 48, 32, 24, 16]
    sheet_w, strip_h = 860, 220
    sheet = Image.new("RGB", (sheet_w, strip_h * 2), (244, 247, 251))
    ImageDraw.Draw(sheet).rectangle([0, strip_h, sheet_w, strip_h * 2], fill=(11, 18, 32))
    for row in range(2):
        x = 48
        for s in sizes:
            icon = im.resize((s, s), Image.LANCZOS)
            y = row * strip_h + (strip_h - s) // 2
            sheet.paste(icon, (x, y), icon)
            x += s + 42
    sheet.save(os.path.join(ASSETS, "logo_preview.png"))
    print("logo assets written:", logo512.size, "ico sizes:", ico_sizes)


if __name__ == "__main__":
    main()
