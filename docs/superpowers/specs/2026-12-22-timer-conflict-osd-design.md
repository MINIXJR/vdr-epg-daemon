# Timer-Verteilung Schritt 3b: Timerkonflikte im OSD von epg2vdr

Stand: 2026-12-22, vom User freigegeben

## Wozu

Konflikte zeigt und löst bisher nur das WebIf. Am Fernseher meldet sie heute epgsearch.
epgsearch und live-ng sollen auf Dauer entfallen (User 2026-12-22). Dafür braucht epg2vdr
dasselbe: eine Meldung im OSD und eine eigene Seite für Timerkonflikte.

epgsearch übersieht außerdem Konflikte bei gebündelten Tunern und kann auf seiner
Konfliktseite nicht verschieben. epgd kann beides schon.

## Ziele

1. **Meldung im OSD** wie bei epgsearch: „Timerkonflikt am <Zeit>! Anzeigen?“, bei mehreren
   „<n> Timerkonflikte! Erster am <Zeit>. Anzeigen?“. OK öffnet die Konfliktseite.
   - regelmäßig, Abstand einstellbar
   - sofort, wenn im OSD ein Timer angelegt oder geändert wurde und einen Konflikt hat
2. **Konfliktseite** „Timerkonflikte“ als eigener Eintrag im Plugin-Menü: alle Konflikte
   aller VDRs, je Konflikt die beteiligten Timer und der Vorschlag von epgd.
3. **Auflösen** auf dieser Seite: verschieben, ausschalten, löschen, Wiederholung suchen.

## Nicht-Ziele

- Übrige Funktionen von epgsearch und live-ng (eigene Sammlung, eigene Entwürfe).
- Automatisches Verschieben (Schritt 4).
- Kennzeichnung in der Timerliste und in der Programmübersicht des OSD.
- Anzeige, wie viel Prozent einer Aufnahme übrig bleiben (zeigt epgsearch, rechnet epgd nicht).
- Ersatz der `Epgsearch-*`-Dienste für andere Plugins.

## Anti-Ziele

- Eine zweite Konfliktrechnung im Plugin.
- VDR oder das OSD hängt, weil epghttpd nicht antwortet.
- VDR beendet sich langsamer als bisher (VDR wartet beim Stoppen höchstens 10 s).
- Zugangsdaten zum WebIf im Setup jedes VDR.

## Ansätze

- **A) Plugin fragt epghttpd – gewählt (User 2026-12-22).** `data/timerconflicts` gibt es
  schon, gerechnet wird bei jeder Anfrage neu (gemessen unter
  20 ms). Immer aktuell, keine neuen Tabellen. Kosten: epghttpd muss laufen, Adresse und
  Anmeldung müssen gelöst werden.
- B) epgd schreibt die Ergebnisse alle 15 min in die Datenbank, Plugin liest (bisheriger
  Plan im TODO). Verworfen: bis zu 15 min alt, neue Tabellen, keine sofortige Prüfung.
- C) Plugin rechnet selbst. Verworfen: zwei Rechnungen, die auseinanderlaufen.

## Vorgaben

Alles in diesem Abschnitt ist, wenn nicht anders vermerkt, ein Vorschlag, nicht vom User
entschieden.

### Adresse und Anmeldung (epgd-Repo)

- epghttpd schreibt beim Start und nach einem Reconnect zur Datenbank zwei Einträge in `parameters`
  (Owner `epgd`, keine Schemaänderung):
  - `webifUrl`: `http://<ip>:<port>`, mit `HttpTls` `https://…`. IP wie im Link der
    Konflikt-Mail (`update.c` `sendTccMail`): `HttpDevice`, sonst `NetDevice`.
  - `vdrToken`: Zufallswert (`getUniqueId()`), einmal erzeugt und dann behalten.
- Beide bekommen in `cParameters` `visible = no` und den Standard NULL. `visible` verhindert
  heute nur das Ausliefern: `storeParameters` muss unsichtbare Einträge zusätzlich ablehnen.
  Die Definitionen gibt es doppelt (epgd `lib/parameters.c`, Plugin `parameters.c`), beide
  brauchen die Einträge.
- Das Plugin schickt den Token als Header `X-Epg2vdr-Token`. Stimmt er, ist genau
  `data/timerconflicts` erlaubt (nur lesen), auch mit `needLogin` und auch mit der
  Basic-Anmeldung bei TLS. Für alle anderen Adressen ändert der Header nichts.
- Token nie ins Log: `setParameter` protokolliert heute den Wert und die Debug-Ausgabe
  alle Header, beides muss den Token auslassen.
- Begründung: Wer den Token lesen kann, hat schon Zugriff auf die Datenbank. Der Token
  gibt also keine zusätzlichen Rechte.
- TLS: Das Plugin prüft das Zertifikat nicht (üblich ist ein selbst erstelltes). Die
  Verbindung zur Datenbank ist heute auch unverschlüsselt.
- Fehlt `webifUrl` (epgd zu alt): Seite meldet „Timerkonflikte brauchen eine neuere Version
  von epghttpd“, keine regelmäßige Prüfung, ein Logeintrag. Kein Rückfall auf einen
  anderen Weg. Reihenfolge der Installation: erst epgd, dann epg2vdr.

### Abfrage (epg2vdr)

- libcurl ist schon Build-Abhängigkeit, wird aber nicht gelinkt. Nicht `lib/curl.c`
  verwenden: gemeinsamer statischer Puffer, nicht für mehrere Threads geeignet, und
  `lib/` stammt gemeinsam mit epgd von horchi. Eigene kleine Klasse im Plugin.
- Verbindungsaufbau höchstens 1 s, gesamte Anfrage höchstens 3 s.
- Während einer Anfrage hält das Plugin keinen VDR-Lock und keine offene Transaktion. Der
  OK-Zweig des Timerdialogs hält den Kanal-Lock bis zu seinem Ende (`menutimers.c`), die
  Prüfung muss danach laufen.
- **Verschieben geht nicht über epghttpd**, sondern über das vorhandene `modifyTimer()` des
  Plugins, wie im Timerdialog. `data/move-timer` benachrichtigt alle VDRs nacheinander,
  bevor es antwortet; ein hängender VDR würde die Antwort weit über 3 s verzögern, obwohl
  schon verschoben ist. Wie bei `storeMoveTimer`: Zustand vorher aus der Datenbank lesen,
  gelöschte und laufende Timer nicht verschieben, TCCMAILCNT des neuen Timers leeren.

### Regelmäßige Prüfung und Meldung

- Ein eigener Thread holt nur die Konflikte. Die Frage zeigt der Hauptthread über
  `MainThreadHook()` mit `Interface->Confirm` (7 s), und nur wenn kein OSD offen ist, sonst
  beim nächsten Mal. `Skins.QueueMessage` mit Warten scheidet aus: Beim Stoppen arbeitet
  VDR die Meldungen nicht mehr ab, und ein wartender Thread lässt sich nicht wecken.
- Der Thread endet beim Stoppen spätestens nach der laufenden Anfrage (3 s). Er wird vor
  dem Update-Thread zum Beenden aufgefordert, damit sich die Wartezeiten nicht addieren.
- Setup von epg2vdr:
  - „Timerkonflikte prüfen alle (min)“: 0 = aus, Standard 30 (wie epgsearch)
  - „Nicht während der Wiedergabe melden“: Standard Nein. Bei Ja erscheint die Meldung
    trotzdem, wenn der Konflikt in weniger als 2 Stunden beginnt (wie epgsearch).
- Gemeldet werden nur Konflikte, die noch bevorstehen (`start` in der Zukunft), auch „kein
  Tuner für Live-TV frei“ (dann mit diesem Text statt „Timerkonflikt“).
- Gemeldet werden nur Konflikte des **eigenen** VDR (wie heute: `RemoteConflictCheck = 0`
  in epgsearch). Die Seite zeigt alle VDRs.
- Die Meldung wiederholt sich bei jeder Prüfung, solange der Konflikt besteht (wie
  epgsearch). Mail und WebIf-Meldung von epgd bleiben unverändert.
- Erste Prüfung nicht direkt beim Start, sondern nach einem vollen Abstand.
- Ist epghttpd nicht erreichbar: ein Logeintrag beim Übergang. Nach drei fehlgeschlagenen
  regelmäßigen Prüfungen in Folge erscheint **einmal** „Timerkonflikte können nicht geprüft
  werden: epghttpd nicht erreichbar“ (User 2026-12-22). Erst nach einer erfolgreichen
  Prüfung kann sie wieder kommen. Sie wartet nicht auf eine Taste.
- Öffnen über `cRemote::CallPlugin("epg2vdr")` und ein Merkzeichen, das `MainMenuAction()`
  auswertet.

### Nach dem Anlegen oder Ändern im OSD

- Gilt für: Aufnahmetaste in der Programmübersicht, Speichern im Timerdialog (auch
  Verschieben, dann zählt die neue Timer-ID), Einschalten in der Timerliste.
- Nach dem Speichern werden die Konflikte geholt. Enthält ein bevorstehender den
  gespeicherten Timer:
  Rückfrage „Timerkonflikt am <Zeit>! Anzeigen?“ (`Interface->Confirm`), OK öffnet die
  Konfliktseite. Gilt für jeden Ziel-VDR, nicht nur den eigenen.
- Bei VDR „any“ und bei Umschalt-Timern keine Prüfung.
- Ist epghttpd nicht erreichbar: Der Timer ist gespeichert, nur ein Logeintrag.

### Konfliktseite

```
Timerkonflikte
So 27.12. 20:00   vdrserver
   19:11-20:29  Storage Wars 16x03
   19:59-21:27  Storage Wars 16x01
 > 20:00-22:00  Tatort: Dann sind wir Helden  -> yavdrbox

[Verschieben] [Aus] [Löschen] [Wiederholung]
```

- Kopfzeile je Konflikt (nicht auswählbar): Tag, Zeit, VDR. Bei `kind = livetuner`
  zusätzlich „kein Tuner für Live-TV frei“.
- Der Vorschlag (`proposal`) steht als „-> <VDR>“ an seinem Timer, bei `wakeup` „(wird
  geweckt)“.
- Wie in der WebIf-Übersicht entfällt ein Konflikt, dessen Timer alle in einem größeren
  Konflikt desselben VDR stecken (`overview.js` `conflictList`).
- Keine Konflikte: „Keine Timerkonflikte“. Nicht erreichbar: „epghttpd nicht erreichbar“.
- Tasten:
  - **Rot „Verschieben“:** am vorgeschlagenen Timer Rückfrage „Auf <VDR> verschieben?“. An
    jedem anderen Timer eine Liste der VDRs aus `options`: passende auswählbar, die
    übrigen mit Grund und nicht auswählbar. Passende, die den Konflikt allein nicht lösen
    (`solves = false`), tragen den Zusatz „löst den Konflikt nicht allein“. An
    laufenden Timern keine rote Taste.
  - **Grün „Aus“, Gelb „Löschen“:** wie in der Timerliste, gleicher Code, gleiche
    Rückfragen. Ein ausgeschalteter Timer erzeugt keinen Konflikt mehr und verschwindet von
    der Seite; wieder einschalten geht in der Timerliste.
  - **Blau „Wiederholung“:** wie Taste 1 der Timerliste, nur bei Timern mit Sendung.
  - **OK:** Timerdialog wie in der Timerliste. **Info:** Sendungsinfo wie in der Timerliste.
- Nach jeder Aktion und nach dem Schließen eines Untermenüs neu laden, Auswahl bleibt
  möglichst stehen.
- Der Menüeintrag erscheint wie „Timer“ nur bei `shareInWeb`. Ohne `shareInWeb` auch keine
  Prüfung.

### Zugehöriger Fehler: Done-Eintrag beim Verschieben

Übernimmt der neue VDR einen verschobenen Timer, bevor der alte ihn löscht, setzt der alte
danach den gemeinsamen Eintrag in `timersdone` auf 'D' (`epg2vdr/timer.c` `updateTimerDone`,
aufgetreten am 21.12. bei Snowpiercer 02x06). Der Timer ist dann geplant, gilt im Verlauf aber
als gelöscht. Beim Löschen den Eintrag nur noch auf 'D'/'J' setzen, wenn kein anderer
Timer mit dieser DONEID geplant, angefordert oder am Aufnehmen ist. Eigener Branch, weil er
auch das Verschieben im WebIf und im Timerdialog betrifft.

## Aufteilung

- epgd: Branch `pr/timer-conflict-osd` auf `pr/timer-move-proposals`: Parameter, Token.
- epg2vdr: Branch `pr/timer-conflict-osd` auf `pr/keep-live-tuner`: Abfrage, Prüfung,
  Meldung, Seite, Setup, Übersetzung (de).
- epg2vdr: Branch `pr/move-timer-done`: Done-Fehler.
- TODO-Eintrag „Timerkonflikte auch im OSD“ an Weg A anpassen.

## Dem Builder überlassen

- Klassen, Dateinamen, Aufteilung in Commits, genaue Texte und Spaltenbreiten.
- Tests: Token (ohne, falsch, richtig; mit und ohne `needLogin`; fremde Adresse), Antwort
  einlesen mit echten Beispielen, epghttpd aus bzw. hängend, VDR-Stopp während Anfrage und
  während einer Meldung, Verschieben in beiden Reihenfolgen für den Done-Fehler.

## Bekannte Grenzen

- Ohne laufenden epghttpd keine Meldung im OSD (Mail und WebIf-Meldung kommen von epgd).
- Grenzen der Rechnung wie in Schritt 2 und 3.
