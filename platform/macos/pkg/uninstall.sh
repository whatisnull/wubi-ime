#!/bin/bash
# 王的五笔 86 —— macOS 卸载
# 用法： sudo "/Library/Input Methods/WangWubi86.app/Contents/Resources/uninstall.sh"
set -u

APP="/Library/Input Methods/WangWubi86.app"
BID="com.whatisnull.inputmethod.WangWubi86"
MID="${BID}.Wubi86"

if [ "$(/usr/bin/id -u)" != "0" ]; then
    exec /usr/bin/sudo "$0" "$@"
fi

CONSOLE_USER="$(/usr/bin/stat -f "%Su" /dev/console 2>/dev/null)"

echo "== 停止输入法进程"
/bin/pkill -9 -f "${BID}" 2>/dev/null || true
/bin/pkill -9 -f "WangWubi86.app/Contents/MacOS" 2>/dev/null || true

echo "== 移除输入源登记"
if [ -n "$CONSOLE_USER" ] && [ "$CONSOLE_USER" != "root" ]; then
    USER_HOME="$(/usr/bin/dscl . -read "/Users/$CONSOLE_USER" NFSHomeDirectory 2>/dev/null | /usr/bin/awk '{print $2}')"
    PREFS="$USER_HOME/Library/Preferences/com.apple.inputsources.plist"
    HT="$USER_HOME/Library/Preferences/com.apple.HIToolbox.plist"
    /usr/bin/sudo -u "$CONSOLE_USER" /usr/bin/python3 - "$PREFS" "$HT" "$BID" "$MID" <<'PY'
import plistlib, os, sys
prefs, ht, bid, mid = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
def clean(path, key):
    if not os.path.exists(path):
        return
    try:
        with open(path, 'rb') as f:
            d = plistlib.load(f)
    except Exception:
        return
    lst = d.get(key)
    if not isinstance(lst, list):
        return
    keep = [e for e in lst if e.get("Bundle ID") != bid and e.get("Input Mode") != mid]
    if len(keep) != len(lst):
        d[key] = keep
        with open(path, 'wb') as f:
            plistlib.dump(d, f)
clean(prefs, "AppleEnabledThirdPartyInputSources")
clean(ht, "AppleEnabledInputSources")
PY
fi

echo "== 删除应用"
/bin/rm -rf "$APP"

echo "== 注销 pkg 记录"
/usr/sbin/pkgutil --forget "$BID" 2>/dev/null || true

echo "== 刷新服务"
/usr/bin/killall imklaunchagent 2>/dev/null || true
if [ -n "$CONSOLE_USER" ] && [ "$CONSOLE_USER" != "root" ]; then
    /usr/bin/killall -u "$CONSOLE_USER" SystemUIServer 2>/dev/null || true
    /usr/bin/killall -u "$CONSOLE_USER" TextInputMenuAgent 2>/dev/null || true
fi

echo "== 卸载完成。用户词库保留在 ~/Library/Application Support/WubiIME/（如不需要可手动删除）"
