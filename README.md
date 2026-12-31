# DIY-FlipperZero

Firmware for a self-built Flipper based on the **WeAct STM32WB55CGU6** board, built on top of
[Unleashed](https://github.com/DarkFlippers/unleashed-firmware) `unlshd-098`.

> **The port to this board was written by Claude**, the AI model by [Anthropic](https://www.anthropic.com): the
> adaptation of the hardware layer, the one-interrupt-per-button input, the power-off mode and this page.
> [Loewe1111](https://github.com/Loewe1111) started the project, had the idea for the button wiring, and builds and tests
> the hardware. The firmware underneath is the work of the Unleashed and Flipper Devices teams, see
> [Credits](#credits-and-license).

Only the hardware layer is changed. The app API (88.39) is identical to the original, so prebuilt Unleashed apps for
this version run without being rebuilt.

> [!WARNING]
> **Never install an official Flipper or Unleashed update**, even if qFlipper or the mobile app offers one. It does not
> know this wiring. Likewise, do not install this firmware on a real Flipper Zero.

## Status

| Feature | Status |
| --- | --- |
| Display, buttons, SD card | works |
| Infrared, games | works (breadboard prototype) |
| Sub-GHz with CC1101 | implemented, not tested yet |
| Power off from the menu, wake up with "Back" | wake up fixed, not confirmed on the device yet |
| Reboot and DFU from the menu | works |
| Battery voltage with a voltage divider (optional) | implemented, not tested yet |
| Sound (optional) | works |
| Backlight brightness (optional) | implemented, not tested yet |
| RGB status LED (optional) | implemented, not tested yet |
| External SPI modules, UART | not tested yet |
| iButton | not available, its pin is used for sound |
| NFC | not adapted |
| 125 kHz RFID, vibration | no hardware support planned |

## Wiring

| Button | Pin | Other side |
| --- | --- | --- |
| Up | PA4 | GND |
| Down | PA5 | GND |
| Left | PA9 | GND |
| Right | PA8 | GND |
| Back | PA6 | GND |
| OK | PH3 (BOOT0) | **3V3, not GND** |

Every button has its own interrupt. No shift register (SN74HC165N) and no resistors are needed.

| Module | Pins |
| --- | --- |
| SPI, shared by all modules | SCK PB3, MISO PB4, MOSI PB5 |
| Display (ST7565/ST7567, 128x64) | CS PA3, DC PB1, RST PB0 |
| SD card | CS PA10 |
| CC1101 | CS PA15, GDO0 PA1 |
| Infrared | transmitter PB9, receiver PA0 |
| Speaker (optional) | PB8, see below |
| Backlight control (optional) | PE4, see below |
| RGB status LED (optional) | PA13, see below |
| External SPI module | CS PA7, GDO0/CE PB2 |
| UART | TX PB6, RX PB7 |
| Battery voltage (optional) | PA2, see below |

### Speaker (optional)

- **Passive piezo:** PB8 - 100 Ω - piezo - GND. It has to be a passive one: an active buzzer only knows its own tone.
- **Small speaker or magnetic buzzer:** do not connect it to the pin directly, it draws too much current. Use an NPN
  transistor: PB8 - 1 kΩ - base, emitter to GND, speaker between 3V3 and collector, with a series resistor that suits
  the speaker and a diode across the speaker (cathode to 3V3).

### Backlight and status LED (optional)

- **Backlight:** PE4, high is on. The blue LED on the board is connected to the same pin and lights up with it.
  - Up to about 10 mA: move the wire of the LED anode from 3V3 to PE4 and leave the cathode at GND. Keep the series
    resistor. Measure the current first, the pin is not made for much more.
  - More than that: use a transistor. With a separate cathode, PE4 - 1 kΩ - base of an NPN transistor, emitter to GND,
    collector to the cathode.
  - Without any of this, the backlight simply stays on.
- **Status LED:** one addressable LED with GRB color order (WS2812B, SK6812): PA13 - 330 Ω - DIN, 100 nF between VDD and
  GND. Supply it from the battery (4.2 V max.) or from 3V3 if the LED allows it, not from 5 V: the 3.3 V data signal
  would be too low. PA13 is DIO on the 4 pin debug header: a debugger can then only connect while the board is held in
  reset. An ordinary four-legged RGB LED needs three PWM pins, which this board does not have left.

### Battery voltage (optional)

For a **single LiPo cell (4.2 V max.)** only, more cells can damage the board:

- 100 kΩ from battery plus to PA2
- 100 kΩ from PA2 to GND
- 100 nF from PA2 to GND

Connect the divider directly to the battery, not to the output of a boost converter. The board and the battery need a
common GND. The firmware detects the divider on its own.

## Installation

The firmware and the SD card package are available under [Releases](../../releases).

1. Back up the SD card on your PC. If it already has an `apps` folder, rename it, for example to `apps_old`.
2. Extract the SD card package into the root of the card. Infrared and the settings are apps on the card too and are
   missing without the package.
3. Hold OK and briefly press reset on the board. It starts in DFU mode.
4. Install the `.dfu` with [qFlipper](https://flipperzero.one/update) using "Install from file".
5. Restart with the card inserted.

Step 3 also works if a firmware no longer boots.

## Building

```sh
git clone --recursive https://github.com/Loewe1111/DIY-FlipperZero.git
cd DIY-FlipperZero
./fbt COMPACT=1 DEBUG=0 firmware_all
```

On Windows, the last command is `.\fbt.cmd COMPACT=1 DEBUG=0 firmware_all`. On the first run, `fbt` downloads the
required tools. The result is `build/f7-firmware-C/firmware.dfu`.

## Differences from the original

- **Power off** puts the processor into deep sleep, "Back" wakes it up. The modules stay powered.
- **Battery:** there is no gauge chip. With the divider at PA2, the voltage is measured and the charge level is
  estimated from it, so it reads too high while charging. Without the divider, a fixed 100 % and 4.2 V are shown.
- **ADC:** this chip package has no VREF+ pin, so the internal 2.048 V / 2.5 V reference must stay off. Measurements
  use the supply voltage as the reference and correct for its actual value. This also applies to apps.
- **SPI clock:** SD 8 MHz, display 2 MHz, CC1101 2 MHz. If you see SD errors or display glitches, increase the divider
  (`furi_hal_spi_diy_*`) in [`furi_hal_spi_config.c`](targets/f7/furi_hal/furi_hal_spi_config.c).
- **Pins without a function** on this board (C0, C1 and C3 of the header, vibration and others) are mapped to pads that
  are not bonded out on the chip.

The pin mapping is in [`furi_hal_resources.h`](targets/f7/furi_hal/furi_hal_resources.h).

## Credits and license

- **Claude (Anthropic)** wrote the port to this board. The changes are in
  [commit 80db8ff](https://github.com/Loewe1111/DIY-FlipperZero/commit/80db8ff1d61d833caad056b6ff3082e500e80f65).
- **[Loewe1111](https://github.com/Loewe1111)**: project, button wiring idea, hardware and testing.
- **[Unleashed Firmware](https://github.com/DarkFlippers/unleashed-firmware)** is the base, with its full history in this
  repository. Its original front page is at [documentation/UnleashedReadMe.md](documentation/UnleashedReadMe.md).
- **[Flipper Zero Firmware](https://github.com/flipperdevices/flipperzero-firmware)** by Flipper Devices is the original
  behind it.
- **[GthiN89](https://github.com/GthiN89/FuckingCheapFlipperZero-DIY-Flipper-zero-The-real-on)** came up with the DIY
  build on this board and its original wiring.

License: [GPL-3.0](LICENSE), same as Unleashed.

This is a private hobby project and is not affiliated with Flipper Devices or Anthropic. Only use radio, infrared and
the other features with your own devices and within the law.
