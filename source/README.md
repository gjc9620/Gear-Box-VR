# CogBoxVR for public COGBox 0.6.9

This Windows x64 source project builds the two-eye D3D12/OpenXR adapter compiled against the public COGBox 0.6.9 GPU interface. It includes the mod sources, embedded shader resources, pinned COGBox ABI header, Khronos OpenXR headers, Windows x64 OpenXR import library and their upstream license files. The native game executable and game assets are obtained separately through the player profile.

The combined mod targets Gears of War 2 TU6, Gears of War 3 TU6 and Gears of War: Judgment TU4. The two numbered titles use their own `port-tu6` folders. Judgment uses `Judgment/port/gowj.exe`. All three read the same `CogBoxVR.ini` in the VR profile root. The application opens the original game's D3D12 renderers for the two eyes and submits one eye pair per guest frame. Each title's installer patch is pinned to the corresponding official COGBox executable by SHA-256.

## Build and verify

Install MSVC with the C++ desktop workload, CMake and the Windows SDK. The verified toolchain was Visual Studio 18 2026 / MSVC 19.51.36256.0 and Windows SDK 10.0.26100.0. From this directory run:

~~~powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64 -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
~~~

The result is `build/Release/CogBoxVR.dll` and its sole API export is `CogBoxVR_CreateBackend`. The installed profile already supplies `openxr_loader.dll`. Use the [profile upgrade instructions](../launcher/README.md#install) to install a freshly built renderer. MSVC link timestamps can change a later rebuild's hash. `SOURCE-SHA256.txt` lists the exact bytes of each included source file, resource and build input.

All three titles share the same OpenXR recenter action. F8, Q + E in the foreground game, and clicking both sticks of one controller can each request a new seated position and facing direction. Gamepads use XInput or the SDL3 gamepads already opened by the host. The next valid OpenXR frame applies the current tracked head pose to the seated origin used by both gameplay and the virtual panel.

The port maps a single guest draw stream onto independent native D3D12 renderers. The 0.6.9 API additions include a five-mip UAV binding, independent texture zeroing and load-drop tracking, queue-submission fences including internal one-eye submits, mixed-attachment-size/storage support, bounded pipeline wait time and per-eye background pipeline job reporting. Vulkan-only native recording APIs remain unavailable on this D3D12 adapter. Optional compute replacements require an exact known native shader match. Native image submission recognizes both stock final passes, including the folded postprocess that binds the presenter at u1. The CPU tests exercise camera projection, the paired index ring, compute substitution ordering and 0.6.9 wrapper forwarding with distinct eye handles/fences.

## Pinned sources

- [Public COGBox source tag 0.6.9](https://gitlab.com/shagg88/cogbox/-/tree/0.6.9)
- [Official GitLab source archive](https://gitlab.com/api/v4/projects/88718102/packages/generic/cogbox/0.6.9/COGBox-0.6.9-source.7z) SHA-256 `fd059073dd42ae5be3343f03e3236bd55f99c43021e12cde71a1c0d747ab73ac`
- Pinned commit `43b3a4bb5fca92f0d7dae67d42a06bf5f821e12c`
Gears2-Native/src/layer0_xenos/include/xenos/renderer/gpu.h SHA-256: 791713D6093B56F58B741A97D5E0B194817DABD4FDDFF477BCF79427E4994D70
Khronos x64 OpenXR import library SHA-256: 18F49FD920C12020F0DFD293F1BFF93CB0A9709752A67AA8BEDD90BF951F0FFC

For CG and map transition QA, run transition_probe.exe against a selected OpenXR runtime. COGBOX_VR_TRACE_LAYERS records changes between a projection and a quad. With COGBOX_VR_CAPTURE_DIR set, COGBOX_VR_CAPTURE_AFTER_PANELS selects a single quad readback.

The 0.5 renderer sizes each eye using its OpenXR primary stereo view recommendation and the shared VR profile setting [VR] RenderScale in CogBoxVR.ini. At game startup the D3D12 backend also selects the nearest native scene tier by target pixel count. Readbacks record each eye size separately. The standalone transition probe uses CogBoxVR.ini beside its executable. Its four corner markers exercise scaling across image sizes and aspect ratios.

In 0.5.1 the same profile controls two viewing distances. `PanelDistanceMeters=1.35` places the center of the 2.4 m wide menu and movie panel in front of the seated origin. At that origin its horizontal angle is 83.3 degrees. `GameCameraForwardMeters=0.45` advances the stereo scene viewpoint along the original game camera's forward axis, in metres. Each eye receives the same translation before the D3D12 perspective transform. The OpenXR projection layer uses the tracked eye poses. Set the two values to 2.0 and 0 respectively to reproduce the previous viewing geometry. Restart the game after editing the profile.

The in-game `HUDScale` setting defaults to 0.70. In 0.6.1, supported campaign Canvas draws are projected onto a 2 m plane aligned with the original game camera. The default 16:9 layout spans about 44 degrees horizontally and 26 degrees vertically. Each eye observes the same text from its own tracked pose. Yaw, pitch and roll change the view of the plane. The final native orthographic position matrix is transformed per eye. The renderer preserves the original glyph UVs, colors and shadows. Known basic atlas draws with small centered reticle geometry use directional projection. The test suite includes binocular fusion with asymmetric lenses and canted eyes, head roll, native-coordinate conversion and reticle geometry. The native weapon reticle is projected along the game's aiming direction into the current left and right eye frusta. The reticle represents the game's aim direction. Its renderer has no per-target ballistic hit distance. In the native optical scope, each eye draws the world from its own position through the game's narrow projection. The final per-eye mapping places the complete native optic on the game's aiming axis. This keeps its marks, magnified target and optical housing together when the head turns. The native scope requires both a narrow camera and known sight geometry or a matching original additive overlay. A normal narrow in-engine cinematic stays a stereo view. At scope entry the initial game frame can use the ordinary stereo projection while the renderer identifies the sight. A large head turn exposes the original sight image's black border. The three campaign optics were tested at the game's original 16:9 aspect ratio. Pre-rendered movies still occupy the flat panel.

For repeatable interaction tests, set `COGBOX_VR_CAPTURE_DIR` and `COGBOX_VR_CAPTURE_GAME_FRAMES` to a comma-separated list of guest frame numbers. Each selected submission writes the actual frame number, eye pose metadata and both OpenXR images under `xr-*/frame-*/`. A flat frame writes its panel and metadata instead. Requests that coincide during a gap in valid submissions share the first following image. With captures disabled, gameplay runs without image readback.
