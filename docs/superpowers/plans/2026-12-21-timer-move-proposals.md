# Timer Move Proposals Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** On a timer conflict, epgd proposes moving one timer to another VDR and the WebIf moves it with one click; the timer dialog warns before saving a timer that would cause a conflict; a per-VDR option keeps a tuner free for live TV.

**Architecture:** The what-if calculation extends `cTunerCheck` (pure, no DB) and is wrapped by new `cSearchTimer` functions that load timers, tuners and VDR state from the DB. epghttpd exposes the proposals in `data/timerconflicts` and adds `data/check-timer` and `data/move-timer`. The WebIf only displays and calls. epg2vdr publishes the new option in `vdrs.keeplivetuner`.

**Tech Stack:** C++17 (epgd/epghttpd, VDR 2.x plugin), MariaDB via epgd's `cDbTable`/`cDbStatement`, jansson JSON, jQuery ES modules in `http/www/js`.

**Spec:** `docs/superpowers/specs/2026-12-21-timer-move-proposals-design.md`

## Global Constraints

- epgd worktree `/usr/local/src/user/epgd-conflict`, branch `pr/timer-move-proposals`.
- epg2vdr: new branch `pr/keep-live-tuner` from `pr/common-recordings`, worktree `/usr/local/src/user/epg2vdr-livetuner`.
- Code and comments English, horchi's style (3-space indent, `//***` banners, `tell()` logging, `yes`/`no`, `na`).
- UI texts German in `http/www/lang/de.js`; plugin texts via `tr()` with `po/de_DE.po`.
- No fixed values in code where a setting exists (`timerWakeupHours`, `WAKEUPHOURS`).
- No reception kinds in code: only devices, bond groups, bond keys and channel reception from `vdrdevices`/`vdrchannels`.
- Schema only in `configs/epg.dat`; the plugin never creates tables or columns.
- Missing `KEEPLIVETUNER` value (old epg2vdr) = 0.
- Live-TV rule (verbatim from spec): for **every** channel the VDR receives there is a free tuner which receives it; a tuner is free only if its whole bond group is free. Applies to IPTV too.
- Running VDR = `vdrs.STATE = 'attached'`; everything else is switched off.
- Nothing is pushed, installed or published by this plan.

## Review Focus

1. A target VDR that published no devices, or runs an old epg2vdr without `KEEPLIVETUNER` → never proposed, never a crash; old VDR counts as keeplivetuner 0. (Task 2 test `fitNoDevices`)
2. A switched-off target with timer `WAKEUPHOURS = 0` or without `vdrs.MAC` → listed with reason, no button. (Task 2 test `fitNoWakeup`)
3. Conflict of three timers where removing one is not enough → no proposal, every option `solves = false`. (Task 1 test `threeNeedTwoMoves`, Task 2 test `noSingleMove`)
4. `data/move-timer` for a timer that was deleted or moved meanwhile → HTTP 404 with message, no new row. (Task 3 step)
5. Target VDR that doesn't receive the channel → reason `channel`, no button. (Task 2 test `fitUnknownChannel`)

---

### Task 0: Base the branch on the configurable wakeup hours

**Files:** merge only.

- [ ] **Step 1:** `git -C /usr/local/src/user/epgd-conflict merge pr/webif-timer-defaults`. The only conflict is `webstore.c`; resolve it exactly as `all-fixes` does: `git show all-fixes:webstore.c` holds the merged hunk (both the wakeup default and the conflict check parts).
- [ ] **Step 2:** `cd /usr/local/src/user/epgd-conflict && make -j4 2>&1 | grep -E 'error|warning: unused' ; echo rc=$?` — no errors.
- [ ] **Step 3:** Commit the merge (`Merge pr/webif-timer-defaults into pr/timer-move-proposals`).

### Task 1: Live-TV rule and what-if result in cTunerCheck

**Files:**
- Modify: `lib/tunercheck.h`, `lib/tunercheck.c`
- Create: `contrib/tunercheck-test/test.cc`, `contrib/tunercheck-test/run.sh`

**Interfaces:**
- Produces:
  - `enum cTunerCheck::Result { trOk, trUnknownChannel, trConflict, trNoLiveTuner };`
  - `void cTunerCheck::setKeepLiveTuner(bool keep);`
  - `Result cTunerCheck::check(const std::string& channelId, const std::set<std::string>& parallel, std::set<std::string>& involved) const;`
  - `getConflict()` stays, now `{ std::set<std::string> s; return check(channelId, parallel, s) >= trConflict ? s : std::set<std::string>{}; }`.

- [ ] **Step 1: Write the failing tests** in `contrib/tunercheck-test/test.cc` (own `main`, prints `N passed, M failed`, exit 1 on failure). Models:
  - *two cables*: devices 1,2 group 1; 3,4 group 2; 5 group 0. Channels `Sa` (transponder `T1`, key `H/low`) and `Sa2` (`T4`, `H/low`), `Sb` (`T2`, `H/high`), `Sc` (`T3`, `V/low`) on devices 1–4; `Ix` (`I1`, key `""`) only on device 5.
  - *one cable*: devices 1,2 group 1; 3 group 0; same channels on 1,2 resp. 3.

  Cases (`keep` = setKeepLiveTuner):
  - `liveOneCableUsed`: two cables, keep, `check("Sa", {})` → `trOk`.
  - `liveSameKeyShares`: two cables, keep, `check("Sa2", {"Sa"})` → `trOk` (both on group 1).
  - `liveBothCables`: two cables, keep, `check("Sb", {"Sa"})` → `trNoLiveTuner`, involved `{"Sa","Sb"}`.
  - `liveWithoutKeep`: two cables, no keep, `check("Sb", {"Sa"})` → `trOk`.
  - `liveIptvUsed`: two cables, keep, `check("Ix", {})` → `trNoLiveTuner`, involved `{"Ix"}`.
  - `liveOneCable`: one cable, keep, `check("Sa", {})` → `trNoLiveTuner`, involved `{"Sa"}`.
  - `deviceConflictFirst`: one cable, no keep, `check("Sb", {"Sa"})` → `trConflict`, involved `{"Sa","Sb"}`.
  - `unknownChannel`: `check("Zz", {"Sa"})` → `trUnknownChannel`, involved empty.
  - `threeNeedTwoMoves`: one cable, keep, `check("Sc", {"Sa","Sb"})` → `trConflict`, involved `{"Sa","Sb","Sc"}`.
  - `randomLive`: 200000 random models as in the step 2 brute-force test (`/usr/local/src/user/CLAUDE_TMP/tcc-test/unit.cc`, copy its generator), keep random; brute force over all device assignments: conflict-free and (if keep) some assignment leaves free whole groups / unbonded devices whose receptions cover every known channel. Expect 0 mismatches with `check() == trOk`.
- [ ] **Step 2:** `run.sh`: `g++ -std=c++17 -Wall -I. contrib/tunercheck-test/test.cc lib/tunercheck.c -o "${TMPDIR:-/usr/local/src/user/CLAUDE_TMP}/tunercheck-test" && "${TMPDIR:-/usr/local/src/user/CLAUDE_TMP}/tunercheck-test"`. Run it → compile error (no `check`).
- [ ] **Step 3: Implement.**
  - `isReceivable`, `tryGroups`, `assignDevices`, `assignDevice` get `const std::set<int>& excluded`; excluded devices are skipped in `assignDevice`.
  - `check()`: unknown `channelId` → `trUnknownChannel`. Device check as today on the competing demands → `trConflict` with today's involved set. Then, if `keepLiveTuner`, `isLiveFree(getDemands(all))` on **all** demands (IPTV timers matter here) → else `trNoLiveTuner`.
  - `bool isLiveFree(const Demands& demands) const`: units = each bond group (group > 0) and each unbonded device. For every subset of units in increasing size: if the devices of the subset receive every known channel and `isReceivable(demands, devicesOf(subset))` → true. Unit count is small (≤ 8 on real VDRs), 2^n is fine.
  - Involved for `trNoLiveTuner`: `{channelId}` plus every channel of `all` whose removal makes `isLiveFree` true; if none, all of `all`.
- [ ] **Step 4:** `contrib/tunercheck-test/run.sh` → `10 passed, 0 failed` (random case counts as one).
- [ ] **Step 5:** Commit `Keep a tuner free for live TV in the tuner check`.

### Task 2: Fit check, proposals and the live-TV option in epgd

**Files:**
- Modify: `configs/epg.dat` (table `vdrs`, after `USECOMMONRECFOLDER`): `KEEPLIVETUNER        ""  keeplivetuner        UInt         1 Data,`
- Modify: `lib/searchtimer.h`, `lib/searchtimer.c` (`cTccTimer`, `cTccConflict`, `readTccTimers`, `loadTuners`, `getTimerConflicts`, mail text)
- Create: `lib/tccfit.h`, `lib/tccfit.c` (no DB types: the structs below and `evalFit`), add `tccfit.o` to `LIBOBJS` and a dependency line in `lib/Makefile` next to `tunercheck.o`
- Test: `contrib/tunercheck-test/test.cc` (links `lib/tccfit.c` and `lib/tunercheck.c` only)

**Interfaces:**
- Consumes: Task 1 `cTunerCheck::check`, `setKeepLiveTuner`.
- Produces (`cTccTimer` and `cTccConflict` move from `cSearchTimer` to `lib/tccfit.h`; `cSearchTimer` keeps `using cTccTimer = ::cTccTimer;` and `using cTccConflict = ::cTccConflict;` so `webdo.c` stays unchanged):
  - `cTccTimer` gains `int wakeupHours {na};` (NULL → `na`) and `bool fromAny {false};` (its search timer has VDR `any`).
  - `cTccConflict` gains `int kind {ckDevices};` with `enum { ckDevices, ckLiveTuner };`.
  - `struct cTccVdr { std::string uuid, name; bool running {false}; bool hasMac {false}; };`
  - `struct cTccFit { std::string vdrUuid, vdrName; bool fits {false}; std::string reason; bool wakeup {false}; std::vector<cTccTimer> conflicting; };` — `reason` one of `""`, `"devices"` (no published devices), `"channel"`, `"conflict"`, `"livetuner"`, `"wakeup"`.
  - `struct cTccOption { long timerId {0}; cTccFit fit; bool solves {false}; };`
  - `int getTimerConflicts(std::vector<cTccConflict>& conflicts, std::map<long,std::vector<cTccOption>>* options = nullptr, std::map<long,int>* proposals = nullptr);` — maps keyed by the conflict's index in `conflicts`. (Exact container choice is the builder's; keep one call that loads the DB once.)
  - `int checkTimerFit(const cTccTimer& timer, long ignoreId, std::vector<cTccFit>& fits);` — one entry per VDR with devices, the timer's own VDR first.

  - `cTccFit evalFit(const cTccVdr& vdr, cTunerCheck& tuners, const cTccTimer& timer, const std::vector<cTccTimer>& vdrTimers, long ignoreId);` (free function, `lib/tccfit.c`); the caller resolves `timer.wakeupHours == na` to the parameter `timerWakeupHours` before the call.
  - `bool solvesConflict(cTunerCheck& tuners, const cTccConflict& conflict, const std::vector<cTccTimer>& vdrTimers, long withoutId);` (free function, `lib/tccfit.c`).

- [ ] **Step 1: Write the failing tests** in `contrib/tunercheck-test/test.cc` (models of Task 1):
  - `fitNoDevices`: `cTunerCheck` without devices → reason `"devices"`, `fits = false`.
  - `fitUnknownChannel`: reason `"channel"`.
  - `fitNoWakeup`: off VDR, `wakeupHours = 0` → reason `"wakeup"`; off VDR without MAC → `"wakeup"`; off VDR, `wakeupHours = na`, MAC set → `fits = true`, `wakeup = true`.
  - `fitConflict`: running VDR, one cable, timer `Sb` 20:00–21:00 against an existing `Sa` 20:30–22:00 → reason `"conflict"`, `conflicting` = the `Sa` timer (the start inside the window counts).
  - `fitIgnoresItself`: same as `fitConflict`, but the existing timer is `ignoreId` → `fits = true`.
  - `noSingleMove`: three-timer device conflict on one cable (`Sa`, `Sb`, `Sc`) → `solvesConflict` false for each of the three.
- [ ] **Step 2:** run → fails to compile.
- [ ] **Step 3: Implement.**
  - `readTccTimers`: fill `wakeupHours` from `WAKEUPHOURS` and `fromAny` (search timer `AUTOTIMERID` → its `VDRUUID == "any"`, look up once per autotimer id via `selectSearchTimerById`).
  - New `void readTccVdrs(std::map<std::string,cTccVdr>& vdrs)` over `vdrs`; `running = STATE == "attached"`, `hasMac = !isEmpty(MAC)`.
  - `loadTuners` additionally `tuners.setKeepLiveTuner(vdrDb KEEPLIVETUNER > 0)` (read the vdrs row by UUID; NULL → 0).
  - `getTimerConflicts`: use `check()`; `trNoLiveTuner` → `kind = ckLiveTuner`, timers = involved.
  - `evalFit`: no devices → `"devices"`; check points are `timer.startTime` and every start of a `vdrTimers` entry inside `(timer.startTime, timer.endTime)`; at each point `parallel` = channels of the timers running then (without `ignoreId`); first non-`trOk` result decides the reason (`trUnknownChannel` → `"channel"`, `trConflict` → `"conflict"`, `trNoLiveTuner` → `"livetuner"`), `conflicting` = the timers of the involved channels. Off VDR: `wakeup = true`; `timer.wakeupHours == 0` or `!vdr.hasMac` → `"wakeup"`.
  - `solvesConflict`: the conflict's VDR passes `check()` at `conflict.startTime` with the running timers minus `withoutId`.
  - Options per conflict: every conflict timer × every other VDR with devices: `evalFit(...)` and `solvesConflict(...)`.
  - Proposal: first option with `fits && solves`, sorted by `fromAny` first, then running before off, then fewer target timers overlapping `[start, end)`; none → `-1`.
  - Mail: a `ckLiveTuner` conflict gets the head suffix ` (no tuner free for live TV)`.
- [ ] **Step 4:** `contrib/tunercheck-test/run.sh` → `16 passed, 0 failed`; `make -j4` in the worktree → no errors.
- [ ] **Step 5:** Commit `Check where a timer fits and propose moves for conflicts`.

### Task 3: epghttpd endpoints

**Files:**
- Modify: `httpd.c` (URL table, dispatch), `httpd.h`, `webdo.c` (`doTimerConflicts`), `webstore.c` (new `storeMoveTimer`, `doCheckTimer`)

**Interfaces:**
- Consumes: Task 2 `getTimerConflicts(conflicts, &options, &proposals)`, `checkTimerFit`.
- Produces (JSON):
  - `GET data/timerconflicts`: each conflict additionally `"kind": "devices"|"livetuner"`, `"proposal": <index or -1>`, `"options": [{ "id", "vdruuid", "vdrname", "fits", "reason", "wakeup", "solves" }]`.
  - `POST data/check-timer` (right `umTimerEdit`): body = the save-timer data of the dialog (`id`, `vdruuid`, `channelid`, `eventid` or `day`+`starttime`+`endtime`, `weekdays`, `wakeuphours`). Response `{ "fits": bool, "reason", "conflicts": [timers like timerconflicts], "alternatives": [{ "vdruuid", "vdrname", "wakeup" }] }`. `vdruuid` empty or `any`: `fits` = it fits on at least one VDR, no alternatives. Weekly timer without `day`: `fits = true` (step 2 checks the next run only).
  - `POST data/move-timer` (right `umTimerEdit`): `{ "id", "vdruuid" }` → `cDbRow` with only `ID`, `VDRUUID`, `SOURCE = "webif"` into the existing `modifyCreateTimer(cDbRow*)`; unknown id → 404 `"Timer (<id>) not found"`; unknown or same VDR → 400.
- [ ] **Step 1:** Create `contrib/tunercheck-test/fit-test.sh`: start the test epghttpd (as in step 2, `CLAUDE_TMP/tcc-test`), assert with `jq`: the 23.12. DMAX conflict has `proposal >= 0` and its option names a VDR other than the conflict's; `check-timer` for a copy of timer 13371 on its own VDR → `fits == false`, `alternatives | length >= 1`; `move-timer` with id 999999999 → HTTP 404.
- [ ] **Step 2:** run → fails (fields missing).
- [ ] **Step 3:** implement as specified.
- [ ] **Step 4:** `fit-test.sh` passes; `move-timer` on the test DB creates exactly one `ACTION='C'` row with the target VDR and sets the old row `ACTION='D'`, `DONEID` unchanged (check with a `select`).
- [ ] **Step 5:** Commit `epghttpd: proposals, fit check and move of timers`.

### Task 4: WebIf conflict display with proposals

**Files:**
- Create: `http/www/js/conflictProposal.js` (renders proposal line + options for one conflict, used by both pages)
- Modify: `http/www/js/data.js` (`moveTimer(id, vdruuid)` posting `data/move-timer`, then `$(window).trigger('timers:changed')`), `http/www/js/pages/overview.js` (`conflictList`), `http/www/js/pages/timers.js` (`timerStateCell`), `http/www/lang/de.js`, `http/www/css` file that holds `.ov-list` (only if new classes are needed)

**Interfaces:**
- Consumes: Task 3 `data/timerconflicts` fields, `data/move-timer`.
- Texts (`de.js`, `tr.pages.timerList`): `proposal: 'Vorschlag'`, `moreOptions: 'Andere Möglichkeiten'`, `move: 'Verschieben'`, `woken: 'wird geweckt'`, `noProposal: 'Kein einzelner Timer löst den Konflikt'`, `liveTuner: 'Kein Tuner für Live-TV frei'`, `reasons: { devices: 'VDR meldet keine Geräte', channel: 'Sender nicht empfangbar', conflict: 'Konflikt mit $timers$', livetuner: 'Kein Tuner für Live-TV frei', wakeup: 'Kann nicht geweckt werden' }`.
- [ ] **Step 1:** Overview card per conflict: after the timers a line `Vorschlag: <title> → <VDR>[ (wird geweckt)]` with button `Verschieben`; below a collapsed `Andere Möglichkeiten` list: every option; `fits && solves` with button, others with the reason text and no button. `kind == 'livetuner'` shows `Kein Tuner für Live-TV frei` under the day line.
- [ ] **Step 2:** Timer list state cell: the same proposal line and options (from `conflictProposal.js`) for each conflict the timer belongs to; `conflictsOf()` in `data.js` must then return the conflicts, not only the other timers.
- [ ] **Step 3:** Verify in the test WebIf (port of the step 2 test httpd): 23.12. conflict shows the proposal, clicking `Verschieben` moves it, the conflict disappears after reload; `node --check` on all changed JS files.
- [ ] **Step 4:** Commit `webif: proposals to move a timer of a conflict`.

### Task 5: Warning in the timer dialog

**Files:**
- Modify: `http/www/js/timerDialog.js` (save button of `openTimerDialog`, around line 418), `http/www/lang/de.js`

**Interfaces:**
- Consumes: Task 3 `data/check-timer`.
- Texts (`tr.pages.timer`): `conflictTitle: 'Timerkonflikt'`, `conflictText: 'Der Timer kann auf $vdr$ nicht aufgenommen werden:'`, `saveOn: 'Auf $vdr$ speichern'`, `saveAnyway: 'Trotzdem speichern'`, `fitsNowhere: 'Der Timer passt auf keinen VDR.'`.
- [ ] **Step 1:** Save click: `getData()`, then `post('data/check-timer', data)`. `fits` → `saveTimer(data)` as today. Not fits → dialog with the reason/conflicting timers, one button per alternative (`saveOn`, first = proposal) which sets `data.vdruuid` and saves, `saveAnyway`, and `tr.cancel`. A failing check request → toast the error and save as today (the check must never block saving).
- [ ] **Step 2:** Verify in the test WebIf: new timer on vdrserver for the DMAX event of 13371 → warning with `Auf yavdrbox speichern`; choosing it creates the timer on yavdrbox; a conflict-free timer saves without dialog.
- [ ] **Step 3:** Commit `webif: warn about a conflict when saving a timer`.

### Task 6: Option „Tuner für Live-TV freihalten“ in epg2vdr

**Files (worktree `/usr/local/src/user/epg2vdr-livetuner`, branch `pr/keep-live-tuner` from `pr/common-recordings`):**
- Modify: `plgconfig.h` (`int keepLiveTuner {no};`), `epg2vdr.c` (setup item after `Have Common Recordings Folder (NAS)`, `Store()`, `SetupParse` key `KeepLiveTuner`), `update.c` (attach: `vdrDb->setValue("KEEPLIVETUNER", Epg2VdrConfig.keepLiveTuner);` next to `USECOMMONRECFOLDER`; immediate write on change), `update.h`, `po/de_DE.po`, `README`

**Interfaces:**
- Produces: `vdrs.keeplivetuner` = 0/1, written at attach and right after a change in the setup.
- [ ] **Step 1:** `cMenuEditBoolItem(tr("Keep a tuner free for live TV"), &data.keepLiveTuner)`; `po/de_DE.po`: `msgstr "Tuner für Live-TV freihalten"`.
- [ ] **Step 2:** On change: generalize the trigger of `updateRecFolderOption` into `updateVdrOptions()` which writes `USECOMMONRECFOLDER` and `KEEPLIVETUNER`; keep the recording reload only for a changed rec folder option (`commonRecFolderOptionChanged()` keeps its effect, new `vdrOptionChanged()` only triggers the write).
- [ ] **Step 3:** README: the help text from the spec („Ein Tuner bleibt für Live-TV frei. Bei gebündelten Tunern (ein Kabel für mehrere Tuner) bleiben alle Tuner dieses Kabels frei.“) in English and German; VDR setup pages have no help texts.
- [ ] **Step 4:** `make -j4` against the installed VDR headers → no errors, `make i18n` without new warnings.
- [ ] **Step 5:** Commit `Add the option to keep a tuner free for live TV`; merge into `fix/eventid-no-writeback`.

### Task 7: Whole-branch check

- [ ] **Step 1:** Merge `pr/timer-move-proposals` into `all-fixes` (main checkout) and build: `make -j4` → no errors.
- [ ] **Step 2:** `contrib/tunercheck-test/run.sh` and `fit-test.sh` pass on `all-fixes`.
- [ ] **Step 3:** Fresh reviewer (agent) over both branches against the spec; fix findings.
- [ ] **Step 4:** Stop. Build of the packages, installation (epgd before epg2vdr), push and publishing only after the user's yes.
