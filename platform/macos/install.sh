#!/bin/bash
# 王的五笔 86 —— macOS 安装脚本
# 把 dist/WangWubi86.app 装到当前用户的 ~/Library/Input Methods/ 并完成系统登记
#
# 两个关键点（macOS 26 实测）：
#   1. 必须是 .app 后缀，老式 .inputmethod 完全不被扫描
#   2. 必须登记到 com.apple.inputsources 的 AppleEnabledThirdPartyInputSources
#      白名单，否则系统能"看到"但拒绝启用（TISEnableInputSource 静默失败、
#      TISSelectInputSource 返回 -50 paramErr）
set -euo pipefail

cd "$(dirname "$0")/../.."
APP_NAME="WangWubi86"
BUNDLE="dist/${APP_NAME}.app"
DEST="$HOME/Library/Input Methods"
BID="com.whatisnull.inputmethod.${APP_NAME}"
MID="${BID}.Wubi86"

if [ ! -d "$BUNDLE" ]; then
    echo "找不到 $BUNDLE，请先运行 ./platform/macos/build.sh"
    exit 1
fi

echo "== 安装到 $DEST"
pkill -9 -f "${APP_NAME}.app/Contents/MacOS" 2>/dev/null || true
mkdir -p "$DEST"
rm -rf "$DEST/${APP_NAME}.app"
cp -R "$BUNDLE" "$DEST/"

if codesign --verify --strict "$DEST/${APP_NAME}.app" >/dev/null 2>&1; then
    echo "== 签名校验通过"
else
    echo "!! 签名校验未通过（检查是否残留 .cstemp 文件），系统会拒绝启用"
fi

echo "== 登记为可用的第三方输入法"
python3 - "$BID" "$MID" <<'PY'
import plistlib, os, sys
bid, mid = sys.argv[1], sys.argv[2]
p = os.path.expanduser("~/Library/Preferences/com.apple.inputsources.plist")
d = {}
if os.path.exists(p):
    with open(p, 'rb') as f:
        try:
            d = plistlib.load(f)
        except Exception:
            d = {}
lst = d.get("AppleEnabledThirdPartyInputSources", [])
add = [
    {"Bundle ID": bid, "InputSourceKind": "Keyboard Input Method"},
    {"Bundle ID": bid, "Input Mode": mid, "InputSourceKind": "Input Mode"},
]
for e in add:
    key = e.get("Input Mode", e["Bundle ID"])
    if not any(x.get("Input Mode", x.get("Bundle ID")) == key
               and x.get("InputSourceKind") == e["InputSourceKind"] for x in lst):
        lst.append(e)
d["AppleEnabledThirdPartyInputSources"] = lst
with open(p, 'wb') as f:
    plistlib.dump(d, f)
print("   白名单条目: %d" % len(lst))
PY

echo "== 重启输入法相关服务"
killall cfprefsd 2>/dev/null || true
sleep 1
killall SystemUIServer 2>/dev/null || true
killall TextInputMenuAgent 2>/dev/null || true
killall imklaunchagent 2>/dev/null || true
sleep 2

cat <<'TIP'

== 完成
   菜单栏输入法菜单里应出现「王的五笔」（首次可能要注销/重启一次才刷新）。
   如果没出现：系统设置 → 键盘 → 文字输入「输入法」→ 编辑 → + →
   中文（简体）→ 王的五笔 → 添加。
TIP
