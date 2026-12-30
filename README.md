# DIY-FlipperZero

Firmware für einen selbst gebauten Flipper mit dem Board **WeAct STM32WB55CGU6**, auf Basis von
[Unleashed](https://github.com/DarkFlippers/unleashed-firmware) `unlshd-098`.

Angepasst ist nur die Hardware-Schicht. Die App-Schnittstelle (API 88.39) ist unverändert, deshalb laufen
fertige Unleashed-Apps für diese Version ohne Neubau.

> [!WARNING]
> Installiere **niemals ein offizielles Flipper- oder Unleashed-Update**, auch wenn qFlipper oder die Handy-App
> es anbieten. Es kennt diese Verdrahtung nicht. Umgekehrt gehört diese Firmware nicht auf einen echten Flipper Zero.

## Stand

| Funktion | Stand |
| --- | --- |
| Display, Tasten, SD-Karte | läuft (Breadboard-Prototyp) |
| Infrarot, Spiele | läuft (Breadboard-Prototyp) |
| Sub-GHz mit CC1101 | eingebaut, noch nicht getestet |
| Ausschalten, Neustart, DFU über das Menü | eingebaut, noch nicht getestet |
| Externe SPI-Module, UART, iButton lesen | noch nicht getestet |
| iButton-Emulation | geht nicht, bitte nicht starten (teilt sich den Interrupt mit „Rechts“) |
| NFC | nicht angepasst |
| 125-kHz-RFID, Lautsprecher, Vibration, LED, Akkuanzeige | keine Hardware dafür vorgesehen |

## Verdrahtung

| Taste | Pin | Andere Seite |
| --- | --- | --- |
| Hoch | PA4 | GND |
| Runter | PA5 | GND |
| Links | PA6 | GND |
| Rechts | PA8 | GND |
| Zurück | PA9 | GND |
| OK | PH3 (BOOT0) | **3V3, nicht GND** |

Jede Taste hat ihren eigenen Interrupt. Ein Schieberegister (SN74HC165N) und Widerstände sind nicht nötig.

| Modul | Pins |
| --- | --- |
| SPI, gemeinsam für alle Module | SCK PB3, MISO PB4, MOSI PB5 |
| Display (ST7565/ST7567, 128x64) | CS PA3, DC PB1, RST PB0 |
| SD-Karte | CS PA10 |
| CC1101 | CS PA15, GDO0 PA1 |
| Infrarot | Sender PB9, Empfänger PA0 |
| iButton | PB8 |
| Externes SPI-Modul | CS PA7, GDO0/CE PB2 |
| UART | TX PB6, RX PB7 |

## Installieren

Firmware und SD-Karten-Paket liegen unter [Releases](../../releases).

1. SD-Karte am PC sichern. Einen vorhandenen Ordner `apps` umbenennen, zum Beispiel in `apps_alt`.
2. Das SD-Karten-Paket ins Hauptverzeichnis der Karte entpacken. Auch Infrarot und die Einstellungen sind Apps
   auf der Karte, ohne das Paket fehlen sie.
3. OK gedrückt halten und kurz Reset auf dem Board drücken. Das Board startet im DFU-Modus.
4. Die `.dfu` in [qFlipper](https://flipperzero.one/update) über „Install from file“ installieren.
5. Mit eingesteckter Karte neu starten.

Schritt 3 klappt auch dann, wenn eine Firmware nicht mehr startet.

## Selbst bauen

```sh
git clone --recursive https://github.com/Loewe1111/DIY-FlipperZero.git
cd DIY-FlipperZero
./fbt COMPACT=1 DEBUG=0 firmware_all
```

Unter Windows heißt der letzte Befehl `.\fbt.cmd COMPACT=1 DEBUG=0 firmware_all`. Beim ersten Mal lädt `fbt` die
nötigen Werkzeuge herunter. Das Ergebnis ist `build/f7-firmware-C/firmware.dfu`.

## Unterschiede zum Original

- **Ausschalten** legt den Prozessor in den Tiefschlaf, „Zurück“ weckt ihn. Die Module bekommen weiter Strom.
- **Akku:** Ohne Messchip werden feste 100 % angezeigt.
- **SPI-Takt:** SD 8 MHz, Display 2 MHz, CC1101 2 MHz. Bei SD-Fehlern oder Bildstörungen in
  [`furi_hal_spi_config.c`](targets/f7/furi_hal/furi_hal_spi_config.c) den Teiler (`furi_hal_spi_diy_*`) erhöhen.
- **Pins ohne Funktion** auf diesem Board (C0, C1 und C3 der Stiftleiste, Vibration und andere) liegen auf
  Anschlüssen, die am Chip nicht herausgeführt sind.

Die Pinbelegung steht in [`furi_hal_resources.h`](targets/f7/furi_hal/furi_hal_resources.h).

## Herkunft und Lizenz

- [Unleashed Firmware](https://github.com/DarkFlippers/unleashed-firmware) ist die Grundlage, mit vollständiger
  Historie in diesem Repo. Die ursprüngliche Startseite liegt unter
  [documentation/UnleashedReadMe.md](documentation/UnleashedReadMe.md).
- [Flipper Zero Firmware](https://github.com/flipperdevices/flipperzero-firmware) von Flipper Devices ist das Original
  dahinter.
- [GthiN89](https://github.com/GthiN89/FuckingCheapFlipperZero-DIY-Flipper-zero-The-real-on) hat die Idee und die
  ursprüngliche Verdrahtung für dieses Board entwickelt.

Die Anpassungen wurden mit Claude geschrieben. Lizenz: [GPL-3.0](LICENSE), wie bei Unleashed.

Dies ist ein privates Bastelprojekt ohne Verbindung zu Flipper Devices. Nutze Funk, Infrarot und Co. nur mit eigenen
Geräten und im Rahmen der Gesetze.
