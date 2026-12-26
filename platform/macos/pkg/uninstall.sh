#!/bin/bash
# 王的五笔 86 —— macOS 卸载
# 用法： sudo "/Library/Input Methods/WangWubi86.app/Contents/Resources/uninstall.sh"
#
# 原则：清理一切，不做任何保留。
# 清理范围：输入法本体、设置程序、pkg 收据、输入源/切换器/输入历史里的自家登记，
# 以及用户目录下的用户词库、自造词、外观设置、缓存与偏好（~/Library/Application Support/WubiIME 整个删掉）。
set -u

APP="/Library/Input Methods/WangWubi86.app"
SETTINGS_APP="/Applications/王的五笔设置.app"
BID="com.whatisnull.inputmethod.WangWubi86"
SETTINGS_BID="com.whatisnull.inputmethod.WangWubi86.settings"
LSREG="/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"

if [ "$(/usr/bin/id -u)" != "0" ]; then
    exec /usr/bin/sudo "$0" "$@"
fi

CONSOLE_USER="$(/usr/bin/stat -f "%Su" /dev/console 2>/dev/null)"
TARGET_USER="${SUDO_USER:-$CONSOLE_USER}"
if [ -z "$TARGET_USER" ] || [ "$TARGET_USER" = "root" ]; then
    TARGET_USER="$CONSOLE_USER"
fi
TARGET_UID="$(/usr/bin/id -u "$TARGET_USER" 2>/dev/null)"
TARGET_HOME="$(/usr/bin/dscl . -read "/Users/$TARGET_USER" NFSHomeDirectory 2>/dev/null | /usr/bin/awk '{print $2}')"
[ -n "$TARGET_HOME" ] || TARGET_HOME="$HOME"

echo "== 先切离并停用自家输入源（让正在使用本输入法的 App 正常结束会话）"
if [ -x "$APP/Contents/MacOS/wubi-register" ] && [ -n "$TARGET_UID" ]; then
    /bin/launchctl asuser "$TARGET_UID" /usr/bin/sudo -u "$TARGET_USER" \
        "$APP/Contents/MacOS/wubi-register" --deactivate >/dev/null 2>&1 || true
    /bin/sleep 1
fi

echo "== 停止输入法进程（先温和退出，超时再强杀；不碰系统公共输入法代理）"
/bin/pkill -TERM -f "${APP}/Contents/MacOS/WangWubi86" 2>/dev/null || true
/bin/pkill -TERM -f "WangWubi86.app/Contents/MacOS" 2>/dev/null || true
/usr/bin/killall -TERM WangWubi86 2>/dev/null || true
_i=0
while [ "$_i" -lt 15 ] && /usr/bin/pgrep -f "${APP}/Contents/MacOS/WangWubi86" >/dev/null 2>&1; do
    /bin/sleep 0.1; _i=$((_i + 1))
done
/bin/pkill -9 -f "${APP}/Contents/MacOS/WangWubi86" 2>/dev/null || true
/bin/pkill -9 -f "WangWubi86.app/Contents/MacOS" 2>/dev/null || true
/usr/bin/killall -9 WangWubi86 2>/dev/null || true
/bin/pkill -9 -f "${SETTINGS_APP}/Contents/MacOS/WangWubi86Settings" 2>/dev/null || true
/usr/bin/killall -9 WangWubi86Settings 2>/dev/null || true

echo "== 注销 LaunchServices 登记（删文件之前做）"
if [ -x "$LSREG" ]; then
    "$LSREG" -u "$APP" >/dev/null 2>&1 || true
    "$LSREG" -u "$SETTINGS_APP" >/dev/null 2>&1 || true
    "$LSREG" -u "$TARGET_HOME/Library/Input Methods/WangWubi86.app" >/dev/null 2>&1 || true
fi

echo "== 删除应用"
/bin/rm -rf "$APP"
/bin/rm -rf "$SETTINGS_APP"
/bin/rm -rf "$TARGET_HOME/Library/Input Methods/WangWubi86.app"

echo "== 删除用户词库、自造词、外观设置与全部缓存（不做任何保留）"
if [ -n "$TARGET_USER" ] && [ "$TARGET_USER" != "root" ] && [ -n "$TARGET_HOME" ]; then
    # 偏好域先经 cfprefsd 删掉，再删文件，避免内存里的旧值被写回
    if [ -n "$TARGET_UID" ]; then
        for dom in "$BID" "$SETTINGS_BID"; do
            /bin/launchctl asuser "$TARGET_UID" /usr/bin/sudo -u "$TARGET_USER" \
                /usr/bin/defaults delete "$dom" >/dev/null 2>&1 || true
        done
    fi
    /bin/rm -rf "$TARGET_HOME/Library/Application Support/WubiIME"
    /bin/rm -rf "$TARGET_HOME"/Library/Application\ Support/com.whatisnull.inputmethod.WangWubi86*
    /bin/rm -rf "$TARGET_HOME"/Library/Caches/com.whatisnull.inputmethod.WangWubi86*
    /bin/rm -rf "$TARGET_HOME"/Library/Saved\ Application\ State/com.whatisnull.inputmethod.WangWubi86*
    /bin/rm -rf "$TARGET_HOME"/Library/HTTPStorages/com.whatisnull.inputmethod.WangWubi86*
    /bin/rm -rf "$TARGET_HOME"/Library/WebKit/com.whatisnull.inputmethod.WangWubi86*
    /bin/rm -rf "$TARGET_HOME/Library/Logs/WubiIME" "$TARGET_HOME"/Library/Logs/WangWubi86*
    /bin/rm -f "$TARGET_HOME"/Library/Preferences/com.whatisnull.inputmethod.WangWubi86*.plist
    /bin/rm -f "$TARGET_HOME"/Library/Preferences/ByHost/com.whatisnull.inputmethod.WangWubi86*.plist
fi

echo "== 注销 pkg 记录"
/usr/sbin/pkgutil --forget "$BID" >/dev/null 2>&1 || true

echo "== 移除输入源登记（经 cfprefsd，只删自家条目）"
if [ -n "$TARGET_USER" ] && [ "$TARGET_USER" != "root" ]; then
    CLEAN_FILE="$(/usr/bin/mktemp /tmp/wubi-clean-XXXXXX.py)"
    cat > "$CLEAN_FILE" <<'PY'
import plistlib, subprocess

def is_ours(x):
    if not isinstance(x, dict):
        return False
    for k in ("Bundle ID", "Input Mode"):
        v = x.get(k)
        if isinstance(v, str) and "whatisnull" in v:
            return True
    return False

def strip(x):
    if isinstance(x, list):
        return [strip(i) for i in x if not is_ours(i)]
    if isinstance(x, dict):
        return {k: strip(v) for k, v in x.items()
                if not (isinstance(k, str) and "whatisnull" in k)}
    return x

for dom in ("com.apple.inputsources", "com.apple.HIToolbox", "com.apple.corespotlightui"):
    r = subprocess.run(["/usr/bin/defaults", "export", dom, "-"], capture_output=True)
    if not r.stdout.strip():
        continue
    try:
        d = plistlib.loads(r.stdout)
    except Exception:
        continue
    d2 = strip(d)
    if d2 == d:
        continue
    subprocess.run(["/usr/bin/defaults", "import", dom, "-"],
                   input=plistlib.dumps(d2), capture_output=True)
print("prefs cleaned")
PY
    /bin/chmod 644 "$CLEAN_FILE"
    # 必须以登录用户的身份、在其 GUI 会话里跑 defaults，改动才会落到该用户的 cfprefsd；
    # root 直接写用户 plist 会被 cfprefsd 回滚（旧版卸载残留输入源就是栽在这）。
    if [ -n "$TARGET_UID" ]; then
        /bin/launchctl asuser "$TARGET_UID" /usr/bin/sudo -u "$TARGET_USER" \
            /usr/bin/python3 "$CLEAN_FILE" 2>/dev/null \
            || /usr/bin/sudo -u "$TARGET_USER" /usr/bin/python3 "$CLEAN_FILE" 2>/dev/null \
            || true
    fi
    /bin/rm -f "$CLEAN_FILE"
fi

echo "== 清理临时文件"
/bin/rm -f /tmp/wubi-register.log /tmp/wubi-clean-*.py

echo "== 完成（未重启系统输入法服务，菜单栏与正在使用的应用不受影响）"

echo "== 卸载完成：程序本体、设置程序、输入源登记、安装包记录，以及用户词库、自造词、外观设置和全部缓存都已删除，未保留任何数据。"
