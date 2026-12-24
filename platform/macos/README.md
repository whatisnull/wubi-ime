# 王的五笔 86 —— macOS 版

Windows 版（TSF 输入法）的 1:1 移植。候选窗、按键、翻页、配色、字号、折叠行数
全部对齐 Windows 实现；词库、排序、学习、按键状态机直接复用 `src/` 里的同一份代码。

## 构建

```bash
./platform/macos/build.sh      # 产物：dist/WangWubi86.app
./platform/macos/install.sh    # 装到 ~/Library/Input Methods/
```

只依赖 Xcode Command Line Tools，不需要完整 Xcode。

## 与 Windows 的差异（仅平台层）

| 项 | Windows | macOS |
|---|---|---|
| 系统接口 | TSF（`ITfTextInputProcessor`） | InputMethodKit（`IMKInputController`）|
| 进程模型 | 输入法 DLL + 独立引擎进程（命名管道） | 单进程服务，引擎跑在输入法进程内 |
| 候选窗 | GDI+ 自绘窗口 | Cocoa `NSWindow` + CoreText 绘制 |
| 词库索引 | UTF-16 语义的 `wchar_t` | 垫片模拟 UTF-16（见下）|

**`wchar_t` 位宽**：macOS 是 4 字节 UTF-32，Windows 是 2 字节 UTF-16。
`platform/macos/compat/windows.h` 故意让 UTF-8↔wchar 转换**模拟 UTF-16 语义**
（非 BMP 码点拆成代理对），保证词库索引、判重、用户词典与 Windows 逐字节等价。
词库里有 185 个 emoji 词条，靠的就是这条设计。

## macOS 26 上的四个坑（都已在代码里处理）

1. **`.inputmethod` 后缀不再被扫描**
   老式 `.inputmethod` 包在 macOS 26 上完全不进系统输入源列表（总数不变、日志无记录）。
   改用 `.app` 后缀立刻被收录。`build.sh` 已直接产出 `.app`。

2. **显示名靠 `zh-Hans.lproj/InfoPlist.strings`**
   缺这个文件时，系统设置里显示的是 bundle id 而不是中文名。
   文件里用 **InputModeID 作为 key** 给模式起名（参考百度输入法的做法）：
   ```
   "com.whatisnull.inputmethod.WangWubi86.Wubi86" = "王的五笔";
   ```

3. **签名被打断会留下 `.cstemp`，直接毁掉签名密封**
   `codesign` 中途被杀死时会在 `Contents/MacOS/` 留下 `<exe>.cstemp`，
   之后 `codesign --verify` 报 `a sealed resource is missing or invalid`，
   系统会拒绝启用该输入法。构建后务必校验：`codesign --verify --strict`。

4. **必须登记进「第三方输入法白名单」，否则系统认得出却不让你启用**
   文件：`~/Library/Preferences/com.apple.inputsources.plist`
   键：`AppleEnabledThirdPartyInputSources`（百度等第三方输入法都在这里）

   不登记时的症状很有迷惑性——输入源明明出现在 `TISCreateInputSourceList`
   里、`IsEnabled / IsSelectCapable` 都正常，但：
   - `TISEnableInputSource` 返回 0 却不生效（父 bundle 始终 `enabled=false`）
   - `TISSelectInputSource` 返回 `-50 paramErr`
   - 菜单栏输入法列表里看不到它

   登记后立刻全部正常（父 bundle `enabled=1`、`select` 返回 0）。
   `install.sh` 会自动写入这一项。

   注意：**不要再往 `com.apple.HIToolbox` 的 `AppleEnabledInputSources` 里加**
   同样的条目，会造成重复登记（输入源列表里出现 3 条）。第三方输入法只走
   `com.apple.inputsources.plist` 这一处。

5. **菜单栏 UI 有缓存**
   改完偏好、重启 `TextInputMenuAgent` 后菜单仍可能不刷新，
   注销重新登录（或重启）一次即可。

## 分发策略与已知限制

- **不做 Developer ID 签名，不做公证**（2026-12-24 起确定的分发方式）。
  app 用 ad-hoc 签名（`codesign --sign -`），pkg 未签名，`spctl` 评估为 `rejected` 属预期。
  用户首次安装需先双击一次触发拦截，再到**「系统设置 → 隐私与安全性 → 仍要打开」**放行（macOS 15 起右键打开这条路已取消），之后按向导输入管理员密码即可。
  本仓库不再要求钥匙串里存在 Developer ID 证书，`package.sh` 默认就按这个方式打包。
- 保留旧的签名/公证路径（`WUBI_SKIP_SIGN=0`），仅在将来确实需要时启用，平时不要用。
- 设置程序（对应 Windows 的 `manager.cpp`）与安装包（`setup.cpp`）尚未移植。
