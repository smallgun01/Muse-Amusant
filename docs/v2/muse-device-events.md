# Device-initiated events to Muse (task 22)

> **READ-ONLY INVESTIGATION (task 22). Owner decisions recorded 2026-12-23: tasks 8, 11 and 12 cancelled.** This page records findings, with the labels as written. The decisions are in `requirements.md` and `tasks.md`, not here (requirement 12.2).

| Item | Value |
|---|---|
| Pinned SDK | upstream `muse-gadget-sdk` at commit `6649734181e019e242607db6569e344e70c6f59a` (`config/v2/sources.json`, line 6) |
| Date | 2026-12-23 |
| Requirements | 6.6 and 12.1 to 12.3 (`.kiro/specs/jellii-unleashed/requirements.md`) |
| Scope | The pinned SDK's protocol documents and firmware, the v2 overlay code and configs in this repository, and the owner's session logs read for generic behavior only. No firmware, hardware, toolchain or workflow change. |
| Terms | "Muse" is the Muse agent and app server that calls `commands_v2`. The StickS3 is the gadget. |
| Line numbers | SDK paths are relative to the SDK root, and line numbers come from the pinned commit. The local SDK checkout carries seam patches, so its line numbers differ. Repository paths are relative to the repository root. |
| Not verified | What the Muse server or agent does with any device message (section 5). Whether the owner's exact image registers each command in section 2.4: the Kconfig gates were read, not measured. Bench behavior of the device. |

## Terms

- **Answer:** a message the device sends to answer a server request, for example `link.result`, or an image fetch for a `display.draw_url` command.
- **Timer or transport:** sent by the device's own timer or link layer: `link.heartbeat`, WebSocket pings, `link.register` at connect, and the subscribe and tunnel streams.
- **User-initiated:** a turn or request the device starts only after a user action: a talk turn, a typed serial turn, an option tap, or a picture press.
- **Fault report:** `link.error_report`.
- **Unsolicited event:** a device-started message that is none of the above. The SDK defines none for Muse (section 2.2).

In the rest of this document, "unsolicited" means "unsolicited event" only. Where the server starts a message, the category column says "Server push", and the device-started categories above do not apply to it.

## 1. Answer

- **VERIFIED for the pinned SDK and the v2 configuration.** No supported device-to-Muse event path was found in the pinned SDK (`6649734`) and the v2 configuration. The Muse server side is UNVERIFIED (see U1). Muse calls the device with `link.invoke` on the control link (`esp32/main/noise_control.cpp:2682-2690`), and the device returns `link.result` (`:2757`, `:2764`). Every device-started message to Muse is a timer or transport message, a fault report, or user-initiated. The SDK defines no unsolicited event type for Muse. A fault report is the only device-started message to Muse that is neither timer or transport nor user-initiated. It reports crashes, it is off by default, and Muse records it (`protocols/ERROR_REPORT.md:20`, `:91`; `esp32/main/Kconfig.projbuild:191-193`).
- **VERIFIED.** On this build, apart from a wired serial console, a device starts a Muse turn only from the owner's speech: talk key, then dictation, then `POST /chat/stream` (`esp32/components/muse/muse_chat.h:32-33`; `esp32/components/muse/muse_chat_session.cpp:22-26`). A press shorter than 250 ms counts as a tap, not speech, so it starts no turn (`esp32/components/muse/muse_voice.c:260-261`). The SDK's fixed-text picture request is user-started, but it needs the BLE device session, so it is absent from this build (`esp32/main/session_image.c:212-239`; `esp32/main/Kconfig.projbuild:941-944`).
- **VERIFIED.** `capabilities.devices[].events` is not built on this build. The structured `capabilities` object needs `CONFIG_MUSE_WASM_APPS`, which is off in every v2 variant (`esp32/main/noise_control.cpp:2599-2601`; `docs/v2/build-baseline.md:274`). Even with WASM apps on, `events` is a static list of event names for apps, and the device registry listener is set only by the apps dev code (`esp32/components/muse_apps/muse_apps_capabilities.c:111-115`; `esp32/components/muse_apps/muse_apps_dev.c:438`). It is not a channel to Muse.
- **VERIFIED (server to device).** Muse can push status to the device without a command. The device opens a `POST /chat/subscribe` stream as part of connecting, and it shows Muse's status on the idle face from `agent.status` events (`esp32/components/muse/muse_chat_session.cpp:1124-1127`, `:1272`, `:2437-2452`). Whether Muse sends anything unprompted is UNVERIFIED.
- **INFERRED.** Tasks 8, 11 and 12 depend on a device-to-Muse event, and no supported path for sensor or motion events was found in the pinned SDK and the v2 configuration (the Muse server side is UNVERIFIED, U1). The owner's rule in `requirements.md` ("if the device cannot push events to Muse, 8, 11 and 12 will likely be cancelled") is therefore treated as met, for the pinned SDK and the v2 configuration, for event-driven features. A pull-only motion read would need new firmware and a new command. Section 4 lists the options.

## 2. Mechanisms

### 2.1 Links and directions

The Category column uses the terms defined under Terms.

| Path | Direction | Trigger | Category | Status |
|---|---|---|---|---|
| Control WebSocket `/v1/noise` (`noise_control.cpp:108`) | Both | Connect. Then Noise frames, and WebSocket pings after 60 s without traffic (`:125`, `:3915-3924`). | Timer or transport (pings); Server push (frames) | VERIFIED |
| Control POST stream `POST /api/gadget/control` (`:1257`, `:3563`) | Device sends, server answers | Device messages go out one at a time (`:3116`). | By message: Timer or transport, Answer, or Fault report (see section 2.2) | VERIFIED |
| `link.register` (`:1975`, `:2404`, `:3597`) | Device to Muse | Each session start. Acked at `:3005`. | Timer or transport | VERIFIED |
| `link.heartbeat` (`esp32/main/noise_control.h:44-47`; `noise_control.cpp:3126-3128`) | Device to Muse | Timer: once per registered session, then every 24 hours. | Timer or transport | VERIFIED |
| `link.invoke` (`noise_control.cpp:2682-2690`) | Muse to device | Muse's call. Commands are listed in `commands_v2` (`:2404`). | Server push | VERIFIED |
| `link.result` (`:2427`, `:2757`, `:2764`) | Device to Muse | Answer to a `link.invoke`. | Answer | VERIFIED |
| `link.error_report` (`protocols/ERROR_REPORT.md:20`, `:84-87`) | Device to Muse | A crash, sent after registration. Off by default (`esp32/main/Kconfig.projbuild:191-193`). | Fault report | VERIFIED |
| Daemon requests on the Noise session (`esp32/main/noise_control.h:199`, `:229`) | Device opens requests to the VM | A talk press, a picture or face need, or an image fetch. Refused at once while down over Wi-Fi (`:229`). | User-initiated for a talk or picture press; Answer for a face or image fetch | VERIFIED |
| Chat subscribe `POST /chat/subscribe` (`muse_chat_session.cpp:1124-1127`, `:1272`) | Device opens; server streams NDJSON | Device opens it on connect. Server sends events (`agent.status`, assistant messages) while it is open. | Timer or transport (opens the stream); Server push (events) | VERIFIED on the device side |
| Tunnel `POST /api/gadget/tunnel` (`noise_control.cpp:1258`; `esp32/main/noise_tunnel.h:32`) | Both | Opened after the `link.register` ack (`noise_control.cpp:3702`). Packets follow LAN traffic. Not an event channel. On by default (`Kconfig.projbuild:219-221`); the owner's logs show it open. | Timer or transport (opens the stream); Server push (packets) | VERIFIED |
| Token and VM credential refresh over HTTPS (`esp32/main/app.c:2224`, `:5257`) | Device to the account API | A rejected token, or a credential refresh. Device-started after a failure. | Timer or transport | VERIFIED in code; the owner's logs show the path |
| BLE device session through the phone (`protocols/mgcommands.h:1238`) | Phone relay | An active task, or the device's own `open_request`. Not in v2: BLE standalone is off (`esp32/components/muse_gadget_ble/Kconfig:87-90`); the logs show `ble=off`. | Timer or transport | VERIFIED in code; not in v2 |
| BLE touch and HID to the phone app (`protocols/UI.md:91-93`) | Device to the phone app | A touch, after the app enables touch. HID is unset in v2 (`docs/v2/build-baseline.md:274`). | User-initiated | VERIFIED |

### 2.2 Device-originated messages

| Message | Trigger | Answers a server request? | What the SDK says Muse does | Category |
|---|---|---|---|---|
| `link.register` | Each session | No | Registers the node and lists `commands_v2` (`protocols/DEVICE.md`, "How a gadget describes itself to Muse") | Timer or transport |
| `link.heartbeat` | Once per session, then every 24 hours | No | Not described. Muse use: UNVERIFIED. | Timer or transport |
| `link.result` | Answer to a `link.invoke` | Yes | Returns the result to the caller (`noise_control.cpp:2757`, `:2764`) | Answer |
| `link.error_report` | First registration after a crash (ESP32 default off) | No | Muse records at most one per device per minute (`protocols/ERROR_REPORT.md:91`). Other handling: UNVERIFIED. | Fault report |
| Chat turn: `POST /api/voice/dictation`, then `POST /chat/stream` | Talk key held for 250 ms or longer | No | Runs the turn. Replies arrive on subscribe (`esp32/components/muse/muse_chat.h:32-33`). | User-initiated |
| Typed chat turn | Serial console only (`muse_chat_session.cpp:43-45`) | No | Runs the turn | User-initiated |
| Fixed-text picture request, `POST /chat/stream` | Developer test press. Absent from v2 (`session_image.c:212-239`). | No | Makes a picture and calls `display.show_image` (`esp32/main/session_image.h:18-26`) | User-initiated |
| Option answer, `POST /chat/stream` with `message_origin` | Tap on an option Muse offered. Touch boards only (`esp32/docs/reply-option-selection.md:19`, `:59-63`; `esp32/components/muse/muse_options_json.c:186-198`) | No | Muse. The doc records a chat answer accepted on 2026-11-13. | User-initiated |
| `POST /widgets/state` | After an option answer (`muse_chat_session.cpp:2574`) | No | The doc records HTTP 403 on 2026-11-13 (`reply-option-selection.md:71-72`) | User-initiated |
| Face look fetch `GET /fs/raw/...` (`esp32/main/mg_face.c:579`) | A look is owed. Only with the avatar face (`MUSE_AVATAR_FACE`, default n, `Kconfig.projbuild:928-932`). | Yes, a pull | Muse wrote the file, and the device reads it (`esp32/main/mg_face_core.h:23`) | Answer |
| Image fetch (`esp32/main/image_fetch.c:674`) | A `display.draw_url` command | Yes | Muse gave the URL in the command | Answer |
| WebSocket ping (`noise_control.cpp:3915-3924`) | 60 s without traffic | Transport only | None | Timer or transport |

### 2.3 Idle, keepalive and reconnect

- **Wi-Fi session.** Once connected, it stays open (`esp32/main/noise_control.h:172`). The BLE device session is different. It stays open only for an active task, and the device closes it 20 s after the last task (`esp32/main/noise_control.h:188`; `noise_control.cpp:4807-4821`).
- **Keepalive and timeouts.** A WebSocket ping goes out after 60 s without traffic (`KEEPALIVE_INTERVAL_MS`, `noise_control.cpp:125`; `:3915-3924`). The session tears down after 150 s without inbound traffic (`RX_IDLE_TIMEOUT_MS`, `:130`; `:3908`). The BLE device session sends an empty frame every 15 s while a task is active (`esp32/main/noise_control.h:182`; `noise_control.cpp:4782`).
- **Reconnect.** The backoff starts at 1 s, doubles to a cap of 15 s, and is 60 s after an auth failure (`noise_control.cpp:121-123`, `:2859-2885`, `:2893`; log at `:4020`).
- **Auth refresh.** The link asks for fresh VM credentials, refreshes them, stops the old session and reconnects (`esp32/main/app.c:2224`, `:5257`; `noise_control.cpp:5237`).
- **Events while down.** A daemon request returns 0 at once (`noise_control.h:229`). Results from an old session are dropped (`noise_control.cpp:3151`). Nothing queues a new event. The one retained message is `link.error_report`, which stays queued until a send completes (`protocols/ERROR_REPORT.md:86-87`).
- **Owner logs** (35 session logs, generic counts only, no identifiers): the control link reported down in 193 heartbeat lines and up in 477. Five control sessions registered, and the logs show five `link.heartbeat` sends. Reconnect waits ran from about 1 s to 10 s, with one wait of about 71 s. Three teardowns logged 0, 13 and 17 s of inbound silence. The credential refresh path ran about 110 times. The logs contain no `link.error_report` line.
- **Serial status line.** The `link.heartbeat: hb t=...` line comes from `esp32/main/app.c:6193`, under the tag at `app.c:165`. The owner's logs show it about every 5 s. It is a local serial print, not a message to Muse, and it is not the 24-hour `link.heartbeat`.

### 2.4 Commands Muse can call today

Muse calls each of these with `link.invoke`. None is a device event. The device sends no unsolicited event for them. The gate and handler lines are VERIFIED. The v2 column depends on the gate.

| Command | Gate in the pinned SDK or in v2 | What it does | On the v2 build |
|---|---|---|---|
| `device.health` | Always (`noise_control.cpp:2029`; handler `:2717`) | Battery where the board has one, a bounded list of connectivity events, and tunnel state (`:2485`, `:2559`). | Yes |
| `device.guide` | Always (`:2035`; handler `:2719`) | Markdown guide, 4 KB at most (`protocols/DEVICE.md:126`). The v2 guide is `components/amusant/guide/muse-ir.md` (`config/sdkconfig.muse-amusant-v2-muse:7`). | Yes |
| `ir.list` | `CONFIG_AMUSANT_IR_MUSE` (`patches/v2/0006-amusant-muse-commands-seam.patch:59`; `components/amusant/amusant_muse_json.c:30`) | Returns only the signals the owner allowed, with ids and labels. Bounded. | IrMuse and later |
| `ir.send` | Same gate | Sends one allowed signal. At most one per second (`components/amusant/guide/muse-ir.md:49`; `components/amusant/amusant_muse.c:25`). Replies `sent`, never appliance state. Replies `disabled` until the owner turns Muse on at the device (`amusant_muse.c:514-515`). | IrMuse and later |
| `device.discover` | `HOMEHUB_TUNNEL` and not BLE standalone (`noise_control.cpp:2042-2048`) | Scans the LAN for up to 90 s (`:2048`). The tunnel needs about 60 KB of internal RAM (`Kconfig.projbuild:224-225`). | Expected on (tunnel on by default). Not measured. |
| `net.forward` | `HOMEHUB_NET_FORWARD`, default on (`Kconfig.projbuild:245-248`) | Opens one LAN port to the VM, for up to an hour per call (Kconfig help). | Expected on. The owner decides the policy. |
| `display.draw_url`, `display.draw_file`, `display.show_animation` | Not BLE standalone (`noise_control.cpp:2164`); `HOMEHUB_DISPLAY_COMMANDS` (`Kconfig.projbuild:917-921`) | Draws on the screen. | Depends on the display gate. Not checked. |
| `display.show_image` | `MUSE_SESSION_IMAGE`, which needs the BLE session (`noise_control.cpp:2177`; `Kconfig.projbuild:941-944`) | Shows a picture. | No |
| `face.set` | `MUSE_AVATAR_FACE`, default n (`Kconfig.projbuild:928-932`) | Avatar face. | No, by default |
| `voice.configure` | `HOMEHUB_VOICE` (`noise_control.cpp:2296`; default off for this board) | Voice settings. | No, by default |
| `sensors.read` | Only SenseCAP, reTerminal, Waveshare 1.54 and WG1200 gates (`noise_control.cpp:2309-2333`) | Sensor readings. | No. The StickS3 gates are not set. |
| `camera.capture` | Camera boards only (`noise_control.cpp:2367-2368`) | Still photo. | No |

The `link.register` size measured by the owner on the Muse-on build is 3,372 bytes (`docs/v2/gate-g1.md:81`). The limit is 8 KB (`protocols/DEVICE.md:120`). To check the list on the owner's own image, read the registration size from the serial line `sent link.register (N bytes)` (`docs/v2/serial-baseline-diag.md:620`), and compare the commands Muse lists for the gadget.

### 2.5 User-started turns (question 4)

- **Talk key.** A short press is a tap, so it starts no turn. A press of 250 ms or longer records speech (`muse_voice.c:260-261`). The audio goes to dictation, and the transcript goes to `POST /chat/stream` (`muse_chat_session.cpp:22-26`). The `muse_input.h` comment gives a 300 ms hold for the Watcher's wheel, a different board (`esp32/components/muse/muse_input.h:37-38`). I found no input path that adds text, a state or an event to the talk turn. Every chat body names the node at its top level (`esp32/components/muse/muse_chat_priv.h:77`).
- **Two-button menu.** Without touch, the two buttons drive a local menu, and the talk button selects (`esp32/components/muse/muse_input.h:28-31`). The v2 Tools menu is local too (scenario 2).
- **Reply options.** The SDK documents the picker for PSRAM boards with a touch screen (`reply-option-selection.md:19`, `:42`). The StickS3 overlay describes two buttons and no touch (`esp32/devices/sdkconfig.muse-m5stack-sticks3:15-16`). I found no button path for the picker in the SDK. For a button answer the status is NEEDS NEW FIRMWARE (local picker UI; the SDK picker is touch-only, and non-touch pickers are out of scope). Speaking the answer is POSSIBLE NOW.
- **Fixed-text request.** The picture request sends fixed text on a press. It is absent from v2 because it needs the BLE session (section 2.2).
- **Classification.** A tap on an option is user-initiated, and it would be classified apart from a speech turn. It does not apply to the StickS3.

### 2.6 `capabilities.devices[].events` (question 3)

- **Built where.** The text that mentions `capabilities` is at `noise_control.cpp:2039`. The structured object is added only under `CONFIG_MUSE_WASM_APPS` (`:2599-2601`). The builder is `muse_apps_add_capabilities` (`esp32/components/muse_apps/muse_apps_capabilities.c:187`). It copies each device's `events` array (`:111-115`).
- **Reaches Muse?** Only as part of the `device.guide` result, and only in WASM builds (`protocols/DEVICE.md:79`, `:87`). It is absent from `link.register` (`build_register_json`, `noise_control.cpp:1975` to `:2404`).
- **Reaches WASM apps?** The device registry feeds WASM apps. The only listener is set in the apps dev code (`esp32/components/muse_apps/muse_apps_dev.c:438`).
- **In v2?** Off. Every v2 variant keeps `MUSE_WASM_APPS` and `CAPABILITIES_REGISTRY` unset (`docs/v2/build-baseline.md:274`; `docs/v2/foundation-audit.md:322`).
- **What the field means.** The SDK says that describing devices "does not read sensors or operate hardware" (`protocols/DEVICE.md:87`). It names event types. It does not carry events.

## 3. Scenarios

Status key: POSSIBLE NOW means the mechanism exists in this build. Whether Muse chooses to act is UNVERIFIED where the row depends on it.

| # | Scenario | Direction | What it needs | Status |
|---|---|---|---|---|
| 1 | The S3 is picked up, and Muse offers to turn on the TV | S3 to Muse, unsolicited | A pickup sensor. v2 has no motion code (BMI270 is task 8). A device event type, or a turn the device starts with no press. The SDK has neither. Muse behavior: UNVERIFIED. | NEEDS NEW FIRMWARE AND PROTOCOL (out of scope under 6.6) |
| 2 | A button on the S3 runs a fixed IR action | S3 only, no Muse | A built-in preset, sent from the device menu (IrTools and later). The spec's G1 result reports preset transmit as PASS on hardware, with the appliance reaction owner-reported (`requirements.md`, "G1 result against this spec"). Learning the owner's own remote is NOT CLOSED, so a learned record is not available yet. A one-button shortcut is local firmware code, not a protocol change. | POSSIBLE NOW (built-in preset, device menu). A one-button shortcut needs new local firmware. |
| 3 | The owner asks for an IR action aloud, and Muse sends it | S3 to Muse (speech), then Muse to S3 | Talk key, dictation and chat (`MUSE_HATCH`, `config/sdkconfig.muse-amusant-v2-companion:12`). An allowed record, and `ir.send` with the owner's Muse permission on. | POSSIBLE NOW (user-started; Muse's choice to act: UNVERIFIED) |
| 4 | Muse asks the S3 for its state | Muse to S3 | `device.health` and `ir.list` (section 2.4). There is no general state command. `ir.send` reports `sent`, never appliance state. | POSSIBLE NOW (Muse-initiated pull) |
| 5 | Muse sends several IR actions in order (a scene) | Muse to S3, repeated `link.invoke` | Muse orders the calls. The device accepts one signal at a time, at most one per second (`components/amusant/guide/muse-ir.md:49`). There is no device scene engine (task 14 is cancelled). | POSSIBLE NOW (Muse-initiated) |
| 6 | A button on the S3 answers a question Muse asked | S3 to Muse, user-started | A button answer needs a picker, and the SDK's picker is touch-only (`reply-option-selection.md:19`, `:42`). The protocol exists, so a button picker would be new local UI code. A spoken answer uses the talk key. | NEEDS NEW FIRMWARE (local picker UI; the SDK picker is touch-only, and non-touch pickers are out of scope). Speaking the answer is POSSIBLE NOW. |
| 7 | Muse pushes an unprompted message or status to the S3 | Muse to S3, server push | Muse sends `agent.status` or assistant messages on subscribe with no turn. The device handles them (`muse_chat_session.cpp:2437-2452`). Whether Muse sends them: UNVERIFIED. Companion builds only (`MUSE_HATCH`). | NEEDS SERVER SUPPORT (UNVERIFIED) |
| 8 | The S3 reports something on its own, such as a low battery or a press while Muse is idle | S3 to Muse, unsolicited | A new event type. A fault report is the only device-started message that is neither timer or transport nor user-initiated. | NEEDS NEW FIRMWARE AND PROTOCOL (out of scope under 6.6) |
| 9 | The S3 sends an event while the link is down | S3 to Muse | A queue that survives a reconnect. None exists for events (section 2.3). | NOT POSSIBLE, unless new firmware adds a queue |

Row 1 is the owner's pickup example. Rows 2, 4, 5 and 6 are the other examples in the brief, and row 3 is the spoken form of row 2. Rows 4 and 5 use the existing command model as it is.

## 4. Recommendation for tasks 8, 11 and 12

These are the investigator's recommendations. The owner decides, and the decision is recorded in `tasks.md` and `requirements.md`, not here.

### Task 8: BMI270 motion service

- **Options.** (a) Cancel. (b) Keep deferred until a device-to-Muse event contract exists. (c) Rescope to a pull-only motion read, where Muse polls a bounded motion status through a new typed command, and there is no pickup push.
- **Reasons.** The pickup use case needs an event path that the SDK does not have (scenarios 1 and 8). A polled read fits the command model, but needs new firmware and a new command, and no scenario in the owner's list needs it. The owner has already judged that two buttons give too little to play with (task 9 reason in `requirements.md`).
- **Recommendation.** Cancel. Choose (c) only if the owner wants a pull-only read for its own sake.
- **Facts that would change this.** (1) Muse documents and accepts a device-originated event type with a defined contract. That is a protocol change and is outside this task. (2) A bench result that the BMI270 detects a pickup reliably on the StickS3, which this task did not test. (3) Muse-side evidence that it acts on messages it did not ask for (section 5, U1 and U3). (4) The owner accepts the polling latency and cost.

### Task 11: Motion and timer Muse commands

- **Options.** (a) Cancel. (b) Keep deferred until task 8 is decided. (c) Rescope to one bounded motion read command, if task 8 is rescoped.
- **Reasons.** The timer part depends on task 9, which is cancelled, and the owner prefers the phone timer (`requirements.md`, decision table). The motion part depends on task 8.
- **Recommendation.** Cancel, unless task 8 is rescoped.
- **Facts that would change this.** The task 8 decision. Muse-side acceptance of a read-only command.

### Task 12: Gate G2

- **Options.** (a) Cancel with tasks 8 and 11. (b) Keep deferred. (c) Rewrite as a gate for a rescoped task 8.
- **Reasons.** It gates tasks 8 and 11 (`tasks.md`, task 12). Its companion part is already done (task 10).
- **Recommendation.** Cancel with task 8, unless task 8 is rescoped.
- **Facts that would change this.** The task 8 outcome.

## 5. Unverified items and questions for the Muse side

- **U1.** Does Muse act on an unsolicited event from the device? The SDK defines no unsolicited event type for Muse. The only device-started message to Muse that is neither timer or transport nor user-initiated is `link.error_report`, and the SDK says only that Muse records it (`protocols/ERROR_REPORT.md:91`).
- **U2.** Does Muse start an agent turn from a device request with fixed text and no speech? The SDK's only example is the picture request, which is absent from v2.
- **U3.** Does Muse send unprompted messages or `agent.status` on `POST /chat/subscribe`? If so, when, and how often?
- **U4.** What does Muse do with `link.heartbeat`, which arrives once per session and then every 24 hours?
- **U5.** Does Muse keep `link.error_report` beyond recording it?
- **U6.** Does Muse still reject `POST /widgets/state` with HTTP 403? The SDK doc records that answer for 2026-11-13.
- **U7.** What does Muse do with a `link.invoke` that is in flight when the session closes? The guide says commands work only while connected (`components/amusant/guide/muse-ir.md:70`).
- **U8.** How does Muse report an `ir.send` that the device answers with `disabled`?
- **U9.** Does Muse read `device.guide` when it plans, and does it keep the guide's rules?
- **U10.** What is Muse's policy for `net.forward` (an hour per call) and `device.discover` (90 s)?
- **U11.** Does Muse rate-limit device-originated daemon requests, and how does it treat duplicates?
- **U12.** Can Muse deliver anything to the device while the link is down? No queue is documented for either side.

## 6. Evidence index

Paths are SDK paths at commit `6649734181e019e242607db6569e344e70c6f59a` unless marked as repository paths.

| # | Claim | Where |
|---|---|---|
| E1 | Pinned SDK commit | `config/v2/sources.json`, line 6 (repository) |
| E2 | Server to device is `link.invoke`. Other methods are dropped. A `link.invoke` without an id is refused. | `esp32/main/noise_control.cpp:2682-2690`, `:2703` |
| E3 | Device returns `link.result` | `noise_control.cpp:2427`, `:2757`, `:2764` |
| E4 | `link.register` is sent after the control stream opens, and acked | `noise_control.cpp:1975`, `:2404`, `:3563`, `:3597`, `:3005` |
| E5 | `link.heartbeat` once per session, then every 24 hours | `esp32/main/noise_control.h:44-47`; `noise_control.cpp:3126-3128` |
| E6 | `link.error_report` is one crash message, sent once, kept until sent | `protocols/ERROR_REPORT.md:20`, `:84-87` |
| E7 | Muse records error reports, at most one per device per minute | `protocols/ERROR_REPORT.md:91` |
| E8 | `link.error_report` is off by default | `esp32/main/Kconfig.projbuild:191-193` |
| E9 | Wi-Fi session is always open; BLE session stays up only for an active task | `esp32/main/noise_control.h:172`, `:188`; `noise_control.cpp:4807-4821` |
| E10 | Daemon requests return 0 when the session is down over Wi-Fi | `esp32/main/noise_control.h:199`, `:229` |
| E11 | Stale-session results are dropped | `noise_control.cpp:3151` |
| E12 | Keepalive and timeouts | `noise_control.cpp:125`, `:130`, `:3908`, `:3915-3924`; `esp32/main/noise_control.h:182` |
| E13 | Reconnect backoff and auth-failure wait | `noise_control.cpp:121-123`, `:2859-2885`, `:2893`, `:4020` |
| E14 | Auth refresh and reconnect | `esp32/main/app.c:2224`, `:5257`; `noise_control.cpp:5237` |
| E15 | Control stream and tunnel paths | `noise_control.cpp:1257-1258`, `:3563`; `esp32/main/noise_tunnel.h:32`; `noise_control.cpp:3702` |
| E16 | Tunnel on by default; `net.forward` on by default and its one-hour help text; tunnel RAM note | `esp32/main/Kconfig.projbuild:219-221`, `:224-225`, `:245-251` |
| E17 | `device.health` and `device.guide` registrations and handlers | `noise_control.cpp:2029`, `:2035`, `:2485`, `:2559`, `:2717`, `:2719` |
| E18 | `device.discover` gate and 90 s timeout | `noise_control.cpp:2042-2048` |
| E19 | `sensors.read` gates | `noise_control.cpp:2309-2333` |
| E20 | `camera.capture` gate | `noise_control.cpp:2367-2368` |
| E21 | `display.show_image` needs `MUSE_SESSION_IMAGE`, which needs the BLE session | `noise_control.cpp:2177`; `esp32/main/Kconfig.projbuild:941-944`; `esp32/components/muse_gadget_ble/Kconfig:87-90`, `:102-105` |
| E22 | `capabilities` text and gate | `noise_control.cpp:2039`, `:2599-2601` |
| E23 | `events` built from descriptors; device registry listener only in apps dev | `esp32/components/muse_apps/muse_apps_capabilities.c:111-115`, `:187`; `esp32/components/muse_apps/muse_apps_dev.c:438` |
| E24 | `capabilities` is generated only on apps-enabled builds; `events` is descriptive | `protocols/DEVICE.md:79`, `:87`, `:106-108` |
| E25 | `device.guide` is an ordinary command | `protocols/DEVICE.md:164` |
| E26 | BLE skill commands are legacy; Muse runs registered commands directly | `protocols/README.md:399-401`, `:433` |
| E27 | Touch events go from the gadget to the app | `protocols/UI.md:91-93` |
| E28 | BLE `open_request` is a device-session request | `protocols/mgcommands.h:1238` |
| E29 | Talk key short press is a tap; hold threshold 250 ms | `esp32/components/muse/muse_voice.c:260-261` |
| E30 | Speech turn steps; subscribe stream; `agent.status` presence | `esp32/components/muse/muse_chat.h:32-33`; `muse_chat_session.cpp:18`, `:22-26`, `:1124-1127`, `:1272`, `:2261`, `:2389-2390`, `:2437-2452` |
| E31 | Typed turn from the serial console only | `muse_chat_session.cpp:43-45` |
| E32 | Chat body names the node | `esp32/components/muse/muse_chat_priv.h:77` |
| E33 | Option answer message and widgets state | `esp32/components/muse/muse_options_json.c:186-198`; `muse_chat_session.cpp:2574`; `esp32/docs/reply-option-selection.md:19`, `:42`, `:59-63`, `:71-72` |
| E34 | Picture request: fixed text, hold, and its gate | `esp32/main/session_image.c:212-239`, `:259`; `esp32/main/session_image.h:18-26`; `esp32/main/session_image_core.c:73` |
| E35 | Face look and image fetches are device pulls. The face look is inside the `MUSE_AVATAR_FACE` guard. | `esp32/main/mg_face.c:24` (guard, closes at `:1308`), `:579`; `esp32/main/mg_face_core.h:23`; `esp32/main/image_fetch.c:674` |
| E36 | Face and voice gates | `esp32/main/Kconfig.projbuild:814-818`, `:928-932` |
| E37 | Chat path default on with PSRAM | `esp32/components/muse/Kconfig:777-781` (`MUSE_HATCH`); `config/sdkconfig.muse-amusant-v2-companion:12` (repository) |
| E38 | Standalone BLE gate and default | `esp32/components/muse_gadget_ble/Kconfig:87-90` |
| E39 | Serial status line and its tag | `esp32/main/app.c:165`, `:6193` |
| E40 | StickS3 board: two buttons, no touch, 8 MB octal PSRAM | `esp32/devices/sdkconfig.muse-m5stack-sticks3:15-16` |
| E41 | Two-button menu: talk selects; a 300 ms hold applies to the Watcher wheel | `esp32/components/muse/muse_input.h:28-31`, `:37-38` |
| E42 | v2 build: WASM apps and capabilities registry off in every variant | `docs/v2/build-baseline.md:274`; `docs/v2/foundation-audit.md:322` (repository) |
| E43 | `ir.list` and `ir.send` are registered by the IrMuse gate | `patches/v2/0006-amusant-muse-commands-seam.patch:59`; `components/amusant/amusant_muse_json.c:30`; `config/sdkconfig.muse-amusant-v2-muse:7` (repository) |
| E44 | `ir.send` rules and disabled state | `components/amusant/guide/muse-ir.md:47-50`, `:70`; `components/amusant/amusant_muse.c:25`, `:514-515` (repository) |
| E45 | Measured `link.register` size on the owner's build | `docs/v2/gate-g1.md:81` (repository) |
| E46 | G1 result: preset transmit and Muse `ir.send` PASS on hardware (appliance reaction owner-reported); learning NOT CLOSED | `.kiro/specs/jellii-unleashed/requirements.md`, "G1 result against this spec" (repository) |
| E47 | Owner decisions: task 8 waits for task 22, and the device-push rule; task 9 reason; task 12 gates 8 and 11 | `requirements.md`, "Scope decisions after the G1 release" table; `tasks.md`, tasks 8, 11 and 12 status lines as they were during the investigation, before the decisions of 2026-12-23 (repository) |
| E48 | Display gates: `display.*` and `HOMEHUB_DISPLAY_COMMANDS` | `noise_control.cpp:2164-2177`; `esp32/main/Kconfig.projbuild:917-921` |
| E49 | Serial line that reports the registration size | `docs/v2/serial-baseline-diag.md:620` (repository) |
| E50 | Owner logs: 35 session logs read for generic counts (193 and 477 heartbeat lines, five registrations, reconnect waits, teardown silence, refresh count, tunnel open, no error-report line) | Owner session logs under `.cache/v2/evidence/session/` (git-ignored, local only). Counts only, no identifiers. |
