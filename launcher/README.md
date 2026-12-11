# VR launcher upgrade for COGBox 0.6.9

The launcher adds **PLAY VR** alongside **Play** for installed VR ports of Gears of War 2 TU6, Gears of War 3 TU6 and Gears of War: Judgment TU4. The button and missing-file message follow the launcher language. The supplied languages are English, German, Spanish, French, Hungarian, Italian, Japanese, Korean, Polish, Brazilian Portuguese, Russian and Simplified Chinese. The v0.6.2 [player installation](../README.md#install-and-play) includes the launcher. Use the steps below to build or install it from source into the separate `CogBox-VR-0.6.9` profile.

## Build

Use Bash with an x86-64 MinGW toolchain on `PATH`, including `x86_64-w64-mingw32-g++`, `gcc` and `windres` with the same prefix. Set `SDL3_DIR` to the x86-64 MinGW development directory for SDL 3.4.20 and `FFMPEG_DIR` to a FFmpeg 9.0.2 development prefix containing `include/libavcodec` and `include/libavutil`. The upstream source includes `Gears2-Native/cogbox/tools/build_ffmpeg_xma.sh` for preparing the latter. [COGBox 0.6.9 upstream source on GitLab](https://gitlab.com/shagg88/cogbox/-/tree/0.6.9/Gears2-Native/cogbox)

From a directory with a copy of the Gear Box VR repository named `Gear-Box-VR`, run the following in Bash.

```bash
patch_path="$PWD/Gear-Box-VR/launcher/launcher-vr-play.patch"
git clone --branch 0.6.9 --depth 1 https://gitlab.com/shagg88/cogbox.git COGBox-0.6.9-src
cd COGBox-0.6.9-src
git -c core.whitespace=cr-at-eol apply --check --directory=Gears2-Native/cogbox "$patch_path"
git -c core.whitespace=cr-at-eol apply --directory=Gears2-Native/cogbox "$patch_path"
cd Gears2-Native/cogbox
SDL3_DIR=/path/to/sdl/x86_64-w64-mingw32 FFMPEG_DIR=/path/to/ffmpeg-9.0.2 bash build.sh
```

The output is `Gears2-Native/cogbox/build/CogBox.exe` relative to the COGBox source root. To also update the HUD, dialogue subtitles and recentering, [build the renderer](../source/README.md#build-and-verify) from this repository.

## Install

Close the launcher and running games. Open PowerShell in the **Gear-Box-VR** repository and substitute your paths. Include `-RendererDll` to copy the updated renderer to each installed VR port. Omit that parameter to update the launcher and input settings alone.

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\launcher\Install-Upgrade.ps1 `
  -ProfileRoot 'C:\Games\CogBox-VR-0.6.9' `
  -LauncherSourceRoot 'C:\Build\COGBox-0.6.9-src\Gears2-Native\cogbox' `
  -RendererDll '.\source\build\Release\CogBoxVR.dll'
```

The script adds `StickDeadZonePercent=3` to `[VR]` in `CogBoxVR.ini` when the setting is absent and keeps any existing value. It sets `Shake=2` (Off) in the three supported games' sections of `settings.ini`. Backups of the replaced files go into `_old-files` inside the VR profile. To restore the previous setup, copy the files from the backup to their original relative paths with the games and launcher closed.

## 中文

这个补丁给已安装 VR 模组的《战争机器 2》TU6、《战争机器 3》TU6 和《战争机器：审判》TU4 增加 **VR玩** 按钮。按钮和文件缺失提示随启动器语言切换，覆盖 COGBox 的 12 种界面语言。v0.6.2 玩家包已包含这个启动器。进入 VR 配置目录，打开 `CogBox.exe`，选中游戏封面，再点击原有「开始游戏」旁的「VR玩」。

先按上面的命令编译 COGBox 0.6.9 启动器。关闭对应的游戏和启动器后，在本仓库目录运行 PowerShell 命令，把两个示例目录替换成实际路径。可选的 `-RendererDll` 同时更新已安装游戏的 VR 渲染器。之前的文件会备份到 VR 目录下的 `_old-files`。

`CogBoxVR.ini` 的 `[VR]` 下用 `StickDeadZonePercent` 调节两个摇杆共用的径向死区，接受 `0` 到 `50` 的整数。新加入时为 `3`（3%），已有值会保留。想使用零死区可填 `0`，保存后重启游戏。升级会关闭三作的奔跑镜头晃动，可在各作的 COGBox 设置里重新开启。
