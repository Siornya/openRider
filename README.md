# openRider

面向 Unreal Engine 的开源 IDE 原型。首轮交付 C++ 命令行核心和 UE 编辑器插件。在样例游戏的一处 C++ 调用上执行查询，可以同时看到 C++ 引用及调用该成员的蓝图节点，随后在 Unreal Editor 中打开并选中具体节点。

实现取舍、实机验证、平台差异与待讨论项见[首轮审阅文档](docs/round-one-review.md)。

## 在 macOS 复现

准备 UE 5.8.2（含引擎源码头文件与随附的 Boost 1.88 头文件）、匹配的 Xcode、clangd、CMake 3.20 或以上版本及 Python 3.9 或以上版本。从仓库根目录运行。把引擎目录换成本机路径。

```sh
UE_ROOT='/Users/Shared/Epic Games/UE_5.8'
python3 scripts/prepare.py "$UE_ROOT"
python3 scripts/verify.py /usr/bin/clangd
```

准备脚本使用仓库内的 `fixture/Probe.uproject`，编译 Editor 目标，导出编译数据库，生成四个真实蓝图资产，再启动另一个 UE 进程读取已保存的数据。已有样例会保留。构建产物和本机绝对路径索引位于忽略目录。每个步骤的日志位于 `.cache/`。

测试按行为维护。样例在调用、声明和定义的标识符旁用 `/* @target-call */` 等注释标出光标位置，脚本从当前文本计算 UTF-16 行列。预期命中的类、蓝图和引用由测试独立指定。调整排版或重构实现后沿用同一组断言，功能约定发生变化时再调整预期。

### 在同一工程会话中编辑和查询

交互入口是 `openrider session`。桌面宿主打开工程时启动一次核心，保留它的标准输入和输出。核心启动一个 clangd 并载入工程编译单元，输出 `ready` 后接受请求。下面三条请求在同一个进程中完成查引用、成员补全和进程状态查询。

```sh
build/openrider session fixture/Probe.uproject .cache/db .cache/blueprints.json /usr/bin/clangd <<'EOF'
{"id":1,"method":"refs","file":"Source/Probe/ProbeActors.h","line":11,"column":10}
{"id":2,"method":"completion","file":"Source/Probe/ProbeActors.cpp","line":7,"column":9}
{"id":3,"method":"status"}
{"id":4,"method":"close"}
EOF
```

每行是一条 JSON 消息。响应携带相同的 `id` 及 `result` 或 `error`。`file` 接受绝对路径或相对工程目录的路径。输入行和 UTF-16 列均从 1 开始。切换文件后继续使用同一连接。

- `refs` 直接查询 C++ 引用，支持普通函数和成员。编译数据库有效即可启动会话，蓝图索引路径可指向尚未生成的文件。
- `cppReferences` 给出源码位置。`blueprintStatus` 为 `ready` 时，`blueprintCalls` 是该反射函数的已保存蓝图直接调用；`notApplicable` 表示有效索引中没有匹配的反射函数。`notScanned`、`stale`、`unavailable` 分别表示缺索引、资产已变化或蓝图数据无法使用，此时保留源码结果并通过 `blueprintError` 说明原因。
- `definition` 与 `refs` 使用相同的光标参数。蓝图反查用 `declaration`，传入结果中的 `asset`、`graph` 和 `node`。
- `change` 接收 `file`、完整缓冲区 `text` 和逐文件递增的整数 `version`（初始版本 1）。后续查询直接使用未保存的内容。宿主也应转发外部源码改动。
- 重新导出蓝图索引后发送 `reloadIndex`。关闭工程时发送 `close` 或关闭标准输入，核心随后退出并回收 clangd。

独立复测常驻行为可运行 `python3 scripts/verify_session.py /usr/bin/clangd`。脚本检查连续操作前后的进程号、修改后的引用结果和关闭行为，并报告首次就绪耗时及未保存修改到查到新引用结果的耗时。

### 单次 CLI 查询及蓝图节点聚焦

```sh
build/openrider refs fixture/Probe.uproject .cache/db .cache/blueprints.json \
	/usr/bin/clangd fixture/Source/Probe/ProbeActors.cpp 7 10 > .cache/refs.json
python3 -m json.tool .cache/refs.json
python3 scripts/focus.py \
	"$UE_ROOT/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" \
	fixture/Probe.uproject .cache/refs.json 1
```

CLI 接收从 1 开始的行和 UTF-16 列号。返回的 C++ 位置采用 LSP 的从 0 开始的行列。样例预期有一处 C++ 引用，蓝图调用列表含 BP_A、BP_B。最后一个参数选择第几条蓝图结果。加 `--verify` 会启动专用编辑器，读取实际图表及选中节点，验证后自动退出。已经打开该工程时，也可在 UE 控制台执行 `OpenRider.Focus <asset> <graph> <node>`。

反向查询使用结果中的三个字段。GUID 在重新生成资产时可能改变。

```sh
build/openrider declaration fixture/Probe.uproject .cache/db .cache/blueprints.json \
	/usr/bin/clangd '<asset>' '<graph>' '<node>'
```

修改并保存蓝图后重新运行准备脚本可刷新索引。编译规则或 UBT 响应文件改变后也应重新准备。macOS 可用 `python3 scripts/profile_macos.py /usr/bin/clangd` 复测三次 CLI 查询。

## Windows 复测入口

以下流程待 Windows 实机验证。准备 UE 5.8.2 支持的 MSVC、Windows SDK、CMake、Python 和 LLVM clangd。在 PowerShell 中执行，按本机安装情况替换路径。

```powershell
$ueRoot = 'C:\Program Files\Epic Games\UE_5.8'
$clangd = (Get-Command clangd.exe).Source
py -3 scripts/prepare.py $ueRoot
py -3 scripts/verify.py $clangd
py -3 scripts/focus.py "$ueRoot\Engine\Binaries\Win64\UnrealEditor.exe" fixture/Probe.uproject .cache/refs.json 1 --verify
```

Windows 脚本按 Visual Studio 多配置生成器的 `build/Release` 路径查找产物。若失败，记录 `.cache/` 中的对应阶段日志、clangd 版本和实际生成器。
