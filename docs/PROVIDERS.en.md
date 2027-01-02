# External projects

[简体中文](PROVIDERS.md) · [Community SDK](COMMUNITY_SDK.en.md) · [HTTP protocol](COMMUNITY_INTEGRATION.md)

## Install and switch

Open **Details** on a game card. The coloured badges indicate supported systems. Select a compatible build after installing it. The launcher remembers your choice for desktop, Big Picture and command-line launches. Supply your own game data. Only install projects you trust. Executables run with your account's permissions.

The [bundled catalogue](../launcher/providers.json) includes three arcade projects, eandis SaiDaiOuJou and the Linux builds of Futari and ESPGaluda II by cerroverb. The launcher backs up supported default save folders. Back up custom paths separately. Futari normally uses `~/.local/share/futari` and ESPGaluda II uses `user_data` beside the executable. See [display options and experimental save sharing](SETTINGS.en.md#external-projects).

## Test a registration

Create `user-data/providers.json` in UTF-8. Replace the example project and filenames with real ones.

```json
{
  "format": 1,
  "editions": [
    {"id":"demo-arcade","title":"demo","name":"Demo Arcade","platform":"arcade","marker":"demo.zip"}
  ],
  "providers": [
    {
      "id":"example.demo","title":"demo","edition":"demo-arcade","adapter":"native",
      "repository":"example/demo","directory":"demo",
      "builds":{"windows-x64":"demo.exe","linux-x64":"demo"},
      "data":"roms"
    }
  ]
}
```

Place the binary at `external/demo/demo.exe` on Windows or `external/demo/demo` on Linux. Place the data at `external/demo/roms/demo.zip`. Restart and launch the new card or use `--game demo-arcade`. Check launcher logs on Windows or stderr on Linux if the card is missing.

| Change | Registration |
| --- | --- |
| New game | Add a title, an edition and a provider. Optional edition field `cover` names a PNG or JPEG in `user-data/covers/` up to 4096 × 4096. |
| Same game, different platform or data | Keep the title and create a separate edition with a unique ID and marker. An existing built-in title can supply its cover. |
| Another implementation for an existing edition | Add a unique provider and directory. For built-in Futari, ESPGaluda II or Guwange use the original game ID for both title and edition. SaiDaiOuJou retains its dedicated eandis adapter. |
| Another CPU target | Add its binary to the same provider's builds. Supported keys are `windows-x64`, `linux-x64` and `linux-arm64`. |

Native providers use their own controls and saves. The default data layout is adjacent to the program. Use `"dataMode":"game_data_root"` only if the program accepts `--game_data_root`. To receive the player's community preferences, opt in with `"community":true` and implement the SDK or HTTP protocol. Registration does not create a new server leaderboard. A program must implement its own compatible replay playback.

## Publish without a launcher release

Test locally, then submit the same format as an addition to [registry/providers.json](../registry/providers.json). Remove the local test entry before testing the merged catalogue. Do not duplicate bundled IDs or directories. For one-click installation publish a numbered GitHub release with one matching archive per target, a SHA-256 digest and the declared executable. Use a win64 or win-amd64 ZIP for Windows and an architecture-specific tar.gz for Linux.

Catalogue-capable launchers read the upstream main branch. **Settings → Community → Refresh catalogue** refreshes the cache. Restart to load changes. Refreshing never installs or runs programs. Automatic checks use a six-hour cache and follow `[collection] check_for_updates`. Set `provider_catalogue` to your HTTPS JSON URL for a custom feed, or leave its value empty to disable it. Each manifest is limited to 256 KiB. Invalid updates leave the previous cache intact.

## System Tips and file compatibility

```json
{
  "format": 1,
  "editions": [{
    "id": "demo-arcade", "title": "demo", "name": "Demo",
    "platform": "arcade", "marker": "demo.zip",
    "tips": [{
      "edition": "Arcade", "mode": "Original",
      "text": {"en": "Scoring\nCollect stars.", "zh": "得分\n拾取星星。", "ja": "得点\n星を集めます。"}
    }]
  }],
  "providers": [{
    "id": "author.demo", "title": "demo", "edition": "demo-arcade",
    "repository": "example/demo", "directory": "demo", "adapter": "native", "data": "roms",
    "builds": {"windows-x64": "demo.exe", "linux-x64": "demo"},
    "saveFormat": "demo-save-v1", "replayFormat": "demo-replay-v1",
    "community": true, "leaderboard": "demo", "protocol": "native-v1"
  }]
}
```

New editions can include up to 64 plain-text tips. Use a unique edition and optional mode pair. A single mode hides the second tab bar. English is required and serves as fallback for missing or empty Chinese and Japanese translations. Keep the whole catalogue within 256 KiB. Cite sources and distinguish releases.

Use saveFormat and replayFormat as independent compatibility identifiers. Change them when binary compatibility breaks. Missing means unknown. Hover the project link to inspect them. These labels never authorize automatic save merging or replay conversion. Use distinct leaderboard IDs for incompatible games. The default ID is title. For offline games omit community, leaderboard and protocol.

## Updating existing registrations

Edit an existing online provider in place. To update a compiled entry use the separate `bundled` array, with one patch per original ID. For example, `{"id":"cerroverb.futari","builds":{"linux-x64":"futari"}}`. Builds merge by platform. A repository can be renamed within its original owner. Directory, adapter, title, edition and save filenames are fixed. Native adapters also accept dataMode, community, protocol, leaderboard, saveFormat, replayFormat, managedSaves and playback. A changed binary name requires a matching release. Refresh and restart to apply. Invalid changes leave the last good cache intact.

## Managed saves and playback

After implementing the [SDK](COMMUNITY_SDK.en.md), opt in with `"managedSaves":true` and a saveFormat. Each provider gets `user-data/provider-saves/<title>/<saveFormat>/<provider ID>/`. Settings → Backups can select another managed folder with the same title and format. The folder name is fixed, even if its owner selects a different folder. Back up first, as both games may write the same data. Switching back keeps previous saves intact without conversion. Reselect if the owner disappears or changes format.

Enable direct playback separately with `"playback":true`, community and replayFormat. A format mismatch hides the play action.
