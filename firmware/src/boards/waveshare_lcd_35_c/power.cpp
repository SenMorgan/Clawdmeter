#include "../../hal/power_hal.h"
#include "board.h"
#include <Arduino.h>
#include <Wire.h>
#include <XPowersLib.h>

// PWR comes from the AXP2101 PKEY IRQs (same scheme as the AMOLED-2.16):
//   SHORT    — quick tap (cycle brightness)
//   LONG     — ~1.5s mark, starts the hold-to-pair countdown
//   POSITIVE — release edge, completes/cancels the gesture

#define BATTERY_POLL_MS  2000
#define CHARGING_POLL_MS 500
#define PWR_POLL_MS      50

static XPowersPMU pmu;

// PKEY events in INTSTS2. Read with a checked transaction: XPowersLib's
// getIrqStatus() turns a failed read into 0xFF, which reads as every PWR
// event at once (phantom presses whenever the bus is busy).
#define PKEY_SHORT    ((uint8_t)(XPOWERS_AXP2101_PKEY_SHORT_IRQ >> 8))
#define PKEY_LONG     ((uint8_t)(XPOWERS_AXP2101_PKEY_LONG_IRQ >> 8))
#define PKEY_POSITIVE ((uint8_t)(XPOWERS_AXP2101_PKEY_POSITIVE_IRQ >> 8))

// Read INTSTS2 and clear exactly the bits seen (write 1 to clear), so an
// event arriving in between isn't lost. False when the read failed: the
// AXP2101 NACKs about once a minute (with or without the candle), and the
// bits stay latched for the next poll.
static bool read_pkey_irq(uint8_t& st) {
    Wire.beginTransmission(AXP2101_ADDR);
    Wire.write(XPOWERS_AXP2101_INTSTS2);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)AXP2101_ADDR, (uint8_t)1) != 1) return false;
    st = Wire.read();
    if (st) {
        Wire.beginTransmission(AXP2101_ADDR);
        Wire.write(XPOWERS_AXP2101_INTSTS2);
        Wire.write(st);
        Wire.endTransmission();
    }
    return true;
}

static int      cached_pct        = -1;
static bool     cached_charging   = false;
static bool     cached_vbus       = false;
static bool     pwr_pressed_flag  = false;
static bool     pwr_long_flag     = false;
static bool     pwr_released_flag = false;
static uint32_t last_battery_ms   = 0;
static uint32_t last_charging_ms  = 0;
static uint32_t last_pwr_ms       = 0;

void power_hal_init(void) {
    if (!pmu.begin(Wire, AXP2101_ADDR, IIC_SDA, IIC_SCL)) {
        Serial.println("AXP2101 init failed");
        return;
    }
    Serial.println("AXP2101 init OK");

    // ALDO1 feeds the ES8311 (the NS4150B runs from VSYS). sound_hal_init()
    // waits for it to settle before probing the codec.
    pmu.setALDO1Voltage(3300);
    pmu.enableALDO1();

    pmu.enableBattDetection();
    pmu.enableBattVoltageMeasure();
    pmu.enableGauge();
    pmu.resetGauge();

    pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
    pmu.clearIrqStatus();
    pmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ
                | XPOWERS_AXP2101_PKEY_LONG_IRQ
                | XPOWERS_AXP2101_PKEY_POSITIVE_IRQ);

    pmu.setPowerKeyPressOffTime(XPOWERS_POWEROFF_8S);

    cached_charging = pmu.isCharging();
    cached_vbus     = pmu.isVbusIn();
    cached_pct = pmu.getBatteryPercent();
}

void power_hal_tick(void) {
    uint32_t now = millis();

    if (now - last_charging_ms >= CHARGING_POLL_MS) {
        last_charging_ms = now;
        cached_charging = pmu.isCharging();
        cached_vbus     = pmu.isVbusIn();
    }
    if (now - last_battery_ms >= BATTERY_POLL_MS) {
        last_battery_ms = now;
        cached_pct = pmu.getBatteryPercent();
    }
    if (now - last_pwr_ms >= PWR_POLL_MS) {
        last_pwr_ms = now;
        uint8_t st;
        if (read_pkey_irq(st)) {
            if (st & PKEY_SHORT)    pwr_pressed_flag  = true;
            if (st & PKEY_LONG)     pwr_long_flag     = true;
            if (st & PKEY_POSITIVE) pwr_released_flag = true;
        }
    }
}

int  power_hal_battery_pct(void) { return cached_pct; }
bool power_hal_is_charging(void) { return cached_charging; }
bool power_hal_is_vbus_in(void)  { return cached_vbus; }

bool power_hal_pwr_pressed(void) {
    if (pwr_pressed_flag) { pwr_pressed_flag = false; return true; }
    return false;
}

bool power_hal_pwr_long_pressed(void) {
    if (pwr_long_flag) { pwr_long_flag = false; return true; }
    return false;
}

bool power_hal_pwr_released(void) {
    if (pwr_released_flag) { pwr_released_flag = false; return true; }
    return false;
}
