# Sony Gamepad Features

[English](../../README.md) · [日本語](README.ja.md) · **한국어** · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md)

**Sony Gamepad Features**는 **Windows x64**용 **Unreal Engine 5** 소스 플러그인입니다. 특정 프로젝트에 의존하지 않으며, **DUALSHOCK®4 무선 컨트롤러**(리비전 1 및 2), **DualSense™ 무선 컨트롤러**, **DualSense Edge® 무선 컨트롤러**에 Enhanced Input 키를 추가합니다. 플레이어별로 컨트롤러 기능을 제어할 수 있습니다.

UE의 `GameInputWindows`가 컨트롤러를 인식하면 일반 입력과 게임 중 모터 진동을 처리합니다. 지원되는 USB 또는 Bluetooth 컨트롤러를 GameInput이 담당하지 않는 경우, 플러그인이 자동으로 Windows HID 입력을 읽어 동일한 UE 게임패드 키와 포스 피드백을 사용합니다. 모션, 터치, 제스처, 라이트 바 제어, 적응형 트리거, 스피커 효과음을 지원하며 USB와 Bluetooth를 통한 그립 햅틱은 실험 기능으로 제공합니다. 게임플레이 에셋이나 기본 매핑은 포함하지 않으며 게임 모듈이나 PlayStation SDK에 의존하지 않습니다.

[![Sony 컨트롤러 테스터의 간편 모드에서 강한 충격 프리셋과 좌우 그립 파형을 표시한 화면](../Screenshots/sony-gamepad-tester-presets.webp)](../Screenshots/sony-gamepad-tester-presets.webp)

*[Sony 컨트롤러 테스터](#sony-gamepad-tester)에서 **화면 재생**을 선택하면 컨트롤러 없이도 프리셋을 미리 볼 수 있습니다.*

## 프로젝트 설정

1. `SonyGamepadFeatures` 폴더를 프로젝트의 `Plugins` 디렉터리에 넣고 Win64 에디터 타깃을 빌드합니다. 플러그인 디스크립터는 Win64에서 `EnhancedInput`, `GameInput`, `GameInputWindows`를 활성화합니다.
2. **Project Settings → Engine → Input → Default Classes**에서 **Enhanced Player Input**과 **Enhanced Input Component** 또는 각각의 하위 클래스를 지정합니다.
3. **Project Settings → Game Input Plugin Settings → Platform Specific Settings → Windows**에서 **Process Gamepad**를 켭니다. 설정 파일에서는 `[GameInputPlatformSettings_Windows GameInputPlatformSettings]` 섹션의 `bProcessGamepad=True`에 해당합니다.
4. C++ API를 호출하려면 모듈 종속성에 `"SonyGamepadFeatures"`를 추가하고 `SonyGamepadLocalPlayerSubsystem.h`를 포함합니다.
5. 에디터에서 플레이(PIE)하거나 독립 실행형 클라이언트를 실행하고 뷰포트에 포커스를 둡니다. 콘솔에서 `SonyPad.Devices`를 실행하여 감지된 컨트롤러, 연결 방식, 지원 기능, 페어링 상태를 확인합니다.

## 현지화

테스터, 에셋 메뉴, 입력 키 레이블, 블루프린트 표시 이름과 툴팁은 일본어(`ja`), 한국어(`ko`), 중국어 간체(`zh-Hans`), 중국어 번체(`zh-Hant`)를 지원합니다. 번역이 없으면 영어로 표시됩니다. **Edit → Editor Preferences → General → Region & Language → Editor Language**에서 언어를 선택합니다. 프리셋 브라우저에서는 현재 언어와 영어로 이름, 설명, 팁을 모두 검색할 수 있습니다.

PO 카탈로그, 컴파일된 리소스, 타깃 메타데이터는 [Content/Localization/SonyGamepadFeatures](../../Content/Localization/SonyGamepadFeatures/)에 함께 보관합니다. 빌드를 패키징하려면 **Project Settings → Project → Packaging → Packaging**에서 고급 옵션을 펼칩니다. **Languages to Package**에서 언어를 선택하고 **Internationalization Support**에서 해당 언어가 모두 포함된 프리셋을 지정합니다. 번역을 변경할 때는 [검증 및 다시 빌드하는 방법](../Verification.md#running-tests)을 참조하세요.

## Enhanced Input 키

스틱, 트리거, 방향키와 버튼에는 기존 `Gamepad_*` 바인딩을 그대로 사용합니다. 아래의 Sony 전용 키에 사용할 입력 액션은 프로젝트에서 만듭니다. 벡터 값을 사용하는 액션은 **Accumulation Behavior**를 **Cumulative**로 설정하고 Swizzle로 Y축은 `YXZ`, Z축은 `ZYX` 순서로 재배열합니다. 포커스가 있는 플레이어의 활성 매핑 컨텍스트에 포함된 Sony 전용 키만 Sony 입력 이벤트를 발생시킵니다.

| 키 | 액션 값 유형 | 의미 |
| --- | --- | --- |
| `SonyPad_GyroX`, `SonyPad_GyroY`, `SonyPad_GyroZ` | Axis3D | 편차를 보정한 각속도(rad/s) |
| `SonyPad_AccelX`, `SonyPad_AccelY`, `SonyPad_AccelZ` | Axis3D | 중력을 포함한 가속도(m/s²) |
| `SonyPad_YawDelta`, `SonyPad_PitchDelta`, `SonyPad_RollDelta` | Axis2D / Axis3D | 이번 업데이트 구간에서 적분한 회전각(도). 요, 피치, 롤의 부호는 UE 게임패드 규칙을 따릅니다. |
| `SonyPad_Touch0Down`, `SonyPad_Touch1Down` | Digital | 손가락이 닿아 있는 동안 켜집니다. `(0, 0)` 좌표에서도 터치를 감지합니다. |
| `SonyPad_Touch0X`, `SonyPad_Touch0Y`, `SonyPad_Touch1X`, `SonyPad_Touch1Y` | 터치 지점별 Axis2D | 왼쪽 위를 원점으로 삼아 `[0, 1]` 범위로 정규화한 좌표입니다. 같은 터치 ID는 같은 슬롯을 유지합니다. |
| `SonyPad_Tap`, `SonyPad_SwipeLeft`, `SonyPad_SwipeRight`, `SonyPad_SwipeUp`, `SonyPad_SwipeDown` | Digital | 한 손가락으로 탭하거나 스와이프한 뒤 손가락을 뗄 때 짧은 펄스를 보냅니다. |
| `SonyPad_TouchClick` | Digital | 터치패드 버튼을 누르는 물리 입력입니다. UE 기본 매핑이 이 버튼을 예약하지 않은 경우에 사용할 수 있습니다. |

컨트롤러의 로컬 좌표계에서 **+X는 앞쪽, +Y는 오른쪽, +Z는 위쪽**입니다. 피치가 양수이면 앞쪽이 올라가고, 롤이 양수이면 앞을 바라볼 때 시계 방향으로 기울어집니다. 컨트롤러를 움직이지 않고 두면 자이로 편차가 자동으로 보정됩니다. 보정을 다시 시작하고 자세를 초기화하려면 `Recenter`를 호출합니다. 학습한 편차를 유지하면서 자세만 초기화하려면 `ResetOrientation`을 호출합니다. 한 손가락 탭과 스와이프의 판정 기준은 터치패드의 실제 가로세로 비율(`TouchPadResolution`)에 맞춰 조정됩니다.

## 로컬 플레이어 서브시스템 API

대상 `ULocalPlayer`에서 `USonyGamepadLocalPlayerSubsystem`을 가져와 사용합니다.

- **기기 검색 및 페어링** — `GetDevices()`는 현재 핸들을 반환합니다. HID 직접 입력 컨트롤러는 플랫폼의 기본 사용자에게 할당되며 이후에는 UE의 기기 재할당을 따릅니다. UE 하드웨어 레이블로 고유하게 식별할 수 있는 GameInput 컨트롤러는 자동으로 페어링됩니다. 할당할 대상을 구분하기 어려우면 `BeginPairing()`을 호출하고 10초 안에 **네모 버튼 → 세모 버튼 → 동그라미 버튼** 순서로 누릅니다. 각 버튼을 누르는 간격은 3초 미만이어야 합니다. `CancelPairing()`으로 절차를 취소할 수 있습니다. `SelectDevice()`로 플레이어의 컨트롤러 중 Sony 효과와 HID 포스 피드백을 받을 기기를 선택합니다. 연결이 끊기거나 사용자가 바뀌거나 GameInput이 제어를 넘겨받으면 핸들을 다시 가져오세요.
- **모션 및 상태**
  - `Recenter(Handle)`은 학습한 자이로 편차를 지우고 누적된 자세를 초기화합니다.
  - `GetOrientation(Handle, Orientation)`은 센서 데이터를 통합한 3D 자세를 컨트롤러 좌표계의 `FQuat`으로 반환합니다. `ResetOrientation(Handle)`은 학습한 편차를 유지하면서 자세를 단위 회전으로 되돌립니다.
  - `SetMotionFilters(Handle, bEnableTiltCorrection, bEnableGyroDeadband)`로 중력을 이용한 피치 및 롤 기울기 보정(기본값 꺼짐)과 각속도 데드존(기본값 켜짐)을 전환합니다. 입력이 잠시 끊겨도 설정은 유지되며 새 핸들을 받으면 초기화됩니다.
  - `GetDeviceStatus(Handle, Status)`는 선택하지 않은 기기를 포함해 페어링된 컨트롤러의 최신 HID 데이터를 반환합니다. DualSense의 L2 버튼과 R2 버튼의 펌웨어 상태, 3.5 mm 헤드셋 잭 상태, 마이크 음소거 여부, 배터리 상태와 잔량(%)을 확인할 수 있습니다. 150 ms 동안 유효한 보고서를 받지 못하면 `Unsupported`를 반환하고 상태를 지웁니다.
- **효과** — 소유자별로 관리하며 우선순위가 높은 요청이 제어를 넘겨받습니다. 유효 시간은 `(0, 60]`초입니다. `StopEffects()` 호출, 시간 만료, 소유자 가비지 컬렉션, 포커스 상실, 선택 해제 또는 연결 해제 시 효과가 정지됩니다.
  - `SetLightBar(Handle, Owner, Color, Duration, Priority)`는 GameInput을 우선 사용하며 제어를 해제하면 시스템 기본 색상으로 돌아갑니다. 대신 HID를 사용한 경우에는 검은색으로 돌아갑니다.
  - `SetTriggerEffect(Handle, Owner, Trigger, Effect, Duration, Priority)`와 `SetTriggerEffects(Handle, Owner, LeftEffect, RightEffect, Duration, Priority)`는 USB 또는 Bluetooth로 연결한 DualSense와 DualSense Edge에서 사용할 수 있습니다. `Off`, `Feedback`, `Weapon`, `Vibration` 모드를 트리거별로 설정하거나 하나의 보고서로 양쪽에 동시에 적용합니다.
  - `PlayHapticWaveform(Handle, Owner, Samples, Priority)`은 왼쪽과 오른쪽을 번갈아 배치한 48 kHz 부동 소수점 샘플을 최대 5초 분량까지 받습니다. `-SonyPadEnableHaptics` 옵션으로 실행하고 선택한 DualSense 또는 DualSense Edge의 `bWaveformHaptics`를 확인하세요. 파형 재생은 실험 기능이며 요청이 대기열에 들어가면 `Pending`을 반환합니다.
  - `PlaySpeakerCue(Handle, Owner, MonoSamples)`는 유한한 값으로만 구성된 48 kHz 모노 부동 소수점 PCM을 최대 5초 분량까지 받습니다. 먼저 `bSpeaker`를 확인하세요. `Pending`은 작업 스레드가 재생 요청을 수락했다는 뜻입니다. `StopEffects(Handle, Owner)`를 호출하면 해당 소유자의 효과를 취소할 수 있습니다.

Bluetooth로 그립 파형을 재생하려면 출력 보고서 `0x32`를 지원하는 활성 HID 연결에 쓰기 권한이 있어야 합니다. 플러그인은 샘플을 3 kHz의 부호 있는 8비트 스테레오 PCM으로 변환합니다. USB로 그립 파형을 재생할 때는 매핑된 48 kHz 엔드포인트를 사용하며 UE 기본 GameInput 햅틱 엔드포인트를 꺼야 합니다. 두 모드가 같은 액추에이터를 사용하므로 파형 재생 중에는 GameInput 기본 모터 진동을 보내지 마세요.

스피커 재생은 Bluetooth로 연결하면 네 모델 모두에서, USB로 연결하면 DUALSHOCK®4 리비전 2, DualSense, DualSense Edge에서 지원됩니다. HID 쓰기 권한과 최신 컨트롤러 상태가 필요하며 헤드셋 잭에 아무것도 연결되어 있지 않아야 합니다. USB 연결에는 기기에 맞는 활성 Windows 오디오 엔드포인트도 필요합니다. 스피커는 `-SonyPadEnableHaptics` 옵션과 관계없이 작동합니다. 그립과 스피커를 동시에 재생하려면 두 API에 같은 핸들을 전달하세요. 개별적으로 취소하려면 서로 다른 소유자를 지정합니다.

## Sony Gamepad Tester

플레이와 시뮬레이션을 중지한 뒤 **툴** 메뉴의 **입력 장치**에서 **Sony 컨트롤러 테스터**를 엽니다. 테스터가 컨트롤러 입력을 직접 읽으므로 프로젝트의 매핑이나 `bProcessGamepad` 설정이 필요하지 않습니다.

**간편** 모드에서 프리셋을 사용해 보세요. **고급** 모드로 전환하면 입력을 확인하고 트리거 저항을 조정할 수 있습니다. [라이브 믹서](../Verification.md#live-mixer)에서는 여러 그립 효과를 겹치고 [피드백](../Verification.md#feedback)에서는 트리거와 오디오의 타이밍을 맞출 수 있습니다. 스크린샷을 선택하면 원본 크기로 열립니다.

| 입력 및 센서 | 트리거 및 효과 |
| :---: | :---: |
| [![컨트롤러 배치도, 모션 센서 및 터치패드](../Screenshots/sony-gamepad-tester-inputs.webp)](../Screenshots/sony-gamepad-tester-inputs.webp) | [![L2와 R2에 각각 다른 프리셋을 지정하고 소총 프리셋의 저항 곡선을 표시한 화면](../Screenshots/sony-gamepad-tester-triggers.webp)](../Screenshots/sony-gamepad-tester-triggers.webp) |
| **라이브 믹서** | **피드백** |
| [![스피커 트랙 아래에 바람, 유리창에 내리는 비, 문 충격 레이어를 배치한 화면](../Screenshots/sony-gamepad-tester-mixer.webp)](../Screenshots/sony-gamepad-tester-mixer.webp) | [![Impact와 Pulse 트리거 큐를 그립 및 스피커 트랙에 맞춘 타임라인](../Screenshots/sony-gamepad-tester-feedback.webp)](../Screenshots/sony-gamepad-tester-feedback.webp) |

- **입력 및 센서** — 실시간 컨트롤러 입력, 3축 자이로 그래프, 가속도 막대, 센서 데이터를 통합한 3D 자세를 표시합니다. 자세 초기화(`Reset Ori`), 중심 재설정(`Recenter`), 기울기 보정(`Tilt Correction`), 자이로 데드존(`Gyro Deadband`)을 제어하고 터치 궤적과 제스처 및 버튼 누름 횟수를 확인할 수 있습니다.
- **트리거 및 효과** — 적응형 트리거 프리셋과 저항, RGB 라이트 바, 모터 진동을 조정하고 필요에 따라 그립 펄스를 설정합니다. **컨트롤러 스피커**에서 **스피커 + 그립**을 선택하면 좌우 그립 펄스가 반복되는 동안 주파수가 바뀌는 소리를 1초간 재생합니다. **스피커 정지**와 **그립 정지**는 각각 독립적으로 작동합니다. **스피커 테스트**는 소리만 재생합니다.
- **하드웨어 정보** — 연결 방식, GameInput/HID 지원 기능, 터치패드 해상도, 배터리, 3.5 mm 헤드셋 잭 상태, 마이크 음소거 여부, 트리거 펌웨어 상태, 원시 보고서 진단 결과를 표시합니다. **진단 정보 복사**를 선택하여 내용을 복사할 수 있습니다.

**HID 직접 입력**은 테스터가 실제 컨트롤러에서 입력을 직접 읽고 있다는 뜻입니다. 게임에서도 같은 경로를 사용할 수 있으며 쓰기 권한이 있으면 진동 모터 두 개를 모두 제어할 수 있습니다. 테스터는 게임플레이 기기를 중복 등록하지 않습니다. 컨트롤러를 바꾸거나 포커스를 잃거나 탭을 닫거나 숨기면 효과가 정지됩니다. 연결이 끊기거나 플레이를 시작할 때도 정지됩니다. 패키징된 게임에는 에디터 모듈이 포함되지 않습니다.

## 문서

- [Docs/Architecture.md](../Architecture.md) — 모듈별 역할과 경계, 런타임 처리 흐름, 입력 및 효과가 지켜야 할 조건, UE 업그레이드 시 확인 사항을 설명합니다.
- [Docs/WindowsBackend.md](../WindowsBackend.md) — GameInput v3/v4 브리지, PnP 연결 방식 감지, HID 통신 형식, USB 및 Bluetooth 스피커와 그립 재생을 다룹니다.
- [Docs/Verification.md](../Verification.md) — `SonyPad.Devices` 진단, 테스터 내부 동작, 자동화 테스트, v3 전용 빌드, 하드웨어 및 패키징 체크리스트를 제공합니다.

## 라이선스 및 고지 사항

- 플러그인 소스 코드에는 [MIT 라이선스](../../LICENSE)가 적용됩니다.
- 플러그인에 포함된 MIT 라이선스 적용 Microsoft 헤더 파일(`Microsoft.GameInput 4.1.327`의 `GameInput.h` 및 `DualSenseHelper.h`)와 상표 고지 사항은 [ThirdPartyLicenses.txt](../../ThirdPartyLicenses.txt)에 나와 있습니다. `BuildPlugin`으로 패키징할 때 [Config/FilterPlugin.ini](../../Config/FilterPlugin.ini)의 설정에 따라 라이선스와 타사 고지 파일이 모두 포함됩니다.
- GameInput DLL/LIB 및 Sony SDK는 포함되어 있지 않습니다. 대상 Windows 컴퓨터에는 호환되는 Microsoft GameInput 재배포 가능 패키지가 필요합니다. 이 플러그인은 독립적으로 개발되었으며 Sony Interactive Entertainment와 제휴 관계가 없습니다.
