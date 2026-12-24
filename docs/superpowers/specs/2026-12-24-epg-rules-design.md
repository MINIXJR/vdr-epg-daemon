# EPG-Regeln: Sendungsdaten in epgd und epg2vdr korrigieren

Stand: 2026-12-24, vom User freigegeben

## Wozu

Das Plugin epgfixer korrigiert nur Sendungen, die ein VDR über DVB empfängt. Sendungen aus
externen Quellen (sngtv, xmltv, epgdata) schreibt epgd direkt in die Datenbank, sie bleiben
unkorrigiert. Folge: „Panda, Gorilla & Co. (358)“ von sngtv und „Panda, Gorilla & Co.“ von DVB
haben verschiedene Vergleichstitel, eine schon aufgenommene Folge gilt als neu.

Stand 24.12.: 354 künftige sngtv-Sendungen haben eine Nummer am Titelende und einen Untertitel.

Idee des Users: ein allgemeiner „epgfixer in epgd“ für alle EPG-Daten, einstellbar im WebIf.

## Ziele

1. Regeln korrigieren Sendungen aller externen Quellen, bevor sie gespeichert werden, also vor
   Merge, Serienzuordnung und Suchtimern.
2. Die Regeln werden im WebIf gepflegt und liegen in der Datenbank.
3. Vor dem Speichern zeigt eine Vorschau an echten Sendungen, was eine Regel ändert.
4. Eine geänderte oder gelöschte Regel wirkt auch auf schon geladene Sendungen.
5. Schritt 2: dieselben Regeln gelten auch für DVB-Sendungen.

## Nicht-Ziele

- Kein eigenes epgfixer-Projekt und keine Schnittstelle zwischen VDR-Plugins.
- Keine Korrektur von Aufnahmen und keine Umbenennung schon angelegter Timer.
- Zeichensatz-Umwandlung (`charset.conf`): bei dir nicht in Benutzung.

## Darf nicht passieren

- Eine Regel macht Titel leer, oder eine fehlerhafte Regel hält den Import an.
- Das Original geht verloren, sodass eine falsche Regel nicht mehr rückgängig zu machen ist.
- Durch das Umstellen entstehen doppelte Timer.
- Der VDR wartet wegen einer langsamen Regel (epg2vdr arbeitet unter der Sperre des EPG).

## Entscheidungen des Users (2026-12-24)

- Lösung im eigenen Fork von epgd und epg2vdr statt Weiterentwicklung von epgfixer.
- Entwurf für beide Seiten, epgd und epg2vdr.

## Wege

1. **Fest in epgd und epg2vdr (gewählt).** Korrigiert vor dem Speichern, eine Regelliste für alles.
2. **epgd-Plugin.** Die Schnittstelle ist für EPG-Quellen gedacht, ein Plugin könnte Sendungen nur
   nachträglich in der Datenbank ändern. Ansatz `epgd-plugin-epgfixer` vom Dezember 2025.
3. **Eigener Dienst.** Prüft die Datenbank alle paar Sekunden, epgd kann schneller sein. Ansatz
   `epgd-plugin-epgfixer-py` vom Dezember 2025.

## Eine Regel

| Angabe | Bedeutung |
|---|---|
| Name | frei, für Liste und Log |
| Aktiv | ja/nein |
| Position | Regeln laufen von oben nach unten, jede sieht das Ergebnis der vorigen |
| Quellen | alle oder Auswahl (sngtv, xmltv, …, `vdr` = DVB ab Schritt 2) |
| Kanäle | alle oder Auswahl |
| Bedingung | optional: Feld + Muster, das passen muss |
| Feld + Muster | Titel, Untertitel oder Beschreibung, beim Ersetzen auch mehrere davon |
| Ersetzung | Text wie bei `s/…/…/`, oder leer lassen und benannte Gruppen benutzen wie bei `m/…/` |
| Schalter | `g i m s u x X` wie bei epgfixer |

- Muster sind PCRE2, damit deine Regeln unverändert passen. epgd bekommt dafür die
  Abhängigkeit `libpcre2-8`.
- Gruppen wie bei epgfixer: `title`, `shorttext`, `description`, `rating`, dazu `a…`/`p…` zum
  Anhängen und Voranstellen, und `(?<content:16>)` für die DVB-Genrenummer.
- **Neu:** `genre`, `country` und `year`. Deine Zeilen 77 und 80 benutzen sie schon, epgfixer
  wertet sie aber nicht aus. Diese drei Felder füllt eine Regel nur, wenn sie leer sind.
  Für sie, die Genrenummer und die Altersfreigabe gibt es kein Original: Nach dem Löschen einer
  Regel bleiben diese Werte stehen, bis die Sendung vorbei ist.
- Würde eine Regel den Titel leeren, wird sie für diese Sendung übersprungen.
- Import: Der Inhalt einer `regexp.conf` lässt sich einfügen. Das WebIf zeigt je Zeile, ob sie
  übernommen werden kann. Übernommene Regeln sind zuerst nicht aktiv.

### Reihenfolge

- Die Regeln laufen immer in der Reihenfolge der Liste, unabhängig von Feld, Quelle oder Kanal.
  Bedingungen prüfen den Stand nach der vorigen Regel, nicht das Original.
- Der Import behält die Reihenfolge der `regexp.conf` und hängt die Regeln als Block hinten an.
- Zusammengehörige Regeln (z. B. Zeilen 120 bis 124 und 140 bis 146) lassen sich gemeinsam
  markieren, einschalten und verschieben.
- Auch nach einer Änderung an nur einer Regel läuft immer die ganze Liste, vom Original aus.

## Speicherung

- Neue Tabelle `epgrules`, angelegt nur von epgd (`epg.dat`). epg2vdr öffnet sie nur.
- Parameter `epgd/epgRulesVersion`: ändert sich bei jedem Speichern. epgd und epg2vdr laden die
  Regeln neu, sobald er sich geändert hat. Kein Neustart.
- Neue Spalten in `events`: `ORIGTITLE`, `ORIGSHORTTEXT`, `ORIGLONGDESCRIPTION` und `RULEFLG`
  (welche Felder geändert wurden). Das Original wird **nur gespeichert, wenn eine Regel das
  Feld geändert hat**, die Datenbank wächst deshalb wenig.
- Gebraucht werden sie für: Regeln neu anwenden oder zurücknehmen ohne neuen Import, eine Vorschau
  mit echten Ausgangswerten, und damit Regeln wie `s/^/Originaltitel: /` nicht zweimal wirken.
  `RULEFLG` unterscheidet „nicht geändert“ von „Original war leer“.

## Verarbeitung

### Gemeinsamer Code

Neue Dateien `lib/epgrules.c` und `lib/epgrules.h`: Regeln laden, übersetzen, anwenden. Sie kennen
weder VDR noch HTTP und sind einzeln testbar. `lib` ist in beiden Repos eine **eigene Kopie**, kein
gemeinsames Verzeichnis. Die beiden Dateien bleiben in beiden Repos gleich, ein Test vergleicht sie.

### Externe Sendungen (Schritt 1)

In `cEpgd::parseEvent()` (`update.c`), durch das sngtv, xmltv und epgdata laufen:

1. Hat die gespeicherte Sendung Originale, werden sie zuerst zurückgeholt. Sonst bliebe ein
   korrigierter Wert stehen, wenn die Quelle das Feld nicht mehr liefert.
2. Werte der Quelle übernehmen wie heute.
3. Regeln anwenden, Originale geänderter Felder merken.
4. Danach wie heute die Vergleichsfelder (`COMPTITLE` …) bilden.

### Regel geändert: geladene Sendungen anpassen

epgd holt bei allen künftigen Sendungen der betroffenen Quellen die Originale zurück, wendet die
Regeln neu an und schreibt nur, was sich wirklich geändert hat (mit neuem `UPDSP`). Der nächste
Merge übernimmt diese Zeilen in `useevents`. Es wird nichts neu heruntergeladen.

**Geplante Timer:** Ihr Eintrag in `timersdone` enthält den alten Vergleichstitel. Bliebe er
stehen, würde eine Wiederholung derselben Folge nicht mehr erkannt. epgd passt deshalb im selben
Schritt die Vergleichsfelder der Einträge mit Status `Q` und `C` an, deren Timer auf eine geänderte
Sendung zeigt. Status und Name bleiben, gelöscht wird nichts. Einträge fertiger Aufnahmen (`R`)
bleiben unverändert.

**Fertige Aufnahmen** (Entscheidung vom 24.12.2026, „Ja, auch Historie“): epgd legt die korrigierten
Vergleichstexte in der Tabelle `timersdonerules` ab (`DONEID`, `COMPTITLE`, `COMPSHORTTEXT`), nur für
Einträge, die eine Regel ändert. Der Suchtimer und die Anzeige "schon aufgenommen" vergleichen mit dem
damaligen und dem korrigierten Text. Die Historie selbst ändert sich nicht. Die Quelle einer Aufnahme
ist nicht gespeichert, deshalb zählt hier nur die Kanal-Einschränkung einer Regel. Geänderte Regeln
berechnen die Tabelle neu, neue Einträge kommen vor jedem Suchtimer-Lauf dazu.

Grenze: Eine Sendung, für die keine Regel gilt (andere Quelle, anderer Kanal), wird mit ihrem eigenen
Titel verglichen. Hat sie die Nummer noch und die andere Ausstrahlung nicht mehr, entsteht ein zweiter
Timer. Für DVB entfällt das, sobald die Regel auch für `vdr` gilt.

### DVB-Sendungen (Schritt 2)

- `HandleEvent()` in epg2vdr wendet die Regeln vor dem Schreiben an, nach demselben Ablauf. Das
  betrifft den VDR, der das DVB-EPG in die Datenbank schreibt. Alle VDRs lesen von dort die
  korrigierten Daten.
- Schon gespeicherte DVB-Sendungen passt epgd an, wie oben. epg2vdr muss sie dafür nicht neu
  empfangen.
- Der VDR lädt die Regeln neu, wenn sich `epgRulesVersion` geändert hat. Geprüft wird das je
  Transaktion, also höchstens einmal je empfangenem EIT-Abschnitt mit Neuerungen.
- Hat ein VDR eine Sendung geschrieben, während epgd die Regeln neu anwendet, überschreibt epgd sie
  nicht (Vergleich von `UPDSP`), der VDR hat schon die neuen Regeln benutzt.
- Leerer Untertitel: Sendet der Sender keinen mehr, bleibt der alte nur stehen, wenn der Titel
  derselbe ist. Läuft zu dieser Zeit eine andere Sendung, werden Untertitel, Beschreibung, Inhalt
  (`CONTENTS`), Genre, Land und Jahr der alten gelöscht.
- `lib/epgrules.{c,h}` und `lib/epgrulerow.h` sind in epgd und epg2vdr dieselben Dateien, der Test im
  Plugin vergleicht sie.
- epgfixer und die Regeln dürfen nicht dieselbe Korrektur doppelt machen. Umstieg: Regeln
  importieren, für `vdr` einschalten, in epgfixer ausschalten.

### Sicherheit der Verarbeitung

- Ungültige Muster lehnt das WebIf beim Speichern mit der Fehlermeldung von PCRE2 ab.
- Jede Anwendung hat eine Obergrenze für den Rechenaufwand (Match-Limit von PCRE2). Wird sie
  überschritten, bleibt das Feld unverändert, und das Log nennt die Regel einmal je Lauf.
- Fehlt die Tabelle `epgrules` oder ist sie nicht lesbar, arbeitet epgd ohne Regeln weiter und
  meldet das im Log.

## WebIf

Neuer Dialog „EPG-Regeln“, Recht wie bei der Kanalzuordnung (`umConfigEdit`):

```
EPG-Regeln                                   [Neu] [regexp.conf importieren]
 ↕  Aktiv  Name                        Feld    Quellen   Kanäle  Geändert
 ↕  [x]    Klammer am Titelende        Titel   extern    alle    354
 ↕  [ ]    „Teil X“ → „(X)“            Untert. alle      alle      –

Regel bearbeiten: Klammer am Titelende
 Wenn   Untertitel  passt auf  .+
 In     Titel       suche      \s*\(\d+(\/\d+)?\)\s*$
 Ersetze durch      (leer)
 [Vorschau]
   vorher                                    nachher
   Panda, Gorilla & Co. (358)                Panda, Gorilla & Co.
   354 von 4770 Sendungen, 27 geplante Timer betroffen
 [Speichern] [Abbrechen]
```

(Zahlen der ersten Regel: Stand 24.12.)

- Die Vorschau rechnet mit den Originalen, ändert nichts und zeigt höchstens 100 Beispiele. Sie
  vergleicht das Ergebnis der ganzen Liste mit und ohne die Änderung. So fällt auch auf, wenn
  eine Regel an ihrer Position einer späteren die Grundlage nimmt.
- Oberfläche in Deutsch und Englisch wie das übrige WebIf.
- Ohne Regeln verhält sich epgd wie bisher. Mitgeliefert wird keine aktive Regel.

## Schritte

1. **Externe Quellen:** gemeinsamer Code, Tabelle, `parseEvent()`, Anpassen geladener Sendungen,
   WebIf mit Vorschau und Import. Nur epgd, die VDRs bleiben unberührt. Danach löst eine Regel
   dein aktuelles Problem.
2. **DVB:** Anwendung in epg2vdr. Erst epgd installieren, dann epg2vdr.
3. **epgfixer ablösen:** Offen ist dann noch, was epgfixer außer Regeln tut und bei dir aktiv ist:
   Sperrliste (Comedy Central), Klonen (ONE HD), HTML-Zeichen, überflüssige Formatierung, Titel im
   Untertitel, Beschreibung der Tonspuren. Dafür gibt es einen eigenen Entwurf.

Jeder Schritt wird einzeln geprüft, installiert und von dir abgenommen.

## Prüfung

- Einzeltests für `lib/epgrules.c`: alle deine aktiven Regeln mit Beispielen, Ergebnis verglichen
  mit epgfixer. Dazu Umlaute, leere Felder, Reihenfolge, ungültige und zu aufwendige Muster. Zweimal anwenden muss dasselbe ergeben wie einmal.
- Rückweg: Regel einschalten und wieder löschen muss alle Titel, Untertitel und Beschreibungen genau
  wiederherstellen.
- Probelauf mit einer Kopie der Datenbank: Anzahl geänderter Sendungen, Dauer des Imports, Timer und
  `timersdone` vorher und nachher.
- Vor der Installation Durchsicht durch einen frischen Prüfer.

## Noch ungeklärt

- 36 DVB-Sendungen haben trotz deiner epgfixer-Regel Klammer und Untertitel (z. B. „Schloss
  Einstein (652)“ / „Deutschland“). Warum epgfixer sie auslässt, ist nicht geklärt. Der Untertitel
  „Deutschland“ entsteht vermutlich, weil `events_cleanup` das Jahr aus „Deutschland 2014“ entfernt
  (das Jahr steht in `YEAR`). Bei solchen Reihen („Sturm der Liebe“) ist die Nummer das einzige
  Merkmal der Folge, die Regel sollte sie dort nicht entfernen.
- horchi ändert `events` und `epg.dat` ebenfalls. Bei jeder Übernahme seiner Versionen ist zu
  prüfen, ob die neuen Spalten erhalten bleiben.
