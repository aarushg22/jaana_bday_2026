# ESP32-S3 Video Player with Stepper Motor and WiFi Upload

A dual-core Arduino project for the **LilyGO T7-S3** that plays a looped MJPEG video on a 2" ST7789 TFT display while simultaneously driving a 28BYJ-48 stepper motor. Video files are stored in onboard flash (FATFS) and can be replaced wirelessly over WiFi through a web browser.

## Features

- Smooth MJPEG video playback on a 2" ST7789 TFT
- Continuous stepper motor rotation, running independently on a second core
- WiFi access point + web upload page — no SD card, no USB required to swap videos
- Optional play/pause button controlling both video and motor
- Three compile-time toggles for testing individual subsystems
- Powered by an external 5V/3.3V power module

## Project Contents

```
esp32_video_project/
├── README.md                       # This file
├── video_stepper/
│   └── video_stepper.ino           # Main project sketch
└── stepper_test/
    └── stepper_test.ino            # Standalone motor test sketch
```

---

## Compile-Time Toggles

At the top of `video_stepper.ino`:

```cpp
#define ENABLE_BUTTON  0   // 1 = play/pause button on GPIO 5
#define DISPLAY_TEST   0   // 1 = cycle RGB colors, 0 = play video
#define ENABLE_STORAGE 1   // 1 = FATFS + WiFi upload, 0 = pure hardware test
```

Recommended workflow:

| Stage | ENABLE_STORAGE | DISPLAY_TEST | Purpose |
|---|---|---|---|
| Hardware bring-up | 0 | 1 | Verify display + motor, no file/network |
| Verify WiFi upload | 1 | 1 | Test WiFi + storage while cycling colors |
| Production | 1 | 0 | Full video playback |

Invalid combination `ENABLE_STORAGE 0` + `DISPLAY_TEST 0` produces a compile error (no video source).

---

## Hardware Required

| Component | Notes |
|---|---|
| LilyGO T7-S3 | ESP32-S3 dev board with 8MB PSRAM, 16MB flash |
| 2" ST7789 TFT display (240x320, SPI) | Most are IPS panels — see notes below |
| 28BYJ-48 stepper motor + ULN2003 driver board | Comes as a kit |
| Momentary tactile push button | Optional |
| External power module | 5V and 3.3V rails, 1A minimum on 5V |
| 100µF electrolytic capacitor | Across ULN2003 VCC/GND |
| Jumper wires | 22 AWG or thicker for motor power |
| USB-C cable (data-capable) | For flashing |

---

## Wiring Diagram

### Power Distribution

```
Power Module 5V  ─┬─→ T7-S3 5V pin
                  └─→ ULN2003 VCC (+ 100µF cap to GND)

Power Module 3.3V ┬─→ ST7789 VCC
                  └─→ ST7789 BLK (backlight)

Power Module GND ─┬─→ T7-S3 GND
                  ├─→ ULN2003 GND
                  ├─→ ST7789 GND
                  └─→ Button (one leg, if used)
```

**All grounds must be tied together** — missing common ground is the #1 cause of glitches.
**Do NOT feed 5V into the T7-S3's 3.3V pin** — that pin is an output.

### ST7789 Display → T7-S3

| Display Pin | T7-S3 |
|---|---|
| VCC | Power module 3.3V |
| GND | Common GND |
| SCL (SCK) | GPIO 12 |
| SDA (MOSI) | GPIO 11 |
| RES | GPIO 14 |
| DC | GPIO 13 |
| CS | GPIO 10 |
| BLK | Power module 3.3V |

### 28BYJ-48 + ULN2003 → T7-S3

| ULN2003 Pin | Connection |
|---|---|
| VCC (motor +) | Power module 5V |
| GND | Common GND |
| IN1 | GPIO 1 |
| IN2 | GPIO 2 |
| IN3 | GPIO 3 |
| IN4 | GPIO 4 |
| Motor connector | 28BYJ-48 5-pin plug |

### Button → T7-S3 (only if ENABLE_BUTTON = 1)

| Button Leg | Connection |
|---|---|
| Leg 1 | GPIO 5 |
| Leg 2 | Common GND |

Uses internal pull-up — no resistor needed.

---

## Software Setup

### 1. Arduino IDE

Install Arduino IDE 2.x from [arduino.cc](https://www.arduino.cc/en/software).

### 2. ESP32 board support

- **File → Preferences**, add to "Additional Boards Manager URLs":
  ```
  https://espressif.github.io/arduino-esp32/package_esp32_index.json
  ```
- **Tools → Board → Boards Manager**, install **esp32 by Espressif Systems** (v3.0 or newer).

### 3. Required libraries

**Tools → Manage Libraries**, install:

- **Arduino_GFX_Library** by moononournation
- **JPEGDEC** by Larry Bank
- **AccelStepper** by Mike McCauley

FFat, WiFi, and WebServer are built into the ESP32 core.

### 4. Board settings

Under **Tools**:

| Setting | Value |
|---|---|
| Board | ESP32S3 Dev Module |
| USB CDC On Boot | **Enabled** (required for Serial output) |
| CPU Frequency | **240MHz** |
| Flash Mode | **QIO 80MHz** |
| Flash Size | **16MB (128Mb)** |
| Partition Scheme | **16M Flash (3MB APP/9.9MB FATFS)** |
| PSRAM | **OPI PSRAM** |
| Upload Mode | UART0 / Hardware CDC |
| Upload Speed | 921600 |

**Partition scheme is critical** — must include a FATFS partition. Also, "USB CDC On Boot = Enabled" is essential; without it Serial Monitor shows nothing.

---

## Testing the Motor First (Recommended)

Before running the full project, flash `stepper_test/stepper_test.ino` to verify the motor works:

1. Open `stepper_test/stepper_test.ino`
2. Flash with the board settings above
3. The 4 red LEDs on the ULN2003 board should cycle
4. Motor shaft turns slowly and continuously (~one revolution every 3 seconds)

If this doesn't work, fix the motor before continuing — the main sketch relies on the same wiring.

---

## Prepare the Video File

Install [FFmpeg](https://ffmpeg.org/download.html) and convert your source video:

```bash
ffmpeg -i input.mp4 -vf "scale=240:320,fps=25" -q:v 5 -an video.mjpeg
```

- `scale=240:320` — match display resolution
- `fps=25` — 25 fps target; use 30 if you want smoother
- `-q:v 5` — quality (2 best, 31 worst); 4-7 is optimal for decode speed
- `-an` — strip audio

**Check file size:** `ls -lh video.mjpeg`. **Must be under ~9 MB** to fit in the FATFS partition.

If too large:

```bash
# Lower fps
ffmpeg -i input.mp4 -vf "scale=240:320,fps=15" -q:v 5 -an video.mjpeg

# Higher quality number = smaller file (but slower decode)
ffmpeg -i input.mp4 -vf "scale=240:320,fps=20" -q:v 10 -an video.mjpeg
```

**Counterintuitive tip:** lower `-q:v` (higher quality, larger file) actually decodes *faster* than higher `-q:v`. Don't over-compress unless you have to.

---

## Storage Capacity

FATFS partition provides ~9.9 MB. Realistic clip lengths at 240x320:

- **~30-45 seconds** at 25 fps, quality 5
- **~60-90 seconds** at 15 fps, quality 10
- Longer clips need lower resolution or more aggressive compression

---

## First-Run Sequence

### Stage 1: Hardware test (no file, no WiFi)

Set toggles:
```cpp
#define DISPLAY_TEST   1
#define ENABLE_STORAGE 0
```

Flash. Expected behavior:
- Serial prints `== ESP32-S3 Video Player ==` and `Display OK`
- Display briefly shows "Hardware Test / DISPLAY TEST"
- Then cycles through RED → GREEN → BLUE → YELLOW → CYAN → MAGENTA → WHITE → BLACK, 1 second each
- Motor rotates continuously

If colors look inverted (like a photo negative), add this to `setup()` right after `gfx->begin()`:
```cpp
gfx->invertDisplay(true);
```
Most 2" ST7789 modules are IPS panels and need this.

### Stage 2: WiFi upload test

Set toggles:
```cpp
#define DISPLAY_TEST   1
#define ENABLE_STORAGE 1
```

Flash. Expected behavior:
- Display shows WiFi credentials: `SSID: VideoPlayer`, `PASS: playvideo123`, `IP: 192.168.4.1`
- After 4 seconds, color cycling resumes
- Motor rotates

Test upload:
1. On phone/laptop, connect to WiFi network **VideoPlayer**, password `playvideo123`
2. Ignore any "No internet" warning — that's normal
3. On phones, turn off mobile data to prevent auto-switch back to cellular
4. Open a browser to **http://192.168.4.1** (must be http, not https)
5. Choose your `video.mjpeg` → Upload

Watch Serial Monitor for:
```
Upload start: video.mjpeg
Upload done: XXXXXXX bytes
Video reloaded, playback resumed.
```

The byte count must match `ls -lh video.mjpeg`. If it's smaller, your file is too big for the partition.

### Stage 3: Production video mode

Set toggles:
```cpp
#define DISPLAY_TEST   0
#define ENABLE_STORAGE 1
```

Flash. Video plays automatically on boot.

---

## Performance Tuning

### If video is choppy or slow

1. **Increase SPI speed** — in the sketch, change:
   ```cpp
   if (!gfx->begin(80000000)) {   // 80 MHz SPI
   ```
   Default is 40 MHz. 80 MHz roughly doubles throughput. If display glitches, drop to 60 MHz.

2. **Verify board settings** — CPU Frequency must be **240 MHz**, PSRAM must be **OPI PSRAM**, Flash Mode must be **QIO 80MHz**. Any lower kills performance.

3. **Re-encode with faster decode settings:**
   ```bash
   ffmpeg -i input.mp4 -vf "scale=240:320,fps=25" -q:v 4 -an video.mjpeg
   ```

4. **Remove the frame throttle** — find and delete this block in `videoTask()`:
   ```cpp
   if (millis() - lastFrameTime < FRAME_INTERVAL_MS) {
     vTaskDelay(1 / portTICK_PERIOD_MS);
     continue;
   }
   lastFrameTime = millis();
   ```
   This lets frames render as fast as the hardware allows.

---

## Uploading a New Video

Once running with `ENABLE_STORAGE 1`, replace videos anytime:

1. Power on the T7-S3
2. Connect phone/laptop to WiFi network **VideoPlayer** (password `playvideo123`)
3. Browser to **http://192.168.4.1**
4. Choose new `video.mjpeg` → Upload
5. Playback restarts automatically

Upload speed: 1-3 MB/s. A 5 MB video takes a few seconds.

### Customizing WiFi credentials

Edit these lines near the top of the sketch:
```cpp
const char* AP_SSID = "VideoPlayer";
const char* AP_PASS = "playvideo123";  // min 8 chars
```

### Using your home WiFi instead

Replace the `WiFi.mode(WIFI_AP)` block with:
```cpp
WiFi.mode(WIFI_STA);
WiFi.begin("YourSSID", "YourPassword");
while (WiFi.status() != WL_CONNECTED) delay(200);
Serial.println(WiFi.localIP());
```

---

## Troubleshooting

### Serial Monitor is blank

- **"USB CDC On Boot" not enabled** — biggest cause. Enable in Tools menu and reflash.
- Baud rate not 115200
- Wrong port selected
- USB cable is charge-only (not data)

### Blank display, code runs fine

- **Backlight not powered** — check BLK is wired to 3.3V. Shine a flashlight across the display in a dark room; faint imagery = dead backlight.
- Wiring mismatch between code and physical connections
- Some ST7789 modules are IPS panels — try `gfx->invertDisplay(true);` in setup()

### Board crashes on startup (Guru Meditation, StoreProhibited)

- PSRAM not enabled (Tools → PSRAM → OPI PSRAM)
- Wrong board selected (must be ESP32S3 Dev Module)
- If you accidentally have TFT_eSPI included, remove it — this project uses Arduino_GFX_Library

### Video looks like a photo negative (colors inverted)

- Add `gfx->invertDisplay(true);` after `gfx->begin()` in setup()

### Video reds look blue and blues look red

- Wrong endianness. Change draw callback from `draw16bitBeRGBBitmap` to `draw16bitRGBBitmap`.

### "FS FAIL" on screen or "FFat mount failed" in Serial

- Wrong partition scheme — must be **16M Flash (3MB APP/9.9MB FATFS)**
- Reflash after selecting the correct scheme

### "No video file yet" or "Reload failed: video file not found"

- Upload silently failed. Check Serial for `Upload done: X bytes` — that number must match your file size.
- File too big for FATFS partition — reduce with ffmpeg
- File wasn't named `video.mjpeg` exactly (case-sensitive)

### Can't connect to `VideoPlayer` WiFi

- Password must be at least 8 characters
- Move closer to the T7-S3
- On phones, disable mobile data to prevent auto-switch back

### Browser can't reach http://192.168.4.1

- Confirm connected to `VideoPlayer` WiFi, not home network
- Use http, not https (some browsers autocorrect — use private/incognito window)
- Prefix with `http://` — otherwise the browser may Google-search the IP
- Ping test: `ping 192.168.4.1` — if replies come back, browser is the problem

### Upload page loads but upload fails

- File too large for FATFS partition (~9 MB max)
- Watch Serial Monitor: if "Upload done: 0 bytes" or partial size, write failed
- Try uploading a small text file first as a filesystem sanity check

### Motor jitters or spins wrong direction

- Swap `AccelStepper` pin order from `IN1, IN3, IN2, IN4` to `IN1, IN2, IN3, IN4`
- Check 5V rail voltage under load — must stay above 4.5V
- Confirm 100µF capacitor across ULN2003 VCC/GND

### ULN2003 LEDs don't blink

- Common ground missing between T7-S3 and ULN2003 — check continuity with multimeter
- Wrong GPIO pins in code vs. physical wiring
- Sketch isn't running (see "Serial Monitor is blank")

### Board reboots randomly

- Power module can't supply enough current — try 2A+
- Add 470µF or 1000µF cap on the 5V rail
- WiFi peaks up to 300 mA — undersized supplies brown out during upload

### Frame rate is choppy

- See "Performance Tuning" section above — increase SPI to 80 MHz first
- Verify CPU is at 240 MHz, PSRAM is OPI PSRAM

### Compilation error: `'File' does not name a type`

- Include ordering — `FS.h` must come before `WebServer.h` and `JPEGDEC.h`
- The sketch already has the fix (`using fs::File;` after `FS.h` include)

### Compilation error: `redefinition of ...`

- You have multiple `.ino` files in the same sketch folder — Arduino compiles all of them together
- Delete or move backup `.ino` files; only one `.ino` per sketch folder
- The folder name must match the `.ino` filename

---

## Customization

**Motor speed:** `g_stepperSpeed = 300.0;` (steps/sec). Negative reverses direction.

**Target frame rate:** `FRAME_INTERVAL_MS = 50;` (ms per frame). 50=20fps, 33=30fps, 40=25fps.

**Video filename:** `VIDEO_PATH = "/video.mjpeg";`

**Button pin:** `BUTTON_PIN 5` — avoid strapping pins (0, 45, 46) and USB pins (19, 20).

**Stepper pins:** `STEP_IN1..STEP_IN4` — avoid strapping pins.

**Display SPI speed:** `gfx->begin(80000000);` — 40M/60M/80M all valid. Higher = faster video, may glitch at 80M on some modules.

---

## Architecture Notes

FreeRTOS tasks distribute work across the S3's two cores:

- **Core 0:**
  - `stepperTask` (priority 2) — steps the motor at ~1 kHz for smooth motion
  - `buttonTask` (priority 1, optional) — polls button at 100 Hz with debounce
- **Core 1:**
  - `videoTask` (priority 1) — reads MJPEG frames, decodes JPEG, pushes pixels to display
  - `webTask` (priority 1, optional) — handles WiFi upload requests

Shared state (`g_isPlaying`, `g_stepperSpeed`, `g_reloadVideo`, `g_hasVideo`) uses `volatile` for cross-core visibility. Only single 32-bit values are shared, so no mutexes needed on the S3.

---

## Credits

- **Arduino_GFX_Library** by moononournation — display driver
- **JPEGDEC** by Larry Bank — MJPEG decoding
- **AccelStepper** by Mike McCauley — motor control

---

## License

Provided as-is for personal/educational use. Individual libraries have their own licenses.
