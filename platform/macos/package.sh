#!/bin/bash
# 王的五笔 86 —— macOS 分发包构建（pkg 安装向导 + dmg）
# 安装流程与搜狗/百度一致：pkg 走系统向导装到 /Library/Input Methods，装后在系统设置添加。
#
# 分发策略（2026-12-24 起）：不做 Developer ID 签名，不做公证。
#   app 用 ad-hoc 签名（codesign --sign -），pkg 以未签名形式分发。
#   用户首次双击会被 Gatekeeper 拦，右键「打开」即可安装。
#   本项目不再要求钥匙串里有 Developer ID 证书。
#   旧签名/公证路径保留但默认关闭；确实需要时用 WUBI_SKIP_SIGN=0 并备好证书。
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

# 默认走无证书路线：ad-hoc 签名 app + 未签名 pkg + 不公证。
SKIP_SIGN="${WUBI_SKIP_SIGN:-1}"
if [ "$SKIP_SIGN" = "1" ]; then
    APP_ID="-"
    INST_ID=""
else
    # 可选路径：明确要求签名分发时才走这里（需钥匙串里有 Developer ID 两张证书）
    APP_ID="$(security find-identity -v -p codesigning 2>/dev/null | grep "Developer ID Application" | head -1 | sed -E 's/^[^"]*"([^"]*)".*/\1/' || true)"
    INST_ID="$(security find-identity -v 2>/dev/null | grep "Developer ID Installer" | head -1 | sed -E 's/^[^"]*"([^"]*)".*/\1/' || true)"
    if [ -z "$APP_ID" ]; then
        echo "WUBI_SKIP_SIGN=0 要求签名，但钥匙串里没有 Developer ID Application 证书。"
        echo "本项目默认不需要证书，直接运行 ./platform/macos/package.sh 即可（会出未签名包）。"
        exit 1
    fi
    if [ -z "$INST_ID" ]; then
        echo "WUBI_SKIP_SIGN=0 要求签名，但钥匙串里没有 Developer ID Installer 证书。"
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

# ---------- 4. 公证（默认关闭） ----------
if [ "$SKIP_SIGN" = "1" ]; then
    echo "== 未签名模式：跳过公证（首次打开需右键「打开」）"
elif [ -n "$INST_ID" ] && [ -f "$ASC_KEY" ]; then
    echo "== 提交公证（可能需要几分钟）"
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
    echo "!! 要求签名但找不到 ASC API Key，跳过公证（别人机器上会被拦）"
fi

# ---------- 5. 打 dmg ----------
echo "== 打包 dmg"
DMGROOT="$BUILD/dmgroot"
mkdir -p "$DMGROOT"
cp "$SIGNED_PKG" "$DMGROOT/"
{
    printf '王的五笔 86（macOS %s）\n\n' "$VERSION"
    cat <<'EOF'
1. 右键点 pkg →「打开」→ 再点「打开」，按向导安装（需要输入管理员密码）
   （本安装包未做 Apple 签名，双击会被 Gatekeeper 拦，用右键打开即可）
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
