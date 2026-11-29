# 开发工具

## PS4 玩家解包工具

`tools/ps4-extract/` 是轻量 Win32 图形入口及提取核心，构建不依赖 ROM。
`tools/ps4-extract.lock.json` 固定 PkgTool 归档和配套组件的 SHA-256。

```powershell
cmake --preset windows -DEVAC_STAGE_LAUNCHER=OFF
cmake --build --preset windows --target launcher
```

双击 `out/ps4-extract-player/tools/Extract-PS4.exe` 做本地验证；该目录包含
玩家所需的工具、依赖、许可和双语说明，不是版本发布包。图形入口使用
系统 Win32 控件及静态 C++ 运行库，PkgTool 使用 Windows 的 .NET Framework 4。
正式打包按 v0.7.6 配置自动收集这些组件。脚本高级入口仍是
`tools/Extract-Ps4Pkg.ps1`，会默认找到项目内的固定 PkgTool。

## Xbox 360 ISO 玩家解包工具

`tools/xbox360-extract/` 提供独立 Win32 界面和 XDVDFS 提取核心，不依赖
外部命令行程序。`launcher` 目标构建 `out/common/bin/Extract-Xbox360.exe`，
正式包放在 `tools/`。选择 ISO 和输出位置即可提取，支持进度、取消和打开结果目录。

原生机制回归：`py -3.12 -m unittest tests.test_xbox360_extract_native`；
先构建 `xbox360_extract` 和 `xbox360_extract_cancel_test`。

## 构建工具链

在合集根目录准备工具和 SDK 依赖：

```powershell
cmake -P cmake/Bootstrap.cmake
cmake --preset windows
cmake --build --preset windows --target rexglue
```

| 路径 | 内容 |
| --- | --- |
| packages.lock.json | 全部后端共用的 LLVM 23.1.3、CMake、Ninja；固定归档、安装目录与各工具 SHA-256 |
| sdk-source.lock.json | 当前 SDK 的第三方依赖地址与固定 Git 提交 |
| ps4-source.lock.json | PS4 后端的 19 个独立依赖提交，恢复到 .deps/ps4 |
| python-tools.lock.txt | 工具解压和像素对比测试所需的 Python 依赖及 SHA-256 |
| apps/ | 本机安装的便携构建工具，不进入 Git |
| downloads/、state/ | 下载缓存和准备状态，不进入 Git |

SDK 维护源码位于 `third_party/rexglue/`。依赖从锁文件中的开源上游恢复，不需要下载旧游戏工程。`--cache-from` 是显式、可选的本机缓存参数，不作为新环境的前置条件。

PS4 后端源码在 `backends/ps4`，提取的开源图形组件及许可证在 `third_party/ps4`。准备或只读复核依赖：

```powershell
cmake --build --preset windows --target ketsui
tools/apps/tool-python/Scripts/python.exe tools/collection/ps4_sources.py verify
ctest --preset windows -R ps4
```

依赖恢复可加 `--cache-from '<缓存目录>'`；该目录下按依赖名放置干净、版本及 origin 完全匹配的 Git checkout。复制后的仓库拥有独立 Git objects，不保留旧路径、硬链接或 alternates；已有目录版本不符时保留并报告。PS4 与 360 的 SDL、Vulkan 等依赖分开恢复，互不改写。

`cmake/Bootstrap.cmake` 为所有后端准备 `tools/apps/llvm-23.1.3` 和 `tools/apps/tool-python`。Xbox 360 和启动器使用 clang++，PS4 使用 clang-cl。链接器、符号工具和 compiler-rt 来自同一发行包。`tools/collection/toolchain.py` 校验工具位置和哈希，构建收据记录实际使用的工具。

安装使用版本化目录和按锁文件区分的收据。准备工具时运行 `cmake -DEVAC_CACHE_FROM=<已有检出根目录> -P cmake/Bootstrap.cmake` 可复用已有安装。配置项目时也可传入同一缓存路径供各后端恢复依赖。首次安装从锁定的来源获取文件。

子工程配置后会核对工具路径、优化参数、安装位置和后端选项。切换编译器导致 CMake 重置缓存时，构建入口会重新配置一次，并在编译前复核。

PS4 输出分别在 `out/ps4-native` 和 `out/ps4-gpu`，收据在 `out/ps4/build-receipt.json`。收据涵盖宿主、GPU、上游依赖、构建工具和配套 PDB。构建 `ketsui` 等五款 PS4 游戏的共用运行时时无需 ROM。游戏首次启动时准备本地数据。

迁入来源和提交见 [源码来源](../docs/SOURCE_ORIGINS.json)。最初导入 SDK 时的文件快照保存在 [迁入基线](../docs/provenance/sdk-import-baseline.json)，用于追溯，不用于选择工具或恢复依赖。


## 本地出包

使用已校验的完整构建生成公开包：

```powershell
cmake --build --preset package-public
```

默认生成程序包。构建收据保留各组件的实际构建提交，发布清单另外记录本次源码提交
和 `buildCommits`。文档、打包脚本或其他独立后端变化可以复用未受影响的构建；
相关源码、共用输入或依赖锁变化时，工具会报告需要重建的组件和文件。
不再仅为了使所有收据的提交号相同而重跑全部构建。

开发构建完成时核对完整生成源码、依赖和 PDB。组包时检查维护源码及实际复制的
程序字节，不遍历私有生成目录或重读未入包的 PDB；输入哈希在同次组包中共用。
复制时计算哈希并核对目标，ZIP 写完后生成 SHA-256。输出中分别列出认证、
组装校验及压缩耗时，便于直接定位慢在哪一步。

每份最终 ZIP 只做一次真实解压，然后运行以下校验；同一 ZIP 的后续交付复用其
SHA-256 与验收记录。不要先运行 ZIP 整包 CRC 解压测试再做第二次解压。

```powershell
Expand-Archive -LiteralPath '<最终 ZIP 路径>' -DestinationPath '<新的验收目录>'
py -3.12 tools/collection/release_package.py verify --directory '<新的验收目录>'
```
