# Gear Box VR

Gear Box VR is an unofficial OpenXR mod for the **COGBox 0.6.9** native Direct3D 12 ports of Gears of War 2, Gears of War 3, and Gears of War: Judgment. It renders both eyes from the same game frame and tracks your head. Play with a regular gamepad or keyboard and mouse. VR motion controllers are unsupported. [简体中文安装说明](#简体中文)

**[Download both Windows packages from the Gear Box VR v0.6.2 release](https://github.com/gjc9620/Gear-Box-VR/releases/tag/v0.6.2)**

- **[Original COGBox 0.6.9](https://github.com/gjc9620/Gear-Box-VR/releases/download/v0.6.2/COGBox-0.6.9.7z)** is a byte-for-byte mirror of [Shagg88's GitLab archive](https://gitlab.com/api/v4/projects/88718102/packages/generic/cogbox/0.6.9/COGBox-0.6.9.7z).
- **[Gear Box VR v0.6.2 player ZIP](https://github.com/gjc9620/Gear-Box-VR/releases/download/v0.6.2/CogBoxVR-0.6.2-Gears2-Gears3-Judgment-COGBox-0.6.9.zip)** contains the modified launcher, renderer, and installer.

Keep both files for offline reinstallation. The installer verifies the original 0.6.9 files and runs locally. Keep 0.6.9 in its own folder if you use a newer COGBox version.

**Playing the first Gears of War in VR.** Our separate **GearsVR** mod supports the Steam version of the PC remaster, **Gears of War: Reloaded**. Play with a standard gamepad or keyboard and mouse. The current release has no 6DoF motion-controller aiming or physical reloading. [Download GearsVR](https://github.com/gjc9620/gears-vr/releases/latest)

## What you need

- 64-bit Windows 10 or 11, an AVX2-capable CPU, a Direct3D 12 GPU with Shader Model 6.5 or later, and a PC VR headset with an active OpenXR runtime. If needed, install the [Microsoft Visual C++ v14 x64 Redistributable](https://aka.ms/vc14/vc_redist.x64.exe).
- Your own Xbox 360 copy of at least one game. Use a US retail disc image (`.iso`), a Games on Demand copy from your console, or a full extracted game folder with `default.xex` at its root. Keep the rest of the files from the same copy.
- The corresponding title update for your game edition and media. The TU number is specific to each game. Title updates and game files are supplied separately.

| Xbox 360 game | Base game reference | Required update | Title ID | Folder in COGBox |
| --- | --- | --- | --- | --- |
| Gears of War 2 | US disc, `0.0.0.5` | TU6, `0.0.6.5` | `4D53082D` | `Gears2` |
| Gears of War 3 | `0.0.0.11` | TU6, `0.0.6.11` | `4D5308AB` | `Gears3` |
| Gears of War: Judgment | `0.0.0.9` | TU4, `0.0.4.9` | `4D530A26` | `Judgment` |

The listed builds follow the [upstream 0.6.9 compatibility notes](https://gitlab.com/shagg88/cogbox/-/blob/0.6.9/README.md). A title update copied from your Xbox 360 can be found under `Content\0000000000000000\<Title ID>\000B0000\`. Import the update file itself into COGBox.

## Install and play

1. Download and fully extract **COGBox-0.6.9.7z** to a writable folder such as `C:\Games\COGBox-0.6.9`. Keep its original directory structure. The archive's SHA-256 is `406969262eb8dab3f341ae889074fc549a577b638244c79440fc26f5162f3a89`.
2. Open `C:\Games\COGBox-0.6.9\CogBox.exe`. Drag your owned disc image, Games on Demand file, or full extracted game folder onto the main window. The file and folder pickers also work. Import the matching TU file **separately**. The title's cover should offer **Play** after the launcher successfully recognises both. If drag and drop fails, run the launcher as your regular Windows user.
3. **Where the game files go.** COGBox puts an image it unpacks under the base install's title folder, for example `C:\Games\COGBox-0.6.9\Gears3\game\extracted\default.xex`. It extracts title updates under that game's `game\update\` folder, which contains `default.xexp`. If your game is already extracted, leave the full folder wherever you store your games and register it through the base launcher. Keep registered directories in place after installing VR. You don't need to copy game files into the VR ZIP or the new VR profile. Allow roughly 8–16 GB per game if COGBox needs to unpack a disc image.
4. Close the base launcher and any games. Extract the **Gear Box VR v0.6.2** player ZIP into a separate folder, such as `C:\Games\GearBoxVR-Installer`. Run `Install.cmd` and select the **base** `C:\Games\COGBox-0.6.9\CogBox.exe`. You can drag that executable or its containing folder onto `Install.cmd`. The installer creates `C:\Games\CogBox-VR-0.6.9` next to the base folder by default. It installs VR for the supported games you registered with matching updates.
5. Connect the headset and activate its OpenXR runtime. On a multi-GPU PC, use the same GPU for COGBox and OpenXR. Open `CogBox-VR-0.6.9\CogBox.exe`, choose a supported cover and select **PLAY VR** beside **Play**. The new button follows the interface language. `Gears 2 VR.cmd`, `Gears 3 VR.cmd` and `Judgment VR.cmd` are also available. Face forward and press **F8**, **L3 + R3**, or **Q + E** to recenter.

To update an existing VR profile, close the launchers and games, then run the new installer against the same base 0.6.9 `CogBox.exe`. For a custom VR location, use `-Destination` as described in the [player guide](docs/PLAYER-GUIDE.txt). Reinstallation keeps your saves. Open the base COGBox launcher for regular desktop play.

If VR runs slowly, set `RenderScale` to `0.75` or `0.5` under `[VR]` in the VR profile's `CogBoxVR.ini` and restart the game. You can also adjust HUD size and viewing distance in that file. `StickDeadZonePercent` is shared by both sticks. It defaults to 3% and takes a whole number from `0` to `50`.

v0.6.2 includes the multilingual VR launch button, the Gears 3 shadow and sunlight fixes, the Gears 3 tactical marker and Hammerburst sight adjustments, and the HUD, reticle and perfect-reload improvements. See the [test results and known limitations](docs/TEST-RESULTS.txt). For the first game's PC remaster, see [Talemann's separate VR mod for Gears of War: Reloaded](https://talemann-vr.com/GearsOfWar/).

[Player guide](docs/PLAYER-GUIDE.txt) · [Renderer build instructions](source/README.md) · [Launcher build instructions](launcher/README.md) · [Releases and checksums](https://github.com/gjc9620/Gear-Box-VR/releases)

COGBox is a separate project by Shagg88 and contributors. The original archive keeps its bundled licences and notices. The release page also lists source materials and checksums. Supply your own game and matching title update.

## 简体中文

Gear Box VR 是适用于 **COGBox 0.6.9** 的非官方 PC VR 模组，支持《战争机器 2》《战争机器 3》和《战争机器：审判》的战役。左右眼各自渲染同一个游戏帧，并支持 OpenXR 头部追踪。移动和瞄准用普通手柄或键鼠，暂不支持 VR 体感控制器。

**[到 Gear Box VR v0.6.2 发布页下载两个 Windows 安装包](https://github.com/gjc9620/Gear-Box-VR/releases/tag/v0.6.2)**

- **[COGBox 0.6.9 原版](https://github.com/gjc9620/Gear-Box-VR/releases/download/v0.6.2/COGBox-0.6.9.7z)** 与 [Shagg88 在 GitLab 发布的 Windows 原包](https://gitlab.com/api/v4/projects/88718102/packages/generic/cogbox/0.6.9/COGBox-0.6.9.7z)逐字节相同。
- **[Gear Box VR v0.6.2 玩家包](https://github.com/gjc9620/Gear-Box-VR/releases/download/v0.6.2/CogBoxVR-0.6.2-Gears2-Gears3-Judgment-COGBox-0.6.9.zip)** 包含改版启动器、VR 渲染器和安装器。

同时保存这两个文件，日后就能在本地重新安装启动器和 VR 模组。安装器会校验 0.6.9 的原版文件。电脑上已有更新版 COGBox 时，请给 0.6.9 单独留一个目录。

**想玩初代《战争机器》的 VR 版。** 我们的另一个模组 **GearsVR** 适用于 Steam 上的 PC 重制版 **《战争机器：重装上阵》**。游戏使用普通手柄或键鼠操作，当前版本不支持 6DoF 体感持枪、瞄准或装填。[下载 GearsVR](https://github.com/gjc9620/gears-vr/releases/latest)

### 需要准备什么

- 64 位 Windows 10 或 11，支持 AVX2 的处理器，支持 Direct3D 12 和 Shader Model 6.5 的显卡，以及已启用 OpenXR 的 PC VR 头显。按需安装[微软 Visual C++ v14 x64 运行库](https://aka.ms/vc14/vc_redist.x64.exe)。
- 自己拥有的 Xbox 360 版游戏。可用美版光盘的 `.iso` 镜像、从自己的 Xbox 360 复制出的 Games on Demand 数字版，或已经解包的完整游戏目录。解包目录根部要有 `default.xex`，也要保留同一份游戏的其他文件。
- 与游戏版本匹配的标题更新。只装一作就可以玩。玩家包不包含游戏、标题更新或 DLC。

| 游戏 | 游戏本体参考版本 | 必需的标题更新 | Xbox 360 游戏 ID | COGBox 中的目录 |
| --- | --- | --- | --- | --- |
| 战争机器 2 | 美版光盘 `0.0.0.5` | 二代 **TU6**，`0.0.6.5` | `4D53082D` | `Gears2` |
| 战争机器 3 | `0.0.0.11` | 三代 **TU6**，`0.0.6.11` | `4D5308AB` | `Gears3` |
| 战争机器：审判 | `0.0.0.9` | **TU4**，`0.0.4.9` | `4D530A26` | `Judgment` |

以上版本来自[上游 0.6.9 兼容说明](https://gitlab.com/shagg88/cogbox/-/blob/0.6.9/README.md)。从自己的 Xbox 360 复制标题更新时，主机上的常见路径是 `Content\0000000000000000\<游戏 ID>\000B0000\`。将对应的更新文件本身导入 COGBox。

### 从零安装和游戏文件放置

1. 将 **COGBox-0.6.9.7z** 完整解压到可写目录，例如 `C:\Games\COGBox-0.6.9`，保留压缩包里的目录结构。原版 Windows 压缩包的 SHA-256 为 `406969262eb8dab3f341ae889074fc549a577b638244c79440fc26f5162f3a89`。
2. 运行 `C:\Games\COGBox-0.6.9\CogBox.exe`。把自己的光盘镜像、数字版文件或已解包的完整游戏目录拖到原版 COGBox 主窗口，也可以用界面里的文件或文件夹选择器。再把该作的 **TU 更新文件单独拖进去**。封面出现「开始游戏」说明游戏和更新已被识别。拖放失败时，请以普通 Windows 用户运行 COGBox。
3. **游戏文件放哪。** COGBox 自动解包的游戏，会放在原版目录下对应游戏的 `game\extracted\`。例如三代是 `C:\Games\COGBox-0.6.9\Gears3\game\extracted\default.xex`。导入后的更新会放进该作的 `game\update\`，内有 `default.xexp`。已经解包的游戏可以继续放在你原来存放游戏的目录，只要用原版启动器登记它。装好 VR 后请保留已登记的目录。无需把游戏文件复制到 VR 压缩包或新建的 VR 目录。需要解包镜像时，每作请预留约 8–16 GB。
4. 关闭原版启动器和游戏。把 **Gear Box VR v0.6.2** 玩家包解压到另一个目录，例如 `C:\Games\GearBoxVR-Installer`。运行 `Install.cmd`，选中 **原版** `C:\Games\COGBox-0.6.9\CogBox.exe`，也可以把该程序或其目录拖到 `Install.cmd` 上。安装器默认在旁边新建 `C:\Games\CogBox-VR-0.6.9`，并给已导入匹配更新的受支持游戏安装 VR。
5. 连接头显并启用 OpenXR。多显卡电脑请让游戏和 OpenXR 运行时使用同一块显卡。打开 `CogBox-VR-0.6.9\CogBox.exe`，选中游戏封面，在「开始游戏」旁点「**VR玩**」。按钮会跟随启动器的显示语言。也可以用 `Gears 2 VR.cmd`、`Gears 3 VR.cmd` 或 `Judgment VR.cmd` 启动。面向正前方按 **F8**、**L3＋R3** 或 **Q＋E** 回中。

升级已有 VR 目录时，先关闭两个启动器和游戏，用新的安装器选择同一个原版 `CogBox.exe`。VR 安装位置是自己选的，请按[玩家指南](docs/PLAYER-GUIDE.txt)用 `-Destination` 指定。重装会保留存档。要玩普通屏幕版，打开原版 COGBox。

帧率不够时，把 VR 目录中 `CogBoxVR.ini` 的 `[VR]` 下的 `RenderScale` 改成 `0.75` 或 `0.5`，保存后重启游戏。同一文件还可调 HUD、观看距离和 `StickDeadZonePercent`。两根摇杆共用这个值，默认 3%，可填 `0` 到 `50` 的整数。

v0.6.2 玩家包包含多语言 VR 入口、三代阴影和光柱修复、战术提示与兽族步枪调整，以及 HUD、准星、完美上弹的改进。测试范围与已知限制见[实测记录](docs/TEST-RESULTS.txt)。想玩初代的 PC 重制版 VR，可以看 [Talemann 的《战争机器：重装上阵》模组](https://talemann-vr.com/GearsOfWar/)。

[中英玩家指南](docs/PLAYER-GUIDE.txt) · [渲染器源码说明](source/README.md) · [启动器源码说明](launcher/README.md#中文) · [下载与校验值](https://github.com/gjc9620/Gear-Box-VR/releases)
