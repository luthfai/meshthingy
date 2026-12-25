#include "configuration.h"

#ifdef MESHTHINGY

#include "mesh/NodeDB.h"
#include "power.h"
#include <driver/gpio.h>

// Arduino hook, runs before setup(): grab the power latch before anything slow.
// The pad hold keeps IO9 high through ESP.restart(), watchdog and panic
// resets. Without it the latch lets go during the reset and, on battery, the
// board switches off on every reboot (the phone app reboots it after most
// config changes).
void initVariant()
{
    gpio_hold_dis((gpio_num_t)MESHTHINGY_POWER_HOLD); // still held low if we woke from deep sleep
    pinMode(MESHTHINGY_POWER_HOLD, OUTPUT);
    digitalWrite(MESHTHINGY_POWER_HOLD, HIGH);
    gpio_hold_en((gpio_num_t)MESHTHINGY_POWER_HOLD);
}

// setup() releases every RTC pad hold after a deep-sleep wake (sleep.cpp), so
// take it again once setup is done. IO9 is still driven high meanwhile.
void lateInitVariant()
{
    gpio_hold_en((gpio_num_t)MESHTHINGY_POWER_HOLD);
}

// Called just before deep sleep / shutdown. On battery this drops the buck as
// soon as the lever is released; on USB (PGOOD holds the latch through D4) we
// stay in deep sleep and the lever push wakes us. Unplugging USB then turns the
// board off. That needs D4 the right way round; with it backwards the board
// switches off here even on USB (it still charges).
void variant_shutdown()
{
    gpio_hold_dis((gpio_num_t)MESHTHINGY_POWER_HOLD); // a held pad ignores writes
    digitalWrite(MESHTHINGY_POWER_HOLD, LOW);
    gpio_hold_en((gpio_num_t)MESHTHINGY_POWER_HOLD);
}

// Factory defaults: picking up, tilting or tapping the board wakes the screen (LIS3DSH)
void variantDefaultConfig()
{
    config.display.wake_on_tap_or_motion = true;
}

// Battery gauge, called by Power.cpp's analog battery level (patch 0003).
//
// IO8 reads VSYS, the BQ24072's output, not the cell. On battery the two are
// the same. On USB the charger holds VSYS at VBAT + 225 mV (150-270 mV), and
// while charging VBAT sits above the cell's resting voltage by the charge
// current times the cell's resistance (~0.1 V at 890 mA). Read straight
// through the OCV table, that showed 100 % as soon as USB went in. So, as in
// the meshthingy firmware's own gauge (firmware/src/power.cpp):
// - after USB goes in or out the percentage is held while VSYS settles
//   (Power.cpp reads it every 20 s and only moves halfway each time);
// - on USB the cell is VSYS minus the step measured across that hold (the
//   cell can't jump, only VSYS can), or 330 mV if the board booted on USB;
// - charging tops out at 99 %. Once VSYS stops rising near the top (the
//   charger's constant-voltage phase) it walks to 99 % over 30 min, then
//   shows 100 %;
// - otherwise the shown figure only goes up on USB and only down on battery,
//   except for a minute after the hold.
// The ~CHG pin isn't wired on R1, so the real end of charge can't be seen.
namespace
{
const uint16_t OCV_MV[NUM_OCV_POINTS] = {OCV_ARRAY}; // 100 % ... 0 %, as Power.cpp uses

constexpr float USB_OFFSET_MV = 330; // VSYS - cell while charging, until measured
constexpr float MIN_OFFSET_MV = 100; // less: VSYS didn't step, not a real plug-in
constexpr float MAX_OFFSET_MV = 600;
constexpr uint32_t SETTLE_MS = 100 * 1000;      // hold after USB in / out
constexpr uint32_t RESYNC_MS = 60 * 1000;       // then either way for this long
constexpr float TOP_MV = 4300;                  // VSYS this high and flat: constant voltage
constexpr float FLAT_MV = 8;                    // "flat": rose less than this...
constexpr int PLATEAU_MIN = 5;                  // ...over this many minutes
constexpr uint32_t CV_FULL_MS = 30 * 60 * 1000; // constant-voltage phase until charged
constexpr float USB_REG_MV = 225;               // VSYS - VBAT on USB with no charge current
constexpr float RECHARGE_MV = 4050;             // VBAT under this after "full": charging again

bool started = false;
bool onUsb = false;
bool settling = false; // percentage held since changedAt
uint32_t changedAt = 0;
float offsetMv = USB_OFFSET_MV;
float cellMv = 0;
float heldCellMv = 0;
float minuteSum = 0; // one-minute VSYS averages, to spot the plateau
int minuteCount = 0;
uint32_t minuteAt = 0;
float minuteAvg[PLATEAU_MIN + 1] = {};
int minutes = 0;
uint32_t cvSince = 0; // start of the constant-voltage phase, 0 = not yet
int cvPercent = 0;
bool full = false;
int shown = -1;

int percentFor(float mv)
{
    if (mv >= OCV_MV[0])
        return 100;
    for (int i = 1; i < NUM_OCV_POINTS; i++) {
        if (mv >= OCV_MV[i]) {
            float t = (mv - OCV_MV[i]) / (OCV_MV[i - 1] - OCV_MV[i]);
            return (int)(100.0f / (NUM_OCV_POINTS - 1) * (NUM_OCV_POINTS - 1 - i + t));
        }
    }
    return 0;
}

void resetPlateau()
{
    minuteSum = 0;
    minuteCount = 0;
    minutes = 0;
    minuteAt = millis();
    cvSince = 0;
}

void trackPlateau(float vsysMv)
{
    minuteSum += vsysMv;
    minuteCount++;
    if (millis() - minuteAt < 60000)
        return;
    minuteAt = millis();
    minuteAvg[minutes++ % (PLATEAU_MIN + 1)] = minuteSum / minuteCount;
    minuteSum = 0;
    minuteCount = 0;
    if (cvSince || minutes <= PLATEAU_MIN)
        return;
    float newest = minuteAvg[(minutes - 1) % (PLATEAU_MIN + 1)];
    float oldest = minuteAvg[minutes % (PLATEAU_MIN + 1)];
    if (newest >= TOP_MV && newest - oldest < FLAT_MV) {
        cvSince = millis() - PLATEAU_MIN * 60000UL;
        cvPercent = shown;
        LOG_INFO("Battery: constant-voltage phase, VSYS %.0f mV, at %d %%", newest, shown);
    }
}
} // namespace

int variantBatteryPercent(float vsysMv, bool usb)
{
    uint32_t now = millis();
    if (!started) {
        started = true;
        onUsb = usb;
        changedAt = now - SETTLE_MS - RESYNC_MS; // nothing to hold or resync at boot
        resetPlateau();
    } else if (usb != onUsb) {
        onUsb = usb;
        changedAt = now;
        settling = true;
        heldCellMv = cellMv;
        full = false;
        resetPlateau();
        LOG_INFO("Battery: USB %s, VSYS %.0f mV, holding %d %%", usb ? "in" : "out", vsysMv, shown);
    }
    if (settling && now - changedAt >= SETTLE_MS) {
        settling = false;
        if (usb) {
            float measured = vsysMv - heldCellMv;
            bool ok = measured >= MIN_OFFSET_MV && measured <= MAX_OFFSET_MV;
            if (ok)
                offsetMv = measured;
            LOG_INFO("Battery: VSYS %.0f mV, cell %.0f mV, offset %.0f mV%s", vsysMv, heldCellMv, measured,
                     ok ? "" : " (implausible, kept the old one)");
        }
    }
    if (!settling)
        cellMv = usb ? vsysMv - offsetMv : vsysMv;

    int target = percentFor(cellMv);
    if (usb && !settling) {
        trackPlateau(vsysMv);
        if (cvSince && now - cvSince >= CV_FULL_MS)
            full = true;
        if (full && vsysMv - USB_REG_MV < RECHARGE_MV) {
            full = false; // the cell is being drawn on: a new charge cycle
            resetPlateau();
        }
        if (cvSince && !full) { // walk the rest of the way on time
            uint32_t span = cvPercent < 99 ? 99 - cvPercent : 0;
            target = max(target, cvPercent + (int)(span * (uint64_t)(now - cvSince) / CV_FULL_MS));
        }
        target = full ? 100 : min(target, 99);
    }
    if (shown < 0) {
        shown = target;
    } else if (!settling) {
        bool eitherWay = now - changedAt < SETTLE_MS + RESYNC_MS;
        if (eitherWay || (usb ? target > shown : target < shown))
            shown = target;
    }
    return shown;
}

#endif
