// Quad rotary-encoder USB HID controller for Adafruit QT Py M0 (SAMD21)
//
// Four Adafruit I2C rotary encoder breakouts (seesaw, PID 4991) chained on
// STEMMA QT. The device enumerates as a 12-button USB gamepad (no axes):
//
//   Encoder 0 -> buttons 1 (CW), 2 (CCW), 3 (push)
//   Encoder 1 -> buttons 4 (CW), 5 (CCW), 6 (push)
//   Encoder 2 -> buttons 7 (CW), 8 (CCW), 9 (push)
//   Encoder 3 -> buttons 10 (CW), 11 (CCW), 12 (push)
//
// Each detent of rotation emits a momentary button "click"; the push switch
// acts as a normal held button.
//
// Each breakout's onboard NeoPixel shows a per-knob base color (dim at rest),
// flashes bright on rotation, and turns white while pressed. On boot all four
// LEDs sweep through the color wheel (RGB cycle).
//
// Encoders are hot-pluggable: the firmware continually checks the I2C bus, so
// a breakout connected while running comes online within ~1s (no reset), and
// one that is unplugged has its buttons released automatically.

#include <Arduino.h>
#include <Adafruit_seesaw.h>
#include <seesaw_neopixel.h>
#include <Adafruit_TinyUSB.h>

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------

// I2C addresses of the four encoder breakouts. Set the address jumpers on the
// breakouts so they read 0x36, 0x37, 0x38, 0x39 (base 0x36 + A0..A5 jumpers).
static const uint8_t ENCODER_ADDRS[] = {0x36, 0x37, 0x38, 0x3A};
static const uint8_t NUM_ENCODERS = sizeof(ENCODER_ADDRS) / sizeof(ENCODER_ADDRS[0]);

// seesaw pins on the 4991 breakout: push switch and onboard NeoPixel.
static const uint8_t SS_SWITCH = 24;
static const uint8_t SS_NEOPIX = 6;

// LED look. Per-knob base color (shown dim at rest), plus animation levels.
struct RGB { uint8_t r, g, b; };
static const RGB BASE_COLOR[] = {
    {255,   0,   0},  // encoder 0: red
    {  0, 255,   0},  // encoder 1: green
    {  0, 120, 255},  // encoder 2: blue (with some green so dim blue reads better)
    {255,  70,   0},  // encoder 3: amber
};
static const RGB PRESS_COLOR = {90, 90, 90};  // white-ish while pressed
static const uint8_t  REST_LEVEL  = 22;       // idle brightness (0-255)
static const uint8_t  FLASH_DECAY = 26;       // per-tick fade of a turn flash
static const uint8_t  BOOT_LEVEL  = 60;       // brightness of the boot RGB sweep
static const uint32_t LED_TICK_MS = 25;       // LED animation update interval

// Per-encoder direction. Set an entry to true if that knob's CW/CCW buttons
// come out swapped (e.g. the breakout is mounted upside-down). Order matches
// ENCODER_ADDRS above.
static const bool INVERT_DIRECTION[] = {false, false, false, false};

// Timing for the momentary turn "clicks" (milliseconds).
static const uint32_t PULSE_MS = 25;  // how long a turn button is held down
static const uint32_t GAP_MS   = 15;  // minimum release gap between clicks

// How often to check the I2C bus for added/removed encoders (milliseconds).
static const uint32_t HOTPLUG_MS = 750;

// ---------------------------------------------------------------------------
// USB HID: a 12-button gamepad (no axes). The report is still 2 bytes: 12
// button bits + 4 constant padding bits to byte-align.
// ---------------------------------------------------------------------------

static const uint8_t desc_hid_report[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x05,        // Usage (Game Pad)
    0xA1, 0x01,        // Collection (Application)
    0x05, 0x09,        //   Usage Page (Button)
    0x19, 0x01,        //   Usage Minimum (Button 1)
    0x29, 0x0C,        //   Usage Maximum (Button 12)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x01,        //   Logical Maximum (1)
    0x75, 0x01,        //   Report Size (1)
    0x95, 0x0C,        //   Report Count (12)
    0x81, 0x02,        //   Input (Data, Var, Abs)   - 12 buttons
    0x75, 0x01,        //   Report Size (1)
    0x95, 0x04,        //   Report Count (4)
    0x81, 0x03,        //   Input (Const, Var, Abs)  - 4 padding bits
    0xC0               // End Collection
};

Adafruit_USBD_HID usb_hid;

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

// seesaw_NeoPixel is-a Adafruit_seesaw, so one object per breakout drives both
// the encoder/switch reads and the onboard pixel. One pixel each, on SS_NEOPIX.
seesaw_NeoPixel encoders[NUM_ENCODERS] = {
    seesaw_NeoPixel(1, SS_NEOPIX),
    seesaw_NeoPixel(1, SS_NEOPIX),
    seesaw_NeoPixel(1, SS_NEOPIX),
    seesaw_NeoPixel(1, SS_NEOPIX),
};
bool encoderOk[NUM_ENCODERS];

// Per-encoder LED animation state.
uint8_t  flashLevel[NUM_ENCODERS] = {0};       // decays to 0 after a turn
bool     pressedState[NUM_ENCODERS] = {false}; // switch held?
uint32_t lastColor[NUM_ENCODERS];              // last value pushed to the pixel

// Button bit assignments (0-based). 3 buttons per encoder.
static inline uint8_t bitCW(uint8_t e)   { return e * 3 + 0; }
static inline uint8_t bitCCW(uint8_t e)  { return e * 3 + 1; }
static inline uint8_t bitPush(uint8_t e) { return e * 3 + 2; }

static const uint8_t NUM_BITS = 16;

uint16_t buttons = 0;             // current report
uint16_t lastSent = 0xFFFF;       // force first send

// Per-turn-button momentary state.
uint8_t  pending[NUM_BITS]  = {0};  // queued clicks not yet emitted
uint32_t releaseAt[NUM_BITS] = {0}; // when a held click should release
bool     isTurnBit[NUM_BITS] = {false};

// ---------------------------------------------------------------------------
// LED helpers
// ---------------------------------------------------------------------------

// An RGB color scaled to a 0-255 brightness level, packed for the pixel.
static uint32_t scaledColor(RGB c, uint8_t level) {
  return seesaw_NeoPixel::Color((uint16_t)c.r * level / 255,
                                (uint16_t)c.g * level / 255,
                                (uint16_t)c.b * level / 255);
}

// Classic color-wheel: pos 0-255 maps once around R->G->B, scaled by level.
static uint32_t wheel(uint8_t pos, uint8_t level) {
  pos = 255 - pos;
  RGB c;
  if (pos < 85)       c = {(uint8_t)(255 - pos * 3), 0, (uint8_t)(pos * 3)};
  else if (pos < 170) { pos -= 85;  c = {0, (uint8_t)(pos * 3), (uint8_t)(255 - pos * 3)}; }
  else                { pos -= 170; c = {(uint8_t)(pos * 3), (uint8_t)(255 - pos * 3), 0}; }
  return scaledColor(c, level);
}

// Push a color to an encoder's pixel only if it changed (saves I2C traffic).
static void showColor(uint8_t e, uint32_t col) {
  if (col == lastColor[e]) return;
  encoders[e].setPixelColor(0, col);
  encoders[e].show();
  lastColor[e] = col;
}

// ---------------------------------------------------------------------------
// Hot-plug helpers
// ---------------------------------------------------------------------------

// Fast, non-destructive presence check: does a device ACK at this address?
static bool encoderPresent(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

// Bring a freshly-connected encoder online: reset/configure it, welcome flash.
static void bringOnline(uint8_t e) {
  if (!encoders[e].begin(ENCODER_ADDRS[e])) return;  // not ready yet; retry later
  encoders[e].pinMode(SS_SWITCH, INPUT_PULLUP);
  encoders[e].getEncoderDelta();   // discard any startup delta
  encoderOk[e]  = true;
  flashLevel[e] = 255;             // welcome flash on the LED
  lastColor[e]  = 0xFFFFFFFF;      // force the LED to refresh
}

// An encoder was unplugged: release its buttons and stop polling it.
static void takeOffline(uint8_t e) {
  encoderOk[e]    = false;
  pressedState[e] = false;
  flashLevel[e]   = 0;
  pending[bitCW(e)]  = 0;
  pending[bitCCW(e)] = 0;
  buttons &= ~((1u << bitCW(e)) | (1u << bitCCW(e)) | (1u << bitPush(e)));
}

// ---------------------------------------------------------------------------

void setup() {
  Serial.begin(115200);

  // Bring up USB HID first so the descriptor is ready before enumeration.
  // Name the USB device. The HTML5 Gamepad API / OS show the product string
  // below (not the HID interface string), so set it before the stack starts.
  TinyUSBDevice.setManufacturerDescriptor("DIY Controls");
  TinyUSBDevice.setProductDescriptor("Quad Rotary");

  usb_hid.setPollInterval(2);
  usb_hid.setReportDescriptor(desc_hid_report, sizeof(desc_hid_report));
  usb_hid.setStringDescriptor("Quad Rotary");
  usb_hid.begin();

  Wire.begin();

  // Mark which bits are momentary "turn" buttons (vs. held push buttons).
  for (uint8_t e = 0; e < NUM_ENCODERS; e++) {
    isTurnBit[bitCW(e)]  = true;
    isTurnBit[bitCCW(e)] = true;
  }

  // Initialise each encoder (this also brings up its NeoPixel).
  for (uint8_t e = 0; e < NUM_ENCODERS; e++) {
    encoderOk[e] = encoders[e].begin(ENCODER_ADDRS[e]);
    if (!encoderOk[e]) {
      Serial.print("Encoder at 0x");
      Serial.print(ENCODER_ADDRS[e], HEX);
      Serial.println(" not found");
      continue;
    }
    encoders[e].pinMode(SS_SWITCH, INPUT_PULLUP);
    encoders[e].getEncoderDelta();  // clear any startup delta
    lastColor[e] = 0xFFFFFFFF;       // force first showColor() to push
    encoders[e].clear();
    encoders[e].show();
  }

  // Boot animation: sweep all LEDs once through the color wheel (RGB cycle).
  for (uint16_t j = 0; j < 256; j++) {
    uint32_t col = wheel((uint8_t)j, BOOT_LEVEL);
    for (uint8_t e = 0; e < NUM_ENCODERS; e++) {
      if (!encoderOk[e]) continue;
      encoders[e].setPixelColor(0, col);
      encoders[e].show();
    }
    delay(5);
  }

  // Settle each LED to its dim base color.
  for (uint8_t e = 0; e < NUM_ENCODERS; e++) {
    if (!encoderOk[e]) continue;
    showColor(e, scaledColor(BASE_COLOR[e], REST_LEVEL));
  }

  // Wait for the host to mount the HID device.
  while (!TinyUSBDevice.mounted()) {
    delay(1);
  }
}

void loop() {
  const uint32_t now = millis();

  // 0) Hot-plug: periodically add newly-connected encoders and drop removed ones.
  static uint32_t lastHotplug = 0;
  if (now - lastHotplug >= HOTPLUG_MS) {
    lastHotplug = now;
    for (uint8_t e = 0; e < NUM_ENCODERS; e++) {
      bool present = encoderPresent(ENCODER_ADDRS[e]);
      if (present && !encoderOk[e])      bringOnline(e);
      else if (!present && encoderOk[e]) takeOffline(e);
    }
  }

  // 1) Release any turn buttons whose pulse has elapsed.
  for (uint8_t b = 0; b < NUM_BITS; b++) {
    if (isTurnBit[b] && (buttons & (1u << b)) && now >= releaseAt[b]) {
      buttons &= ~(1u << b);
      releaseAt[b] = now;  // start of the release gap
    }
  }

  // 2) Poll encoders: queue turn clicks and set push-button state.
  for (uint8_t e = 0; e < NUM_ENCODERS; e++) {
    if (!encoderOk[e]) continue;

    int32_t d = encoders[e].getEncoderDelta();
    if (d != 0) {
      if (INVERT_DIRECTION[e]) d = -d;
      if (d > 0) pending[bitCW(e)]  += (uint8_t)d;
      else       pending[bitCCW(e)] += (uint8_t)(-d);
      flashLevel[e] = 255;  // light up the LED on any rotation
    }

    // Push switch reads LOW when pressed (INPUT_PULLUP).
    bool pressed = !encoders[e].digitalRead(SS_SWITCH);
    pressedState[e] = pressed;
    uint8_t pb = bitPush(e);
    if (pressed) buttons |=  (1u << pb);
    else         buttons &= ~(1u << pb);
  }

  // Animate the LEDs: white while pressed, else base color brightened by the
  // (decaying) turn flash, floored at the resting brightness.
  static uint32_t lastLed = 0;
  if (now - lastLed >= LED_TICK_MS) {
    lastLed = now;
    for (uint8_t e = 0; e < NUM_ENCODERS; e++) {
      if (!encoderOk[e]) continue;
      uint32_t col;
      if (pressedState[e]) {
        col = scaledColor(PRESS_COLOR, 255);
      } else {
        uint8_t level = flashLevel[e] > REST_LEVEL ? flashLevel[e] : REST_LEVEL;
        col = scaledColor(BASE_COLOR[e], level);
      }
      showColor(e, col);
      flashLevel[e] = flashLevel[e] > FLASH_DECAY ? flashLevel[e] - FLASH_DECAY : 0;
    }
  }

  // 3) Start a queued click on any idle turn button (respecting the gap).
  for (uint8_t b = 0; b < NUM_BITS; b++) {
    if (!isTurnBit[b] || pending[b] == 0) continue;
    bool held = buttons & (1u << b);
    if (!held && now >= releaseAt[b] + GAP_MS) {
      buttons |= (1u << b);
      releaseAt[b] = now + PULSE_MS;
      pending[b]--;
    }
  }

  // 4) Send a report whenever the button state changes.
  if (buttons != lastSent && usb_hid.ready()) {
    usb_hid.sendReport(0, &buttons, sizeof(buttons));
    lastSent = buttons;
  }
}
