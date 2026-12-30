# Muse-Amusant V2.1 ｜工作筆電 AGY Desktop 操作指引

Rev 1.0 · Windows · 對應 [Muse-Amusant-V2.1-AGY-SPEC.md](Muse-Amusant-V2.1-AGY-SPEC.md) Rev 1.1

**目前只接 BUILD_ONLY。不得開啟 COM、探測裝置、備份、刷寫、重新配對、還原、操作家電或送出 Muse 測試訊息。** 沒有工單時只查詢，不自選最新版本。硬體章節留待 Arthur 日後另行開放 M5。

## Arthur 的啟動口令

> 接手 Muse-Amusant 的待辦。請讀 V2.1 Spec 和 Desktop 指引，從 GitHub Draft PR 補讀尚未結案的工單。這輪只做 BUILD_ONLY，完成後把脫敏結果回到原 PR。不要動裝置。

這句話只啟動本輪離線工作。以後即使啟動 M5，接單也不代表獲准刷機。

## 1 ｜先找工作單

1. 在 [下游 PR](https://github.com/smallgun01/Muse-Amusant/pulls) 查找 N100 agy-cli 在升級 PR 的 request 留言。可由既有 Switchboard 通知跳轉。核對派單身分、repo、base、完整 head、ref、mode、target、checks、inputs 和 evidence。缺規格或有多份互斥工單時回報 N100 釐清。
2. 查同 ref 的結果。已交卷只補通知。有人在執行就不重做。曾中斷時先查最後一筆本機紀錄和 PR，避免重複寫入。確認接手後依現有權限在原 PR 回覆「已接 ref …／run_id …／模式 …」。
3. 先核對 GitHub 當前 head。已換版就回 STALE。檢查該版本的 AGENTS.md、docs/v2/toolchain.md、docs/v2/session-toolkit.md、config/v2/sources.json 和測試範圍。N100 改程式，Desktop 只測試，不改分支、不自行修正、合併或開上游 PR。遇到錯誤，把第一個有效錯誤和重現條件交給 N100。

## 2 ｜在隔離目錄準備精確版本

保留原 V2 資料夾、SDK、.cache、bin、log 和備份。使用另一個乾淨的測試 clone。先確認 origin 是 smallgun01/Muse-Amusant，禁止在舊工作樹 reset 或 clean。以下 PowerShell 範例僅限測試 clone，填入數字 PR 與真實完整 SHA。逐步檢查，失敗即停。

~~~powershell
$Pr = Read-Host 'PR number'
$Expected = Read-Host 'Expected full head SHA'
if ($Pr -notmatch '^[1-9][0-9]*$' -or $Expected -notmatch '^[0-9a-fA-F]{40}$') { throw 'Invalid input' }
$Dirty = git status --porcelain
if ($LASTEXITCODE -ne 0 -or $Dirty) { throw 'Check lab clone' }
git fetch --no-tags origin "refs/pull/$Pr/head"
if ($LASTEXITCODE -ne 0) { throw 'Fetch failed' }
$Actual = git rev-parse FETCH_HEAD
if ($LASTEXITCODE -ne 0 -or $Actual -ne $Expected) { throw 'STALE' }
git switch --detach $Expected
if ($LASTEXITCODE -ne 0) { throw 'Checkout failed' }
git rev-parse HEAD
~~~

檢閱候選腳本差異後才在核准環境執行。不要從留言直接執行陌生命令。工作筆電若無法存取 repo 或缺工具，回 BLOCKED 並列出缺口。不要搬公司檔案、憑證或整套環境到 N100。

## 3 ｜BUILD_ONLY 到這裡交卷

- 依 Spec M2 使用現有 Windows PowerShell、ESP-IDF 與核准 host 工具。對照 manifest 和 Git SHA。按工單跑 Windows 補測及指定 variants。一次只建一個，保留完整 build report。全新字型生成另依 repo 授權。不要為了測試連接實體裝置。
- 候選完整建置只接受指定版本。記錄 SDK、IDF、patch、lock、設定及產物雜湊。由報告定位實際檔案，使用 PowerShell 的 Get-FileHash -Algorithm SHA256 交叉確認。報告 signed app、OTA 剩餘、partition、otadata、gate、測試數與 skips。無法量測 runtime RAM 時填 NOT_RUN。
- Lazy BLE 的 A/B 必須按 Spec M3 使用獨立純上游來源與指定最小差異。缺任何一組來源或測試步驟就回報。不要把 BetaRail 當 B。兩組獨立保存，禁止混用映像。
- 到第 5 節交卷，hardware 一律 NOT_RUN。無論有無 USB、測試是否通過，結束本次工作。

## 4 ｜只有 Arthur 另行啟動 M5 才可閱讀執行本節

1. **確認批次。** 查 N100 新派的 HW_TEST、同 head 的 Muse 審查與建置證據、預期 image SHA-256、目標板與硬體配置。實際映像不同即停止，請 N100 重新核對。純上游 A/B 和 Amusant 整合分開。測項與樣本數依 Spec M5，不自行減少次數。
2. **請 Arthur 核准接觸裝置和備份。** 說明本次目標、範圍與是否影響現役 Hub。確認實機、外接負載及供電。獲准後才取得身份紀錄、完整新備份並驗證。依 repo 的 scripts/v2/restore/Get-DeviceIdentity.ps1 與 scripts/v2/session/Backup-Flash.ps1 分別處理。原工具不會自動完成兩件事。原始資料放 repo 外核准私人位置。
3. **單獨確認本次刷寫。** 列出 ref、板型、variant/arm、完整 app hash、其餘映像雜湊、備份驗證、還原準備與風險。當面等 Arthur 確認本次操作。核對最新 PR 與實體身份，不能只認 COM 編號。Flash-Image.ps1 本身不核對晶片身分。若中途換板、失聯、映像或版本改變就停，不能沿用批准。只使用該版適用且已核准的流程。工具不支援純 SDK 映像時回 BLOCKED，不繞過檢查。每次新刷寫皆重新確認。
4. **記錄測試。** 對已批准的批次，依 session-toolkit 先準備 Capture.ps1 再請 Arthur 操作。每次只給一個實體動作，說清預期結果。記錄 log 時間與 Arthur 實際觀察。裝置回送成功、接收器回授、家電確實反應分三欄。對純上游測試不使用 Amusant 專有命令。測試授權未涵蓋的 IR、解除配對、清除與還原另行確認。
5. **異常即停。** 身份不明、刷寫中斷、供電異常、過熱、反覆重啟、rail 未釋放或失去必要紀錄時停止後續動作。保存最後狀態並告知 Arthur。禁止自動補刷或還原。恢復方案由 Arthur 確認後才執行，保留原失敗證據。

## 5 ｜回原 PR，結束這一輪

交卷前再核對 head。沿用 Spec 的 result 欄位，附原 ref、run_id、時間與證據摘要。此例僅為模板。

~~~text
result | ref=<原工單> | run_id=<唯一值> | head=<完整 SHA> | UTC=<時間>
target=<variant 或 arm> | image_sha256=<完整值或未產生原因>
build=<PASS/FAIL/BLOCKED/NOT_RUN> | hardware=NOT_RUN | evidence=<脫敏摘要>
項目 | 預期 | 實際 | 結果 | 證據來源 | 下一步
<檢查> | <標準> | <觀察> | <結果> | <log 或 Arthur> | <處置>
~~~

- 公開前檢查不含帳號、裝置識別碼、私密路徑、網路名稱、Token、私人測試內容或原始 log。完整證據留在本機私人目錄。只回脫敏結果、hash 和可公開連結。不要為交卷新增 commit。
- 有既有 SB 權限時，以原 ref、摘要和 PR 留言連結通知 Muse 與 N100。無 SB 就到 PR 為止，由 N100 補讀。無 PR 寫權時按 Spec 的代貼流程。無回傳途徑就留存本地並標 DELIVERY_BLOCKED。
- 若 SHA 已過期，保留測試結果並註明 STALE。有人類觀察未完成就明列。不要把已發送當作已驗收。向 Arthur 簡報「測了什麼、結果、交卷連結、下一手」，不要求他再轉貼報告。
