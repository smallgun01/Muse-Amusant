# Muse-Amusant

繁體中文 | [English](README.md)

Muse-Amusant 是以 [Muse Gadget SDK 官方專案](https://github.com/facebookincubator/muse-gadget-sdk)為基礎，針對 **M5Stack StickS3（ESP32-S3）**開發的實驗性韌體。它提供以按住說話（PTT）為主的半雙工 Muse Agent 語音互動，並針對 StickS3 的記憶體、繁體中文字幕、語音回覆與動畫介面進行調整。

本專案**不是直接複製官方 SDK，也不是官方 Muse 產品**。建置流程會取得固定版本的上游原始碼，再套用可獨立審查的 StickS3 修正檔；配對、Muse Link 與 Voice Note 的基本通訊流程仍由官方 SDK 提供。


> **v2（實驗性；frozen v2 範圍已完工）。** 另有一條獨立、需主動啟用的工作線「Jellii Unleashed」（Amusant v2），位於 `components/amusant/`、`patches/v2/`、`scripts/v2/` 與 `docs/v2/`。它不會改變下方所述的 v1 建置，且所有 v2 功能預設關閉。詳見 [v2 專章](#v2-jellii-unleashed實驗性)、[`docs/v2/`](docs/v2/) 與 [`AGENTS.md`](AGENTS.md)。

## 專案範圍

- **硬體**：M5Stack StickS3，8 MB Flash、8 MB PSRAM、135 × 240 LCD。
- **操作介面**：保留 Muse／LVGL 原有互動模式；StickS3 使用原創 64 × 64 像素刺蝟動畫，其他開發板維持上游介面。
- **語音輸入**：按住正面按鍵錄製 Voice Note，送交 Muse Agent；回覆以文字顯示，也可以選擇由 ElevenLabs TTS 朗讀。
- **原生即時語音**：保留實驗性呼叫功能，但最後一次實測 `POST /voice/realtime` 回傳 HTTP 404，目前**尚未可用**。
- **配網**：使用 Muse Android App 的 Developer Mode 進行配對與 Wi-Fi 設定。
- **安全原則**：韌體刷寫一律手動進行；刷機前必須備份並驗證目前裝置的完整 Flash。
- **不包含**：獨立 Relay、資料庫、Gemini Live 或其他替代 Muse Agent 的後端服務。

固定使用的上游 SDK Commit：
[`55cbf482`](https://github.com/facebookincubator/muse-gadget-sdk/commit/55cbf4822976592002ee05579fca5eb1f79c676b)（2026-11-10）。

## 相較官方 SDK 的改善

這些是 Muse-Amusant 對 StickS3 的主要實作貢獻，而不是宣稱修改了整套官方 SDK。

| 項目 | 主要改動 | 驗證狀態與限制 |
| --- | --- | --- |
| **BLE／記憶體** | 已配對的 StickS3 延後啟動 NimBLE，保留 Muse Link、語音任務所需的內部 RAM 與 DMA 空間；首次配對仍可啟動 BLE，並處理關閉 BLE 時的配對資料清除 | Muse Link／PTT 實機 PASS；屬於特定記憶體壓力改善，**不是 ESP-IDF 通用的 Heap 碎片整理** |
| **繁體中文字型** | 可選的 Noto Sans CJK TC 16 px／2 bpp、Big5 字集、字型重現工具、缺字方框與字幕分頁測試 | 繁中、英文、長文字與分頁實機 PASS；Unifont 仍可選擇 |
| **語音回覆** | 整合 ElevenLabs `eleven_v4`，沿用官方 Voice Note 的字幕、MP3 解碼與喇叭播放流程；金鑰只在執行時設定 | 中英文語音實機 PASS；字幕略早於聲音，部分異常路徑尚未實機驗收 |
| **刺蝟動畫** | 原創 64 × 64 像素角色，支援 Idle、Happy、Listening、Thinking、Working、Speaking、Error 與 Off | Idle／Happy／Listening 實機 PASS；全畫面文字會遮蓋其他部分狀態 |
| **狀態與音訊同步** | Speaking 依實際可播放的音訊判定，不再把靜音字幕視作發聲；錯誤畫面短暫保留，且不妨礙新輸入 | 已有原始碼／Host 回歸檢查；未宣稱全部表情完成實機驗證 |
| **可重現建置** | 固定 SDK／ESP-IDF 版本、五份 Patch、回歸測試、無憑證的 CI 產物與雙份 Flash 備份工具 | 整合建置與核心實機流程通過；尚未實測完整 Flash 還原 |

### 記憶體改善的實機紀錄

最初的已配對 StickS3 可以建立 Wi-Fi／TLS／WebSocket 連線，但因內部 RAM 的最大連續可用區塊不足，導致 `muse_vm` 任務無法建立，Muse Link 註冊也受到 DMA 可用記憶體限制。調整 BLE 啟動時機後，單一實機的觀察結果為：

| 記憶體指標 | 修正前 | 修正後 |
| --- | ---: | ---: |
| 內部 RAM 最大連續可用區塊 | 約 7 KiB | **約 38 KiB** |
| DMA 可用記憶體總量 | 約 12 KiB | **約 47 KiB** |

這是**單一硬體與韌體組合的量測**，不能當成各版本皆適用的效能保證，也不代表修改了 ESP-IDF 的記憶體配置器。

### 繁體中文字型

我們提供 **Noto Sans CJK TC Regular** 的 16 px／2 bpp 字型選項，涵蓋 13,061 個 Big5 對應漢字與 360 個標點、全形及注音等輔助字形。字型來源與產生工具有固定版本，未支援的字元會以 LVGL placeholder 顯示；不保證支援所有 Unicode、日文假名、韓文或 CJK 擴充字元。

Noto 衍生字型依 **SIL Open Font License 1.1** 授權，詳見 [字型說明](docs/issue-9-noto-tc.md)及 [OFL 授權](licenses/NotoSansCJKtc-OFL.txt)。

### Patch 與實作位置

| Patch | 用途 |
| --- | --- |
| [`sticks3-lazy-ble.patch`](patches/sticks3-lazy-ble.patch) | BLE 啟動時機、配對資料清除與記憶體診斷 |
| [`sticks3-noto-tc.patch`](patches/sticks3-noto-tc.patch) | Noto TC 字型選項與字幕 Fallback |
| [`sticks3-elevenlabs.patch`](patches/sticks3-elevenlabs.patch) | ElevenLabs TTS、有限大小的音訊緩衝與靜音 Fallback |
| [`sticks3-hedgehog-animation.patch`](patches/sticks3-hedgehog-animation.patch) | StickS3 專用刺蝟動畫 |
| [`sticks3-integration-lifecycle.patch`](patches/sticks3-integration-lifecycle.patch) | Speaking／Error 狀態與實際播放時序 |

## 實機驗收（2026-11-13）

以下是**已接受的整合韌體**在 StickS3 上的觀察結果；CI 編譯通過不等同於全部實機驗收通過。

| 測試項目 | 結果 | 說明 |
| --- | --- | --- |
| 開機、配對與 Muse Link | **PASS** | 開機、Android 配對、Wi-Fi、Muse Agent 通訊正常 |
| Voice Note／PTT | **PASS** | 繁中／英文與多輪互動 |
| Wi-Fi 重連 | **PASS** | 一般 PTT 可恢復；離線訊息佇列重送未另行測試 |
| Lazy BLE／記憶體 | **PASS** | 原先 Muse Link 記憶體不足問題未在驗收時重現 |
| Noto Sans CJK TC | **PASS** | 繁中、英文、標點、長文字換行與分頁 |
| ElevenLabs `eleven_v4` | **PASS，附註** | 中英文朗讀正常；字幕略快於語音；Speaker Off 可靜音 |
| 刺蝟動畫 | **部分 PASS／已接受** | Idle、Happy、Listening 已觀察；全畫面字幕遮住部分姿態，Error 尚待驗證 |
| 官方原生即時語音 | **BLOCKED** | 最後觀察到 `POST /voice/realtime` HTTP 404；參考[上游 Issue #310](https://github.com/facebookincubator/muse-gadget-sdk/issues/310) |
| Flash 備份／還原 | **備份已驗證／還原未測** | 已保留兩份 SHA-256 相符的完整備份於私人環境 |

目前可用的主流程是 **Voice Note → Muse Agent → 文字字幕＋可選 ElevenLabs 朗讀**，不是官方的原生即時語音通話。HTTP 錯誤回退、播放中靜音／取消、離線訊息重送與部分角色狀態並未逐項完成實機驗收。

## 建置：使用 GitHub Actions

[整合 Firmware Workflow](.github/workflows/build-sticks3.yml) 使用固定的 Muse Gadget SDK 版本以及 **ESP-IDF v6.0.3**，可產生包含 Noto TC、ElevenLabs、刺蝟動畫及狀態修正的 StickS3 整合版韌體。

正式整合版 Artifact 名稱為 **`muse-amusant-sticks3-integrated`**。請勿將其他專項或歷史測試 Workflow 產物當成正式整合版刷入。

完整產物包含應用程式、對應的 Bootloader 與分割表映像，以及記錄刷寫 Offset 的 `flasher_args.json`。

**不要直接照抄 Artifact 的所有刷寫參數進行全機刷寫。** 先確認目前裝置的分割表、有效 OTA Slot、備份狀態與實際適用的映像及 Offset。CI 不會自動刷機、配對或設定憑證。

刺蝟支援 Idle／Happy／Listening／Thinking／Working／Speaking／Error／Off；官方 Muse 的**全畫面文字介面優先於角色動畫**，這是為了保留中文字型、長文字及自動分頁的閱讀空間。

## 本機建置（Windows PowerShell，可選）

需求：Git、Python，以及在 PowerShell 環境中可用的 **ESP-IDF v6.0.3**。若使用 Noto TC，還需要 Node.js／npm；建置腳本會安裝固定版本 `fonttools==4.59.2` 和 `lv_font_conv@1.5.3` 到忽略追蹤的快取資料夾。

本專案是 **ESP-IDF** 專案，**不是 PlatformIO**。初次設定可參考 [Espressif 官方 Windows 安裝說明](https://docs.espressif.com/projects/esp-idf/en/v6.0.3/esp32s3/get-started/windows-setup.html)。

~~~powershell
git clone https://github.com/smallgun01/Muse-Amusant.git
cd Muse-Amusant
idf.py --version
.\scripts\Build-StickS3.ps1 -CjkFont NotoTc
~~~

上方指令選擇已完成實機驗收的 Noto TC 版本。若需要原本的 Unifont：

~~~powershell
.\scripts\Build-StickS3.ps1 -CjkFont Unifont
~~~

腳本會取得固定上游 SDK，依序套用 Lazy BLE、Noto TC、ElevenLabs、刺蝟與播放／錯誤狀態 Patch。每次只會選用一套 CJK 字型。建置完成後會停止，**不會自動刷寫或配對**。

預期本機輸出位置：

- Unifont：`.cache/issue9-phase2-sdk/esp32/build-muse-amusant-unifont/`
- Noto TC：`.cache/issue9-phase2-sdk/esp32/build-muse-amusant-noto-tc/`

建置腳本會列出應用程式大小、OTA 分割區餘裕與 ELF 靜態可寫區段；它**不會測量執行期間的 Heap／PSRAM 峰值**。最終驗收期間，Windows 腳本完成語法檢查，但未在本機 ESP-IDF 環境端到端執行；相同整合組態的 Linux CI 建置已通過。

設定會使用 `config/sdkconfig.muse-amusant-poc` 及所選字型 Overlay。PoC 啟用了實驗性原生即時語音，但最近一次已知伺服器回應仍是 HTTP 404；自動 OTA 則關閉。

### ElevenLabs TTS 設定

可選的 ElevenLabs TTS **每次重新開機後都需要重新輸入執行時憑證**。請在私人互動式終端機執行：

~~~powershell
py scripts/Configure-ElevenLabs.py
~~~

操作細節請參考 [ElevenLabs 設定](elevenlabs-setup.md)。**請勿**將 API Key 放在指令參數、終端機日誌、Repository 或截圖中。

## Muse Token 與配對

刷機後，使用官方 Serial Console 在**本機**設定有效的 Gadget SDK Token：

~~~text
>sdk_token=<YOUR_SDK_TOKEN>
~~~

官方韌體會將 Token 存入 NVS 並重啟。接著使用 Muse Android App 的 Developer Mode 完成配對與 Wi-Fi 設定；操作前請對照固定版本 SDK 的 Serial Command 文件。

請勿提交 SDK Token、Wi-Fi 密碼、PSK、裝置 ID、含識別資訊的 Serial Log 或完整 Flash 映像。也不要把裝置特定的資料貼進 Issues／PR。

## 完整 Flash 備份與回復條件

將 StickS3 透過 USB 連上電腦，安裝 esptool，並把序列埠參數改成實際偵測到的 Port：

~~~powershell
py -m pip install esptool
.\scripts\Backup-Current-Flash.ps1 -Port "<SERIAL_PORT>"
~~~

這支**唯讀備份腳本**會檢查 Flash ID 與安全狀態，讀取兩份完整 8 MB（8,388,608 位元組）Flash 映像並驗證 SHA-256 是否相同。備份會留在被 Git 忽略的 `backups/`，可能含有憑證與私人資訊，必須在本機妥善保存。

**任何韌體寫入前，都應先確認：**

1. 兩份完整備份大小與 SHA-256 相符，且已妥善保存雜湊值。
2. Secure Boot／Flash Encryption／讀取保護狀態；加密的備份不等於已經證明可以還原。
3. 完整 Flash 還原步驟、連線方式與裝置 Recovery 路徑。
4. 新版映像的硬體型號、Flash 容量、Bootloader、分割表及 Offset 均正確。
5. 不為可回復的實驗性專案啟用不可逆的 eFuse、Secure Boot 或 Flash Encryption 設定。

專案不提供自動刷機腳本。正確驗證過的 App-only 更新可能保留 NVS，但**只還原舊 App 不一定能逆轉新版韌體對 NVS 的變更**。目前尚未實際執行完整 Flash 還原測試。

## 裝置互動狀態

| 操作／情境 | 已觀察結果 |
| --- | --- |
| 按住正面按鍵（PTT） | **PASS**：Voice Note 已送至 Muse Agent，回覆文字正常顯示 |
| 可選 ElevenLabs 語音 | **PASS**：可朗讀中英文；字幕略早於聲音 |
| Speaker Off | **PASS**：輸出靜音；未獨立量測是否停止 Provider Request 或中途取消 |
| 清醒時短按以進入原生即時語音 | **BLOCKED**：最後一次觀察為 `/voice/realtime` HTTP 404 |
| 刺蝟 Idle／Happy／Listening | **PASS** |
| Thinking／Working／Speaking／Error 畫面 | **尚未直接驗收／延後**：部分被已接受的全畫面文字 UI 遮蓋 |
| 自動分頁及回覆檢視 | **已觀察**自動分頁；手動回看／檢索行為尚未完整調查 |
| 任務連續性與完成判定 | **尚未全面驗證** |
| 完整韌體回復 | **尚未實測**；完整 Flash 備份保留於私人環境 |

## v2: Jellii Unleashed（實驗性）

**定位。** 這是將 [Muse Gadget SDK](https://github.com/facebookincubator/muse-gadget-sdk) 移植至 StickS3 的獨立、需主動啟用建置線（`scripts\v2\`、`patches\v2\`、`components\amusant\`、`config\v2\`、`tests\v2\`、`docs\v2\`），在保留 v1 伴侶功能（刺蝟動畫、繁中字幕、可選語音回覆）之外，加入原生工具（IR 發射與學習、Tools 選單、經授權的 Muse `ir.list` / `ir.send`）。v2 使用自己固定的 SDK Commit（[`config/v2/sources.json`](config/v2/sources.json)）；v1 檔案與建置流程皆未變更。

**主要建置變體（完整清單僅定義於 `config/v2/sources.json`）。** 所有功能旗標（`CONFIG_AMUSANT_*`）預設皆為關閉，關閉時不會連結對應功能程式碼。

| 變體 | 新增功能 | 旗標 |
| --- | --- | --- |
| `Diag` | 有線序列埠診斷快照 | `CONFIG_AMUSANT_DIAG` |
| `Beta` | Diag + IR 服務、訊號儲存區、Tools 選單、Muse `ir.list` / `ir.send` 與五份移植的 v1 伴侶 Patch；**不啟用 EXT_5V 供電**，所有學習與發射在硬體存取前一律拒絕 | `CONFIG_AMUSANT_IR*`、`CONFIG_AMUSANT_TOOLS`、`CONFIG_AMUSANT_COMPANION_*` |
| `BetaRail` | Beta + EXT_5V 供電開關、內建發射預設集、raw IR dump、外接 Grove IR 接收（G10）/ 發射（G9）、`sendcap`（由 `EXT_TX && EXT_RX` 衍生）與實機學習長指令（store schema 2） | `CONFIG_AMUSANT_IR_RAIL_ALLOWED`、`CONFIG_AMUSANT_IR_PRESETS`、`CONFIG_AMUSANT_IR_RAW_DUMP`、`CONFIG_AMUSANT_IR_EXT_RX`、`CONFIG_AMUSANT_IR_EXT_TX`、`CONFIG_AMUSANT_IR_LEARN_LONG` |

其餘變體（`Upstream`、`FeatureOff`、`IrOn`、`IrTools`、`IrMuse`）為各階段的建置檢查點。Muse 遠端 IR 存取每次開機預設皆為關閉，需在本機開啟總開關並逐筆授權。

**G1 實機成果（細節與標籤定義見 [`docs/v2/gate-g1.md`](docs/v2/gate-g1.md)）。**

- **IR 內建發射預設集：PASS**（`BetaRail-tx2`，commit `7238894`）。從裝置選單送出的預設訊號成功驅動電視（NEC）與冷氣（日立 AC344 長指令）；G1 時冷氣波形未量測（裝置端編碼器包絡線後於 Task 21 `4.13(b)`、PR #12 `e308569` 關閉）。
- **Muse 發射：PASS**（`BetaRail-tx2`）。三次經授權的 Muse `ir.send` 成功驅動目標裝置；發射回覆僅回報「已送出」，絕不宣稱家電狀態。
- **伴侶功能一致性：PASS**（`Beta` 映像：畫面顯示屬 OWNER-REPORTED，PTT 流程屬 VERIFIED）；部分與未執行項目見 gate record。
- **測試映像與證據等級：** 兩項 PASS 的家電反應屬 OWNER-REPORTED，日誌計數器屬 VERIFIED（`sent` 10–17、`send_failed` 0、EXT_5V 已釋放、無重開機）；PR #7 合併 head `BetaRail-tx3`（`279d264`）僅離線驗證，無實機紀錄。
- **IR 接收與學習（G1 內建接收器）：DEGRADED，已在 `BetaRail` 由外接接收器取代。** 實測單位的內建接收路徑只回傳短脈衝，標準 NEC 學習失敗（Task 20 interval-decode fallback 仍留在獨立分支）；日常 NEC 與冷氣 AC344 學習皆改由外接 Grove IR 接收器執行（Task 23、24）。
- **v2 目標（owner，2026-12-23）：Muse 的家電 IR 橋接器。** StickS3 固定擺放於一處，讓 Muse 透過 IR 控制家電；本機介面作為設定、授權與離線備援。v2 範圍已凍結，後續構想留待 v3。
- **已取消（owner，2026-12-23）：** BMI270 動作服務、對應 Muse 指令與閘門（Task 8、11、12；Task 22 確認固定 SDK `6649734` 無裝置主動推送事件至 Muse 的支援路徑，Muse 伺服器端未驗證，[`docs/v2/muse-device-events.md`](docs/v2/muse-device-events.md)）、Motion Lab 與計時器（Task 9）、設定檔與規則（Task 13）、情境（Task 14）、G3（Task 15）與暫時性 WASM app（Task 18）。
- **超出 v2 範圍（owner，2026-12-23；v3 候選）：** BLE HID（Task 16）、Grove 感測器（Task 17）與 G4（Task 19）。

**PR #12、#13、#14、#15 合併後狀態（2026-12-27；frozen v2 範圍已完工）。**

- **外接 IR 接收器（Task 23，PR #13 `8eeb495`，[`docs/v2/ir-ext-rx.md`](docs/v2/ir-ext-rx.md)）：** 核心實機驗證 **PASS**（10 秒閒置、30 / 50 / 100 cm 單鍵 NEC 學習、取消、AC344 dump）。三用電錶電壓／電流與其餘選配檢查仍為 **NOT RUN**。
- **外接 IR 發射器（Task 21，PR #12 `e308569`，[`docs/v2/ir-ext-tx.md`](docs/v2/ir-ext-tx.md)）：** `4.13(b)` 波形等效 **PASS**（`BetaRail-extio4` 24/24 全數通過）；`4.13(a)` 剩餘項目與 `4.13(d)` 三用電錶 min-hold（owner 於 2026-12-27 waiver 放行合併）持續列管。
- **實機學習長指令（Task 24，PR #15 `460dd11`，[`docs/v2/ir-learn-long.md`](docs/v2/ir-learn-long.md)）：** **DONE** — store 升級 schema 1→2（`868 B`），正式 26°C `requirements.md` 4.19 **C1–C4 PASS**（4 筆全數 `diffs=[]`；RF09T1 即時分鐘時鐘 `(39,40)/(41,42)` 已獲 owner 核准狹義例外）、C5 已紀錄，冷開機 NVS 讀回與 slot 回收驗證通過，Menu `ir12` ON + Muse `ir.send` `ir13` OFF 實機冷氣作動 **PASS**（2/2；另有先前 25°C 預測 3/3）。**回退提醒：** 刪除單筆長指令不會縮小 schema-2 blob 或把 `buf[4]` 降回 1；若需回退至 schema-1 韌體，必須還原升級前完整 Flash 備份或清空後重學。
- **Task 20（內建 RX 區間解碼）：** 日常使用已被外接接收器（Task 23）取代，仍保留於獨立分支作為 fallback。Task 22 已完成；Task 8、9、11–15、18 已取消；Task 16、17、19 超出 v2 範圍。詳見 [`.kiro/specs/jellii-unleashed/tasks.md`](.kiro/specs/jellii-unleashed/tasks.md)。

**安全規則（完整清單見 [`AGENTS.md`](AGENTS.md)）。**

- EXT_5V 供電預設關閉，任何路徑結束皆會釋放，且僅允許於 `BetaRail`（ADR-6：PMIC 讀改寫皆在 board lock 下執行）。
- 所有功能旗標預設關閉；v1 行為不變。
- IR 絕不接受遠端提供的原始波形、位元組或掃頻；除了 NEC 與內建固定長指令外，僅允許透過本機接收器自學並儲存的長指令（Task 24，PR #15 `460dd11`），由選單或經授權的 Muse `ir.send` 送出。
- 刷寫、抹除或修改分割表前必須先完成並驗證完整 Flash 備份，且由 owner 明確核准；建置腳本絕不會自動刷機。
- 儲存庫禁止包含任何憑證、Wi-Fi 名稱、裝置識別碼或未遮蔽的序列日誌；每次 commit 前皆需通過 secret scan。

**建置與測試（ESP-IDF v6.0.3，詳見 [`docs/v2/toolchain.md`](docs/v2/toolchain.md)；不會自動刷機）：**

~~~powershell
.\scripts\v2\Invoke-AmusantBuildAwake.ps1 -Variant BetaRail
~~~

`Beta` 與 `BetaRail` 使用的繁體中文字型由 `scripts\v2\Prepare-NotoTcFont.ps1` 產生，會將固定版本工具安裝至忽略追蹤的快取目錄，每次執行前需獲 owner 核准。測試：`python -m unittest discover -s tests/v2 -p "test_*.py"`。

**Session 工具組**（`scripts\v2\session\`，由 owner 執行，詳見 [`docs/v2/session-toolkit.md`](docs/v2/session-toolkit.md)）：`Backup-Flash.ps1 -OutDir <BACKUP_DIR>`（兩次完整 Flash 讀取並比對 SHA-256）、`Flash-Image.ps1`（僅刷寫四個指定映像、驗證固定雜湊、需手動輸入 `FLASH`）、`Capture.ps1 -Tag <name>`（唯讀監聽序列紀錄）與 `summarize.py`（遮蔽摘要）。還原說明：[`docs/v2/restore-test.md`](docs/v2/restore-test.md)。備份檔含憑證，請將 `<BACKUP_DIR>` 置於儲存庫之外。

**文件索引（皆位於 [`docs/v2/`](docs/v2/)）：**

| 主題 | 文件 |
| --- | --- |
| G1 驗收紀錄與判決 | [`gate-g1.md`](docs/v2/gate-g1.md)、[`gate-g1-review.md`](docs/v2/gate-g1-review.md) |
| IR 服務、租約與接收限制 | [`ir-service.md`](docs/v2/ir-service.md) |
| 訊號儲存區與 Tools 選單 | [`ir-store-ui.md`](docs/v2/ir-store-ui.md) |
| Muse `ir.list` / `ir.send` | [`ir-muse.md`](docs/v2/ir-muse.md) |
| 內建發射預設集與長指令 | [`ir-tx-presets.md`](docs/v2/ir-tx-presets.md) |
| 外接 IR 接收器（Task 23） | [`ir-ext-rx.md`](docs/v2/ir-ext-rx.md) |
| 外接 IR 發射器（Task 21） | [`ir-ext-tx.md`](docs/v2/ir-ext-tx.md) |
| 實機學習長指令（Task 24） | [`ir-learn-long.md`](docs/v2/ir-learn-long.md) |
| 裝置主動事件調查（Task 22） | [`muse-device-events.md`](docs/v2/muse-device-events.md) |
| Raw dump（有線序列埠） | [`ir-raw-dump.md`](docs/v2/ir-raw-dump.md) |
| 伴侶 Patch 移植 | [`companion-beta.md`](docs/v2/companion-beta.md) |
| 建置、固定版本與工具鏈 | [`build-baseline.md`](docs/v2/build-baseline.md)、[`build-g1-ir.md`](docs/v2/build-g1-ir.md)、[`toolchain.md`](docs/v2/toolchain.md) |
| Session 工具與還原 | [`session-toolkit.md`](docs/v2/session-toolkit.md)、[`restore-test.md`](docs/v2/restore-test.md) |
| G0 基礎（歷史紀錄） | [`foundation-audit.md`](docs/v2/foundation-audit.md)、[`gate-g0.md`](docs/v2/gate-g0.md) |
| 規格文件 | [`.kiro/specs/jellii-unleashed/`](.kiro/specs/jellii-unleashed/) |

## 授權與第三方來源

原創程式碼、Patch、文件與原創刺蝟美術依 [Apache-2.0](LICENSE) 授權；官方 Muse Gadget SDK 保留原著作權與授權，Noto TC 衍生字型依 [SIL OFL 1.1](licenses/NotoSansCJKtc-OFL.txt) 授權。完整出處詳見 [NOTICE](NOTICE)與[官方 SDK 差異說明](docs/upstream-differences.md)。

## 參考資料

- [Muse Gadget SDK — 官方 StickS3／刷機說明](https://github.com/facebookincubator/muse-gadget-sdk/blob/main/esp32/devices/README.md)
- [Muse Gadget SDK — ESP32 README](https://github.com/facebookincubator/muse-gadget-sdk/blob/main/esp32/README.md)
- [官方原生語音設定](https://github.com/facebookincubator/muse-gadget-sdk/blob/main/esp32/components/muse/Kconfig)
- [上游即時語音問題 #310](https://github.com/facebookincubator/muse-gadget-sdk/issues/310)

**PoC 狀態（2026-11-13）：** Noto TC、ElevenLabs 與原創刺蝟已整合，核心 StickS3 實機流程通過驗收。**原生即時語音仍受 HTTP 404 阻擋**；完整 Flash 還原尚未進行實機測試。
