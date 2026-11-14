// touch.cpp — GT911 capacitive-touch driver bridged into LVGL's input system.
//
// Beyond a plain touch read, this file owns three behaviours:
//   - Coordinate transform: the GT911 reports points in the panel's native
//     orientation, but the display runs at DISPLAY_ROTATION, so raw points are
//     remapped to match before they reach LVGL (see map_touch()).
//   - Swipe paging: horizontal swipes are detected here on release and turned
//     into page changes, instead of LVGL's gesture system (which was unreliable
//     over the full-screen tileview).
//   - Wake-from-dim: the touch that wakes a dimmed screen is swallowed whole, so
//     it only brightens the panel and never also taps a tile or fires a swipe.
//
// The GT911 library is the vendored, patched TAMC_GT911 (see lib/TAMC_GT911/PATCH.md).

#include <Arduino.h>
#include <Wire.h>
#include <TAMC_GT911.h>
#include <lvgl.h>
#include "touch.h"
#include "display.h"
#include "ui.h"
#include "config.h"

static TAMC_GT911 ts(PIN_TOUCH_SDA, PIN_TOUCH_SCL, -1, -1, 480, 480);

#define SWIPE_THRESH 60  // px of horizontal travel needed to count as a page swipe

static bool was_pressed = false;
static int  start_x = 0, start_y = 0;  // where the current touch began
static int  last_x = 0,  last_y = 0;   // latest position during the touch
static bool consume_touch = false;     // swallow a whole touch (the wake-from-dim one)

// Map a raw GT911 point to display coordinates for DISPLAY_ROTATION.
// Rotation 3 was measured on-device; each further 90-degree clockwise step of
// the display applies (x, y) -> (y, 479 - x) on top of the previous mapping.
static void map_touch(int rx, int ry, int &x, int &y) {
#if DISPLAY_ROTATION == 0
  x = 479 - rx; y = 479 - ry;
#elif DISPLAY_ROTATION == 1
  x = 479 - ry; y = rx;
#elif DISPLAY_ROTATION == 2
  x = rx;       y = ry;
#else  // 3
  x = ry;       y = 479 - rx;
#endif
}

void touch_init() {
  ts.begin();
  ts.setRotation(ROTATION_NORMAL);
  Serial.println("Touch init done");
}

void touch_read(lv_indev_drv_t *drv, lv_indev_data_t *data) {
  ts.read();
  if (ts.isTouched && ts.touches > 0) {
    if (ui_is_dimmed()) consume_touch = true;  // touch that wakes the screen
    ui_notify_touch();
    if (consume_touch) {
      // Swallow the ENTIRE wake-up touch until the finger lifts, so it only
      // wakes the screen and never taps a tile or triggers a swipe.
      was_pressed = false;
      data->state = LV_INDEV_STATE_REL;
      return;
    }
    int x, y;
    map_touch(ts.points[0].x, ts.points[0].y, x, y);
    if (!was_pressed) {        // start of a new touch
      was_pressed = true;
      start_x = x; start_y = y;
      ui_touch_pressed();
    }
    last_x = x; last_y = y;
    data->point.x = x;
    data->point.y = y;
    data->state   = LV_INDEV_STATE_PR;
  } else {
    consume_touch = false;     // finger lifted — next touch is a real interaction
    if (was_pressed) {         // touch just released — check for a swipe
      was_pressed = false;
      int dx = last_x - start_x;
      int dy = last_y - start_y;
      if (abs(dx) > SWIPE_THRESH && abs(dx) > abs(dy)) {
        // swipe left (dx<0) -> next page; swipe right (dx>0) -> previous page
        ui_swipe_page(dx < 0 ? +1 : -1);
      }
    }
    data->state = LV_INDEV_STATE_REL;
  }
}
