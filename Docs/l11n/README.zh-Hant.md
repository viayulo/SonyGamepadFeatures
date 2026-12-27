# Sony Gamepad Features

[English](../../README.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [简体中文](README.zh-Hans.md) · **繁體中文**

**Sony Gamepad Features** 是一款適用於 **Windows x64** 的 **Unreal Engine 5** 原始碼外掛程式，可供不同專案使用。它為 **DUALSHOCK®4無線控制器**（第 1 版與第 2 版）、**DualSense™無線控制器**及 **DualSense Edge®無線控制器**新增 Enhanced Input 輸入鍵，並可依玩家分別控制各項裝置功能。

UE 的 `GameInputWindows` 辨識出控制器後，會處理一般輸入和遊戲中的馬達震動。如果透過 USB 或 Bluetooth 連接的控制器在支援範圍內，但尚未由 GameInput 接管，外掛程式就會自動從 Windows HID 讀取輸入，沿用相同的 UE 遊戲控制器按鈕和力回饋機制。外掛程式也支援動態感測、觸碰操作、手勢、光條控制、自適應扳機和喇叭音效，並提供透過 USB 和 Bluetooth 傳送握把觸覺效果的實驗性功能。外掛程式未附遊戲資產或預設輸入對應，也不依賴遊戲模組或 PlayStation SDK。

[![Sony控制器測試器的簡易模式，顯示「重擊」預設和左右握把的波形](../Screenshots/sony-gamepad-tester-presets.webp)](../Screenshots/sony-gamepad-tester-presets.webp)

*在 [Sony控制器測試器](#sony-gamepad-tester) 中選擇「**視覺播放**」，不必連接控制器就能預覽預設效果。*

## 專案設定

1. 將 `SonyGamepadFeatures` 資料夾放入專案的 `Plugins` 目錄，再建置 Win64 編輯器目標。外掛程式的描述檔會在 Win64 上啟用 `EnhancedInput`、`GameInput` 和 `GameInputWindows`。
2. 在 **Project Settings → Engine → Input → Default Classes** 中，選取 **Enhanced Player Input** 和 **Enhanced Input Component**，或選取各自的子類別。
3. 在 **Project Settings → Game Input Plugin Settings → Platform Specific Settings → Windows** 中啟用 **Process Gamepad**。對應的組態設定是 `[GameInputPlatformSettings_Windows GameInputPlatformSettings]` 區段下的 `bProcessGamepad=True`。
4. 如需呼叫 C++ API，請將 `"SonyGamepadFeatures"` 加入模組的相依項目，並引入標頭檔 `SonyGamepadLocalPlayerSubsystem.h`。
5. 在編輯器中執行遊戲（PIE）或啟動獨立用戶端，將焦點移至檢視區。在主控台執行 `SonyPad.Devices`，確認偵測到的控制器、連接方式、支援的功能和配對狀態。

## 在地化

測試器、資產選單、輸入鍵標籤、藍圖顯示名稱和工具提示均支援日文（`ja`）、韓文（`ko`）、簡體中文（`zh-Hans`）和繁體中文（`zh-Hant`）。沒有譯文時會顯示英文。請在 **Edit → Editor Preferences → General → Region & Language → Editor Language** 中選擇語言。預設瀏覽器會同時搜尋目前語言和英文的名稱、說明與設計建議。

請將 PO 翻譯檔、編譯後的資源和在地化目標的中繼資料一併存放在 [Content/Localization/SonyGamepadFeatures](../../Content/Localization/SonyGamepadFeatures/)。封裝時，請展開 **Project Settings → Project → Packaging → Packaging** 下的進階選項。在 **Languages to Package** 中選取要封裝的語言，再到 **Internationalization Support** 選取涵蓋這些語言的預設組合。變更翻譯後，請參閱[驗證與重新建置說明](../Verification.md#running-tests)。

## Enhanced Input 輸入鍵

操作桿、扳機、方向按鈕和其他按鈕沿用現有的 `Gamepad_*` 綁定。請在專案中為下表的 Sony 專用輸入鍵建立輸入動作（Input Action）。若動作值為向量，請將 **Accumulation Behavior** 設為 **Cumulative**，再使用 Swizzle 將 Y 軸的分量順序設為 `YXZ`，Z 軸設為 `ZYX`。只有取得焦點的玩家才能觸發 Sony 輸入事件，而且對應的 Sony 專用鍵必須位於該玩家目前啟用的輸入對應情境（Mapping Context）中。

| 輸入鍵 | 動作值類型 | 說明 |
| --- | --- | --- |
| `SonyPad_GyroX`、`SonyPad_GyroY`、`SonyPad_GyroZ` | Axis3D | 校正偏差後的角速度（rad/s） |
| `SonyPad_AccelX`、`SonyPad_AccelY`、`SonyPad_AccelZ` | Axis3D | 包含重力的加速度（m/s²） |
| `SonyPad_YawDelta`、`SonyPad_PitchDelta`、`SonyPad_RollDelta` | Axis2D / Axis3D | 在本次更新區間內積分得出的旋轉角度。偏航、俯仰和滾轉的正負方向依循 UE 的遊戲控制器慣例。 |
| `SonyPad_Touch0Down`、`SonyPad_Touch1Down` | Digital | 手指接觸觸碰板時維持按下狀態，即使座標是 `(0, 0)` 也能偵測到接觸。 |
| `SonyPad_Touch0X`、`SonyPad_Touch0Y`、`SonyPad_Touch1X`、`SonyPad_Touch1Y` | 每個觸碰點各有一個 Axis2D | 以左上角為原點，將座標正規化為 `[0, 1]`。相同的觸碰點 ID 一律使用同一個欄位。 |
| `SonyPad_Tap`、`SonyPad_SwipeLeft`、`SonyPad_SwipeRight`、`SonyPad_SwipeUp`、`SonyPad_SwipeDown` | Digital | 以單指輕碰或滑動後，手指離開觸碰板時會觸發一次脈衝。 |
| `SonyPad_TouchClick` | Digital | 實際按下觸碰板按鈕時的輸入。只有 UE 預設輸入對應未保留該按鈕時才能使用。 |

控制器的區域座標軸為 **+X 向前、+Y 向右、+Z 向上**。俯仰為正時，控制器前端會抬起。面向前方時，順時針傾斜為正滾轉。讓控制器保持靜止即可自動校準陀螺儀的靜態偏差。呼叫 `Recenter` 可重新校準並重設姿態，呼叫 `ResetOrientation` 則只將姿態歸零，保留已學習的偏差。單指輕碰和滑動的判定門檻會依觸碰板的實際長寬比（`TouchPadResolution`）調整。

## 本機玩家子系統 API

從目標 `ULocalPlayer` 取得 `USonyGamepadLocalPlayerSubsystem`，即可呼叫下列 API。

- **偵測裝置與配對** — `GetDevices()` 會傳回目前的裝置控制代碼。使用「直接HID」的控制器一開始會繫結至平台的主要使用者。之後，UE 重新對應裝置時，繫結關係也會隨之更新。若 UE 硬體標籤能唯一識別 GameInput 控制器，便會自動配對。若無法確定控制器所屬的玩家，請呼叫 `BeginPairing()`，在 10 秒內依序按下 **正方按鈕 → 三角按鈕 → 圓圈按鈕**，每次按下按鈕的間隔須少於 3 秒。呼叫 `CancelPairing()` 可取消配對流程。使用 `SelectDevice()` 從玩家的多個控制器中選取要接收 Sony 效果和 HID 力回饋的裝置。裝置中斷連線、切換使用者或 GameInput 接管裝置後，請重新取得控制代碼。
- **動態感測與狀態**
  - `Recenter(Handle)` 會清除已學習的陀螺儀偏差，並重設累積姿態。
  - `GetOrientation(Handle, Orientation)` 會整合多個感測器的資料，以 `FQuat` 傳回控制器區域座標系中的三維姿態。`ResetOrientation(Handle)` 會將姿態重設為單位旋轉，保留已學習的陀螺儀偏差。
  - `SetMotionFilters(Handle, bEnableTiltCorrection, bEnableGyroDeadband)` 可分別啟用或停用傾斜校正和角速度死區。傾斜校正會利用重力修正俯仰和滾轉，預設為關閉。角速度死區預設為開啟。輸入暫時中斷時會保留設定，每個新的控制代碼都從預設值開始。
  - `GetDeviceStatus(Handle, Status)` 會傳回已配對控制器的即時 HID 資料，包含目前未選取的控制器。可查看 DualSense 上 L2按鈕與 R2按鈕對應的扳機韌體狀態、3.5 mm 耳機組連接端狀態、麥克風靜音狀態、電池狀態和剩餘電量百分比。若連續 150 ms 未收到有效報告，函式會傳回 `Unsupported` 並清除狀態。
- **效果** — 各項效果依擁有者分別管理，優先順序較高的要求可接管控制權。有效時間為 `(0, 60]` 秒。呼叫 `StopEffects()`、逾時、系統回收擁有者物件、失去焦點、取消選取或中斷連線時，效果就會停止。
  - `SetLightBar(Handle, Owner, Color, Duration, Priority)` 優先使用 GameInput，釋放控制權後會恢復系統預設顏色。若改用 HID，釋放後光條會恢復為黑色。
  - `SetTriggerEffect(Handle, Owner, Trigger, Effect, Duration, Priority)` 和 `SetTriggerEffects(Handle, Owner, LeftEffect, RightEffect, Duration, Priority)` 適用於透過 USB 或 Bluetooth 連接的 DualSense 和 DualSense Edge。可為單一扳機設定 `Off`、`Feedback`、`Weapon` 或 `Vibration`，也可用一份報告同時更新左右扳機。
  - `PlayHapticWaveform(Handle, Owner, Samples, Priority)` 接受最長 5 秒、左右聲道交錯排列的 48 kHz 浮點取樣資料。啟動時請加上 `-SonyPadEnableHaptics`，並確認所選 DualSense 或 DualSense Edge 的 `bWaveformHaptics`。波形播放是實驗性功能，要求加入佇列後會傳回 `Pending`。
  - `PlaySpeakerCue(Handle, Owner, MonoSamples)` 接受最長 5 秒的 48 kHz 單聲道浮點 PCM 資料，每個取樣值都必須是有限數。請先確認 `bSpeaker`。傳回 `Pending` 表示工作執行緒已接受播放要求。呼叫 `StopEffects(Handle, Owner)` 即可取消該擁有者的效果。

透過 Bluetooth 播放握把波形時，HID 連線必須保持運作、允許寫入並支援輸出報告 `0x32`。外掛程式會將取樣資料轉換成 3 kHz 帶正負號的 8 位元立體聲 PCM。透過 USB 播放時，須使用已對應的 48 kHz 端點，並停用 UE 內建的 GameInput 觸覺端點。波形播放和馬達震動共用致動器，因此播放波形時請勿傳送 GameInput 的標準震動指令。

透過 Bluetooth 連接時，四款控制器都支援喇叭播放。透過 USB 連接時，則支援 DUALSHOCK®4 第 2 版、DualSense 和 DualSense Edge。播放時須能寫入 HID、取得最新的控制器狀態，且耳機組連接端不能接上任何裝置。使用 USB 時，還需要相符且已啟用的 Windows 音訊端點。無論是否指定 `-SonyPadEnableHaptics`，都可以使用喇叭。若要同時播放握把波形和喇叭音效，請在兩次呼叫中使用相同的控制代碼。若要分別取消，請指定不同的擁有者。

## Sony Gamepad Tester

停止執行遊戲和模擬後，從**工具**選單的「**輸入裝置**」開啟「**Sony控制器測試器**」。測試器會直接讀取控制器輸入，無須設定專案的輸入對應或啟用 `bProcessGamepad`。

先在「**簡易**」模式試用預設。切換至「**進階**」後，可以檢查輸入、編輯扳機阻力、在[即時混合器](../Verification.md#live-mixer)中疊加握把效果，或在[回饋](../Verification.md#feedback)中同步扳機和音訊。點選螢幕擷取畫面即可檢視原圖。

| 輸入和感測器 | 扳機和效果 |
| :---: | :---: |
| [![控制器示意圖、動態感測器和觸碰板](../Screenshots/sony-gamepad-tester-inputs.webp)](../Screenshots/sony-gamepad-tester-inputs.webp) | [![分別為 L2 和 R2 指定預設，並顯示「步槍」的阻力曲線](../Screenshots/sony-gamepad-tester-triggers.webp)](../Screenshots/sony-gamepad-tester-triggers.webp) |
| **即時混合器** | **回饋** |
| [![喇叭音軌下方依序排列風聲、雨打玻璃和門撞擊的效果圖層](../Screenshots/sony-gamepad-tester-mixer.webp)](../Screenshots/sony-gamepad-tester-mixer.webp) | [![回饋時間軸上與握把及喇叭音軌對齊的 Impact 和 Pulse 扳機提示](../Screenshots/sony-gamepad-tester-feedback.webp)](../Screenshots/sony-gamepad-tester-feedback.webp) |

- **輸入和感測器** — 即時顯示控制器輸入、三軸陀螺儀的變化曲線、加速度長條圖和整合感測器資料後的三維姿態。可在這裡重設姿態（`Reset Ori`）、重新居中（`Recenter`）、設定傾斜校正（`Tilt Correction`）和陀螺儀死區（`Gyro Deadband`），也能查看觸碰軌跡、手勢次數和按壓次數。
- **扳機和效果** — 可設定自適應扳機預設和阻力、RGB 光條、馬達震動及選用的握把脈衝。在「**控制器喇叭**」下點選「**喇叭和握把**」，即可播放 1 秒的掃頻音，同時循環輸出左右握把脈衝。「**停止喇叭**」和「**停止握把**」可分別停止對應的輸出。「**測試喇叭**」只會播放掃頻音。
- **硬體資訊** — 可查看連接方式、GameInput/HID 功能概覽、觸碰板解析度、電池、3.5 mm 耳機組連接端和麥克風靜音狀態、扳機韌體狀態及原始報告的診斷結果。點選「**複製診斷資訊**」即可複製這些內容。

「**直接HID**」表示測試器正直接從實體控制器讀取輸入。遊戲中也能使用這條輸入路徑，具備寫入權限時還能控制兩個震動馬達。測試器不會為遊戲重複註冊裝置。切換控制器、失去焦點、關閉或隱藏分頁、中斷連線或開始執行遊戲時，效果會停止。封裝後的遊戲不含編輯器模組。

## 文件

- [Docs/Architecture.md](../Architecture.md) — 模組邊界、執行時的處理流程、輸入和效果必須滿足的條件，以及升級 UE 時的注意事項。
- [Docs/WindowsBackend.md](../WindowsBackend.md) — GameInput v3/v4 橋接、透過 PnP 偵測連接方式、HID 通訊格式，以及透過 USB 和 Bluetooth 播放喇叭和握把效果。
- [Docs/Verification.md](../Verification.md) — `SonyPad.Devices` 診斷、編輯器測試器的運作原理、自動化測試套件、僅使用 v3 的建置方式，以及硬體和封裝檢查清單。

## 授權與聲明

- 外掛程式的原始碼採用 [MIT 授權條款](../../LICENSE)。
- [ThirdPartyLicenses.txt](../../ThirdPartyLicenses.txt) 列出隨附且採用 MIT 授權的 Microsoft 標頭檔（`Microsoft.GameInput 4.1.327` 中的 `GameInput.h` 和 `DualSenseHelper.h`）及商標聲明。使用 `BuildPlugin` 封裝時，[Config/FilterPlugin.ini](../../Config/FilterPlugin.ini) 會將授權條款和第三方聲明檔案一併納入。
- 外掛程式未附 GameInput DLL/LIB 或 Sony SDK。目標 Windows 電腦須安裝相容的 Microsoft GameInput 可轉散發套件。本外掛程式為獨立開發的專案，與 Sony Interactive Entertainment 並無關聯。
