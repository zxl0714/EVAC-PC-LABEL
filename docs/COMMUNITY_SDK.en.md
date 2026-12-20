# EVAC Community SDK v1

[简体中文](COMMUNITY_SDK.md) · [Register your project](PROVIDERS.en.md) · [Game-specific fields and eligibility](COMMUNITY_INTEGRATION.md)

Use the SDK to read leaderboards, submit eligible scores and transfer replays. Your game supplies the score, rules, recording and playback implementation. The SDK does not read player saves. Registering a new game in the launcher does not provision a server endpoint.

## Build

For C++20, add the directory with `add_subdirectory(path/to/common/community/sdk evac-sdk)` and link `evac::community`. Windows uses WinHTTP, BCrypt and Crypt32. Linux requires libcurl and GLib development files. Keep the replay encoding sources and the bundled JSON headers or install nlohmann_json. To build the shared library from the checkout or extracted SDK, run

```sh
cmake -S common/community/sdk -B build -DEVAC_COMMUNITY_SHARED=ON
cmake --build build --config Release
```

## Read a board

Set `"community":true` on your native provider. The launcher passes `EVAC_COMMUNITY_V1` to the child process. The UTF-8 JSON includes `enabled`, `game` (title ID), and, when enabled, `endpoint` and `nickname`. Respect the player's choice. Treat missing configuration as offline. Run these blocking calls on a worker thread. Catch `std::exception` at the call site so a failed request does not interrupt gameplay.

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

## C ABI

Include [evac.h](../common/community/sdk/evac.h) and call `evac_community_v1`. Set both endpoint and game to NULL for launcher preferences, or supply both explicitly. Copy the response bytes in the callback before returning. The callback runs on the calling thread. A nonzero status carries a diagnostic string. Successful responses are UTF-8 JSON except for replay downloads.

| Operation | JSON input | Result |
| --- | --- | --- |
| settings | NULL | Launcher context |
| boards | NULL | Board list |
| leaderboard | `{"board":100,"rules":"standard","start":1,"count":20}` | A page of scores |
| download | Complete leaderboard row | Verified replay bytes |
| score | Eligible score with the game's required fields | Score receipt |
| upload | Replay metadata plus original bytes through the replay and size arguments | Upload receipt |

Save the original submission identifier and receipt for retries. Only share recordings with player consent. Check PS4 upload eligibility and use the format for the exact game and version. See the [protocol tables](COMMUNITY_INTEGRATION.md) before sending data. Use a local test endpoint for synthetic scores.

## Registering a game without rebuilding the SDK

Built-in defaults live in common/community/sdk/profiles.json. Set protocol, leaderboard and replayFormat in the [manifest](PROVIDERS.en.md). Client::FromLauncher reads the protocol, game ID and replay format from EVAC_COMMUNITY_V1. Built-in protocols cannot be overridden.

Standalone C++ clients can use `evac::Client api(endpoint, "demo", "native-v1", "demo-replay-v1");`. When supplying explicit endpoint and game arguments to the C ABI, include `"_evac":{"protocol":"native-v1","replayFormat":"demo-replay-v1"}` in each request object. The SDK strips this field before sending. Supported and ReplayFormat query built-in defaults only.

native-v1 uses view, rows and data. ps4-v1 uses board, entries and binary downloads. xstorage-v1 uses view, rows and payload with score ID validation. New leaderboard IDs require server provisioning.

## Managed saves and direct replay playback

Merge these fields into a native registration. Enable only the capabilities your game implements. Each is optional.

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

Set the save directory before opening player files. Call PlayRequested once when the game can enter a replay. The game methods below are supplied by your engine. When linking the source target use `#include "client.h"`.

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

SaveRoot returns an absolute UTF-8 path or an empty string. Keep the original save location on an empty result. Obtain consent before migrating old saves. The C function `evac_save_root_v1(format, NULL, 0)` returns the buffer size including the terminator. Call again with that buffer.

For C use `evac_play_replay_v1(game, format, callback, context)`. Pass the leaderboard ID as game. The callback receives context, bytes and length on the calling thread. Return 1 only when accepted. Copy bytes before returning for asynchronous use. Both APIs return 0 for normal startup, 1 for acceptance and −1 for an invalid or rejected request. The SDK checks game, format, size and SHA-256. Validate the internal data, version and rules before playing. Do not overwrite player saves or submit replay scores.

The launcher passes a per-process request in EVAC_COMMUNITY_V1 and waits up to 60 seconds for acceptance. This does not verify full playback synchronization. Local playback and saves work offline. Use the updated binary with the matching headers.
