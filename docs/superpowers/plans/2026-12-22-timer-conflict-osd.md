# Timerkonflikte im OSD Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** epg2vdr meldet Timerkonflikte im OSD und löst sie auf einer eigenen Seite auf, wie bisher epgsearch.

**Architecture:** epghttpd veröffentlicht Adresse und Zugangsschlüssel in `parameters` und erlaubt damit genau `GET /data/timerconflicts`. Das Plugin holt die Konflikte per HTTP (eigener Thread für die regelmäßige Prüfung, Hauptthread für Seite und Prüfung nach dem Speichern). Auswertung ohne VDR und Datenbank in einer eigenen, testbaren Datei. Geändert werden Timer nur über die vorhandenen Datenbankwege des Plugins.

**Tech Stack:** C++14, VDR 2.8 Plugin-API, MariaDB, libmicrohttpd (epghttpd), libcurl + jansson (Plugin)

**Spec:** `docs/superpowers/specs/2026-12-22-timer-conflict-osd-design.md`

## Global Constraints

- Code, Kommentare, Commits englisch; OSD-Texte über `tr()`, deutsche Übersetzung in `po/de_DE.po`. Logging: Plugin `tell(<level>, ...)`, epgd `tell(elo..., ...)`.
- Parameter `epgd/webifUrl` und `epgd/vdrToken`: `visible = no`, Standard `NULL`, in beiden Repos definiert.
- Header `X-Epg2vdr-Token`; erlaubt nur `GET /data/timerconflicts`. Token nie im Log.
- HTTP: Verbindungsaufbau höchstens 1 s, gesamte Anfrage höchstens 3 s, Zertifikat nicht prüfen, kein `lib/curl.c`.
- Während einer Anfrage kein VDR-Lock und keine offene Transaktion.
- Prüfabstand Standard 30 min, 0 = aus; erste Prüfung nach einem vollen Abstand; Meldung 7 s; Ausfallmeldung einmal nach drei Fehlern in Folge.
- Keine Schemaänderung. Nie `delete from timersdone where state='C'`.
- Temporäres nur unter `/usr/local/src/user/CLAUDE_TMP`, `sudo` nur als `sudo -n`.
- Kein Test gegen die Produktions-Datenbank (Port 3306) oder den Produktions-epghttpd (Port 9999). Ausnahme: nur lesend `GET /data/timerconflicts`.
- Kein Push, kein Paketbau, keine Installation innerhalb der Aufgaben 1–7.

## Review Focus

1. Konflikt ist bei der Meldung schon gelöst oder die Antwort ist älter als 5 min (OSD war lange offen, z.B. Wiedergabe-Anzeige): nicht melden, sofort neu prüfen. → Aufgabe 5
2. Antwort ist kein oder anderes JSON (Proxy-Fehlerseite, epgd-Fehlertext): zählt als Fehler, kein Absturz, nicht „Keine Timerkonflikte“. → Aufgabe 3
3. `proposal` oder `options` passen nicht zusammen (Index außerhalb, unbekannte Timer-ID): Konflikt ohne Vorschlag zeigen. → Aufgabe 3
4. Timer wurde auf einem anderen Weg gelöscht, verschoben oder läuft schon, während die Seite offen ist: Meldung und neu laden, keine Aktion. → Aufgabe 6
5. epghttpd bekommt nach einem Neustart eine neue Adresse: Das Plugin übernimmt sie ohne VDR-Neustart. → Aufgabe 4

## Branches

| Repo | Branch | Basis | Worktree |
|---|---|---|---|
| epgd | `pr/timer-conflict-osd` | `pr/timer-move-proposals` (besteht) | `/usr/local/src/user/epgd-osdconflict` |
| epg2vdr | `pr/move-timer-done` | `pr/update-thread-stop` | `/usr/local/src/user/epg2vdr-movedone` |
| epg2vdr | `pr/timer-conflict-osd` | `pr/keep-live-tuner` | `/usr/local/src/user/epg2vdr-osdconflict` |

## Dateien

| Datei | Aufgabe |
|---|---|
| epgd `lib/parameters.c`, `httpd.c/.h`, `webstore.c` | Adresse, Schlüssel, Zugriff |
| epgd `contrib/tunercheck-test/access-test.sh` (neu) | Test des Zugriffs |
| epg2vdr `conflicts.c/.h` (neu) | Antwort einlesen, filtern, Prüfregeln; ohne VDR, ohne DB |
| epg2vdr `conflictclient.c/.h` (neu) | HTTP-Abfrage, Adresse und Schlüssel im Speicher |
| epg2vdr `conflictcheck.c/.h` (neu) | Thread, Meldung im Hauptthread |
| epg2vdr `menuconflicts.c` (neu), `menu.h`, `menu.c` | Konfliktseite, Verschieben |
| epg2vdr `epg2vdr.c`, `plgconfig.h`, `parameters.c`, `update.c`, `menutimers.c`, `menusched.c`, `Makefile`, `po/de_DE.po` | Einbindung |
| epg2vdr `contrib/timer-conflict-test/` (neu) | `run.sh`, `test.cc`, `server.py`, `conflicts.json` |

---

### Task 1: epghttpd – Adresse, Schlüssel und Zugriff

**Files:** Modify: `lib/parameters.c`, `httpd.c` (`init`, `checkConnection`, `hasRights`, `dispatcher`, `debugPrint`), `httpd.h`, `webstore.c` (`storeParameters`). Test: `contrib/tunercheck-test/access-test.sh`

**Interfaces:** Produces: Parameter `epgd/webifUrl` (`http[s]://<ip>:<port>`, ohne `/` am Ende), `epgd/vdrToken`; Header `X-Epg2vdr-Token`.

- [ ] **Step 1: Test schreiben.** `access-test.sh`, Aufbau, Schutzabfrage gegen Port 3306/9999 und `check()` wie `fit-test.sh`. Es startet den Test-epghttpd nicht selbst. `needLogin` wird in der Test-DB gesetzt und am Ende zurückgesetzt. Prüfungen (HTTP-Status):
  - `webifUrl` in der Test-DB = `http://$HTTP_IP:$HTTP_PORT`; `vdrToken` hat mindestens 32 Zeichen
  - `needLogin=0`, ohne Header, `GET timerconflicts` → 200
  - `needLogin=1`: ohne Header → 401, falscher Header → 401, leerer Header → 401, richtiger → 200 und `.conflicts` ist ein Array
  - `needLogin=1`, richtiger Header: `GET data/recordings` → 401, `GET data/timerconflicts/x` → nicht 200, `POST data/move-timer` → 401, `POST data/save-timer` → 401
  - `GET data/parameters` enthält weder `vdrToken` noch `webifUrl`
  - `needLogin=0`, `POST data/save-parameters` mit `{"parameters":[{"owner":"epgd","name":"vdrToken","value":"x"}]}` → 409, Wert in der DB unverändert
  - Log des Test-epghttpd (`LogLevel` mit Debug, Pfad per Variable `HTTPD_LOG`) enthält den Token nicht
- [ ] **Step 2:** Test-DB und Test-epghttpd nach `CLAUDE_TMP/tcc-test/etc/epgd.conf` starten (DB 33077, HTTP 19999), Test laufen lassen. Erwartet: FAIL bei `webifUrl`.
- [ ] **Step 3: Parameter.** In `lib/parameters.c`: `{ "epgd", "webifUrl", ptAscii, NULL, "^.{0,150}$", yes, no }` und `{ "epgd", "vdrToken", ptAscii, NULL, "^.{0,150}$", yes, no }`. `setParameter` protokolliert bei `vdrToken` statt des Wertes `***`, auch in der Warnung zum regulären Ausdruck.
- [ ] **Step 4: Veröffentlichen.** `int cEpgHttpd::initVdrAccess()`: Token lesen, wenn leer mit `getUniqueId()` erzeugen; `webifUrl` nur bei Abweichung speichern; Token in Member `std::string vdrToken`. IP: `HttpDevice`, sonst `NetDevice` (wie `sendTccMail`). Aufruf in `init()` nach `initLiveStreamUrl()` – vor dem Start des Listeners, weil danach dessen Thread dieselbe DB-Verbindung nutzt – und in `checkConnection()` nach erfolgreichem Reconnect. Ohne DB-Verbindung: nichts tun.
- [ ] **Step 5: Zugriff.** `bool cEpgHttpd::isVdrRequest(MHD_Connection* tcp, const char* method, const char* url)`: Methode `GET`, URL genau `/data/timerconflicts`, Header nicht leer, `vdrToken` nicht leer und gleich. Im `dispatcher` nach dem Abtrennen von `/sid…` in Member `bool vdrAccess` ablegen, bei jeder Anfrage neu. `hasRights` liefert bei `vdrAccess` `yes`; die Basic-Anmeldung im GET-Zweig wird übersprungen.
- [ ] **Step 6: Schutz.** `storeParameters` lehnt Einträge ab, deren Definition `visible = no` hat (zählt als fehlgeschlagen, Warnung ohne Wert). `debugPrint` gibt beim Header `X-Epg2vdr-Token` (ohne Groß-/Kleinschreibung) `***` aus.
- [ ] **Step 7:** `make` ohne Warnungen, Test-epghttpd neu starten, `access-test.sh`, `run.sh` und `fit-test.sh` laufen lassen. Erwartet: alle ok.
- [ ] **Step 8:** Einmal mit `HttpTls = 1`, `HttpUser`/`HttpPass` gesetzt und selbst erstelltem Zertifikat im Test-`etc`: `curl -k` mit Header → 200, ohne → 401. `webifUrl` beginnt mit `https://`. Danach Testkonfiguration zurücksetzen.
- [ ] **Step 9: Commit** `Give the VDRs access to the timer conflicts of epghttpd`

---

### Task 2: epg2vdr – Done-Eintrag beim Verschieben

**Files:** Modify: `timer.c` (`performTimerJobs` ~629, `updateTimerTable` ~908-930), `update.c` (`initDb`/`exitDb`), `update.h`. Branch `pr/move-timer-done`.

**Interfaces:** Produces: `bool cUpdate::isDoneOfOtherTimer(long doneid, long timerid)`

- [ ] **Step 1: Abfrage gegen die Test-DB prüfen.** Drei Fälle in Test-DB anlegen (gleiche `doneid`): anderer Timer `state 'P'`; anderer Timer `state null, action 'C'`; anderer Timer nur `state 'D'`. Erwartet 1, 1, 0:

```sql
select count(1) from timers
  where doneid = ? and id <> ?
    and (state in ('P','R','U') or state is null)
    and (action is null or action not in ('D','J','F'));
```

- [ ] **Step 2: Statement** `selectOtherTimersOfDone` mit eigenen `cDbValue` für Eingabe und Ausgabe. Nicht in `timerDb` binden: Beide Aufrufstellen lesen gerade dessen Zeile aus einem offenen Ergebnis. `isDoneOfOtherTimer()` liefert bei DB-Fehler `false` (bisheriges Verhalten).
- [ ] **Step 3: Verwenden.** `performTimerJobs`: bei `deleted` kein `updateTimerDone`, wenn `isDoneOfOtherTimer(doneid, timerid)`; Log-Level 1 `Keeping done entry (%d), used by an other timer`. `updateTimerTable`: Done-Eintrag nur auf 'D', wenn nicht von anderem Timer benutzt.
- [ ] **Step 4:** `make` ohne neue Warnungen. Der Nachweis am echten System folgt in Aufgabe 8, Schritt 6.
- [ ] **Step 5: Commit** `Keep the done entry of a timer moved to an other VDR`

---

### Task 3: epg2vdr – Konflikte einlesen und auswerten

**Files:** Create: `conflicts.h`, `conflicts.c`, `contrib/timer-conflict-test/{run.sh,test.cc,conflicts.json}`. Modify: `Makefile` (`OBJS`). Branch `pr/timer-conflict-osd`.

**Interfaces:** Produces:

```cpp
struct TimerConflict
{
   struct Timer  { long id; std::string channelId; std::string file; time_t start; time_t end; };
   struct Option { long timerId; std::string vdrUuid; std::string vdrName; bool fits; std::string reason; bool wakeup; bool solves; std::vector<Timer> conflicting; };

   std::string vdrUuid;
   time_t start {0};
   bool liveTuner {false};
   std::vector<Timer> timers;
   std::vector<Option> options;
   int proposal {na};            // index in options

   const Option* proposalFor(long timerId) const;             // proposed move of this timer or null
   std::vector<Option> optionsFor(long timerId) const;        // fitting ones first
};

typedef std::vector<TimerConflict> TimerConflicts;

int parseConflicts(const char* json, TimerConflicts& conflicts);           // success / fail
void removeContained(TimerConflicts& conflicts);                           // like conflictList() of the web interface, same VDR only
TimerConflicts upcomingConflicts(const TimerConflicts& conflicts, const char* vdrUuid, time_t now);
const TimerConflict* conflictOfTimer(const TimerConflicts& conflicts, long timerId, time_t now);   // earliest upcoming one

class cConflictCheckState                                     // decides what to report, no thread, no clock
{
   public:
      enum Report { crNone, crConflicts, crUnreachable };
      Report result(bool reachable, bool conflicts);          // called once per regular check
};
```

- [ ] **Step 1: Beispiel ablegen.** `conflicts.json` = aktuelle Antwort von `GET http://192.168.64.150:9999/data/timerconflicts` (22.12.2026: drei Konflikte auf vdrserver, erster `start` 1798398000 mit den Timern 13419, 13420, 12730, Vorschlag Index 4 = 12730 → yavdrbox). Hat sich der Bestand geändert, die Erwartungen in Step 2 an die gespeicherte Datei anpassen.
- [ ] **Step 2: Test** `test.cc` mit `assert`-artiger Zählung wie `contrib/tunercheck-test/test.cc`:
  - Beispiel: `parseConflicts == success`, 3 Konflikte, `[0].start == 1798398000`, `[0].proposalFor(12730)->vdrName == "yavdrbox"`, `[0].proposalFor(13419) == nullptr`, `[0].liveTuner == false`
  - `{"conflicts": []}` → `success`, leer
  - `""`, `"<html>"`, `"{}"`, `{"conflicts": 1}`, abgeschnittenes Beispiel → `fail`, Ergebnis leer
  - `proposal` = 99, −5 oder auf eine unbekannte Timer-ID → `proposal == na`, Konflikt bleibt
  - `reason: "conflict"` mit einem Timer in `conflicting` → dessen `file` ist gelesen
  - `kind: "livetuner"` → `liveTuner == true`
  - `removeContained`: {1,2} und {1,2,3} gleicher VDR → nur {1,2,3}; anderer VDR → beide bleiben; zwei gleiche → einer bleibt; Ergebnis nach `start` sortiert
  - `upcomingConflicts`: `start <= now` und fremder VDR entfallen; Vergleich der UUID ohne Groß-/Kleinschreibung
  - `conflictOfTimer`: vergangener Konflikt → null; zwei künftige → der frühere
  - `cConflictCheckState`: Folge Fehler, Fehler, Fehler, Fehler → `None, None, Unreachable, None`; danach Erfolg ohne Konflikt → `None`; danach drei Fehler → wieder `Unreachable`; Fehler, Fehler, Erfolg, Fehler → nie `Unreachable`; Erfolg mit Konflikt → jedes Mal `crConflicts`
- [ ] **Step 3:** `run.sh` (übersetzt `test.cc` + `conflicts.c` mit `-Wall -std=c++14 -ljansson`, ohne VDR) laufen lassen. Erwartet: Übersetzung schlägt fehl.
- [ ] **Step 4:** `conflicts.c/.h` umsetzen (jansson direkt), `run.sh` → alle ok.
- [ ] **Step 5: Commit** `Add the evaluation of the timer conflicts of epghttpd`

---

### Task 4: epg2vdr – Abfrage bei epghttpd

**Files:** Create: `conflictclient.h`, `conflictclient.c`, `contrib/timer-conflict-test/server.py`. Modify: `Makefile` (`OBJS`, `LIBS += $(shell pkg-config --libs libcurl)`), `parameters.c`, `update.c`, `contrib/timer-conflict-test/{run.sh,test.cc}`

**Interfaces:** Consumes: `parseConflicts`. Produces:

```cpp
class cConflictClient
{
   public:
      enum Result { crOk, crNotSupported, crNotReachable };   // not supported: no address of epghttpd at the database
      static void setAccess(const char* url, const char* token);     // thread safe, by the update thread
      Result fetch(TimerConflicts& conflicts, std::function<bool()> aborted = nullptr);
};
```

- [ ] **Step 1: Test.** `server.py <port>` (nur Standardbibliothek) antwortet je nach Pfadpräfix der URL: `/ok` Beispiel, wenn der Header stimmt, sonst 401; `/hang` nimmt an und antwortet nie; `/slow` sendet alle 0,5 s ein Byte; `/err` 500 mit JSON; `/html` 200 mit HTML. Prüfungen:
  - ohne `setAccess` und mit leerer URL → `crNotSupported`
  - `/ok` mit richtigem Token → `crOk`, 3 Konflikte; falscher Token → `crNotReachable`
  - `/err`, `/html`, Port ohne Dienst → `crNotReachable`, Ergebnis leer
  - `/hang` und `/slow` → `crNotReachable` nach höchstens 3,5 s; `10.255.255.1` → nach höchstens 1,5 s
  - `/hang` mit `aborted`, das nach 0,5 s `true` liefert → zurück nach höchstens 2 s
  - URL mit `/` am Ende funktioniert
- [ ] **Step 2:** `run.sh` startet und beendet `server.py`; laufen lassen. Erwartet: Übersetzung schlägt fehl.
- [ ] **Step 3: Umsetzen.** Je Anfrage ein eigenes easy-Handle: `CURLOPT_CONNECTTIMEOUT_MS 1000`, `CURLOPT_TIMEOUT_MS 3000`, `CURLOPT_NOSIGNAL 1`, `CURLOPT_PROXY ""`, `CURLOPT_FOLLOWLOCATION 0`, `SSL_VERIFYPEER/HOST 0`, Abbruch über `CURLOPT_XFERINFOFUNCTION`, höchstens 4 MB Antwort. Nur Status 200 zählt. Logs nennen URL und Grund, nie den Token.
- [ ] **Step 4: Adresse laden.** `parameters.c` des Plugins: beide Definitionen wie in Aufgabe 1 (`NULL`, `visible = no`). `int cUpdate::updateConflictAccess()` liest beide mit `getParameter` (Puffer 500+TB) und ruft `setAccess`; Aufruf in `Action()` nach „devices and their channels“, also mindestens jede Minute. Fehlt `webifUrl`: einmal Level 0 `Timer conflicts not available, epghttpd is too old` loggen.
- [ ] **Step 5:** `curl_global_init(CURL_GLOBAL_DEFAULT)` in `cPluginEPG2VDR::Start()`, `curl_global_cleanup()` am Ende von `Stop()`.
- [ ] **Step 6:** `run.sh` → alle ok; `make` ohne neue Warnungen.
- [ ] **Step 7: Commit** `Fetch the timer conflicts from epghttpd`

---

### Task 5: epg2vdr – regelmäßige Prüfung, Meldung und Setup

**Files:** Create: `conflictcheck.h`, `conflictcheck.c`. Modify: `plgconfig.h`, `epg2vdr.c/.h` (Setup, `SetupParse`, `Start`, `Stop`, `MainThreadHook`, `MainMenuAction`), `Makefile`, `po/de_DE.po`

**Interfaces:** Consumes: `cConflictClient`, `cConflictCheckState`, `upcomingConflicts`. Produces:

```cpp
class cConflictCheck : public cThread
{
   public:
      void requestStop();                    // only signals, doesn't wait
      void Stop();                           // waits up to 4 seconds
      void trigger();                        // check now
      void processMessage();                 // main thread only, shows a pending question
};
cString conflictQuestion(const TimerConflicts& conflicts);
bool showConflicts();                        // flag + cRemote::CallPlugin("epg2vdr"), false -> flag reset
bool takeShowConflicts();                    // returns and resets the flag
```

- [ ] **Step 1: Konfiguration.** `int conflictCheckInterval {30};` und `int conflictNotWhileReplaying {no};`. Setup-Namen `ConflictCheckInterval`, `ConflictNotWhileReplaying`. Menüpunkte im Abschnitt „Web“ nach „Keep a tuner free for live TV“: `tr("Check timer conflicts every [min]")` (0–1440, bei 0 `trVDR("off")`), `tr("Don't report timer conflicts while replaying")`.
- [ ] **Step 2: Thread.** `Action()` wartet in Schritten bis 1 s auf Abstand oder `trigger()`; Abstand 0 oder `shareInWeb` aus → keine Prüfung. Geänderter Abstand wirkt ohne Neustart. `fetch()` mit `aborted = !Running()`. `crNotSupported`: nichts melden, nicht zählen. Nach `result()` die Meldung samt Zeitpunkt unter Mutex ablegen; eine neue ersetzt eine noch nicht gezeigte. Erreichbarkeit nur beim Wechsel loggen.
- [ ] **Step 3: Meldung.** `processMessage()`:
  - `cOsd::IsOpen()` → später
  - `crUnreachable`: `Skins.QueueMessage(mtWarning, tr("Timer conflicts can't be checked: epghttpd not reachable"))`
  - Meldung älter als 5 min → verwerfen und `trigger()`; Konflikte mit `start <= now` entfernen, leer → nichts
  - „nicht während Wiedergabe“ an, `cDevice::PrimaryDevice()->Replaying()` und erster Konflikt später als 2 h → verwerfen
  - sonst `Interface->Confirm(conflictQuestion(...), 7)`, bei OK `showConflicts()`. Mutex vorher freigeben.
- [ ] **Step 4: Texte** (`conflictQuestion`, Zeit mit `DayDateTime`):
  - ein Konflikt: `tr("Timer conflict at %s! Show it?")` → „Timerkonflikt am %s! Anzeigen?“
  - mehrere: `tr("%d timer conflicts! First at %s. Show them?")` → „%d Timerkonflikte! Erster am %s. Anzeigen?“
  - alle `liveTuner`: `tr("No tuner free for live TV at %s! Show it?")` → „Kein Tuner für Live-TV frei am %s! Anzeigen?“
  - Ausfall: „Timerkonflikte können nicht geprüft werden: epghttpd nicht erreichbar“
- [ ] **Step 5: Einbinden.** `Start()`: Thread nach `oUpdate->Start()`, nur bei erfolgreichem `init()`. `Stop()`: `requestStop()`, dann `oUpdate->Stop()`, dann `Stop()` des Threads, erst danach `curl_global_cleanup()`. `MainThreadHook()`: `processMessage()`. `MainMenuAction()`: bei `takeShowConflicts()` die Konfliktseite – bis Aufgabe 6 das normale Plugin-Menü.
- [ ] **Step 6: Prüfen.** `run.sh`, `make` ohne neue Warnungen, `msgfmt -c po/de_DE.po`.
- [ ] **Step 7: Commit** `Report timer conflicts at the OSD`

---

### Task 6: epg2vdr – Konfliktseite

**Files:** Create: `menuconflicts.c`. Modify: `menu.h`, `menu.c`, `menutimers.c`, `epg2vdr.c`, `Makefile`, `po/de_DE.po`

**Interfaces:** Consumes: `cConflictClient`, `removeContained`, `takeShowConflicts`. Produces:

```cpp
class cMenuEpgConflicts : public cOsdMenu { public: cMenuEpgConflicts(); };

// cMenuDb
int moveTimer(long timerid, const char* destUuid);            // success, fail -> not movable (missing, deleted, running) or db error
int toggleTimer(long timerid, const char* uuid);
int confirmDeleteTimer(cEpgTimer* timer);                     // both questions, then deleteTimer()
cEpgTimer* loadTimer(long timerid);                           // caller deletes, null if missing
int modifyTimer(cDbRow* timerRow, const char* destUuid, char destType, long* newId = nullptr);   // new id after a move
```

- [ ] **Step 1: Gemeinsamer Code.** `toggleState()` und `remove()` aus `cMenuEpgTimers` nach `cMenuDb::toggleTimer` bzw. `confirmDeleteTimer` verschieben, die Timerliste ruft sie auf; Verhalten unverändert. Eigener Commit `Move the timer actions of the timer menu to cMenuDb`.
- [ ] **Step 2: `moveTimer`.** Timer mit `selectTimerById` laden; abbrechen, wenn nicht gefunden, ACTION `D`/`J`, STATE `R`/`D`/`F`/`E`/`-` oder schon auf dem Ziel. Zeile vollständig kopieren, `STATE`, `INFO` und `TCCMAILCNT` auf NULL, dann `modifyTimer()` mit unverändertem TYPE. `DONEID`, `AUTOTIMERID`, `DIRECTORY`, `PRIORITY`, `LIFETIME`, `WAKEUPHOURS` bleiben. `modifyTimer` liefert die neue ID über `getLastInsertId()`.
- [ ] **Step 3: Seite.** Aufbau und Texte wie in der Spec, Abschnitt „Konfliktseite“. `SetMenuCategory(mcTimer)`. Zeilen beziehen sich nur über die Timer-ID auf die DB; der `cEpgTimer` wird erst bei einer Aktion geladen. Name aus `file`, `~` als ` / `. Rote Taste fehlt bei Timern mit `start <= now`, blaue ohne Sendung. Leere Seite: „Keine Timerkonflikte“, bei `crNotReachable` „epghttpd nicht erreichbar“, bei `crNotSupported` „Timerkonflikte brauchen eine neuere Version von epghttpd“.
- [ ] **Step 4: Verschieben.** Vorgeschlagener Timer: `Interface->Confirm("Auf %s verschieben?")`. Sonst Untermenü mit `optionsFor(id)`: passende auswählbar, mit „(wird geweckt)“ und „löst den Konflikt nicht allein“; übrige nicht auswählbar mit Grund. Gründe wie im WebIf (`http/www/lang/de.js`, `reasons`): `devices`, `channel`, `conflict`, `livetuner`, `wakeup`, `running`; bei `conflict` mit den Namen aus `conflicting`; unbekannter Grund → Text selbst.
- [ ] **Step 5: Aktionen.** Liefert `loadTimer`/`moveTimer` nichts bzw. `fail`: `Skins.Message(mtError, tr("Timer not found or already recording"))` und neu laden. Nach jeder Aktion 300 ms warten wie `cMenuEpgTimers`, neu laden, Auswahl auf dieselbe Timer-ID, sonst denselben Index.
- [ ] **Step 6: Menüeintrag** `tr("Timer conflicts")` → „Timerkonflikte“ nach „Timer Journal“, nur bei `shareInWeb`. `MainMenuAction()` öffnet bei `takeShowConflicts()` `cMenuEpgConflicts`.
- [ ] **Step 7: DB-Test `moveTimer`** gegen die Test-DB, als Fall in `test.cc` mit eigenem Schalter (`run.sh --db`, Schutzabfrage gegen Port 3306): Timer `P` → alte Zeile ACTION `D`, neue Zeile ACTION `C`, Ziel-UUID, gleiche `DONEID`, `AUTOTIMERID`, `PRIORITY`, `DIRECTORY`, `FILE`, `TCCMAILCNT` NULL; Timer `R`, `D` und unbekannte ID → `fail`, keine Änderung. Lässt sich `cMenuDb` nicht ohne VDR linken, den Aufbau von `contrib/device-info-test/run.sh` (VDR-Objekte ohne `main`) nutzen.
- [ ] **Step 8:** `run.sh`, `run.sh --db`, `make`, `msgfmt -c`. **Commit** `Add an OSD menu for the timer conflicts`

---

### Task 7: epg2vdr – Prüfung nach dem Speichern

**Files:** Modify: `menu.c/.h`, `menutimers.c`, `menusched.c`

**Interfaces:** Consumes: `conflictOfTimer`, `conflictQuestion`, `showConflicts`, `modifyTimer(..., newId)`. Produces: `bool cMenuDb::askForConflict(long timerid)` (true → Konfliktseite wird geöffnet, Aufrufer gibt `osEnd` zurück)

- [ ] **Step 1: `askForConflict`.** `fetch()`, bei Fehler nur loggen und `false`; `conflictOfTimer(conflicts, timerid, time(0))`; gefunden → `Interface->Confirm(conflictQuestion({*c}), 7)`, bei OK `showConflicts()`.
- [ ] **Step 2: Timer-ID.** `createTimer` liefert die neue ID (`timerDb->getLastInsertId()`) über einen zusätzlichen Parameter `long* newId = nullptr`.
- [ ] **Step 3: Aufrufe.** (a) `cMenuEpgWhatsOn::Record()` statt des Rücksprungs am Ende, nach `Update()/Display()`; (b) `cMenuEpgEditTimer::ProcessKey` kOk: erst nach dem Block mit `GET_CHANNELS_READ`, dafür das Speichern in eine eigene Methode `int save(long& timerid)` auslagern; (c) `toggleTimer` in der Timerliste nur beim Einschalten. Kein Aufruf bei `ttView`, inaktivem Timer oder VDR „any“.
- [ ] **Step 4: Lock prüfen.** Per Durchsicht belegen, dass an keiner der drei Stellen beim Aufruf ein VDR-Lock gehalten wird; die Stellen im Bericht nennen.
- [ ] **Step 5:** `make`, `run.sh`. **Commit** `Ask for a conflict after a timer is saved at the OSD`

---

### Task 8: Zusammenführen, Review und Test am System

Jeder Schritt ab 3 braucht die Freigabe des Users. Vorher prüfen: keine laufende Aufnahme und keine in den nächsten 30 min auf dem betroffenen VDR.

- [ ] **Step 1:** TODO-Eintrag „Timerkonflikte auch im OSD …“ in `all-fixes` an Weg A anpassen.
- [ ] **Step 2:** Beide `pr/timer-conflict-osd` und `pr/move-timer-done` in `all-fixes` bzw. `fix/eventid-no-writeback` mergen, `make`, Tests erneut. Review der gesamten Änderung durch einen frischen Agenten.
- [ ] **Step 3:** Pakete mit `build-package.sh` bauen. Erst epgd (mit `--force-confold`), dann epg2vdr auf vdrserver installieren. Danach `systemctl is-active epgd epghttpd vdr`, `webifUrl`/`vdrToken` in `parameters`.
- [ ] **Step 4: Meldung und Seite.** Mit dem User am Fernseher oder über `svdrpsend GRAB`/`HITK`: Prüfabstand auf 1 min, Meldung erscheint, OK öffnet die Seite. Vorhandenen Konflikt vom 27.12. mit dem WebIf vergleichen.
- [ ] **Step 5: Ausfall.** `epghttpd` stoppen: Seite „epghttpd nicht erreichbar“, Ausfallmeldung genau einmal, Timer anlegen geht. Danach starten, Prüfung läuft wieder. VDR-Stopp mit gestopptem epghttpd: Dauer aus dem Journal, nicht länger als vorher.
- [ ] **Step 6: Verschieben.** Einen vom User gewählten Timer über die Seite verschieben: neuer Timer `P`, alter `D`, `timersdone.state` bleibt `C`.
- [ ] **Step 7:** Prüfabstand zurück auf 30. Push, Publizieren und die übrigen VDRs nur nach Freigabe; Notizen aktualisieren.
