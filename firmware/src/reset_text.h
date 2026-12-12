#pragma once
#include <stddef.h>

// How the meters say when a window resets (`rt`). Pure, no Arduino or LVGL,
// so it runs in the native tests (test/test_reset_text); ui.cpp draws it.
//
//   countdown   "Resets in 4h 16m" (default)
//   clock       "Resets at 4:40pm"; a day or more out, "Resets Thu 9:00pm"
//   both        "Resets 4h 16m (4:40pm)", "Resets 5d 8h (Thu 9:00pm)"
//
// The time is the app's `t`, or `lt` while the title clock is off (local
// wall-clock seconds), and `tf` (12 or 24 hours); without it every mode
// reads as the countdown. Its UTC offset is today's, so a reset past a DST
// change reads an hour off.

enum ResetTextMode {
    RESET_TEXT_COUNTDOWN = 0,
    RESET_TEXT_CLOCK     = 1,
    RESET_TEXT_BOTH      = 2,
};

// A mode from the payload or NVS; anything unknown is the countdown.
ResetTextMode reset_text_mode_clamp(int v);

// The line for a reset `mins` minutes after `epoch` (0 = no clock), on a
// `clock_fmt`-hour clock. A negative `mins` (not started, unknown) writes
// `none`.
void reset_text_format(char* buf, size_t len, ResetTextMode mode, int mins, long epoch, int clock_fmt,
                       const char* none);

// The drawn width of a string, in pixels.
typedef int (*ResetTextWidth)(const char* s, void* ctx);

// Whether every line `mode` can draw in one form fits `max_w` on a
// `clock_fmt`-hour clock: under a day out, or a day or more out (`day`, with
// the weekday). The widest digits each position can hold, the widest weekday,
// morning and evening, so a line never changes form as its digits change. The
// countdown always fits.
bool reset_text_fits(ResetTextMode mode, int clock_fmt, bool day, ResetTextWidth width, void* ctx, int max_w);

// The mode a line of that form is drawn in: `mode` if it fits, else the clock
// alone (Both's time without its countdown), else the countdown.
ResetTextMode reset_text_shown(ResetTextMode mode, int clock_fmt, bool day, ResetTextWidth width, void* ctx,
                               int max_w);
