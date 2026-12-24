#!/bin/bash
# 王的五笔 86 —— macOS 分发包构建（pkg 安装向导 + dmg）
# 流程与搜狗/百度输入法一致：
#   Developer ID 签名 app → 打成 pkg（装到 /Library/Input Methods）→ 签 pkg
#   → 公证 → staple → 装进 dmg 分发
#
# 前置：钥匙串里要有
#   "Developer ID Application: ..." 和 "Developer ID Installer: ..." 两张证书
set -euo pipefail

cd "$(dirname "$0")/../.."
ROOT="$(pwd)"
APP_NAME="WangWubi86"
BUNDLE_ID="com.whatisnull.inputmethod.WangWubi86"
VERSION="$(/usr/libexec/PlistBuddy -c 'Print CFBundleShortVersionString' platform/macos/Info.plist)"
APP="dist/${APP_NAME}.app"
OUT="dist/macos-release"
BUILD="build/macos-pkg"
PKGROOT="$BUILD/root"

ASC_KEY="/Users/wangwenfeng/Magics/workspaces/xinhuanufang-monorepo/keys/apple/AuthKey_LY67J45MNY.p8"
ASC_KEY_ID="LY67J45MNY"
ASC_ISSUER="6dbf5d24-9a69-4fc4-9b68-f95fc0c52785"

SKIP_SIGN="${WUBI_SKIP_SIGN:-0}"
if [ "$SKIP_SIGN" = "1" ]; then
    # CI / 无证书环境：ad-hoc 签名 app，pkg 不签名、不公证，产物仍可安装（需右键打开）
    APP_ID="-"
    INST_ID=""
else
    APP_ID="$(security find-identity -v -p codesigning 2>/dev/null | grep "Developer ID Application" | head -1 | sed -E 's/^[^"]*"([^"]*)".*/\1/' || true)"
    INST_ID="$(security find-identity -v 2>/dev/null | grep "Developer ID Installer" | head -1 | sed -E 's/^[^"]*"([^"]*)".*/\1/' || true)"
    if [ -z "$APP_ID" ]; then
        echo "缺少 Developer ID Application 证书，无法构建分发包。"
        echo "在 https://developer.apple.com/account/resources/certificates/add 创建后导入钥匙串。"
        echo "（只想出可安装的临时包，可用 WUBI_SKIP_SIGN=1 跳过签名）"
        exit 1
    fi
    if [ -z "$INST_ID" ]; then
        echo "缺少 Developer ID Installer 证书，pkg 无法签名。"
        echo "在 https://developer.apple.com/account/resources/certificates/add 创建（类型选 Developer ID Installer）。"
        exit 1
    fi
fi
if [ ! -d "$APP" ]; then
    echo "找不到 $APP，请先运行 ./platform/macos/build.sh"
    exit 1
fi

echo "== 应用签名：$APP_ID"
echo "== 安装包签名：$INST_ID"
echo "== 版本：$VERSION"

# ---------- 1. 编译注册工具并塞进 bundle ----------
# 注册工具必须与 app 的架构集合一致：M 芯片上若只有 x86_64，注册会走 Rosetta，慢且可能失败。
# 直接读 app 二进制里的架构，避免 build.sh 与 package.sh 各自配置漂移。
echo "== 编译 TIS 注册工具"
APP_ARCHS="$(lipo -archs "$APP/Contents/MacOS/${APP_NAME}" 2>/dev/null || uname -m)"
REG_ARCH_FLAGS=""
for _a in $APP_ARCHS; do REG_ARCH_FLAGS="$REG_ARCH_FLAGS -arch $_a"; done
echo "== 注册工具架构: $APP_ARCHS"
clang -O2 $REG_ARCH_FLAGS -mmacosx-version-min=10.15 -framework Carbon \
    -o "$APP/Contents/MacOS/wubi-register" \
    platform/macos/tools/wubi-register.c
chmod 755 "$APP/Contents/MacOS/wubi-register"
lipo -info "$APP/Contents/MacOS/wubi-register"

# ---------- 2. 用 Developer ID 签 app ----------
echo "== 签名 app"
rm -f "$APP/Contents/MacOS/"*.cstemp 2>/dev/null || true
if [ "$APP_ID" = "-" ]; then
    codesign --force --deep --sign - "$APP"
else
    codesign --force --deep --options runtime --timestamp \
        --sign "$APP_ID" "$APP"
fi
codesign --verify --strict --verbose=2 "$APP"
echo "== Gatekeeper 评估"
spctl -a -vvv "$APP" 2>&1 | head -3 || true

# ---------- 3. 组装 pkg 载荷 ----------
echo "== 组装 pkg 载荷"
rm -rf "$BUILD"
mkdir -p "$PKGROOT/Library/Input Methods"
cp -R "$APP" "$PKGROOT/Library/Input Methods/"
chmod 755 platform/macos/pkg/scripts/postinstall

mkdir -p "$OUT"
UNSIGNED_PKG="$OUT/${APP_NAME}-${VERSION}-unsigned.pkg"
SIGNED_PKG="$OUT/${APP_NAME}-${VERSION}.pkg"

echo "== pkgbuild"
pkgbuild --root "$PKGROOT" \
    --identifier "$BUNDLE_ID" \
    --version "$VERSION" \
    --install-location "/" \
    --scripts platform/macos/pkg/scripts \
    --ownership recommended \
    "$UNSIGNED_PKG"

if [ -n "$INST_ID" ]; then
    echo "== productsign"
    productsign --sign "$INST_ID" "$UNSIGNED_PKG" "$SIGNED_PKG"
    rm -f "$UNSIGNED_PKG"
    pkgutil --check-signature "$SIGNED_PKG" | head -6
else
    echo "== 未签名 pkg（跳过 productsign，安装时需右键打开）"
    mv "$UNSIGNED_PKG" "$SIGNED_PKG"
fi

# ---------- 4. 公证 ----------
echo "== 提交公证（可能需要几分钟）"
if [ -n "$INST_ID" ] && [ -f "$ASC_KEY" ]; then
    if xcrun notarytool submit "$SIGNED_PKG" \
        --key "$ASC_KEY" --key-id "$ASC_KEY_ID" --issuer "$ASC_ISSUER" \
        --wait 2>&1 | tee /tmp/notary.log | tail -8; then
        if grep -q "status: Accepted" /tmp/notary.log; then
            echo "== 公证通过，打 staple"
            xcrun stapler staple "$SIGNED_PKG"
            xcrun stapler validate "$SIGNED_PKG"
        else
            echo "!! 公证未通过，见 /tmp/notary.log"
        fi
    else
        echo "!! 公证提交失败，见 /tmp/notary.log"
    fi
else
    echo "!! 找不到 ASC API Key，跳过公证（别人机器上会被拦）"
fi

# ---------- 5. 打 dmg ----------
echo "== 打包 dmg"
DMGROOT="$BUILD/dmgroot"
mkdir -p "$DMGROOT"
cp "$SIGNED_PKG" "$DMGROOT/"
{
    printf '王的五笔 86（macOS %s）\n\n' "$VERSION"
    cat <<'EOF'
1. 双击 pkg 安装包（未签名版本请改右键 →「打开」），按向导安装（需要输入管理员密码）
2. 安装完成后打开「系统设置 → 键盘 → 文字输入『输入法』→ 编辑 → +」
3. 左侧选「中文，简体」，右侧选「王的五笔」，点「添加」
4. 菜单栏输入法菜单里选「王的五笔」即可打字

卸载：运行 /Library/Input Methods/WangWubi86.app/Contents/Resources/uninstall.sh
EOF
} > "$DMGROOT/安装说明.txt"
DMG="$OUT/${APP_NAME}-${VERSION}.dmg"
rm -f "$DMG"
hdiutil create -volname "王的五笔 $VERSION" \
    -srcfolder "$DMGROOT" -ov -format UDZO "$DMG" >/dev/null

echo ""
echo "== 完成"
ls -lh "$OUT"/*.pkg "$OUT"/*.dmg 2>/dev/null
