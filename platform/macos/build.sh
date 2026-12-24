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

ARCH="$(uname -m)"
echo "== 构建目录: $ROOT"
echo "== 目标架构: $ARCH"

rm -rf "$BUNDLE"
mkdir -p "$BUNDLE/Contents/MacOS" "$BUNDLE/Contents/Resources/data"

cp "$SRC/Info.plist" "$BUNDLE/Contents/Info.plist"
printf 'IMK????' > "$BUNDLE/Contents/PkgInfo"

# 词库随包分发；首次加载会生成 .cache 到用户目录，之后启动只要百来毫秒
cp "data/wubi86.txt" "$BUNDLE/Contents/Resources/data/wubi86.txt"

# 菜单栏 / 输入法列表图标（Info.plist 的 tsInputMethodIconFileKey 指向它）
cp "$SRC/assets/menubar.png" "$BUNDLE/Contents/Resources/menubar.png"

# 本地化：系统设置里显示的输入法名 / 模式名来自这里（缺了就显示 bundle id）
mkdir -p "$BUNDLE/Contents/Resources/zh-Hans.lproj"
cp "$SRC/assets/zh-Hans.lproj/InfoPlist.strings" "$BUNDLE/Contents/Resources/zh-Hans.lproj/InfoPlist.strings"

# 卸载脚本（pkg 安装后可在 app 内直接运行）
cp "$SRC/pkg/uninstall.sh" "$BUNDLE/Contents/Resources/uninstall.sh"
chmod 755 "$BUNDLE/Contents/Resources/uninstall.sh"

echo "== 编译（引擎 + 壳 + 候选窗）..."
clang++ -std=c++17 -fobjc-arc -O2 -Wall -Wextra \
    -Wno-unused-variable -Wno-unused-parameter \
    -arch "$ARCH" \
    -mmacosx-version-min=10.15 \
    -I "$COMPAT" -I src \
    -framework Cocoa -framework InputMethodKit -framework CoreText \
    -o "$BUNDLE/Contents/MacOS/${APP_NAME}" \
    "$SRC/main.mm" "$SRC/WangWubiIM.mm" "$SRC/CandidatePanel.mm" \
    "$SRC/settings_mac.cpp" \
    src/core.cpp src/dict.cpp src/ranker.cpp src/model.cpp \
    src/learner.cpp src/discovery.cpp

# 本地自用用 ad-hoc 签名即可；对外分发需 Developer ID + 公证
codesign --force --sign - "$BUNDLE" >/dev/null 2>&1 || echo "warn: codesign 失败（本地自用可忽略）"

echo "== 校验 plist"
plutil -lint "$BUNDLE/Contents/Info.plist"

echo "== 构建完成: $BUNDLE"
echo "== 安装（当前用户，无需 sudo）:"
echo "   rm -rf ~/Library/Input\\ Methods/${APP_NAME}.app"
echo "   cp -R \"$BUNDLE\" ~/Library/Input\\ Methods/"
echo "   然后注销重新登录，或 killall SystemUIServer"
