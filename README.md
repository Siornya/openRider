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

### 查一个函数并打开蓝图节点

```sh
build/openrider refs fixture/Probe.uproject .cache/db .cache/blueprints.json \
	/usr/bin/clangd fixture/Source/Probe/ProbeActors.cpp 8 10 > .cache/refs.json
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
