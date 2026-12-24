# 王的五笔 WANG'S WUBI 86 — 自研五笔86 输入法（Windows / macOS）v1.7.35

**王的五笔**（WANG'S WUBI 86）是一个从零实现的 Windows 五笔86 输入法内核，基于 TSF（Text Services Framework），
自带点击调权、新词发现、词库热更新、在线更新与原生预编辑，解决系统自带五笔“词少、用多了排序不变、界面简陋”的问题。

> 名字取自五笔字型发明人王永民先生的“王码五笔”，既是致敬，也代表一款专注五笔86、干净直接的输入法。
> Logo 由 AI 生成：深蓝渐变圆角方块上的白色几何「五」字（`tools/make_logo.py` 负责圆角裁切与多尺寸打包）。
> 版本说明见 [CHANGELOG.md](CHANGELOG.md)，个人说明见 [ABOUT.md](ABOUT.md)（设置中心内也有对应页面）。

## 特性

- **薄壳 + 独立引擎进程**（与微软五笔、搜狗同一架构）：`WubiIME.dll` 是注册进系统的 TSF 薄壳，只负责收键、
  画候选窗、转发与上屏；编码状态机、词库、排序、学习全部在独立进程 `WubiEngine.exe` 里，通过命名管道
  `\\.\pipe\WubiEngine_v1` 通信（UTF-16 帧协议）。好处：升级逻辑/词库只需重启引擎进程，**不必重启每一个
  打过字的宿主程序**；引擎异常退出后壳按需自动重新拉起，宿主无感知（实测杀进程后继续打字即恢复）；多个宿主
  共享同一个引擎实例，词库只加载一份。
- **正统 TSF 内核**：不是键盘钩子模拟，是注册进系统的文本服务，兼容性与系统输入法一致。
- **64 / 32 位双壳，x86 宿主同样可用**：系统里同时注册 `WubiIME.dll`（x64）与 `WubiIME_x86.dll`（x86），
  前者写在 `HKLM\SOFTWARE\Classes\CLSID`，后者写在 `HKLM\SOFTWARE\Classes\WOW6432Node\CLSID`。
  32 位程序只能看见 WOW6432Node 那一份 —— 缺了它，企业微信这类 x86 宿主按 `Win+Space` 时列表里
  **根本不会出现**本输入法。两份壳共用同一套源码与同一个引擎进程（IPC 协议全 `uint32` + UTF-16 长度前缀，
  位数无关），安装与卸载同时维护两份视图；32 位注册由 `SysWOW64\regsvr32` 完成（64 位进程加载不了 32 位 DLL）。
- **内嵌编码预编辑**：输入中的五笔编码以蓝色下划线显示在文本光标处（标准 TSF 组合，
  `ITfDisplayAttributeProvider` + `ITfComposition`）；应用不支持组合时自动回退为候选窗顶栏显示编码。
- **五笔86 编码**：极点 86 码表作编码骨架 + Rime/jieba 词表合成扩容 + 古诗词整句（**20.75 万条**，
  含唐诗三百首、千家诗、宋词拆句 5932 条），覆盖全部单字与词组。
- **主流输入法级候选窗**：GDI+ 分层窗口，圆角卡片 + 柔和阴影、抗锯齿、DPI 自适应；
  浅色 / 深色 / 跟随系统主题；候选字号 100% / 115% / 130%；悬停与选中高亮；
  页码 `< 1/3 >`、胶囊按钮「更多 + / 收起 -」；自造新词带绿色「新」徽标。
- **完整翻页与导航**：`1~9` 选当前页前 9 个、`0` 选第 10 个；方向键移动高亮并自动翻页；
  `PgUp / PgDn`、`- / =`、鼠标滚轮、点击页码箭头均可翻页；
  折叠每页 2×5=10 个，展开每页 5×5=25 个，最多 50 条；鼠标点击候选立即上屏。
- **点击调权（越用越靠前）**：最终分 = 静态词频 + `9*ln(1+选中次数) + 2*近期使用强度`。
  选中一次约 +10 分（同码权重差中位数约 10），点一次即可超过上一档候选；反复选用稳定排前，
  久不使用则近期项衰减。单字、词组、自造词统一生效。
- **新词发现**：连续逐字输入词库没有的 2~4 字组合（间隔 ≤6 秒），自动按五笔86词组规则合成编码并保存为
  新词（`user.dict` 中 `custom=1`）；初始排在候选后部（绿色「新」徽标），每被选中一次按点击调权逐步前移。
- **健壮性**：选词后 `user.dict` 与 `settings.ini` 均原子写入（`.tmp` + `MoveFileEx` 替换）；
  标点自动先提交候选；满 4 码续输自动分段；无候选编码原样上屏；修饰键不打断编码；
  失焦 / Esc / 退格正确清理组合；组合被外部终止后可恢复输入；全部程序静态链接、无第三方运行库依赖。
- **标准向导式安装程序**（单文件 exe）：`dist\王的五笔安装程序.exe`（同 `WubiSetup.exe`，约 15.4MB，内含 64 位与 32 位两份壳）
  1. 欢迎与许可协议（滚动文本 + 同意 / 不同意，同意后「下一步」才可点；700×616 不透明窗口 ClearType 亚像素渲染，字号 13~23px）
  2. 选择安装目录（默认 `%LOCALAPPDATA%\WubiIME`，可浏览 / 恢复默认）
  3. 正在安装（六步进度：释放内核/词库/设置中心 → **系统级注册输入法（弹出一次 UAC 管理员确认）** → 加入当前用户输入法列表 → 卸载信息与快捷方式）
  4. 安装完成（已加入系统输入法列表，Win+Space 直接可切；可勾选「立即运行 王的五笔设置」）
  文件装在当前用户目录，仅「注册系统输入法」一步需要管理员权限（Windows 10/11 只承认系统级 HKLM 的 TSF 注册）；
  该步会同时注册 64 位与 32 位两份视图（32 位那份走 `SysWOW64\regsvr32`），
  所以企业微信、旧版 Office 等 x86 程序也能直接切到；
  安装后自动把「王的五笔」加入当前用户输入法列表（`input.dll!InstallLayoutOrTip`），卸载时同步移除；
  写入系统「已安装的应用」与开始菜单快捷方式；支持 `--install [--dir=…]` / `--uninstall`。
- **「王的五笔设置」设置中心**：`dist\王的五笔设置.exe`（开始菜单「王的五笔设置」）——
  - 概览：安装状态 + 「已在/未在输入法列表」状态胶囊、**一键「添加到输入法列表」**、输入法设置、重新安装、数据目录、卸载、词库统计
  - 外观设置：候选字号 100/115/130%、配色 跟随系统/浅色/深色、实时预览、恢复默认（即时生效）
  - 词库更新：**「检查并更新词库」一键在线更新**（内置极点五笔86 开源词库源，4 条线路自动容错；后台线程执行、
    与本地词库智能合并保留词频调校/自造新词/扩展词；格式校验 + `.bak` 备份 + 原子替换）＋ 「导入本地词库…」支持 txt / Rime yaml
  - 软件更新：检查更新、选择新版安装程序；步骤化「如何升级」说明
  - 版本说明 / 个人说明：结构化阅读版式（版本卡片、分节标题、项目符号、舒适行距、滚动条 + 键盘/滚轮滚动）
- **大厂词库可扩展**：`tools/make_freq.py` + `build_dict.py --freq` 支持把搜狗/腾讯词向量词频
  按五笔86重编码注入，提升候选质量。
- **词库热更新**：词库是独立文本文件（当前 207537 条 / 约 3.26MB），更新只需替换
  `%LOCALAPPDATA%\WubiIME\data\wubi86.txt`；引擎会在下一次按键时自动检测文件变化并热重载，
  **不需要重新打包/安装 exe**。

## 目录结构

```
wubi-ime/
├── README.md                    项目说明
├── CHANGELOG.md                 版本说明
├── ABOUT.md                     个人说明
├── LICENSE                      开源协议（MIT）
├── assets/
│   ├── logo.png                 品牌 Logo（512px，由 AI 出图后经 tools/make_logo.py 裁切缩放）
│   ├── logo.ico                 多尺寸图标（16~256）
│   ├── logo_256.png             256px 图标
│   └── logo_preview.png         深/浅底多尺寸预览图
├── src/                         C++ 源码（TSF 薄壳 + 独立引擎）
│   ├── brand.h                  品牌常量、EULA、版本说明、个人说明文案
│   ├── wubi_tsf.*               TSF 薄壳（收键/转发引擎/内嵌预编辑/上屏兜底）
│   ├── ipc.*                    与引擎进程的命名管道协议（PipeClient/PipeServer）
│   ├── core.*                   InputCore 纯逻辑内核：编码状态机/候选/上屏动作（不依赖 TSF）
│   ├── engine_main.cpp          WubiEngine.exe 主程序（单实例 + 每连接一线程）
│   ├── model.*                  CandidateModel（候选选择/翻页/展开状态，壳与引擎共用）
│   ├── candidate.*              自绘候选窗口（GDI+ 分层窗口、翻页/展开、点击上屏、主题与字号）
│   ├── settings.*               用户目录解析、settings.ini 读写（含 [update] 段，原子写）
│   ├── displayattr.*            预编辑显示属性（蓝色下划线、ITfDisplayAttributeProvider）
│   ├── dict.*                   词库加载与查询、单字全码、五笔词组编码合成
│   ├── learner.*                用户词典：点击调权 + 自造新词持久化（user.dict）
│   ├── discovery.*              新词发现（连续逐字上屏 -> 2~4 字新词）
│   ├── ranker.*                 候选综合排序（静态词频 + 调权 + 自造新词）
│   ├── register.*               COM/TSF 注册
│   └── common.h                 版本号、CLSID/Profile GUID、常量与数据结构
├── installer/
│   ├── setup.cpp                安装向导源码（四步向导 + 静默模式 + 卸载；64/32 双视图注册）
│   ├── setup.rc / app.manifest  内嵌资源声明（icon、logo、64 位/32 位 DLL、词库、设置中心、manifest）
│   └── payload/                 windres 打包前的载荷副本（构建中间产物，不入库）
├── manager/
│   ├── manager.cpp              设置中心源码（六页面 + WinHTTP 在线更新）
│   ├── manager.rc              图标/Logo/头像资源声明
│   ├── app.manifest
│   └── res/about_w.jpg          个人说明页作者头像
├── platform/macos/              macOS 移植（与 src/ 共用同一套内核）
│   ├── build.sh                 编译 dist/WangWubi86.app（InputMethodKit 输入法）
│   ├── package.sh               打 pkg / dmg（装到 /Library/Input Methods，默认不签名）
│   ├── WangWubiIM.mm            IMK 输入控制器（收键 / 预编辑 / 上屏）
│   ├── CandidatePanel.mm        Cocoa 自绘候选窗
│   ├── compat/windows.h         Win32 兼容垫片（UTF-16 语义模拟，因 macOS 上 wchar_t 为 4 字节）
│   ├── settings_mac.cpp         用户目录与 settings.ini 的 macOS 实现
│   ├── pkg/                     postinstall / uninstall.sh
│   ├── tools/wubi-register.c    TIS 注册工具（写入 AppleEnabledThirdPartyInputSources 白名单）
│   └── README.md                安装、已知限制与真机验证记录
├── data/
│   ├── wubi86.txt               最终码表（文本<TAB>编码<TAB>权重，207537 条）
│   └── rime-wubi86-jidian/      上游极点86 码表（KyleBing 开源仓库，不入库，见下方说明）
├── tools/
│   ├── build_mingw.bat          编译 64 位薄壳 DLL（便携 MinGW，全静态链接）
│   ├── build_mingw_x86.ps1      编译 32 位薄壳 WubiIME_x86.dll（i686 工具链，14 单元并行约 10 秒）
│   ├── build_engine.bat         编译引擎 WubiEngine.exe
│   ├── build_manager.bat        编译设置中心 dist\WubiCenter.exe / 王的五笔设置.exe
│   ├── build_setup.bat          打包单文件安装向导 dist\WubiSetup.exe / 王的五笔安装程序.exe
│   ├── build.bat                一键全量构建
│   ├── build_dictdeploy.bat     编译独立词库部署工具（可选）
│   ├── build_dict.py            从上游码表生成 data\wubi86.txt
│   ├── make_freq.py             生成大厂词频表
│   ├── make_logo.py             把 AI 原图处理为 logo.png / logo.ico / 预览图
│   ├── update_dict.py           持续更新：拉取上游 -> 重建 -> 自动部署到已安装目录
│   ├── build_poetry_dict.ps1    生成古诗词整句词条
│   ├── merge_poetry_dict.ps1    合并诗句进主词库
│   ├── upgrade.ps1              版本化部署脚本（开发机覆盖升级用）
│   ├── dictdeploy.cpp           词库部署工具源码（校验/备份/原子替换）
│   ├── input_probe.cpp          Mock TSF 集成测试（36 项，无需真实 GUI）
│   ├── cand_probe.cpp           候选窗模型/渲染/settings 自检（24 项）
│   ├── learning_test.cpp        调权/新词发现/排序/用户词库单元测试（49 项）
│   └── verify.py                综合验证（DLL/注册表/COM/接口/导出/安装器/词库）
└── build/                       编译产物（不入库）
```

## macOS 版本

同一套 `src/` 内核，经 `platform/macos/` 的 Win32 兼容垫片编译成 InputMethodKit 输入法
（bundle id `com.whatisnull.inputmethod.WangWubi86`），功能与 Windows 版一致。

**Intel 与 Apple Silicon 通用**：产物是 fat 二进制，同一份包装到两种机器上都是原生运行，
不依赖 Rosetta。`build.sh` 默认同时编 `-arch x86_64 -arch arm64`；注册工具 `wubi-register`
的架构从 app 二进制自动推导，保证与之对齐；任一架构缺失，构建与 CI 都直接失败。

```
# 需要 Xcode Command Line Tools
platform/macos/build.sh         # → dist/WangWubi86.app（x86_64 + arm64）
platform/macos/package.sh       # → dist/macos-release/WangWubi86-<版本>.pkg / .dmg
platform/macos/test_engine.sh   # 引擎命令行自检：词库加载 / 按键状态机 / 候选排序
```

只想出单架构（排查问题用）可覆盖：`WUBI_ARCHS="arm64" ./platform/macos/build.sh`。

安装方式与搜狗、百度输入法一致：双击 `.pkg` 走系统向导装到 `/Library/Input Methods`，
再到「系统设置 → 键盘 → 输入法」添加。卸载运行 `pkg/uninstall.sh`。
macOS 26 起系统只扫描 `.app` 后缀，且需写入 `AppleEnabledThirdPartyInputSources` 白名单才会被接受，
这两点由 `tools/wubi-register.c` 处理。

**分发不做 Apple 签名、不做公证**：app 用 ad-hoc 签名，pkg 未签名，所以首次安装会被 Gatekeeper 拦，
首次打开会被拦一次，需要到**「系统设置 → 隐私与安全性 → 仍要打开」**放行（macOS 15 起已取消右键打开这条路）。本仓库不需要 Developer ID 证书。
细节与已知限制见 [platform/macos/README.md](platform/macos/README.md)。

CI 在 Intel runner 上编出双架构包，另有一个 Apple Silicon runner 作业真跑
`test_engine.sh`，避免出现“包里有 arm64 切片、实际一跑就崩”却没被发现。

## 安装（推荐：双击安装程序）

双击 `dist\王的五笔安装程序.exe`，按向导：
1. 阅读介绍与许可协议，选「我同意」→「下一步」；
2. 确认安装目录（默认 `%LOCALAPPDATA%\WubiIME`）→「下一步」开始安装；
3. 进度走到「注册系统输入法」时会弹出 **UAC 管理员确认**（显示「未知发布者」属正常，自研未签名）→ 点「是」；
4. 安装完成页提示已加入系统输入法列表 →「完成」；
5. 按 **Win+Space**，或点任务栏右下角输入指示器，选择「王的五笔」；
6. 打开记事本输入 `khlg`，光标处显示蓝色下划线编码 `khlg`，候选窗出现「1.中国」，空格上屏。

**Windows 11 为什么之前“添加输入法特别绕”**：Win10/11 只承认写在系统级（HKLM）的 TSF 注册，
而且不会自动把新输入法加入当前用户的输入法列表——“设置 → 语言和区域 → 中文(简体) → 语言选项 → 键盘 →
添加键盘”里，只列出已在用户输入法列表中的项。v1.4.0 已改为：系统级注册（一次 UAC）+ 自动 `InstallLayoutOrTip`
加入当前用户输入法列表，所以装完即出现在 Win+Space 里，不用再翻设置。若手动移除过，可在「王的五笔设置 → 概览」
点「添加到输入法列表」一键恢复（手动路径：设置 → 时间和语言 → 语言和区域 → 中文(简体) → 语言选项 → 键盘 → 添加键盘）。

卸载可在「王的五笔设置 → 概览 → 卸载」、系统「设置 → 应用 → 已安装的应用」，
或运行 `%LOCALAPPDATA%\WubiIME\王的五笔安装程序.exe --uninstall`（会再弹一次 UAC 清理系统级注册）。
卸载保留 `%APPDATA%\WubiIME` 用户词库与设置。

命令行静默模式：
```
dist\王的五笔安装程序.exe --install
dist\王的五笔安装程序.exe --install --dir=D:\Apps\WubiIME
dist\王的五笔安装程序.exe --uninstall
```

## 从源码重建

> 仓库已内置编译好的码表 `data/wubi86.txt`，只想编译程序、不改词库的话**跳过第 1 步**即可。
> 要重建词库才需要上游码表：`git clone https://github.com/KyleBing/rime-wubi86-jidian data/rime-wubi86-jidian`

```
# 1. 构建词库（首次/更新后，需要上游码表目录）
python tools\build_dict.py

# 2. 编译 DLL（便携 MinGW-w64，全静态链接，无运行库依赖）
tools\build_mingw.bat

# 2b. 编译 32 位壳 build\WubiIME_x86.dll（打包安装程序必需，缺失会直接中断）
#     i686 工具链放 tools\mingw\mingw32\bin，或用环境变量 WUBI_MINGW_X86 指定其 bin 目录
pwsh -NoProfile -File tools\build_mingw_x86.ps1

# 3. 编译设置中心 dist\WubiCenter.exe → dist\王的五笔设置.exe
tools\build_manager.bat

# 4. 打包单文件安装向导 dist\WubiSetup.exe → dist\王的五笔安装程序.exe
#    （需先有 build\WubiIME.dll 与 dist\WubiCenter.exe）
tools\build_setup.bat

# 5. 可选：独立词库更新工具 dist\词库更新.exe
tools\build_dictdeploy.bat

# 6. 核心逻辑单元测试（调权 / 新词发现 / 排序 / user.dict，49 项）
tools\learning_test.exe data\wubi86.txt

# 7. 候选窗模型/渲染自检（24 项，生成 tools\shot_*.png）
tools\cand_probe.exe

# 8. Mock TSF 集成测试（36 项）
build\input_probe.exe

# 9. 综合验证
python tools\verify.py
```

> 重编译测试程序（以 `input_probe` 为例）：
> `g++ -std=c++17 -O2 -DUNICODE -D_UNICODE -I src tools/input_probe.cpp src/dict.cpp src/learner.cpp src/ranker.cpp src/discovery.cpp src/settings.cpp src/displayattr.cpp src/candidate.cpp src/wubi_tsf.cpp src/guids.cpp -o build/input_probe.exe -static -lgdiplus -lole32 -luuid -luser32 -lgdi32 -loleaut32`

## 使用

- 输入五笔编码（如 `khlg`），编码以蓝色下划线显示在光标处，候选窗出现在光标下方。
- `空格` / `回车` 上屏当前高亮候选（默认首个）；`1`~`9` 选当前页第 1~9 个，`0` 选第 10 个；
  `退格` 删编码；`Esc` 清空取消；`←/→` 移动高亮（自动翻页），`↑/↓` 在展开态换行；
  `PgUp / PgDn` 或 `- / =` 翻页；满 4 码继续按字母自动先上屏当前候选再开下一段。
- 标点等非编码键：先提交当前候选，再把标点原样上屏。
- 候选多于 10 个时点「更多 +」展开（每页 25 个，最多 50 条），再点「收起 -」折叠；滚轮 / 页码箭头翻页、点击候选上屏。
- **外观设置**：设置中心 → 外观设置，可选字号（100/115/130%）与配色（跟随系统 / 浅色 / 深色），实时预览，
  修改后立即保存并生效，下一次按键即采用新外观，无需重装或重启（配置文件由设置中心自动维护，无需手动编辑）。
- **点击调权**：每次选词更新 `%APPDATA%\WubiIME\user.dict`（UTF-8，原子写）。同码下选过一次的候选立刻前移（约 +10 分）。
- **新词发现**：逐字输入 2~4 个汉字（间隔 ≤6 秒），自动合成编码并保存为新词：
  - 例：逐字输入「碳」「氢」→ 记录 `碳氢 → dmrn`；之后输入 `dmrn` 候选末尾出现绿色「新」徽标，点选一次分数 6.00 → 14.24。
  - 规则：二字词每字前 2 码；三字词前两字各 1 码 + 末字前 2 码；四字词每字第 1 码。
- **用户词库文件**：`%APPDATA%\WubiIME\user.dict`
  `编码<TAB>词<TAB>选中次数<TAB>新鲜度<TAB>tick<TAB>custom(1=自造新词)`。
- **配置文件（内部使用，无需手动编辑）**：`%APPDATA%\WubiIME\settings.ini`
  由设置中心自动维护；普通用户无需修改任何配置文件即可使用在线词库更新。
  ```ini
  [ui]
  scale=100    ; 85..160（界面倍率）
  theme=auto   ; auto | light | dark

  [update]     ; 仅高级用户 / 自建镜像时可选覆盖，留空即使用内置开源词库源
  dictUrl=     ; 自定义词库源（支持 Rime 码表 yaml 与 词<TAB>编码<TAB>权重 txt）
  appUrl=      ; 软件更新检查地址：第 1 行版本号，第 2 行新版安装程序下载地址
  ```

## 更新词库（不用重打/重装 exe）

**词库在哪里：**
- 项目源码：`data\wubi86.txt`（207537 条，格式：`文本<TAB>编码<TAB>权重`，UTF-8）
- 安装后实际使用：`%LOCALAPPDATA%\WubiIME\data\wubi86.txt`（备份为同目录 `wubi86.txt.bak`）

输入法内核每次按键前检查词库修改时间与大小，变化即热重载（原子切换；半文件/损坏文件保留旧词库）。
所以替换那个 txt 即生效，**不用重新打 exe、不用重装、不用注销重启**。

四种更新方式（任选其一）：

1. **设置中心（推荐）**：打开「王的五笔设置 → 词库更新」——点 **「检查并更新词库」** 即可自动获取开源词库源
   （[KyleBing/rime-wubi86-jidian](https://github.com/KyleBing/rime-wubi86-jidian) 的 `wubi86_jidian.dict.yaml`）最新词条；
   内置 `raw.githubusercontent.com` → `cdn.jsdelivr.net` → `fastly.jsdelivr.net` → `gh-proxy.com` 四条线路自动容错；
   下载内容与本地词库智能合并（保留已调校词频、自造新词与扩展词），校验后备份 `.bak` 并原子替换。
   也可点「导入本地词库…」选择 txt / Rime 码表 yaml 文件离线更新。
2. **一键更新（开发机）**：`python tools\update_dict.py`（`git pull` 上游码表 → 重建 → 自动部署；支持
   `--no-pull` / `--no-deploy` / `--deploy-only` / `--install-dir`）。
3. **词库更新小工具**：双击 `dist\词库更新.exe` 或把新 `wubi86.txt` 拖到图标上，或 `dist\词库更新.exe 新词库.txt`。
   校验 ≥1000 条有效词条、旧库备份 `.bak`、`.new` 原子替换；支持 `--silent`。
4. **手动替换**：复制覆盖 `%LOCALAPPDATA%\WubiIME\data\wubi86.txt`。

> 回滚：把 `wubi86.txt.bak` 复制回 `wubi86.txt` 即可。

词库热重载由引擎自动完成：替换 `%LOCALAPPDATA%\WubiIME\data\wubi86.txt` 后的下一次按键即生效。

## 更新软件（检查新版本）

设置中心「软件更新」页：
- 点「检查更新」查询新版本；发现新版本时显示淡蓝版本卡与「下载并安装 vX.Y.Z」按钮，自动下载、校验 MZ、
  保存到临时目录并启动新版安装向导；
- 也可直接运行新版安装程序，或点「选择安装程序…」启动已下载的安装包；覆盖安装会保留用户词库、自造新词与外观设置。
- 当前发行版未接入软件更新服务器时，点击「检查更新」会提示使用新版安装程序覆盖安装，不再要求用户编辑配置文件。
- 开发者 / 自建更新服务可选用 `settings.ini` 的 `[update] appUrl=`（第 1 行版本号，第 2 行安装包地址）覆盖。

## 词库来源

- 编码骨架：[KyleBing/rime-wubi86-jidian](https://github.com/KyleBing/rime-wubi86-jidian)（极点86，持续更新）
- 大厂词频：[maqibg/sougouscel](https://github.com/maqibg/sougouscel)、腾讯词向量词频、THUOCL
- 调频算法：借鉴 [librime](https://github.com/rime/librime) 的贝叶斯 + 时间衰减模型

> 当前状态（v1.7.35）：`verify.py` 全绿；`input_probe` 32/32、`cand_probe` 24/24、`learning_test` 49/49；
> 设置中心六页截图核对通过；「检查并更新词库」端到端实测通过（上游已是新版，mock 码表源合并成功、`.bak` 备份正常）；
> 安装程序覆盖安装后 `HKLM\SOFTWARE\Microsoft\CTF\TIP\{5BA8DF07-08DC-4C6B-B4C9-10F301590C57}` 与 Win+Space 输入法列表均已生效；
> 64 / 32 双视图均已注册，企业微信等 x86 宿主真机可用（32 位壳 `LoadLibrary` → `DllGetClassObject` → `CreateInstance` 全 `S_OK`，
> 依赖全部命中 `SysWOW64`）；macOS 产物为 x86_64 + arm64 通用二进制，两个 slice 部署目标各为 10.15 / 11.0，
> 依赖全为系统库，CI 另有 Apple Silicon runner 跑引擎自检；Windows 与 macOS 双平台流水线由同一 tag 触发、版本自动对齐；
> 词库 207537 行，`duiq` 首条为「雄关漫道真如铁」。
