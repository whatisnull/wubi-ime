# 王的五笔 · WANG'S WUBI 86

**从零自研的五笔86 输入法｜Windows（TSF）+ macOS（InputMethodKit）双平台｜21 万词条｜五笔拼音混输 · 点击调权 · 新词发现 · 词库热更新**

[![release](https://img.shields.io/github/v/release/whatisnull/wubi-ime?label=release&color=2563eb)](https://github.com/whatisnull/wubi-ime/releases)
[![Windows](https://img.shields.io/badge/Windows-10%20%7C%2011-0078D6)](https://github.com/whatisnull/wubi-ime/releases)
[![macOS](https://img.shields.io/badge/macOS-Intel%20%2B%20Apple%20Silicon-111111)](https://github.com/whatisnull/wubi-ime/releases)
[![license](https://img.shields.io/badge/license-MIT-22c55e)](LICENSE)
[![downloads](https://img.shields.io/github/downloads/whatisnull/wubi-ime/total?color=8b5cf6)](https://github.com/whatisnull/wubi-ime/releases)

名字取自五笔字型发明人王永民先生的「王码五笔」——既是致敬，也代表一款只做五笔86、干净直接的输入法。

## 界面

> 下面所有截图都由程序自身的渲染代码绘制、候选词来自真实词库查询，不是设计稿。

**Windows · 输入 `khlg` → 候选窗**

![Windows 候选窗（浅色）](docs/images/win-cand-light.png)

<table>
<tr>
<td><img src="docs/images/win-cand-dark.png" alt="Windows 候选窗（深色）" width="450"></td>
<td><img src="docs/images/win-cand-large.png" alt="Windows 候选窗（大字号）" width="450"></td>
</tr>
<tr>
<td align="center">深色主题</td>
<td align="center">130% 字号</td>
</tr>
</table>

**macOS · 同一套候选窗（Cocoa 自绘，逐项对齐）**

<table>
<tr>
<td><img src="docs/images/mac-cand-light.png" alt="macOS 候选窗（浅色）" width="450"></td>
<td><img src="docs/images/mac-cand-dark.png" alt="macOS 候选窗（深色）" width="450"></td>
</tr>
<tr>
<td align="center">浅色 · 折叠 2 行</td>
<td align="center">深色 · 2 行</td>
</tr>
</table>

**130% 字号**

![macOS 候选窗大字号](docs/images/mac-cand-large.png)

**「王的五笔设置」设置中心**

![设置中心](docs/images/win-settings.png)

## 为什么再写一个五笔

系统自带的微软五笔能用，但几件事一直让人别扭；市面上的第三方五笔要么收费，要么捆广告和云同步。于是干脆自己写一个，只做五笔86。

| 常见的别扭 | 本项目的做法 |
|---|---|
| 词库偏旧，专业词与古诗词基本没有 | 215,045 条，含 7,509 条现代常用/网络热词与古诗词 5932 条；四种方式随时换词库 |
| 候选窗小、样式单一，长时间盯着累 | GDI+ / Cocoa 自绘：圆角卡片、深浅主题、字号三档、悬停高亮、页码导航 |
| 词序固定，打久了也不顺手 | 点击调权：选中一次约 +10 分，越用越靠前，久不用自动衰减 |
| 云同步、账号、后台常驻 | 全本地：无账号、无联网依赖（只有你主动点「检查更新」时才联网） |

## 核心特性

| 能力 | 说明 |
|---|---|
| **架构** | 薄壳 + 独立引擎进程（与微软五笔、搜狗同构）：`WubiIME.dll` 只收键/画候选/上屏，编码状态机、词库、排序、学习全在 `WubiEngine.exe`，走命名管道通信 |
| **正统 TSF** | 注册进系统的文本服务，不是键盘钩子模拟；兼容性与系统输入法一致 |
| **64 / 32 位双壳** | 同时注册 `WubiIME.dll` 与 `WubiIME_x86.dll`，企业微信、旧版 Office 等 x86 宿主也能切到 |
| **内嵌预编辑** | 编码以蓝色下划线显示在光标处（`ITfDisplayAttributeProvider` + `ITfComposition`），应用不支持时回退到候选窗顶栏 |
| **候选窗** | 折叠 2×5=10 个一页 / 最多 50 个候选；页码 `‹ 1/5 ›` 翻页、滚轮滚动翻页、自造词绿色「新」徽标、鼠标点击直接上屏 |
| **五笔拼音三模式** | 设置 → 外观设置可选 **纯五笔（默认）/ 五笔拼音混合 / 纯拼音**；支持全拼、首字母简拼、全简混合、多段组合与整句切分（`nhzg`→你好中国、`woxiangxuehao`→我想学好） |
| **同源双词库** | 拼音词库由同一份 `data/wubi86.txt` 派生（209,967 词条），头部带五笔源哈希；纯五笔模式不加载拼音索引，缺失或不同源自动回退纯五笔；在线更新时五笔/拼音成对校验、成对写入 |
| **跨平台** | Windows 用 GDI+，macOS 用 Cocoa + CoreText，几何与配色常量逐值对齐；两平台都出通用/双架构包 |

<details>
<summary><b>展开看更细的实现说明</b></summary>

- **薄壳 + 引擎的好处**：升级逻辑或词库只要重启引擎进程，**不必重启每一个打过字的宿主程序**；引擎异常退出后壳会自动重新拉起，宿主无感知；多个宿主共享同一个引擎实例，20 万行词库只解析一次。
- **点击调权**：最终分 = 静态词频 + `9×ln(1+选中次数) + 2×近期使用强度`。选中一次约 +10 分（同码权重差中位数约 10），点一次就能超过上一档候选。
- **新词发现**：连续逐字输入词库没有的 2~4 字组合（间隔 ≤6 秒），自动按五笔86 词组规则合成编码存进 `user.dict`（绿色「新」徽标），每被选中一次按调权逐步前移。
- **健壮性**：选词后 `user.dict` 与 `settings.ini` 原子写入（`.tmp` + `MoveFileEx` 替换）；标点自动先提交候选；满 4 码续输自动分段；无候选编码原样上屏；修饰键不打断编码；失焦 / Esc / 退格正确清理；全部静态链接、无第三方运行库依赖。
- **词库热更新**：引擎每次按键前比对词库的修改时间与大小，变化即原子热重载；半文件/损坏文件保留旧词库。
- **软件更新**：设置中心「软件更新 → 检查更新」向固定的 `latest.txt` 取版本信息（第 1 行版本号、第 2 行安装包地址），有新版本时一键下载并拉起安装程序；该文件由流水线在打 tag 时自动生成，地址永久不变。想走自建镜像就改 `settings.ini` 的 `[update] appUrl`，写 `off` 关闭检查。

</details>

## 下载与安装

到 [Releases](https://github.com/whatisnull/wubi-ime/releases) 下载最新版本。

### Windows 10 / 11

下载 `WangWubi86-<版本>-setup.exe`（约 15MB，单文件，内含 64 位与 32 位两份壳）：

1. 双击，读许可协议 →「我同意」→「下一步」
2. 确认安装目录（默认 `%LOCALAPPDATA%\WubiIME`）→「下一步」
3. 进度走到「注册系统输入法」时弹出 **UAC**（显示「未知发布者」属正常，自研未签名）→ 点「是」
4. 完成后按 **Win+Space** 切到「王的五笔」，打开记事本输入 `khlg`，看到候选窗「1.中国」即成功

静默安装 / 卸载：

```
WangWubi86-<版本>-setup.exe --install
WangWubi86-<版本>-setup.exe --install --dir=D:\Apps\WubiIME
WangWubi86-<版本>-setup.exe --uninstall
```

卸载也可以走「设置 → 应用」或「王的五笔设置 → 概览 → 卸载」，会保留 `%APPDATA%\WubiIME` 里的用户词库与设置。

### macOS

下载 `WangWubi86-<版本>-macos.dmg`（推荐，内含 pkg 与安装说明），或直接下 `.pkg`。

1. 挂载 dmg → 双击里面的 pkg
2. 弹出「Apple 无法验证…」→ 点「完成」
3. **系统设置 → 隐私与安全性** → 向下滚到「安全性」→ 点「仍要打开」→ 输入开机密码
4. 警告框再出现 → 点「打开」→ 按向导装完（输管理员密码，装到 `/Library/Input Methods`）
5. 系统设置 → 键盘 → 文字输入 → 编辑 → `+` → 中文（简体）→ 王的五笔 → 添加
6. 设置中心在**「应用程序 → 王的五笔设置」**，也可以点菜单栏上的图标打开；点一下显示，再点一下收起
7. 卸载：在设置中心「概览 → 彻底卸载」，或运行 `/Library/Input Methods/WangWubi86.app/Contents/Resources/uninstall.sh`。卸载会清理一切、不做保留：程序本体、设置程序、输入源登记，以及 `~/Library/Application Support/WubiIME` 里的用户词库、自造词、外观设置与全部缓存都会一并删除

> 本包**不做 Apple 签名、不做公证**（永久策略），所以首次一定会被拦一次，放行后系统会记为例外。
> 两者装完完全一样，dmg 只是多一份安装说明。

## 使用

| 按键 | 作用 |
|---|---|
| `空格` / `回车` | 上屏当前高亮候选 |
| `1`~`9` | 选当前页第 1~9 个 |
| `0` | 选第 10 个 |
| `←` `→` | 移动高亮（自动翻页） |
| `↑` `↓` | 上下行移动（2 行网格内） |
| `PgUp` / `PgDn`、`-` / `=` | 翻页 |
| `退格` | 删编码 |
| `Esc` | 清空取消 |
| 滚轮 / 页码箭头 | 翻页、鼠标点选上屏 |

输入满 4 码继续按字母会自动先上屏当前候选再开下一段；标点等非编码键先提交候选再原样上屏。

**外观**：设置中心 → 外观设置，字号 100 / 115 / 130%，配色跟随系统 / 浅色 / 深色，实时预览，下一次按键即生效。

## 词库

- **规模**：五笔 215,045 条（单字 26,809 + 词组 188,236），去重后 209,967 词条；拼音词库与五笔逐词条同源（209,145 条有拼音，822 条非汉字/无读音词条保留占位）
- **来源**：极点五笔86 开源码表作编码骨架 + 古诗词整句 + **现代常用词补充表**（`data/wubi86_modern.txt`，7,509 条，含“傲娇/摆烂/社牛/显眼包/松弛感/情绪价值”等；由 `tools/build_modern_dict.py` 从白霜拼音 rime-frost 词频表结合 jieba 词性过滤与人工种子表生成，并按五笔86 词组规则编码；`tools/build_dict.py` 重建时自动合并，`update_dict.py` 不会覆盖丢失）；拼音编码由 `tools/build_pinyin_dict.py` 从同一份 `data/wubi86.txt` 生成（`pypinyin==0.55.0`，声调去除、ü 写 v）
- **格式**：五笔 `文本<TAB>编码<TAB>权重`；拼音 `文本<TAB>音节空格分隔<TAB>权重`，首行头含 `source_fnv1a64` 与 `entries` 用于运行时同源校验
- **位置**：源码 `data/wubi86.txt` / `data/pinyin86.txt`；安装后 `%LOCALAPPDATA%\WubiIME\data\`（macOS 在输入法包内 `Resources/data/` 或用户目录 `~/Library/Application Support/WubiIME/data/`）

更新方式：

1. **设置中心（推荐）**——「词库更新 → 检查并更新词库」：从本仓库线路**成对下载** `wubi86.txt` + `pinyin86.txt`，校验拼音头里的五笔源哈希与词条数一致后，备份 `.bak` 并成对原子替换；任何一步失败都会回滚保留原词库。自造词与调频在用户词库 `user.dict` 中，不受影响；下一次按键自动生效
2. **手动替换**——若要替换基础词库，请同时替换 `wubi86.txt` 与同源的 `pinyin86.txt`；只替换五笔时混合/纯拼音会自动回退纯五笔（不会混用两份不匹配的词库）
3. **维护者生成拼音词库**——`python tools/build_pinyin_dict.py`（修改 `data/wubi86.txt` 后重新生成，脚本会把新哈希写进文件头）
4. **一键更新（开发机）**——`python tools/update_dict.py`（更新五笔词库后需重新运行拼音生成脚本）
5. **定期自动刷新（仓库维护）**——GitHub Actions `Dictionary Refresh` 每周一自动运行 `python tools/refresh_modern_dict.py`：从 rime-frost + jieba + `data/modern_seed.txt` 检查新的现代常用词/热词，有新增时追加到五笔词库并重建同源拼音词库后自动提交 `main`；没有新词时不产生提交，也不会自动覆盖用户本地词库

> 回滚：把 `wubi86.txt.bak` 复制回去。

## 软件自身更新

设置中心「软件更新 → 检查更新」，读取本仓库最新 Release 里固定名 `latest.txt` 的资产：

```
1.7.41
https://github.com/whatisnull/wubi-ime/releases/download/v1.7.41/WangWubi86-1.7.41-setup.exe
```

- 第一行版本号，第二行 Windows 安装包地址，第三行 macOS 安装包地址（macOS 版读第三行）；地址用 `releases/latest/download/latest.txt` 这个永久链接，每版内容由流水线自动重写，客户端不用改。
- 有新版本时会多出「下载并安装」按钮：下载在后台进行，界面不卡；下载完成后校验文件再拉起安装程序，走覆盖安装，**词库、自造词与外观设置都保留**。
- 安装要替换正在使用的程序文件，所以启动安装程序后设置中心会自动关闭，装完从开始菜单重开即可。
- macOS 版同一套逻辑：设置中心「软件更新」检查、后台下载 pkg、装前自动关窗，下载完直接拉起安装向导。
- 想用自建镜像或内网分发，Windows 改 `%APPDATA%\WubiIME\settings.ini`、macOS 改 `~/Library/Application Support/WubiIME/settings.ini`：

```ini
[update]
appUrl=https://你的镜像/latest.txt
```

写 `appUrl=off` 则关闭在线检查，页面只提示手动覆盖安装。

> 1.7.37 及更早的版本里没有默认更新地址，需要手动装一次 1.7.38，之后才能一键更新。

## 从源码构建

仓库已内置码表，只想编译程序可跳过第 1 步。

### Windows

```
# 1. 词库（需要上游码表：git clone https://github.com/KyleBing/rime-wubi86-jidian data/rime-wubi86-jidian）
python tools\build_dict.py

# 2. 64 位壳（便携 MinGW-w64，全静态链接）
tools\build_mingw.bat

# 3. 32 位壳（i686 工具链放 tools\mingw\mingw32\bin，或设 WUBI_MINGW_X86）
pwsh -NoProfile -File tools\build_mingw_x86.ps1

# 4. 设置中心 → 安装程序（需先有 build\WubiIME.dll 与 dist\WubiCenter.exe）
tools\build_manager.bat
tools\build_setup.bat
```

### macOS

```
# 需要 Xcode Command Line Tools
platform/macos/build.sh        # → dist/WangWubi86.app（x86_64 + arm64）
platform/macos/package.sh      # → dist/macos-release/*.pkg / *.dmg
platform/macos/test_engine.sh  # 引擎命令行自检
```

只想出单架构（排查问题用）：`WUBI_ARCHS="arm64" ./platform/macos/build.sh`

### 自检

```
tools\learning_test.exe data\wubi86.txt   # 调权 / 新词发现 / 排序 / user.dict
build\cand_probe.exe                      # 候选窗模型与渲染，产出 tools\shot_*.bmp
build\input_probe.exe                     # Mock TSF 集成测试
python tools\verify.py                    # DLL / 注册表 / COM / 导出 / 安装器 / 词库
platform/macos/tools/render_candidate.sh  # 离屏渲染候选窗（出 README 里的图）
```

## 目录结构

```
wubi-ime/
├── src/                     跨平台内核（C++17）
│   ├── wubi_tsf.*           Windows TSF 薄壳
│   ├── core.*               编码状态机 / 候选 / 上屏（不依赖 TSF）
│   ├── dict.*  ranker.*     词库加载查询 / 候选排序
│   ├── learner.*  discovery.*  点击调权、自造新词 / 新词发现
│   ├── candidate.*          GDI+ 自绘候选窗
│   └── ipc.*  engine_main.cpp  命名管道协议与独立引擎进程
├── installer/               安装向导（四步 + 静默 + 64/32 双视图注册）
├── manager/                 设置中心（六页面 + 在线更新）
├── platform/macos/          macOS 移植（IMK 输入法 + pkg/dmg 打包）
├── data/wubi86.txt          最终码表
├── tools/                   构建、词库生成、自检、截图工具
└── docs/images/             README 用图
```

## 发版

打 tag 触发 GitHub Actions，自动编译两端并附到 Release：

```
git tag v1.7.xx && git push origin v1.7.xx
```

流水线产出四个文件：Windows 单文件安装程序、macOS dmg、macOS pkg、词库 txt。
macOS 侧额外有一个 Apple Silicon runner 作业真跑引擎自检，避免「包里带 arm64 切片、一跑就崩」却没被发现。

## 已知限制

- macOS 版本暂无图形设置程序（对应 Windows 的「王的五笔设置」），外观与更新配置直接改 `~/Library/Application Support/WubiIME/settings.ini`（`[ui]` / `[update]` 段），改完下一次按键生效
- 词库同码候选较多（五笔86 的固有特性），冷启动时排序依赖静态权重，用几次后会按调权收敛
- Windows 侧需要一次 UAC：Win10/11 只承认 HKLM 的 TSF 注册

## 许可

MIT，详见 [LICENSE](LICENSE)。版本变更见 [CHANGELOG.md](CHANGELOG.md)，个人说明见 [ABOUT.md](ABOUT.md)。
