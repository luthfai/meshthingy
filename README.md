# meshthingy

> An off-grid LoRa mesh communicator — a pocket-sized ESP32-S3 node that sends
> text and GPS position over kilometres of open ground, with no cell tower, no
> SIM, no subscription, and no internet.

<sub>KiCad 10 · 2-layer · 71 × 46 mm · ESP32-S3 + SX1262 LoRa · USB-C · Li-Ion · hardware rev R1</sub>

<p align="center">
  <img src="docs/meshthingy-f.png" alt="meshthingy board, front view" width="820">
</p>

> [!NOTE]
> **Rev R1 is built and working.** Two boards run the [firmware](firmware/) in this
> repository, one as a pocket node and one plugged in as a fixed repeater, on a
> live Meshtastic mesh. It's still a first revision: read
> [Known issues](#known-issues-in-r1) before you order one.

## Project status

| Stage | Status |
| --- | --- |
| Schematic | ✅ Done |
| PCB layout | ✅ Done — 0 DRC violations, 0 unconnected items |
| PCB fabrication and assembly | ✅ Two R1 boards built |
| Power, charging, USB, display, lever | ✅ Working |
| LoRa radio | ✅ Working both ways — repeats packets for stock Meshtastic nodes, which repeat its own |
| WiFi, Bluetooth, sensors | ✅ Working |
| Firmware | ✅ [In this repository](firmware/), or run stock Meshtastic |
| GPS performance, battery life, sleep current, range | ⬜ Not measured yet |

**Quick links:** [Firmware](firmware/README.md) ·
[Bill of materials](#bill-of-materials) · [Building it](#building-it) ·
[Assembly notes](#assembly-notes) · [Pin map](#pin-map) · [License](#license)

---

## What this board is for

Phones stop working the moment you leave coverage. **meshthingy** doesn't need
coverage — it *is* the network.

Each board is one node in a self-healing [Meshtastic](https://meshtastic.org)
mesh. Nodes talk directly to each other over licence-free LoRa radio, and every
node automatically relays traffic for its neighbours. Two units give you a
private long-range walkie-talkie for text; a handful scattered across a valley,
a campsite, a ridgeline, or a city block give everyone in that area a shared
messaging network that keeps working when nothing else does.

LoRa trades bandwidth for range and power: it reaches **several kilometres**
line-of-sight on a small Li-Ion cell — far past Wi-Fi or Bluetooth, and without
the power budget a cellular radio demands.

Typical uses: hiking and backcountry trips, sailing, off-road convoys, festival
and event crews, neighbourhood emergency preparedness, and as a low-cost
long-range telemetry link for remote sensors.

The onboard GPS, environmental and motion sensors mean a node is useful even
with nobody holding it — leave one plugged in by a high window and it becomes a
weather station that also extends everyone's range.

## Features

- **ESP32-S3-WROOM-1** — dual-core MCU with Wi-Fi and Bluetooth LE for phone pairing, native USB
- **HT-RA62 LoRa module** (SX1262) — long-range sub-GHz radio on an SMA edge-mount connector
- **ATGM336H GNSS** — position reporting on a U.FL active antenna, with a rechargeable backup cell for warm starts
- **0.96" OLED** — read messages without a phone
- **BME280** — temperature, humidity, barometric pressure, on a slotted island away from board heat
- **LIS3DSH accelerometer** — wake-on-motion and orientation, with interrupt to the MCU
- **USB-C charging** — BQ24072 Li-Ion charger with power-path, so it runs while charging
- **Soft power switch** — the lever's push turns the node on; firmware holds power and can turn itself off
- **JST-PH battery connector** — standard single-cell Li-Ion / LiPo, polarity marked on the silkscreen
- **Vibration motor driver** — SI2302 low-side switch with flyback diode, for silent alerts in a pocket
- **Buzzer, status LED, and a side lever switch** (CW / CCW / push) for headless operation
- **Test points** on every bus for bring-up and debugging

## System architecture

```mermaid
flowchart TB
    subgraph RF["📡 Radio"]
        LORA["<b>U4 · HT-RA62</b><br/>SX1262 LoRa"]
        SMA["J4 · SMA<br/>edge mount"]
        LORA --- SMA
    end

    subgraph CORE["🧠 Core"]
        MCU["<b>U7 · ESP32-S3-WROOM-1</b><br/>Wi-Fi · BLE · dual core"]
    end

    subgraph NAV["🛰️ Navigation"]
        GPS["<b>U2 · ATGM336H</b><br/>GNSS receiver"]
        UFL["J3 · U.FL<br/>active antenna"]
        EEP["U8 · AT24CS32<br/>EEPROM"]
        BAT2["C13 · XH414H<br/>backup cell"]
        UFL --- GPS
        GPS -->|"private I²C"| EEP
        BAT2 -.->|"keeps time"| GPS
    end

    subgraph IO["🔌 I²C peripherals"]
        OLED["U1 · 0.96in OLED"]
        BME["U9 · BME280<br/>temp · humidity · pressure"]
        ACC["U10 · LIS3DSH<br/>accelerometer"]
    end

    subgraph UX["🎛️ Interface"]
        BUZ["LS1 · buzzer"]
        LED["D2 · status LED"]
        SW["U5 · lever switch"]
        VIB["Q4 · SI2302<br/>vibration motor"]
    end

    MCU <==>|"<b>SPI</b> + BUSY/RST/DIO1"| LORA
    MCU <-->|"<b>UART</b> + 1PPS"| GPS
    MCU <-->|"<b>I²C</b> · IO13/IO14"| OLED
    MCU <-->|"<b>I²C</b>"| BME
    MCU <-->|"<b>I²C</b> + INT→IO48"| ACC
    MCU -->|IO16| BUZ
    MCU -->|IO21| LED
    MCU -->|IO15| VIB
    SW -->|"IO10/11/12"| MCU

    classDef core fill:#4f46e5,stroke:#3730a3,color:#fff,stroke-width:2px
    classDef radio fill:#0891b2,stroke:#0e7490,color:#fff
    classDef nav fill:#059669,stroke:#047857,color:#fff
    classDef periph fill:#d97706,stroke:#b45309,color:#fff
    classDef ux fill:#7c3aed,stroke:#6d28d9,color:#fff
    class MCU core
    class LORA,SMA radio
    class GPS,UFL,EEP,BAT2 nav
    class OLED,BME,ACC periph
    class BUZ,LED,SW,VIB ux
```

## Power path

USB-C and the battery both feed a power-path charger, so the node keeps running
while it charges and switches over seamlessly when USB is unplugged. The 3.3 V
buck converter is only enabled while something holds the power latch on.

```mermaid
flowchart LR
    USB["<b>J1</b><br/>USB-C<br/>5 V in"] -->|VBUS| CHG
    BATT["<b>J2</b><br/>Li-Ion cell<br/>JST-PH"] <-->|charge / discharge| CHG
    CHG["<b>U6 · BQ24072</b><br/>Li-Ion charger<br/>+ power path"] -->|VSYS| BUCK
    LATCH["<b>Power latch</b><br/>Q2 · Q3"] -->|BUCK_EN| BUCK
    BUCK["<b>U3 · TPS62046</b><br/>3.3 V step-down<br/>via L2"] -->|"+3V3"| RAIL

    BTN["Lever push"] -.-> LATCH
    PG["USB present<br/>(PGOOD)"] -.-> LATCH
    HOLD["IO9 · SYS_EN<br/>(firmware hold)"] -.-> LATCH

    RAIL["<b>+3V3 rail</b>"] --> M1["ESP32-S3"]
    RAIL --> M2["LoRa"]
    RAIL --> M3["GNSS"]
    RAIL --> M4["Sensors + OLED"]
    RAIL --> M5["Buzzer + vib motor"]

    classDef src fill:#dc2626,stroke:#991b1b,color:#fff,stroke-width:2px
    classDef conv fill:#ea580c,stroke:#c2410c,color:#fff,stroke-width:2px
    classDef rail fill:#16a34a,stroke:#15803d,color:#fff,stroke-width:2px
    classDef load fill:#475569,stroke:#334155,color:#fff
    classDef ctl fill:#64748b,stroke:#475569,color:#fff
    class USB,BATT src
    class CHG,BUCK conv
    class RAIL rail
    class M1,M2,M3,M4,M5 load
    class LATCH,BTN,PG,HOLD ctl
```

### Turning on and off

The buck converter's enable is driven by a PNP switch (`Q2`) from a latch node
that is pulled low by any one of three sources, each isolated by a 1N4148WS:

1. **Lever push** (`U5`, `D7`) — pressing it powers the board up.
2. **USB present** (`PGOOD` from `U6`, `D4`) — the node is always on while plugged in.
3. **Firmware hold** (`IO9` / `SYS_EN` through `Q3`) — firmware must drive IO9 high
   early in boot, or the board switches off again when the lever is released.
   Driving IO9 low (with USB unplugged) powers the node down.

The MCU can read the lever push on `IO10` and USB presence on `IO17` (both through
diodes, active low, use internal pull-ups). The latch diodes must stay
low-leakage silicon parts — Schottkys leak enough to half-enable the buck when off.

### Charger settings (U6 · BQ24072)

| Setting | Part | Value |
| --- | --- | --- |
| Fast-charge current | `R4` = 1k (1%) | ≈ 890 mA |
| USB input current limit | `R5` = 1k2, EN2 = 1 / EN1 = 0 | ≈ 1.34 A |
| Safety timers | `R6` = 47k | pre-charge ≈ 38 min, fast charge ≈ 6.3 h |
| Termination | `TD` tied low | enabled |
| Battery temperature | `R3` = 10k fixed on `TS` | no thermistor, sensing disabled |
| Charge enable | `IO18` (`R7` pull-down) | low = charging allowed |

`VSYS` follows the battery (and tracks VBAT + 225 mV while charging). `IO8` reads
`VSYS / 2` through `R16`/`R17` — that is the battery voltage when running on battery.

## Board

| | |
| --- | --- |
| **Dimensions** | 71.0 × 46.0 mm, cut-out under the ESP32 antenna, milled slots isolating the BME280 |
| **Stackup** | 2 layers (F.Cu / B.Cu), 1.6 mm |
| **Components** | 96 footprints, 353 pads (329 SMD, 22 through-hole, 2 NPTH), 378 vias |
| **Density** | 66% front, 9% back — almost everything lives on the front |
| **Copper** | GND pour on both layers, pour cut back under the RF connectors and antennas |
| **Design rules** | 0.175 mm clearance, 0.2 mm minimum track, 0.6 / 0.3 mm vias |
| **Assembly** | SMD on the front, 0805 passives; through-hole only for `J2`, the OLED header and the USB-C shell tabs |

Everything routes on two layers, which keeps this a cheap board to order from any
prototype fab at standard tolerances.

### Assembled views

<table>
  <tr>
    <td width="50%" align="center">
      <img src="docs/meshthingy-f.png" alt="Front, populated" width="100%"><br>
      <sub><b>Front</b> — LoRa and GNSS modules, ESP32-S3, USB-C, buzzer, GPS backup cell, motor driver</sub>
    </td>
    <td width="50%" align="center">
      <img src="docs/meshthingy-b.png" alt="Back, populated" width="100%"><br>
      <sub><b>Back</b> — labelled test points for every bus, vibration motor pads (<code>JP1</code>, silkscreen <code>VBR</code>), repo QR code</sub>
    </td>
  </tr>
</table>

### PCB layer views

Copper, silkscreen and board outline, plotted straight from the layout. The back
view is mirrored so its silkscreen reads the right way round.

<table>
  <tr>
    <td width="50%" align="center">
      <img src="docs/layers-front.svg" alt="Front copper and silkscreen" width="100%"><br>
      <sub><b>F.Cu + F.SilkS</b> — signal routing over the front ground pour; <code>B</code>/<code>R</code> are the boot and reset pads</sub>
    </td>
    <td width="50%" align="center">
      <img src="docs/layers-back.svg" alt="Back copper and silkscreen" width="100%"><br>
      <sub><b>B.Cu + B.SilkS</b> — mirrored; back pour with the test-point field and motor pads</sub>
    </td>
  </tr>
</table>

The RF section is deliberately sparse: the pours are cut back under the antenna
connectors, the ESP32's PCB antenna hangs over a board cut-out, and the GPS
keepout is marked on the silkscreen so nothing gets placed under it during assembly.

Regenerate the 3D renders and layer plots after any layout change (the renders
are trimmed with ImageMagick):

```bash
kicad-cli pcb render --output /tmp/f.png --side top    --quality high --width 2000 --height 1300 meshthingy.kicad_pcb
kicad-cli pcb render --output /tmp/b.png --side bottom --quality high --width 2000 --height 1300 meshthingy.kicad_pcb
magick /tmp/f.png -trim +repage -bordercolor none -border 24 docs/meshthingy-f.png
magick /tmp/b.png -trim +repage -bordercolor none -border 24 docs/meshthingy-b.png

kicad-cli pcb export svg --output docs/layers-front.svg \
  --layers "F.Cu,F.SilkS,Edge.Cuts" \
  --page-size-mode 2 --exclude-drawing-sheet --check-zones --mode-single \
  meshthingy.kicad_pcb

kicad-cli pcb export svg --output docs/layers-back.svg \
  --layers "B.Cu,B.SilkS,Edge.Cuts" --mirror \
  --page-size-mode 2 --exclude-drawing-sheet --check-zones --mode-single \
  meshthingy.kicad_pcb
```

## Pin map

| Function | ESP32-S3 pin | Goes to |
| --- | --- | --- |
| LoRa SCK | GPIO43 (TXD0) | `U4` pin 12 SCK |
| LoRa MOSI | IO1 | `U4` pin 14 MOSI |
| LoRa MISO | IO2 | `U4` pin 13 MISO |
| LoRa CS | IO6 | `U4` pin 15 NSS |
| LoRa DIO1 | IO4 | `U4` pin 6 (IRQ) |
| LoRa RESET | IO5 | `U4` pin 4 |
| LoRa BUSY | GPIO44 (RXD0) | `U4` pin 10 |
| GPS TX → MCU RX | IO42 | `U2` TXD |
| GPS RX ← MCU TX | IO41 | `U2` RXD |
| GPS 1PPS | IO40 | `U2` 1PPS |
| GPS reset | IO38 | `U2` nRESET |
| GPS on/off | IO39 | `U2` ON/OFF |
| I²C SDA / SCL | IO13 / IO14 | OLED (0x3C), BME280 (0x76), LIS3DSH (0x1D) |
| Accelerometer INT | IO48 | `U10` INT1 |
| Lever push | IO10 | `U5` push, via `D6` (active low) |
| Lever CCW / CW | IO11 / IO12 | `U5` (active low, 100 nF debounce) |
| Power hold | IO9 | `Q3` via `R9` — drive high to stay on |
| USB present | IO17 | `U6` PGOOD via `D3` (active low) |
| Charge enable | IO18 | `U6` CE (low = charge) |
| Battery sense | IO8 (ADC1_CH7) | `VSYS / 2` |
| Vibration motor | IO15 | `Q4` gate (10k pull-down `R23`) |
| Buzzer | IO16 | `Q1` gate (10k pull-down `R11`) |
| Status LED | IO21 | `D2` via `R22` |
| USB D− / D+ | IO19 / IO20 | `J1` (native USB) |
| Boot / reset | IO0 / EN | `B` / `R` pads |
| Spare / test | IO7, IO47 | back-side test points `IO07`, `IO47` |

IO3, IO35–37, IO45 and IO46 are left unconnected (strapping pins and the
octal-PSRAM pins on R8 module variants).

## Schematic layout

The design is hierarchical — root sheet [meshthingy.kicad_sch](meshthingy.kicad_sch):

| Sheet | Contents |
| --- | --- |
| [Power Management](Power%20Management.kicad_sch) | BQ24072 charger, TPS62046 buck, power latch, battery sense |
| [Microcontroller](Microcontroller.kicad_sch) | ESP32-S3-WROOM-1, boot and reset pads |
| [LORA](LORA.kicad_sch) | HT-RA62 module and SMA antenna path |
| [GPS](GPS.kicad_sch) | ATGM336H, U.FL antenna input, EEPROM, backup cell |
| [Display](Display.kicad_sch) | 0.96" OLED and its pinout-select jumpers |
| [Air Sensors](Air%20Sensors.kicad_sch) | BME280 |
| [Accelerometer](Accelerometer.kicad_sch) | LIS3DSH |
| [Peripherals](Peripherals.kicad_sch) | Buzzer and vibration motor drivers, status LED, test points |
| [Connectors](Connectors.kicad_sch) | USB-C receptacle, JST-PH battery |

## Bill of materials

The curated BOM is [bom/meshthingy-bom.csv](bom/meshthingy-bom.csv): 36 board
lines / 76 placed parts, plus the off-board items (battery, antennas, vibration
motor). It adds manufacturer part numbers where the footprint fixes the part,
and a notes column with ratings and the reason behind each value.

Check these before ordering parts:

- `U7` — the firmware needs `ESP32-S3-WROOM-1-N16R8` (16 MB flash, 8 MB PSRAM).
  Avoid the 1.8 V `…V` variants: IO47 and IO48 are in use.
- `C16`, `C25` — voltage rating (≥ 10 V low-ESR tantalum).
- `U4` — `HT-RA62-HF` for 863–928 MHz, `HT-RA62-LF` for 433/470 MHz. Using the SMA
  connector needs a 0 Ω resistor change on the module, see [Assembly notes](#assembly-notes).

Test points and solder jumpers are left out — they are PCB features, not parts.

A print-ready A4 copy with kitting checkboxes and the open items highlighted is
rendered from the CSV with `python bom/render_bom_pdf.py` (needs `pip install weasyprint`)
and written to `bom/meshthingy-bom.pdf`. For hand assembly, open
[bom/ibom.html](bom/ibom.html) in a browser — an interactive BOM that highlights
each part's position on the board.

## Building it

Open [meshthingy.kicad_pro](meshthingy.kicad_pro) in **KiCad 10** or newer.
All custom symbols and footprints live in [libs/](libs/) and are referenced through
`${KIPRJMOD}`, so the project is self-contained — clone and open, nothing else to install.

Generate fabrication files from the command line:

```bash
# Gerbers + drill, ready to zip and upload to a fab
kicad-cli pcb export gerbers --output fab/ meshthingy.kicad_pcb
kicad-cli pcb export drill   --output fab/ meshthingy.kicad_pcb

# Raw schematic BOM and pick-and-place
kicad-cli sch export bom       --output fab/bom-raw.csv meshthingy.kicad_sch
kicad-cli pcb export pos       --output fab/pos.csv meshthingy.kicad_pcb

# Design rules check
kicad-cli pcb drc --output fab/drc.rpt meshthingy.kicad_pcb
```

Generated outputs are gitignored — regenerate them, or attach them to a release tag.

### Assembly notes

> [!IMPORTANT]
> **To use the SMA connector (`J4`), change the 0 Ω resistor on the LoRa module.**
> The HT-RA62 has two antenna outputs: the small IPEX (U.FL) socket on the module,
> and the `ANT` pad that leads to the SMA. A 0 Ω resistor on the module selects
> which one is connected. On the HT-RA62 modules used for R1 it had to be moved to
> the `ANT` pad side. Otherwise the SMA antenna isn't connected, and the radio
> transmits with no antenna. Modules can differ, so check with the manufacturer
> ([Heltec](https://heltec.org)) for yours. The other option is to leave the resistor
> alone and plug an antenna into the module's own socket.
>
> The SMA pads are also too far apart for many connectors, see
> [Known issues](#known-issues-in-r1).

`D3`, `D4`, `D6` and `D7` sit in a block of four, and it's easy to fit one the wrong
way round. `D4` must look exactly like `D7` above it, with its band on the left. If
`D4` is backwards the board still runs and charges, but plugging in USB doesn't turn
it on and the firmware never sees USB. `bom/ibom.html` shows each diode's direction.

`U3` (TPS62046) has a PowerPAD that must be soldered to the ground pad under it.
The pad is a copper shape on the board rather than part of the footprint, so it has
no paste aperture — tin it by hand, or add paste to the stencil, before reflowing U3.

`JP3` and `JP4` are three-way solder jumpers that select which OLED pin gets
`+3V3` and which gets `GND`, so the footprint accepts display modules with either
pinout. They ship **unbridged** — bridge them to match the module you source
before expecting the display to light up. Never bridge all three pads of one jumper.

`JP1` on the back (silkscreen `VBR`) is not a jumper. It's the pair of solder pads for the vibration
motor. Solder a coin or pager-style motor's leads across it: the pad on the
`+3V3` side takes the red lead and the pad on the `Q4` drain side takes the black
lead. `D9` clamps the motor's flyback, so the motor runs straight off the
`+3V3` rail.

`J2` has `+` / `−` marked on both sides. JST-PH battery leads are not wired the same
way by every vendor, and there is no reverse-polarity protection — check the plug
before connecting a cell.

`B` and `R` on the front are the **BOOT** and **RESET** pads. To put the ESP32-S3
into the ROM bootloader, short `B` while you tap `R`.

## Firmware

<p align="center">
  <img src="docs/firmware-screens.png" alt="Device screens: launcher, clock, weather, messages, nodes, GPS speed, level, battery, timer, graphs and WiFi" width="820">
</p>

The board's own firmware is in [firmware/](firmware/README.md). It joins the same
mesh as stock Meshtastic devices, works with the Meshtastic phone app, and adds
standalone apps, a web page and updates over WiFi. There are two builds: one for
carrying around, and one for a **stationary repeater** that stays plugged in.

```bash
cd firmware
pio run -t upload              # handheld
pio run -e station -t upload   # stationary repeater
```

> [!WARNING]
> Fit the LoRa antenna before you power the board: transmitting without one can
> destroy the radio. The SMA connector only works after a
> [resistor change on the LoRa module](#assembly-notes). Then choose **your own** region in Settings. The radio stays
> off until you do.

You can also run stock Meshtastic: the board files and patches are in
[firmware/meshtastic-variant/](firmware/meshtastic-variant/), and
`firmware/setup-meshtastic.sh` sets it up.

## Known issues in R1

- **The SMA connector (`J4`) has the wrong footprint: the gap between its pads is too
  large** for the connector used on R1. The two ground pads are 8.5 mm apart, centre
  to centre, with 7.0 mm between their inner edges, drawn for the Amphenol 132289.
  Many edge-mount SMA connectors are narrower. Measure yours before you order boards,
  and change the footprint to match. Or leave `J4` off and plug an antenna into the
  LoRa module's own IPEX socket.
- The charger's `~CHG` pin isn't connected, so the firmware works out "charging" and
  "full" from voltages instead of reading them. The next revision should wire
  `U6` pin 9 to `IO7` or `IO47`.
- `U3`'s ground pad has no paste opening and has to be soldered by hand (see
  [Assembly notes](#assembly-notes)).
- The accelerometer interrupt is on `IO48`, which can't wake the ESP32-S3 from deep
  sleep, only from light sleep.
- There is no battery reverse-polarity protection.

## Repository notes

`.history/` is KiCad 10's Local History — a separate nested git repository of
autosaves. It is gitignored and should stay that way. Delete it freely if you
don't need the local undo history.

## Contributing

Bug reports, build photos and pull requests are welcome in the
[issues](https://github.com/luthfai/meshthingy/issues). For a firmware problem, say
which build you use, your region and preset, and include the serial log
(`pio device monitor`). Remove your WiFi name and location from it first.

## License

Copyright (C) 2026 luthfai. The hardware design, firmware and documentation are
free under the [GNU General Public License v3.0](LICENSE): build, sell and change
them, but share your changes under the same terms. They come with **no warranty**.

The part symbols, footprints and 3D models in [libs/](libs/) come from their
manufacturers and from part libraries such as SnapMagic (SnapEDA). They stay under
their owners' terms and aren't covered by this license.

---

<sub>Meshtastic® is a registered trademark of Meshtastic LLC. This is an
independent hardware design and is not affiliated with or endorsed by Meshtastic LLC.</sub>
