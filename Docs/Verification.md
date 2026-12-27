# Verification, Diagnostics & Editor Tester

Testing procedures, editor diagnostic internals, and release/packaging checks for `SonyGamepadFeatures`.

## Console Diagnostics (`SonyPad.Devices`)

Available in PIE, standalone, or editor console via `FInput::Describe()` / `Exec()`. Outputs:
- Active GameInput API version, installed runtime string, connected pad count, and backend status.
- One line per controller:
  `054C:<PID> <USB|Bluetooth|Unknown> kinds=0x... gyro=0|1 accel=0|1 contacts=<N> (<W>x<H>) click=0|1 light=0|1 groups=0x... triggers=0|1 hapticRoute=0|1 hapticsEnabled=0|1 btGripError=0|1 speaker=<USB-WASAPI|Bluetooth-SBC|Bluetooth-Opus|unavailable> speakerError=0|1 gaps=<N> reports=[...] [batt=<N>%(<state>) jack=<id> micMute=0|1 trigState=<L>/<R>] HID=<read/write|read|waiting|inactive> calibration=<factory|nominal> error=<Win32> maxIn=<bytes> maxOut=<bytes> speakerReports=0|1 hapticReports=0|1 | UE=<id> user=<id> selected=0|1 active=0|1 gyroLive=0|1 accelLive=0|1`

`reports=[HID gamepad]` identifies a direct gamepad. In the focused game, look for a valid `UE` ID, `active=1` and `selected=1` for the pad that should receive feedback. `HID=read/write` indicates output access. `HID=waiting` means no valid state report arrived in the last 150 ms. A nonzero `error=` is the last Win32 read or write error.

`maxIn` and `maxOut` show Windows transfer sizes. A controller can report 547 for both while sending 78-byte state packets. `speakerReports=1` indicates compatible HID reports. Check `speaker=` for route availability and `speakerError=` for an asynchronous transport failure. USB discovery can take a few seconds. Unplug any headset before testing.

On Bluetooth, `hapticReports=1` identifies output report `0x32`. `hapticRoute=1` indicates that report or a mapped USB grip endpoint. `hapticsEnabled=1` means the selected route meets the runtime requirements including `-SonyPadEnableHaptics`. `btGripError=1` indicates a failed Bluetooth grip stream. The next accepted waveform clears the error.

## Editor Tester Internals (`SonyGamepadFeaturesEditor` & `FInspector`)

- **Registration**: `FEditorModule` (`SonyGamepadFeaturesEditor.cpp`) extends `LevelEditor.MainMenu.Tools` under section `SonyGamepad` (**Input Devices**) and registers Nomad tab `SonyGamepadFeatures.Tester` (default `980 × 720`).
- **Safety isolation**:
  - `FTSTicker` polls `Diagnostics()` while the tester is visible and in front or a user-initiated [Content Browser preview](#content-browser-preview) is running. Both require an active editor outside Play or Simulate.
  - `FEditorDelegates::PreBeginPIE` calls `Diagnostics().Suspend()` immediately, and `FInspector::CanInspect()` requires `Players.IsEmpty()`.
  - Hiding the tester stops its own previews. Closing the tester, losing editor focus, starting Play or disconnecting releases the controller. A Content Browser preview can run with the tester closed.
  - Multiple connected pads disable auto-selection (`bAutoSelect`) until the user explicitly selects a numbered device.
  - **Direct HID** means the tester uses the physical controller's HID reports for standard controls. On Play, the tester releases its effects and gameplay acquires the device. A stale or unwritable route stops active HID rumble and clears the tester indicator.
- **[Simple mode](#simple-mode)** opens the preset browser. `FQuickPreview` owns a working copy of each built-in preset and a separate preview clock. Feedback uses the existing draft. Hardware previews use the same diagnostic routes and device checks as Advanced.
- **Advanced workspaces (`SSonyGamepadTester`, redraws at 30 Hz)**:
  - **Inputs & Sensors**: Neutral schematic (`EPlot::Controls`), 90-sample rolling gyroscope curve + bipolar acceleration bars, fused 3D orientation readout (`Reset Ori`, `Recenter`, `Tilt Correction`, `Gyro Deadband`), and touch surface with 24-point trails + tap/swipe/click counters (`EPlot::Touch`, `Clear Counts`).
  - **Triggers & Effects** includes [adaptive trigger presets and assets](#adaptive-triggers), live trigger curves and firmware state, 0–255 RGB light bar sliders, speaker and vibration controls.
    - The light bar runs for 3 seconds with live RGB updates. Trigger previews use the draft duration and show a separate countdown for each side.
    - **Controller Speaker** provides a level control from 1% to 50% with a 15% default. **Test Speaker** plays a one-second 600–1500 Hz sweep on the selected controller. **Stop Speaker** cancels the cue independently of other effects.
    - **Speaker + Grips** starts the sweep and the alternating grip loop together when both are available and idle. The loop continues after the sweep ends. Use **Stop Grips** to end it. You can also start either test while the other is running.
    - **Rumble** (`Low`/`High` `0–100%`, updates live) and **Grip Haptics** (`5–100%` amp, `40–300 Hz` looping `0.25 s` sine²-gated L→R 48 kHz pulses) run continuously until stopped by extending their 60 s lease each poll; rumble and grip tests are mutually exclusive (`Busy` if the other is active).
  - **[Grip Haptics](#grip-haptics)** lets you design, import, audition and save an effect with an optional controller speaker cue. The alternating left/right hardware test remains available under **Triggers & Effects**.
  - **[Live Mixer](#live-mixer)** lets you [organize](#organizing-grip-layers), [sequence](#sequencing-a-mix) and [edit up to eight grip layers together](#editing-multiple-grip-layers) with an optional controller speaker cue in a visual preview or on a selected controller. [Scrub and resume](#scrubbing-and-resuming-a-mix) or [loop a region](#zoom-snapping-and-loop-regions) to audition a short passage. [Undo or revisit an edit](#undo-redo-and-edit-history) in the current mix.
  - **[Feedback](#feedback)** sequences adaptive trigger cues alongside a Haptic Effect or Haptic Mix. Scrub, pause and resume the same timeline offline or on the controller. [Edit the timeline](#editing-the-feedback-timeline), [duplicate a group](#editing-multiple-trigger-cues), [organize cues](#organizing-trigger-cues), [mix and preview cues](#mixing-and-previewing-trigger-cues), [adjust triggers during playback](#live-trigger-adjustments) or [restore a previous edit](#undo-and-redo-in-feedback).
  - **Hardware Info**: Structured capability summary (including touchpad resolution, battery, 3.5 mm audio jack/mic mute, and trigger firmware state), raw `Describe()` report, and **Copy Diagnostics**.

### Content Browser preview

1. In the UE 5.8 Content Browser, hover a [Sony Data Asset](Architecture.md#creating-assets-from-the-input-menu) tile and click the center **Play** button. You can also right-click one asset and choose **Preview on Controller**. Hovering alone is silent. The preview reads the selected asset and its references from the beginning. Unsaved tester drafts, timeline selections and preview loop regions stay separate.
2. A Sony Haptic Effect plays once, including its enabled speaker track. A Sony Trigger Effect uses its target and duration. A Sony Haptic Mix or Sony Feedback plays with its authored timing, mute, solo and loop settings. Paired playback requires a synchronized speaker route.
3. Click **Stop** on the playing thumbnail or in its notification, choose **Stop Controller Preview** from a Sony asset’s context menu, or use **Stop All Tests** in the tester. Starting another browser preview replaces the previous one. Stop any existing tester session first. During a browser preview the tester keeps the current draft and disables its editing controls.

Check the tile before playing. **L** and **R** are grip waveforms, **L2** and **R2** show trigger response, **G** groups the Feedback grip tracks, and **SP** is the controller speaker. Mix rows use their saved colors and fades. Muted or solo-excluded layers and trigger cues are dimmed. **LOOP** means the timeline shows a finite window of an unbounded effect. The small corner icon switches back to Play when playback ends.

### Regenerating thumbnails

1. Select one or more Sony Data Assets in the Content Browser. You can mix all four types. Right-click and choose **Regenerate Sony Thumbnails**. For a single asset, choose **Regenerate Sony Thumbnail**. The count excludes unrelated types. Each Sony asset is processed once. This action requires an editable selection and an editor with rendering enabled. End Play or Simulate first.
2. Check the result count. Cancelling a long batch keeps completed images. The successfully rebuilt packages are marked for saving. The action leaves saving to you.
3. Save the intended packages to keep the images after reopening the project. Saving a package also saves other pending edits in it. To update a stored Feedback image, include that Feedback asset in the selection.

To check [automatic refresh](Architecture.md#refreshing-thumbnails), keep a Feedback tile visible. Choose an additional cue that uses its source’s duration. Right-click its Trigger Effect, choose **Open in Details**, then change **Triggers → Duration**. Release the slider. The linked tile should update without a save prompt, while a tile without that source stays unchanged.

Use a DualSense or DualSense Edge. For multiple devices, select the intended pad in **Tools → Sony Gamepad Tester**. Grip playback requires `-SonyPadEnableHaptics` and a working grip route. A missing device, unavailable output or invalid asset produces a notification. Preview never starts automatically when a device is connected.

### Simple mode

Open **Tools → Sony Gamepad Tester**. New tabs start in **Simple** with **Grips → Heavy Hit** selected. No effect plays until you press a play button.

1. Search **Grips** for `landing` or `scrape`, or **Triggers** for `shutter`. Search covers names, descriptions and design tips. Click a row to inspect it silently. Hover over a preset or control for advice on what to try and what to listen or feel for.
2. Click the play icon beside any result to select it and play it on the chosen controller in one click. **Play on Controller** starts or restarts the current selection. **Play Visual** shows the timing without a device. **Stop** ends this preview. **Stop All Tests** releases all tester outputs.
3. Adjust one control at a time and replay. Changing a setting stops the preview. Each preset keeps its own adjustments until you reset it or close the tester. **Save As…** creates a new Sony Haptic Effect or Sony Trigger Effect.
4. Choose **Advanced** to return to your last workspace with its drafts intact. **Edit in Advanced** copies the current grip or trigger into a new draft after any discard prompt. Switching modes stops playback.

| Page | Try this |
| --- | --- |
| **Grips** | Compare Light Hit with Heavy Hit at the same **Strength**. Move **Balance** from 0 (center) toward −1 (left) or +1 (right) as the contact moves. **Loop preview** repeats only in the tester. |
| **Triggers** | Choose **L2**, **R2** or **Both** and try slow and fast pulls. Brake starts on L2 and the others start on R2. Adjust **Strength** from 1 to 8 and **Duration (s)** from 0.1 to 5. Use Advanced to set the break point or split the responses. |
| **Feedback** | Choose a Sony Feedback asset. Follow the L2, R2, grip and speaker tracks and lower two levels to isolate the third. **Play on Controller** and **Play Visual** start at zero and use the asset’s own loops. Simple and [Advanced Feedback](#feedback) share the draft and edit history. Preview leaves the Advanced cursor and loop selection in place. **Save As…** saves a new asset. |

Keep the tester in front and stop Play or Simulate. Select a DualSense or DualSense Edge if several controllers are connected. Grips require `-SonyPadEnableHaptics` and a working controller audio connection. Trigger presets need only adaptive trigger support. For paired audio, check the speaker connection and unplug any headset. The status line and play button tooltips explain unavailable outputs. For DUALSHOCK 4 rumble, use **Advanced → Triggers & Effects**.

### Adaptive triggers

Open **Tools → Sony Gamepad Tester → Advanced → Triggers & Effects → Adaptive Triggers**. You can create and edit a Sony Trigger Effect offline. A newly created draft starts with **Both**, **Soft** and **Duration (s)** set to 3.

1. Choose **L2**, **R2**, **Both** for a mirrored response, or **Split** for independent responses. In **Split**, select L2 and click **Soft**, then select R2 and click **Rifle**. The side labels follow your selections. The graph and controls show the side you are editing.
2. Pick a preset or tune **Mode**, **Start Zone** and **Strength**. Changing a parameter copies the displayed response into **Custom** for that side. **End (Weapon)** sets the release point. **Freq (Hz)** is available in Vibration mode. The graph illustrates the requested response. Live travel and firmware state depend on the connected device.
3. Choose **Duration (s)** from 0.001 to 60. With a supported DualSense or DualSense Edge selected, click **Start Trigger Test** to send the current draft. Both and Split begin together. A single-side test leaves the opposite timer alone. **Turn Off** releases the targeted side or pair. **Stop All Tests** also stops the other preview outputs.
4. Use **Save As…** to create a [Sony Trigger Effect](Architecture.md#adaptive-trigger-presets-and-data-assets). Select an existing effect in the picker to edit a working copy. **Save** applies one undoable edit and requests a save of that package. **Reload** reads the selected asset again. **Reset** restores a new draft when no asset is selected. The tester asks before discarding edits and blocks overwriting an asset changed elsewhere. Use **Save As…** to keep both versions.

| Response | Presets | What to expect |
| --- | --- | --- |
| Feedback | Soft, Bow, Bow Draw, Accelerator, Brake | Steady resistance after the start zone. Bow starts later and feels stronger than Bow Draw. |
| Weapon | Handgun, Rifle, Shotgun | Resistance followed by a break. Handgun and Shotgun break at zone 5 with different strengths. Rifle breaks at zone 6. |
| Vibration | Pulse, Machine Gun, Bow Tension, Chainsaw | Vibration while the trigger is beyond the start zone. Bow Tension is a light tremor. Machine Gun uses stronger, slower pulses. |

To check ownership in gameplay, start L2 and R2 from different owners, then call **Stop Trigger Effect** with **Both** from the L2 owner. Only L2 should release. Verify that an equal-priority **Play Trigger Preset Pair** from that owner returns `Busy` while the other owner still holds R2.

### Feedback

Open **Tools → Sony Gamepad Tester → Advanced → Feedback**. The top picker loads a [Sony Feedback](Architecture.md#synchronized-sony-feedback) asset. Save source edits in **Triggers & Effects**, **Grip Haptics** or **Live Mixer** before referencing them here.

1. Choose a **Haptic Effect** with an imported speaker WAV or a **Haptic Mix** with its speaker enabled. Choosing one clears the other picker. Grip-only sources also work. Set **Audio start (s)** to `0.06` to shift speaker and grips together. **Loop effect audio** applies only to a single effect.
2. In **Trigger cues**, choose a split **Trigger Effect** with Soft on L2 and Rifle on R2. Set **Start (s)** to `0`, **Duration (s)** to `0.24` and **Strength** to `1`. Duration zero uses the source duration. Click **+ Cue**, pick an R2 Pulse effect, then set start to `0.30` and duration to `0.10`. Use the arrows or a numbered block to select a cue. **Remove** deletes the selected additional cue. Keep intervals on each trigger separate.
3. Set the **Triggers**, **Grips** and **Speaker** multipliers from 0 to 1 and **Pan offset** from −1 to +1. The timeline shows both trigger tracks, the enabled grip intervals and the controller speaker. The response plots show the triggers at the playhead, including gaps.
4. Leave **Controller** unchecked and click **Play Visual**. **Pause**, drag on the ruler or an empty lane or enter a time in seconds, then **Resume**. Dragging previews the position and releasing commits one seek. Try `0.25` s for the gap and `0.32` s for the R2 pulse. Rewind jumps to zero. **Stop** ends the preview and returns to zero.
5. **Plot Audio** renders up to two seconds from the playhead through the runtime mixers without sending output. The plot header shows the start of the window. A long delay or a position beyond the audio can leave it silent. Replot after changing audio levels or pan.
6. For hardware playback, launch with `-SonyPadEnableHaptics`, select a DualSense or DualSense Edge with the required routes, check **Controller** and click **Play Feedback**. Start with low levels. Verify the initial pair, audio onset, gap and final R2 pulse. Pause in the gap, seek and resume. Confirm that **Stop** cancels the later pulse. Try [live trigger adjustments](#live-trigger-adjustments) during playback. Changing cue timing, replacing a source, changing audio levels, switching workspaces or losing focus ends the preview. A light test can run independently.
7. Use **Save As…** to create a reusable asset. **Save** updates only the selected Feedback package with an undoable edit. If the asset changed elsewhere, use **Reload** or save a separate copy. With no selected asset, **Reset** clears the draft.

In gameplay, repeat the same sequence with **Play Feedback**. Read **Get Feedback Position** during pause and confirm the time stays fixed. Start a second play, then call **Stop Feedback** on the first handle and verify the replacement continues.

#### Editing the Feedback timeline

| Action | Controls |
| --- | --- |
| Zoom and pan | **Ctrl+wheel** zooms around the pointer. **−** and **+** zoom around the visible playhead or the center of the view. Use **Shift+wheel** or the slider to pan. **Fit** shows the full sequence. |
| Snap to time | Choose **Snap** → **Off** or a step from 1 to 1000 ms. Scrubbing, cue edits and loop handles snap to the grid measured from time zero. Hold **Alt** during a drag to bypass the grid. Numeric fields ignore snapping. |
| Move a cue | Drag the body of a numbered L2 or R2 block. A split cue moves on both tracks together. Moving preserves a duration of zero and its link to the source duration. |
| Trim a cue | Drag either white edge mark to change the duration while keeping the other edge fixed. Zoom in if the block is too narrow to show handles. Trimming sets an explicit duration from 1 ms to 60 s. |
| Set a loop | **Shift+drag** in either direction across the timeline. Drag a blue handle on the ruler or enter **Loop in (s)** and **Out (s)**. The end is exclusive. Select at least 1 ms containing part of an enabled trigger, grip or speaker track. |

The ruler shows proposed times during a cue drag. A red warning identifies a trigger overlap or a locked selection. Releasing there leaves all selected cues unchanged. A valid drop stops the preview and updates the draft. **Save** or **Save As…** writes the cue timing to the Feedback asset. The referenced Trigger Effect keeps its original settings.

For the example above, choose **Snap** → **25 ms**, select `0.050` to `0.375` s and click **Play Loop**. Each pass starts inside the split cue, crosses the gap and ends partway through the R2 pulse. Leave **Controller** unchecked to rehearse visually or check it to send output to the selected controller. The audio plot shows up to two seconds of one pass from the in point.

During a loop, **Pause** and **Resume** keep the selection. Seeking stays inside the range and rewind returns to the in point. **Stop** returns to zero and keeps the selection. Changing the endpoints or pressing **Clear** stops repetition. **Play Visual** and **Play Feedback** still start at the playhead and ignore the selection. **Reload** resets the view and clears the range. Zoom, snap and the range are tester controls and never change the saved playback settings.

#### Editing multiple trigger cues

In **Tools → Sony Gamepad Tester → Advanced → Feedback**, click a numbered L2 or R2 block to select one cue. Both halves of a split response share a number and count once. **Ctrl-click** toggles a cue. **Shift-click** selects all starts between the anchor and the clicked cue on both tracks, including simultaneous starts. **Ctrl+Shift-click** adds that range. **Shift+drag** still selects a loop.

Selected blocks have white outlines. The **Trigger cues** panel shows the active cue number. Drag any selected body or change **Cue N start (s)** to move the group without changing the gaps. The grabbed start snaps to the grid and the group stops when a start reaches 0 or 60 seconds. Dragging an edge trims every selected cue by the same amount. Each opposite edge stays fixed.

**Duration (s)** and **Strength** show **Mixed** when the selected values differ. Enter a value to set it on the whole group. A duration of zero restores each cue’s own source duration. Use **Only this cue** to change the active cue’s Trigger Effect individually.

| Toolbar action | Shortcut | Result |
| --- | --- | --- |
| **All** / **None** | Ctrl+A / Esc | Select all trigger cues or clear the selection. |
| **Earlier** / **Later** | Left / Right | Move by one snap step, or 1 ms when snapping is off. |
| **Copy** | Ctrl+C | Keep the selected Trigger Effect references, relative timing, duration overrides, strengths, names and colors in the tester. |
| **Paste** | Ctrl+V | Place the earliest copied start at the playhead. Scrub on the ruler or an audio lane first. |
| **Duplicate** | Ctrl+D | Start the copies at the latest selected end. The clipboard stays unchanged. |
| **Remove** | Delete | Delete selected additional cues. Cue 1 is required. Ctrl-click it to exclude it from the selection first. |

Click the timeline or a selection command to focus shortcuts. Text and number fields keep their normal editing keys. The cue clipboard lasts until you copy again or close the tester. You can paste into another Feedback draft, including an empty one. Choose a haptic source there before saving.

Paste and Duplicate select the new cues. If any new start exceeds 60 seconds or the edit would overlap cues on the same trigger, the whole group edit is rejected. **Save** and **Save As…** persist the edited cues. The selection, clipboard and preview range stay in the tester.

To try it with the example above, stop playback, click the ruler and press **Ctrl+A**, then **Ctrl+D**. The original pair starts at `0.000` and `0.300` s. The new pair starts at `0.400` and `0.700` s. With **Snap** set to **25 ms**, press **Right** once to move the copies to `0.425` and `0.725` s. Press **Delete** to remove just the copies.

#### Organizing trigger cues

Open **Tools → Sony Gamepad Tester → Advanced → Feedback → Trigger cues**. Click a name to select the cue. **Ctrl-click** toggles individual rows. **Shift-click** selects consecutive rows in the list, while **Shift-click** on the timeline selects a range by start time.

| Action | Controls |
| --- | --- |
| Rename | Double-click the name, or select one cue and press **F2**. Enter a single line of text. Press **Enter** to accept or **Esc** to cancel. The timeline shows the name beside the cue number when space permits. |
| Reorder | Drag the dotted handle above or below another row. The blue line marks the insertion point. Selected cues move together in list order. Drag a timeline block to change its start time instead. |
| Color | Click the swatch to color one cue or the selected group. A custom color follows both halves of a split response. **Automatic** restores blue for L2 and orange for R2. |
| Lock | Click a padlock to protect one cue. **Ctrl+L** locks the selection. If all selected cues are locked, **Ctrl+L** unlocks them together. |

Locked cues can be previewed, selected and copied. Their source, timing, strength, mute, solo, name and color are protected. Unlock or deselect it before editing or removing a group. A drop that would shift a locked row is blocked. **+ Cue**, **Duplicate** and **Paste** keep names, colors, mute and solo settings and create unlocked copies.

Try naming the split response **Impact** and the R2 cue **Pulse**. Drag **Pulse** above **Impact**. **Pulse** is now cue 1 and still starts at 0.300 s. The first slot remains required. Use **Undo** to reverse the move or **Save** and **Reload** to check the new order. Renaming, coloring, locking or reordering cues adds one history entry per change and keeps playback running.

#### Mixing and previewing trigger cues

Open **Tools → Sony Gamepad Tester → Advanced → Feedback → Trigger cues**. The controls beside each start time act on that row. With multiple rows selected, **M** and **S** on any selected row affect the group. If the selected switches differ, the first click turns them all on. Click a cue name or the timeline to use shortcuts.

| Control | Shortcut | Result |
| --- | --- | --- |
| **M** | M | Mute or unmute the response without changing its strength. |
| **S** | S | Solo one or more cues. Other trigger cues turn gray. A muted solo still excludes non-soloed cues. |
| Green play button | Space | Play the row once, starting immediately. Space uses the active cue. Click the red stop button or press Space again to stop. |

**Save** or **Save As…** stores mute, solo and strength for the next **Play Feedback** call. These controls affect both sides of a split cue together. Grips and speaker follow their own settings.

**Individual preview** is temporary. Stop the sequence first. Leave **Controller** unchecked for visual playback or check it to send the response to the selected controller. Preview plays only the chosen trigger response, even when locked, muted or excluded by solo. It skips the start delay, grip, speaker and loop. The cue duration, strength and **Triggers** level still apply. Use **Pause**, **Resume** or **Stop** as usual. The edit cursor, selection, loop and history stay intact.

Try soloing **Impact** and muting **Pulse**. Play the sequence to check the split impact with the original audio. Stop, then click the green play button on **Pulse** to check the right trigger by itself. Save and reload to verify both switches.

#### Live trigger adjustments

In **Tools → Sony Gamepad Tester → Advanced → Feedback**, play the sequence or click **Play Loop**. These controls work during visual and controller playback. The playhead keeps moving and the grips and speaker keep their positions.

- Drag or type in the number immediately left of **M** to set cue strength from 0 to 1. Editing a selected row sets the same value on all selected cues. Editing another row affects only that cue and preserves the selection. The **Strength** field below the list also edits the selection.
- Press **M** or **S** with the timeline focused, or click the row switches. Unmuting partway through a cue plays only its remaining time. Later cues keep their scheduled starts. Both triggers of a split cue change together.
- **Playback levels → Triggers** multiplies all cue strengths. At zero the blocks remain selectable. Raise the level to bring back the current response. During individual preview both strength controls work and the audition continues to ignore mute and solo.
- While paused, make changes and check the response plots. The controller stays silent until **Resume**. A running loop can continue in silence. A single pass keeps its end time when muted and can extend to include a newly enabled cue.

Clear mute and solo on **Impact** and **Pulse**, then loop from `0.050` to `0.375` s. Solo **Impact**, lower its row to `0.65`, then set **Triggers** to `0.85`. With Soft on L2 and Rifle on R2, the plots show 2/8 and 4/8 during the impact. Clear solo to bring the later R2 pulse back while the audio continues.

A drag creates one history entry. **Undo** and **Redo** stop the preview. A locked row blocks edits to its group. If enabling a cue would overlap another response on the same side, or a required trigger is busy, the tester keeps the previous settings and history.

#### Undo and redo in Feedback

Use **Undo**, **Redo** and **History** in the selection toolbar. Click a cue or the ruler to focus the timeline. Text and number fields keep their own shortcuts.

| Action | Shortcut | Effect |
| --- | --- | --- |
| **Undo** | Ctrl+Z | Restore the draft, selection, active cue and playhead from before the edit. |
| **Redo** | Ctrl+Y or Ctrl+Shift+Z | Reapply the next edit with its resulting selection and playhead. |
| **History** | Ctrl+H | Open the list, newest first. Pick any retained state to jump there. A dot marks the current state. |

In the example above, **Undo** brings the two deleted copies back at `0.425` and `0.725` s. Undo again to reverse the nudge. **History 1/4** means one edit is applied and three are available to redo. Returning to a different state stops visual and controller playback, including paused loops.

- Feedback retains 32 edits independently of Live Mixer. A group command, cue drag, trim, slider adjustment or loop boundary drag counts as one edit. Changes to source references, audio start and playback levels are included.
- Selection, copying, scrubbing, zoom, snapping and playback leave history alone. A new change replaces the redo branch. Rejected drops and gestures that finish at the original values keep it.
- **Save** and **Save As…** keep history. Undo after saving changes the working draft. Save again to update the asset. Loop boundaries stay local to the tester. Loading a different Feedback asset, **Reload**, **Reset** or closing the tester starts fresh.

### Grip Haptics

Open **Tools → Sony Gamepad Tester → Advanced → Grip Haptics**. You can edit, view and save effects without hardware or launch flags.

1. Choose one of eight presets, **Custom Pulse** or **WAV → Import Grip WAV…**. For a pulse, adjust frequency, duration and decay. For Explosion, Rain, Wind or Surface Friction, change **Seed** for a repeatable variation. **Strength** and **Pan** affect all three modes. For matching speaker and vibration files, choose [**Import Pair…**](#wav-import). Use **Trim WAV** for an excerpt.
2. Optionally select **Controller Speaker → Import Speaker WAV…** and adjust **Volume**. Compare the left, right and speaker traces on the same timeline. Shading shows each embedded loop range. The graph shows the signals before transport conversion and extends the shorter trace with silence. Edits rebuild the samples and cache up to 512 minimum/maximum pairs per channel.
3. For playback, launch with `-SonyPadEnableHaptics`, select a DualSense or DualSense Edge with a working waveform route and stop any rumble test. Start at low levels. Try **Play Grips Once** and **Play Speaker** separately, then **Play Both** for a [synchronized one-shot](Architecture.md#synchronized-speaker-and-grip-playback). **Loop Both** starts the tracks together and repeats each shaded range or the full track if unmarked. **Loop Grips** repeats just the grips. **Stop Grips** and **Stop Speaker** work independently. Editing settings or leaving this workspace stops the effect preview.
4. Choose **Save As…** to create a new [Sony Haptic Effect](Architecture.md#reusable-sony-haptic-effects) in project Content. Pick an existing effect to edit a working copy. **Save** applies the changes as an undoable edit and requests checkout and save for that package only. A cancelled disk save can leave the package dirty in the Editor.
5. **Reload** reads the selected asset's current settings. With no selection, **Reset** restores the default draft. The tester asks before discarding edits when you switch assets, reload, reset or close the tab. If the selected asset changes elsewhere in the Editor, **Save** is blocked. Reload it or use **Save As…** to keep both versions.

### Live Mixer

Open **Tools → Sony Gamepad Tester → Advanced → Live Mixer**. The default **Visual Only** mode works without a controller or launch flags. It uses the [runtime grip mixer](Architecture.md#looping-and-mixing-grip-layers) and sends no sound or vibration.

1. Choose **Load Wind + Heavy Hit** in an empty mixer, then **Play All**. Wind loops at strength 0.25. Heavy Hit plays once at strength 0.5 and priority 1. Click **Play** on Heavy Hit again. Wind briefly shows **Ducked** and recovers without restarting.
2. Add layers with **Add Preset**, **Add Draft** or the **Add Effect** picker. **Grip Haptics → Add to Mixer** also copies the current draft, including unsaved custom pulses and imported grip WAVs. Adding a row leaves it stopped. Each row is a snapshot of the grips. Its speaker track and source asset stay unchanged. To load both tracks together, **Import Pair…** adds a grip row and replaces the shared speaker. Both start at zero with looping and mute off. Speaker volume stays the same. One **Undo** restores both tracks.
3. Adjust **Strength** (0–1) and **Pan** (−1 left to +1 right) with sliders or numeric fields. They start at the authored values and set absolute levels. **Mute** silences a layer while its playhead advances. **Solo** isolates one or more layers, with mute still taking precedence. These changes ramp over 25 ms. Higher **Priority** softens lower priorities during vibration. Uncheck **Loop** to finish the current pass.
4. Under **Controller Speaker**, choose **Import WAV → Speaker…** for a [local WAV](#wav-import) or **Use Draft** to copy the speaker clip, loop markers and volume from **Grip Haptics**. **Add Draft** and **Add Effect** leave this shared cue in place. **Play All** schedules every grip row and the enabled speaker on one [timeline](#sequencing-a-mix). **Restart All** returns to frame zero.
5. Adjust speaker **Volume** (0–1), **Loop** and **Mute** while listening. Level changes ramp over 25 ms. A running muted cue keeps its position. A cue already muted or at zero volume on start is skipped. Use **Restart All** to bring it in from the beginning. **Solo** temporarily silences the grips during speaker playback and resets when the cue ends. **Stop Speaker** leaves the grip mix running. **Remove** clears the cue.
6. **Play** or **Restart** on a grip row triggers just that layer. **Stop** and **Remove** affect that row. **Stop Mix** ends both outputs. Unlock all grips to use **Clear Layers**. It keeps the speaker and selected asset. **New** clears the entire working copy.
7. To test hardware, launch with `-SonyPadEnableHaptics`, select a DualSense or DualSense Edge and stop any conflicting tests. Choose **Controller** and press **Play All** at low levels. An enabled speaker requires a [synchronized route](WindowsBackend.md#synchronized-playback) and an empty headset jack. Mute the cue to test grips alone. Losing the speaker route releases that output while available grips continue. Changing output, leaving the workspace, hiding the tester, switching controllers, losing focus or entering Play stops the preview.

The graph shows the last 250 ms of the left and right grips after ducking and limiting, plus the speaker after volume adjustment. Each trace has a peak readout. **Last output** retains the trace after playback. In visual mode the Editor advances both tracks using elapsed time between redraws. In controller mode Slate reads the waveform and positions from the transport worker before channel mapping or encoding. Only tester streams allocate the rolling history.

### Scrubbing and resuming a mix

Use the bar under the graph in **Levels** or **Timeline**. The time display shows the playhead and the full timeline span in seconds. An open-ended loop can run beyond that span.

1. Drag the slider, click or drag the **Timeline** ruler, or enter seconds in the orange **Marker (s)** field. This stops any current or paused preview. The graph shows the next 250 ms from the marker. Scrubbing stays silent in both output modes. Dragging a colored lane still edits the clip start.
2. Choose **Play From Here** to start at the orange marker. Completed tracks stay silent. Active tracks continue at their source position and fade level. Later tracks wait for their remaining delay. The button is disabled beyond the last track.
3. Choose **Pause** to freeze the white playheads and release controller output. **Resume** continues the active and waiting tracks from those positions, including any grip row you restarted independently. You can adjust levels or stop individual tracks while paused.
4. Use **Play From Here** again to repeat the passage, or **Play All** / **Restart All** to start at zero. **Stop Mix** cancels resume and keeps the marker. **Clear Layers**, **New** and loading a mix reset it. The marker and pause state belong to the tester and are never saved to a Data Asset.

For the [Wind and Heavy Hit example](#sequencing-a-mix), set the marker to `0.500` s. The impact at `0.750` s should arrive a quarter second after **Play From Here**. Pause before the hit, wait a second and resume. The hit should still wait for the remainder of its delay.

### Zoom, snapping and loop regions

Open **Tools → Sony Gamepad Tester → Advanced → Live Mixer → Timeline**. The toolbar above the ruler controls the view and the blue loop region. The slider under the waveform still scrubs the full mix.

| Control | What it does |
| --- | --- |
| **−** / **+** | Zoom around the orange marker, or the center if the marker is outside the view. **Ctrl+wheel** zooms around the pointer. |
| Slider beside **Fit** | Pan the zoomed view without moving the marker. **Shift+wheel** also pans. **Fit** shows the full mix. |
| **Snap** | Choose **Off** or a grid interval from 1 to 1000 ms. The marker, clip starts and region edges snap to multiples of the interval from time zero. Hold **Alt** to drag freely. Typed times stay exact. |

1. **Shift+drag** the ruler in either direction to select a region. Drag either blue boundary to resize it, or enter **Loop in (s)** and **Out (s)**. Choose at least 1 ms containing part of a grip or enabled speaker clip.
2. Select **Play Loop**. Playback starts at the in point and returns there just before the out point would play. Delayed one-shots, silence, source loops and fades repeat at their original positions. The **Loop** checkbox on a row still controls repetition of that source.
3. Use **Pause** and **Resume** inside a pass. Switch to **Levels** to adjust levels, mute or stop rows. Stop the region before triggering individual rows independently.
4. **Stop Mix** keeps the blue selection. Changing the bounds or pressing **Clear** stops an active region. **Play All** and **Play From Here** still play normally. Loading a mix or clearing the layers resets the region and zoom. The view, snap interval and region are never saved to the Data Asset.

Try the [Wind and Heavy Hit example](#sequencing-a-mix) with **Snap** set to `50 ms`. Select `0.500` to `1.000` s. The hit at `0.750` s should play once per half-second pass, a quarter second after the wrap.

### Organizing grip layers

Open **Tools → Sony Gamepad Tester → Advanced → Live Mixer → Timeline**. Each grip has a dotted drag handle, a color swatch, a name and a padlock. The speaker stays in its own lane.

| Action | How to use it |
| --- | --- |
| Rename | Double-click the name, or select one grip and press **F2**. Press **Enter** to commit or **Esc** to cancel. Names must have visible text on one line. |
| Reorder | Drag the dotted handle to the upper or lower half of a grip row. The blue line shows where it will land. Drag a selected handle to move the selection together in row order. |
| Color | Click the swatch and choose one of eight colors. A selected grip applies the choice to the group. **Automatic** follows the row position. Explicit colors move with the grip. Muted clips turn gray and keep their swatches. |
| Lock | Click the padlock to protect one grip in both **Timeline** and **Levels**. **Ctrl+L** locks the selected grips, or unlocks them if all are locked. |

Reordering leaves start times and active playback alone. Use **Sequence** to lay clips out in the new order. Dragging a clip horizontally still changes its start.

A locked grip can play, stop, be selected and be copied. A group edit that would change a locked grip is blocked as a whole. Deselect or unlock it first. Drops that would shift a locked grip and **Clear Layers** with any locked grip are blocked. Pasted and duplicated rows keep their names and color choices and start unlocked.

All four actions support [undo and redo](#undo-redo-and-edit-history). **Save** or **Save As…** keeps names, order, colors and locks in the mix. On the asset, inspect **Details → Haptics → Layers → [index]** for **Name**, **Layer Color** and **Locked**. Existing mixes start with automatic colors and unlocked grips.

### Editing multiple grip layers

Open **Tools → Sony Gamepad Tester → Advanced → Live Mixer → Timeline**. Click a grip name to select just that row. **Ctrl-click** a name or clip to toggle it, **Shift-click** to select a range, or **Ctrl+Shift-click** to add a range. Selected grips have blue names and white clip outlines. The speaker stays independent.

Drag any selected clip or edit its **Start** to move the group together. Snapping affects the grabbed clip. The group stops when a start reaches 0 or 60 seconds, preserving the gaps between starts. Editing **Length**, **Fade in**, **Fade out** or **Loop** on a selected row sets that value on every selected grip. The toolbar’s **Mute**, **Solo** and **Loop** boxes show a dash when values differ.

| Action | Timeline shortcut | Result |
| --- | --- | --- |
| **All** / **None** | Ctrl+A / Esc | Select every grip or clear the selection. |
| **Earlier** / **Later** | Left / Right | Move by one snap interval, or 1 ms with snapping off. |
| **Copy** | Ctrl+C | Keep a copy of the selected grips, including preset settings, custom pulses and embedded WAV samples. |
| **Paste** | Ctrl+V | Place the earliest copied start at the orange marker. |
| **Duplicate** | Ctrl+D | Repeat the selection after its latest end. An open loop counts as one pass. The clipboard stays unchanged. |
| **Remove** | Delete | Stop and remove the selected grips from the working copy. |

Click a grip name, clip or ruler to focus the timeline. Text and number fields keep their normal shortcuts. The clipboard lasts until you close the tester or copy again, so you can paste into another mix in the same tester.

Paste and Duplicate preserve row order and relative start times. Both select the new rows and leave them stopped. If the whole group would exceed eight grips or any new start would exceed 60 seconds, no rows are added. Hover over a disabled action to see why. Use **Save** or **Save As…** to keep the edited layers. Selection and clipboard contents stay in the tester.

### Undo, redo and edit history

In **Tools → Sony Gamepad Tester → Advanced → Live Mixer**, use **Undo**, **Redo** or **History** beside **New** in either view. Click a grip name, clip or ruler in **Timeline** to use these shortcuts. Text and number fields keep their own editing shortcuts.

| Action | Timeline shortcut | Result |
| --- | --- | --- |
| **Undo** | Ctrl+Z | Restore the state before the last edit, including the grip selection. |
| **Redo** | Ctrl+Y or Ctrl+Shift+Z | Reapply the next edit. |
| **History** | Ctrl+H | Jump to any retained state. The menu lists the newest edit first and marks the current state. |

For example, select two grips, drag them together, then press **Ctrl+D**. Undo once to remove the copies and again to return both original grips to their previous starts. **History 4/5** means the first four edits are applied and one is available to redo. Making a new edit at that point replaces the redo step.

- The tester keeps the last 32 edits. A continuous drag, including a slider or loop boundary, counts as one edit. Adding, removing, clearing, pasting, duplicating, arranging and changing grip or speaker settings also count.
- Restoring a step stops the grip and speaker preview. Press **Play All** or **Play From Here** when ready to audition. Selecting, copying, scrubbing, zooming and playing leave the history alone. Loop boundaries are undoable and stay outside the asset.
- **Save** and **Save As…** keep the history. Undoing a saved change updates the working copy and displays **Unsaved**. Save again to apply it to the asset. **New**, a successful load or reload, and closing the tester discard the current history.

### Sequencing a mix

Select **Tools → Sony Gamepad Tester → Advanced → Live Mixer → Timeline**. **Levels** and **Timeline** edit the same working copy. Switching views keeps playback running.

1. Load **Wind + Heavy Hit** in an empty mixer. In **Timeline**, set Wind **Length** to `2`, **Fade in** to `0.25`, and **Fade out** to `0.50`. Keep **Loop** checked. Set Heavy Hit **Start** to `0.75`. Press **Play All**. The impact arrives three quarters of a second into the wind. The wind repeats without a second attack and fades over its final half second.
2. Drag a colored clip or click an empty part of its lane to change its start. For precise edits, type seconds in the numeric fields. The line inside the clip shows its fades. Small marks indicate loop boundaries and ∞ marks an open-ended loop. White playheads show elapsed time, including the countdown to a delayed start.
3. **Sequence** places grips end to end in row order. It counts an unbounded loop as one pass for spacing, so the loop keeps playing under later rows. **Align** gives the grips a common start. With two or more grips selected, both commands act on those grips from their earliest start. Otherwise they use all grips from zero. Both stop the preview and preserve the speaker start, durations and fades.
4. Add a speaker WAV to show its lane. Move it to `0.75` to match the impact or earlier to lead it. Click **Restart All** to replay from zero. **Play** on a single row in **Levels** uses its delay relative to that click.
5. Change fades or length during playback to adjust the active track. Shortening a track past its current position ends it. Moving a waiting clip updates its start, with a start in the past triggering at the next pull. Moving a clip that has begun takes effect on its next play. Finished tracks stay finished.

| Timeline field | Asset property | Behavior |
| --- | --- | --- |
| **Start (s)** | **Start Delay Seconds** | 0–60 seconds of silence before the first sample. The delay runs once. |
| **Length (s)** | **Duration Seconds** | 0–60 seconds after the start. Zero plays a full one-shot or loops indefinitely. A positive length can trim a one-shot or end a loop mid-pass. It never stretches the source. |
| **Fade in (s)** | **Fade In Seconds** | 0–5 seconds from the first sample. |
| **Fade out (s)** | **Fade Out Seconds** | 0–5 seconds leading up to the clip end or timed cutoff. An open-ended loop needs a length or **Loop** turned off to reach an end. |

All four fields default to zero. Find them under **Details → Haptics → Layers → [index] → Timing** or **Details → Haptics → Speaker → Timing** on the Sony Haptic Mix Data Asset. **Stop Mix** cancels the preview immediately, including queued clips.

### Saving and loading mixes

1. In **Live Mixer**, assemble one to eight layers and choose **Save As…** beside **Sony Haptic Mix**. Choose a new name and project Content folder. To start with an empty mix, open **Content Browser → Add → Input**, choose **Sony Haptic Mix** in the **Sony Gamepad** section and populate it in the tester.
2. Load a saved configuration with the top **Sony Haptic Mix** picker. The lower **Add Effect** picker adds one Sony Haptic Effect to the current mix. Loading validates all rows and the speaker, then leaves playback idle. Inspect **Details → Haptics → Layers** and **Details → Haptics → Speaker** on the asset.
3. Edits affect a working copy. **Save** applies one Unreal Editor transaction to the asset and requests checkout and save for the selected package only. A cancelled disk save can leave the package dirty. The [draft history](#undo-redo-and-edit-history) remains available after saving. **Reload** reads the current asset. If another editor changed it, the tester blocks an overwrite. Reload or use **Save As…** to keep both versions. **New** starts an unlinked blank mix. The tester prompts before discarding unsaved changes on reload, replacement or close.

The asset stores row order, names, strength, pan, loop, priority, mute and solo. Each grip row and the speaker store their own delay, duration, fades and embedded WAV loop markers. Presets keep their seed, pulses keep frequency, duration and decay, and imported grip WAVs keep their converted stereo samples. The optional speaker track keeps its filename, 48 kHz mono samples, volume, loop and mute settings. Source asset references, playheads, speaker solo and device choice stay out of the asset. The saved mix works without the original WAVs. Use [Play Synchronized Mix](Architecture.md#playing-a-synchronized-haptic-mix) for both outputs or [Play Haptic Mix](Architecture.md#playing-a-saved-haptic-mix-in-blueprint) for grips only.

### WAV import

**Import Pair…** in **Grip Haptics** or **Live Mixer** accepts either `Name_SE.wav` (speaker) or `Name_Vibration.wav` (grips) and finds the other file in the same folder. Both files must decode successfully before the working copy changes. The tester reports differences in duration or loop points. The files keep their original timing, so different loop periods can drift apart. Use matching loop points for repeated impacts.

**Trim WAV** in **Grip Haptics** and **Import WAV** under the mixer's **Controller Speaker** open the range controls. Set **Start (s)** and **Length (s)**, then choose **Pair…**, **Speaker…** or, in Grip Haptics, **Grips…**. Zero length keeps the rest of the file. A pair uses the same time range for both files. The start must fall inside both tracks. If one ends earlier, the tester keeps its available samples without stretching them. Reopening the menu resets the range. Trimming affects only the imported copy.

Each input file can be up to 64 MiB. Each imported track can be up to 60 seconds, including silence. Use a shorter excerpt for longer files. Supported formats include 8/16/24/32-bit PCM and 32-bit IEEE float at 3–192 kHz. Float samples must be finite and within −1 to +1. **Remove** clears a track. Removing the active grip WAV restores preset mode.

The importer accepts a RIFF size four bytes too large only for a standard two-chunk 48 kHz stereo PCM16 file with a 16-byte format chunk and complete audio data ending at EOF. It reports this recovery and leaves the file untouched. Other RIFF size mismatches and truncated audio fail import.

The first complete forward loop in a WAV `smpl` chunk sets the shaded range. Import rebases the start and inclusive last sample to the excerpt and converts them to 48 kHz frame boundaries. The tester reports unsupported, incomplete or out-of-range markers and ignores them. **Loop** controls repetition even when the WAV specifies a repeat count. The intro plays once, then the marked range repeats. One-shots include the tail. Timeline repeat ticks follow the embedded range, and **Play Loop** can still repeat a separate selection across the mix.

| Input layout | Import Grip WAV | Import Speaker WAV |
| --- | --- | --- |
| Mono | Duplicate to both grips | Use the mono channel |
| Stereo | Left and right | Average left and right |
| Quad | Channels 3 and 4 | Average channels 1 and 2 |
| 5.1 | Channels 5 and 6 | Average channels 1 and 2 |

Channels are numbered from 1. For surround files, use front L/R first and rear or side L/R last. The center and LFE channels of 5.1 files are ignored. For a single file containing both parts, select it once in each picker. For separate exports, use the same start time. Import preserves leading silence and converts the selected channels to 48 kHz. **Save As…** embeds the tracks in the effect or mix asset. To pick up an external WAV edit, import that file again. **Reload** reads the current Data Asset.

## Automated Tests

The Editor tests use `EditorContext | EngineFilter`. `Gameplay.HidPlayer` runs in a standalone game with `ClientContext | EngineFilter`.

| Test Name | File | Coverage |
| --- | --- | --- |
| `SonyGamepadFeatures.EnhancedInput.MappingLifecycle` | `SonyPadEnhancedInputTests.cpp` | Key metadata, mapping-context filtering, `(0,0)` digital touch, `Axis2D` swizzle assembly, context add/remove release, within-frame short press/release. |
| `SonyGamepadFeatures.EnhancedInput.HidControls` | `SonyPadEnhancedInputTests.cpp` | Standard gamepad buttons, raw analog values, mapped dead zones, held input, short taps and neutralization. |
| `SonyGamepadFeatures.Gameplay.HidPlayer` | `SonyPadEnhancedInputTests.cpp` | Opt-in check of a single active HID device, focused Enhanced Input player and force-feedback route in a running game. |
| `SonyGamepadFeatures.Motion.TimestampIntegration` | `SonyPadStateTests.cpp` | Frame-rate independence (30/60/120 Hz), yaw/pitch/roll signs, 3D orientation integration, `ResetOrientation` vs `Recenter`, tilt correction (with shock rejection) & deadband toggle, duplicate timestamps, `>100 ms` gaps, staleness clear. |
| `SonyGamepadFeatures.Motion.SplitSensors` | `SonyPadStateTests.cpp` | Tilt correction with independent sensor clocks and rates, duplicate and missing accelerometer samples, and gaps. |
| `SonyGamepadFeatures.Touch.ContactLifetime` | `SonyPadStateTests.cpp` | Slot stability across ID reordering, duplicate-ID rejection, partial lift, multi-touch swipe disqualification, tap/swipe pulses, physical aspect-ratio swipe normalization, discontinuity cancel. |
| `SonyGamepadFeatures.Output.Ownership` | `SonyPadStateTests.cpp` | Capability gating, lease coalescing, priority preemption, owner-scoped stop, expiry, weapon clamping, `DeviceError`, GC owner cleanup, atomic dual-trigger `ApplyTriggers`. |
| `SonyGamepadFeatures.Triggers.Presets` | `SonyPadTriggerTests.cpp` | All twelve responses, original tester values, strength scaling and invalid input. |
| `SonyGamepadFeatures.Triggers.EffectAsset` | `SonyPadTriggerTests.cpp` | Mirrored and split responses, custom mode validation, serialization and unused profiles. |
| `SonyGamepadFeatures.Triggers.Blueprint` | `SonyPadTriggerTests.cpp` | Blueprint exposure, default owner, side labels, invalid arguments and silent playback. |
| `SonyGamepadFeatures.Triggers.Routing` | `SonyPadStateTests.cpp` | Per-side ownership, paired submission and reset, failed writes, priority, refresh and expiry. |
| `SonyGamepadFeatures.Feedback.Asset` | `SonyPadFeedbackAssetTests.cpp` | Standard factory, reference serialization without copied PCM, source validation and levels. |
| `SonyGamepadFeatures.Feedback.Blueprint` | `SonyPadFeedbackAssetTests.cpp` | Node exposure, default owner, silent requests and invalid inputs. |
| `SonyGamepadFeatures.Feedback.Routing` | `SonyPadStateTests.cpp` | Capability and priority checks, rollback, independent expiry, stale handles and scoped stop. |
| `SonyGamepadFeatures.Feedback.Mix` | `SonyPadStateTests.cpp` | Delayed and looping audio, solo selection, channel mutes, shared start and fade. |
| `SonyGamepadFeatures.Feedback.Preview` | `SonyPadInspectorTests.cpp` | Simulated controller preview, concurrent light, delayed start, paused seek, resume and focus loss. |
| `SonyGamepadFeatures.Feedback.Draft` | `SonyPadFeedbackAssetTests.cpp` | Offline plots, level and pan adjustments, isolated edits, conflicts, reload and reset. |
| `SonyGamepadFeatures.Feedback.Sequence` | `SonyPadStateTests.cpp` | Independent lanes, pending ownership, gaps, priority takeover, delayed failure and cancellation. |
| `SonyGamepadFeatures.Feedback.Transport` | `SonyPadStateTests.cpp` | Sample offsets, embedded loop seeking, live levels, failed pause and seek, busy resume and handle lifetime. |
| `SonyGamepadFeatures.Feedback.TimelineDraft` | `SonyPadFeedbackAssetTests.cpp` | Additive audio delays, cue editing, overlap rejection, duration, visual playback, paused scrub and reload. |
| `SonyGamepadFeatures.Feedback.ZoomAndSnap` | `SonyPadFeedbackTimelineTests.cpp` | Pointer zoom, pan, absolute time grid, Alt bypass, exact endpoints and reset. |
| `SonyGamepadFeatures.Feedback.CueDrag` | `SonyPadFeedbackTimelineTests.cpp` | Selection, split cue movement, both trim edges, overlap rejection, capture loss and saving. |
| `SonyGamepadFeatures.Feedback.CueSelection` | `SonyPadFeedbackTimelineTests.cpp` | Ctrl toggles, chronological ranges, additive selection, Shift-drag loops and empty selection. |
| `SonyGamepadFeatures.Feedback.GroupDrag` | `SonyPadFeedbackTimelineTests.cpp` | Move and trim split and single cues, snap the grabbed start, clamp at zero and reject a conflict on either side. |
| `SonyGamepadFeatures.Feedback.GroupFields` | `SonyPadFeedbackTimelineTests.cpp` | Mixed values, shared overrides, relative start movement, playback preservation on rejection and precise nudges. |
| `SonyGamepadFeatures.Feedback.CueClipboard` | `SonyPadFeedbackTimelineTests.cpp` | Copy across assets, paste into an empty draft, preserve source references and authored order, remove a group. |
| `SonyGamepadFeatures.Feedback.CueDuplicate` | `SonyPadFeedbackTimelineTests.cpp` | Repeat placement, clipboard independence, required first cue, save and reload, and late-start rejection. |
| `SonyGamepadFeatures.Feedback.HistoryCues` | `SonyPadFeedbackHistoryTests.cpp` | Undo and redo groups, restore active cue, range anchor and playhead, jump between states and paste into a new draft. |
| `SonyGamepadFeatures.Feedback.HistoryDrag` | `SonyPadFeedbackTimelineTests.cpp` | One undo step per group drop, trimming, blocked undo during capture and branching after loop selection. |
| `SonyGamepadFeatures.Feedback.HistoryGestures` | `SonyPadFeedbackHistoryTests.cpp` | Coalesced spins and sliders, no-op gestures, rejected overlaps, branching and repairing invalid timing. |
| `SonyGamepadFeatures.Feedback.HistoryLoop` | `SonyPadFeedbackHistoryTests.cpp` | Restore loop endpoints, stop paused playback and include automatic range clamping in the same edit. |
| `SonyGamepadFeatures.Feedback.HistorySources` | `SonyPadFeedbackHistoryTests.cpp` | Retain source references through garbage collection, preserve saved baselines and detect external changes. |
| `SonyGamepadFeatures.Feedback.HistoryLimit` | `SonyPadFeedbackHistoryTests.cpp` | Retain the latest 32 edits and reset both undo and redo on a new draft. |
| `SonyGamepadFeatures.Feedback.CueStyle` | `SonyPadFeedbackOrganizationTests.cpp` | Names, colors, single-step group coloring, serialization and conflict detection. |
| `SonyGamepadFeatures.Feedback.CueLocks` | `SonyPadFeedbackOrganizationTests.cpp` | Locking mixed selections, blocking edits and creating unlocked copies. |
| `SonyGamepadFeatures.Feedback.CueReorder` | `SonyPadFeedbackOrganizationTests.cpp` | Move disjoint groups through the first slot and preserve split lanes, selection, preview, history and saved order. |
| `SonyGamepadFeatures.Feedback.CueDrop` | `SonyPadFeedbackOrganizationTests.cpp` | Slate insertion above and below a target, stale drags and locked rows. |
| `SonyGamepadFeatures.Feedback.LockedCueDrag` | `SonyPadFeedbackTimelineTests.cpp` | Block moving and trimming a mixed selection while preserving click selection and seeking. |
| `SonyGamepadFeatures.Feedback.CueRouting` | `SonyPadStateTests.cpp` | Gameplay routing, trigger leases, silent output, overlap validation and independent audio. |
| `SonyGamepadFeatures.Feedback.CuePreviewDevice` | `SonyPadInspectorTests.cpp` | Simulated controller preview without audio, conflicts, pause, resume, scoped stop and suspension. |
| `SonyGamepadFeatures.Feedback.CueMixing` | `SonyPadFeedbackTimelineTests.cpp` | Group switching, locks, history, reorder, serialization and copying between assets. |
| `SonyGamepadFeatures.Feedback.MutedEditing` | `SonyPadFeedbackTimelineTests.cpp` | Muted hit testing, append time, silent loop tails and rejection of overlapping responses. |
| `SonyGamepadFeatures.Feedback.SingleCuePreview` | `SonyPadFeedbackTimelineTests.cpp` | Immediate split and single responses, strength scaling, preview clocks, incomplete drafts and cursor preservation. |
| `SonyGamepadFeatures.Feedback.LiveLevels` | `SonyPadFeedbackTimelineTests.cpp` | Row and group strengths, solo, pause, unchanged plot and cursor, history and saved settings. |
| `SonyGamepadFeatures.Feedback.LiveSilence` | `SonyPadFeedbackTimelineTests.cpp` | Silent passes and loops, zero-strength blocks, plotting, recovery and individual preview. |
| `SonyGamepadFeatures.Feedback.LiveRollback` | `SonyPadFeedbackTimelineTests.cpp` | Refused updates, locked groups and overlaps leave the draft and history unchanged. |
| `SonyGamepadFeatures.Feedback.LiveAudioClock` | `SonyPadInspectorTests.cpp` | Uninterrupted paired audio, trigger changes at the rendered frame, rejected writes and expired responses. |
| `SonyGamepadFeatures.Feedback.LiveController` | `SonyPadInspectorTests.cpp` | Trigger-only transport, paused updates, silent loops and conflicting trigger owners. |
| `SonyGamepadFeatures.Feedback.LiveDelayedCue` | `SonyPadInspectorTests.cpp` | Single-trigger reset failure, delayed solo, gain changes in a gap and rejoining mid-cue. |
| `SonyGamepadFeatures.Feedback.VisualLoop` | `SonyPadFeedbackTimelineTests.cpp` | Loop bounds, plot window, multiple wraps, pause, seek and ordinary playback. |
| `SonyGamepadFeatures.Feedback.RegionPlayback` | `SonyPadInspectorTests.cpp` | Grip and speaker samples across loop boundaries, trigger gaps and transport. |
| `SonyGamepadFeatures.Feedback.RegionRoutes` | `SonyPadInspectorTests.cpp` | Trigger-only repeats, route selection and cleanup after failure. |
| `SonyGamepadFeatures.Output.HidOwnership` | `SonyPadStateTests.cpp` | Device registration, motor channels, user isolation, deselection, disconnect and renewed handles. |
| `SonyGamepadFeatures.Output.SpeakerArguments` | `SonyPadStateTests.cpp` | Reject empty, non-finite and oversized mono cues. |
| `SonyGamepadFeatures.Haptics.Presets` | `SonyPadGripTests.cpp` | All eight preset lengths, channel balance, strength, endpoint fades, finite levels, seeded variation and the shared impact with distinct tails. |
| `SonyGamepadFeatures.Haptics.Pulse` | `SonyPadGripTests.cpp` | Frequency, stereo order, decay, duration limits, tapered fractional cycles and invalid inputs. |
| `SonyGamepadFeatures.Haptics.Blueprint` | `SonyPadGripTests.cpp` | Callable functions, owner defaults, sample output, invalid arguments and silent playback requests. |
| `SonyGamepadFeatures.Haptics.EffectAsset` | `SonyPadGripTests.cpp` | In-memory serialization, validation, waveform equivalence, playback overrides and invalid asset arguments. |
| `SonyGamepadFeatures.Haptics.WaveAsset` | `SonyPadGripTests.cpp` | Imported stereo and mono serialization, signed balance, gain, validation and grip-only compatibility. |
| `SonyGamepadFeatures.Haptics.WaveLoop` | `SonyPadGripMixerTests.cpp` | Marked intro, repeats and one-shot tail, differing pull sizes, seeking and region playback. |
| `SonyGamepadFeatures.Haptics.SynchronizedRouting` | `SonyPadStateTests.cpp` | Shared route checks, priority checks on both slots, failed submissions, expiry and owner cancellation. |
| `SonyGamepadFeatures.Haptics.LayerPlayback` | `SonyPadGripMixerTests.cpp` | Stereo looping across buffers, independent one-shots, live gains, sample-accurate fades, ownership and stream shutdown. |
| `SonyGamepadFeatures.Haptics.LayerPriority` | `SonyPadGripMixerTests.cpp` | Capacity, oldest lower-priority replacement, linked limiting, ducking, silence and destroyed owners. |
| `SonyGamepadFeatures.Haptics.LayerBlueprint` | `SonyPadGripMixerTests.cpp` | Blueprint pins, default owners, invalid arguments and stale handles. |
| `SonyGamepadFeatures.Haptics.LayerRouting` | `SonyPadStateTests.cpp` | Single transport stream, owner-specific cancellation, priority handoff to and from exclusive playback, route loss and reconnect. |
| `SonyGamepadFeatures.Haptics.MixBlueprint` | `SonyPadGripMixerTests.cpp` | Reflected controls, default owners, invalid settings, muted and silent plays, empty handles. |
| `SonyGamepadFeatures.Haptics.MixRouting` | `SonyPadStateTests.cpp` | Aligned starts, indexed handles, skipped rows, overlapping instances, group updates, independent fades and transport failures. |
| `SonyGamepadFeatures.Haptics.MixTiming` | `SonyPadGripMixerTests.cpp` | Sample-accurate stereo and mono timing, overlapping fades, launch ramps, loop boundaries and timed cutoffs. |
| `SonyGamepadFeatures.Haptics.MixDelay` | `SonyPadGripMixerTests.cpp` | Long silence, updates during a delay, priority isolation and cancellation before the first sample. |
| `SonyGamepadFeatures.Haptics.MixSequence` | `SonyPadStateTests.cpp` | Relative starts on a shared device stream, independent mix handles and stopping a queued row. |
| `SonyGamepadFeatures.Haptics.MixSpeakerRouting` | `SonyPadStateTests.cpp` | Shared start, priority, failed replacement, handle isolation, independent completion, overlays, fades and owner loss. |
| `SonyGamepadFeatures.Haptics.MixCapacity` | `SonyPadStateTests.cpp` | Exclusive lease protection, all-or-nothing priority arbitration, oldest replacement and owner cleanup. |
| `SonyGamepadFeatures.Haptics.Routing` | `SonyPadStateTests.cpp` | Per-user selection, disconnects, simulated grip output, priority, owner-only cancellation and expiry. |
| `SonyGamepadFeatures.Pairing.SequenceAndGeneration` | `SonyPadStateTests.cpp` | Native/Slate timestamp correlation (`±0.15 s`), `3 s` gap reset, unpair flush, monotonic handle `Generation`. |
| `SonyGamepadFeatures.Pairing.FilterOwnership` | `SonyPadStateTests.cpp` | Motion filters survive input gaps and return to defaults when the device changes users. |
| `SonyGamepadFeatures.Pairing.Isolation` | `SonyPadStateTests.cpp` | Generic vs specific label auto-pair rules, multi-pad ambiguity rejection, multi-pad explicit selection, per-user isolation. |
| `SonyGamepadFeatures.Editor.DevicePreview` | `SonyPadInspectorTests.cpp` | Auto-select vs multi-pad selection, motion/touch/click/telemetry preview, motion filter & orientation reset, per-slot stop, atomic dual-trigger test, independent trigger timers and expiry, continuous rumble & looped grip haptics, mutual exclusion, disconnect safety. |
| `SonyGamepadFeatures.Editor.FirstHidBatch` | `SonyPadInspectorTests.cpp` | The first report batch supplies telemetry and the resolution used to classify gestures in that batch. |
| `SonyGamepadFeatures.Editor.SpeakerPreview` | `SonyPadInspectorTests.cpp` | Level, cue length, replay, manual stop, route loss and suspension. |
| `SonyGamepadFeatures.Editor.CombinedPreview` | `SonyPadInspectorTests.cpp` | Overlap, independent expiry and route loss, rumble exclusion and suspension. |
| `SonyGamepadFeatures.Editor.GripEffectPreview` | `SonyPadInspectorTests.cpp` | Stereo sample validation, single-play completion, loop renewal, device errors, rumble exclusion and suspension on a simulated controller. |
| `SonyGamepadFeatures.Editor.MixerDevice` | `SonyPadInspectorTests.cpp` | Shared controller stream, rumble and synchronized playback exclusion, normal drain, device failure, stop and suspension. |
| `SonyGamepadFeatures.Editor.PairedMixerDevice` | `SonyPadInspectorTests.cpp` | Controller route checks, conflicting previews, independent release, headset route loss and suspension. |
| `SonyGamepadFeatures.Editor.PausedMixerDevice` | `SonyPadInspectorTests.cpp` | Offset playback, release and resubmission on a mock controller, sample continuity and speaker-only tails. |
| `SonyGamepadFeatures.Editor.RegionMixerDevice` | `SonyPadInspectorTests.cpp` | Sample alignment across unequal worker pulls, multiple wraps per buffer, fades, silent gaps and paired resume on a mock controller. |
| `SonyGamepadFeatures.Editor.MixerVisual` | `SonyPadMixerPreviewTests.cpp` | Isolated grip snapshots, stereo levels, solo and mute, removing a solo, changing pan, finishing a loop and retaining the graph. |
| `SonyGamepadFeatures.Editor.MixerLayers` | `SonyPadMixerPreviewTests.cpp` | Eight-layer limit, live priority, independent triggering, aligned starts and switching outputs without starting a device. |
| `SonyGamepadFeatures.Editor.HapticDraft` | `SonyPadHapticDraftTests.cpp` | Transient Data Asset creation, isolated edits, waveform peaks, explicit apply, conflicting edits, invalid settings, reload and reset. |
| `SonyGamepadFeatures.Editor.TriggerDraft` | `SonyPadTriggerDraftTests.cpp` | Transient trigger asset creation, preset edits, independent R2 settings, conflicts, reload and reset. |
| `SonyGamepadFeatures.Editor.MixAsset` | `SonyPadHapticMixAssetTests.cpp` | Transient Data Asset factory, in-memory serialization, seeded presets, pulse and WAV snapshots, matching reloaded waveforms, overwrite conflicts and invalid rows. |
| `SonyGamepadFeatures.Editor.MixTimeline` | `SonyPadHapticMixAssetTests.cpp` | Sequencing, alignment, timeline editing, timed loops, asset round trip, dirty state, conflicts and invalid timing. |
| `SonyGamepadFeatures.Editor.MixRuler` | `SonyPadMixerTransportTests.cpp` | Slate ruler and clip clicks, pointer capture, selection and edit isolation. |
| `SonyGamepadFeatures.Editor.MixScrub` | `SonyPadMixerTransportTests.cpp` | Silent scrubbing in either direction, selection bounds, delayed layers, exact end frames, paired fade levels and asset isolation. |
| `SonyGamepadFeatures.Editor.MixPause` | `SonyPadMixerTransportTests.cpp` | Frozen output, independent row restarts, timing edits, resume and cancellation. |
| `SonyGamepadFeatures.Editor.MixLongSeek` | `SonyPadMixerTransportTests.cpp` | Seeking through a continuous loop, late starts, expired cues and a shortened timeline. |
| `SonyGamepadFeatures.Editor.MixZoomSnap` | `SonyPadMixerTransportTests.cpp` | Zoom around the pointer, pan limits, fit, snap coordinates shared by ruler and clip lanes, Alt bypass and edit isolation. |
| `SonyGamepadFeatures.Editor.MixRegion` | `SonyPadMixerTransportTests.cpp` | Clip overlap, exact wraps, pause and resume, speaker-only loops, stop, clear and ordinary playback. |
| `SonyGamepadFeatures.Editor.MixRegionBounds` | `SonyPadMixerTransportTests.cpp` | Region limits, shortened timelines and resetting the view on reload. |
| `SonyGamepadFeatures.Editor.MixSelection` | `SonyPadLayerEditingTests.cpp` | Click, toggle, range selection, off-grid spacing and selection reset on reload. |
| `SonyGamepadFeatures.Editor.MixGroupEdit` | `SonyPadLayerEditingTests.cpp` | Group movement at both limits, timing and flag edits, arrangement, paused playback and group removal. |
| `SonyGamepadFeatures.Editor.MixClipboard` | `SonyPadLayerEditingTests.cpp` | Independent copies of presets, pulses and WAVs, marker placement, paste across mixes and asset round trip. |
| `SonyGamepadFeatures.Editor.MixDuplicate` | `SonyPadLayerEditingTests.cpp` | Repeat placement, clipboard preservation and whole-group rejection at layer and time limits. |
| `SonyGamepadFeatures.Editor.MixGestureHistory` | `SonyPadMixHistoryTests.cpp` | One step per group drag, no-op edits, selection and shared audio buffers. |
| `SonyGamepadFeatures.Editor.MixLayerHistory` | `SonyPadMixHistoryTests.cpp` | History jumps, batch edits, clipboard reuse, paste, duplicate, removal and clearing. |
| `SonyGamepadFeatures.Editor.MixSpeakerHistory` | `SonyPadMixHistoryTests.cpp` | Loop region history, speaker replacement and removal, and stopping a paused synchronized preview. |
| `SonyGamepadFeatures.Editor.MixAssetHistory` | `SonyPadMixHistoryTests.cpp` | Saved row identity, levels, conflict protection and history resets. |
| `SonyGamepadFeatures.Editor.MixHistoryLimit` | `SonyPadMixHistoryTests.cpp` | Retain 32 edits, restore the oldest state and replace future edits after undo. |
| `SonyGamepadFeatures.Editor.MixRowStyle` | `SonyPadLayerOrganizationTests.cpp` | Naming, case-sensitive edits, group color, history, serialized row order, locks and external conflicts. |
| `SonyGamepadFeatures.Editor.MixLayerLock` | `SonyPadLayerOrganizationTests.cpp` | Selection without dragging, locked groups, removal, clear, lock toggles and independent copies. |
| `SonyGamepadFeatures.Editor.MixLayerOrder` | `SonyPadLayerOrganizationTests.cpp` | Stable group order, active playback handles, paused moves, undo, redo and sequencing. |
| `SonyGamepadFeatures.Editor.MixLayerDrop` | `SonyPadLayerOrganizationTests.cpp` | Slate drag detection and insertion above and below a target with NullRHI or unattended offscreen rendering. |
| `SonyGamepadFeatures.Editor.MixSpeaker` | `SonyPadHapticMixAssetTests.cpp` | Speaker copy and serialization, live volume, mute, loop, solo, independent completion, preview history, validation and conflicts. |
| `SonyGamepadFeatures.Editor.WaveImport` | `SonyPadWaveTests.cpp` | PCM and float conversion, 44.1 kHz resampling, mono, stereo, quad and 5.1 mapping, malformed input and track removal. |
| `SonyGamepadFeatures.Editor.WavePair` | `SonyPadWaveTests.cpp` | Pair discovery from either file, failed import preservation, speaker replacement and mixer undo. |
| `SonyGamepadFeatures.Editor.WaveRange` | `SonyPadWaveTests.cpp` | RIFF size compatibility, malformed metadata, marker resampling, trimming and 60-second limit. |
| `SonyGamepadFeatures.Editor.SynchronizedPreview` | `SonyPadInspectorTests.cpp` | Speaker solo, single paired submission, rumble exclusion, per-track stop, expiry and suspension. |
| `SonyGamepadFeatures.Editor.AssetDefinitions` | `SonyPadAssetDefinitionTests.cpp` | All four [asset types](Architecture.md#creating-assets-from-the-input-menu) appear once in the **Sony Gamepad** section of **Input**. Also checks default asset names, class registration, single and multiple selection menus, transient creation, SVG icons and fallback illustrations. |
| `SonyGamepadFeatures.Editor.Thumbnails` | `SonyPadThumbnailTests.cpp` | Play overlays on loaded and unloaded assets, trigger curves and, with rendering, channel peaks, pan, duration labels, mute, cue timing and empty assets. |
| `SonyGamepadFeatures.Editor.ThumbnailReferences` | `SonyPadThumbnailRefreshTests.cpp` | Live tile pixels, primary and additional triggers, grip and mix references, removed links, interactive edits and clean packages. |
| `SonyGamepadFeatures.Editor.ThumbnailRegeneration` | `SonyPadThumbnailRefreshTests.cpp` | Single and mixed selections, duplicate filtering, read-only menus, headless safeguards and staged thumbnail images. |
| `SonyGamepadFeatures.Editor.ThumbnailUnloaded` | `SonyPadThumbnailRefreshTests.cpp` | Opt-in test with saved packages, registry discovery, asynchronous refresh and persistence after explicit save. |
| `SonyGamepadFeatures.Editor.AssetWorkspaces` | `SonyPadAssetDefinitionTests.cpp` | Open all four asset types in one tab, preserve draft edits and history, refresh a clean draft after a Details edit. Requires rendering and no existing tester tab. |
| `SonyGamepadFeatures.Editor.AssetPreview` | `SonyPadQuickPreviewTests.cpp` | Simulated controller dispatch, paired audio, solo and delay, trigger timing, incomplete assets, thumbnail Play/Stop ownership, natural completion and device changes. |
| `SonyGamepadFeatures.Editor.Simple.PresetBrowser` | `SonyPadQuickPreviewTests.cpp` | All grip and trigger guides, translated input labels and preset names, English and localized search, separate adjustments and reset. |
| `SonyGamepadFeatures.Editor.Simple.ControllerPreview` | `SonyPadQuickPreviewTests.cpp` | Simulated controller dispatch, missing routes, focus and play session checks, visual loops, device changes and rejected requests. |
| `SonyGamepadFeatures.Editor.Simple.SavedFeedback` | `SonyPadQuickPreviewTests.cpp` | Synchronized preview from zero, simulated playback clock, preserved timeline cursor, loop range and edit history. |
| `SonyGamepadFeatures.Editor.ToolsMenu` | `SonyPadMenuTests.cpp` | Tab registration and open, layout and close cycle. With rendering, `-SonyPadCapture`, `-SonyPadCaptureEffects` or `-SonyPadCaptureGrips` writes the corresponding `SonyGamepadTester.png`, `SonyGamepadEffects.png` or `SonyGamepadGrips.png` under `Saved/Logs/`. |
| `SonyGamepadFeatures.Windows.VersionFallback` | `SonyGamepadWindowsV4.cpp` | `TryGameInputV4` `E_NOINTERFACE` / v3-only result classification and `FHapticRoute::Valid()` checks. |
| `SonyGamepadFeatures.Windows.Transport` | `SonyPadWindowsIO.cpp` | Synthetic PnP node classification (`Virtual`, `Bluetooth`, `Usb`, `Unknown`), including Bluetooth radio hosted on USB. |
| `SonyGamepadFeatures.Windows.HidInput` | `SonyPadHidTests.cpp` | DS4 & DualSense factory calibration, USB/BT decoding, gyro/accel signs, packed 12-bit touch, clock wrap, BT CRC-32 validation, DS4/DualSense battery/jack/mic-mute & DualSense trigger firmware state decoding. |
| `SonyGamepadFeatures.Windows.HidGamepad` | `SonyPadHidTests.cpp` | USB and Bluetooth sticks, hat, buttons, triggers, motor-only output packets, stop and CRC. |
| `SonyGamepadFeatures.Windows.HidRoutes` | `SonyGamepadWindows.cpp` | Duplicate suppression by path and container, unresolved identities and distinct pads of the same model. |
| `SonyGamepadFeatures.Windows.ControllerGamepad` | `SonyGamepadWindows.cpp` | Opt-in live HID reports and tester state, with optional rumble pulse and stop. |
| `SonyGamepadFeatures.Windows.HidStatusLifetime` | `SonyPadHid.cpp` | Telemetry publication, 150 ms expiry, recovery and preservation of queued input without gameplay polling. |
| `SonyGamepadFeatures.Windows.HidOutput` | `SonyPadHidTests.cpp` | DS4 & DualSense USB/BT RGB packets, BT output CRC-32, DS4 trigger rejection, DualSense single and atomic dual-trigger Off/Feedback/Weapon/Vibration encoding. |
| `SonyGamepadFeatures.Windows.ControllerInput` | `SonyGamepadWindows.cpp` | **Opt-in live hardware test**: verifies motion (`>=10` valid samples), 2-contact touch, and light capability on one real connected pad. |
| `SonyGamepadFeatures.Windows.SpeakerPackets` | `SonyPadHidTests.cpp` | Padded HID buffers, logical lengths, CRC, route controls and Bluetooth audio headers. |
| `SonyGamepadFeatures.Windows.SpeakerStream` | `SonyPadSpeakerTests.cpp` | Resampling, SBC framing, Opus decoding, counters, cancellation, jack gating, send and release failures. |
| `SonyGamepadFeatures.Windows.BluetoothOutputs` | `SonyGamepadWindows.cpp` | Simulated direct HID, opt-in, supported models, report gates, headset, lost write access and rumble arbitration. |
| `SonyGamepadFeatures.Windows.GripPackets` | `SonyPadHidTests.cpp` | Actuator and combined payloads, sequence wrap, CRC, padding and malformed blocks. |
| `SonyGamepadFeatures.Windows.GripConversion` | `SonyPadSpeakerTests.cpp` | Stereo downsampling, anti-aliasing, clipping, partial frames, duration and scheduling deadlines. |
| `SonyGamepadFeatures.Windows.GripStream` | `SonyPadSpeakerTests.cpp` | One-shot and looping waveforms, silent release, independent routing, cancellation and failed writes. |
| `SonyGamepadFeatures.Windows.MixedGripStream` | `SonyPadSpeakerTests.cpp` | Sample comparison with a pre-rendered loop, filter continuity, live layers alongside a speaker cue, fades and silent release. |
| `SonyGamepadFeatures.Windows.UsbGripMix` | `SonyPadWindowsIO.cpp` | Loop and one-shot samples across USB buffers, rear channel assignment and silent front channels. |
| `SonyGamepadFeatures.Windows.UsbSynchronizedMix` | `SonyPadWindowsIO.cpp` | Shared USB frame boundaries, intentional speaker lead, independent end frames, looping and channel isolation. |
| `SonyGamepadFeatures.Windows.CombinedStream` | `SonyPadSpeakerTests.cpp` | Shared counters, independent starts, stops and replacement, headset insertion and stale input. |
| `SonyGamepadFeatures.Windows.SynchronizedStream` | `SonyPadSpeakerTests.cpp` | Paired Bluetooth startup and onset alignment within 1 ms in captured grip samples and decoded Opus packets. |
| `SonyGamepadFeatures.Windows.SynchronizedMix` | `SonyPadSpeakerTests.cpp` | Live grip and decoded Opus onset within 1 ms after a scheduled 20 ms delay, unequal durations, loop release, fade and headset insertion. |
| `SonyGamepadFeatures.Windows.UsbSpeaker` | `SonyPadWindowsIO.cpp` | Mix format validation, front-channel mapping, clipping and grip isolation. |
| `SonyGamepadFeatures.Windows.ControllerSpeaker` | `SonyGamepadWindows.cpp` | Opt-in hardware test for a short cue, worker completion, successful transport and continued HID input. |

### Running Tests

Run the simulated suite headlessly. Supply the host's descriptor as `$Project` and the path to `UnrealEditor-Cmd.exe` as `$EditorCmd`. Hardware checks skip physical I/O unless explicitly enabled.

```powershell
& $EditorCmd $Project -ExecCmds="Automation RunTests SonyGamepadFeatures" -TestExit="Automation Test Queue Empty" -unattended -nopause -nop4 -nosplash -NullRHI -stdout -FullStdOutLogOutput
```

To check editor shutdown after rendering thumbnails, queue `SoftQuit`. Omit `-TestExit` because it forces the process to exit before module cleanup.

```powershell
& $EditorCmd $Project -ExecCmds="Automation RunTests SonyGamepadFeatures.Editor.Thumbnails;SoftQuit" -RenderOffscreen -LogCmds="LogModuleManager Verbose" -unattended -nopause -nop4 -nosplash -stdout -FullStdOutLogOutput
```

Confirm the thumbnail test passes and the process exits with code 0. After `Object subsystem successfully closed`, the log should show `UnloadModule SonyGamepadFeaturesEditor`, then `Returned from UnloadModule.` and eventually `LogExit: Exiting.`

For a language check, add `-culture=ja`, `-culture=ko`, `-culture=zh-Hans` or `-culture=zh-Hant` to the command. The preset browser test compares the Heavy Hit label with its reflected enum and logs the translated touch pad button. The input identifier remains `SonyPad_TouchClick`.

To update a translation, edit the language's `SonyGamepadFeatures.po` under `Content/Localization/SonyGamepadFeatures`. Keep message contexts, format arguments and Blueprint parameter names intact. After building the editor with this plugin enabled, run the following from the plugin root.

```powershell
./Tools/CompileLocalization.ps1 -Project $Project -EditorCmd $EditorCmd
```

The script gathers source text and reflected names and tooltips, imports the four catalogs and rebuilds the English and translated resources. For new or changed strings, compare the exported PO files in the reported intermediate directory with the checked-in catalogs. Commit the updated catalogs, `.locres` files and `.locmeta` together.

Run `SonyGamepadFeatures.Editor.AssetDefinitions` with `-RenderOffscreen -SonyPadCaptureAssets` in place of `-NullRHI` to compare the four menu icons with their fallback illustrations in `Saved/Logs/SonyGamepadAssets.png`. The test creates only transient objects. Use `-SonyPadCaptureAssetMenu` instead of `-SonyPadCaptureAssets` for the asset-specific context actions in `Saved/Logs/SonyGamepadAssetMenu.png`.

Run `SonyGamepadFeatures.Editor.Thumbnails` with `-RenderOffscreen -SonyPadCaptureThumbnails` in place of `-NullRHI` to capture all four native thumbnail widgets in `Saved/Logs/SonyGamepadThumbnails.png`. The test simulates hover on the mix and uses only transient assets. Add `-SonyPadThumbnailSize=96` to check compact tiles.

Run `SonyGamepadFeatures.Editor.Thumbnail` with `-RenderOffscreen -SonyPadTestThumbnailPackages` to include the unloaded-asset test. It mounts a unique directory under Unreal’s automation scratch folder, saves three disposable packages there, unloads the Feedback asset and checks that editing the trigger refreshes it. The test removes its own files after the run.

Run `SonyGamepadFeatures.Editor.ToolsMenu` with `-RenderOffscreen` and one of `-SonyPadCaptureSimple`, `-SonyPadCaptureSimpleTriggers` or `-SonyPadCaptureSimpleFeedback` in place of `-NullRHI`. The test saves the selected view under `Saved/Logs/` as `SonyGamepadSimple.png`, `SonyGamepadSimpleTriggers.png` or `SonyGamepadSimpleFeedback.png`. It checks visual playback, Stop, filtering, silent selection and the handoff to Advanced using temporary drafts.

To preview [adaptive triggers](#adaptive-triggers) without a controller, run `SonyGamepadFeatures.Editor.ToolsMenu` with `-RenderOffscreen -SonyPadCaptureTriggers` in place of `-NullRHI`. The test selects Soft for L2 and Rifle for R2, saves `Saved/Logs/SonyGamepadTriggers.png` and discards the temporary split draft.

Use `-RenderOffscreen -SonyPadCaptureFeedback` with `SonyGamepadFeatures.Editor.ToolsMenu` to write `Saved/Logs/SonyGamepadFeedback.png`. The test loads a split trigger response, a later R2 pulse and a Heavy Hit effect with a synthetic speaker cue delayed by 60 ms. The toolbar shows a 25 ms grid, a 0.050–0.375 s loop, two selected cues and two copied cues. After capture the offscreen test exercises selection, duplication, nudges, deletion, paste into a fresh draft and keyboard focus. The test releases the draft after capture and creates no project assets.

Use `-RenderOffscreen -SonyPadCaptureFeedbackHistory` with the same test to capture `Saved/Logs/SonyGamepadFeedbackHistory.png`. The menu shows the draft at step 1 of 4. Duplication, a 25 ms nudge and removal remain available to redo. These two Feedback captures check the history shortcut, undo, both redo shortcuts and independence from Live Mixer.

Use `-RenderOffscreen -SonyPadCaptureFeedbackCues` with `SonyGamepadFeatures.Editor.ToolsMenu` to capture `Saved/Logs/SonyGamepadFeedbackCues.png`. Check that both **Impact** blocks are purple and the green **Pulse** has a lock icon. After capture the test checks F2, inline text focus, undo, redo, Ctrl+L, blocked edits and duplication.

Use `-RenderOffscreen -SonyPadCaptureFeedbackMix` with the same test to capture `Saved/Logs/SonyGamepadFeedbackMix.png`. Check the blue **S** on **Impact**, the orange **M** on **Pulse** and the gray R2 pulse block. The test then exercises the shortcuts, undo, locked cue preview and focus handling.

Use `-RenderOffscreen -SonyPadCaptureFeedbackLive` with `SonyGamepadFeatures.Editor.ToolsMenu` to save `Saved/Logs/SonyGamepadFeedbackLive.png` during visual playback. **Impact** has strength `0.65` and **Triggers** is `0.85`. The test adjusts the inline field with the arrow key, presses **M** and **S** without moving the playhead, then checks **Undo**.

To inspect the Grip Haptics workspace without a controller, run `SonyGamepadFeatures.Editor.ToolsMenu` with `-RenderOffscreen -SonyPadCaptureGrips` in place of `-NullRHI`. Use `-SonyPadCaptureCue` instead of `-SonyPadCaptureGrips` for a three-track example with shaded loop ranges in `Saved/Logs/SonyGamepadCue.png`. This check imports two in-memory WAVs and discards the draft on close.

To check local exports, set `$WavePairDirectory` to the folder containing the WAV pairs. Run `SonyGamepadFeatures.Editor.WavePair` with `"-SonyPadWaveDir=$WavePairDirectory"`. The test looks for `*_Vibration.wav` files in that folder, imports each pair in memory and logs the results. It requires at least one pair and leaves the supplied files and assets unchanged.

Use `-RenderOffscreen -SonyPadCaptureMixer` with the same test to preview Wind, Heavy Hit, Rain and a synthetic speaker cue in **Visual Only** and capture `Saved/Logs/SonyGamepadMixer.png`. The test leaves any existing user tab alone.

Use `-RenderOffscreen -SonyPadCaptureTimeline` with `SonyGamepadFeatures.Editor.ToolsMenu` to capture the same working mix with delays, timed loops and fades in `Saved/Logs/SonyGamepadTimeline.png`. The orange marker is at `0.450` s and the white playheads are paused at `0.700` s. Heavy Hit and Rain are selected and copied. After the capture, the test checks shortcuts in the temporary timeline and verifies that the tester releases them when focus moves away.

Use `-RenderOffscreen -SonyPadCaptureHistory` to open the History menu on the same timeline and capture `Saved/Logs/SonyGamepadHistory.png`. Step 4 is current. Step 5 moves the group by 1 ms. Both captures exercise Undo, both Redo shortcuts and the focus check after saving the image.

Use `-RenderOffscreen -SonyPadCaptureLayers` with `SonyGamepadFeatures.Editor.ToolsMenu` to capture the [layer controls](#organizing-grip-layers) in `Saved/Logs/SonyGamepadLayers.png`. The blue Wind bed is locked. Rain on glass has moved above Door impact, keeping its purple clip and original start. After the capture, the test checks group locking, blocked deletion and inline renaming on the temporary draft.

Use `-RenderOffscreen -SonyPadCaptureLoop` with the same test to save `Saved/Logs/SonyGamepadLoop.png`. The view is zoomed to 2× with a 50 ms grid. Playback of the 0.600–1.200 s region is paused at 0.750 s after one wrap.

For the direct HID checks, connect a single supported gamepad that GameInput does not claim. The first command captures five seconds of input. Move both sticks, squeeze the triggers and press face buttons. Inspect `buttons`, `peakStick` and `peakTrigger` in the log. The test verifies live reports and accepts an idle pad. Add `-SonyPadRumbleCheck` to request a 350 ms low-intensity pulse at the start. Confirm motor movement by touch.

```powershell
& $EditorCmd $Project -ExecCmds="Automation RunTests SonyGamepadFeatures.Windows.ControllerGamepad" -TestExit="Automation Test Queue Empty" -unattended -UnattendedInput -SonyPadGamepadCheck -RenderOffscreen -nopause -nop4 -nosplash -stdout -FullStdOutLogOutput
```

With the same flags, run `SonyGamepadFeatures.Editor.ToolsMenu` and add `-SonyPadCapture` to verify live Tester readings and rumble availability. For the game, run `SonyGamepadFeatures.Gameplay.HidPlayer` with `-game` on a map with one local Enhanced Input player. Offscreen checks simulate Slate activation only in an unattended process with input enabled.

For the live input check, connect one controller and run with rendering enabled. Swipe the touchpad repeatedly as the test starts so the DS4 sends touch records during the six-second window.

```powershell
& $EditorCmd $Project -ExecCmds="Automation RunTests SonyGamepadFeatures.Windows.ControllerInput" -TestExit="Automation Test Queue Empty" -unattended -UnattendedInput -SonyPadHidCheck -RenderOffscreen -nopause -nop4 -nosplash -stdout -FullStdOutLogOutput
```

For the audible check, connect exactly one supported controller, unplug the headset and listen for a half-second tone at 8% amplitude. A pass confirms transport completion and input continuity. Verify audibility and output isolation by ear.

```powershell
& $EditorCmd $Project -ExecCmds="Automation RunTests SonyGamepadFeatures.Windows.ControllerSpeaker" -TestExit="Automation Test Queue Empty" -unattended -UnattendedInput -SonyPadSpeakerCheck -RenderOffscreen -nopause -nop4 -nosplash -stdout -FullStdOutLogOutput
```

### v3-Only Build Verification

To verify compilation without GameInput v4 headers, set `SONY_GAMEPAD_V3_ONLY=1` (or omit the two pinned headers in `Source/SonyGamepadWindowsV4/ThirdParty/Microsoft.GameInput/4.1.327/`), force UBT to re-evaluate build rules, build the Win64 Editor target, and confirm `SonyGamepadFeatures.Windows.VersionFallback` passes alongside HID fallback on hardware.

## Hardware Qualification & Packaging Checklist

Before shipping changes that touch Windows I/O, HID decoding, or effect scheduling:

- [ ] Test **DS4 rev1 (`05C4`), DS4 rev2 (`09CC`), DualSense (`0CE6`), and DualSense Edge (`0DF2`)** individually over **USB** and **Bluetooth** (including via a USB Bluetooth adapter).
- [ ] Verify flat gravity (`Accel ≈ (0, 0, +9.81) m/s²`), signed yaw/pitch/roll rotations, resting bias convergence, four touch corners, crossing two fingers, and touch click vs UE mappings.
- [ ] Check that one physical press fires one action in play. Confirm that a matching native route retires its HID device, clears held keys and stops its motors. Unplug the pad or lose focus while holding a button and verify a single release.
- [ ] Test two identical pads. Native label ambiguity requires `BeginPairing()`. Direct pads get distinct IDs. Verify that `SelectDevice()` moves feedback to the intended pad without retriggering held inputs.
- [ ] Verify disconnect/reconnect invalidates old handles, focus loss / PIE stop resets active lights/triggers/haptics, and stock GameInput rumble remains unaffected.
- [ ] Test the speaker over Bluetooth on each model and over USB on DS4 rev 2, DualSense and Edge. Verify that DS4 rev 1 on USB shows no speaker route. Check for silence on other controllers, system speakers and grips. Check headset insertion, manual stop, tab changes and disconnect during playback.
- [ ] If testing `-SonyPadEnableHaptics`, verify L/R grip isolation on USB DualSense/Edge with UE's stock GameInput haptic endpoint disabled and confirm silence on system audio devices.
- [ ] Save a low-strength left-only pulse from **Grip Haptics**. Reopen the tester, select the asset and verify the duration and silent right channel. Compare **Play Grips Once** with **Play Grip Effect** at default overrides. Check that editing a looping preview, leaving the workspace and entering Play each stop the loop.
- [ ] Pair a short impact WAV with a matching speaker cue. Check both solo buttons, **Play Both** and **Play Synchronized Effect** on USB and Bluetooth. Verify alignment by touch and ear, including clips of unequal length. Stop each track independently, insert a headset and disconnect during playback. Confirm the speaker stays silent on other devices and grip samples never reach the front channels. Recheck the saved asset in a packaged build with the source files unavailable.
- [ ] In focused gameplay on both transports, compare [Light Hit, Heavy Hit and Metal Tap](Architecture.md#procedural-grip-haptics) at the same low strength. Check the initial tap, the weight of the low tail and the higher ring. Alternate Footstep Pan between −1 and +1 at contact events.
- [ ] With the tester closed, use [Preview on Controller](#content-browser-preview) for all four types. Compare a paired cue and a delayed trigger with tester playback. Stop a looping mix from the notification, then test focus loss and Play. Verify that selecting another device never replays the asset.
- [ ] In [Simple](#simple-mode), select Heavy Hit silently, then play the row once. Check balance and Stop with a looping grip. Try Brake on L2 and Rifle on R2. Play a saved Feedback asset, switch to Advanced during playback and verify that all outputs stop and your edits remain.
- [ ] Run the [split trigger test](#adaptive-triggers) on DualSense or DualSense Edge. Check the two responses, expiry and independent stop. Save and reopen the effect, then compare it with **Play Trigger Effect** in gameplay.
- [ ] Play the [same Feedback asset](#feedback) in the tester and through Blueprint on USB and Bluetooth. Check the delayed R2 pulse, speaker and grip alignment, pause, seek across a gap, resume and cancellation before the next cue.
- [ ] On USB and Bluetooth, [repeat the Feedback range](#editing-the-feedback-timeline) at low levels. Check both triggers at the in point and listen for the delayed speaker on each pass. Pause in the gap, resume, then clear the region. Repeat and switch focus to verify that output stops.
- [ ] On USB and Bluetooth, [adjust the trigger mix](#live-trigger-adjustments) while looping an impact with grips and speaker. Verify that muting, soloing and changing strength leave audio uninterrupted. Pause, change strength, resume and check the new resistance. Repeat with trigger-only output and restore it after a silent pass.
- [ ] Play Wind via **Play Grip Preset** alongside a light or trigger effect from the same owner. **Stop Grip Haptics** should stop only the grips. With a second owner, verify equal priority returns `Busy` for exclusive playback and a higher priority takes over. Check that the first owner cannot stop the new effect.
- [ ] On USB and Bluetooth, run the [wind and impact example](Architecture.md#looping-and-mixing-grip-layers) in focused gameplay. Check repeated impacts over a continuous loop, pan changes, level recovery and fade-out. Use two different owners and verify that stopping one leaves the other playing. Lose focus, switch pads and disconnect. Confirm no layer resumes on its own and old handles cannot change the replacement.
- [ ] In [Live Mixer](#live-mixer), compare the same example in **Visual Only** and **Controller** over USB and Bluetooth. Verify that only controller mode vibrates. Pan Wind left and right while retriggering Heavy Hit, solo and mute rows, then stop only the mix while a light test runs. Confirm that **Stop All Tests**, tab changes, focus loss and Play release the controller.
- [ ] [Scrub the timeline](#scrubbing-and-resuming-a-mix) in **Controller** mode. Check that dragging is silent and **Play From Here** starts both tracks at the marker. Pause during a loop, resume, then pause again and switch controllers. Verify that switching cancels resume.
- [ ] On USB and Bluetooth, [loop a region](#zoom-snapping-and-loop-regions) containing a single hit and a synchronized speaker cue. Verify alignment over several passes, pause in the silent gap, resume and check the next hit. Clear the region and confirm both outputs stop.
- [ ] In **Controller** mode, play a mix with grips and a speaker cue, move a grip and press **Ctrl+Z**. Verify that both outputs stop. Choose another state in [History](#undo-redo-and-edit-history) and verify that playback stays idle until you press **Play All**.
- [ ] Save the [timed Wind and Heavy Hit example](#sequencing-a-mix) with a speaker cue aligned to the impact. Compare the preview against **Play Synchronized Mix** on USB and Bluetooth. Stop before the impact and verify that neither the hit nor the speaker starts. Play through the end and check that the wind fades after two passes.
- [ ] Save a mix containing a WAV, a one-shot and a loop. Reopen the tester and verify the restored settings, then play the asset twice via [Blueprint](Architecture.md#playing-a-saved-haptic-mix-in-blueprint). Fade just the first handle. Check the second continues until stopped and muted rows stay silent.
- [ ] Add a short speaker WAV to a looping grip mix. Save and reload it, then compare **Play All** with [Play Synchronized Mix](Architecture.md#playing-a-synchronized-haptic-mix) on USB and Bluetooth. Check the onset by ear and touch, mute and unmute the running cue, restart one row and insert a headset. Repeat with a looping cue and a short grip hit. Confirm **Stop Haptic Mix** releases the remaining loop and the packaged mix works without the WAV.
- [ ] On Bluetooth DualSense and Edge with `-SonyPadEnableHaptics`, check each grip separately and use **Speaker + Grips** at low levels. Verify the sweep is audible only at the controller speaker, pulses alternate between the grips, either test can stop independently, headset insertion stops only the speaker, and normal rumble works again after **Stop Grips**. Simulated HID tests cannot confirm physical playback.
- [ ] Confirm packaged plugin output contains `LICENSE` and `ThirdPartyLicenses.txt` (configured in `Config/FilterPlugin.ini`) and retains Microsoft's MIT notices in `Source/SonyGamepadWindowsV4/ThirdParty/Microsoft.GameInput/4.1.327/`.
