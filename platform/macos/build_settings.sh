#!/bin/bash
# 王的五笔设置（macOS）—— 独立设置程序的构建脚本
# 产物：dist/王的五笔设置.app（通用二进制，Intel + Apple Silicon）
#
# 与输入法本体分开编译：设置程序改动不会影响 WangWubi86.app 的构建。
set -euo pipefail

cd "$(dirname "$0")/../.."
ROOT="$(pwd)"
SRC="platform/macos"
SET_SRC="${SRC}/settings"
APP="dist/王的五笔设置.app"
COMPAT="${SRC}/compat"

ARCHS="${WUBI_ARCHS:-x86_64 arm64}"
ARCH_FLAGS=""
for _a in $ARCHS; do ARCH_FLAGS="$ARCH_FLAGS -arch $_a"; done

echo "== 构建设置程序：$ARCHS"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"

cp "$SET_SRC/Info.plist" "$APP/Contents/Info.plist"
# Info.plist 必须可读：权限变成 600 时系统读不到，图标会退回占位图、输入法也可能加载不上
chmod 644 "$APP/Contents/Info.plist"
printf 'APPL????' > "$APP/Contents/PkgInfo"
# 菜单栏图标复用输入法那套：矢量模板 PDF 优先（圆角方块镂空「五」，菜单栏按深浅色着色），位图仅作兜底
cp "$SRC/assets/wangwubi.pdf" "$APP/Contents/Resources/wangwubi.pdf" 2>/dev/null || true
cp "$SRC/assets/menubar.png" "$APP/Contents/Resources/menubar.png" 2>/dev/null || true
cp "$SRC/assets/menubar@2x.png" "$APP/Contents/Resources/menubar@2x.png" 2>/dev/null || true
cp "$SRC/assets/AppIcon.icns" "$APP/Contents/Resources/AppIcon.icns" 2>/dev/null || true
cp "$ROOT/manager/res/about_w.jpg" "$APP/Contents/Resources/about_w.jpg" 2>/dev/null || true

clang++ -std=c++17 -fobjc-arc -O2 -Wall -Wextra \
    -Wno-unused-variable -Wno-unused-parameter -Wno-unused-function \
    $ARCH_FLAGS \
    -mmacosx-version-min=10.15 \
    -I "$COMPAT" -I src -I "$SET_SRC" \
    -framework Cocoa \
    -o "$APP/Contents/MacOS/WangWubi86Settings" \
    "$SET_SRC/SettingsApp.mm" \
    "$SET_SRC/SettingsWindow.mm" \
    "$SET_SRC/SettingsPages.mm" \
    "$SET_SRC/SettingsNotes.mm" \
    "$SET_SRC/SettingsUpdate.mm" \
    "$SET_SRC/SXTheme.mm" \
    "$SET_SRC/sxdic.cpp" \
    "$SRC/settings_mac.cpp" \
    src/core.cpp src/dict.cpp src/ranker.cpp src/model.cpp \
    src/learner.cpp src/discovery.cpp src/pinyin.cpp

codesign --force --sign - "$APP" >/dev/null 2>&1 || echo "warn: codesign 失败（本地自用可忽略）"
# 资源文件必须对所有人可读：600 时系统读不到，输入法名字会退回 bundle id、图标退回占位图
chmod -R go+r "$APP/Contents/Resources"
plutil -lint "$APP/Contents/Info.plist"

echo "== 架构校验"
BIN="$APP/Contents/MacOS/WangWubi86Settings"
MISSING=0
for _a in $ARCHS; do
    if lipo -info "$BIN" | grep -qw "$_a"; then echo "   OK $_a"; else echo "   FAIL 缺少 $_a"; MISSING=1; fi
done
[ "$MISSING" = "0" ] || exit 1
lipo -info "$BIN"
echo "== 完成: $APP"
