# macOS 输入法启动链路实测记录

记录环境：Intel MacBook Pro，macOS 26.7.2，2026-12-25。

## 一、系统拉起第三方输入法进程的完整链路（实测日志）

切换输入源时，`imklaunchagent` 会依次做这些事：

1. 先尝试用 `InputMethodConnectionName` 对应的 XPC 连接名去找输入法进程；
2. 找不到时，报 `Refusing connection name for bundle: unrecognized 'InputMethodConnectionName' value`；
3. 接着 `getIMKXPCEndpointForBundle: NO Endpoint, Bail & Post to request completion queue!` 放弃这条路；
4. **回退到 LaunchServices 直接启动 app**（日志 `LaunchServices.launchViaCSUA`）；
5. app 起来后自己调 `setIMKXPCEndpoint:forBundleIdentifier:` 把端点注册回去，连接建立。

也就是说：第 2 步的报错**不是终态**，系统会兜底启动。判断“能否打字”不能只看这条报错，要看进程有没有真的起来（`ps ax` 里有没有 `Library/Input Methods/WangWubi86.app/Contents/MacOS/WangWubi86`）。

关键：**输入法进程只在有真实输入焦点时才会被拉起**。没有焦点时切换输入源，系统不会启动进程，此时“进程为空”是正常现象，不能作为失败证据。

## 二、自检工具 imeprobe.m 用法

`tools/imeprobe.m` 是一个最小 Cocoa 程序：开一个带 NSTextField 的窗口、激活自己、把焦点给输入框，然后自动切到本输入法，8 秒后自动关闭。

```bash
cd platform/macos/tools
clang -fobjc-arc -framework Cocoa -framework Carbon imeprobe.m -o /tmp/imeprobe
/tmp/imeprobe com.whatisnull.inputmethod.WangWubi86.Wubi86
# 另一个终端同时观察：
for i in $(seq 1 16); do ps axo pid,command | grep "[L]ibrary/Input Methods/WangWubi86.app/Contents/MacOS/WangWubi86"; sleep 0.6; done
```

## 三、已排除的因素（都不是根因）

- 输入源登记：`com.apple.inputsources` 的 `AppleEnabledThirdPartyInputSources` 里两条格式与百度一致，`TISSelectInputSource` 返回 0；
- 签名：ad-hoc 与 Apple Development 证书签名表现相同；
- LaunchServices 旧记录：用 `lsregister -u`（含先造目录）、`-kill -r -domain`、删除用户域 csstore 并重启 lsd，三种手段都无法减少那 84 条历史记录，但不影响启动；
- Info.plist 结构：与百度逐字段比对，`CFBundlePackageType` 我们是 `IMK`（百度 `APPL`）、模式字典里多两个 key（`TISInputSourceID`、`TISIntendedLanguage`），暂未验证是否影响启动；
- `FSFindFolder failed with error=-43`：每次启动尝试伴随出现 3 次，具体目标目录未查明。

## 四、已验证与已证伪

- **已证伪**：把 `InputMethodConnectionName` 从短名改成完整包名（`com.whatisnull.inputmethod.WangWubi86_Connection`），**不能**消掉那条 `Refusing connection name`。在有真实输入焦点、切换输入源的情况下，改名后日志里这条报错依旧反复出现。结论：它和连接名取值无关，不要再沿着这条线改。
- **已定位并修复**（1.7.51）：候选窗位置原先取的是「文档第 0 个字符」的矩形（`attributesForCharacterIndex:0`），长文档或多屏时这个坐标常常落在另一块屏幕上，候选窗就贴到那块屏幕底部——这正是「用两块显示器，候选窗跑到另一块屏最下面」的原因。改为按 `selectedRange` 取真实插入点，并校验拿到矩形的中心是否落在某块屏幕内，不可信就退回鼠标位置。
- **未确认**：`launchViaCSUA ... launch 0 items` 之后进程仍能起来，具体由哪条路径拉起。
- **未解决**：切换过去打不出字。`imklaunchagent` 对 IMK 启动返回 `-50` 的根因仍未定；已排除连接名、签名、输入源登记三项。

## 五、卸载清场四步（重装验证前必做）

```bash
# 1. 杀进程
osascript -e 'do shell script "/usr/bin/killall WangWubi86; /usr/bin/killall imklaunchagent; launchctl asuser 501 /usr/bin/killall TextInputMenuAgent; true" with administrator privileges'

# 2. 摘掉输入源登记（先备份，只摘自家两条，别动其他输入法）
cp ~/Library/Preferences/com.apple.inputsources.plist /tmp/inputsources.bak.plist

# 3. 删程序 + 注销 pkg
osascript -e 'do shell script "rm -rf \"/Library/Input Methods/WangWubi86.app\" \"/Applications/王的五笔设置.app\"; /usr/sbin/pkgutil --forget com.whatisnull.inputmethod.WangWubi86; true" with administrator privileges'

# 4. 复查
ls "/Library/Input Methods/" | grep -i wang; pkgutil --pkgs | grep -i wangwubi; ps ax | grep -c "[W]angWubi86"
```
