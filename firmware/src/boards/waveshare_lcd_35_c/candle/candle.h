#pragma once

// Optional candle animation on an IS31FL3731 9×16 Charlieplex matrix at 0x74
// on the board's I2C bus. Board-private to the LCD-3.5-C port.
//
// candle_init() probes the matrix and, if it answers, starts a low-priority
// task that plays the animation, rotated 180°. Without the matrix it does
// nothing. Call after Wire is up.

void candle_init(void);
