# Timer-Verteilung Schritt 3: Vorschläge zum Verschieben bei Timerkonflikten

Stand: 2026-12-21, Entwurf

## Wozu

Timerkonflikte erkennt epgd seit Schritt 2 zuverlässig (Geräte, Bündelung und
Empfang je VDR aus `vdrdevices`/`vdrchannels`) und zeigt sie in der Übersicht und
in der Timerliste. Aufgelöst werden sie bisher von Hand: nachsehen, welcher andere
VDR zu dieser Zeit frei ist, und den Timer im Dialog verschieben. Das soll das WebIf
abnehmen: Es sagt, wohin ein Timer passt, und verschiebt ihn per Klick. Neue Timer,
die im WebIf angelegt werden, sollen einen Konflikt gar nicht erst unbemerkt erzeugen.

Schritt 4 (später, eigener Branch) verteilt Timer von Suchtimern mit VDR „any“ schon
beim Anlegen automatisch. Er nutzt dieselbe Rechnung, deshalb kommt sie hier zuerst.

## Ziele

1. Je Konflikt ein **Vorschlag**: eine Verschiebung eines Timers auf einen anderen VDR,
   mit der der Konflikt verschwindet. Ein Knopf führt sie aus.
2. Unter dem Vorschlag **alle anderen Möglichkeiten** (jeder beteiligte Timer × jeder
   passende VDR), jeweils mit Knopf. Der Nutzer entscheidet, der Vorschlag ist nur die
   Voreinstellung.
3. VDRs, auf die ein Timer **nicht** passt, erscheinen mit Grund, ohne Knopf.
4. **Timerdialog:** Beim Speichern prüft das WebIf vorher, ob der Timer einen Konflikt
   erzeugt. Wenn ja: Warnung mit den beteiligten Timern und den Knöpfen
   „Auf <VDR> speichern“ (je passender VDR, Vorschlag zuerst) und „Trotzdem speichern“.
5. Neue Einstellung je VDR im Setup von epg2vdr: **„Tuner für Live-TV freihalten“**
   (Ja/Nein, Standard Nein).
6. Die Konfliktprüfung (Mail, Meldungen, Anzeige) beachtet diese Einstellung ebenfalls:
   Ist zu einer Zeit kein Tuner für Live-TV frei, ist das ein Konflikt.

## Nicht-Ziele

- Keine automatische Verschiebung (Schritt 4).
- Keine Suche nach Wiederholungen im EPG als Ausweg (später).
- Kein Verschieben laufender Aufnahmen.
- Keine Prioritäten-Logik über Schritt 2 hinaus.
- CAM/Entschlüsselung wird nicht berücksichtigt (wie Schritt 1/2).

## Anti-Ziele (wäre ein Fehlschlag, auch wenn es technisch läuft)

- Ein Vorschlag, der auf dem Ziel-VDR einen neuen Konflikt erzeugt oder dort den
  Live-TV-Tuner belegt.
- Zwei Rechnungen (Server und Browser), die auseinanderlaufen.
- Feste Werte im Code statt Einstellungen.
- Empfangsarten fest eingebaut („Sat oder IPTV“) – gerechnet wird nur mit dem, was der
  VDR über seine Geräte veröffentlicht.
- Ein Sonderweg neben horchis Mustern: Einstellungen je VDR kommen aus dem
  epg2vdr-Setup und stehen in `vdrs`, Tabellen/Spalten legt nur epgd über `epg.dat` an.

## Vorgaben

- **Reihenfolge der Ziel-VDRs** für den Vorschlag: zuerst die laufenden VDRs, ein
  ausgeschalteter VDR (Reserve, wird von epgd geweckt) zuletzt. Innerhalb gleicher Stufe:
  der VDR mit den wenigsten Timern im betroffenen Zeitraum (Vorschlag, nicht vom User
  entschieden). Als Ziel kommen nur
  VDRs in Frage, die ihre Geräte veröffentlicht haben (`vdrdevices`).
  Entscheidung des Users 21.12.: feste Reihenfolge per Einstellung `timerVdrOrder`, vor
  Läuft/Aus und Auslastung. Der Parameter (epgd, WebIf-Tab System) enthält VDR-Namen mit
  Komma getrennt (Vergleich mit `vdrs.name`, ohne Groß-/Kleinschreibung, Leerzeichen um die
  Namen egal); nicht genannte VDRs kommen nach allen genannten, leer = keine feste
  Reihenfolge (wie bisher). Die Reihenfolge gilt nach „Suchtimer mit VDR any zuerst“ (das
  betrifft, welcher Timer verschoben wird) und auch für die Alternativen beim Speichern
  eines Timers (`data/check-timer`).
- **Welcher Timer verschoben wird** (Vorschlag): einer, dessen Verschiebung allein den
  Konflikt löst; bevorzugt ein Timer, der von einem Suchtimer mit VDR „any“ stammt, vor
  einem fest zugeordneten oder von Hand angelegten (Vorschlag, nicht vom User
  entschieden). Wenn kein einzelner Timer reicht:
  kein Vorschlag, nur die Liste (mit Grund).
- **Laufend / ausgeschaltet:** `vdrs.STATE = 'attached'` gilt als laufend, alles andere
  als ausgeschaltet. Die Zeile von epgd selbst in `vdrs` (ohne `vdrdevices`) ist nie ein
  Ziel. (Eigene Entscheidung.)
- **Ausgeschaltete VDRs** sind gültige Ziele. epgd weckt einen VDR, der einen nicht
  übernommenen Timer hat, sobald der Timer innerhalb seiner Weckzeit startet
  (`update.c` `wakeupVdrsForTimers`): Spalte `timers.WAKEUPHOURS` des Timers, leer =
  Einstellung `timerWakeupHours` (Branch `pr/webif-timer-defaults`, Standard 48), 0 = nie
  wecken. Wecken braucht `vdrs.MAC`. Anzeige: „<VDR> (wird geweckt)“. Hat der Timer
  Weckzeit 0 oder der VDR keine MAC: Ziel mit Grund, ohne Knopf. (Eigene Entscheidung.)
- **Verschieben** wie heute im Timerdialog: alte Zeile ACTION='D', neue Zeile mit dem
  Ziel-VDR, ACTION='C'; der Done-Eintrag bleibt am Timer (DONEID wird übernommen).
  Server-Funktion: vorhandener Weg über `data/save-timer` / `modifyCreateTimer`.
- **„Tuner für Live-TV freihalten“** bedeutet: Zu jeder Zeit bleibt mindestens ein
  für **jeden** Sender, den dieser VDR empfängt, ein freier Tuner, der ihn empfangen
  kann; ein Tuner zählt nur als frei, wenn seine ganze Bündelgruppe frei ist (gebündelte
  Tuner: alle Tuner dieses Kabels frei). Die freien Tuner decken also zusammen alle
  Sender ab. Beispiel (alle drei VDRs des Users): Sat-Tuner empfangen 112 Sender, IPTV
  die übrigen 42 – einen einzelnen Tuner für alle gibt es nicht, deshalb diese Regel.
  Gilt für jeden Sender, auch IPTV (User 2026-12-21): ist das einzige IPTV-Gerät belegt,
  ist das ein Konflikt. Mehr IPTV-Geräte gibt der Startparameter des iptv-Plugins
  (`-d <Anzahl>`), die Regel rechnet dann von selbst mit ihnen. Eine Grenze des Anbieters
  für gleichzeitige Streams kennt VDR nicht, sie bleibt unberücksichtigt.
  Gilt immer, nicht zeitabhängig.
- **Beteiligte Timer bei „kein Tuner für Live-TV frei“:** die zu dieser Zeit laufenden
  Timer auf den Tunern, deren Freigabe die Abdeckung wiederherstellen würde. „Ein Timer
  reicht“ heißt: ohne ihn ist die Regel wieder erfüllt. (Eigene Entscheidung.) Hilfetext im Setup:
  „Ein Tuner bleibt für Live-TV frei. Bei gebündelten Tunern (ein Kabel für mehrere
  Tuner) bleiben alle Tuner dieses Kabels frei.“
- Sprache: UI-Texte über `tr()` (Plugin) bzw. die Sprachdateien des WebIf, Code und
  Kommentare englisch.

## Ansätze

**Wo die Einstellung „Tuner für Live-TV freihalten“ gesetzt wird**

- A) Setup von epg2vdr, Spalte in `vdrs` – **gewählt** (User 2026-12-21). Folgt dem
  Muster von `shareinweb` und `usecommonrecfolder`. Kosten: Schemaänderung in
  `epg.dat`, epg2vdr muss auf allen VDRs aktualisiert werden (erst epgd, dann epg2vdr).
- B) Einstellung im WebIf, gespeichert von epgd. Alles zentral, aber ein Weg, den es
  für Einstellungen je VDR bisher nicht gibt – verworfen.

**Wo gerechnet wird**

- Im Server mit der vorhandenen Klasse `cTunerCheck` (`lib/tunercheck.c`), erweitert
  um eine Was-wäre-wenn-Abfrage – **einziger sinnvoller Weg**.
- Rechnung im Browser – verworfen: zweite Kopie der Logik, läuft mit der Zeit
  auseinander.

## Entschiedene Teile des Wie

1. **epgd, Schema:** neue Spalte `vdrs.keeplivetuner` (UInt, 1, Data) in `configs/epg.dat`,
   Feldname `KEEPLIVETUNER`. Fehlt der Wert (alte epg2vdr-Version): 0.
2. **epg2vdr:** Setup-Punkt „Tuner für Live-TV freihalten“ (Ja/Nein), SetupStore
   `KeepLiveTuner`, in `vdrs` schreiben wie `USECOMMONRECFOLDER`: beim Anmelden und
   sofort nach einer Änderung im Setup (`updateRecFolderOption`, epg2vdr `update.c`).
   `SHAREINWEB` wird nur beim Anmelden geschrieben, das reicht hier nicht.
   Keine eigene Tabellenanlage im Plugin.
3. **`cTunerCheck`:** kennt je VDR die Einstellung; die Prüfung „gleichzeitig empfangbar“
   verlangt bei gesetzter Einstellung zusätzlich einen freien Tuner nach der Regel oben.
   Rechnung bleibt ohne Datenbank (testbar wie in Schritt 2).
4. **Was-wäre-wenn:** Funktion „passt Timer T (Sender, Start, Ende) auf VDR V zu den dort
   vorhandenen Timern“ – liefert ja/nein und bei nein den Grund (Sender dort nicht
   empfangbar / Konflikt mit <Timern> / kein Tuner für Live-TV frei / VDR ohne
   veröffentlichte Geräte).
5. **Konflikte mit Vorschlägen:** `data/timerconflicts` liefert je Konflikt zusätzlich
   `proposal` (Timer-ID, Ziel-VDR) und `options` (alle Paare Timer × VDR mit
   `fits`, `reason`, `wakeup`).
6. **Prüfen vor dem Speichern:** neuer Endpunkt (z.B. `data/checktimer`), nimmt die
   Felder des Dialogs (VDR, Sender, Zeiten bzw. Event), antwortet mit den Konflikten
   auf dem gewählten VDR und den passenden anderen VDRs. Speichern selbst bleibt
   `data/save-timer`. Bei VDR „any“: prüfen, ob der Timer auf irgendeinen VDR passt;
   warnen nur, wenn auf keinen (die Wahl des VDR für „any“ ist Schritt 4). Wöchentliche
   Timer: nur der nächste Termin, wie in Schritt 2. (Eigene Entscheidungen.)
7. **WebIf:** Konfliktkarte in der Übersicht und Konflikt-Status in der Timerliste
   zeigen Vorschlag + aufklappbare andere Möglichkeiten; Timerdialog ruft vor dem
   Speichern die Prüfung auf und zeigt bei Konflikt die Warnung (Ziel 4).

## Dem Builder überlassen

- Genaue JSON-Feldnamen, Aufbau der Klassen und Funktionen, Aufteilung in Commits.
- Darstellung im Detail (Texte, Aufklappen, Stil), solange sie zu den vorhandenen
  Konfliktkarten aus Schritt 2 passt.
- Tests: Was-wäre-wenn und Live-TV-Regel mit nachgebildeten Geräten und den echten
  Konfliktfällen (Kopie der echten Timer wie in Schritt 2; Fall 23.12.: DMAX gegen
  Das Erste auf einem VDR mit einem Kabel; ein VDR mit zwei Kabeln + IPTV für die
  Live-TV-Regel).

## Bekannte Grenzen (aus Schritt 2, bleiben)

- Timer mit VDR „any“, die noch kein VDR übernommen hat, zählen auf keinem VDR mit.
- Vor-/Nachlauf kennt erst der VDR; noch nicht übernommene Timer rechnen ohne.
- VDR verschiebt laufende Aufnahmen nicht zwischen Kabeln; bei zwei Kabeln kann ein
  Konflikt übersehen werden.
