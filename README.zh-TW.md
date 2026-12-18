# Muse-Amusant

繁體中文 | [English](README.md)

Muse-Amusant 是以 [Muse Gadget SDK 官方專案](https://github.com/facebookincubator/muse-gadget-sdk)為基礎，針對 **M5Stack StickS3（ESP32-S3）**開發的實驗性韌體。它提供以按住說話（PTT）為主的半雙工 Muse Agent 語音互動，並針對 StickS3 的記憶體、繁體中文字幕、語音回覆與動畫介面進行調整。

本專案**不是直接複製官方 SDK，也不是官方 Muse 產品**。建置流程會取得固定版本的上游原始碼，再套用可獨立審查的 StickS3 修正檔；配對、Muse Link 與 Voice Note 的基本通訊流程仍由官方 SDK 提供。


> **v2（實驗性，開發中）。** 另有一條獨立、需主動啟用的工作線「Jellii Unleashed」（Amusant v2），位於 `components/amusant/`、`patches/v2/`、`scripts/v2/` 與 `docs/v2/`。它不會改變下方所述的 v1 建置，且所有 v2 功能預設關閉。詳見 [`docs/v2/`](docs/v2/) 與 [`AGENTS.md`](AGENTS.md)。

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

## 授權與第三方來源

原創程式碼、Patch、文件與原創刺蝟美術依 [Apache-2.0](LICENSE) 授權；官方 Muse Gadget SDK 保留原著作權與授權，Noto TC 衍生字型依 [SIL OFL 1.1](licenses/NotoSansCJKtc-OFL.txt) 授權。完整出處詳見 [NOTICE](NOTICE)與[官方 SDK 差異說明](docs/upstream-differences.md)。

## 參考資料

- [Muse Gadget SDK — 官方 StickS3／刷機說明](https://github.com/facebookincubator/muse-gadget-sdk/blob/main/esp32/devices/README.md)
- [Muse Gadget SDK — ESP32 README](https://github.com/facebookincubator/muse-gadget-sdk/blob/main/esp32/README.md)
- [官方原生語音設定](https://github.com/facebookincubator/muse-gadget-sdk/blob/main/esp32/components/muse/Kconfig)
- [上游即時語音問題 #310](https://github.com/facebookincubator/muse-gadget-sdk/issues/310)

**PoC 狀態（2026-11-13）：** Noto TC、ElevenLabs 與原創刺蝟已整合，核心 StickS3 實機流程通過驗收。**原生即時語音仍受 HTTP 404 阻擋**；完整 Flash 還原尚未進行實機測試。
