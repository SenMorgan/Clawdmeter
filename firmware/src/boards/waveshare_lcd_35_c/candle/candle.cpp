#include "candle.h"
#include "candle_frames.h"
#include <Arduino.h>
#include <Wire.h>

// IS31FL3731 driver for the candle. Every Wire transaction holds the bus lock
// for its whole length, so the candle task can't interleave with the touch,
// PMU, IMU, codec or expander traffic; what matters is that it doesn't hog
// the bus. A frame is six 24-byte PWM writes plus three one-byte register
// writes, about 18 ms of bus time at 100 kHz every 40 ms, in pieces of at
// most ~2.5 ms so touch and PMU reads never wait long.
//
// Frames are double-buffered: the next frame goes into the hidden picture
// page, then the display flips to it, so a half-written frame is never shown.

#define CANDLE_ADDR        0x74

// IS31FL3731 registers
#define REG_COMMAND        0xFD   // selects the page the other registers address
#define PAGE_FUNCTION      0x0B
#define REG_CONFIG         0x00   // function page: 0 = picture mode
#define REG_PICTURE        0x01   // function page: picture page shown
#define REG_SHUTDOWN       0x0A   // function page: 0 = shutdown, 1 = normal
#define REG_LED_ENABLE     0x00   // picture page: 18 bytes of on/off bits
#define REG_BLINK          0x12   // picture page: 18 bytes of blink bits
#define REG_PWM            0x24   // picture page: 144 bytes, one per LED

#define LED_COUNT          144    // 9 × 16
#define CHUNK              24     // bytes per write; divides LED_COUNT

#define FRAME_MS           40
// After this many failed frames in a row the matrix is re-initialised, at
// most once per RETRY_MS, so a loose cable can't flood the bus.
#define MAX_FAILURES       5
#define RETRY_MS           5000
#define TASK_STACK         3072
#define TASK_PRIORITY      1      // just above idle
#define TASK_CORE          0      // the UI loop runs on core 1

static uint8_t        image[LED_COUNT];   // current frame, as the data stores it
static const uint8_t* next = candle_frames;
static uint8_t        back_page = 1;      // the page not on display

static bool write_bytes(uint8_t reg, const uint8_t* data, size_t len) {
    Wire.beginTransmission(CANDLE_ADDR);
    Wire.write(reg);
    Wire.write(data, len);
    return Wire.endTransmission() == 0;
}

static bool write_reg(uint8_t reg, uint8_t val) { return write_bytes(reg, &val, 1); }

static bool select_page(uint8_t page) { return write_reg(REG_COMMAND, page); }

// Fill `count` registers from `reg` on the selected page with `val`.
static bool fill(uint8_t reg, uint8_t val, size_t count) {
    uint8_t buf[CHUNK];
    memset(buf, val, sizeof(buf));
    while (count) {
        const size_t n = count < CHUNK ? count : CHUNK;
        if (!write_bytes(reg, buf, n)) return false;
        reg += n;
        count -= n;
    }
    return true;
}

// Shut the matrix down, set picture mode and blank both pages, then wake it
// on page 0.
static bool matrix_init(void) {
    if (!select_page(PAGE_FUNCTION) || !write_reg(REG_SHUTDOWN, 0)) return false;
    if (!fill(REG_CONFIG, 0, REG_SHUTDOWN)) return false;   // picture mode, page 0, no blink/audio
    for (uint8_t page = 0; page < 2; page++) {
        if (!select_page(page) || !fill(REG_LED_ENABLE, 0xFF, 18) ||
            !fill(REG_BLINK, 0, 18) || !fill(REG_PWM, 0, LED_COUNT))
            return false;
    }
    back_page = 1;
    return select_page(PAGE_FUNCTION) && write_reg(REG_SHUTDOWN, 1);
}

// Apply the next frame's changed box to `image`, looping at the end.
static void advance(void) {
    uint8_t b = pgm_read_byte(next++);
    if (b >= 0x90) {
        next = candle_frames;
        b = pgm_read_byte(next++);
    }
    const uint8_t x1 = b >> 4, y1 = b & 0x0F;
    b = pgm_read_byte(next++);
    const uint8_t x2 = b >> 4, y2 = b & 0x0F;
    for (uint8_t x = x1; x <= x2; x++)
        for (uint8_t y = y1; y <= y2; y++)
            image[(x << 4) + y] = pgm_read_byte(next++);
}

// Write `image` rotated 180° into the hidden page, then show it. The index
// runs row by row over the 9×16 matrix, so turning it is reversing it.
static bool show_frame(void) {
    uint8_t out[LED_COUNT];
    for (int i = 0; i < LED_COUNT; i++) out[i] = image[LED_COUNT - 1 - i];

    if (!select_page(back_page)) return false;
    for (int off = 0; off < LED_COUNT; off += CHUNK)
        if (!write_bytes(REG_PWM + off, out + off, CHUNK)) return false;
    if (!select_page(PAGE_FUNCTION) || !write_reg(REG_PICTURE, back_page)) return false;
    back_page ^= 1;
    return true;
}

static void candle_task(void*) {
    TickType_t wake = xTaskGetTickCount();
    uint8_t  failures = 0;
    uint32_t errors = 0;
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(FRAME_MS));
        if (failures >= MAX_FAILURES) {
            // Back off, then start the matrix over: a failed write may have
            // left it on any page.
            Serial.printf("candle: %u failed frames, retrying in %u s\n",
                          (unsigned)failures, RETRY_MS / 1000);
            vTaskDelay(pdMS_TO_TICKS(RETRY_MS));
            wake = xTaskGetTickCount();
            if (!matrix_init()) continue;
            failures = 0;
        }
        advance();
        if (show_frame()) {
            failures = 0;
        } else {
            failures++;
            errors++;
            Serial.printf("candle: frame write failed (%lu total)\n", (unsigned long)errors);
        }
    }
}

void candle_init(void) {
    Wire.beginTransmission(CANDLE_ADDR);
    if (Wire.endTransmission() != 0) {
        Serial.println("candle: no IS31FL3731 at 0x74");
        return;
    }
    if (!matrix_init()) {
        Serial.println("candle: IS31FL3731 init failed");
        return;
    }
    if (xTaskCreatePinnedToCore(candle_task, "candle", TASK_STACK, nullptr,
                                TASK_PRIORITY, nullptr, TASK_CORE) != pdPASS) {
        Serial.println("candle: task start failed");
        return;
    }
    Serial.println("candle: IS31FL3731 ready");
}
