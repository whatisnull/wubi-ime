## v1.7.40 (2026-12-24) 下载新版不再卡住界面，开始安装时自动关掉设置中心

### 起因
用户反馈「下载过程中就卡住，鼠标转圈」，并追问「出现安装界面后，原来的旧版界面要不要关闭」。

### 定位
- `R_DOWNLOADNEW` 里 `httpGet(...)` 是**同步调用跑在 UI 线程**上的：15 MB 安装包下完之前
  窗口不取任何消息，系统给忙等窗口的指针加转圈，看着就像卡死。
  （对比：词库更新早已是 `CreateThread` + `PostMessage(WM_APP_ASYNC_DONE)`。）
- 安装程序要覆盖 `%LOCALAPPDATA%\WubiIME` 下的 `王的五笔设置.exe`，设置中心自己开着就占着
  目标文件，覆盖可能失败 —— 所以拉起安装程序前必须先把自己关掉。

### 改动
- `manager/manager.cpp`
  - `AsyncResult` 增加 `kind = ASYNC_APP` 与 `path` 字段
  - 新增 `AppJob` / `appDownloadWorker` / `startAppDownload()`：下载、`MZ` 校验、落盘
    `%TEMP%\WangWubiSetup-<ver>.exe` 全在工作线程完成；`g_downloadingApp` 防重复点击
  - `R_DOWNLOADNEW` 由同步下载改为调用 `startAppDownload()`
  - `WM_APP_ASYNC_DONE` 增加 `ASYNC_APP` 分支：成功后 `ShellExecute` 拉起安装程序，
    紧接着 `PostMessage(WM_CLOSE)` 关掉本窗口；失败则照旧在状态栏显示原因
  - 下载中按钮变「正在下载…」，说明文字改为「后台下载中，界面可操作，下完自动关窗安装。」
  - 「如何升级」三条文案改写并缩短：原第三条「完成后本页状态自动刷新」已不成立（窗口会自动关闭），
    另两条也压到不溢出卡片宽度的长度
- `src/brand.h`：新增 1.7.40 版本说明条目

### 验证
- 本地起一个 `TcpListener` 假更新源（`127.0.0.1:8765`，`latest.txt` 报 1.7.99、
  `setup.exe` 用 340 KB 文件按 16 KB / 350 ms 慢速吐），`settings.ini` 加 `[update] appUrl` 指过去
- 点「下载并安装」后每 400 ms 给窗口发一次 `SendMessageTimeout(WM_NULL, 500ms)`：
  下载全程 15 次采样全部 `alive 0ms` —— UI 线程完全没被占用（旧版这里会整段超时）
- 下载完成后窗口自动关闭、临时包 `WangWubiSetup-1.7.99.exe` 落地、`ShellExecute`
  拉起目标进程；关闭瞬间 3 次采样为 `TIMEOUT`（等价于 `WM_CLOSE`→`DestroyWindow` 正在进行），
  之后 `WubiCenter` 进程正常退出
- 三种状态截图：发现新版本、下载中（按钮「正在下载…」）、最新版本 + 如何升级块，文案均无截断
- 测完恢复 `settings.ini`、关掉假更新源、删除临时安装包

## v1.7.39 (2026-12-24) 任务栏点图标可以在显示与最小化之间切换

### 起因
用户反馈「别的软件点任务栏图标能正常显示/隐藏，我们的怎么点也没有用」。

### 定位
- `manager.cpp` 创建主窗口的样式只有 `WS_POPUP | WS_THICKFRAME`，读出来是 `0x94040000`，
  `WS_MINIMIZEBOX` 与 `WS_SYSMENU` 都没置位。窗口是自绘无边框的弹出窗口，
  系统据此判定它「不支持最小化」，任务栏按钮点下去只做激活，不做收起/还原。
- 对照实验（对当时在跑的 1.7.38 实例）：手工 `PostMessage(WM_SYSCOMMAND, SC_MINIMIZE)`
  其实能把窗口最小化（`IsIconic` 变 true），`SC_RESTORE` 也能还原 —— 说明窗口自身状态没问题，
  缺的是让任务栏按这个语义去调度的样式位。

### 改动
- `manager/manager.cpp`
  - 创建窗口时补 `WS_MINIMIZEBOX | WS_SYSMENU`（样式实测变为 `0x940E0000`）
  - `wndProc` 增加 `WM_SYSCOMMAND` 分支，吃掉 `SC_KEYMENU`：加了 `WS_SYSMENU` 后单按 Alt
    会让系统给自绘窗口弹一个系统菜单方框，这里直接拦掉
- `src/brand.h`：新增 1.7.39 版本说明条目

### 验证
- 本地编出 1.7.39，读窗口样式确认 `WS_MINIMIZEBOX`/`WS_SYSMENU` 均已置位
- `PostMessage` 发 `SC_MINIMIZE` → `IsIconic = True`；发 `SC_RESTORE` → `IsIconic = False`
- 截图对比：客户区仍为 800×580，标题栏自绘、圆角与描边无变化，未出现系统边框
- 任务栏真实点击属人工动作，留给用户在装好的机器上验收


### 起因
「软件更新 → 检查更新」永远只回一句「在线更新服务尚未接入」。查证：检查、版本比较、
下载、拉起安装的代码早已写完（`manager.cpp` 的 `R_CHECKUPD` / `R_DOWNLOADNEW`，
`httpGet` 走 WinHTTP，支持 https、跟随重定向、64MB 上限），但更新地址 `appUrl`
只能从 `settings.ini` 的 `[update] appUrl` 读，默认空且安装程序从不写入 ——
所有用户都会落到「地址为空」这条分支，页面等于摆设。

### 改动
- `src/brand.h`：新增 `WUBI_APP_UPDATE_URL`，默认指向
  `https://github.com/whatisnull/wubi-ime/releases/latest/download/latest.txt`
- `manager/manager.cpp`
  - `refreshState()` 里：`appUrl` 为空时填入默认地址；配置成 `off` / `none` 视为关闭在线检查
  - 「检查更新」在地址被显式关闭时文案改为「在线检查已在 settings.ini 里关闭」
- `.github/workflows/build.yml`：打 tag 时在「整理发布文件」里生成固定名 `out/latest.txt`
  （第 1 行版本号，第 2 行该版 `setup.exe` 的 Release 下载地址，UTF-8 无 BOM），随 Release 一起上传
- `tools/ci_check_notes.ps1`：除版本说明外，再校验 `WUBI_APP_UPDATE_URL` 存在且为 https，
  地址偏离约定的 `latest.txt` 时打 `::warning::`
- `README.md`：特性表补「软件更新」一条，新增「软件自身更新」小节（latest.txt 格式、
  自建镜像覆盖方式、`appUrl=off` 关闭、旧版本首次需手动装一次）

### 验证
- `releases/latest/download/<资产名>` 机制实测：`wubi86-1.7.37.txt`、`WangWubi86-1.7.37-setup.exe` 均返回 200，
  `latest.txt` 在生成前返回 404（符合预期，资产尚未存在）
- 打 tag 前先在 v1.7.37 Release 放置测试用 `latest.txt`，用本地编出的 1.7.38 设置中心实点
  「检查更新」，分别验证「发现新版本」与「当前已是最新版本」两条分支

## v1.7.37 (2026-12-24) 补回漏掉五版的版本说明；发版前校验说明是否跟上版本

### 起因
用户发现设置中心「版本说明」页顶部仍写着 `v1.7.31`，日期却是今天，怀疑被谁改坏了。

查证结论：该页正文是 `src/brand.h` 里硬编码的 `WUBI_VERSION_TEXT`，最后一次编辑就是
v1.7.31 那次提交（`72f8ceb`，2026-12-24）。v1.7.31 / 1.7.32 / 1.7.33 / 1.7.36 四个 tag 里
这段文本的 git blob 全是 `c835263` —— 从 1.7.32 起连续五个版本只改代码、没补说明，
所以界面一直停在 1.7.31。

### 改动
- `src/brand.h`
  - 补齐 1.7.32～1.7.36 五条版本说明，内容逐条取自对应提交与 CHANGELOG 的真实记录：
    1.7.32 macOS 移植（IMK）、1.7.33 32 位壳（企业微信等 x86 宿主）、
    1.7.34 通用二进制、1.7.35 不签名不公证、1.7.36 词库源与版本显示
  - 顶部新增 1.7.37 条目，说明这次补漏与新增的校验
- 新增 `tools/ci_check_notes.ps1`：读 `WUBI_VERSION_TEXT` 首条版本号，与本次发布版本比对，
  不一致打印 `::error::` 并 `exit 1`
- `.github/workflows/build.yml`、`macos.yml`：在「注入版本号」之后加「校验版本说明」步骤，
  Windows 与 macOS 两条流水线都拦这道关；该步骤只在 `refs/tags/` 触发，main 分支的编译验证
  不会被版本号差异拖红
- `tools/build_manager.bat`：本地注入版本号时先把四个版本文件备份到 `build\.verinject`，
  编完用备份覆盖回去。原来是 `git checkout` 还原，会把未提交的改动一起冲掉——
  这次就把刚写好的 `src/brand.h` 版本说明冲掉过一次，已改为备份还原

### 验证
- 脚本正反用例：`-Version 1.7.37` → 通过（exit 0）；`-Version 1.7.36` → 报
  「版本说明首条是 1.7.37，本次发布是 1.7.36」并 exit 1
- 本地按 `build_manager.bat 1.7.37` 编译后实机打开设置中心：左上角 `五笔86 · v1.7.37`，
  版本说明页顶部为 `v1.7.37`（带「当前版本」徽章），其下依次 1.7.36、1.7.35、1.7.34…，排版正常

## v1.7.36 (2026-12-24) 在线词库更新改为优先拉取本仓库完整词库

### 起因
设置中心「检查并更新词库」原本四条线路全部指向第三方上游
`KyleBing/rime-wubi86-jidian`（89,256 条），而本机词库有 207,533 条。
实测合并结果恒为 0 新增、0 优化，按钮点下去等于空转。
按用户要求，把本仓库维护的完整词库接成在线更新源。

### 改动
- `manager/manager.cpp`
  - `DICT_MIRRORS` 由 4 条扩为 6 条：前两条为自有源
    （`raw.githubusercontent.com/whatisnull/wubi-ime/main/data/wubi86.txt`、
    `cdn.jsdelivr.net/gh/whatisnull/wubi-ime@main/data/wubi86.txt`），
    后四条保留原 rime 上游作兜底
  - `DICT_SOURCE_NAME` 改为「本仓库 wubi86.txt（完整 20.7 万条）· 兜底：KyleBing/rime-wubi86-jidian」
  - 下载超时 12000 → 20000 ms（完整词库 3.2 MB）
  - 界面文案：「开源词库 · 持续更新」→「完整词库 · 在线同步」；说明改为
    「自动获取作者维护的完整词库（20.7 万条）并合并到本机；」「保留已调校的词频、
    自造新词与扩展词；源不可用时自动切换备用线路。」
- `README.md`：词库章节第 1 条同步为六条线路说明

### 验证
- 自有源实测：raw 200 / 3,214,457 字节 / 1.5 s；jsdelivr 200 / 同字节 / 3.8 s；
  gh-proxy 32.4 s（太慢会白等超时，未入列表）。三者 md5 与仓库 `data/wubi86.txt` 一致
- Windows 真机（DESKTOP-95DN701）重编 `WubiCenter.exe` 后实跑一次：底部提示
  「当前已是最新词库（共 207,533 条），无需更新」；`wubi86.txt` 的 md5 与 mtime
  均未变（按设计，无事可做时不写盘）
- 界面「词库源」一行为最长文案，464 px 区域内完整显示，未裁剪

### 修正：概览页版本号被误读（用户反馈）
状态卡第二行原为 `王的五笔 v1.7.31`，紧贴「已安装」，任何用户都会读成
"已安装的版本是 1.7.31"，而机器上实际装的是 1.7.33。该数字取自
`src/brand.h` 的 `WUBI_VERSION_STR`，是**设置程序自身**的版本常量，
与已装版本无关。

- `manager/manager.cpp`
  - 新增 `installedVersion()`：读 `HKCU/HKLM\...\Uninstall\WubiIME` 的
    `DisplayVersion`（安装程序写入的即安装包版本）
  - `refreshState()` 缓存到 `g_installedVer`
  - 状态卡副标题改为 `已装 v1.7.33 · 本程序 v1.7.36`；两者相同则只显示一个；
    旧安装包未写 `DisplayVersion` 时回退为「品牌 + 程序版本」
- `tools/build_manager.bat`
  - 支持 `build_manager.bat [版本号]`，省略时取最近 git tag
  - 编译前复用 `tools/ci_inject_version.ps1` 注入，编译后自动
    `git checkout` 还原那四个版本文件，工作区保持干净
  - 本地产物版本号不再固定停留在 1.7.31

验证：本地按 `build_manager.bat 1.7.36` 编出的 `WubiCenter.exe`，
文件版本 `1.7.36.0`，界面左上角 `五笔86 · v1.7.36`，状态卡显示
`已安装` / `已装 v1.7.33 · 本程序 v1.7.36`，250 px 区域内完整显示。

### 说明
仓库内 `data/wubi86.txt` 是 LF 版（3,214,457 字节），安装包里的词库是 CRLF 版
（3,421,994 字节），两者行数与条目数一致，合并后仍是 207,533 条，不产生差异。

## v1.7.35 (2026-12-24) 分发策略调整：macOS 不再走证书签名与公证

### 决定
用户指令：「以后 mac 都不用证书的方式搞了」。即 macOS 分发包永久放弃
Developer ID 签名 + notarytool 公证这条路线，改为：

- app 用 **ad-hoc 签名**（`codesign --sign -`）
- pkg **不签名**，直接分发
- **不公证**、不打 staple

代价是 `spctl` 评估为 `rejected`，用户首次安装要**右键点 pkg →「打开」→ 再点「打开」**；
此后每次覆盖升级安装不再需要额外操作。好处是打包不再依赖钥匙串证书、CI 不需要 Apple API Key。

### 改动
- `platform/macos/package.sh`
  - `SKIP_SIGN="${WUBI_SKIP_SIGN:-0}"` → `:-1`，**默认即无证书路线**，不用每次手动传环境变量
  - 头部注释与分发流程说明按新策略重写
  - 公证段改为先判 `SKIP_SIGN`，未签名模式直接打印「跳过公证」并返回，不再误报「找不到 ASC API Key」
  - 旧签名/公证代码保留为可选路径：`WUBI_SKIP_SIGN=0` 时仍按原流程走，缺证书则明确报错提示改用默认方式
  - dmg 内 `安装说明.txt` 首步由「双击（未签名版本请改右键）」改为明确的「右键点 pkg →「打开」→ 再点「打开」」
- `platform/macos/README.md`：新增「分发策略与已知限制」，明确不签名不公证、`rejected` 属预期、首次安装需右键打开
- `README.md`：macOS 段补同样的分发口径，目录说明里 `package.sh` 改为「默认不签名」

### 修正：首次放行的操作路径（重要）
原先在天 `README`、`platform/macos/README.md` 和 dmg 内 `安装说明.txt` 里把放行方式写成
「右键点 pkg →「打开」→ 再点「打开」」——这是 macOS 14 及更早的路径。
macOS 15 Sequoia 起 Apple 已取消右键绕过，官方文档（macOS 26 使用手册）只保留一条路径：

1. 双击 pkg，弹出「Apple 无法验证…」，点「完成」
2. 系统设置 → 隐私与安全性 → 向下滚到「安全性」
3. 点「仍要打开」，输入开机密码
4. 警告框再出现时点「打开」

放行一次后系统会把该 App 记为例外，后续升级不再拦。三处文案已统一改正。

### 验证
不带任何环境变量直接 `./platform/macos/package.sh`，输出：

```
== 应用签名：-
== 安装包签名：
== 未签名 pkg（跳过 productsign，安装时需右键打开）
== 未签名模式：跳过公证（首次打开需右键「打开」）
```

产物 `WangWubi86-1.7.31.pkg`（1.6M）+ `.dmg`（2.3M），全程未读证书、未连 Apple 服务。


## v1.7.34 (2026-12-24) macOS 通用二进制：Intel 与 Apple Silicon 都原生跑


### 起因
用户指出「macOS 还要分是不是 Intel / M 芯片，这个也要都支持」。检查已发布的 v1.7.33 包，
里面两个二进制都只有 x86_64：

```
wubi-register  单一架构 x86_64 (Intel)
WangWubi86     单一架构 x86_64 (Intel)
```

根因是 `build.sh` 的 `ARCH="$(uname -m)"`——取当前机器架构，而 CI 跑在 `macos-15-intel` 上，
所以只会编出 Intel 版。M 芯片用户装上去只能靠 Rosetta 2 转译运行，没装 Rosetta 就直接加载失败。

### 修法
- `build.sh`：`ARCHS="${WUBI_ARCHS:-x86_64 arm64}"`，一次 `clang++` 传多个 `-arch` 生成 fat 二进制。
  单架构可覆盖（`WUBI_ARCHS="arm64"`）。编译后逐个断言架构存在，缺一个就 `exit 1`。
- `package.sh`：注册工具 `wubi-register` 的架构**从 app 二进制用 `lipo -archs` 反推**，
  而不是各自读环境变量，避免两处配置漂移导致 app 是双架构、注册工具却是单架构。
- `.github/workflows/macos.yml`：「校验产物」与「整理发布文件」两处都加 `lipo -archs` 断言，
  任一架构缺失直接失败；新增 `macos-arm64-selftest` 作业，在 Apple Silicon runner（`macos-15`）
  上真跑一遍引擎自检。
- 新增 `platform/macos/test_engine.sh`：把引擎命令行自检（词库加载 / 按键状态机 / 候选排序）
  做成脚本，本地与 CI 共用。

### 验证（Intel 主机实测）
- 编译：`clang++ -arch x86_64 -arch arm64` 在 Intel 主机上可直接出 fat 二进制（1m40s）。
- 结构：`Mach-O universal binary with 2 architectures`，702KB（单架构 348KB）。
- 部署目标：x86_64 `minos 10.15`、arm64 `minos 11.0`（clang 自动 clamp，无需分开写）。
- 依赖：两架构完全一致的 10 个系统库（Cocoa / InputMethodKit / CoreText / Foundation / AppKit /
  CoreFoundation / CoreGraphics / libobjc / libc++ / libSystem），没有第三方依赖。
- 签名：`Format=bundle with Mach-O universal (x86_64 arm64)`，ad-hoc，`valid on disk`，
  `satisfies its Designated Requirement`。
- 引擎：`test_engine` 六组用例全过（`vbg`→好、`wqiy`→你、逗号转中文、退格回退、Esc 取消、
  z 键不接管），词库 207536 条，init 221–252 ms。
- 打包：pkg 1,724,878 字节（单架构 1,607,896，增量 ≈117KB），dmg 2,388,177；
  `pkgutil --expand-full` 拆开确认载荷里 `WangWubi86` 与 `wubi-register` 均为 `x86_64 arm64`。

### 说明
CI 打包仍在 Intel runner（能一次编出双架构）。arm64 的运行验证由新增的
`macos-arm64-selftest` 作业在 Apple Silicon runner 上实跑：`runner 架构: arm64  macOS 15.8.3`，
`init: OK, 词库条目=207536, 耗时=419 ms`，六组用例全过，与 Intel 本机结果一致。

### 附带修复：macOS 发布说明一直没写进 Release
v1.7.33 的 macOS 流水线在「补充 macOS 发布说明」步骤失败（`gh: Not Found (HTTP 404)`），
根因不是权限、不是并发、也不是 draft——**GitHub 根本没有 `PATCH /releases/tags/{tag}` 这个端点**，
按 tag 的地址只支持 GET，PATCH 必须用数字 `release_id`。

改为：先 `GET /releases/tags/{tag}` 取 `id`，再 `PATCH /releases/{id}`。
逻辑抽到 `.github/scripts/macos_release_notes.py`（仅标准库、幂等、带重试、失败打印 HTTP 码与响应体）。
同时把 macOS 段并入 `build.yml` 的 body 模板，正常发版不再依赖事后补写。

---

## v1.7.33 (2026-12-24) 补齐 32 位壳：企业微信等 x86 宿主可用

### 起因
用户反馈「昨天反复存在的，有些历史窗口，不能使用，今天我又复核了一下，企业微信还是不行，
重启了企业微信也还是不能使用咱们的输入法」。现场表现确认为 **A 类：按 Win+Space 根本切不过去、
输入法列表里选不中**，不是"能切但打不出字"，也不是"有候选窗但上不了屏"。

### 根因（三处叠加，逐项实证）
1. **32 位 COM 注册整棵缺失**：`HKLM\SOFTWARE\Classes\WOW6432Node\CLSID\{5BA8DF07-…}\InprocServer32`
   不存在，而 `WOW6432Node\Microsoft\CTF\TIP\…\LanguageProfile` 反而是完整的 ——
   这正是"列表里看得见、选中了加载不了"的形态。
2. **没有 32 位 DLL**：`build/` 下三份产物全是 x64；`WXWork.exe`（企业微信主壳，窗口类 `WeWorkWindow`）
   是 x86，永远加载不了。
3. **x86 宿主只读 WOW6432Node**：Win+Space 的列表按前台进程位数过滤，32 位进程看不到 64 位注册的 TIP，
   所以列表里直接没有条目。

顺带查清另外两件事：`WXWorkWeb.exe`（x64 的 CEF 子进程）其实**已经**加载了 `WubiIME.dll`，说明 64 位路径是通的；
`WubiIME\1.6.0`、`1.7.2`、`1.7.26` 三个旧目录早被删除，但飞书 / explorer / Kiro 的旧进程仍持有映射 ——
这就是"手动删目录提示文件正在使用"的来源，重启对应程序即可释放。

### 修法
- **新增 32 位构建**：`tools/build_mingw_x86.ps1`，i686 工具链 14 单元并行编译 `WubiIME_x86.dll`（约 10 秒，
  对比 64 位串行 30 分钟）。源码本身是位数干净的：没有 `#ifdef _WIN64`、没有指针截断，
  `ULONG_PTR` / `GetWindowLongPtr` 用法正确；IPC 协议全 `uint32` + UTF-16 长度前缀（`std::wstring` 在 Windows
  上 32/64 位都是 2 字节 wchar_t），故 **32 位壳可直接连 64 位引擎，引擎无需重编**。
- **安装程序**：新增资源 `106` 内嵌 32 位壳；`--register-machine` 辅助进程额外用 `SysWOW64\regsvr32 /s` 注册
  （本进程是 64 位，`LoadLibrary` 加载不了 32 位 DLL，必须交给 32 位进程；32 位进程写 HKLM\Software 会被自动
  重定向到 WOW6432Node，正好落在该去的地方）；卸载时先 `regsvr32 /u` 再无条件 `RegDeleteTree` 兜底，
  不留指向已删文件的死链接；安装/修复的跳过判断改为 64、32 两份视图**分别**检查，避免"64 位已注册就跳过提权、
  32 位永远补不上"。
- **CI**：装 `mingw-w64-i686-gcc`，新增 32 位编译步骤，产物校验加入 `build/WubiIME_x86.dll`。

### 踩坑
MSYS2 的 g++ 依赖 `mingw32\bin` 下的运行时 DLL，不把该目录放进 PATH 就会因找不到 DLL 直接启动失败，
表现为 **14 个编译单元全部空日志 + 非零退出码**（不是编译错误，是进程没起来）。现改为先注入 PATH、
再试跑一次 `--version` 自检，失败原因能直接打出来。

### 验证
- 32 位冒烟程序实测 `LoadLibraryW` → `DllGetClassObject` → `CreateInstance` 全 `S_OK`；
  依赖全部命中 `SysWOW64`（UCRT 走 API Set，`-static` 静态链接，无第三方 DLL）。
- CI 产出的 `WangWubi86-1.7.33-setup.exe` 用 `FindResource` 打开，确认资源 `106` = 2,908,367 字节。
- 真机：注册后企业微信**无需重启主程序**，新起的 32 位子进程立即能切到「王的五笔」并正常打字（用户实测确认）。

---

## 设置中心内部更新（2026-12-23，不占版本号，只替换设置程序 exe）

### 1. 单实例：设置窗口不再能多开
用户反馈「设置的页面，可以多开，感觉好奇怪呀，这么低级的问题不应该存在的」。
根因：`wWinMain` 里没有任何实例约束，每双击一次就完整启动一个进程。
修法：在 GDI+ 初始化之前 `CreateMutexW(nullptr, FALSE, L"Local\\MoMaWubiCenter_singleton")`，
`GetLastError()==ERROR_ALREADY_EXISTS` 时 `FindWindowW(L"MoMaWubiCenterWindow")` 找到已有窗口，
`IsIconic` 则 `SW_RESTORE`，再 `SetForegroundWindow`；抢不到前台就用 `FlashWindowEx` 闪任务栏。
第一个进程刚建互斥体、窗口还没创建时会有几十毫秒空窗，所以查找做了 15 次 × 80ms 重试。
实测：连开三次进程数恒为 1，第 2/3 次 exit=0；先最小化再启动，窗口恢复且成为前台窗口。

### 2. 「个人说明」页补作者信息与头像
用户要求「软件缺少作者的姓名(Wang.)，联系方式（whatisnull@icloud.com），头像（从简约直播的那个会话里找wang.照片）」。
- 头像取云主机 `~/Doubao/chats/38457522065663490/about_w.jpg`（480×480、87,045B，
  即 2026-12-01 打进简约直播 APK v3.24 的同一张原图），落在 `manager/res/about_w.jpg`，
  以 `3 RCDATA` 嵌入，`IDR_AVATAR_JPG` 经 `loadPngRes` 载入 `g_avatar`。
- 圆裁用 `GraphicsPath` + `SetClip(&cp, CombineModeIntersect)`，之后 `SetClip(view, Replace)` 还原。
  原图为「头到胸口」、人脸落在上半，故取 `src = (40, 0, 400, 400)` 的方形窗口再缩到 56px 圆，
  人脸正好居中且不变形（第一版画整图，脸贴顶被圆切到，已改）。
- 文本：`WUBI_ABOUT_TEXT` 顶部新增 `## 作者` 一节，「反馈与建议」补上邮箱。

---

## v1.7.26 (2026-12-23) 设置程序跟随系统主题 + 灰色边框找到真正时机

### 起因
用户两条诉求：「我在 dock 栏上点击这个五笔，它的边框就会出现灰色的边框，我也测试好其他好多软件，都没有这种现象，为什么我们的会有」，
以及「主题跟随系统，这个在设置里能不能也生效，默认就是跟随系统」。
1.7.25 曾删掉 `render()` 里自绘的 1px `strokeRound`，但**灰边依旧**，说明判断不完整 ——
真正的问题不在自绘，而在系统重画非客户区的那一瞬。

### 灰边框的根因与修法
- **根因（时序）**：`applyOpaqueFrame()` 只在 `CreateWindowExW` 之后、`ShowWindow` 之前调用一次。
  那时窗口还没真正上屏，DWM 尚未给它建 frame，`DWMWA_BORDER_COLOR(34)=DWMWA_COLOR_NONE`
  这条设置会被丢弃；之后激活状态一变（从任务栏点回来），系统就按默认灰色给窗口画了一圈边框。
- **根因（消息）**：`WM_NCACTIVATE` 没有单独分支，落到 `DefWindowProcW`，
  系统在激活/去激活时重画非客户区，正好把边框画回来。
- **修法（三层）**：
  1. `WM_NCACTIVATE` 直接 `return TRUE`，并在此之前重下一遍 DWM 外观属性，不给系统画的机会；
  2. 把「只设 DWM 属性」抽成 `applyDwmLook()`，`WM_ACTIVATE(WA_ACTIVE)` 时再下一次 ——
     覆盖「窗口已上屏、DWM 已建 frame」这个正确时机；
  3. `ShowWindow` 之后补一次 `applyDwmLook()`。
- `WM_NCCALCSIZE` 的 `wp==0` 分支原来 `break`（交给 `DefWindowProc` 重算边框），改为也 `return 0`。
- **保留 `WS_THICKFRAME`**：DWM 投影依赖它，去掉会失去阴影、窗口贴在桌面上。圆角仍交给
  `DWMWA_WINDOW_CORNER_PREFERENCE(33)=DWMWCP_ROUND`，不自绘、不做区域裁剪。

### 设置程序界面跟随主题（原来只有候选窗预览跟随）
- 原来全文件 132 处 `Col(...)` 硬编码浅色，`theme` 只作用于「候选窗预览」和外观页选项高亮，
  设置程序自己永远是一张白脸。
- 收敛成 `struct UiPalette`（37 个语义字段：bg/card/cardSoft/side/border/text/textSub/textMuted/
  textFaint/accent/accentDeep/accentSoft/accentBorder/success/successSoft/warn/warnSoft/danger/
  dangerSoft/chipBg/closeHover/scrollTrack/scrollThumb/shadow/btn*/btnPri*）+ 全局 `g_pal`，
  `buildUiPalette(bool dark)` 两套赋值，`render()` 开头按
  `theme==2 || (theme==0 && systemDark())` 选一套。
- 改造覆盖：`drawButton`、`drawSidebar`、`drawHeader`、`drawMsg`、`drawOverview`、`drawLook`、
  `drawDict`、`drawUpdate`、`drawTextPage`（含版本卡/chip/分节/项目符号/滚动条）、`render()` 外层
  （`g.Clear`、投影、`fillRound` 卡片）。
- `drawMiniCandidate` 保持自带 dark 逻辑 —— 它预览的是候选窗主题，与设置程序主题可以不同。
- 系统切深浅色：`WM_SETTINGCHANGE` 且区域名为 `ImmersiveColorSet`、或
  `WM_DWMCOLORIZATIONCOLORCHANGED` 时，若 `theme==0` 立即 `render()`，不用重开。
- `theme` 三档 0/1/2 对应 ini 的 `auto/light/dark`，**默认 `auto`（跟随系统）**，
  新装或点「恢复默认」即为跟随系统。

### 验收方式（新增两件工具，可复用）
DWM 合成下屏幕 `BitBlt` 与 `PrintWindow` 都取不到窗口真实内容（实测抓窗口区域恒为纯白，
而桌面能抓到深色，说明抓取链路本身是通的）。改为让程序自己把渲染用的那张 DIB 交出来：
- `WUBI_RENDER_DUMP=<png 路径>` 环境变量，`render()` 结束时把当前帧存成 PNG，
  路径里的 `{p}` 会替换成页号。平时不设该变量则完全不执行这段逻辑。
- `tools\dump_pages.ps1 -Theme dark|light`：设好 ini 主题，用 `PostMessage` 点侧栏逐个切页，
  把 6 个页面各导一张。本次 6 页 × 深浅两套全部导出核对通过，浅色与改造前一致。
- `tools\probe_border.ps1` / `probe_border2.ps1`：窗口四边与内部像素探针（保留作参考）。

### 已知限制
系统画在窗口矩形外侧的那圈边不属于窗口自绘内容，**抓图拿不到**，只能从消息与 DWM 属性上堵；
最终是否消失需在真机上从任务栏点一次确认。

## 词库：新增古诗词整句 5942 条（2026-12-23，数据更新，不占版本号）

### 起因
用户问「雄关漫道真如铁，这种的句子，词库有没有，有些大厂的输入法会有 duiq 就可以打出来」。
实测 6 句经典诗句全部打不出来 —— 原词库 201607 条里 5 字以上只有 453 条，全是「大幅增长」
「增长速度」这类词组，**古诗词整句为零**。

### 编码规则（已实测核对，与词库既有规则一致）
5 字及以上 = 前三字首码 + 末字首码。`duiq` = 雄(dcw→d) 关(ud→u) 漫(ijlc→i) 铁(qr→q)，
与「三道沟」= 三(dg→d) 道(uthp→u) 沟(iqc→iq) 撞码 —— 7 字长句与 3 字词撞码是必然的，
大厂的处理方式是排权重。

### 语料与生成（`tools\build_poetry_dict.ps1`）
- 源：chinese-poetry（jsDelivr）—— `蒙学/tangshisanbaishou.json` 1531 段、
  `蒙学/qianjiashi.json` 598 段、`宋词/ci.song.0.json` 1000 首。
  `ci.song.1.json` / `ci.song.2.json` 在该仓库不存在（404），宋词实际只覆盖 1000 首；
  chinese-poetry-zhCN 的简体唐诗路径全 404。
- 拆句按 `，。！？；、：,.!?;:\s“”‘’（）()《》` 分切，繁转简用
  `Microsoft.VisualBasic.Strings.StrConv(..., SimplifiedChinese, 2052)`。
- **StrConv 不处理异体字**，源里「牀前明月光」会漏成 `nuji` 与「床前明月光 yuji」并存
  （实测 9 条）。补 27 项异体字映射（牀→床、裡/裏→里、衹→只、麽→么、喫→吃、儘→尽、
  牠→它、纔→才、餘→余、髮→发、鬥→斗、麪/麫→面、鷄→鸡、羣→群、峯→峰、慾→欲、
  敍→叙、敎→教、卽→即、旣→既、覩→睹、麤→粗、衆→众、煖→暖、窻/牕→窗）。
  「著」有风险（著名 / 著衣）故不入表。
- 输出 `data\poetry.dict` **5930 条**，另手补 29 条宋诗名句（`data\poetry_extra.txt`）：
  「人生自古谁无死」「山重水复疑无路」「不识庐山真面目」等 —— 宋诗不在唐诗三百首/千家诗
  选本内，语料天然缺；用户举例的「雄关漫道真如铁」「而今迈步从头越」是 1935 年作品，
  开源古诗词库同样没有，一并手补。
- **异体字清洗踩了三轮坑，结论值得记下来**：
  1. `StrConv` 只处理标准繁体，**异体一律不处理** —— 逐字实测：`為→为`、`裡→里`、`祇→只`
     会转，而 `爲`、`於`、`綫`、`槪`、`啓`、`旣`、`卽`、`牀`、`羣`、`峯`、`窻`、`鷄` 全部原样返回。
     手工补 68 项映射才清干净（含 `爲→为` 78 条、`於→于` 16 条）。
  2. GB2312 判据不可用：.NET 的 `gb2312` 实际回退到 GBK(936)，所有异体都能编出双字节，测不出来。
  3. 极点五笔原生词库当基准也不可用：它收录 20901 字，本身就带异体。
  4. 最终用 **Unihan `kSimplifiedVariant`**（`build\unihan\Unihan_Variants.txt`，6838 组）逐字比对，
     但**绝不能照单全收**：`覆→复`（把「露草覆寒蛩」改成「露草复寒蛩」）、`藉→借`、`瑙→𰡻`、
     `譁→𲂊`、`徵→征`（会误伤「宫商角徵羽」）全是坏的，一律设黑名单。
     只取 15 项「繁体→常用简体」安全映射：`璫→珰`、`鶺→鹡`、`鴒→鸰`、`虯→虬`、`蝟→猬`、
     `竈→灶`、`澦→滪`、`鵷→鹓`、`曨→昽`、`飀→飗`、`籙→箓`、`嶢→峣`、`颻→飖`、`颭→飐`、
     `譁→哗`、`蹟→迹`。
  5. 剩 12 个繁体（`貙`/`摐`/`騧`/`諕`/`澒`/`撝`/`鶄`/`壈`/`嚬`/`軿`/`殢`/`鵁`）的规范简体落在
     **扩展 B 区**（`䝙`/`𪭢`/`䯄`…），五笔字根表没码、用户也打不出来，替换只会更糟 ——
     改为连同那句冷僻诗一起剔除（共 11 条）。终态 44 字扫描**全部清零**。

### 权重策略（关键，第一版是错的）
第一版按长度给 30/42/36，实测扫描全部 121097 个码位后发现：
**2780 个码位被诗句占据首位，其中 41 个把权重 30~40 的常用词顶到第二位** ——
`khtf`→「路上行人欲断魂」盖住「中午」、`tgkm`→「行到中庭数花朵」盖住「管理员」、
`fkuc`→「雨足郊原草木柔」盖住「鼓」。日常打字会被打扰。

改为：**诗句基准 7.0**（低于主流常用词 8/10，高于生僻组合 4），只在独占码位时排第一；
用户明确点名问过的 6 句（雄关漫道真如铁 / 而今迈步从头越 / 人生自古谁无死 / 床前明月光 /
山重水复疑无路 / 海内存知己）单独抬到 **55** 保证第一。重扫结果：
占首位码位 673 个，**顶掉权重 ≥30 常用词的降到 0**。

### 合并（`tools\merge_poetry_dict.ps1`）
备份 `data\wubi86.pre-poetry.txt` → 追加 → 同步 `build\data\wubi86.txt` 与
`%LOCALAPPDATA%\WubiIME\data\wubi86.txt`。**幂等**：以「床前明月光\t」为探针，检测到已追加
就从备份还原后重来（第一版用 `Select-String -SimpleMatch` 检测失效，导致重复追加一遍、
同一句出现 55.0 与 42.0 两条，已改用 `ReadAllText().Contains()`）。

词库 201607 → **207537 行（+5930，+2.9%）**，3,416,064 字节。
长度分布：5 字 2206、6 字 356、7 字 3331、8 字 11、9 字 6、10 字 4、11 字 1
（五言/七言古诗本身就只有这两种句长）。

### 实测
`duiq`→雄关漫道真如铁(55) 2.三道沟(8)、`wttg`→人生自古谁无死(55) 2.余生(10)、
`yuji`→床前明月光(55)、`imdn`→海内存知己(55)、`mtik`→山重水复疑无路(55)、
`khtf`→中午(40)（常用词保住）、`tgkm`→管理员(40)。引擎 `dictEntries=207548`。

### 副作用与已知边界
- 7 字句 `textW=112px`，`cells=ceil((38+112)/104)=2` → 占 2 格、在格内完整绘制，
  不截断、不撑宽窗口（`cardW` 恒为 5 格 = 548+padding）。
- **在线词库更新不会覆盖诗句**：`mergeDictWithLocal` 只增不删、权重取大。
  只有用户主动「导入本地词库」走 `deployDictFile` 整表替换（有 `.bak` 备份，属预期）。
- 语料里带一些非名句的完整句（如「吹去乱红犹落」），权重 7.0 不抢位置，不影响使用。

## v1.6.2 (2026-12-23)

### 单字母候选分层：一级简码置顶，并列出该键能打出的常用字
- 病根有两层：①词库只收录了字根字（`一 g 20`、`王 g 10`、`金 q 10`），标准一级简码字根本没录入；
  ②`dict.cpp` 构建"首字母→高频单字"桶时按 **同码内相对权重** 排序，4 码生僻字（如 `璻 gnyf 50`）
  反而冲到第一位 —— 这就是"按 q 只出一个金""g 只出王"的原因。
- 按五笔"码长即频率"的分层逻辑修复：
  - 词库补齐 25 个标准一级简码，权重置 `1000000`；
  - 单字母 key 下其余字根字权重置 `500000 + 原权重低位`；
  - `firstSingles_` 桶只收最短码长 ≤3 的字，2 码 `8000+` / 3 码 `7000+`，滤掉 4 码生僻字。
- 实测：`q → 我/金/铁/外/久/儿/针/争`、`g → 一/王/珠/与/现/玉`、`x → 经/弓/纪/给`、`e → 有/月/妥/乳`。

### 补齐 TIP 能力分类 + 实现 ITfTextInputProcessorEx（沉浸式宿主切不过去的根因）
- 病根：`register.cpp` 只注册了 `TIP_KEYBOARD` + `DISPLAYATTRIBUTEPROVIDER` 两个能力分类，
  微软五笔注册了 10 个。其中 `IMMERSIVESUPPORT` / `UIELEMENTENABLED` / `SYSTRAYSUPPORT`
  是 Chromium / Electron / UWP 判断"该 TIP 能否在沉浸式场景激活"的依据。
  同时 `WubiTextService` 只实现 `ITfTextInputProcessor::Activate`，没实现
  `ITfTextInputProcessorEx::ActivateEx` —— 沉浸式宿主 `QueryInterface` 拿不到该接口就判激活失败，
  典型表现是输入法列表里看得见、就是切不过去（豆包、Kiro 这类 Electron 应用）。
- 修复：
  - `common.h` 增加三个 caps GUID；`register.cpp` 的注册表写入与
    `ITfCategoryMgr::RegisterCategory` 同步补齐（`Category\Category\{cap}\{clsid}` +
    `Category\Item\{clsid}\{cap}`，与微软五笔结构完全一致）。
  - `wubi_tsf.h` 补 `ITfTextInputProcessorEx` 定义（IID `{6D8DB1E3-5B5C-44A8-8F3C-F4F77DCF6F1B}`），
    类主接口改为继承它；`wubi_tsf.cpp` 实现 `ActivateEx`（转调 `Activate`）并让 `QueryInterface`
    支持该 IID；`guids.cpp` 补该 IID 实体。
- 部署方式：**沿用同一个 CLSID**（`{B94C242B-…}`），DLL 装进 `1.6.2\` 再把 `InprocServer32`
  指过去。好处是输入法列表里仍是同一个「王的五笔 86」，不会冒出重复条目；已加载旧 DLL 的进程
  继续跑旧壳不受影响，而**从未加载过我们 DLL 的进程（豆包、Kiro）下一次切换即加载新 DLL**。
- 验证：`CoCreateInstance(CLSID, IID_ITfTextInputProcessorEx)` 返回 `S_OK`（IID 与接口实现均正确）；
  5 个能力分类在 `Category\Category`、`Category\Item`、`Classes\CLSID\…\Category` 三处齐全。

### 两字词自动组词（`avlk` → 切回 这类词库外词组）
- 病根：`avlk` 是合法的五笔两字词编码（切 av + 回 lk），但词库里没有「切回」这一条，
  `lookup` 返回 0 条 → 打不出来。而且**这不是补词能解决的**：连 jieba 34.9 万词表都没有收录
  「切回」，任何静态词库都不可能收全所有两字组合。
- 做法（对齐大厂的"编码组词"兜底）：
  - `Dictionary` 新增 `prefixSingles_`（1~2 码前缀 → 该前缀下能打出的常用单字，只收最短码长 ≤3 的字）；
  - 新增 `headFreq_` / `tailFreq_`：统计每个字在词库中作**词首/词尾**的累计权重，作为 bigram 的近似；
  - 新增 `combineTwoChar(code)`：4 码时取「前 2 码的字」×「后 2 码的字」，首字按作词首倾向、
    尾字按作词尾倾向排序，组合分为两者之和；
  - `ranker.cpp`：**只在 4 码精确查不到词时**启用（不污染已有词条），最多给 6 个候选，
    基础分 1.0（低于真实词条 6~20），选中后靠 `Learner` 的点击调权自然前移。
- 第一版踩的坑：桶截断到 12 且同分并列，`lk` 前缀下「回」被挤出候选，只组出「切加/切贺」。
  加 head/tail 统计 + 桶放到 40 后修正。
- 实测（`tools\t_rank.exe` 端到端跑 `rankCandidates`）：
  - `avlk` → **1.切回** 2.切架 3.切加 4.萧回 5.切驾 6.萧架
  - `lkiu` → 回滚 / 圆润 / 回溯（精确命中，未受影响）
  - `q` → 我 / 金 / 铁…，`g` → 一 / 王 / 珠…（单键分层保持）
- 只改引擎，未换 CLSID：重启 `WubiEngine.exe` 即生效，宿主程序无需重启。

## v1.6.0 (2026-12-23)

### 架构重构：薄壳 + 独立引擎进程（对齐微软五笔 / 搜狗）
- **问题**：1.5.x 把编码状态机、词库、排序、学习全塞在 `WubiIME.dll` 里。TSF DLL 由每个宿主进程各加载一份，
  于是 chrome / explorer / 钉钉 / Kiro / Notepad++ 各持一份旧代码与旧词库；升级后**必须重启每一个打过字的程序**
  才生效，实测本机同时存在 12 个宿主、4 个不同路径的旧 DLL 副本，用户以为"输入法坏了/被卸载"。
- **现在**：
  - `WubiIME.dll` → 薄壳。只做：收键（`ITfKeyEventSink`）、转发、内嵌预编辑、画候选窗、上屏。
  - `WubiEngine.exe` → 独立引擎进程（无窗口，单实例互斥体）。持有词库、编码状态机、候选排序、点击调权、新词发现。
  - 通信：命名管道 `\\.\pipe\WubiEngine_v1`，帧格式 `[u32 长度][u32 类型][UTF-16 负载]`；
    消息 `HELLO / KEY / FOCUS / PING / PICK`，请求-应答带 500ms 超时，失败即断开重连。
  - 引擎按需自启：壳首次按键连不上管道时 `CreateProcess` 拉起同目录 `WubiEngine.exe` 并重试。
  - 引擎异常退出后，宿主**无需重启**：下一次按键自动重新拉起（实测杀了引擎继续打字即恢复出词）。
  - 多宿主共享一个引擎实例，词库与学习记录只加载一份。
- 新增源码：`src/ipc.h` `src/ipc.cpp`（协议 + PipeClient/PipeServer）、`src/core.h` `src/core.cpp`（`InputCore`
  纯逻辑内核，不依赖 TSF）、`src/engine_main.cpp`（引擎主程序）、`src/model.cpp`（`CandidateModel` 拆出共用）。
- 构建：新增 `tools\build_engine.bat`（产出 `build\WubiEngine.exe`，`-mwindows -municode -static`）；
  `tools\build_mingw.bat` 同步精简源列表。
- 安装程序内嵌并释放 `WubiEngine.exe`（资源 104），步骤文案改为「释放输入法内核与输入引擎」；
  引擎文件被占用时按"改名 → 写新 → 删旧"替换，可原地升级。

### 换壳升级不再要求重启任何程序（换 CLSID 方案）
- 病根：TSF 输入法 DLL 被加载进每个宿主进程，同一 CLSID 的旧 DLL 在进程内无法替换，
  这才是"改个输入法还要关掉浏览器/IDE"的原因。
- 做法：改壳时**换一对新的 CLSID + Profile GUID**，并把 DLL 装到独立版本目录
  `%LOCALAPPDATA%\WubiIME\<版本>\`。系统把它当成"另一个新输入法"，用户切过去时程序
  重新 `CoCreateInstance` → 重新 `LoadLibrary` 新目录的 DLL，**已打开的程序无需重启**，
  只需在 Win+Space 里选一下新条目。
- 本次落地的 GUID：CLSID `{8E4A7C19-3D62-4F85-B71A-C05D9E2F4B83}`、
  Profile `{A17B5D93-6E48-4C20-9F31-7B8D2E5A6C04}`，显示名 **「王的五笔 86」**；
  安装后自动把旧 CLSID 条目从输入法列表摘除（`InstallLayoutOrTip(..., ILOT_UNINSTALL)`），
  旧注册与旧文件保留在磁盘，可回退。
- 新增 `tools\upgrade.ps1 -Version x.y.z`：生成新 GUID → 改 `common.h` → 编译引擎与薄壳 →
  部署到新版本目录 → 提权注册 → 加入输入法列表 → 摘掉上一版条目 → 记录状态到
  `tools\.tip-version.json`。以后改壳只跑这一条命令。
- 分工固化：**改引擎（编码/候选/词库/排序）不换 GUID**，重启 `WubiEngine.exe` 即可；
  只有改壳才换 GUID。

### 实测（1.6.0，换 CLSID 后）
- 新记事本进程在 Win+Space 切到「王的五笔 86」**一次即生效**，进程内加载的是
  `1.6.0\WubiIME.dll`（不是旧路径）。
- 该实例连续输入：`lkiu` + 空格 → **回滚**；`utkk` + 空格 → **产品**，无字母漏出。
- 输入法列表收敛为：微软五笔、**王的五笔 86**（旧条目已移除）。
### 实测（Notepad++ 双宿主，真机）
- 词组：`lkiu` → **回滚**、`utkk` → **产品**、`vtww` → **群众**，均正常上屏。
- 剪贴板：`Ctrl+V` 粘贴中文正常；`Ctrl+C` 全选复制内容与文档一致。
- 中英切换：Shift 单击 → 英文（`abc` 小写直出），再单击 → 回中文（`zh=1`）。
- 多宿主：两个 Notepad++ 进程同时输入，`WubiEngine.exe` 进程数恒为 **1**。
- 容错：任务管理器杀掉引擎 → 原宿主继续打字，引擎自动重启并正常出词。
- `python tools\verify.py` 全绿；版本号统一为 **1.6.0**（`WUBI_VERSION` / `WUBI_VERSION_STR` / 资源 1.6.0.0，
  修正 `brand.h` 长期停留在 1.5.2 的不一致）。
## v1.5.6 (2026-12-23)

### 词库扩容 + 脏数据修复
- 词条 **91,453 → 129,671（+42%）**：合并 Rime 拼音简体词表与 jieba 中文词表（34.9 万词），
  按词性排除人名(nr)/虚词，按长度设最低词频门槛，剔除「杜鸣心」「路上车」这类噪音；
  编码按五笔86 词组规则自动合成（2字各前2码 / 3字前1+1+末2 / 4字各首码）。
- 修复词库脏数据 587 条：极点词典里存在与简码链不匹配的单字编码（如 `品 cccc`、`众 cccc`），
  旧逻辑「取最长编码」会被它们污染，进而让 `phraseCode()` 给学习到的新词生成错误编码。
  现在构建期（tools/expand_dict.py）与运行期（dict.cpp）都按「与简码构成前缀链」校验，
  只接受 `a → aaa → aaaa` 这种合法升级，互不为前缀的一律丢弃。

### 实测数据
- 高频词覆盖（jieba 词频排序，非人名词）：前 500 / 1000 / 3000 名 **100% 可打出**，前 10000 名 99.99%，
  首位命中 489/968/2741/8412。
- `lkiu` → 回滚 / 圆润 / 回溯（微软五笔同码出 圆润/回滚/回溯，词条已齐，仅权重次序不同）。
- Chromium 宿主张组 6/6：lkiu→回滚、utkk→产品、vtww→群众、ftjg→老师、umkk→商品、khlg→中国。
- Notepad++：lkiu→回滚、utkk→产品。
- 综合回归全绿：单独成词、连打、中文标点、数字混排、Shift 切英文/切回、提交落字。
# 版本说明（CHANGELOG）

## v1.5.5 — 2026-12-23

### 修复：绝大多数词组（多字词）根本打不出来 —— 本轮最关键缺陷
- 根因：输到「中间码」时该编码在词库里没有完整词条，例如「工作」= `aawt`，打到 `aaw` 时
  表里查不到词条；旧逻辑把这种情况当成「无效编码」，**立刻把已输入的编码字母原样上屏**，
  第 4 码再也没机会输入 → 凡是中间码不命中的词组（工作/可以/计算机/中国…）永远打不出来。
  只有中间码恰好是某个单字全码的词组（如「我们」`trwu` 的 `trw`）才侥幸能打。
- 现在：加码后若无完整候选、但该编码仍是更长词条的前缀（`Dictionary::hasPrefix`），
  就继续等待后续按键，绝不提前吐字母；只有确实不可能成码时才把字母上屏。
- 顺带修正：编码没打完整时按空格，按五笔惯例把编码字母上屏（方便纠错），不再「按了没反应」；
  修正退格删到前缀态、满 4 码接新字母、首字母无完整候选这三处同样的误判。
- 空候选（纯前缀）时不再弹候选窗，只把编码显示在文档里，避免空窗干扰宿主焦点。

### 自检
- 词库覆盖：二字词 50459 条中 45745 条（90.7%）在自身编码下第 1 位，50456 条在前 10；
  三字词 5121/5577、四字词 7771/8315 第 1 位；仅 3 条排在 10 位之后（均为词库脏数据）。
- 真机 Win32（Notepad++）：`trwu`→我们、`aawt`→工作、`skny`→可以、`ytsm`→计算机、
  `khlg`→中国、`kwwl`→中华人民共和国。
- 真机 Chromium（Chrome `--app` + CDP 读回）：同上 6 组全部正确，`INJECT=0`（全走 TSF 会话）。
- `input_probe` 36/36、`learning_test` 49/49、`tsf_probe` 退出码 0、`verify.py` 全绿。

## v1.5.4 — 2026-12-23

### 修复：Chromium 内核应用（Chrome / VS Code / Kiro / 各类 Electron 应用）里 Shift 单击切中英文失效
- 根因：这些宿主**不调用 `ITfKeyEventSink::OnTestKeyDown`**，直接调 `OnKeyDown`。
  上一版把「Shift 按下必须接管」只写在 `OnTestKeyDown` 里，在这类应用里 Shift 被放行，
  TSF 便不再派发它的抬起 → `OnKeyUp` 收不到，Shift 单击判定永远不触发。
- 现在 `OnKeyDown` 的 Shift 分支也置 `pfEaten = TRUE`（Ctrl/Alt/Win 组合时除外），
  Chromium 系宿主里 Shift 单击同样双向可切。

### 修复：某些宿主状态下「候选选了、字落不进文档」
- 宿主没有可编辑焦点、或文档被锁时，`RequestEditSession` 会回 `TF_E_SYNCHRONOUS`，
  之后异步会话也可能迟迟不回调 `DoEditSession`，表现为「编码和候选都正常，就是不落字」。
- 新增上屏兜底：`CommitText` 挂一条 150ms 的待确认队列，到时仍未由 `DoEditSession`
  确认写入，就用 `SendInput(KEYEVENTF_UNICODE)` 把字符直接注入前台应用；
  会话一旦正常执行则立即撤销该队列项，不会重复上屏。
- `OnTestKeyDown` 放行 `VK_PACKET`，避免注入的字符被输入法自己再吞一次。

### 新增调试埋点
- `EDS enter op=`（DoEditSession 是否真的被调用）、`INJECT len=`（兜底是否触发），
  配合 `WUBI_TRACE=1` 可一眼区分「会话没执行」和「会话执行了但写错地方」。

### 自检
- `input_probe` 36/36、`learning_test` 49/49、`cand_probe` 24/24、`tsf_probe` 退出码 0、`verify.py` 全绿。
- 真机 Chromium（Chrome `--app` + textarea，CDP 读回文本）：
  `khlg`→`中国`、连打→`中国中国`、`，。`、数字直通、Shift 单击切英文 `abc`、再单击切回 `中国`，
  期间 `INJECT` 计数为 0（全部走 TSF 编辑会话，兜底未误触发）。
- 真机 Win32（Notepad++）：`khlg`→`中国`、切英文直通、切回中文 + `，。`。

## v1.5.3 — 2026-12-23

### 修复：中文标点根本不生效（打出半角 `,` `.`）
- 根因：TSF 只对「在 `OnTestKeyDown` 中被接管」的键回调 `OnKeyDown`。上一版把标点转换写在
  `OnKeyDown` 里、测试阶段却放行，回调根本不会发生 → 标点永远是半角原样进文档。
- 现在标点（`, . ; / [ \ ] '` 及 Shift 组合 `《》：「」` 等）在 `OnTestKeyDown` 就接管，
  再在 `OnKeyDown` 上屏全角字符；编码中按标点会先提交候选再上屏标点。

### 修复：Shift 单击切中英从来没生效 / 切到英文后切不回来
- 根因一：`OnKeyUp` 与 `OnKeyDown` 一样受「测试阶段是否接管」约束，Shift 抬起从未派发到输入法。
- 根因二：切英文时把系统 `GUID_COMPARTMENT_KEYBOARD_OPENCLOSE` 置 0（=关闭输入法），
  之后 TSF 不再把任何按键投给本输入法，Shift 永远切不回中文。
- 现在 Shift 按下/抬起都由输入法接管并在抬起时判定「单击」（期间没按其它键）→ 切换；
  「Shift+字母输入大写」通过 `GetKeyState` 仍正常工作。中英状态改用
  `GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION`（NATIVE/ALPHANUMERIC）标记，
  不再关闭输入法本身。

### 修复：焦点/上下文切换后输入法「哑死」
- `ensureEditQueueHealthy()`：异步编辑会话超过 1.5s 未回调则复位队列并重投最后一次上屏，
  避免候选窗还在、字再也落不进文档。
- `doCommitText()` 检测到组合属于旧上下文时先释放组合再上屏，防止写到上一个文档。

### 修复：进程退出时 0xC0000005
- `tools/tsf_probe.cpp` 在 `CoUninitialize()` 之后才释放 COM 指针，退出即崩；改为先释放再反初始化。

### 自检
- `input_probe` 36/36、`learning_test` 49/49、`cand_probe` 24/24、`tsf_probe` 退出码 0、`verify.py` 全绿。
- 真机（Windows 11 + Notepad++）：`khlg` → 中国、中文标点 `，。`、Shift 单击中英双向切换、
  Ctrl+A/C/V/Z 全部正常。

## v1.5.2 — 2026-12-23

### 修复：系统快捷键被输入法拦截
- 根因：`OnTestKeyDown` / `OnKeyDown` 未判断 Ctrl / Alt / Win 修饰键，任何字母键只要恰好是五笔编码前缀
  就被当成编码吃掉——`Ctrl+C` 中的 `C`、`Ctrl+V` 中的 `V`、`Ctrl+A/S/Z/F` 等全部被截获，
  导致复制粘贴、全选、保存、撤销、Alt 菜单/切窗等系统快捷键失效。
- 现在带 Ctrl / Alt / Win 的组合键一律不接管、直接放行给应用；若正在编码则先取消预编辑。

### 加固：上屏稳定性
- 预编辑组合改为从选区末端（光标处）展开，不再覆盖或吞掉已选中的原文。
- 以组合结束上屏时检查 `SetText` 结果；组合不可用或写入失败时回退为在当前光标/选区处直接写入文字。
- 版本号升至 1.5.2。

## v1.5.1 — 2026-12-22

### 修复：候选确认后文字落不到应用（核心可用性）
- 根因：`RequestEditSession` 请求同步编辑会话时把 `phrSession` 传为 `nullptr`；
  Chromium / Electron 等 TSF 实现（网页富文本 / 聊天输入框）会直接拒绝该编辑会话，
  导致预编辑与上屏 `SetText` 全部静默失败——候选窗能弹出，但确认后文字落不进文本框。
- 现在始终传入有效的 `phrSession` 并检查会话执行结果。
- 新增异步编辑会话回退：同步会话被拒绝（`TF_E_SYNCHRONOUS`）或从鼠标点选候选等非按键时机提交时，
  自动排队改用 `TF_ES_ASYNCDONTCARE` 异步会话执行，带操作队列与预编辑合并，避免丢字。
- 已在 Chrome 文本域与 contenteditable 富文本编辑区实测：空格确认 / 鼠标点选候选均可正常落字。
- 版本号升至 1.5.1（DLL / 安装程序 / 设置中心 / 资源版本 1.5.1.0）。

## v1.5.0 — 2026-12-22

> 按商业软件交付标准打磨设置中心：告别“让用户手动改配置文件”，所有更新变成一键操作。

### 1. 词库在线更新：点击即检查并更新，内置真实开源词库源
- 移除界面中“在 settings.ini 加入 `[update] dictUrl=…` 才能在线更新”的说明与未配置态；改为始终可用的
  **「检查并更新词库」** 按钮：点击后在后台线程检查并获取最新词条，自动判断“已是最新 / 有更新”，无需任何配置。
- 内置真实、持续更新的开源源：[KyleBing/rime-wubi86-jidian](https://github.com/KyleBing/rime-wubi86-jidian)
  的 `wubi86_jidian.dict.yaml`（极点五笔86 Rime 码表，最近提交 2026-10-29）。按顺序尝试四条线路自动容错：
  `raw.githubusercontent.com` → `cdn.jsdelivr.net` → `fastly.jsdelivr.net` → `gh-proxy.com`（实测均返回 1.32MB 完整码表）。
- 同时支持 Rime 码表 YAML（`...` 头部之后的 `词<TAB>编码<TAB>权重`）与本程序格式/两列纯文本；
  解析后至少 1000 条有效词条、畸形行占比 <20% 才通过校验。
- 与本地词库**智能合并**而非整库覆盖：只增不删、权重取大——保留本机大厂词频调校、自造新词与扩展词库，
  只补充上游新增词条 / 更高权重；`今日 mock 源测试`：新增 3 条、优化 1 条，合并后 91,456 条，二次检查提示“已是最新”。
- 更新前自动备份 `wubi86.txt.bak`；`writeBytesAtomic`（临时文件 + `MoveFileEx`）原子替换；写失败保留原词库。
- 在线检查/下载全程在 `CreateThread` 工作线程中执行，通过 `WM_APP + 1` 回传结果，界面不卡顿，
  按钮显示「正在检查更新…」，完成后状态行给出绿色结果；本地导入（`导入本地词库…`）复用同一解析/规范化管线，
  支持 `.txt / .yaml / .yml`，修复两列词库虽校验通过但内核无法加载的隐患。
- 兼容旧版高级配置：`settings.ini` 若已有 `[update] dictUrl` 仍会优先尝试，但界面不再向普通用户露出。

### 2. 界面与文案修正（按商业软件交付标准）
- 修复「外观设置」页右上角 **「恢复默认」按钮与窗口关闭按钮重叠**（原 `rcReset(676,22,96,30)` 与 `rcClose(752,16,32,32)`
  重叠：关闭 X 被按钮盖住一半）：`rcReset` 改为 `(612,22,104,30)`，与关闭按钮留出安全间距。
- 清除所有面向用户的内部实现痕迹：外观页不再提示“写入 settings.ini”及其路径；保存提示改为“已保存”；
  概览“本地数据”卡片改为“点选调权、自造新词自动保存 / 外观与配色仅保存在本机”；卸载确认不再列出 `user.dict / settings.ini`；
  安装向导目录页“覆盖安装保留”改为“词频记录、自造新词与外观设置”。
- 「软件更新」页同样去掉 `appUrl` 配置说明，改为“检查更新 / 选择安装程序… / 如何升级”三卡片式布局；
  未接入在线更新服务时给出清晰、非报错的提示；发现新版本时保持一键下载并启动新版安装器。
- 数字统一千分位（91,453 条），词库页重排为“当前词库 / 在线更新 / 本地词库文件”三张卡片，
  在线源标注“开源词库 · 持续更新”徽标与词库源名称，主按钮突出。
- 「版本说明」「个人说明」重做为结构化阅读版式：版本卡片（最新版本浅蓝高亮 + 「当前版本」徽标 + 日期）、
  分节标题（蓝色竖条 + 14px 粗体）、项目符号圆点、12.4px 正文、8~13px 段落间距与 26px 卡片间距；
  自绘滚动条 + 滚轮 / 方向键 / PgUp / PgDn / Home / End 滚动。`src/brand.h` 的 `WUBI_VERSION_TEXT` /
  `WUBI_ABOUT_TEXT` 改为轻量标记（`# 版本|日期|标题`、`## 标题`、`- 项目`），由设置中心排版。
- 版本号升至 **1.5.0**（`WUBI_VERSION_STR` / `WUBI_VERSION` / 资源版本 `1.5.0.0` / manifest 1.5.0.0）。

### 3. 验证
- 端到端实测「检查并更新词库」：真实上游检查（当前词库 91,453 条，提示“已是最新”，文件未改写）；
  本地 mock 码表源（新增 3 条 + 提权 1 条）合并成功、`.bak` 备份正确、二次检查提示已是最新，测试后已还原安装目录词库。
- `tools\verify.py` 全绿；`input_probe` 32/32、`cand_probe` 24/24、`learning_test` 49/49；
  设置中心六页重新截图核对（`tools\center_*.png`）。

---

## v1.4.0 — 2026-12-22

### 1. 系统级注册：装完即出现在 Win+Space / Windows 11 输入法列表
- 问题：此前注册只写当前用户（HKCU），而 Windows 10/11 的语言列表、设置里的「添加键盘」与 `InstallLayoutOrTip`
  只承认系统级（HKLM）的 TSF TIP 注册——所以系统设置里根本找不到「王的五笔」，要“添加输入法”非常绕。
- 现在：`src/register.cpp` 优先写 `HKLM\SOFTWARE\Classes\CLSID\{CLSID}`、`HKLM\SOFTWARE\Microsoft\CTF\TIP\{CLSID}`
  及其 `LanguageProfile\0x00000804\{Profile}`（默认名「王的五笔」、Enable=1、COM InprocServer32、Category），
  并调用官方 `ITfInputProcessorProfiles::Register/AddLanguageProfile` 与 `ITfCategoryMgr::RegisterCategory`；
  无管理员权限时回退 HKCU（仅开发/测试）。
- 安装向导新增「注册系统输入法」一步：以 `--register-machine` 通过 `runas` 请求一次 UAC（仅此一步需要管理员），
  已注册且指向当前 DLL 时自动跳过不重复弹窗；失败或取消 UAC 时在进度页显示明确的错误提示。
- 新增 `--register-machine --dir=…` / `--unregister-machine --dir=…` 管理辅助模式，安装、静默安装（`--install`）与卸载共用。

### 2. 自动加入当前用户输入法列表 + 设置中心一键恢复
- 安装第 5 步调用 `input.dll!InstallLayoutOrTip("0804:{CLSID}{Profile}", 0)` 把「王的五笔」加入当前用户输入法列表；
  验证失败时按系统结构兜底写 `HKCU\Control Panel\International\User Profile\zh-Hans-CN` 与 `SortOrder\AssemblyItem`；
  卸载时反向调用 `ILOT_UNINSTALL` 并清理。
- 向导变为 6 步进度（进度页 6 行 + 状态行、副标题提示“若弹出管理员确认请点‘是’”）；完成页改为提示
  “已加入系统输入法列表：按 Win+Space 或点任务栏右下角输入指示器切换”。
- 「王的五笔设置」概览：状态卡新增「已在 / 未在输入法列表」胶囊；新增主按钮「添加到输入法列表」（列表被手动移除后一键恢复）；
  按钮行改为 5 个：添加到输入法列表 / 输入法设置 / 重新安装 / 数据目录 / 卸载；“三步开始使用”按当前状态切换文案。
- 概览/刷新判断安装状态同时看 HKLM 与 HKCU 的 TSF TIP；`verify.py` 增加 HKLM 优先判定与“已加入输入法列表”检查。
- 版本号 1.4.0（`WUBI_VERSION` / `WUBI_VERSION_STR` / 资源版本 1.4.0.0）；EULA、版本说明、个人说明同步
  “仅注册输入法一步需管理员权限”。

## v1.3.1 — 2026-12-22

### 1. 品牌更名：王的五笔（WANG'S WUBI 86）
- 正式更名为 **王的五笔**：向五笔字型发明人王永民先生的“王码五笔”致敬，也代表一款专注五笔86、干净直接的输入法。
  （v1.3.0 曾定名“墨码五笔”，即日起全面弃用。）
- 安装向导、设置中心（王的五笔设置）、开始菜单快捷方式、卸载项（DisplayName=王的五笔（五笔86）、Publisher=王的五笔）、
  TIP 显示名与关于文案统一更换；内部安装目录 `%LOCALAPPDATA%\WubiIME`、COM GUID、用户数据路径保持不变，覆盖升级不丢数据。
- 覆盖安装/卸载会清理旧品牌文件与快捷方式（墨码五笔设置.exe / 墨码五笔安装程序.exe / 墨码五笔设置.lnk）。

### 2. 全新 Logo（AI 出图）
- 不再用本地绘制的图形，改用 AI 图像模型生成：深蓝渐变圆角方块 + 白色几何「五」字，立体倒角与高光。
- 原始出图留档 `assets/ai/wang-wubi-logo-v2.png`（2048px）；`tools/make_logo.py` 负责圆角裁切、透明通道与多尺寸打包：
  `assets/logo.png`（512）、`assets/logo_256.png`、`assets/logo.ico`（16/24/32/48/64/128/256）、`assets/logo_preview.png`。
- 安装程序、设置中心、开始菜单快捷方式与卸载项全部使用新图标。
- 安装向导与设置中心改回**不透明窗口 + ClearType 亚像素渲染**（根因修复“发灰发虚”）：
  原先使用 `WS_EX_LAYERED` + `UpdateLayeredWindow`（32 位 PARGB 分层窗口）只能做灰度抗锯齿，12~13px 中文笔画被抹成灰色糊团；
  现改为 `WS_POPUP | WS_THICKFRAME` 普通窗口（`WM_NCCALCSIZE` 返回 0 去掉系统边框，`WM_NCHITTEST` 统一 `HTCLIENT`），
  卡片圆角用 `SetWindowRgn` 裁剪、阴影交给 DWM，GDI+ 改为 `TextRenderingHintClearTypeGridFit` 并绘制到 32bpp RGB 位图 `BitBlt` 到窗口。
- 排版同步调整：向导卡片 700×616，标题 21.5~23.5px、正文 13.4px、协议正文 13px、按钮 13.5px、底部提示 12.5px，
  正文颜色再加深（#0F172A / #1E293B / #334155）；`WM_PAINT` 时重绘防止遮挡后空白。

### 3. 产物与验证
- 交付文件更名为 `dist\王的五笔安装程序.exe`（同 `WubiSetup.exe`）与 `dist\王的五笔设置.exe`（同 `WubiCenter.exe`）；
  `tools\build_manager.bat`、`tools\build_setup.bat` 自动生成新文件名并清理旧副本。
- DLL 与两个 exe 文件版本升至 `1.3.1.0`（CompanyName=Wang Wubi，ProductName=Wang's Wubi 86）。
- 回归：`verify.py` 全绿；`input_probe` 32/32、`cand_probe` 24/24、`learning_test` 49/49；
  实测由旧品牌安装覆盖升级：旧文件/旧快捷方式清除，新文件、快捷方式、卸载项、TIP 名称全部生效，`user.dict` 保留；
  向导四步与设置中心六页截图已用新品牌+新 Logo 重新核对。

---

## v1.3.0 — 2026-12-22
> 注：本版本最初使用的品牌名“墨码五笔 / INKCODE WUBI 86”已于 v1.3.1 更名为“王的五笔 / WANG'S WUBI 86”，其余功能沿用。

### 1. 品牌：「墨码五笔」（INKCODE WUBI 86）
- 输入法正式定名 **墨码五笔**：墨=墨迹书写、码=编码，取“落墨成码、以码成字”之意；英文名 `INKCODE WUBI 86`。
- 设计专属 Logo：墨蓝渐变圆角方块（#3B82F6 → #2563EB → #17376E）+ 白色几何「五」字 + 右上琥珀色圆点（墨滴 / 光标）。
  生成源码 `tools/make_logo.py`，产物 `assets/logo.png`（512px）、`logo.ico`（16~256 多尺寸）、`logo_preview.png`。
- 品牌与文案集中到 `src/brand.h`（品牌名、标语、EULA、版本说明、个人说明），安装器、设置中心、DLL 版本信息统一引用。
- 安装器 / 设置中心 exe 均嵌入图标与 Logo 资源；文件版本 `1.3.0.0`。

### 2. 安装程序重做为标准向导（单文件 exe）
`dist\墨码五笔安装程序.exe`（同 `dist\WubiSetup.exe`，约 6.6MB）四步向导：
1. **欢迎 + 许可协议**：品牌页头 + 可滚动 EULA，底部单选「我同意 / 我不同意」；未同意时「下一步」置灰不可点（默认“我不同意”防误点），同意后点亮。
2. **选择安装目录**：默认 `%LOCALAPPDATA%\WubiIME`（当前用户级、免管理员），`浏览…` 选文件夹、`恢复默认目录`，右侧说明“覆盖安装 / 升级会保留用户词库与设置”。
3. **正在安装**：五步进度（释放 DLL → 释放词库 → 释放设置中心 → 注册 TSF → 写入卸载项与快捷方式），带百分比进度条、步骤圆点与 ✓；安装期间禁止关闭窗口。
4. **安装完成**：成功图标 + 安装路径 + “下一步”三条指引 + 复选框「立即运行 墨码五笔设置」（默认勾选）+「完成」/「打开系统输入法设置」。

- 全程自绘 GDI+ 分层窗口（圆角卡片、阴影、渐变主按钮、悬停态、标题栏拖动、Enter/Esc 快捷键、滚轮滚动协议）。
- 卸载入口升级为新文件：安装目录内 `墨码五笔安装程序.exe --uninstall`，并创建开始菜单快捷方式 `墨码五笔设置.lnk`；
  兼容清理旧版 `卸载五笔86.exe` / `五笔86安装程序.exe` 等遗留文件。卸载保留 `%APPDATA%\WubiIME` 用户词库与设置。
- 静默模式：`--install [--dir=<目录>]`、`--uninstall`。

### 3. 「墨码五笔设置」设置中心（`dist\墨码五笔设置.exe`）
独立的现代 UI 设置中心（800×580 分层窗口，侧栏 6 个页面）：
- **概览**：安装状态卡（已安装/未安装、版本、位置）、四个操作（打开系统输入法设置 / 修复·重新安装 / 打开数据目录 / 卸载）、三步开始使用、当前词库统计（条数/大小/更新时间）、本地数据说明。
- **外观设置**：候选字号 100% / 115% / 130%、配色「跟随系统 / 浅色 / 深色」、恢复默认；右侧实时预览候选窗（含绿色「新词」徽标）。写 `settings.ini` 立即生效，无需重启。
- **词库更新**：当前词库统计与路径；`选择词库文件并更新…`（校验 ≥1000 条有效词条、备份 `.bak`、原子替换）；`打开词库文件夹`；**在线更新**（从 `settings.ini [update] dictUrl` 下载，8MB 上限，校验后备份替换）。
- **软件更新**：检查更新（`[update] appUrl`，第 1 行版本号 / 第 2 行下载地址，语义化版本比较）、发现新版本后一键下载校验 MZ 并启动新版安装程序；也支持 `选择新版安装程序…` 手动升级。
- **版本说明 / 个人说明**：可滚动文本页（自绘滚动条 + 滚轮）。
- 其它：返回设置页时自动刷新安装状态；卸载通过新版安装器 `--uninstall` 执行并等待完成。

### 4. 配置与兼容
- `settings.ini` 新增 `[update]` 段：`dictUrl=`（词库在线更新地址）、`appUrl=`（软件版本检查地址），保存 UI 设置时保留该段。
- 全部程序（DLL、安装器、设置中心）仍为**全静态链接**，仅依赖系统组件。
- `verify.py` 检查项更新为新产物名（`WubiSetup.exe`、`墨码五笔安装程序.exe`、`WubiCenter.exe`、`墨码五笔设置.exe`）。
- 新增截图核对脚本：`tools/setup_wizard_shots.py`（向导 `wizard_*.png`）、`tools/manager_shots.py`（设置中心 `center_*.png`）。
- 回归结果：`verify.py` 全绿；`input_probe` 32/32、`cand_probe` 24/24、`learning_test` 49/49 通过；向导安装 → 卸载 → 静默重装往返正常。

---

## v1.2.0 — 2026-12-22

### 1. 界面与交互重做（参考主流输入法）
- **候选窗全面重绘**：GDI+ 分层窗口（`UpdateLayeredWindow`）圆角卡片 + 多层柔和阴影，抗锯齿文字，
  DPI 自动缩放；浅色 / 深色 / 跟随系统三套配色；支持候选字号 100% / 115% / 130%；
  悬停高亮、选中高亮、页码 `< 1/3 >` 与胶囊按钮「更多 + / 收起 -」；自造新词以绿色「新」徽标标识。
- **候选翻页与键盘导航**：`1~9` 选当前页第 1~9 个、`0` 选第 10 个；方向键移动高亮并自动翻页；
  `PgUp / PgDn` 与 `- / =` 翻页；鼠标滚轮翻页、点击页码箭头翻页；展开后每页 5 行（25 个，最多 50 条）。
- **内嵌编码预编辑**：输入中的五笔编码以蓝色下划线显示在文本光标处（标准 TSF 组合，
  `ITfDisplayAttributeProvider` + `ITfComposition`），不再只靠候选窗顶栏显示；
  应用不支持组合时自动回退为候选窗顶栏显示编码。
- **安装程序界面重做**：`620×668` 现代卡片式分层窗口，四个标签页——
  概览（状态卡 + 四特性卡 + 三步开始使用）、外观设置（字号/配色选择 + 候选窗实时预览，写 `settings.ini` 热生效）、
  版本说明、个人说明；支持标题栏拖动、滚轮滚动、悬停高亮、Esc 关闭。

### 2. 健壮性修复
- 修复标点等非编码键：先提交当前候选再放行标点（不再吞标点）。
- 修复满 4 码后继续按字母：先提交当前候选再开启下一段编码。
- 无候选时按字母不再误吞，整串编码按原样上屏。
- 修饰键（Ctrl/Alt/Shift 等）不再打断编码；失焦 / Esc / 退格取消并清理组合；
  外部终止组合（`ITfCompositionSink::OnCompositionTerminated`）后状态自动恢复可继续输入。
- 每次选词后 `user.dict` 立即原子落盘（写 `.tmp` 再 `MoveFileExW` 替换），断电/崩溃不损坏文件；
  `settings.ini` 同样原子写入。
- **全静态链接**：DLL 与安装程序去除 `libwinpthread-1.dll` 动态依赖，仅依赖 Windows 系统组件，
  避免干净机器上因缺少运行库加载失败。
- 候选数量上限提升：折叠每页 10 个，展开每页 25 个，总候选最多 50 条。

### 3. 自检与文档
- 新增 `tools/input_probe.cpp`（Mock TSF 集成测试，32 项）：预编辑、上屏、点击调权落盘、
  退格/Esc、标点自动提交、无候选回退、满码续输、翻页、方向键、0 键、回车、失焦取消、组合被终止恢复等。
- 重写 `tools/cand_probe.cpp`（24 项）：分页模型、展开/收起、点击命中、`settings.ini` 读写、
  GDI+ 渲染（浅色/深色/大字号）并输出截图。
- 新增 `tools/setup_shots.py`：安装器四页界面截图核对（`tools/setup_*.png`）。
- `tools/verify.py` 扩充：安装程序 PE GUI 检查、`ITfCompositionSink` / `ITfDisplayAttributeProvider`
  接口检查、DLL 四个导出函数检查。

---

## v1.1.0 — 2026-12-22

### 1. 词库热更新
- 词库是独立文本文件：`%LOCALAPPDATA%\WubiIME\data\wubi86.txt`（91453 条，约 1.35MB）。
- 输入法内核每次按键前检查词库的修改时间与大小，发现变化自动重载（原子切换，坏文件/半文件保留旧词库），
  **替换词库文件即生效，不需要重新打包/安装 exe、不用注销重启**。
- 更新方式：
  - `python tools\update_dict.py`：拉取上游极点码表 → 重建 → 自动部署到安装目录（备份 `.bak`）；
  - `dist\词库更新.exe`（独立小工具，约 210KB）：选择或拖入新的 `wubi86.txt` 即部署；
  - 手动覆盖 `wubi86.txt`。
- 回滚：用同目录 `wubi86.txt.bak` 覆盖回去。

### 2. 点击调权（排序随使用变化）
- 调权公式升级为：`最终分 = 静态词频 + 9*ln(1+选中次数) + 2*近期使用强度`。
- 词库同码前两名的权重差中位数约 10 分，而选中一次约 +10 分：**点一次即可超过上一档候选**；
  反复选用会稳定排到前面；久不使用（后续选择次数增多）近期项按指数衰减。
- 单字、词组、自造新词统一生效；每次选词都会记入 `%APPDATA%\WubiIME\user.dict`。

### 3. 新词发现（自造词保存 + 逐步前移）
- 遇到词库没有的词，用户逐字（单字）连续上屏 2~4 个汉字（间隔 ≤6 秒），
  输入法自动按五笔86词组规则合成编码（二字词每字前 2 码；三字词前两字各 1 码+末字前 2 码；四字词每字第 1 码）。
- 基础词库中不存在的组合会自动保存为新词（`user.dict` 中 `custom=1`，立即落盘）。
- 新词初始分 `4 + 2 = 6.00`，排在候选后部；在候选窗中以绿色 `*` 标记。
- 每被选中一次就按点击调权加分（约 +10），**逐步往前排序**；实测（`khlg` 码下）：
  初始 `中国30 / 跨国20 / 跑车10 / 碳氢* 6` → 选 1 次升到第 3 → 选 3 次升到第 2 → 选 5 次到第 1。
- 多字词上屏、字母/标点、切换焦点、取消输入、词库重载都会重置逐字窗口；窗口满 4 字自动重置，避免跨词误造。

### 4. 版本说明与个人说明
- 安装程序主界面新增「版本说明」「个人说明」按钮（弹窗查看），标题显示 `v1.1.0`。
- 项目新增 `CHANGELOG.md`（本文件）与 `ABOUT.md`；卸载项 `DisplayVersion` 更新为 `1.1.0`。

### 5. 安装程序
- 仍为单文件 exe：`dist\五笔86安装程序.exe`（同 `dist\WubiSetup.exe`，v1.1.0，约 4.9MB），
  内嵌 DLL 与词库，当前用户安装（免管理员），支持 `--install` / `--uninstall`。
- 修复：用户词典 `%APPDATA%\WubiIME\user.dict` 目录此前不存在导致保存失败的问题。
- 用户词典格式升级为可读 UTF-8 TSV（兼容读取旧格式）。

### 升级与兼容
- 直接运行新版 `五笔86安装程序.exe` 安装（覆盖 `%LOCALAPPDATA%\WubiIME` 的 DLL 与词库）即可。
- 自造词与调权记录保存在 `%APPDATA%\WubiIME\user.dict`，升级不丢。

---

## v1.0.0 — 2026-12-22
- 首个版本：自研 Windows TSF 五笔86 输入法内核、极点86 码表（91453 条）、
  候选窗折叠/展开（30+）、词频自学习原型、单文件 exe 安装程序。

## v1.6.1（2026-12-23）

这一版只解决"改了输入法、已打开的程序还用不上旧代码"这一件事，但把根子挖到底了。

### 1. 换 CLSID 升级流程真的生效了（1.6.0 那次其实没换成）
- 现象：1.6.0 装了新目录、注册表也指过去了，但用户切过去"还是旧行为"。
- 根因：`tools\upgrade.ps1` 里换 GUID 的正则写的是 `static const CLSID CLSID_WubiIME = \{[^}]*\};`，
  而 CLSID 结构体内部还嵌着 `{0xb7, 0x1a, …}` 这一层花括号，`[^}]*` 遇到第一个 `}` 就停了，
  整条替换**静默失败**。于是 CLSID 一直是 `{8E4A7C19…}`，所谓"升级"只是把同一个 CLSID 的
  DLL 换到了 `1.6.1\` 目录，老进程里加载的仍然是旧模块 —— 用户看到的"切了没用"就是这么来的。
- 修复：改用"定位声明 + 找结尾 `};`"的区间替换，并在写盘后回读校验 GUID 是否真的变了，
  不一致直接抛错中止（宁可失败，也不许再出现"假装升级成功"）。
- 同时把 `WUBI_VERSION`、`brand.h` 的 `WUBI_VERSION_STR`、`.rc` 资源版本一起纳入替换。

### 2. 候选窗窗口类名按 CLSID 唯一化
- 现象：在"已经加载过旧版 DLL"的程序里切到新版，候选窗画不出来。
- 根因：候选窗窗口类名写死 `WubiCandidateWindow`。换 CLSID 后，一个进程里会同时存在
  旧版 DLL 和 新版 DLL 两个 TIP 实例；后注册的一方撞上 `ERROR_CLASS_ALREADY_EXISTS`（代码里
  当成正常吞掉了），于是它 `CreateWindowEx` 出来的窗口实际由**另一份 DLL 的 wndProc** 处理，
  画的不是自己的数据。
- 修复：类名改为 `WubiCandidateWindow{CLSID}`，两版各注册各的类，互不干扰。

### 3. 实测（1.6.1，`{B94C242B-EE57-4B8B-A0A7-C4212E13EA2B}`）
- 全新 CLSID `{B94C242B-EE57-4B8B-A0A7-C4212E13EA2B}` / Profile `{07038BC2-0DF9-429F-B534-D6AE86F29DD8}`，
  部署到 `%LOCALAPPDATA%\WubiIME\1.6.1\`，旧 CLSID 的 `InprocServer32` 修回 `1.6.0\`（回退仍可用）。
- **不重启任何程序**：在已经开着的 Kiro（pid 17820，10:19 启动）里按一次 Win+Space，
  进程内即新加载 `1.6.1\WubiIME.dll`（与根目录旧 DLL 并存）。
- 同一窗口里打 `lkiu` → 候选窗「1 圆润 2 回滚 3 回溯」，空格上屏中文。
- 已知限制：豆包客户端主窗口里 Win+Space 的切换面板不弹出（Win+Space / Ctrl+Shift / Alt+Shift
  三种都试过），属该程序吞掉了切换热键；用任务栏输入法图标切换正常。
