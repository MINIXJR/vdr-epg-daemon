# EPG-Regeln Schritt 1 (externe Quellen) – Umsetzungsplan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Ziel:** epgd korrigiert Sendungen externer Quellen nach Regeln aus der Datenbank, gepflegt im WebIf mit Vorschau und Import der `regexp.conf`.

**Aufbau:** Die Regel-Logik liegt ohne Datenbank, VDR und HTTP in `lib/epgrules`. `parseEvent()` wendet sie vor dem Speichern an. Nach einer Regeländerung rechnet epgd geladene Sendungen aus den Originalen neu. epghttpd nutzt dieselbe Logik für Prüfung, Vorschau und Import.

**Technik:** C++17, PCRE2 (8 Bit), MariaDB über `cDbTable`/`cDbStatement`, WebIf als jQuery-Module.

**Entwurf:** `docs/superpowers/specs/2026-12-24-epg-rules-design.md`

## Globale Vorgaben

- Worktree `/usr/local/src/user/epgd-rules`, Branch `pr/epg-rules` von `all-fixes`.
- Code, Kommentare und Commits Englisch, horchis Stil (3 Leerzeichen, `//***`-Blöcke, `tell()`, `yes`/`no`, `na`). WebIf-Texte Deutsch (`de.js`, `help.de.js`).
- **Neue Member von `cEpgd` nur am Ende der Klasse, keine neuen virtuellen Methoden in `Plugin`.** Die installierten Plugins (sngtv, xmltv, epgdata) greifen direkt auf `cEpgd` zu und werden nicht neu gebaut.
- Tabellen legt nur epgd an. epghttpd öffnet `epgrules` nur.
- Ohne aktive Regel bleibt jeder gespeicherte Wert wie heute. Keine mitgelieferte aktive Regel.
- Leere Texte werden als NULL gespeichert.
- Niemals `DELETE FROM timersdone`, Status und Einträge mit `R` bleiben unverändert.
- Quelle `vdr` lehnt epghttpd in Schritt 1 ab. „Alle externen“ wird als `extern` gespeichert, damit Schritt 2 DVB nicht unbemerkt einschließt.
- Tests nur gegen die Test-Datenbank (Port 33077), nie 3306 oder `epg2vdr`. In der Test-Datenbank ist `vdrs.svdrp = 0`.
- Installieren, pushen und veröffentlichen gehört nicht zum Plan.

## Review-Schwerpunkte

1. epgd ist aus oder mitten im Import, wenn Regeln gespeichert werden: Sie werden danach trotzdem angewendet. (Aufgabe 4)
2. Die Quelle liefert dieselbe Sendung noch einmal, mit oder ohne Untertitel: kein Rest des alten korrigierten Werts, Original richtig. (Aufgabe 3)
3. Zwei Browser ändern die Regeln gleichzeitig: Der zweite bekommt eine Meldung, nichts wird überschrieben. (Aufgabe 5)
4. Muster mit extremem Aufwand, z. B. `(a+)+$`: Feld unverändert, epgd und epghttpd laufen weiter. (Aufgabe 1)
5. Geplanter Timer, dessen Titel eine neue Regel ändert: Eine Wiederholung der Folge wird nicht noch einmal geplant. (Aufgabe 4)

---

### Aufgabe 1: Regeln anwenden (`lib/epgrules`)

**Dateien:** Neu `lib/epgrules.h`, `lib/epgrules.c`, `contrib/epgrules-test/test.cc`, `contrib/epgrules-test/run.sh`. Ändern `lib/Makefile`, `Makefile` (`-lpcre2-8`), `debian/control` (Build-Depends `libpcre2-dev`).

**Schnittstellen, neu:**
- `struct cEpgRule { long id; int pos; bool active; std::string name, sources, channels, condField, condPattern, condFlags, field, pattern, flags, replacement; bool substitute; };`
  `sources`: `extern` oder Liste mit Komma. `channels`: leer = alle, sonst Liste mit Komma. Felder: `title`, `shorttext`, `description`.
- `struct cEpgRuleEvent { std::string source, channelId, title, shortText, description, genre, country, year, contents; int rating {na}; };`
- `class cEpgRules { public: int set(const std::vector<cEpgRule>& rules, std::vector<std::string>& errors); int apply(cEpgRuleEvent& event, std::set<long>* used = nullptr); bool empty() const; };`
  `apply()` liefert eine Maske geänderter Felder: `rfTitle = 1`, `rfShortText = 2`, `rfDescription = 4`.
- `static int cEpgRules::check(const cEpgRule& rule, std::string& error);`

**Festlegungen:**
- Optionen wie epgfixer: `i m s x X` wie PCRE2, `u` = `UTF|UCP`, `g` = alle Treffer. Ersetzen mit `PCRE2_SUBSTITUTE_EXTENDED`.
- Gruppen in der Reihenfolge `atitle ptitle title ashorttext pshorttext shorttext adescription pdescription description rating genre country year`. Nicht belegte Gruppen werden übergangen. `a…`/`p…` fügen ein Leerzeichen ein und setzen das Feld, wenn es leer ist.
- `genre`, `country`, `year`, `contents` nur in leere Felder. `(?<content:16>)` ergibt `contents = "0x10,"`. `rating` überschreibt wie bei epgfixer.
- Match-Limit und Tiefen-Limit 100000 (Konstante `ruleMatchLimit`). Überschritten: Feld bleibt, `tell(eloWarning, …)` einmal je Regel bis zum nächsten `set()`.

- [ ] **Schritt 1: Tests schreiben** (Eingabe → Ergebnis):
  - `titleNumber`: Titel `Panda, Gorilla & Co. (358)`, Untertitel `Folge 358`, Bedingung `shorttext ~ .+`, `s/\s*\(\d+(\/\d+)?\)\s*$//` → `Panda, Gorilla & Co.`, Maske 1
  - `conditionFails`: derselbe Titel ohne Untertitel → unverändert, Maske 0
  - `namedGroups`: `m/^(?<title>Tatort)\s?[:-] (?<shorttext>.*)$/` auf `Tatort: Silvester` → `Tatort` / `Silvester`
  - `orderMatters`: Zeilen 120, 122, 124 der `regexp.conf` auf Untertitel `Episode 10`, Beschreibung `Text. USA 2019` → `2019 - Episode 10`; Zeile 124 vor 122 → `2019 Episode 10`
  - `metaFields`: Zeile 77 auf `Hello World Komödie, Deutschland 2024` → Untertitel `Hello World`, Genre `Komödie`, Land `Deutschland`, Jahr `2024`; Genre schon belegt → bleibt
  - `content`: Zeile 58 auf `Spielfilm` → `contents` `0x10,`; schon belegt → bleibt
  - `emptyTitle`: `title=s/.*//` → Titel unverändert, Maske 0
  - `sourceAndChannel`: Regel für `xmltv` trifft `sngtv` nicht; `extern` trifft `vdr` nicht; Kanal-Liste trifft nur ihre Kanäle
  - `newline`: `s/^/\n/` fügt einen Zeilenumbruch ein; `s/\xc2\xa0/ /g` ersetzt geschützte Leerzeichen neben Umlauten richtig
  - `invalidPattern`: `(abc` → `check()` liefert `fail` und den Text von PCRE2, `set()` übergeht nur diese Regel
  - `expensivePattern`: `(a+)+$` auf 5000 × `a` + `b` → unverändert, Rückkehr unter 1 s
- [ ] **Schritt 2:** `sh contrib/epgrules-test/run.sh` → Übersetzungsfehler, `lib/epgrules.h` fehlt.
- [ ] **Schritt 3:** Umsetzen, `run.sh` → `0 failed`. `make` läuft durch.
- [ ] **Schritt 4: Vergleich mit epgfixer.** Unter `CLAUDE_TMP` (nicht im Repo) `vdr-plugin-epgfixer/regexp.c` mit einem kleinen Ersatz für `cEvent` übersetzen. Alle aktiven Regeln der `regexp.conf` auf Titel, Untertitel und Beschreibung aller Sendungen der Produktions-Datenbank anwenden (nur lesen). Erwartet: Unterschiede nur bei leerem Titel, jede andere Abweichung wird geklärt.
- [ ] **Schritt 5:** Commit `Add rules to correct the data of events`.

### Aufgabe 2: `regexp.conf` einlesen

**Dateien:** Ändern `lib/epgrules.h`, `lib/epgrules.c`, `contrib/epgrules-test/test.cc`.

**Schnittstelle, neu:** `struct cEpgRuleLine { int line; std::string text; bool ok; std::string error; cEpgRule rule; };` und `std::vector<cEpgRuleLine> parseRegexpConf(const std::string& text);`

**Festlegungen:** Kommentare und Leerzeilen fallen weg, `!` am Anfang = Regel war ausgeschaltet. Alle Regeln werden mit `active = false` und `sources = extern` geliefert, Name = Kommentarzeile direkt darüber, sonst `Zeile <n>`. Kanal-IDs: angehängte RID `-0` entfernen. Kanalnummern werden mit Fehlertext abgelehnt.

- [ ] **Schritt 1: Tests:** `simple` (Zeile 65 mit `ug`), `escapedSlash` (Zeile 142), `condition` (Zeile 135), `channel` (Zeile 140 → `S19.2E-1-1039-10376`), `disabled` (`!title=…`), `replacementEmpty`, `channelNumber` (`5:title=…` → Fehler), `garbage` (`title` → Fehler), `orderKept` (Reihenfolge der Datei).
- [ ] **Schritt 2:** `run.sh` → Fehler, `parseRegexpConf` fehlt. Umsetzen, `run.sh` → `0 failed`.
- [ ] **Schritt 3:** Die echte `regexp.conf` einlesen: 42 Regeln, 0 Fehler.
- [ ] **Schritt 4:** Commit `Read the rules of an epgfixer regexp.conf`.

### Aufgabe 3: Tabelle und Speichern neuer Sendungen

**Dateien:** Ändern `configs/epg.dat`, `lib/parameters.c`, `epgd.h`, `update.c`. Neu `rules.c` (Teil von `cEpgd`, Objekt in `Makefile`; anderer Name als `lib/epgrules.c`), `contrib/epgrules-test/driver.cc`, `contrib/epgrules-test/db-test.sh` (Aufbau wie `contrib/timerdistribution-test`).

**Schnittstellen, neu:**
- Tabelle `epgrules`: `ID` UInt Primary|Autoinc, `INSSP`, `UPDSP`, `POS` UInt, `ACTIVE` UInt, `NAME` Ascii 100, `SOURCES` Ascii 200, `CHANNELS` Text 2000, `CONDFIELD` Ascii 20, `CONDPATTERN` Text 1000, `CONDFLAGS` Ascii 10, `FIELD` Ascii 20, `PATTERN` Text 1000, `FLAGS` Ascii 10, `SUBSTITUTE` UInt, `REPLACEMENT` Text 1000.
- `events`: `ORIGTITLE` Ascii 200, `ORIGSHORTTEXT` Ascii 300, `ORIGLONGDESCRIPTION` MText 25000, `RULEFLG` Int. Alle `filter epgd|httpd`.
- Parameter `epgd/epgRulesVersion` und `epgd/epgRulesApplied`, `ptTime`, Vorgabe `0`, nicht sichtbar.
- `int cEpgd::loadEpgRules();` lädt nach Position, `int cEpgd::applyEpgRules(cDbRow* event);` → Maske, `void cEpgd::restoreOriginals(cDbRow* event);`, `void cEpgd::setCompFields(cDbRow* event);` (aus `parseEvent()` herausgelöst).

**Ablauf in `parseEvent()`:** `restoreOriginals()` → XML lesen → `applyEpgRules()` → `setCompFields()`. `RULEFLG` und `ORIG…` werden bei jedem Durchlauf neu gesetzt, ohne Änderung NULL. Heutige Eigenheit bleibt: Liefert die Quelle ein Feld nicht, bleibt der gespeicherte (jetzt: originale) Wert.

- [ ] **Schritt 1: Datenbank-Tests** (Driver ruft `parseEvent()` mit XML auf und speichert):
  - `noRules`: alle Felder wie mit dem Stand von `all-fixes`, `RULEFLG` NULL
  - `corrected`: Titel mit Nummer → `TITLE` ohne, `ORIGTITLE` mit, `RULEFLG` 1, `COMPTITLE` `PANDAGORILLACO`
  - `sameEventTwice`: zweites Laden ergibt dieselbe Zeile
  - `withoutShortText`: zweite Lieferung ohne Untertitel, Regel hatte ihn geändert → Regel arbeitet auf dem Original, nicht auf dem korrigierten Wert
  - `shortTextEmptied`: Regel leert den Untertitel → NULL, `ORIGSHORTTEXT` gesetzt, `COMPSHORTTEXT` NULL
  - `brokenRuleInDb`: ungültiges Muster in der Tabelle → Sendung wird gespeichert, eine Warnung
  - `missingTable`: Tabelle nicht lesbar → Import läuft ohne Regeln weiter
- [ ] **Schritt 2:** Test-DB starten, `db-test.sh store` → schlägt fehl. Umsetzen → alle bestehen.
- [ ] **Schritt 3:** Die installierten Plugins `/usr/lib/epgd/plugins/*.so` unverändert mit dem neuen epgd laden und ein Tag sngtv in die Test-DB importieren: kein Absturz, Sendungen gespeichert. Dazu Offsets von `eventsDb`, `mapDb`, `connection` in alt und neu vergleichen → gleich.
- [ ] **Schritt 4:** Eine Test-DB mit den Tabellen von `all-fixes` vom neuen epgd aktualisieren lassen: Spalten und Tabelle vorhanden, Anzahl der Sendungen gleich. epg2vdr-Tabellenprüfung (`open()`) mit dem Test-VDR aus `CLAUDE_TMP/osdc-test`: keine Fehler.
- [ ] **Schritt 5:** Commit `Correct external events by rules before they are stored`.

### Aufgabe 4: Geänderte Regeln auf geladene Sendungen anwenden

**Dateien:** Ändern `rules.c`, `epgd.h`, `update.c`. Test `contrib/epgrules-test/db-test.sh`.

**Schnittstelle, neu:** `int cEpgd::checkEpgRules();` → Anzahl geänderter Sendungen. Aufruf an drei Stellen: nach `eloquenceTrigger` (SIGURG), beim Start und vor `update()`. Arbeitet nur, wenn `epgRulesVersion != epgRulesApplied`.

**Ablauf:**
1. Regeln laden. Alle Sendungen mit `source <> 'vdr'`, Ende in der Zukunft und nicht gelöscht: Originale zurückholen, Regeln anwenden, Vergleichsfelder bilden.
2. Nur geänderte Zeilen schreiben, `UPDSP = jetzt`, Commit alle 500 Zeilen. Hat sich `COMPTITLE` oder `COMPSHORTTEXT` geändert, `EPISODECOMPNAME`, `EPISODECOMPSHORTNAME`, `EPISODECOMPPARTNAME` und `EPISODELANG` auf NULL setzen.
3. `timersdone`: `COMPTITLE`, `COMPSHORTTEXT`, `COMPLONGDESCRIPTION` übernehmen für `state in ('Q','C')`, verbunden über `timers.doneid`, `timers.eventid = events.masterid` und gleiche `channelid`, nur für in 2. geänderte Sendungen.
4. `epgRulesApplied` erst nach 1. bis 3. setzen. Bricht der Lauf ab, beginnt er beim nächsten Mal neu.
5. Wurde etwas geändert und steht kein Import an: `evaluateEpisodes()`, `procMergeEpg`, `updateSearchTimers(yes, "epg rules changed")`.

Werte in `genre`, `country`, `year`, `contents`, `parentalrating`, die eine Regel gesetzt hat, bleiben nach dem Löschen der Regel stehen, bis die Sendung vorbei ist. Dafür gibt es kein Original.

- [ ] **Schritt 1: Datenbank-Tests:**
  - `applyToLoaded`: Regel neu → Titel korrigiert, `useevents` nach dem Lauf ebenso
  - `removeRule`: Regel gelöscht → `title`, `shorttext`, `longdescription`, `comptitle`, `compshorttext` aller Sendungen gleich dem Stand vorher (Prüfsumme)
  - `applyTwice`: zweiter Lauf ändert 0 Zeilen, `UPDSP` bleibt; Regel `s/^/Originaltitel: /` steht nur einmal da
  - `dvbUntouched`: Zeilen mit `source = 'vdr'` gleich
  - `doneUpdated`: geplanter Timer mit Done-Eintrag `C`, Titel mit Nummer → Vergleichstitel angepasst; Suchtimer legt für die Wiederholung keinen zweiten Timer an
  - `doneRecorded`: Eintrag `R` unverändert, Anzahl der Einträge in `timersdone` gleich
  - `savedWhileStopped`: Version geändert, epgd aus → beim Start angewendet
  - `savedDuringImport`: Version während `update()` geändert → danach angewendet
- [ ] **Schritt 2:** `db-test.sh reapply` → schlägt fehl. Umsetzen → alle bestehen, `store` weiterhin auch.
- [ ] **Schritt 3: Messen** mit einer Kopie der echten Tabellen in der Test-DB: Dauer von Schritt 1 bis 3 mit der Klammer-Regel und mit allen 42 Regeln. Erwartet: je unter 30 s, sonst Ursache suchen.
- [ ] **Schritt 4:** Commit `Apply changed rules to the loaded events`.

### Aufgabe 5: Schnittstelle für das WebIf

**Dateien:** Ändern `httpd.h`, `httpd.c`, `webdo.c`, `webstore.c`. Test `contrib/epgrules-test/web-test.sh` (Test-epghttpd wie im Test der Timer-Verteilung).

**Schnittstellen, neu, alle mit Recht `umConfigEdit`:**
- `GET /data/epgrules` → `{ "version", "sources": [Namen aus channelmap ohne vdr], "rules": [{ id, active, name, sources, channels, condfield, condpattern, condflags, field, pattern, flags, substitute, replacement, count }] }`. `count`: Zahl künftiger Sendungen, bei denen die Regel etwas ändert.
- `POST /data/save-epgrules` mit `{ "version", "rules": […] }`: ganze Liste, Reihenfolge = Position. Prüft jede Regel, ersetzt die Tabelle in einer Transaktion, setzt `epgRulesVersion`, `triggerEpgd(SIGURG)`. Antwort mit `triggered`.
- `POST /data/check-epgrules` mit derselben Liste: ändert nichts. Vergleicht je Sendung die gespeicherte mit der neuen Liste, beide vom Original aus → `{ "events", "changed", "timers", "examples": [{ channel, starttime, field, before, after }] }`, höchstens 100 Beispiele.
- `POST /data/import-epgrules` mit `{ "text" }` → Ergebnis von `parseRegexpConf()` je Zeile. Speichert nichts.

Fehler: andere Version → 409 „Die EPG-Regeln wurden inzwischen geändert, bitte die Seite neu laden“. Ungültige Regel, Feld, Quelle oder Kanal → 400 mit Name der Regel und Text von PCRE2.

- [ ] **Schritt 1: Tests:** `saveAndRead` (Reihenfolge und Sonderzeichen `"<>\&` bleiben), `conflict` (409, Tabelle unverändert), `invalid` (400, Tabelle unverändert), `vdrRejected`, `tooLong` (Muster über 1000 Zeichen → 400), `previewReadOnly` (Prüfsumme aller Tabellen gleich), `previewCounts` (Zahlen wie eine eigene SQL-Abfrage), `previewOrder` (Vertauschen zweier Regeln zeigt die geänderten Sendungen), `importLines`, `noRight` (Nutzer ohne Recht → abgelehnt).
- [ ] **Schritt 2:** `web-test.sh` → schlägt fehl. Umsetzen → alle bestehen.
- [ ] **Schritt 3:** Vorschau mit der Kopie der echten Tabellen und 42 Regeln messen: unter 5 s.
- [ ] **Schritt 4:** Commit `Add the interface of the EPG rules for the web interface`.

### Aufgabe 6: Dialog im WebIf

**Dateien:** Neu `http/www/js/pages/epgrules.js`. Ändern `http/www/js/pages/settings.js` (Tab `rules`, „EPG-Regeln“, Recht `configEdit`), `http/www/css/epgd.css`, `http/www/lang/de.js`, `http/www/lang/help.de.js`.

**Verhalten:**
- Liste mit Ziehen (wie Kanalliste), Aktiv, Name, Feld, Quellen, Kanäle, Zahl geänderter Sendungen. Mehrfachauswahl: gemeinsam ein-/ausschalten, verschieben, löschen.
- Regel-Dialog wie im Entwurf. Umschalter „Text ersetzen“ / „Benannte Gruppen übernehmen“ statt `s`/`m`. Vorschau erst auf Knopfdruck, vorher/nachher nebeneinander, am Handy untereinander.
- Import: Text einfügen oder Datei wählen, Ergebnis je Zeile, Übernahme hängt die gültigen Regeln als Block an.
- Gespeichert wird die ganze Liste mit „Speichern“. Verlassen mit ungespeicherten Änderungen fragt nach, wie bei der Kanalliste.
- Kein Text aus der Datenbank wird als HTML eingesetzt.

- [ ] **Schritt 1:** Umsetzen, `node --check` für alle geänderten Dateien.
- [ ] **Schritt 2: Im Browser** gegen den Test-epghttpd prüfen, in Desktop-Breite und 390 px: anlegen, Vorschau, speichern, neu laden, verschieben, gemeinsam einschalten, importieren, ungültiges Muster, Konflikt aus zwei Fenstern, Regel mit Name `<b>x</b>`. Konsole ohne Fehler.
- [ ] **Schritt 3:** Commit `Add the page to edit the EPG rules`.

### Aufgabe 7: Gesamtprüfung und Dokumentation

**Dateien:** Ändern `README.md`, `TODO`. Wiki-Seite als Entwurf in `vdr-epg-daemon.wiki`, gekennzeichnet mit [Fork/MINIXJR].

- [ ] **Schritt 1: Probelauf** mit einer Kopie der echten Datenbank: Klammer-Regel einschalten, ganzer epgd-Lauf mit sngtv. Vergleich vorher/nachher: geänderte Sendungen, Timer (keiner verloren, keiner doppelt), `timersdone` nach Status. Dann Regel löschen → Texte wie vorher.
- [ ] **Schritt 2:** Alle Tests: `contrib/epgrules-test`, `contrib/tunercheck-test`, `contrib/timerdistribution-test`. Erwartet: `0 failed`.
- [ ] **Schritt 3:** README und Wiki-Entwurf: Zweck, Beispiel Klammer-Regel, Reihenfolge, Import, was epgfixer weiterhin macht. Commit `Describe the EPG rules`.
- [ ] **Schritt 4:** Durchsicht des ganzen Branches durch einen frischen Prüfer.
