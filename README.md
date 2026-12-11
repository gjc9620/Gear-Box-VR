# Gear Box VR

Gear Box VR is an unofficial OpenXR mod for the native Direct3D 12 ports in **COGBox 0.6.9**. It adds stereoscopic rendering and head tracking to the campaigns of Gears of War 2, Gears of War 3, and Gears of War: Judgment. Both eyes render the same game frame. Use a regular gamepad or keyboard and mouse for movement and aiming. VR motion controllers are unsupported. [简体中文安装说明](#简体中文)

**[Download the v0.6.0 player ZIP](https://github.com/gjc9620/Gear-Box-VR/releases/download/v0.6.0/CogBoxVR-0.6.0-Gears2-Gears3-Judgment-COGBox-0.6.9.zip)** · [All releases and checksums](https://github.com/gjc9620/Gear-Box-VR/releases)

### Latest source update

All three supported games gain a **PLAY VR** button in the library. The upgrade adds a shared 3% thumbstick dead zone when no value is set and turns off the roadie-run camera shake. The updated renderer brings the campaign HUD closer to the centre, projects gameplay subtitles at a consistent stereo depth, and adds **L3 + R3** and **Q + E** as recenter shortcuts alongside **F8**. In Gears 3, shadows and sun shafts use the current eye's view so they stay closer to the scene as you turn your head. The v0.6.0 player ZIP uses the `.cmd` shortcuts. Apply the source upgrade to an existing v0.6.0 VR profile to use these newer changes. [Build and upgrade instructions](launcher/README.md)

| Xbox 360 game | Required title update | VR shortcut |
| --- | --- | --- |
| Gears of War 2 | TU6 (Gears 2) | `Gears 2 VR.cmd` |
| Gears of War 3 | TU6 (Gears 3) | `Gears 3 VR.cmd` |
| Gears of War: Judgment | TU4 | `Judgment VR.cmd` |

### What about Gears of War 1?

I focused Gear Box VR on the later games because Talemann has already made a VR mod for the first game's PC remaster, **Gears of War: Reloaded** (Steam). For the download and installation instructions, visit [Talemann's official mod page](https://talemann-vr.com/GearsOfWar/).

### Install and play

You need Windows x64, a Direct3D 12-capable GPU, a PC VR headset with an active OpenXR runtime, and your own copy of each game and its matching title update. On a fresh Windows installation, install the [Microsoft Visual C++ v14 x64 Redistributable](https://aka.ms/vc14/vc_redist.x64.exe).

1. Extract `COGBox-0.6.9.7z` into a writable folder such as `C:\Games\COGBox-0.6.9`. [Official COGBox 0.6.9 release](https://github.com/Shagg88/COGBox/releases/tag/0.6.9)
2. Open `CogBox.exe` and add your Xbox 360 disc image, Games on Demand copy, or extracted game folder. Add that game's title update through the launcher as well. Gears 2 uses the US disc as the reference edition. Repeat for any other titles you want, then close COGBox.
3. Connect your headset and activate its OpenXR runtime in the headset software. On a multi-GPU PC, use the same GPU for COGBox and the runtime.
4. Extract the entire player ZIP into a separate folder. Run `Install.cmd` and select the official `CogBox.exe`. You can also drag `CogBox.exe` or its folder onto `Install.cmd`. The installer checks the exact COGBox build and installs the titles with matching data and updates.
5. Open the new `CogBox-VR-0.6.9` folder next to the original COGBox folder. Run its `CogBox.exe` once to complete the welcome prompts and let any requested shader preparation finish. Use the VR shortcut in the table to play. Face forward and press **F8** to recenter.

The VR profile reads the game and update data from their original locations and keeps its own saves, settings, and logs. The first install copies existing saves, and reinstalling into the same profile keeps its progress. For desktop play, open the original `CogBox.exe`.

If VR runs slowly, lower `RenderScale` to `0.75` or `0.5` in the VR folder's `CogBoxVR.ini`, then restart the game. That file also controls the HUD size and the distance to menus and cinematics. If the installer rejects a title, check that the original launcher recognizes its update and that you selected the official 0.6.9 installation. Only one game is required.

With the launcher upgrade installed, edit `StickDeadZonePercent` under `[VR]` in the same file. Use an integer from `0` to `50`, where `0` removes the dead zone. Restart the game after saving.

[Full player guide](docs/PLAYER-GUIDE.txt) · [Test results and known limitations](docs/TEST-RESULTS.txt) · [Source and build instructions](source/README.md)

COGBox is a separate project by Shagg88 and contributors. This repository distributes the VR mod, its installer, and the source packages. Obtain COGBox, Xbox 360 game files, and title updates separately. Third-party notices are included in the release archives and [source tree](source/third_party).

## 简体中文

Gear Box VR 是适用于 **COGBox 0.6.9** 的非官方 OpenXR 模组，为《战争机器 2》《战争机器 3》和《战争机器：审判》的战役增加双眼立体画面和头部追踪。左右眼渲染同一个游戏帧。移动和瞄准使用普通手柄或键鼠，暂不支持 VR 体感控制器。请准备 64 位 Windows、支持 Direct3D 12 的显卡，以及已启用 OpenXR 的 PC VR 头显。新装系统还需安装 [微软 Visual C++ v14 x64 运行库](https://aka.ms/vc14/vc_redist.x64.exe)。

### 最新源码更新

三作的封面页都新增了「**VR玩**」按钮。升级后默认使用 **3% 摇杆死区**，并关闭奔跑时的镜头晃动。新版渲染器把战斗 HUD 移近视野中央，修正可操作时对白字幕的双眼汇聚，并增加 **L3＋R3**、**Q＋E** 两种回中快捷键，也可以继续按 **F8**。三代的阴影和阳光光柱会按每只眼的视角计算，减轻转头时相对于场景的滑动。下面的 v0.6.0 下载包通过 `.cmd` 启动。想用新功能，可以在现有 VR 目录上安装源码构建的升级。[编译和升级说明](launcher/README.md#中文)

### 为什么没有做初代？

我把 Gear Box VR 的开发重心放在后续几作，因为 Talemann 已经为初代的 PC 重制版 **《战争机器：重装上阵》**（Gears of War: Reloaded，Steam 版）做了 VR 模组。想用 VR 玩初代，可以到 [Talemann 的模组官网](https://talemann-vr.com/GearsOfWar/) 查看下载和安装说明。

### 安装与启动

1. 把 `COGBox-0.6.9.7z` 解压到有写入权限的目录，例如 `C:\Games\COGBox-0.6.9`。[COGBox 0.6.9 官方发布页](https://github.com/Shagg88/COGBox/releases/tag/0.6.9)
2. 打开 `CogBox.exe`，导入自己拥有的 Xbox 360 游戏镜像、Games on Demand 版或已解包的游戏目录，再导入对应的标题更新。二代和三代各需本作的 **TU6**，《审判》需要 **TU4**。可以只装一作。二代以美版光盘为参考。导入后关闭 COGBox。
3. 连接头显，在头显软件里启用 OpenXR 运行时。多显卡电脑请让头显运行时和 COGBox 使用同一块显卡。
4. 完整解压 [v0.6.0 玩家安装包](https://github.com/gjc9620/Gear-Box-VR/releases/download/v0.6.0/CogBoxVR-0.6.0-Gears2-Gears3-Judgment-COGBox-0.6.9.zip) 到另一个目录。双击 `Install.cmd`，选择官方安装目录里的 `CogBox.exe`。也可以把 `CogBox.exe` 或它所在的目录拖到 `Install.cmd` 上。安装器会检查版本以及已导入的游戏和标题更新。
5. 打开原 COGBox 目录旁生成的 `CogBox-VR-0.6.9`。首次使用先运行里面的 `CogBox.exe`，完成欢迎界面及提示的着色器准备。再双击 `Gears 2 VR.cmd`、`Gears 3 VR.cmd` 或 `Judgment VR.cmd` 启动对应游戏。面向正前方，按 **F8** 重置视角。

VR 配置沿用原目录中的游戏和更新数据，并独立保存存档、设置和日志。首次安装会复制现有存档，重装同一个 VR 配置会保留其中的进度。玩普通屏幕版时，打开原目录的 `CogBox.exe`。

如果运行较慢，可把 VR 目录中 `CogBoxVR.ini` 的 `RenderScale` 降到 `0.75` 或 `0.5` 后重启游戏。同一个文件也可以调 HUD 大小和虚拟菜单距离。如果安装器提示找不到游戏或版本不匹配，先确认原版启动器已识别该作的标题更新，再确认选的是官方 0.6.9。

启动器升级后，可在同一文件的 `[VR]` 下调整 `StickDeadZonePercent`。两个摇杆共用这个值，范围为 `0` 到 `50` 的整数，`0` 表示无死区。保存后重启游戏。

[完整中英玩家指南](docs/PLAYER-GUIDE.txt) · [实测记录和已知限制](docs/TEST-RESULTS.txt) · [历史版本和校验值](https://github.com/gjc9620/Gear-Box-VR/releases)
