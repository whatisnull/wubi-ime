#!/bin/bash
# 王的五笔 86 —— macOS 构建脚本（完整版）
# 只依赖 Xcode Command Line Tools，不需要完整 Xcode。
# 产物：dist/WangWubi86.inputmethod
#
# 说明：src/ 里的词库/排序/学习/按键状态机是跨平台的，通过 compat/ 垫片
# 原样编译；Windows 专用部分（TSF 壳、GDI+ 候选窗、安装程序）不参与构建。
set -euo pipefail

cd "$(dirname "$0")/../.."
ROOT="$(pwd)"
APP_NAME="WangWubi86"
BUNDLE="dist/${APP_NAME}.app"
SRC="platform/macos"
COMPAT="${SRC}/compat"

# 默认出通用二进制：同一份包在 Intel 与 Apple Silicon 上都是原生运行，用户不用挑包。
# 与搜狗/百度的分发方式一致。只想出单架构时覆盖，例如 WUBI_ARCHS="arm64" ./build.sh
ARCHS="${WUBI_ARCHS:-x86_64 arm64}"
ARCH_FLAGS=""
for _a in $ARCHS; do ARCH_FLAGS="$ARCH_FLAGS -arch $_a"; done
echo "== 构建目录: $ROOT"
echo "== 目标架构: $ARCHS"

rm -rf "$BUNDLE"
mkdir -p "$BUNDLE/Contents/MacOS" "$BUNDLE/Contents/Resources/data"

cp "$SRC/Info.plist" "$BUNDLE/Contents/Info.plist"
# Info.plist 必须可读：权限变成 600 时系统读不到，图标会退回占位图、输入法也可能加载不上
chmod 644 "$BUNDLE/Contents/Info.plist"
printf 'IMK????' > "$BUNDLE/Contents/PkgInfo"

# 词库随包分发；首次加载会生成 .cache 到用户目录，之后启动只要百来毫秒
cp "data/wubi86.txt" "$BUNDLE/Contents/Resources/data/wubi86.txt"
cp "data/pinyin86.txt" "$BUNDLE/Contents/Resources/data/pinyin86.txt"
# 词库索引缓存是运行时生成的（本地跑过一次就会落在词库同目录），绝不能打进安装包：
# 一是白胖一倍，二是用户那边会拿旧缓存顶着新词库。
rm -f "$BUNDLE/Contents/Resources/data/"*.cache 2>/dev/null || true

# 输入源图标（菜单栏 / Ctrl+Space 切换器 / 输入法列表共用）：16pt 矢量 PDF，
# Info.plist 的 tsInputMethodIconFileKey、tsInputModeMenuIconFileKey、
# tsInputModeAlternateMenuIconFileKey、tsInputModePaletteIconFileKey 都指向它。
# 与百度五笔一致走矢量 PDF：PNG 的 palette 图标在 macOS 26 切换器里会被忽略。
cp "$SRC/assets/wangwubi.pdf" "$BUNDLE/Contents/Resources/wangwubi.pdf"
# 设置程序沿用的位图图标（切换器不再引用，仅保留兼容）
cp "$SRC/assets/menubar.png" "$BUNDLE/Contents/Resources/menubar.png"
cp "$SRC/assets/menubar@2x.png" "$BUNDLE/Contents/Resources/menubar@2x.png"
cp "$SRC/assets/palette.png" "$BUNDLE/Contents/Resources/palette.png"

# 应用图标：Dock / 访达 / 系统设置里显示的就是它（Info.plist 的 CFBundleIconFile）
cp "$SRC/assets/AppIcon.icns" "$BUNDLE/Contents/Resources/AppIcon.icns"

# 本地化：系统设置里显示的输入法名 / 模式名来自这里（缺了就显示 bundle id）
mkdir -p "$BUNDLE/Contents/Resources/zh-Hans.lproj"
cp "$SRC/assets/zh-Hans.lproj/InfoPlist.strings" "$BUNDLE/Contents/Resources/zh-Hans.lproj/InfoPlist.strings"

# 卸载脚本（pkg 安装后可在 app 内直接运行）
cp "$SRC/pkg/uninstall.sh" "$BUNDLE/Contents/Resources/uninstall.sh"
chmod 755 "$BUNDLE/Contents/Resources/uninstall.sh"

echo "== 编译（引擎 + 壳 + 候选窗）..."
clang++ -std=c++17 -fobjc-arc -O2 -Wall -Wextra \
    -Wno-unused-variable -Wno-unused-parameter \
    $ARCH_FLAGS \
    -mmacosx-version-min=10.15 \
    -I "$COMPAT" -I src \
    -framework Cocoa -framework InputMethodKit -framework CoreText -framework Carbon \
    -o "$BUNDLE/Contents/MacOS/${APP_NAME}" \
    "$SRC/main.mm" "$SRC/WangWubiIM.mm" "$SRC/CandidatePanel.mm" \
    "$SRC/settings_mac.cpp" \
    src/core.cpp src/dict.cpp src/ranker.cpp src/model.cpp \
    src/learner.cpp src/discovery.cpp src/pinyin.cpp

# 本地自用用 ad-hoc 签名即可；对外分发需 Developer ID + 公证
codesign --force --sign - --requirements '=designated => identifier "com.whatisnull.inputmethod.WangWubi86"' "$BUNDLE" >/dev/null 2>&1 || echo "warn: codesign 失败（本地自用可忽略）"

echo "== 校验 plist"
# 资源文件必须对所有人可读：600 时系统读不到，输入法名字会退回 bundle id、图标退回占位图
chmod -R go+r "$BUNDLE/Contents/Resources"
plutil -lint "$BUNDLE/Contents/Info.plist"

echo "== 架构校验（缺任何一个直接失败，避免发出去的包在某一类机器上跑不起来）"
BIN="$BUNDLE/Contents/MacOS/${APP_NAME}"
MISSING=0
for _a in $ARCHS; do
    if lipo -info "$BIN" | grep -qw "$_a"; then
        echo "   OK $_a"
    else
        echo "   FAIL 缺少 $_a"
        MISSING=1
    fi
done
[ "$MISSING" = "0" ] || exit 1
lipo -info "$BIN"

echo "== 构建完成: $BUNDLE"
echo "== 安装（当前用户，无需 sudo）:"
echo "   rm -rf ~/Library/Input\\ Methods/${APP_NAME}.app"
echo "   cp -R \"$BUNDLE\" ~/Library/Input\\ Methods/"
echo "   然后注销重新登录，或 killall SystemUIServer"
