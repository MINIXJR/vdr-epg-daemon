# Automatische Timer-Verteilung – Umsetzungsplan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Ziel:** epgd wählt für „Auto“-Timer einen VDR ohne Konflikt und verschiebt sie bei späteren Konflikten selbst.

**Aufbau:** Alle Entscheidungen (VDR wählen, Konflikte finden, Verschiebungen planen, Kopien beurteilen) sind Funktionen ohne Datenbank in `lib/tccfit`. `cSearchTimer` lädt die Daten einmal je Lauf und führt die Entscheidungen aus. `update.c` ruft das auf, `webstore.c` wählt den VDR für neue Timer.

**Technik:** C++17, MariaDB über `cDbTable`/`cDbStatement`, WebIf als jQuery-Module.

**Entwurf:** `docs/superpowers/specs/2026-12-23-timer-distribution-design.md`

## Globale Vorgaben

- Worktree `/usr/local/src/user/epgd-distribution`, Branch `pr/timer-distribution` von `all-fixes`.
- Code, Kommentare und Commits Englisch, horchis Stil (3 Leerzeichen, `//***`-Blöcke, `tell()`, `yes`/`no`, `na`). WebIf-Texte Deutsch (`de.js`, `help.de.js` sind die einzigen Sprachdateien).
- Parameter `epgd/timerDistribution`, `ptBool`, Vorgabe `"0"`. Aus = Verhalten unverändert.
- Eine Konstante für 15 Minuten: `tccCheckInterval` in `lib/tccfit.h`. Sie ersetzt auch den festen Wert in `update.c`.
- Keine neue Tabelle oder Spalte, keine Änderung an epg2vdr.
- Niemals `DELETE FROM timersdone WHERE state='C'`.
- Tests nur gegen die Test-Datenbank (Port 33077), dort `vdrs.svdrp = 0`, damit kein echter VDR benachrichtigt wird.
- Installieren, pushen und veröffentlichen gehört nicht zum Plan.
- Keine Namen aus Aufnahmepfaden in Dateien des Repositorys.

## Review-Schwerpunkte

1. Ziel lehnt die Kopie ab: Eintrag der Auftragshistorie wieder „C“, alter Timer unverändert, kein neuer Versuch auf demselben VDR. (Aufgabe 5)
2. epgd wird zwischen Kopie und Löschen neu gestartet: Der nächste Lauf erkennt das Paar und macht weiter. (Aufgabe 5)
3. User ändert oder löscht den alten Timer, während die Kopie noch offen ist: Die Änderung gewinnt, die Kopie wird zurückgezogen. (Aufgaben 3 und 5)
4. Sendung verschoben, während die Kopie offen ist: `checkTimers()` passt beide an oder lehnt beide ab, kein Timer mit alten Zeiten. (Aufgabe 5)
5. Zwei Timer desselben Suchtimer-Laufs zur gleichen Zeit: Der zweite sieht den ersten. (Aufgaben 1 und 4)

---

### Aufgabe 1: VDR für einen neuen Timer wählen

**Dateien:** Ändern `lib/tccfit.h`, `lib/tccfit.c`. Test `contrib/tunercheck-test/test.cc`.

**Schnittstellen, neu:**
- `struct cTccState { std::map<std::string,cTccVdr> vdrs; std::map<std::string,cTunerCheck> tuners; std::map<std::string,std::vector<cTccTimer>> timers; std::string order; long wakeupHours {0}; };`
- `std::string chooseVdr(cTccState& state, const cTccTimer& timer);` → UUID oder `"any"`
- `void addTimer(cTccState& state, const std::string& vdrUuid, cTccTimer timer);` hält die Liste nach `startTime` sortiert

- [ ] **Schritt 1: Tests schreiben.** Drei VDRs A, B, C, Reihenfolge `A,B,C`:
  - `chooseFirstFree`: alle frei → A
  - `chooseSkipsConflict`: A belegt → B
  - `chooseSkipsUnknownChannel`: A empfängt den Sender nicht → B
  - `chooseLiveTunerBeforeConflict`: A Konflikt, B nur `livetuner`, C Konflikt → B
  - `chooseConflictByOrder`: alle Konflikt → A
  - `chooseNeverUnwakeable`: A aus und nicht weckbar, B Konflikt, C ohne Geräte → B
  - `chooseNone`: niemand empfängt den Sender → `"any"`; keine Geräte → `"any"`
  - `chooseWithoutOrder`: Reihenfolge leer, A aus, B läuft mit Last 1, C läuft mit Last 0 → C
  - `chooseNotShared`: A `target = false` → B
  - `chooseSeesAdded`: Timer mit `addTimer()` auf A, zweiter zur gleichen Zeit auf anderem Transponder, A hat einen Tuner → B
- [ ] **Schritt 2:** `sh contrib/tunercheck-test/run.sh` → Übersetzungsfehler, `chooseVdr` fehlt.
- [ ] **Schritt 3: Umsetzen.** `evalFit()` je Ziel-VDR, sortiert nach: passt / `livetuner` / `conflict`, dann `vdrRank`, `running`, `load`. Alle anderen Gründe scheiden aus. `wakeupHours` `na` → `state.wakeupHours`.
- [ ] **Schritt 4:** `run.sh` → alle Tests bestehen, `0 failed`.
- [ ] **Schritt 5:** Commit `Choose the VDR for a timer without a fixed one`.

### Aufgabe 2: Konfliktsuche ohne Datenbank

**Dateien:** Ändern `lib/tccfit.h/.c`, `lib/searchtimer.h/.c`. Test `test.cc`.

**Schnittstellen, neu:**
- `std::vector<cTccConflict> findConflicts(cTccState& state);`
- `int cSearchTimer::loadTccState(cTccState& state);` füllt alles einschließlich `tccVdrOrder()` und `tccWakeupHours()`

- [ ] **Schritt 1: Tests:** `findTwo` (zwei Timer, ein Tuner → ein Konflikt mit beiden), `findSameStartOnce` (gleicher Start → nur einmal), `findSkipsNoDevices`, `findIgnoresUnknownChannel`.
- [ ] **Schritt 2:** `run.sh` → Übersetzungsfehler.
- [ ] **Schritt 3:** Die Schleife aus `getTimerConflicts()` unverändert nach `findConflicts()` verlegen. `getTimerConflicts()` und `checkTimerFit()` nutzen `loadTccState()`. Die `tell()`-Meldungen bleiben in `searchtimer.c`, soweit sie ohne Umbau möglich sind.
- [ ] **Schritt 4:** `run.sh` → bestanden. `make -j8` ohne Warnung. `contrib/tunercheck-test/fit-test.sh` und die Antwort von `data/timerconflicts` vor und nach dem Umbau vergleichen → identisch.
- [ ] **Schritt 5:** Commit `Find timer conflicts without database access`.

### Aufgabe 3: Verschiebungen planen

**Dateien:** Ändern `lib/tccfit.h/.c`, `readTccTimers()` in `lib/searchtimer.c`. Test `test.cc`.

**Schnittstellen, neu:**
- `const int tccCheckInterval {15 * 60};`
- `cTccTimer` zusätzlich: `long doneId {0}`, `std::string wantedVdr` (VDR des Suchtimers, `"any"` oder UUID, leer ohne Suchtimer), `bool byEpgd {false}` (`SOURCE` = `epgd`), `bool assumed {false}` (`ACTION` A und `STATE` P), `time_t inserted {0}`, `std::set<std::string> refusedBy`
- `struct cTccMove { cTccTimer timer; std::string toUuid; bool toFixed {false}; };`
- `std::vector<cTccMove> planMoves(cTccState state, time_t now);`
- `struct cTccCopy { enum Action { caWait, caDeleteOld, caWithdraw }; cTccTimer old; cTccTimer copy; Action action; };`
- `std::vector<cTccCopy> evalCopies(const cTccState& state, time_t now);` Paar = gleiche `doneId` (> 0) auf verschiedenen VDRs, höhere ID ist die Kopie

- [ ] **Schritt 1: Tests für `planMoves`:**
  - `moveAuto`: Auto-Timer im Konflikt, B frei → eine Verschiebung nach B
  - `moveNeverFixed`: beide Timer mit festem VDR → keine
  - `movePrefersAllowed`: ein fester, ein Auto-Timer → nur der Auto-Timer
  - `moveNotByUser` (`byEpgd` falsch), `moveNotPending` (`assumed` falsch), `moveNotWithoutDone`, `moveNotRunning` → keine
  - `moveLead`: Start in 14:59 Minuten → keine, in 15:00 → eine
  - `moveNotRefused`: B in `refusedBy`, C frei → C; auch C abgelehnt → keine
  - `moveNotTwice`: beteiligter Timer hat schon eine offene Kopie → keine für diesen Konflikt
  - `moveSolvesTwo`: eine Verschiebung löst zwei Konflikte → genau eine
  - `moveChain`: zwei Konflikte, B kann nur einen Timer aufnehmen → einer nach B, einer nach C
  - `moveNoSingleSolution`: kein einzelner Timer löst den Konflikt → keine
  - `moveStable`: Ergebnis angewendet und erneut geplant → keine
  - `moveToFixed`: `wantedVdr` = A, Timer auf B, A frei → A mit `toFixed`; A im Konflikt → trotzdem A; A empfängt den Sender nicht oder hat keine Geräte → keine
- [ ] **Schritt 2: Tests für `evalCopies`:** `copyWaits` (nicht übernommen, Start in 2 Tagen), `copyTaken` → `caDeleteOld`, `copyLate` (nicht übernommen, Start in < 15 Minuten) → `caWithdraw`, `copyOldChanged` (alter Timer nicht mehr `byEpgd`) → `caWithdraw`, `copyOldRunning` und Kopie übernommen → `caWait` (laufende Aufnahme bleibt), `copyWithoutDone` → kein Paar, `copyByUser` (beide `webif`) → kein Paar.
- [ ] **Schritt 3:** `run.sh` → Übersetzungsfehler.
- [ ] **Schritt 4: Umsetzen.** `planMoves()`: zuerst `toFixed`, dann Schleife: `findConflicts()`, ersten lösbaren Konflikt nehmen, unter den erlaubten Timern mit `evalMove()`, `solvesConflict()` und `proposalBefore()` wählen, in `state` umsetzen, neu suchen. Endet, wenn ein Durchlauf nichts mehr verschiebt; jeder Timer höchstens einmal. `readTccTimers()` füllt die neuen Felder; `refusedBy` aus einer eigenen Abfrage der Timer mit Status E, `SOURCE` `epgd` und gleicher `DONEID`.
- [ ] **Schritt 5:** `run.sh` → bestanden. Commit `Plan the moves which solve timer conflicts`.

### Aufgabe 4: Schalter und VDR beim Anlegen

**Dateien:** Ändern `lib/parameters.c`, `lib/searchtimer.h/.c`, `webstore.c`, `http/www/lang/de.js`, `http/www/lang/help.de.js`. Neu: `contrib/timerdistribution-test/run.sh`.

**Schnittstellen, neu:**
- `bool cSearchTimer::isDistributionOn();`
- `std::string cSearchTimer::vdrForNewTimer(const cTccTimer& timer);` für `webstore.c`, lädt selbst
- `RejectedTimer` zusätzlich `std::string vdrUuid`, `std::string source`

- [ ] **Schritt 1: Test schreiben.** `run.sh` startet epgd aus dem Worktree gegen eine Kopie der Test-Datenbank und verweigert Port 3306 und 9999 wie `fit-test.sh`. Fälle, je mit Suchtimer und eigenen Sendungen in der Zukunft:
  - Schalter aus: Timer entsteht mit `any`
  - Schalter an, zwei gleichzeitige Sendungen, A hat einen Tuner: einer auf A, einer auf B, keiner mit `any`
  - beide haben eine `DONEID`, `timersdone` = `Q`; ein zweiter Lauf legt nichts Neues an
  - Suchtimer mit festem VDR: unverändert dort, auch bei Konflikt
  - Umschalt-Timer mit `any`: bleibt `any`
  - Sendung mit neuer ID, alter Timer mit `SOURCE` `webif` auf B: Ersatz auf B mit `SOURCE` `webif`
  - `save-timer` über epghttpd: neuer Timer mit `any` → gewählter VDR; vorhandener Timer mit `any` gespeichert → wechselt durch die Verteilung nicht; wöchentlicher Timer ohne Tag → `any`
- [ ] **Schritt 2:** `run.sh` → die Fälle mit Schalter an schlagen fehl.
- [ ] **Schritt 3: Umsetzen.** `updateSearchTimers()` lädt den `cTccState` beim ersten neuen Timer. `createTimer()` bestimmt zuerst einen passenden `RejectedTimer`, dann den VDR, und ruft nach Erfolg `addTimer()` auf. Die `DONEID` wird unter dem gewählten VDR eingetragen. Zeiten ohne `DAY`: Beginn und Dauer der Sendung.
- [ ] **Schritt 4:** WebIf-Text „„Auto“-Timer automatisch auf die VDR verteilen“, Hilfetext: Wirkung, fester VDR bleibt fest, von Hand geänderte Timer bleiben, Bezug zur Reihenfolge der VDR. Hilfetext von `timerVdrOrder` ergänzen.
- [ ] **Schritt 5:** `run.sh` → bestanden. Commit `Distribute new timers to a VDR without conflict`.

### Aufgabe 5: Spätere Verteilung

**Dateien:** Ändern `lib/searchtimer.h/.c`, `update.c`. Test `contrib/timerdistribution-test/run.sh`.

**Schnittstellen, neu:**
- `int cSearchTimer::distributeTimers();` → Zahl der Änderungen; der Aufrufer benachrichtigt dann die VDRs mit `triggerVdrs("TIMERJOB", "epg2vdr")`
- `int copyTimer(const cTccMove& move);`, `int withdrawCopy(const cTccTimer& copy);`, `int restoreDone(long doneId);`

- [ ] **Schritt 1: Tests ergänzen.** Der VDR wird durch SQL nachgestellt (`ACTION` = A, `STATE` = P):
  - Konflikt mit Auto-Timer: Kopie auf B mit gleicher `DONEID`, `ACTION` C; Priorität, Lebensdauer, Weckzeit wie beim alten, auch wenn NULL; alter Timer unverändert
  - Kopie übernommen: alter Timer bekommt `ACTION` D, `timersdone` bleibt `C`
  - Kopie abgelehnt (`STATE` E, `timersdone` f): `timersdone` wieder `C`, `INFO` leer, kein neuer Versuch auf B
  - Kopie offen, Start in 10 Minuten: `STATE` D, `ACTION` A, alter Timer unverändert
  - alter Timer während der offenen Kopie über das WebIf geändert oder gelöscht: Kopie zurückgezogen
  - Sendung verschoben, während die Kopie offen ist: beide Timer angepasst oder abgelehnt
  - epgd zwischen Kopie und Übernahme neu gestartet: gleiches Ergebnis
  - Suchtimer von `any` auf festen VDR gestellt: Kopie dort, auch ohne Konflikt
  - drei Läufe ohne Änderung von außen: keine weiteren Zeilen
  - Mail: frische Kopie → Konflikt nicht gemeldet; Kopie älter als 15 Minuten, abgelehnt oder ohne Lösung → gemeldet
- [ ] **Schritt 2:** `run.sh` → neue Fälle schlagen fehl.
- [ ] **Schritt 3: Umsetzen.** Reihenfolge in `distributeTimers()`: abgelehnte Kopien (`restoreDone()`, nur solange der alte Timer aktiv und nicht beendet ist und der Eintrag auf „f“ steht), `evalCopies()` ausführen, `planMoves()`, `copyTimer()`. `withdrawCopy()` ändert nur Zeilen, deren `ACTION` noch `C` ist. Jede Verschiebung mit `parent->message(1, 'I', "EPGD: Timer action", …)`.
- [ ] **Schritt 4:** `update.c`: am Ende von `updateSearchTimers()` und eigener Aufruf alle `tccCheckInterval` Sekunden vor der Konflikt-Mail, unabhängig von `lastTccMailAt`.
- [ ] **Schritt 5:** `run.sh` und `contrib/tunercheck-test/run.sh` → bestanden. Commit `Move timers automatically to solve conflicts`.

### Aufgabe 6: Gesamtprüfung

- [ ] **Schritt 1:** Frische Kopie der echten Datenbank in die Test-Datenbank, `svdrp` = 0. Schalter an, sonst nichts geändert: Verschiebungen auflisten. Erwartet: keine an einem Timer mit festem VDR.
- [ ] **Schritt 2:** In der Kopie die Suchtimer 668 und 661 auf `any`: Erwartet: Die Kopien lösen alle Konflikte, für die `data/timerconflicts` vorher eine Lösung zeigte. Zweiter Lauf nach nachgestellter Übernahme: keine neuen Verschiebungen.
- [ ] **Schritt 3:** Zwei Test-VDRs mit dem echten Plugin (Aufbau `CLAUDE_TMP/osdc-test`): Verschieben, Ziel lehnt ab, Ziel bleibt aus, Suchtimer auf festen VDR. Nach jedem Fall Timer und `timersdone` prüfen.
- [ ] **Schritt 4:** Laufzeit eines Suchtimer-Laufs mit Schalter aus und an auf der Kopie messen und angeben.
- [ ] **Schritt 5:** WebIf im Browser: Schalter im Tab „System“ speichern und neu laden, Hilfetext, keine Fehler in der Konsole.
- [ ] **Schritt 6:** README-Tabelle und TODO ergänzen, Review des ganzen Branches durch einen frischen Agenten, Befunde beheben, lokal in `all-fixes` zusammenführen.
