#!/bin/bash
# 王的五笔 86 —— macOS 分发包构建（pkg 安装向导 + dmg）
# 安装流程与搜狗/百度一致：pkg 走系统向导装到 /Library/Input Methods，装后在系统设置添加。
#
# 分发策略（2026-12-24 起）：不做 Developer ID 签名，不做公证。
#   app 用 ad-hoc 签名（codesign --sign -），pkg 以未签名形式分发。
#   用户首次双击会被 Gatekeeper 拦一次，需到「系统设置 → 隐私与安全性 → 仍要打开」放行。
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
BUILD="${TMPDIR:-/tmp}/wubi-pkg-build"
PKGROOT="$BUILD/root"

# 仅 WUBI_SKIP_SIGN=0（可选签名路径）才会用到公证凭据，从环境变量传入，
# 不在仓库里写死个人路径与 Key ID。
ASC_KEY="${ASC_API_KEY_PATH:-}"
ASC_KEY_ID="${ASC_API_KEY_ID:-}"
ASC_ISSUER="${ASC_API_ISSUER:-}"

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
    # 注册工具是打包阶段才编译进 bundle 的，先单独签它，再签主应用；
    # 不用 --deep，避免把主应用的标识要求套到辅助工具上导致校验失败。
    codesign --force --sign - "$APP/Contents/MacOS/wubi-register"
    codesign --force --sign - --requirements '=designated => identifier "com.whatisnull.inputmethod.WangWubi86"' "$APP"
else
    codesign --force --options runtime --timestamp --sign "$APP_ID" "$APP/Contents/MacOS/wubi-register"
    codesign --force --options runtime --timestamp --sign "$APP_ID" "$APP"
fi
codesign --verify --strict --verbose=2 "$APP"
echo "== Gatekeeper 评估"
spctl -a -vvv "$APP" 2>&1 | head -3 || true

# ---------- 3. 组装 pkg 载荷 ----------
echo "== 组装 pkg 载荷"
SETTINGS_APP="dist/王的五笔设置.app"
if [ ! -d "$SETTINGS_APP" ]; then
    echo "找不到 $SETTINGS_APP，请先运行 ./platform/macos/build_settings.sh"
    exit 1
fi
# 设置程序与输入法本体一起分发：装完在「应用程序」里就能打开，点检查更新就能升级整套
SETTINGS_VER="$(/usr/libexec/PlistBuddy -c 'Print CFBundleShortVersionString' "$SETTINGS_APP/Contents/Info.plist")"
if [ "$SETTINGS_VER" != "$VERSION" ]; then
    echo "设置程序版本($SETTINGS_VER)与输入法版本($VERSION)不一致，请在 CI 里一起注入版本号"
    exit 1
fi
rm -rf "$BUILD"
mkdir -p "$PKGROOT/Library/Input Methods" "$PKGROOT/Applications"
cp -R "$APP" "$PKGROOT/Library/Input Methods/"
cp -R "$SETTINGS_APP" "$PKGROOT/Applications/"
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
    echo "== 未签名 pkg（跳过 productsign，安装时需到隐私与安全性里「仍要打开」）"
    mv "$UNSIGNED_PKG" "$SIGNED_PKG"
fi

# ---------- 4. 公证（默认关闭） ----------
if [ "$SKIP_SIGN" = "1" ]; then
    echo "== 未签名模式：跳过公证（首次打开需到隐私与安全性里「仍要打开」）"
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
1. 双击 pkg 安装包，会弹出「Apple 无法验证…」的提示，点「完成」关掉它
   （本安装包没有 Apple 签名和公证，系统一定会拦一次，这是正常的）
2. 打开「系统设置 → 隐私与安全性」，向下滚到「安全性」一栏
3. 会看到“已阻止 WangWubi86…”，点右边的「仍要打开」，输入开机密码
4. 警告框再出现时点「打开」，然后按安装向导走完（装到系统目录需管理员密码）
   放行一次后系统会记住这个例外，以后升级不用再操作
5. 安装完成后打开「系统设置 → 键盘 → 文字输入『输入法』→ 编辑 → +」
6. 左侧选「中文，简体」，右侧选「王的五笔」，点「添加」
7. 菜单栏输入法菜单里选「王的五笔」即可打字
8. 设置程序在「应用程序 → 王的五笔设置」，概览、外观、词库更新、软件更新都在里面
   （装完打开它，「软件更新」页可以直接检查更新并自动装新版）

卸载：在「王的五笔设置 → 概览 → 彻底卸载」，或运行 /Library/Input Methods/WangWubi86.app/Contents/Resources/uninstall.sh
      卸载会彻底删除程序本体、设置程序、输入源登记，以及用户词库、自造词、外观设置和全部缓存，不做任何保留
EOF
} > "$DMGROOT/安装说明.txt"
DMG="$OUT/${APP_NAME}-${VERSION}.dmg"
rm -f "$DMG"
hdiutil create -volname "王的五笔 $VERSION" \
    -srcfolder "$DMGROOT" -ov -format UDZO "$DMG" >/dev/null

# ---------- 6. 自检：载荷必须同时含输入法与设置程序 ----------
echo "== 载荷自检"
pkgutil --payload-files "$SIGNED_PKG" > /tmp/wubi-pkgfiles.txt
if grep -q "Library/Input Methods/WangWubi86.app" /tmp/wubi-pkgfiles.txt &&
   grep -q "Contents/MacOS/WangWubi86Settings" /tmp/wubi-pkgfiles.txt; then
    echo "   OK 含输入法本体与设置程序"
else
    echo "!! pkg 载荷不完整，安装后会缺东西" >&2
    exit 1
fi

echo ""
echo "== 完成"
ls -lh "$OUT"/*.pkg "$OUT"/*.dmg 2>/dev/null

# 暂存目录必须打完就删：留在磁盘上会被 Spotlight 索引，安装器会把 App
# 「重定位」到这个副本，而不是装到 /Applications（1.7.44 之前就踩过这个坑）
rm -rf "$BUILD"
