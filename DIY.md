# DIY-Flipper: Unleashed auf dem WeAct STM32WB55CGU6

Basis ist Unleashed `unlshd-098`. Angepasst ist nur die Hardware-Schicht, die App-Schnittstelle (API 88.39)
ist unverändert. Fertige Unleashed-Apps für diese Version laufen deshalb ohne Neubau.

## Verdrahtung

| Funktion | Pin |
| --- | --- |
| Hoch / Runter / Links / Rechts / Zurück | PA4 / PA5 / PA6 / PA8 / PA9, jeweils gegen GND |
| OK | PH3 (BOOT0) gegen 3V3 |
| SPI gemeinsam (Display, SD, CC1101, extern) | SCK PB3, MISO PB4, MOSI PB5 |
| Display | CS PA3, DC PB1, RST PB0 |
| SD-Karte | CS PA10 |
| CC1101 | CS PA15, GDO0 PA1 |
| Infrarot | Sender PB9, Empfänger PA0 |
| iButton | PB8 (Emulation geht nicht, teilt sich den Interrupt mit Rechts) |
| Externes SPI-Modul | CS PA7, GDO0/CE PB2 |
| UART | TX PB6, RX PB7 |

## Unterschiede zum Original

- **Ausschalten** legt den Prozessor schlafen, Zurück weckt ihn. Die Module bleiben mit Strom versorgt.
- **Akku**: Es gibt keinen Messchip, angezeigt werden feste 100 %.
- **SPI-Takt**: SD 8 MHz, Display 2 MHz, CC1101 2 MHz. Bei Wackelkontakten oder langen Kabeln in
  `targets/f7/furi_hal/furi_hal_spi_config.c` den Teiler (`furi_hal_spi_diy_*`) erhöhen.
- **NFC** ist nicht angepasst und ohne Chip abgeschaltet. RFID, Vibration, Lautsprecher und LED fehlen.
- Beim Einschalten Links halten startet DFU, OK halten startet den Bootloader des Chips.

Niemals ein offizielles Unleashed-Update installieren: Es kennt diese Verdrahtung nicht.
