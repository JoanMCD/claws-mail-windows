# Claws Mail 4.4.1 – Windows-Build mit parallelem Mailabruf ohne Blockieren

[English](README.md) · **Deutsch**

Ein inoffizieller, angepasster Windows-Build von [Claws Mail](https://www.claws-mail.org/) 4.4.1.
Gedacht für alle, die Claws Mail unter Windows täglich nutzen und genug davon
hatten, dass das Fenster beim Abruf vieler Konten einfriert oder ständig
Fehlerdialoge aufspringen. Dazu sind viele weitere Fehler behoben, siehe
unten.

<p align="center">
  <img src="docs/img/build-tab-de.png" alt="Hilfe > Über > Reiter Build" width="640">
</p>

> **Kein Support, keine Gewährleistung.** Das ist ein privates Projekt, geteilt als
> Service für andere Windows-Nutzer. Es entstand mit KI-Unterstützung
> („vibecoded“ mit Claude) und ist beim Autor täglich im Einsatz. Es ist aber
> **keine** offizielle Claws-Mail-Version und wurde vom Claws-Mail-Team nicht
> geprüft. Nutzung auf eigenes Risiko. Sichern Sie Ihre Mail-Ordner, und melden
> Sie Probleme mit diesem Build nicht beim Claws-Mail-Projekt.

## Was anders ist

### Neu

- **Mailabruf:** POP3-Konten werden parallel und im Hintergrund abgefragt,
  standardmäßig 4 gleichzeitig, höchstens 2 pro Server. Das Programm bleibt
  währenddessen bedienbar.
- **Server, die wiederholt nicht antworten**, überspringt die automatische
  Prüfung 30 Minuten lang.
- **Ruhige Fehlerbehandlung.** Fehler beim Abruf öffnen keine Dialoge mehr.
  Stattdessen wird der Umschlag im Tray-Icon hellrot und blinkt. Er wird wieder
  normal, sobald Sie den Fehlerbericht im Tray-Menü öffnen, das Protokoll öffnen
  oder das Icon anklicken.
- **Keine Passwort-Dialoge** bei der automatischen Prüfung.
- **Natives Windows-Tray-Icon** mit fester Kennung, damit sich Windows 11
  „immer anzeigen“ merkt. Ohne neue Mail zeigt es einen geschlossenen Umschlag,
  mit neuer Mail einen offenen Umschlag mit Brief. Es blinkt bei neuer Mail und
  hat ein natives Kontextmenü. Ein Klick blendet das Fenster ein oder aus, wie
  in der Taskleiste. Das Taskleisten-Symbol zeigt denselben Zustand.
- **Kopfzeilenleiste:**
  - Das **Datum** steht neben dem Betreff.
  - **„Zugestellt an:“** steht neben *An:*. Das ist die Adresse, an die der
    empfangende Server die Mail tatsächlich zugestellt hat (Envelope-To /
    Delivered-To). Die *An:*-Zeile schreibt der Absender selbst, dort kann alles
    stehen. So fällt Bcc-Spam wie `An: Recipients <irgendwer@example.in>` auf.
  - **Doppelklick** auf ein Feld (Von, An, Betreff, Datum, Zugestellt an)
    markiert das ganze Feld und kopiert es.
- **Strg+C funktioniert jetzt überall**, im Kopf ebenso wie im Mailtext und im
  eigenen Nachrichtenfenster.
- **Reiter „Build“** unter *Hilfe → Über*, auf Deutsch und Englisch, mit allen
  Änderungen.

<p align="center">
  <img src="docs/img/tray-menu-de.png" alt="Menü des Tray-Icons" width="360">
</p>

### Fehlerkorrekturen

- Der Verbindungsaufbau unter Windows blockierte die Oberfläche (synchrones DNS
  und connect, kein Timeout).
- TLS-Handschlag: Eine Warteschleife und `pthread_cancel` wurden ersetzt, es
  gibt jetzt einen echten Timeout.
- Socket-Leck: Fehlgeschlagene Verbindungen ließen Sockets offen, dadurch hing
  Claws beim Beenden.
- STARTTLS: möglicher Absturz beim Abbruch und 100 % CPU beim Warten.
- Speicherleck beim MH-Ordner-Scan, dazu unnötige Komplett-Scans nach jeder
  Zustellung.
- Cache-Dateien werden jetzt atomar ersetzt, Schreibfehler werden erkannt.
- Beenden während des Abrufs filtert und speichert jetzt sauber.
- Plugins aus einer anderen Claws-Installation mit gemeinsamer Konfiguration
  werden durch die eigenen ersetzt. Plugin-Pfade sind unabhängig von Groß- und
  Kleinschreibung.
- Mailliste: Spaltenköpfe waren nach seitlichem Scrollen abgeschnitten („Fro“
  statt „From“).
- Mailliste: Beim Ändern der Spaltenbreite im nicht maximierten Fenster sprang
  die Anzeige nach rechts, weil die Mausposition in Bildschirm- statt in
  Listenkoordinaten gelesen wurde.
- Strg+C im Mailtext tat nichts, nachdem ein Abruf im Hintergrund den Ordner
  aufgefrischt hatte. Im eigenen Nachrichtenfenster kopierte es aus dem
  Hauptfenster.
- Die Rechtschreibprüfung fand ihre Wörterbücher nicht (enchant-Pfad).
- Die Maus blieb nach dem Verschieben des Fensters während eines Abrufs
  gefangen.
- `memmem()` fehlte unter Windows, deshalb ließ sich 4.4.1 nicht bauen.

### Sicherheit

- **Filter für Link-Schemata (Windows).** Links aus Mails, HTML, PDF und
  Einladungen werden nur noch für `http(s)`, `ftp(s)`, `sftp`, `webcal(s)` und
  `mailto` geöffnet. Vorher wurde jedes Schema an Windows durchgereicht:
  `file://\\server\…` konnte den Windows-Anmelde-Hash verraten, `search-ms:`,
  `ms-msdt:` und andere konnten Programme starten. Unicode-Links kommen jetzt
  unverfälscht an.
- **POP3:** Eine negative oder leere `LAST`-Antwort eines Servers führte zu
  einem Speicherzugriff außerhalb des Puffers.

## Einstellungen

Die neuen Optionen stehen in `clawsrc`, Abschnitt `[Common]`. Ändern Sie sie
dort, während Claws Mail geschlossen ist:

| Schlüssel | Standard | Bedeutung |
|---|---|---|
| `inc_max_parallel` | 4 | Konten, die gleichzeitig abgerufen werden |
| `inc_max_per_host` | 2 | Gleichzeitige Verbindungen pro Server |
| `inc_host_fail_threshold` | 2 | Fehlschläge, bevor ein Server übersprungen wird |
| `inc_host_backoff_mins` | 30 | Minuten, die ein fehlerhafter Server übersprungen wird |
| `inc_error_popup` | 0 | 1 = Fehlerdialog automatisch öffnen (Verhalten des Originals) |

- **Sprache:** Claws folgt der Windows-Anzeigesprache. Um sie festzulegen,
  schreiben Sie `set LANG=en_US` oder `set LANG=de_DE` in ein Startskript, vor
  den Aufruf von `claws-mail.exe`.
- **Kopfzeilen- und Spaltennamen:** Übersetzen lassen sie sich unter
  *Konfiguration → Einstellungen → Sonstiges → Vermischtes → Kopfzeilennamen
  übersetzen*.
- **`CLAWS_LOCK_PORT`** (Umgebungsvariable): startet eine eigene Instanz neben
  einer laufenden, etwa zum Testen.

## Download

Fertige Builds liegen, sofern vorhanden, unter
[Releases](../../releases). Entpacken Sie das ZIP in einen eigenen Ordner und
starten Sie `claws-mail.exe`. Eine vorhandene Claws-Mail-Konfiguration
(`%APPDATA%\Claws-mail`) wird unverändert verwendet, **sichern Sie sie
vorher**.

Das Programm ist nicht signiert. Beim ersten Start zeigt Windows SmartScreen
eventuell „Der Computer wurde durch Windows geschützt“: auf *Weitere
Informationen → Trotzdem ausführen* klicken. Microsoft Defender prüft die
neuen Dateien beim ersten Start außerdem oft eine Weile. Wer sichergehen will,
vergleicht das ZIP mit der Prüfsumme in `SHA256.txt` aus dem Release.

## Selbst bauen

Dieses Repository ist ein Fork des offiziellen Claws-Mail-Git-Repositorys
(git.claws-mail.org). Es enthält die komplette Original-Historie bis zum
Release 4.4.1 und darauf zwei Commits, so sehen Sie genau, was geändert wurde:

1. Die Windows-Build-Korrektur (`memmem`).
2. Alle Änderungen dieses Builds.

Vergleich mit dem Original: `git diff 4.4.1 main`.

Gebaut wird mit MSYS2 (UCRT64):

1. Installieren Sie [MSYS2](https://www.msys2.org/). Installieren Sie dann die
   UCRT64-Toolchain und die Pakete für GTK3, GnuTLS, enchant, poppler und
   librsvg.
2. Bauen Sie die Abhängigkeiten, die es für UCRT64 nicht als Paket gibt
   (libetpan, ytnef): `windows/scripts/build-deps.sh`.
3. Führen Sie einmal `./autogen.sh` aus (braucht autoconf, automake, libtool,
   gettext, bison und flex aus MSYS2), denn ein Git-Checkout hat kein
   `configure`.
4. Führen Sie `windows/scripts/build.sh par all` und danach
   `windows/scripts/dist.sh par` aus.

Die Skripte enthalten Pfade vom Rechner des Autors (`/c/dev`, RAM-Disk `D:`).
Passen Sie sie jeweils oben im Skript an.

Wenn Sie lieber vom offiziellen Archiv ausgehen, finden Sie in
`windows/patches/` dieselben Änderungen als zwei Patch-Dateien
(`patch -p1`).

## Original und Dank

- **Claws Mail:** <https://www.claws-mail.org/>. Der Quelltext liegt im
  offiziellen Git-Repository unter <https://git.claws-mail.org/>. Fehler in
  Claws Mail selbst gehören in das
  [Bugzilla von Claws Mail](https://www.claws-mail.org/bugzilla/index.cgi).
- Herzlichen Dank an das **Claws-Mail-Team** und an Hiroyuki Yamamoto
  (Sylpheed) für mehr als 20 Jahre schnellen, ehrlichen Mail-Client.
- Dank an das **MSYS2**-Projekt und an die Autoren von GTK, GLib, GnuTLS,
  libetpan, enchant und all den anderen Bibliotheken, aus denen dieser Build
  besteht.
- Die Änderungen entstanden mit **Claude** (Anthropic) als Programmierassistent.

## Lizenz

Claws Mail steht unter der **GNU General Public License v3 oder neuer**. Die
Patches und Skripte in diesem Repository stehen unter derselben Lizenz, siehe
[COPYING](COPYING).

Dieses Programm wird in der Hoffnung verbreitet, dass es nützlich ist, aber
**ohne jede Gewährleistung**, sogar ohne die implizite Gewährleistung der
Marktreife oder der Eignung für einen bestimmten Zweck.
