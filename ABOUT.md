# 个人说明（ABOUT）

## 这是什么
**王的五笔（WANG'S WUBI 86）** 是一个从零自研的 Windows 五笔86 输入法（当前 v1.5.2）。
名字取自五笔字型发明人王永民先生的“王码五笔”，既是致敬，也代表一款专注五笔86、干净直接的输入法；英文名 WANG'S WUBI 86。
目标是解决系统自带五笔词库偏少、常用候选排序不随使用变化、界面简陋的问题；
不是 DEMO——它可以完整安装、卸载、一键在线更新词库与软件，也能分享给其他人使用。

## 设计
- 内核从零实现为系统原生 TSF（Text Services Framework）文本服务，C++ 静态链接；
  不是键盘钩子模拟，不注入其他进程、不修改系统文件。
- 支持内嵌编码预编辑（光标处蓝色下划线）、GDI+ 圆角候选窗、主题与字号设置、翻页/展开/点击选词。
- 品牌 Logo：AI 生成的深蓝渐变圆角方块 + 白色几何「五」字（收在 16~256 多尺寸 ico 中，小图标依然清晰）。
- 安装到当前用户目录 `%LOCALAPPDATA%\WubiIME`；仅「注册系统输入法」一步需要管理员确认，
  其余释放文件、加入输入法列表与创建快捷方式均免提权。
- 在系统「设置 → 应用 → 已安装的应用」中可正常卸载，也会创建开始菜单「王的五笔设置」快捷方式。
- 词库更新、点击调权、新词发现、外观设置均为本地离线功能，不联网上传输入内容；
  只有用户在设置中心主动点击「检查并更新词库 / 检查更新」时才会联网。
- 本软件按“现状”提供，仅供个人学习与自用；使用中如遇问题可随时卸载，不提供任何担保。

## 数据与隐私
- 用户词频与自造词组只保存在本机：`%APPDATA%\WubiIME\user.dict`（UTF-8 文本，可查看、备份、编辑或删除）。
- 外观设置只保存在本机：`%APPDATA%\WubiIME\settings.ini`，由设置中心自动维护，无需手动编辑。
- 词库更新由用户主动触发：设置中心「词库更新」一键在线检查并合并开源词库，或导入本地词库文件。
- 卸载保留 `%APPDATA%\WubiIME` 下的用户数据；安装程序不采集、不上传任何个人信息。

## 开源词库与致谢
- 编码骨架与在线更新源：[KyleBing/rime-wubi86-jidian](https://github.com/KyleBing/rime-wubi86-jidian)（极点五笔86 码表，91453 条有效词条，持续更新）。
  设置中心内置该仓库的多个下载线路（raw.githubusercontent.com / jsDelivr / gh-proxy），无需手工配置地址。
- 现代常用词补充：白霜拼音 [rime-frost](https://github.com/gaboolic/rime-frost) 的 `base.dict.yaml` / `exthot.dict.yaml`（GPL-3.0，用于筛选现代词与热词）、[jieba](https://github.com/fxsjy/jieba)（MIT，词性过滤），由 `tools/build_modern_dict.py` 生成 `data/wubi86_modern.txt` 并按五笔86 词组规则注入。
- 可选大厂词频：[maqibg/sougouscel](https://github.com/maqibg/sougouscel)、腾讯词向量词频、THUOCL 等，
  由 `tools/make_freq.py` 与 `build_dict.py --freq` 按五笔86重编码注入。
- 调权思路参考了 [librime](https://github.com/librime/librime) 的贝叶斯计数 + 时间衰减模型（独立实现，未复制其代码）。
- 以上开源词库/项目的版权与许可归各自作者所有，使用与再分发请遵循对应仓库的许可协议。

## 自定义与开发
- 个人自用项目，无公开联系方式；修改可直接在本地源码中调整：
  - 版本说明与个人说明：`src/brand.h`（`WUBI_VERSION_TEXT` / `WUBI_ABOUT_TEXT` / `WUBI_LICENSE_TEXT`）
  - 在线词库源：`manager/manager.cpp` 的 `DICT_MIRRORS`（内置多线路，按序容错）
  - 高级覆盖（可选）：`%APPDATA%\WubiIME\settings.ini` 的 `[update] dictUrl / appUrl`，普通用户无需设置
  - 词库 / 更新：`data/`、`tools/update_dict.py`、`dist/词库更新.exe`
