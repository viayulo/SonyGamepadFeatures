# Sony Gamepad Features

[English](../../README.md) · **日本語** · [한국어](README.ko.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md)

**Sony Gamepad Features** は、**Windows x64** 向けの **Unreal Engine 5** ソースプラグインです。特定のプロジェクトに依存せず、**ワイヤレスコントローラー(DUALSHOCK®4)**（リビジョン 1、2）、**DualSense™ワイヤレスコントローラー**、**DualSense Edge®ワイヤレスコントローラー**に対応します。Enhanced Input の入力キーを追加し、プレイヤーごとにコントローラーを制御できます。

UE の `GameInputWindows` がコントローラーを認識すると、通常の操作とゲーム中のバイブレーションを処理します。対応する USB または Bluetooth 接続のコントローラーを GameInput が管理していない場合、プラグインが Windows HID から直接入力を読み取り、同じ UE ゲームパッドキーとフォースフィードバックを使用します。モーション、タッチ、ジェスチャー、ライトバー、アダプティブトリガー、スピーカーの効果音に加え、実験的な機能として USB と Bluetooth でグリップに触覚を伝えることもできます。ゲーム用アセットや既定の入力マッピングは含まれず、ゲームモジュールや PlayStation SDK への依存関係もありません。

[![Sonyコントローラーテスターのシンプルモードで「強い衝撃」を選択し、左右のグリップの波形を表示した画面](../Screenshots/sony-gamepad-tester-presets.webp)](../Screenshots/sony-gamepad-tester-presets.webp)

*[Sonyコントローラーテスター](#sony-gamepad-tester) で「**画面で再生**」を選ぶと、コントローラーを接続せずにプリセットの動作を確認できます。*

## プロジェクトへの導入

1. `SonyGamepadFeatures` フォルダーをプロジェクトの `Plugins` ディレクトリに配置し、Win64 の Editor ターゲットをビルドします。Win64 では、プラグインの記述子によって `EnhancedInput`、`GameInput`、`GameInputWindows` が有効になります。
2. **Project Settings → Engine → Input → Default Classes** で **Enhanced Player Input** と **Enhanced Input Component**、またはそれぞれのサブクラスを指定します。
3. **Project Settings → Game Input Plugin Settings → Platform Specific Settings → Windows** で **Process Gamepad** を有効にします。設定ファイルでは `[GameInputPlatformSettings_Windows GameInputPlatformSettings]` セクションの `bProcessGamepad=True` に相当します。
4. C++ API を使う場合は、モジュールの依存関係に `"SonyGamepadFeatures"` を追加し、`SonyGamepadLocalPlayerSubsystem.h` をインクルードします。
5. PIE またはスタンドアロンクライアントを起動し、ビューポートにフォーカスを移します。コンソールで `SonyPad.Devices` を実行して、検出されたコントローラー、接続方式、対応機能、ペアリング状態を確認します。

## ローカライズ

テスター、アセットメニュー、入力キーのラベル、ブループリントの表示名、ツールチップは、日本語（`ja`）、韓国語（`ko`）、簡体字中国語（`zh-Hans`）、繁体字中国語（`zh-Hant`）に対応しています。翻訳がない場合は英語で表示されます。言語は **Edit → Editor Preferences → General → Region & Language → Editor Language** で選択します。プリセットブラウザーでは、選択中の言語と英語の両方で名前、説明、ヒントを検索できます。

PO カタログ、コンパイル済みリソース、ターゲットのメタデータは [Content/Localization/SonyGamepadFeatures](../../Content/Localization/SonyGamepadFeatures/) にまとめて保存します。パッケージ化する場合は **Project Settings → Project → Packaging → Packaging** で詳細オプションを開きます。**Languages to Package** で対象言語を選び、**Internationalization Support** でそれらの言語を含むプリセットを指定します。翻訳を変更する場合は、[検証と再ビルドの手順](../Verification.md#running-tests)を参照してください。

## Enhanced Input のキー

スティック、トリガー、方向キー、ボタンには既存の `Gamepad_*` バインドを使います。以下の Sony 固有のキーに対しては、プロジェクト側で Input Action を作成します。ベクトル値を使うアクションでは **Accumulation Behavior** を **Cumulative** に設定し、Y 軸には `YXZ`、Z 軸には `ZYX` の順で軸を並べ替える Swizzle を適用します。フォーカスのあるプレイヤーの有効なマッピングコンテキストに含まれる Sony 固有のキーだけが、Sony の入力イベントを発生させます。

| キー | アクションの値の型 | 値の意味 |
| --- | --- | --- |
| `SonyPad_GyroX`、`SonyPad_GyroY`、`SonyPad_GyroZ` | Axis3D | バイアス補正後の角速度（rad/s） |
| `SonyPad_AccelX`、`SonyPad_AccelY`、`SonyPad_AccelZ` | Axis3D | 重力を含む加速度（m/s²） |
| `SonyPad_YawDelta`、`SonyPad_PitchDelta`、`SonyPad_RollDelta` | Axis2D / Axis3D | 今回の更新区間で積分した回転角（度）。ヨー、ピッチ、ロールの符号は UE のゲームパッド規約に従います。 |
| `SonyPad_Touch0Down`、`SonyPad_Touch1Down` | Digital | 指が触れている間はオン。座標が `(0, 0)` でも接触を検出できます。 |
| `SonyPad_Touch0X`、`SonyPad_Touch0Y`、`SonyPad_Touch1X`、`SonyPad_Touch1Y` | タッチ点ごとに Axis2D | 左上を原点として `[0, 1]` に正規化した座標。接触 ID ごとに同じスロットを維持します。 |
| `SonyPad_Tap`、`SonyPad_SwipeLeft`、`SonyPad_SwipeRight`、`SonyPad_SwipeUp`、`SonyPad_SwipeDown` | Digital | 1 本の指でタップまたはスワイプし、指を離したときに短いパルスを出力します。 |
| `SonyPad_TouchClick` | Digital | タッチパッドボタンの押下。UE 標準のマッピングで予約されていない場合に使えます。 |

コントローラーのローカル座標系では、**+X が前、+Y が右、+Z が上**です。ピッチが正の場合はコントローラーの先端が上がります。ロールが正の場合は、前方に向かって見たときに時計回りに傾きます。コントローラーを静止させると、ジャイロバイアスが自動的に補正されます。補正をやり直して姿勢も初期化するには `Recenter` を呼び出します。学習済みのバイアスを残して姿勢だけを初期化するには `ResetOrientation` を使います。1 本指のタップとスワイプの判定しきい値は、タッチパッドの物理的な縦横比（`TouchPadResolution`）に応じて調整されます。

## ローカルプレイヤーサブシステムの API

対象の `ULocalPlayer` から `USonyGamepadLocalPlayerSubsystem` を取得して使います。

- **検出とペアリング** — `GetDevices()` は現在のハンドルを返します。HID 直接入力のコントローラーはプラットフォームのメインユーザーに割り当てられ、その後は UE によるデバイスの再割り当てに従います。UE のハードウェアラベルで一意に識別できる GameInput コントローラーは自動でペアリングされます。割り当て先を特定できない場合は `BeginPairing()` を呼び出し、10 秒以内に **しかくボタン → さんかくボタン → まるボタン** の順に押します。次のボタンを押すまでの間隔は 3 秒未満にしてください。`CancelPairing()` で操作を中止できます。`SelectDevice()` で、プレイヤーのどのコントローラーに Sony のエフェクトと HID フォースフィードバックを送るかを指定します。切断時、ユーザー変更時、GameInput が制御を引き継いだときは、ハンドルを再取得してください。
- **モーションと状態**
  - `Recenter(Handle)` は学習済みのジャイロバイアスを消去し、累積した姿勢をリセットします。
  - `GetOrientation(Handle, Orientation)` はセンサーの値を統合して得た 3D 姿勢を、コントローラー座標系の `FQuat` として返します。`ResetOrientation(Handle)` は学習済みのジャイロバイアスを残したまま、姿勢を単位回転に戻します。
  - `SetMotionFilters(Handle, bEnableTiltCorrection, bEnableGyroDeadband)` は、重力を利用したピッチとロールの傾き補正（初期値はオフ）と角速度の不感帯（初期値はオン）を切り替えます。入力が途切れても設定は維持され、新しいハンドルでは初期値に戻ります。
  - `GetDeviceStatus(Handle, Status)` は、選択していないものも含め、ペアリング済みコントローラーの最新の HID データを返します。DualSense の L2ボタンとR2ボタンのファームウェア状態、3.5 mm ヘッドセット端子の状態、マイクの消音状態、バッテリーの状態と残量（%）を確認できます。有効なレポートを 150 ms 受信しないと、`Unsupported` を返して状態をクリアします。
- **エフェクト** — 所有者ごとに管理し、優先度の高い要求が制御を引き継ぎます。有効期間は `(0, 60]` 秒です。`StopEffects()` の呼び出し、時間切れ、所有者のガベージコレクション、フォーカスの喪失、選択解除、切断のいずれかで停止します。
  - `SetLightBar(Handle, Owner, Color, Duration, Priority)` は GameInput を優先し、制御を解放するとシステム既定の色に戻します。HID を使用した場合は黒に戻します。
  - `SetTriggerEffect(Handle, Owner, Trigger, Effect, Duration, Priority)` と `SetTriggerEffects(Handle, Owner, LeftEffect, RightEffect, Duration, Priority)` は、USB または Bluetooth で接続した DualSense / DualSense Edge で使えます。`Off`、`Feedback`、`Weapon`、`Vibration` をトリガーごとに設定するか、左右の設定を 1 件のレポートで同時に適用できます。
  - `PlayHapticWaveform(Handle, Owner, Samples, Priority)` は、左右交互に並べた 48 kHz の浮動小数点サンプルを最大 5 秒分受け取ります。`-SonyPadEnableHaptics` を指定して起動し、選択中の DualSense または DualSense Edge の `bWaveformHaptics` を確認してください。再生は実験的な機能で、キューに追加されると `Pending` を返します。
  - `PlaySpeakerCue(Handle, Owner, MonoSamples)` は、有限値のみで構成される 48 kHz のモノラル浮動小数点 PCM を最大 5 秒分受け取ります。事前に `bSpeaker` を確認してください。`Pending` はワーカースレッドが再生要求を受け付けたことを示します。`StopEffects(Handle, Owner)` でその所有者のエフェクトを停止できます。

Bluetooth でグリップの波形を再生するには、出力レポート `0x32` に対応し、書き込み可能な HID 接続が有効になっている必要があります。プラグインはサンプルを 3 kHz の符号付き 8 ビットステレオ PCM に変換します。USB 接続では、割り当て済みの 48 kHz エンドポイントを使用します。UE 標準の GameInput 触覚エンドポイントは無効にしてください。波形再生とモーター振動はアクチュエーターを共有するため、波形の再生中は GameInput 標準の振動を送信しないでください。

スピーカー再生は Bluetooth では全 4 モデル、USB では DUALSHOCK®4 リビジョン 2、DualSense、DualSense Edge に対応します。HID に書き込めること、コントローラーの状態が最新であること、ヘッドセット端子に何も接続されていないことが必要です。USB では対応する Windows オーディオエンドポイントもアクティブにしてください。スピーカーは `-SonyPadEnableHaptics` の指定にかかわらず使えます。グリップとスピーカーを同時に再生するには、両方の API に同じハンドルを指定します。個別に停止するには、異なる所有者を指定してください。

## Sony Gamepad Tester

プレイとシミュレーションを停止してから、**ツール**メニューの「**入力デバイス**」で「**Sonyコントローラーテスター**」を開きます。テスターはコントローラーから直接入力を読み取るため、プロジェクト側のマッピングや `bProcessGamepad` の設定は不要です。

まず「**シンプル**」でプリセットを試します。「**詳細**」に切り替えると、入力の確認やトリガーの抵抗調整ができます。[ライブミキサー](../Verification.md#live-mixer)ではグリップのエフェクトを重ね、[フィードバック](../Verification.md#feedback)ではトリガーと音声のタイミングを合わせられます。画像を選択すると原寸で表示されます。

| 入力とセンサー | トリガーとエフェクト |
| :---: | :---: |
| [![コントローラーの模式図、モーションセンサー、タッチパッド](../Screenshots/sony-gamepad-tester-inputs.webp)](../Screenshots/sony-gamepad-tester-inputs.webp) | [![L2 と R2 に別々のプリセットを割り当て、「ライフル」の抵抗曲線を表示した画面](../Screenshots/sony-gamepad-tester-triggers.webp)](../Screenshots/sony-gamepad-tester-triggers.webp) |
| **ライブミキサー** | **フィードバック** |
| [![スピーカートラックの下に風、窓を打つ雨、ドアの衝撃のレイヤーを配置した画面](../Screenshots/sony-gamepad-tester-mixer.webp)](../Screenshots/sony-gamepad-tester-mixer.webp) | [![Impact と Pulse のトリガーキューをグリップとスピーカーのトラックに合わせたタイムライン](../Screenshots/sony-gamepad-tester-feedback.webp)](../Screenshots/sony-gamepad-tester-feedback.webp) |

- **入力とセンサー** — コントローラーの入力をリアルタイムで表示します。3 軸ジャイロの推移、加速度バー、センサーの値を統合した 3D 姿勢、タッチの軌跡、ジェスチャーと押下の回数を確認できます。姿勢リセット（`Reset Ori`）、再センタリング（`Recenter`）、傾き補正（`Tilt Correction`）、ジャイロ不感帯（`Gyro Deadband`）もここで操作します。
- **トリガーとエフェクト** — アダプティブトリガーのプリセットと抵抗、RGB ライトバー、モーター振動、任意のグリップパルスを設定します。「**コントローラーのスピーカー**」で「**スピーカー＋グリップ**」を選ぶと、左右のグリップでパルスを繰り返しながら、周波数が変化する音を 1 秒間再生します。「**スピーカー停止**」と「**グリップ停止**」はそれぞれ独立して動作します。「**スピーカーテスト**」では音だけを再生します。
- **ハードウェア情報** — 接続方式、GameInput/HID の対応機能、タッチパッド解像度、バッテリー、3.5 mm ヘッドセット端子とマイクの消音状態、トリガーのファームウェア状態、生のレポートの診断結果を確認できます。「**診断情報をコピー**」で内容をコピーできます。

「**HID直接入力**」は、テスターが実機から直接入力を読み取っていることを示します。同じ経路をゲームでも使用でき、書き込み権限があれば両方の振動モーターも制御できます。テスターがゲーム用デバイスを重複登録することはありません。コントローラーの切り替え、フォーカスの喪失、タブを閉じるか非表示にする操作、切断、プレイ開始のいずれかでエフェクトが停止します。パッケージ化されたゲームにエディターモジュールは含まれません。

## ドキュメント

- [Docs/Architecture.md](../Architecture.md) — モジュールの役割分担、実行時の処理の流れ、入力とエフェクトの動作要件、UE の更新時に確認する項目。
- [Docs/WindowsBackend.md](../WindowsBackend.md) — GameInput v3/v4 ブリッジ、PnP による接続方式の検出、HID 通信フォーマット、USB と Bluetooth でのスピーカーとグリップの再生。
- [Docs/Verification.md](../Verification.md) — `SonyPad.Devices` による診断、テスターの内部処理、自動テスト、v3 専用ビルド、ハードウェアとパッケージ化のチェックリスト。

## ライセンスと表記

- プラグインのソースコードには [MIT ライセンス](../../LICENSE) が適用されます。
- MIT ライセンスで配布されている同梱の Microsoft ヘッダーファイル（`Microsoft.GameInput 4.1.327` の `GameInput.h` と `DualSenseHelper.h`）および商標については [ThirdPartyLicenses.txt](../../ThirdPartyLicenses.txt) を参照してください。`BuildPlugin` によるパッケージ化では、[Config/FilterPlugin.ini](../../Config/FilterPlugin.ini) の指定により、ライセンスと第三者に関する表記の両ファイルが含まれます。
- GameInput の DLL/LIB と Sony SDK は同梱されていません。実行先の Windows 環境には、互換性のある Microsoft GameInput 再頒布可能パッケージが必要です。本プラグインは独立して開発されており、Sony Interactive Entertainment との提携関係はありません。
