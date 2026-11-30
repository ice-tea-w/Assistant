# Assistant

> Windows 桌面助手：`Alt+Space` 搜应用和文件，顺手把下载完的文件接住、归类、追踪去向。

[![CI](https://github.com/ice-tea-w/Assistant/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ice-tea-w/Assistant/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11%20x64-lightgrey)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus)
![Qt 6](https://img.shields.io/badge/Qt-6-41CD52?logo=qt)

![主面板 · 数据看板](docs/features/ui-preview/insight-implemented.png)

## 这是什么

一个用 **C++20 + Qt 6 Quick** 写的 Windows 桌面工具。搜索只是入口，重头戏在文件治理：

- **检索**：应用、文件、计算器共用一次输入，k-way merge 统一排序；
- **文件索引**：Win32 扫描 + 事件增量，20 万级文件仍可交互；
- **下载收件箱**：识别下载完成 → 接管 → 查重 → 按规则归档 → 追踪文件去了哪；
- **设备同步**：两台机器用 6 位码直连，不走网盘、不做中继；
- **插件市场**：插件贡献页面与命令，安装/升级/卸载有完整流水线。

它不是一个「启动器换皮」：上面每一条都有对应的设计文档、测试和踩坑记录（`docs/devlog/`，28 篇）。

## 功能

| 模块 | 能做什么 | 关键实现 |
|---|---|---|
| 全局检索 | `Alt+Space` 唤起；应用 / 文件 / 计算器统一结果，`↑↓` 选择、`Enter` 打开 | `ISearchProvider` + k-way merge，每个 provider 自截 top-20 |
| 文件索引 | 全盘/指定根扫描；新建、改名、删除 3 秒内可见；冷启动先可查再校正 | 句柄栈 DFS、`ReadDirectoryChangesW` + OVERLAPPED、不可变快照 COW 发布 |
| 查询语法 | `:doc` `:img` `ext:pdf` `in:downloads` `size:>10mb` `date:7d` `-草稿` `"完整短语"` | 过滤先于打分；只带过滤 token 时按 mtime 列最近文件 |
| 下载收件箱 | 浏览器/IM 下载完成后自动拉入收件箱；查重、去重裁决、归档建议、撤销 | 完成判定（临时后缀 + 稳定期 + 独占打开）、`FileId`/`quickSig`/`fullSig` 身份、journal 对账 |
| 去向追踪 | 文件被移走/改名后仍能显示真实路径；找不到时标记待定位 | 同卷 FileId、跨卷 size+mtime+quickSig、多级移动链、离线反查 |
| 设备同步 | 6 位码配对；双向差集同步；冲突生成副本；单文件直发 + 离线队列 | 三方差集、`PathGuard`、TLS 1.2+（Schannel）+ 挑战应答 HMAC、ASYN v2 帧 |
| 插件市场 | 本地 zip / 在线安装、校验、启停、卸载；插件页进入左侧导航 | sha256 + zip-slip 防护、扩展点注册、服务注入、可回收生命周期 |
| 工作台 | 待办、笔记、剪贴板历史、数据看板、设置（主题/热键/开机启动/索引范围） | 每域独立 SQLite + `user_version` 前向迁移；QML 与 C++ 通过 Bridge 隔离 |
| 安全中心 | 审计链、备份库、保险箱、敏感文件扫描（实验） | 独立进程 `file_guard.exe` + `--json`，缺失时只读降级，不阻塞主程序 |

## 技术栈

| 领域 | 选型 |
|---|---|
| 语言 | C++20（`/utf-8`，MSVC） |
| GUI | Qt 6 Quick / QML + QuickControls2 |
| 构建 | CMake 3.20+，Visual Studio 2022 |
| 依赖 | vcpkg（`x64-windows`）：Qt6、spdlog、nlohmann_json、miniz |
| 存储 | SQLite（Qt6::Sql，WAL）；每个功能独立库 + 独立连接 |
| 测试 | Qt Test（QTest），17 个 ctest 目标（含 golden 与安全模块） |
| 打包 | Inno Setup 6，per-user 安装，固定 AppId 覆盖升级 |

## 架构

```mermaid
flowchart TB
    UI["QML 界面<br/>搜索浮窗 · 主面板 · 插件页"]
    BRIDGE["桥接层<br/>AppBridge · PanelBridge · SyncBridge · InboxBridge · PluginBridge"]
    subgraph DOMAIN["能力域"]
        direction LR
        SEARCH["检索<br/>QueryParser → ScoreEngine → QueryEngine"]
        INDEX["文件索引<br/>FileScanner · FileWatcher · FileSnapshot"]
        INBOX["下载收件箱<br/>IngestEngine · TrackingEngine · DownloadRules"]
        SYNC["设备同步<br/>SyncEngine · NetTransport · SyncServer"]
        PLUGIN["插件系统<br/>PluginManager · Installer · Catalog"]
    end
    INFRA["基础设施<br/>SQLite（每域独立库 + 迁移）· Logger · ConfigManager · Win32"]
    UI --> BRIDGE
    BRIDGE --> DOMAIN
    DOMAIN --> INFRA
```

几个刻意的边界（不是漏做）：

- **索引不走 USN/MFT**：那需要管理员权限且只支持 NTFS；这里用 `ReadDirectoryChangesW` + 冷启动快照，换取零权限和通用性。
- **同步不做中继**：直连优先，CGNAT 环境明确不支持，而不是假装能打洞。
- **插件不是安全沙箱**：进程内完全信任，只做路径与权限门控；真要隔离得换进程/权限模型。

## 性能

开发机实测，Release，NVMe SSD；数字可用 `assistant_bench` 复现：

| 场景 | 规模 | 结果 |
|---|---|---|
| 全量扫描 | 31,845 个文件 | 459–502 ms（约 6.7 万文件/s） |
| 冷启动可查询 | 32,953 条索引 | 265 ms |
| 查询 P50 | 20 万条索引，1–3 字符 | 77–81 ms |
| 启动枚举 | 6,679 条，24h 内二次启动 | 0 次枚举（目录 mtime 闸门） |

> 还没到位的目标：20 万条 3 ms（需要位图预筛 + 目录字典编码，见 `docs/architecture/文件检索重构方案.md`）。当前数据是真实值，不粉饰。

## 快速开始

前置：Windows 10/11 x64、VS2022（Desktop C++）、CMake ≥ 3.20、vcpkg。

```powershell
git clone https://github.com/ice-tea-w/Assistant.git
cd Assistant

# 1) 依赖（vcpkg classic 模式；路径换成你的 vcpkg）
vcpkg install qtbase:x64-windows qtdeclarative:x64-windows `
  spdlog:x64-windows nlohmann-json:x64-windows miniz:x64-windows

# 2) 配置 + 编译
cmake -B build -S . -G "Visual Studio 17 2022" -A x64 `
  -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
  -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Debug --parallel

# 3) 运行（run.bat 会把 vcpkg 的 Qt bin 加进 PATH）
.\build\Debug\run.bat
```

> 第一次装 Qt 需要从源码构建，可能几十分钟到一小时；CI 用预编译 Qt，不重复这段。

## 测试

```powershell
ctest --test-dir build -C Debug --output-on-failure
```

17 个 ctest 目标、151 个 QTest 用例，另有插件核心单测（625 条断言）、golden 语义对比和性能基准。

`net_tls` 在 Qt 6.11.1 / Schannel 下有一条断言失败（见 `docs/devlog/2026-11-12.md`），CI 暂时排除，其余全跑。

## 打包

```powershell
cmake --build build --config Release --target deploy
cmake --build build --config Release --target installer
# → dist\Assistant-0.3.0\  和  dist\Assistant-0.3.0-setup.exe
```

`deploy` 递归解析 DLL 依赖并生成 `qt.conf`；`installer` 调 Inno Setup 6。安装包未签名，首次运行可能被 SmartScreen 拦。

## 项目结构

```
include/              C++ 头文件（core / database / ui / contract）
src/                  实现，按能力域分目录
resources/qml/        QML 页面与 Style.qml 单例
tests/                QTest 用例、golden、benchmark
docs/architecture/    设计文档（检索、治理、同步、插件、四模块）
docs/devlog/          按日期的开发日志与故障复盘
docs/troubleshooting/ 踩坑记录（junction、UNC、moc、编码……）
tools/file_guard_cpp/ 安全模块（独立构建）
installer/            Inno Setup 脚本
```

## 文档

- [功能层次图](docs/architecture/功能层次图.md)：四层结构与「已落地 / 未落地」清单
- [文件检索重构方案](docs/architecture/文件检索重构方案.md)：快照、扫描、打分、性能目标
- [文件治理功能设计](docs/architecture/文件治理功能设计.md)：收件箱、追踪、归档规则
- [设备同步 · 公网直连设计](docs/architecture/设备同步-公网直连设计.md)：帧协议、认证、配对
- [开发日志](docs/devlog/)：每个决定和每次翻车的现场

## 已知限制

- 只支持 Windows 10/11 x64；Qt 6 + vcpkg 的构建链偏重。
- 安装包未签名；自动更新未做；崩溃报告（Crashpad）未接。
- 插件在进程内运行，属于「完全信任 + 能力门控」，不是安全沙箱。
- 设备同步不支持中继，CGNAT / 对称 NAT 环境连不上。
- 安全中心的策略库（`security.db`）与文件操作网关仍在下一阶段。
- 20 万条查询距 3 ms 目标仍有差距（见上）。

## License

[MIT](LICENSE)
