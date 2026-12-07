# 首轮审阅：从 C++ 光标到真实蓝图节点

2026 年 12 月 8 日。审阅基线为 `ec34eab`。本轮选择了产品中最需要实机验证的一条链路：在 C++ 源码的光标处识别成员，合并源码引用与已保存蓝图中的直接调用，打开对应节点，再从节点身份反查 C++ 声明。用户入口和双平台复测命令见 [README](../README.md)。

## 最小演示与判据

在 `ProbeActors.cpp` 第 8 行调用处查询，clangd 返回 `AProbeTarget::ApplyEffect`，声明位于 `ProbeActors.h` 第 12 行。引擎返回的反射所有者是 `/Script/Probe.ProbeTarget`。本次查询只有一处 C++ 引用，蓝图结果恰好为 A 和 B。用另一个类的声明查询则只返回 D。

| 真实资产 | 构造 | 查询目标类时 | 反向查询的实测结果 |
| --- | --- | --- | --- |
| BP_A | BeginPlay 连到目标类的调用节点 | 命中一条 | 目标类声明，第 12 行 |
| BP_B | 另一张蓝图的 BeginPlay 连到同一成员 | 命中一条 | 目标类声明，第 12 行 |
| BP_C | 只持有目标类类型的属性 | 零条 | 无调用节点 |
| BP_D | BeginPlay 调用另一类的同名函数 | 零条 | 另一类声明，第 21 行 |

分别将 A、B 的 CLI 结果交给图形编辑器，插件调用 UE 的节点聚焦 API，并在编辑器处理打开请求后读取当前图表与选中集合。两次均命中返回的节点。以下是本次两个独立会话的观察记录。自动化复测读取当次导出的 GUID。

```text
OpenRider focused /Game/ProbeFixtures/BP_A.BP_A 1CEFFD35D449F2DEA663E4A3BB77D632
OpenRider focused /Game/ProbeFixtures/BP_B.BP_B 77BF5E83434A2C093CD9A38118E88B94
```

## 各部分采用的方案

| 部分 | 本轮实现及原因 |
| --- | --- |
| 核心与工具链 | 独立 C++17 CLI 由 CMake 构建，使用本机安装的 Boost.JSON 与 Boost.Process。Python 只编排复现和验证。后续 Tauri 可以启动同一个可执行文件。当前按次启动模式适合验证数据接口。 |
| C++ 语义 | 用 UBT 为真实 Editor 目标导出编译数据库，在独立目录筛出游戏 Source 的编译单元并保留响应文件。核心直接启动原版 clangd，用 LSP 读引用和文档符号，用 clangd 扩展 `textDocument/symbolInfo` 取得光标处成员和声明位置。当前后端替换成本包括这一扩展。 |
| 蓝图数据 | Editor 模块从资产注册表枚举 `/Game` 中的 Blueprint 类资产，加载图并遍历 `UK2Node_CallFunction`，读取目标 `UFunction` 的反射所有者与成员名。运行时游戏模块只包含样例 Actor。 |
| 身份匹配 | 由引擎导出 C++ 类名、反射路径、声明头文件和成员。核心对照 clangd 的类名、声明文件和成员名，并校验头文件符号树中唯一的成员位置。无法唯一定位时返回错误。 |
| 导航 | 采用资产对象路径、图 GUID 和节点 GUID 定位。正向可以启动专用编辑器，或在已打开的工程中执行控制台命令。反向入口目前是 CLI，返回 C++ 文件 URI 及声明范围。 |
| 查询有效性 | 对保存的 `.uasset` 做 CRC32 清单比对，发现新增、移除或内容改变后要求重扫。检查项目、编译数据库、已记录的构建规则和响应文件指纹。读取失败、陌生节点及解析错误通过非零退出码报告。CRC 用于发现变更。 |

实现入口包括 [C++ 查询与合并](../core/main.cpp)、[clangd 客户端](../core/clang_client.cpp)、[蓝图导出](../fixture/Plugins/BlueprintQuery/Source/BlueprintQuery/Private/ProbeIndexCommandlet.cpp)、[节点聚焦](../fixture/Plugins/BlueprintQuery/Source/BlueprintQuery/Private/BlueprintQuery.cpp) 和[端到端断言](../scripts/verify.py)。

## 验证记录

Mac 为 arm64，macOS 27.2.1，UE 5.8.2，Xcode 27.2，Apple clangd 21.0.0。Windows 列表示当前证据状态。

| 检查 | macOS | Windows |
| --- | --- | --- |
| C++ 核心与 UE Editor 目标编译、UBT 导出、生成并重新载入四个蓝图 | 实机通过 | 未运行 |
| 成员补全、跨文件声明定位、查引用、同一 clangd 会话中添加及移除头文件符号后刷新 | 实机通过 | 未运行 |
| 从调用处及声明处查询 A/B，排除 C/D；同名类反例；A/B/D 反查 | 实机通过 | 未运行 |
| 从 A、B 两条查询结果实际聚焦并选中各自节点 | 实机通过 | 未运行 |
| 缺引擎路径、缺蓝图索引、增加资产、篡改派生编译数据库、陌生节点 | 实机通过，均给出失败状态 | 未运行 |
| LLDB 命中游戏函数断点 | 实机尝试未通过 | 未运行 |
| C# 编辑、Rider 工作台还原、VS Code 同功能内存比较 | 未运行 | 未运行 |

`scripts/verify.py` 共输出 18 项通过记录。另从已提交文件导出干净副本，在含空格的目录中从零编译核心和插件、重新生成四个资产，再次通过全部 18 项检查，记录见 `.cache/fresh-verify.log`。资产与编译数据库失效用例分别临时新增测试文件和更改测试用数据库副本。成员与节点结果来自独立 UE 进程重读磁盘资产。节点聚焦使用两次单独的图形会话。本地证据在 `.cache/verify.log`、`.cache/focus-final-a.log`、`.cache/focus-final-b.log`、`.cache/ubt.log` 和 `.cache/index.log`。导出报告零错误，两条警告来自本机 Zen 缓存锁的清理。

LLDB 设置了 `AProbeTarget::ApplyEffect` 的待解析断点，在启动命令处停滞约两分钟，子进程处于停止状态，当时系统报告 Developer Mode 关闭。测试进程已结束，日志为 `.cache/debugger.log`。断点命中仍待验证。

### 性能基线

两个游戏 C++ 编译单元、四个保存的蓝图。每次启动新的 Release CLI 和 clangd，使用已有的系统文件缓存，逐一打开游戏编译单元。按约 100 ms 间隔用 macOS ps 对 CLI 和子进程采样，取同一时刻进程树 RSS 之和的峰值。RSS 相加可能重复计入共享页，采样也可能错过瞬时峰值，耗时含轮询开销。

| 次数 | 查询耗时 | 进程树采样峰值 RSS |
| --- | ---: | ---: |
| 1 | 3.38 秒 | 477.4 MiB |
| 2 | 3.37 秒 | 481.6 MiB |
| 3 | 3.33 秒 | 501.2 MiB |

此组测量只运行 CLI 与 clangd。桌面外壳、真实大工程、冷缓存、常驻语言服务和同功能 VS Code 对照尚待测量。成品的低内存目标仍待验证。复测工具为 [macOS 采样脚本](../scripts/profile_macos.py)。

## 下一轮需要讨论的地方

1. **“引用”是否区分调用种类。** 当前 C++ 栏采用 clangd 的引用结果，蓝图栏只收集已保存的直接函数调用节点。若产品要提供“只看 C++ 调用”，需要能区分取地址、普通调用等用法的分析和用例。
2. **首版实时性与覆盖范围。** 当前按次读取整个资产清单、启动 clangd、加载小工程编译单元。建议先决定是否要支持未保存蓝图、地图中的 Level Blueprint、插件挂载点及多个 Editor 会话。这会影响常驻核心、增量索引和编辑器连接方式。反射头或引擎配置改变后当前应重新构建并导出，现有失效检测只覆盖已记录的输入。
3. **前端复用。** 已有 C++ 入口可以供 Tauri 调用。Vue 是当前偏好。OpenIDEA 采用 React，组件移植、按官方 UI 对照重做，以及两者混合的成本仍需用一个具体面板验证。可以先以同一组 A/B 结果验收焦点恢复和键盘操作。
4. **双平台、C# 与发行。** Windows 需要按 README 实机验证 MSVC 参数与 clangd 配合、路径编码和编辑器聚焦。独立 C# 服务的选型、随包分发许可、IDE 自身许可证仍待确定。Swift 原生界面属于后续选择。
5. **下一步优先级。** 建议继续。先在 Windows 复测相同正反例，再把这条已验证的查询接进一个工作台面板；是否优先做常驻查询取决于可接受的交互延迟。对完整 Rider 工作流、ReSharper C++ 重构能力及生产项目的覆盖，后续分别验收。
