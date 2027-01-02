# Linux 游戏渲染与功耗调研

## 对照基线

[问题 #69](https://github.com/zxl0714/EVAC-PC-LABEL/issues/69) 的数据由 cerroverb 在 Steam Deck OLED 上测得。两边使用相同游戏数据、相同脚本路线、1280 × 720 全屏，关闭垂直同步，每组两次。CPU 以单个逻辑核心为 100%。功耗为整机读数。表中 EVAC 是 v0.11.3，不能代表当前开发分支。

| 场景 | EVAC CPU | 对方 CPU | EVAC 功耗 | 对方功耗 |
| --- | ---: | ---: | ---: | ---: |
| G2 黑版一面，50 秒，外部版 v1.3.0 | 197–211% | 48–54% | 11.0–11.4 W | 6.6–6.9 W |
| 虫姬二 1.5 街机一面，16 秒，外部版 v1.3.1-linux | 156% | 25–26% | 10.4–10.5 W | 6.3 W |

测试时已阻止 RenderDoc 加载，不能用抓帧浮层解释差距。窗口后端也不同，原测试无法拆分 Wayland、渲染器和调度分别贡献了多少。原测试没有比较输入延迟。下文依据当前源码分析，不假设历史二进制和当前代码逐项相同。

## 同样使用 Vulkan，CPU 在做什么

EVAC 将游戏代码重编译为宿主代码，图形部分仍执行 Xenos GPU 命令。游戏生成指令，工作线程解析 PM4，图形后端模拟原硬件状态并提交 Vulkan 工作。可从 [命令处理器](../third_party/rexglue/src/graphics/command_processor.cpp) 查看空闲等待和执行路径。

cerroverb 在游戏的 Direct3D 函数入口接管调用。Renut 经 plume 生成 Vulkan 工作，绕过 PM4 命令环与 EDRAM 模型。G2 有[专门的函数映射和构建步骤](https://github.com/cerroverb/espgaluda2-recomp/blob/main/cmake/renut_gpu.cmake)，[构建选项](https://github.com/cerroverb/espgaluda2-recomp/blob/main/CMakeLists.txt)保留 Xenos 路径。要在 EVAC 内复用这一思路，需要为各游戏和可执行文件版本核对入口、资源生命周期、着色器、混合和渲染目标。先用同一个外部 G2 程序切换两种渲染方式，最容易判断是否值得投入。

## 帧节奏和输入

- **显示反馈**　[呈现代码](https://github.com/cerroverb/espgaluda2-recomp/blob/main/src/renut_engine/gpu/backend/present.cpp)使用呈现 ID 和 `vkWaitForPresentKHR` 观察已提交帧。即使关闭 `renut_vsync`，仍可用呈现时间修正游戏的虚拟垂直消隐时钟。这与强制每帧等一次显示刷新是两件事。
- **异常回退**　[G2 时钟实现](https://github.com/cerroverb/espgaluda2-recomp/blob/main/src/renut_engine/futari_renut_vblank.cpp)记录过 XWayland 下合成器提前接收画面导致误判的情况。它按两秒窗口核对频率，偏差超过 3% 时退回定时器。仅在每游戏帧对应一次刷新时启用等待上一帧显示的保护，等待有上限。移植时必须测试 60、90、120 Hz、切出和最小化，不能把 90 Hz 直接当作游戏频率。
- **延后采样**　[虫姬二的输入实现](https://github.com/cerroverb/futari-linux/blob/main/app/src/native/futari_native_frame.cpp)依据近期帧耗时推算余量，默认再留 3 ms，最多延后 12 ms。这是动态上限。G2 的[配置定义](https://github.com/cerroverb/espgaluda2-recomp/blob/main/src/renut_engine/espgaluda2_renut_glue.cpp)和[项目说明](https://github.com/cerroverb/espgaluda2-recomp)需单独看，不能直接套用虫姬二的参数。延后采样主要面向输入延迟，不能计入已证实的节电收益。
- **交换后等待**　G2 外部 Xenos 路径可等待本次提交的 GPU fence。EVAC 的 [G2 帧延迟实现](../games/espgaluda2/latency/host.cpp)已有提交后等待虚拟消隐的路径。两种等待依据不同。测试时记录采样、Swap、GPU 完成和呈现四个时点，避免叠加两次等待。

## 实验分支与基线

本分支已同步主线 74a733b，GPU 空闲等待、虚拟消隐定时器和 RenderDoc 修正均已在主线。实验版仍使用 Xenos。Renut 原生渲染和基于实际刷新相位重排游戏时钟均未移植。

- [GPU 工作线程](../third_party/rexglue/include/rex/graphics/command_wait.h)在基线中已经默认使用事件阻塞。本分支在 Linux 上改用非警报式等待，避免为检查 APC 每毫秒唤醒。命令、回调和退出均会触发唤醒。它减少空闲消耗，无法省掉执行 PM4 的开销。
- [虚拟消隐定时器](../third_party/rexglue/src/graphics/graphics_system.cpp)在 Linux 上默认按剩余时间休眠，醒后重新检查游戏时钟。[RenderDoc](../third_party/rexglue/src/ui/renderdoc_api.cpp)只连接已经加载的模块。这些需要重建游戏运行库才会生效。
- [SDL 窗口初始化](../third_party/rexglue/src/ui/windowed_app_context_sdl.cpp)默认仍选 X11。Wayland 实验由 SDL 提供显示连接和窗口表面，使用物理像素建立 Vulkan 交换链。SDL 无法连接 Wayland 时尝试 X11。窗口建立后如驱动没有 Wayland Vulkan 支持，请取消此开关重启。

## 独立试验

每次只改变一个环境变量，在启动器所在目录执行。不开启下面的选项时，仍包含上述 GPU 等待、时钟和动态库修正。比较修正前的行为需保留原 v0.11.3 做基线。实验包和正式版分目录运行，复制自己的数据，保留独立存档。测试期间关闭社区上传。

```sh
"./EVAC PC LABEL" --game espgaluda2
EVAC_WAYLAND=1 "./EVAC PC LABEL" --game espgaluda2
EVAC_VBLANK_ABSOLUTE=1 "./EVAC PC LABEL" --game espgaluda2
EVAC_PRESENT_WAIT=1 "./EVAC PC LABEL" --game espgaluda2
EVAC_LATE_INPUT=1 "./EVAC PC LABEL" --game futari
```

| 开关 | 作用和限制 | 日志 |
| --- | --- | --- |
| `EVAC_WAYLAND` | 尝试 Wayland。已显式设置的 SDL 视频驱动可能优先。 | `SDL video driver` |
| `EVAC_VBLANK_ABSOLUTE` | 使用单调时钟的绝对截止时间。信号中断后继续等待原截止时间，醒来后仍校验游戏时钟。仅在精确定时开启时生效，调用失败后恢复相对休眠。 | `EVAC_VBLANK_ABSOLUTE active` |
| `EVAC_PRESENT_WAIT` | 提交下一帧前，使用零超时查询上一个成功提交的游戏画面。每 300 次查询统计仍未显示的数量，驱动报错后停用至交换链重建。需要 present_id 和 present_wait 扩展，Reflex 或 AMD Anti-Lag 接管时跳过。 | `EVAC_PRESENT_WAIT active`、`pending` |
| `EVAC_LATE_INPUT` | 只估算延后采样的风险，保持原有读键时机。仅限虫姬二和使用原始 Frame Delay 2 的 G2。启用 Reflex 或 AMD Anti-Lag 时跳过。 | `EVAC_LATE_INPUT simulation` |

输入实验取最近 16 个连续帧从首次 1P 轮询到 Swap 返回的最大耗时，再预留 3 ms。每帧假设最多延后 2 ms，用下一次轮询前的 Swap 核对上一帧是否仍有余量。`candidates` 表示有余量的预测数，`misses` 表示按实际耗时推算会错过截止时间的次数，`unknown` 表示无法配对的次数。缺帧、无效截止时间和明显偏离 60 Hz 的采样间隔会重新开始统计。

Swap 返回不能代表画面已显示。零超时查询也无法提供精确显示时刻。上述诊断不改变虚拟刷新率，不会主动延后输入或等待画面显示。正式验证需在支持扩展的真机上分别测量按键到读键、提交、显示的时间，并覆盖 60、90、120 Hz 和切出恢复。

### 无游戏数据的窗口探测

安装 SDL3、Vulkan、X11-XCB 和 XCB 的开发文件，或通过 `CMAKE_PREFIX_PATH` 指向已安装 SDL3 的 SDK。窗口探测会短暂显示一个纯色窗口，需要图形桌面。仅有 X11 的环境可跳过第一条运行命令。

```sh
cmake -S . -B .local/wsi -DBUILD_TESTING=ON -DCAVE_BUILD_LAUNCHER=OFF -DEVAC_WSI_PROBE=ON
cmake --build .local/wsi --target evac_wsi_probe evac_late_sample
.local/wsi/evac_wsi_probe wayland
.local/wsi/evac_wsi_probe x11
WAYLAND_DISPLAY=unavailable-evac-socket .local/wsi/evac_wsi_probe wayland,x11
```

`present_wait=unsupported` 表示只验证到普通呈现路径。软件渲染器无法代表实际硬件的功耗。

### 采集 CPU 和功耗

在游戏进入预定场景后，从另一个终端对**游戏进程**运行 [采样脚本](../tools/latency/linux_sample.py)。将 1234 换成游戏 PID，虫姬二改用 16 秒。脚本仅读取本机数据，不注入输入。

```sh
python3 tools/latency/linux_sample.py 1234 --seconds 50 > g2-run1.json
```

CPU 百分比按一个逻辑核心为 100% 计算。每个线程的上下文切换次数是辅助数据，不能当作唤醒次数。电池读数来自系统 power_supply，每秒约一次，单位为瓦。充电、无电池或缺少读数时输出 null。短测可能受电池传感器更新周期影响，需交错重复。

## 验证顺序

1. 以 [Linux 测试说明](LINUX.md#xbox-360-power-regression-checks) 的条件重测 v0.11.3 和开发版。两套版本都选 EVAC。先分进程记录启动器与游戏 CPU，再记录 GPU Commands、GPU VSync 线程的 CPU 和唤醒次数。保留原路线短测，再做长时间稳态测试，报告每轮原始值。
2. 同一台机器、同一窗口后端、同一份 G2 外部构建，分别传入 `--espgaluda2_renderer=xenos` 和 `--espgaluda2_renderer=renut`。核对日志里的实际渲染器和帧率。这个差值包含两个后端各自的调度开销，不能全算成 PM4 成本。
3. 固定 Renut，按[上游选项](https://github.com/cerroverb/espgaluda2-recomp/blob/main/docs/settings.md)单独切换 `futari_vblank_display_sync`，记录帧间隔 P95/P99、重复帧与掉帧。再固定渲染器和时钟，单独比较原生 Wayland 与 XWayland。
4. 如果差距主要来自渲染器，先为 G2 做可切回 Xenos 的原型。验收要覆盖半透明弹幕、绝死界消弹、背景、旋转、暂停、原作处理落、音画同步、录像复现和异常退出。验证期间不提交成绩，不替换默认后端。

WSL 通过时钟计算和动态库加载测试只能证明对应逻辑正常。整机功耗、实际输入延迟和画面一致性仍需要目标硬件验证。
