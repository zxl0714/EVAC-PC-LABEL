# Retired build scripts

These files preserve the former Windows build entry points. The current commands are in [the development guide](../../FOR_AGENT.md#准备环境).

| Former entry | Current entry from the repository root |
| --- | --- |
| Prepare-Tools.ps1 | `cmake -P cmake/Bootstrap.cmake` |
| Build.ps1 | `cmake --build --preset windows` |
| Generate.ps1 | Build `generate-<game>` for an Xbox 360 title |
| Build-Sdk.ps1 and Build-Ps4.ps1 | Build the `rexglue` or `ps4` target |
| Build-Ps2.ps1 and the four PS2 title scripts | Build `ps2-tools`, `ps2-checks`, `ps2`, or the title ID |
| Build-Ps2Gs.ps1 | Build `ps2-gs` |
| Test.ps1 | `ctest --preset windows` |
| Release.ps1 and Release-Source.ps1 | Build `package-public` or `package-source` |

For Vulkan presentation measurements, build the `vulkan-present-bench` target. Keep scripts for a single source import, private capture or migration acceptance run under the Git-ignored `.local/one-off/<topic>/`.
