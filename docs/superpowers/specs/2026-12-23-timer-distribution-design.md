# Timer-Verteilung Schritt 4: „Auto“-Timer automatisch auf die VDRs verteilen

Stand: 2026-12-23, vom User freigegeben

## Wozu

Ziel des Users: „dass die Timer automatisch so verteilt werden, dass es möglichst keine
Konflikte gibt“. Heute übernimmt einen Timer mit VDR „Auto“ (`any`) der VDR, der ihn zuerst
abholt, ohne Prüfung auf Konflikte. Entstandene Konflikte zeigt epgd an und schlägt eine
Verschiebung vor, auflösen muss sie der User.

## Ziele

1. Legt ein Suchtimer mit VDR „Auto“ einen Timer an, wählt epgd dafür einen VDR, auf den
   der Timer ohne Konflikt passt.
2. Entsteht später ein Konflikt, verschiebt epgd von selbst einen beteiligten „Auto“-Timer,
   wenn das den Konflikt löst.
3. Von Hand im WebIf mit VDR „Auto“ angelegte Aufnahme-Timer bekommen ihren VDR beim Speichern
   nach denselben Regeln wie in 1.

## Nicht-Ziele

- Wiederholung suchen, wenn ein Timer auf keinen VDR passt (später möglich).
- Priorität der Timer auswerten.
- Mehrere Timer gemeinsam verschieben, um einen Konflikt zu lösen.
- Änderungen in epg2vdr. Im OSD mit „Auto“ angelegte Timer übernimmt weiter der erste VDR.

## Darf nicht passieren

- Ein Timer aus einem Suchtimer mit fest eingestelltem VDR landet auf einem anderen VDR. Manche
  Aufnahmen müssen auf einem bestimmten VDR liegen, weil sie sonst dort niemand sehen kann.
- Eine laufende Aufnahme wird abgebrochen.
- Ein Timer, den der User selbst auf einen VDR gelegt hat, wandert weiter.
- Eine Sendung wird nicht aufgenommen, weil epgd keinen passenden VDR gefunden hat.
- Ein Timer wechselt ständig zwischen zwei VDRs.

## Entscheidungen des Users (2026-12-23)

- Ein fest eingestellter VDR bleibt fest.
- Passt ein „Auto“-Timer auf keinen VDR: trotzdem anlegen und den Konflikt melden.
- Verteilt wird beim Anlegen und später bei neuen Konflikten.
- (2026-12-21) Reihenfolge der VDRs nach `timerVdrOrder`, danach laufende vor
  ausgeschalteten, danach Auslastung.

## Wege

1. **epgd verteilt beim Anlegen und später (gewählt).** Löst auch Konflikte, die erst durch
   spätere Timer, verschobene Sendungen oder die Vor-/Nachlaufzeiten entstehen. Ein Timer
   kann dafür nach dem Anlegen den VDR wechseln.
2. **epgd verteilt nur beim Anlegen.** Einfacher, aber spätere Konflikte und die schon
   geplanten Timer bleiben Handarbeit.
3. **Jeder VDR prüft beim Abholen selbst.** Verworfen: Ein VDR kennt die Lage auf den anderen
   nicht, und alle VDRs müssten gleichzeitig aktualisiert werden.

## Verhalten

### Schalter

Neuer Parameter `epgd/timerDistribution` (ja/nein) im Tab „System“, Vorgabe **aus**: Nach der
Installation ändert sich nichts, bis der User ihn einschaltet. Aus = Verhalten wie bisher.

### Beim Anlegen

- Nur Aufnahme-Timer. Umschalt-Timer mit „Auto“ bleiben wie bisher.
- Ziele sind die VDRs, die im WebIf geteilt sind und ihre Geräte veröffentlicht haben. epgd
  nimmt nach der Reihenfolge oben den ersten, auf den der Timer passt (`evalFit()`), und trägt
  ihn als `VDRUUID` ein. Die Zeile „any“ mit Status „-“ entsteht dann nicht mehr.
- Passt er auf keinen, entscheidet der Grund aus `evalFit()`, innerhalb gleicher Stufe die
  Reihenfolge: zuerst VDRs, denen nur der freie Tuner für Live-TV fehlt, dann solche mit einem
  Konflikt. Der Konflikt wird wie bisher gemeldet (Mail, WebIf, OSD).
- Ein VDR, der aus ist und nicht geweckt werden kann, wird nie gewählt.
- Bleibt keiner übrig (kein Empfang, keine veröffentlichten Geräte): „any“ wie bisher.
- Ersetzt der Timer einen, dessen Sendung der Anbieter verschoben hat (`rejectedTimers`), und
  hatte der User diesen selbst auf einen VDR gelegt, behält der neue VDR und `SOURCE`. Die
  Zuordnung muss dafür vor der Wahl des VDR geschehen, nicht wie heute nach dem Anlegen.
- Schlägt das Anlegen auf dem gewählten VDR fehl (Status E), wird es wie heute nicht auf
  einem anderen VDR wiederholt.
- Ein Suchtimer-Lauf legt oft viele Timer an. Jeder angelegte Timer zählt für die folgenden
  desselben Laufs mit. Timer, Geräte und VDRs werden dafür einmal je Lauf geladen, nicht für
  jeden Timer neu.
- Vor- und Nachlauf kennt nur der VDR. Bei noch nicht übernommenen Timern rechnet epgd mit den
  Zeiten der Sendung. Ein dadurch übersehener Konflikt fällt nach der Übernahme auf und wird
  vom nächsten Abschnitt gelöst.

### Später

- Wann: nach jedem Suchtimer-Lauf und alle 15 Minuten, vor der Konflikt-Mail, damit sie nur
  meldet, was übrig bleibt. Unabhängig davon, ob die Mail wegen ihrer Stundengrenze ausfällt.
- Verschoben werden darf ein Timer, wenn alles zutrifft:
  - er stammt aus einem Suchtimer, der **jetzt** auf „Auto“ steht (`fromAny`),
  - `SOURCE` ist `epgd`, der User hat ihn also weder verschoben noch geändert
    (WebIf setzt `webif`, das OSD die UUID des VDR),
  - sein VDR hat ihn übernommen und es ist kein Auftrag offen (`ACTION` = A, `STATE` = P). Sonst
    ginge z. B. eine noch nicht ausgeführte Anpassung an eine verschobene Sendung verloren,
  - er läuft nicht und beginnt frühestens in 15 Minuten,
  - er wird nicht gerade verschoben (siehe unten) und das Ziel hat ihn nicht schon abgelehnt,
  - die Verschiebung löst den Konflikt, und er passt auf das Ziel (`evalMove()`,
    `solvesConflict()`).
- Unter den Möglichkeiten entscheidet dieselbe Reihenfolge wie beim Vorschlag
  (`proposalBefore()`), aber nur unter den erlaubten Timern. Ein Vorschlag, der einen
  festen Timer verschiebt, wird nie ausgeführt.
- Nach jeder Verschiebung wird neu gerechnet, weil sie weitere Konflikte lösen kann. Jeder
  Timer wird je Lauf höchstens einmal verschoben. Da das Ziel immer frei ist, entsteht dort
  kein neuer Konflikt.
- **Verschoben wird in zwei Schritten**, damit keine Aufnahme verloren geht:
  1. epgd legt eine Kopie des Timers mit derselben `DONEID` für den neuen VDR an, der alte
     Timer bleibt bestehen.
  2. Erst wenn der neue VDR die Kopie übernommen hat, löscht epgd den alten Timer.
  Lehnt der neue VDR ab (Status E), bleibt alles beim Alten. Hat er 15 Minuten vor dem Start
  noch nicht übernommen, z. B. weil er aus ist, zieht epgd die Kopie zurück.
  Lehnt der neue VDR ab, setzt epg2vdr den gemeinsamen Eintrag der Auftragshistorie auf „f“.
  epgd stellt ihn wieder auf „C“, sonst würde eine Wiederholung zusätzlich geplant.
  Zurückgezogen wird eine nicht übernommene Kopie direkt in der Datenbank (Status D), ohne
  Auftrag an den VDR, damit der gemeinsame Eintrag unberührt bleibt.
  Gelingt die Verschiebung nicht, besteht der Konflikt weiter: Schlimmstenfalls wird eine der
  beteiligten Sendungen nicht oder unvollständig aufgenommen, wie heute ohne Verteilung.
- Hat der neue VDR die Kopie bis zur nächsten Prüfung (15 Minuten) nicht übernommen oder lehnt er
  ab, meldet epgd den Konflikt wie bisher. So bleibt Zeit, ihn von Hand zu lösen.
- Zusammengehörige Timer erkennt epgd an gleicher `DONEID` und `SOURCE` = `epgd`, eine neue
  Spalte ist nicht nötig. Timer ohne `DONEID` werden nicht verschoben.
- Gehört einer der beiden Timer inzwischen dem User (`SOURCE` ist nicht mehr `epgd`), bleibt seiner
  bestehen und epgd entfernt den anderen, den alten Timer erst nach der Übernahme des neuen.
- Löscht der User während der Verschiebung den alten Timer oder schaltet ihn ab, wird auch die Kopie
  entfernt. Löscht er die Kopie, bleibt der alte Timer und wird nicht noch einmal verschoben.
  Von epgd selbst gelöschte Timer sind dafür in `INFO` mit „moved automatically“ gekennzeichnet.
- Wird der Suchtimer während der Verschiebung auf den VDR des alten Timers festgelegt, wird die Kopie entfernt.
- Das Verschieben in `cSearchTimer::modifyCreateTimer()` ist dafür nicht verwendbar: Es sucht den
  Timer mit der UUID des Ziels und findet ihn deshalb nicht (anders als die Funktion in `webstore.c`).
- Jede Verschiebung wird gemeldet wie das Anlegen eines Timers (Tabelle `messages` und Log):
  Titel, Zeit, von welchem auf welchen VDR.

### Suchtimer von „Auto“ auf einen festen VDR gestellt

Seine geplanten Timer auf anderen VDRs verschiebt epgd auf den festen VDR, auch ohne Konflikt
und auch, wenn dort einer entsteht (er wird gemeldet). Es gelten dieselben Bedingungen und
dieselben zwei Schritte. Sonst lägen Aufnahmen weiter auf dem falschen VDR.

### Schon geplante Timer

Stellt der User einen Suchtimer auf „Auto“, gelten auch dessen geplante Timer sofort als
„Auto“ (außer von Hand geänderte). Verschoben werden nur die, die an einem Konflikt beteiligt sind.

Beispiel vom 2026-12-23: Alle vier Konflikte entstehen aus zwei Suchtimern, die fest auf
vdrserver stehen. Laut Berechnung gibt es für jeden eine Lösung, sobald beide auf „Auto“
stehen.

## Bekannte Grenzen

- Ein im WebIf mit „Auto“ angelegter Timer wird nur beim Speichern verteilt. Danach ist er von
  einem Timer, den der User bewusst auf diesen VDR gelegt hat, nicht zu unterscheiden.
- Ändert der User einen Timer im eigenen Timer-Menü von VDR, bleibt `SOURCE` = `epgd`. epgd
  darf ihn dann weiter verschieben. Das Menü von epg2vdr ist nicht betroffen.
- Ist der bisherige VDR ausgeschaltet, löscht er den verschobenen Timer erst nach dem Start.
- Voraussetzung auf allen VDRs: epg2vdr mit `pr/move-timer-done`, sonst setzt das Löschen des
  alten Timers den gemeinsamen Eintrag der Auftragshistorie auf „gelöscht“.

## Einbau

- `lib/tccfit`: Auswahl des VDR und Auswahl der Verschiebung als Funktionen ohne
  Datenbank, damit sie sich ohne Datenbank testen lassen.
- `lib/searchtimer.c`: `createTimer()` und eine neue Funktion für die spätere Verteilung.
  In `createTimer()` braucht auch der Eintrag der `DONEID` den gewählten VDR statt des VDR
  des Suchtimers: Der Schlüssel von `timers` ist ID + VDRUUID, sonst fehlt die `DONEID` und die
  Wiederholungsprüfung verliert den Bezug.
- `update.c`: Aufruf nach dem Suchtimer-Lauf und in der 15-Minuten-Prüfung.
- `webstore.c`: VDR nur beim Speichern eines **neuen** Timers wählen. Ein vorhandener Timer
  wechselt dadurch nie den VDR.
- `lib/parameters.c`, WebIf: Schalter mit Texten in allen Sprachen, Hilfetext.
- Branch `pr/timer-distribution` auf Basis von `all-fixes`.

## Prüfung

- Auswahlfunktionen: bevorzugter VDR frei / belegt / ohne Empfang, alle belegt, keine
  Geräte, Gleichstand, fester Timer im Konflikt, von Hand geänderter Timer, laufender Timer,
  Start in weniger als 15 Minuten, Konflikt ohne Lösung.
- Mit Test-Datenbank: Suchtimer-Lauf mit mehreren gleichzeitigen Sendungen, `DONEID` und
  Wiederholungsprüfung, kein Hin und Her über mehrere Läufe, Schalter aus = wie bisher.
- Mit einer Kopie der echten Daten: die vier Konflikte mit beiden Suchtimern auf „Auto“.
- Am Test-VDR: Verschieben ohne Verlust der Auftragshistorie, neuer VDR lehnt ab, neuer VDR
  bleibt aus, Suchtimer von „Auto“ auf fest gestellt.

## Eigene Festlegungen, mit dem Entwurf freigegeben

- Der Schalter ist nach der Installation aus.
- 15 Minuten Mindestabstand bis zum Start, gleich dem Abstand der Prüfung. Der neue VDR muss
  den Timer noch abholen können.
- Von „Auto“ auf einen festen VDR umgestellte Suchtimer ziehen ihre geplanten Timer nach.
- Ein Timer wird erst auf dem alten VDR gelöscht, wenn der neue ihn übernommen hat.
- Auch ein Konflikt „kein Tuner frei für Live-TV“ führt zur Verschiebung, falls die Option auf
  dem VDR eingeschaltet ist.
