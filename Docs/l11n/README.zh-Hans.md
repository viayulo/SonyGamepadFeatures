# Sony Gamepad Features

[English](../../README.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · **简体中文** · [繁體中文](README.zh-Hant.md)

**Sony Gamepad Features** 是一款适用于 **Windows x64** 的 **Unreal Engine 5** 源码插件，可在不同项目中使用。它为 **DUALSHOCK®4无线控制器**（第 1 版和第 2 版）、**DualSense™无线控制器**和 **DualSense Edge®无线控制器**添加了 Enhanced Input 输入键，支持按玩家分别控制设备。

UE 的 `GameInputWindows` 识别控制器后，会处理常规输入和游戏中的马达震动。如果通过 USB 或 Bluetooth 连接的控制器受插件支持，但尚未由 GameInput 接管，插件会自动从 Windows HID 读取输入，沿用相同的 UE 游戏手柄按键和力反馈机制。插件还支持动态感测、触摸、手势、光条控制、自适应扳机和喇叭音效，并提供实验性的 USB 和 Bluetooth 握把触觉功能。插件不附带游戏资产或默认输入映射，也不依赖游戏模块或 PlayStation SDK。

[![Sony控制器测试器的简易模式，显示“重击”预设和左右握把的波形](../Screenshots/sony-gamepad-tester-presets.webp)](../Screenshots/sony-gamepad-tester-presets.webp)

*在 [Sony控制器测试器](#sony-gamepad-tester) 中选择“**可视化播放**”，无需连接控制器即可预览预设效果。*

## 项目设置

1. 将 `SonyGamepadFeatures` 文件夹放到项目的 `Plugins` 目录中，然后构建 Win64 编辑器目标。插件描述文件会在 Win64 上启用 `EnhancedInput`、`GameInput` 和 `GameInputWindows`。
2. 在 **Project Settings → Engine → Input → Default Classes** 中，选择 **Enhanced Player Input** 和 **Enhanced Input Component**，或选择它们各自的子类。
3. 在 **Project Settings → Game Input Plugin Settings → Platform Specific Settings → Windows** 中启用 **Process Gamepad**。对应的配置项是 `[GameInputPlatformSettings_Windows GameInputPlatformSettings]` 节下的 `bProcessGamepad=True`。
4. 如需调用 C++ API，请将 `"SonyGamepadFeatures"` 添加到模块依赖项，并包含头文件 `SonyGamepadLocalPlayerSubsystem.h`。
5. 在编辑器中运行游戏（PIE）或启动独立客户端，将焦点放在视口上。在控制台执行 `SonyPad.Devices`，确认检测到的控制器、连接方式、支持的功能和配对状态。

## 本地化

测试器、资产菜单、输入键标签、蓝图显示名称和工具提示均支持日语（`ja`）、韩语（`ko`）、简体中文（`zh-Hans`）和繁体中文（`zh-Hant`）。没有翻译时会显示英文。在 **Edit → Editor Preferences → General → Region & Language → Editor Language** 中选择语言。预设浏览器会同时搜索当前语言和英文的名称、说明与设计建议。

请将 PO 翻译文件、编译后的资源和本地化目标的元数据一起保存在 [Content/Localization/SonyGamepadFeatures](../../Content/Localization/SonyGamepadFeatures/) 中。打包时，在 **Project Settings → Project → Packaging → Packaging** 下展开高级选项。在 **Languages to Package** 中选择要打包的语言，并在 **Internationalization Support** 中选择涵盖这些语言的预设。修改翻译后，请参阅[验证和重新构建说明](../Verification.md#running-tests)。

## Enhanced Input 输入键

操作杆、扳机、方向键和其他按键沿用现有的 `Gamepad_*` 绑定。请在项目中为下表的 Sony 专用输入键创建输入操作（Input Action）。对于向量类型的输入操作，将 **Accumulation Behavior** 设为 **Cumulative**，再用 Swizzle 将 Y 轴的分量顺序设为 `YXZ`，Z 轴设为 `ZYX`。只有获得焦点的玩家才能触发 Sony 输入事件，且对应的 Sony 专用键必须位于该玩家当前启用的输入映射上下文中。

| 输入键 | 操作值类型 | 含义 |
| --- | --- | --- |
| `SonyPad_GyroX`、`SonyPad_GyroY`、`SonyPad_GyroZ` | Axis3D | 校正偏差后的角速度（rad/s） |
| `SonyPad_AccelX`、`SonyPad_AccelY`、`SonyPad_AccelZ` | Axis3D | 包含重力的加速度（m/s²） |
| `SonyPad_YawDelta`、`SonyPad_PitchDelta`、`SonyPad_RollDelta` | Axis2D / Axis3D | 在本次更新区间内积分得到的旋转角度。偏航、俯仰和滚转的正负方向遵循 UE 的手柄约定。 |
| `SonyPad_Touch0Down`、`SonyPad_Touch1Down` | Digital | 手指接触触摸板期间保持按下状态，即使坐标为 `(0, 0)` 也能识别接触。 |
| `SonyPad_Touch0X`、`SonyPad_Touch0Y`、`SonyPad_Touch1X`、`SonyPad_Touch1Y` | 每个触点对应一个 Axis2D | 以左上角为原点，将坐标归一化到 `[0, 1]`。同一触点 ID 始终使用同一槽位。 |
| `SonyPad_Tap`、`SonyPad_SwipeLeft`、`SonyPad_SwipeRight`、`SonyPad_SwipeUp`、`SonyPad_SwipeDown` | Digital | 单指轻触或滑动后，抬起手指时触发一次脉冲。 |
| `SonyPad_TouchClick` | Digital | 实际按下触摸板键的输入。仅当 UE 默认映射未保留该键时可用。 |

控制器的局部坐标轴为 **+X 向前、+Y 向右、+Z 向上**。俯仰为正时前端抬起，朝前看时顺时针倾斜为正滚转。保持控制器静止即可自动校准陀螺仪的静态偏差。调用 `Recenter` 可重新校准并重置姿态，调用 `ResetOrientation` 则只将姿态归零，保留已学习的偏差。单指轻触和滑动的判定阈值会根据触摸板的实际宽高比（`TouchPadResolution`）调整。

## 本地玩家子系统 API

从目标 `ULocalPlayer` 获取 `USonyGamepadLocalPlayerSubsystem`，即可调用以下接口。

- **发现设备和配对** — `GetDevices()` 返回当前的设备句柄。使用“直接HID”的控制器最初绑定到平台主用户。此后，UE 重新映射设备时，绑定关系会随之更新。能通过 UE 硬件标签唯一识别的 GameInput 控制器会自动配对。如果无法确定归属，请调用 `BeginPairing()`，然后在 10 秒内依次按 **正方键 → 三角键 → 圆圈键**，相邻两次按键的间隔须小于 3 秒。调用 `CancelPairing()` 可取消配对流程。使用 `SelectDevice()` 从玩家的多个控制器中选择接收 Sony 效果和 HID 力反馈的设备。设备断开连接、用户改变或 GameInput 接管设备后，请重新获取句柄。
- **动态感测和状态**
  - `Recenter(Handle)` 清除已学习的陀螺仪偏差，并重置累计姿态。
  - `GetOrientation(Handle, Orientation)` 将多个传感器的数据融合为控制器局部坐标系中的三维姿态，以 `FQuat` 返回。`ResetOrientation(Handle)` 将姿态重置为单位旋转，保留已学习的陀螺仪偏差。
  - `SetMotionFilters(Handle, bEnableTiltCorrection, bEnableGyroDeadband)` 可分别启用或禁用倾斜校正和角速度死区。倾斜校正利用重力修正俯仰和滚转，默认关闭。角速度死区默认开启。输入短暂中断时会保留设置，每个新句柄从默认值开始。
  - `GetDeviceStatus(Handle, Status)` 返回已配对控制器的实时 HID 数据，包括当前未选中的控制器。可查看 DualSense 上 L2键和 R2键对应的扳机固件状态、3.5 mm 耳机组插口状态、麦克风静音状态、电池状态及剩余电量百分比。连续 150 ms 未收到有效报告时，此函数会返回 `Unsupported` 并清空状态。
- **效果** — 效果按所有者分别管理，高优先级请求可抢占控制权。有效时长为 `(0, 60]` 秒。调用 `StopEffects()`、超时、所有者被垃圾回收、失去焦点、取消选择或断开连接时，效果会停止。
  - `SetLightBar(Handle, Owner, Color, Duration, Priority)` 优先使用 GameInput，释放控制权后恢复系统默认颜色。若改用 HID，释放后光条会恢复为黑色。
  - `SetTriggerEffect(Handle, Owner, Trigger, Effect, Duration, Priority)` 和 `SetTriggerEffects(Handle, Owner, LeftEffect, RightEffect, Duration, Priority)` 适用于通过 USB 或 Bluetooth 连接的 DualSense 和 DualSense Edge。可为单个扳机设置 `Off`、`Feedback`、`Weapon` 或 `Vibration`，也可用一份报告同时更新左右扳机。
  - `PlayHapticWaveform(Handle, Owner, Samples, Priority)` 接受最长 5 秒、左右声道交错排列的 48 kHz 浮点采样数据。启动时添加 `-SonyPadEnableHaptics`，并检查所选 DualSense 或 DualSense Edge 的 `bWaveformHaptics`。波形播放是实验性功能，请求入队后返回 `Pending`。
  - `PlaySpeakerCue(Handle, Owner, MonoSamples)` 接受最长 5 秒的 48 kHz 单声道浮点 PCM 数据，所有采样值都必须是有限数。请先检查 `bSpeaker`。返回 `Pending` 表示工作线程已接受播放请求。调用 `StopEffects(Handle, Owner)` 可取消该所有者的效果。

通过 Bluetooth 播放握把波形时，HID 连接必须处于活动状态、允许写入并支持输出报告 `0x32`。插件会将采样数据转换为 3 kHz 有符号 8 位立体声 PCM。通过 USB 播放时，需要使用已映射的 48 kHz 端点，并禁用 UE 自带的 GameInput 触觉端点。波形播放和马达震动共用执行器，因此请勿在播放波形期间发送 GameInput 的标准震动指令。

通过 Bluetooth 连接时，四款控制器都支持喇叭播放。通过 USB 连接时，支持 DUALSHOCK®4 第 2 版、DualSense 和 DualSense Edge。播放要求 HID 可写、控制器状态为最新，且耳机组插口未接入任何设备。使用 USB 时，还需要匹配且已启用的 Windows 音频端点。无论是否指定 `-SonyPadEnableHaptics`，都可以使用喇叭。若要同时播放握把波形和喇叭音效，请在两次调用中使用同一个句柄。若要分别取消，请指定不同的所有者。

## Sony Gamepad Tester

停止运行游戏和模拟后，在**工具**菜单的“**输入设备**”下打开“**Sony控制器测试器**”。测试器直接读取控制器输入，无需项目中的输入映射，也无需启用 `bProcessGamepad`。

先在“**简易**”模式下试用预设。切换到“**高级**”后，可以查看输入、编辑扳机阻力、在[实时混合器](../Verification.md#live-mixer)中叠加握把效果，或在[反馈](../Verification.md#feedback)中同步扳机和音频。点击截图可查看原图。

| 输入和传感器 | 扳机和效果 |
| :---: | :---: |
| [![控制器示意图、动态感测器和触摸板](../Screenshots/sony-gamepad-tester-inputs.webp)](../Screenshots/sony-gamepad-tester-inputs.webp) | [![分别为 L2 和 R2 指定预设，并显示“步枪”的阻力曲线](../Screenshots/sony-gamepad-tester-triggers.webp)](../Screenshots/sony-gamepad-tester-triggers.webp) |
| **实时混合器** | **反馈** |
| [![喇叭音轨下方依次排列风声、雨打玻璃和门撞击的效果层](../Screenshots/sony-gamepad-tester-mixer.webp)](../Screenshots/sony-gamepad-tester-mixer.webp) | [![反馈时间轴上与握把和喇叭音轨对齐的 Impact 和 Pulse 扳机提示](../Screenshots/sony-gamepad-tester-feedback.webp)](../Screenshots/sony-gamepad-tester-feedback.webp) |

- **输入和传感器** — 实时显示控制器输入、三轴陀螺仪滚动曲线、加速度条和传感器融合后的三维姿态。这里可以重置姿态（`Reset Ori`）、重新居中（`Recenter`）、设置倾斜校正（`Tilt Correction`）和陀螺仪死区（`Gyro Deadband`），还能查看触摸轨迹以及手势和按压次数。
- **扳机和效果** — 可设置自适应扳机预设和阻力、RGB 光条、马达震动及可选的握把脉冲。在“**控制器喇叭**”下点击“**喇叭和握把**”，即可播放 1 秒的扫频音，同时循环输出左右握把脉冲。“**停止喇叭**”和“**停止握把**”可分别停止对应的输出。“**测试喇叭**”只播放扫频音。
- **硬件信息** — 可查看连接方式、GameInput/HID 功能概览、触摸板分辨率、电池、3.5 mm 耳机组插口和麦克风静音状态、扳机固件状态及原始报告的诊断结果。点击“**复制诊断信息**”可复制这些内容。

“**直接HID**”表示测试器正在直接读取实体控制器的输入。游戏中也能使用这条输入路径，有写入权限时还能控制两个震动马达。测试器不会为游戏重复注册设备。切换控制器、失去焦点、关闭或隐藏标签页、断开连接或开始运行游戏时，效果会停止。打包后的游戏不包含编辑器模块。

## 文档

- [Docs/Architecture.md](../Architecture.md) — 模块边界、运行时流程、输入和效果必须满足的条件，以及升级 UE 时的注意事项。
- [Docs/WindowsBackend.md](../WindowsBackend.md) — GameInput v3/v4 桥接、通过 PnP 检测连接方式、HID 通信格式，以及通过 USB 和 Bluetooth 播放喇叭和握把效果。
- [Docs/Verification.md](../Verification.md) — `SonyPad.Devices` 诊断、编辑器测试器的内部机制、自动化测试套件、仅使用 v3 的构建及硬件和打包检查清单。

## 许可与声明

- 插件源码采用 [MIT 许可证](../../LICENSE)。
- [ThirdPartyLicenses.txt](../../ThirdPartyLicenses.txt) 列出了随附的采用 MIT 许可证的 Microsoft 头文件（`Microsoft.GameInput 4.1.327` 中的 `GameInput.h` 和 `DualSenseHelper.h`）及商标声明。使用 `BuildPlugin` 打包时，[Config/FilterPlugin.ini](../../Config/FilterPlugin.ini) 会将许可证和第三方声明文件一并打包。
- 插件不附带 GameInput DLL/LIB 或 Sony SDK。目标 Windows 计算机需要安装兼容的 Microsoft GameInput 可再发行组件。本插件为独立开发的项目，与 Sony Interactive Entertainment 没有关联。
