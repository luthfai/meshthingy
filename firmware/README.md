# meshthingy firmware

Firmware for the [meshthingy](../README.md) board (rev R1): a pocket LoRa mesh
node with its own screens, apps and web page. It speaks the Meshtastic radio
protocol, so it joins the same mesh as stock [Meshtastic](https://meshtastic.org)
devices, and it works with the Meshtastic phone app over Bluetooth.

<p align="center">
  <img src="../docs/firmware-screens.png" alt="Twelve device screens: launcher, clock, weather, messages, nodes, speed, level, battery, timer, temperature graph and WiFi" width="820"><br>
  <sub>Screens drawn by the host simulator with made-up data</sub>
</p>

> [!WARNING]
> - **Never let the radio transmit without an antenna.** It can destroy the LoRa
>   module. The SMA connector only works after a
>   [0 Ω resistor change on the module](../README.md#assembly-notes).
> - **Choose the LoRa region you are actually in.** Frequencies and power limits
>   differ by country. The radio stays off until you pick one.

## Two builds, one board

| Build | For | What's different |
| --- | --- | --- |
| `meshthingy` (default) | Carrying around on a battery | All apps, GPS, sleep and battery management |
| `station` | Leaving plugged in as a fixed repeater | No battery or GPS needed, always on your WiFi, remembers 300 nodes instead of 80, and has its own web page with traffic records |

Both use the same partition table, so either can be updated over WiFi.

## Flash it

You need an **ESP32-S3-WROOM-1-N16R8** module on the board (16 MB flash, 8 MB
octal PSRAM). Other variants need changes in `platformio.ini` and
`partitions.csv`.

1. Install [PlatformIO](https://platformio.org/install) (the VS Code extension or
   the command line). In VS Code, open this `firmware/` folder itself.
2. Fit the LoRa antenna, then connect the board by USB-C.
3. Build and upload:

   ```bash
   pio run -t upload              # handheld
   pio run -e station -t upload   # stationary node
   ```

   If the board isn't found, short the `B` (boot) pad while you tap `R` (reset),
   and upload again.
4. On the board, open **Settings** and choose your **LoRa region**, then the
   preset your local mesh uses.

After that first USB flash, updates can go over WiFi: open the board's web page
and upload `.pio/build/<build>/firmware.bin` under Firmware.

### Your own defaults (optional)

Two files, both ignored by git, compile in your own settings:

| Copy | To | Sets |
| --- | --- | --- |
| `include/secrets.example.h` | `include/secrets.h` | Home WiFi name and password |
| `include/owner.example.h` | `include/owner.h` | Region, time zone and mesh channels, from a Meshtastic channel link. The example is for Taiwan |

A `firmware.bin` built with `secrets.h` **contains your WiFi password in plain
text**. Don't share that file.

## Using it

The side lever does everything: turn it to move, push to select, hold 0.6 s to go
back, hold 3 s to switch off.

| App | What it does |
| --- | --- |
| Mesh | Messages to everyone, a channel or one node; node list; radio status |
| Clock, Weather | Time from GPS, WiFi or the mesh; temperature, humidity and pressure with 24 h graphs, altimeter |
| GPS | Position, speed, trip meter, arrow back home, signal |
| Level, Timer, Stopwatch, Fluid | Pocket tools, and a fluid simulation that follows the tilt |
| WiFi | Joins your network or opens a hotspot, and shows the web page's address |
| Battery, Settings, System | Charge and drain, all options, diagnostics |

**Beacon mode** (Mesh › Beacon mode) puts the board in deep sleep and wakes it
every 5 to 60 minutes to send its position and telemetry.

A **Silly cat** app appears if you supply your own GIF and tune; see
[tools/cat_assets.py](tools/cat_assets.py).

### Phone app

Turn on Bluetooth in Settings and connect with the Meshtastic app. Messages,
nodes, channels, delivery status and the main radio settings work.

### The station's web page

<p align="center">
  <img src="../docs/station-page.png" alt="Station web page: overview with a 24 hour traffic chart, neighbours and kinds of packets" width="820"><br>
  <sub>The station's Overview tab, with made-up data</sub>
</p>

It shows whether the station is repeating and what to do if it isn't, 24 hours or
7 days of traffic, what became of each recent packet, which neighbours it hears,
and how far its nodes are. Open `http://meshthingy.local`.

Leave the role on **Client** unless the station has a high, clear view. A badly
placed router makes a mesh worse, not better.

## Know before you use it

- **The web page has no login.** Anyone on the same WiFi can read messages,
  change settings and install firmware. Only use it on a network you trust.
- **The phone-app connection has no pairing PIN.** Anyone in Bluetooth range can
  connect while Bluetooth is on. It's off by default.
- **Direct messages are only as private as the channel.** Meshtastic's public-key
  encryption for direct messages isn't implemented.
- Also not implemented: traceroute replies, learned routes (packets are always
  flooded), store and forward, uploading to MQTT.
- Battery life and sleep current haven't been measured properly yet.

## Tests that need no board

These build the real firmware code for your computer (Linux, with `g++`, `xxd`,
`openssl` and Python). Run `pio run` once first, so the libraries are there.

```bash
tools/hostsim/build.sh mesh      # radio format and router, checked against stock values
tools/hostsim/build.sh phone     # the phone-app protocol
tools/hostsim/build.sh beacon    # deep-sleep beacon decisions
tools/hostsim/build.sh gauge n   # battery gauge over a simulated charge
tools/hostsim/build.sh screens   # draws every screen to tools/hostsim/out/ (needs Pillow)
```

## Where things are

| Path | Contents |
| --- | --- |
| `include/pins.h` | Pin map, and the calibration for your board and battery |
| `src/main.cpp`, `src/apps/` | Launcher and apps |
| `src/mesh/` | Radio driver, wire format, router, traffic records |
| `src/phone/`, `src/ble.cpp` | Meshtastic phone-app protocol, Bluetooth |
| `src/net.cpp`, `src/net_page.h`, `src/station_page.h` | WiFi, web API, the two web pages |
| `src/power.cpp` | Battery gauge, sleep, power off |
| `src/settings.cpp` | Settings, stored as one block: only ever add fields at the end |
| `tools/hostsim/` | The tests and screen simulator |
| `meshtastic-variant/` | Board files for running stock Meshtastic instead |

**Calibrating the battery reading:** measure the cell with a multimeter while the
board runs on battery, compare it with System › Power, and adjust
`BATT_SENSE_GAIN` in `include/pins.h`. Set `BATT_CAPACITY_MAH` to your cell.

## Stock Meshtastic instead

The board also runs the official Meshtastic firmware with a few patches:

```bash
./setup-meshtastic.sh                   # fetches Meshtastic 2.7.26 and applies the patches
cd meshtastic && pio run -e meshthingy -t upload
```

## License

GPL-3.0, see [LICENSE](../LICENSE). The mesh code was written from the Meshtastic
sources, which are also GPL-3.0. Libraries keep their own licenses: RadioLib,
NimBLE-Arduino, U8g2, TinyGPSPlus and Adafruit BME280.
