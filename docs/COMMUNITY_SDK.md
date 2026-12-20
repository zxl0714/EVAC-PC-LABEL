# EVAC Community SDK v1

[English](COMMUNITY_SDK.en.md) · [HTTP 协议与九款游戏的字段表](COMMUNITY_INTEGRATION.md) · [注册清单](PROVIDERS.md) · [C 接口](../common/community/sdk/evac.h) · [C++ 接口](../common/community/sdk/client.h)

SDK 支持 Windows x64 和 Linux。它提供榜单查询、成绩提交、Replay 上传与下载。游戏负责从自身引擎取得有效成绩、判定上榜资格、生成原始录像和播放兼容的录像。SDK 不会扫描存档或自动上报记录。

## 构建

在仓库根目录执行以下命令。需要 CMake 3.22 以上和 C++20。Windows 使用系统 WinHTTP、BCrypt 和 Crypt32。Linux 需要 libcurl 和 GLib 开发包。

```sh
git submodule update --init -- third_party/rexglue/thirdparty/inja
cmake -S common/community/sdk -B out/sdk -DEVAC_COMMUNITY_SHARED=ON
cmake --build out/sdk --config Release
cmake --install out/sdk --config Release --prefix out/sdk-dist
```

动态库推荐使用 `evac.h`。C++ 工程可以直接 `add_subdirectory(path/to/common/community/sdk evac-sdk)` 并链接 `evac::community`。默认构建静态库，自动使用仓库内的 JSON 头文件，缺少时查找 nlohmann_json。单独复制源码时请同时保留 `common/community/replay_encoding.{cpp,h}` 和相关授权。

## 从启动器获得玩家设置

在 native 项目条目里写入 `"community": true`。启动器通过子进程环境变量 `EVAC_COMMUNITY_V1` 传入 JSON，字段为 `enabled`、`game`（榜单 ID，默认使用作品 title）、`endpoint`、`nickname`。关闭联网时省略地址和昵称。单独启动时默认关闭，项目可提供自己的用户设置。只有使用相同规则和录像格式的版本才能共用游戏 ID。新增服务端游戏仍需部署对应协议和榜单。

以下代码在工作线程执行，调用方捕获 `std::exception` 并在网络失败时保留离线游玩功能。

```cpp
#include <client.h>
void read_board() {
    auto settings = evac::Client::LauncherSettings();
    if (!settings.value("enabled", false)) return;
    auto api = evac::Client::FromLauncher();
    auto boards = api.Boards();
    if (boards.empty()) return;
    auto board = boards.at(0);
    bool ps4 = board.contains("id");
    auto page = api.Leaderboard(board.at(ps4 ? "id" : "view").get<int>(),
                                board.value("rules", "standard"), 1, 20);
    for (auto& row : page.at(ps4 ? "entries" : "rows")) {
        if (row.contains("replay") && row["replay"].is_object()) {
            auto recording = api.DownloadReplay(row);
            break;
        }
        if (row.contains("replay_id") && row["replay_id"].is_string()) {
            auto recording = api.DownloadReplay(row);
            break;
        }
    }
}
```

## C ABI 和其他语言

`evac_community_v1` 是同步函数。传入 UTF-8 字符串和回调，成功时 status 为 0，失败时返回非零和诊断文本。按 size 复制数据，指针只在回调期间有效。endpoint 和 game 同时为 NULL 时读取启动器配置，也可显式传入 HTTPS API 根地址和游戏 ID。本地测试可使用带端口的 HTTP 回环地址。

| operation | json 参数 | 成功结果 |
|---|---|---|
| settings | NULL | 启动器设置 JSON |
| boards | NULL | 榜单数组，Xbox 使用 view，PS4 使用 id |
| leaderboard | `{"board":100,"rules":"standard","start":1,"count":20}` | 完整分页对象，两个平台均用 board 传榜号 |
| score | HTTP 文档对应游戏的成绩对象 | 成绩回执 |
| upload | 录像元数据，另用 replay 和 size 传原始字节 | 录像回执 |
| download | 榜单中的完整行 | 校验后的二进制录像 |

C++ 的 `SubmitScore` 和 `UploadReplay` 使用相同的 JSON 参数。请保存首次提交的 submission 或 submission_id 和完整回执，失败重试复用原 ID。上传前确认玩家同意分享。Xbox 需传 score_id、nickname 和 format，虫姬二另传 build、mode。PS4 先检查 upload_eligible，再传 entry_id、submission_id、nickname 和 format。SDK 添加对应的协议字段、SHA-256 和 Base64 数据。格式和游戏特定的 columns 见 [HTTP 文档](COMMUNITY_INTEGRATION.md)。

下载会验证行标识、格式、字节数和 SHA-256。虫姬二的本地槽位格式与网络格式使用不同的读取器。请勿直接把网络文件覆盖到玩家存档中。

## 不修改 SDK 注册新游戏

内置协议映射在 common/community/sdk/profiles.json。第三方在[注册清单](PROVIDERS.md)声明 protocol、leaderboard、replayFormat，启动器会把它们作为 protocol、game、replayFormat 传入 EVAC_COMMUNITY_V1。可选 saveFormat 也会随启用的社区上下文传入。内置游戏的协议不可被外部清单替换。

- native-v1 使用 view、rows、replay_id 和 data。
- ps4-v1 使用 board、entries、entry_id 和二进制下载。
- xstorage-v1 使用 view、rows、score_id 和 payload，下载时额外核对成绩 ID。

C++ 独立调用示例为 `evac::Client api(endpoint, "demo", "native-v1", "demo-replay-v1");`。由启动器启动时可直接调用 `Client::FromLauncher()`。C 接口显式传入 endpoint、game 时，给每次调用的 JSON 对象增加 `"_evac":{"protocol":"native-v1","replayFormat":"demo-replay-v1"}`。SDK 发送前移除这个字段。通过启动器配置调用时省略该字段。Supported 和 ReplayFormat 查询内置默认映射，第三方直接按声明构造客户端。

新榜单仍需[服务端开通](COMMUNITY_DEPLOY.zh-CN.md)。使用已有协议无需修改或重新发布 SDK。

## 托管存档与直接播放

在 native 项目的注册条目中合并以下字段。两项能力可独立启用。仅在游戏已实现相应接口后声明支持。

```json
{
  "community": true,
  "leaderboard": "demo",
  "protocol": "native-v1",
  "replayFormat": "demo-v1",
  "playback": true,
  "saveFormat": "demo-save-v1",
  "managedSaves": true
}
```

启动时先选定存档目录。游戏完成初始化、能直接进入录像时再调用一次播放接口。下例中的 game 方法由项目实现。源码方式链接时用 `#include "client.h"`。

```cpp
#include <evac/client.h>

auto folder = evac::Client::SaveRoot("demo-save-v1");
if (!folder.empty()) game.useSaveDirectory(folder);

int status = evac::Client::PlayRequested("demo", "demo-v1",
    [&](std::span<const uint8_t> bytes) {
        return game.validateAndStartReplay(bytes);
    });
if (status == 0) game.openTitleScreen();
if (status < 0) game.showReplayError();
```

- `SaveRoot` 返回 UTF-8 绝对路径。未配置或格式不匹配时返回空字符串，此时沿用游戏原有目录。不要把空路径作为当前目录写入。首次接入时如需迁移，请让玩家确认并保留原档。
- 播放接口第一项参数为 leaderboard，第二项为 replayFormat。0 表示普通启动，1 表示游戏已接收录像，−1 表示校验失败或游戏拒绝播放。SDK 在回调前检查文件大小、格式、游戏和 SHA-256。项目还应检查内部版本、规则和数据边界。回调运行在调用线程，异步播放须复制数据。请勿把回放数据写入玩家存档或再次提交成绩。
- C 动态库提供 `evac_save_root_v1(format, NULL, 0)` 查询包含结尾零的字节数，再传入缓冲区读取。调用 `evac_play_replay_v1(game, format, callback, context)` 时，回调接收 context、数据和长度，接受播放返回 1。请使用本次更新的库和头文件。
- 播放请求由启动器通过子进程的 EVAC_COMMUNITY_V1 传递，回执最多等待 60 秒。回执只确认接收，无法保证整局同步。关闭联网不影响已下载的本地录像和托管存档。
