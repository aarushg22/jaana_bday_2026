/*
 * ESP32-S3 Video Player with Stepper Motor and WiFi Upload
 * Target board: LilyGO T7-S3
 *
 * This version uses Arduino_GFX_Library instead of TFT_eSPI.
 * Display configuration is in the sketch (no User_Setup.h needed).
 *
 * Features:
 *   - Plays looped MJPEG video from onboard flash (FATFS)
 *   - Drives a 28BYJ-48 stepper motor continuously
 *   - Button toggles play/pause for BOTH video and motor (DISABLED by default)
 *   - WiFi access point + web page to upload a new video wirelessly
 *
 * See README.md for wiring, board settings, and libraries.
 */

// Set to 1 to enable the play/pause button, 0 to disable it.
#define ENABLE_BUTTON 0

// Set to 1 to run a display test (cycle RGB colors) instead of playing a video.
#define DISPLAY_TEST 0

// Set to 1 to enable FATFS storage + WiFi upload of video files.
// Set to 0 to skip filesystem and WiFi entirely (useful for pure hardware testing).
// When disabled, DISPLAY_TEST must be 1 (otherwise there's nothing to display).
#define ENABLE_STORAGE 1

// Stepper motor speed configuration (steps per second)
// 28BYJ-48 in half-step mode: 4076 steps = 1 full revolution
// Reliable range: 100 - 1000. Above 1200 will skip steps.
// Negative DEFAULT_SPEED reverses direction.
#define STEPPER_DEFAULT_SPEED 1000.0
#define STEPPER_MAX_SPEED     1000.0

#include <Arduino.h>
#if ENABLE_STORAGE
// FS.h must be included first so File/FS types are in scope for
// WebServer.h and JPEGDEC.h on ESP32 core 3.x
#include <FS.h>
#include <FFat.h>
using fs::File;
#include <WiFi.h>
#include <WebServer.h>
#endif
#include <Arduino_GFX_Library.h>
#include <JPEGDEC.h>
#include <AccelStepper.h>

// -------------------- Pins --------------------
#define STEP_IN1   1
#define STEP_IN2   2
#define STEP_IN3   3
#define STEP_IN4   4
#if ENABLE_BUTTON
#define BUTTON_PIN 5
#endif

// Display pins
#define TFT_DC   13
#define TFT_CS   10
#define TFT_SCK  12
#define TFT_MOSI 11
#define TFT_RST  14

// -------------------- WiFi AP settings --------------------
const char* AP_SSID = "VideoPlayer";
const char* AP_PASS = "playvideo123";

// -------------------- Video / playback --------------------
const char* VIDEO_PATH        = "/video.mjpeg";
const unsigned long FRAME_INTERVAL_MS = 50;

// -------------------- Display setup --------------------
// Arduino_DataBus *bus = new Arduino_ESP32SPI(
//   TFT_DC, TFT_CS, TFT_SCK, TFT_MOSI, GFX_NOT_DEFINED
// );

Arduino_DataBus *bus = new Arduino_ESP32SPI(
  TFT_DC, TFT_CS, TFT_SCK, TFT_MOSI, GFX_NOT_DEFINED,
  HSPI /* SPI host */, false /* shared_interface */
);

// Try false first; if colors are inverted, change to true
Arduino_GFX *gfx = new Arduino_ST7789(
  bus, TFT_RST, 0 /* rotation */, false /* IPS - try true if display is blank */,
  240 /* width */, 320 /* height */
);

// -------------------- Globals --------------------
JPEGDEC     jpeg;
#if ENABLE_STORAGE
WebServer   server(80);
File        videoFile;
File        uploadFile;
#endif

AccelStepper stepper(AccelStepper::HALF4WIRE,
                     STEP_IN1, STEP_IN3, STEP_IN2, STEP_IN4);

volatile float g_stepperSpeed = STEPPER_DEFAULT_SPEED;
volatile bool  g_isPlaying    = true;
volatile bool  g_reloadVideo  = false;
volatile bool  g_hasVideo     = false;

// -------------------- JPEGDEC callback --------------------
// int drawMCU(JPEGDRAW *pDraw) {
//   gfx->draw16bitBeRGBBitmap(pDraw->x, pDraw->y, pDraw->pPixels,
//                             pDraw->iWidth, pDraw->iHeight);
//   return 1;
// }

int drawMCU(JPEGDRAW *pDraw) {
  gfx->draw16bitRGBBitmap(pDraw->x, pDraw->y, pDraw->pPixels,
                          pDraw->iWidth, pDraw->iHeight);
  return 1;
}

// -------------------- MJPEG frame extractor --------------------
#if ENABLE_STORAGE
bool readNextFrame(uint8_t **outBuf, size_t *outLen) {
  static uint8_t frameBuf[40000];
  size_t idx = 0;
  int b, prev = -1;
  bool started = false;

  while ((b = videoFile.read()) != -1) {
    if (!started) {
      if (prev == 0xFF && b == 0xD8) {
        frameBuf[0] = 0xFF;
        frameBuf[1] = 0xD8;
        idx = 2;
        started = true;
      }
      prev = b;
    } else {
      frameBuf[idx++] = b;
      if (idx >= sizeof(frameBuf)) return false;
      if (prev == 0xFF && b == 0xD9) {
        *outBuf = frameBuf;
        *outLen = idx;
        return true;
      }
      prev = b;
    }
  }
  return false;
}
#endif

// -------------------- Stepper task (Core 0) --------------------
void stepperTask(void *pvParameters) {
  stepper.setMaxSpeed(STEPPER_MAX_SPEED);
  stepper.setAcceleration(500.0);
  stepper.setSpeed(g_stepperSpeed);

  float lastAppliedSpeed = g_stepperSpeed;

  for (;;) {
    if (g_stepperSpeed != lastAppliedSpeed) {
      stepper.setSpeed(g_stepperSpeed);
      lastAppliedSpeed = g_stepperSpeed;
    }
    if (g_isPlaying) {
      stepper.runSpeed();
    }
    vTaskDelay(1 / portTICK_PERIOD_MS);
  }
}

// -------------------- Button task (Core 0) --------------------
#if ENABLE_BUTTON
void buttonTask(void *pvParameters) {
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  const unsigned long DEBOUNCE_MS = 40;
  int lastReading = HIGH;
  int stableState = HIGH;
  unsigned long lastChangeTime = 0;

  for (;;) {
    int reading = digitalRead(BUTTON_PIN);
    unsigned long now = millis();

    if (reading != lastReading) {
      lastChangeTime = now;
      lastReading = reading;
    }
    if ((now - lastChangeTime) > DEBOUNCE_MS && reading != stableState) {
      stableState = reading;
      if (stableState == LOW) {
        g_isPlaying = !g_isPlaying;
        Serial.printf("Play/pause: %s\n", g_isPlaying ? "PLAYING" : "PAUSED");
      }
    }
    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}
#endif

// -------------------- Video task (Core 1) --------------------
void videoTask(void *pvParameters) {
#if DISPLAY_TEST
  const uint16_t colors[] = {
    RGB565_RED, RGB565_GREEN, RGB565_BLUE, RGB565_YELLOW,
    RGB565_CYAN, RGB565_MAGENTA, RGB565_WHITE, RGB565_BLACK
  };
  const char* names[] = {
    "RED", "GREEN", "BLUE", "YELLOW",
    "CYAN", "MAGENTA", "WHITE", "BLACK"
  };
  const int numColors = sizeof(colors) / sizeof(colors[0]);
  int idx = 0;

  for (;;) {
    if (!g_isPlaying) {
      vTaskDelay(20 / portTICK_PERIOD_MS);
      continue;
    }
    gfx->fillScreen(colors[idx]);
    gfx->fillRect(20, 130, 200, 60, RGB565_BLACK);
    gfx->setTextColor(RGB565_WHITE, RGB565_BLACK);
    gfx->setTextSize(3);
    gfx->setCursor(30, 145);
    gfx->println(names[idx]);
    Serial.printf("Display test color: %s\n", names[idx]);

    idx = (idx + 1) % numColors;
    vTaskDelay(1000 / portTICK_PERIOD_MS);
  }
#else  // not DISPLAY_TEST
#if !ENABLE_STORAGE
#error "When DISPLAY_TEST is 0, ENABLE_STORAGE must be 1 (video playback needs a file)."
#endif
  unsigned long lastFrameTime = 0;

  for (;;) {
    if (!g_hasVideo || !g_isPlaying) {
      vTaskDelay(20 / portTICK_PERIOD_MS);
      continue;
    }
    // if (millis() - lastFrameTime < FRAME_INTERVAL_MS) {
    //   vTaskDelay(1 / portTICK_PERIOD_MS);
    //   continue;
    // }
    // lastFrameTime = millis();

    uint8_t *buf;
    size_t   len;
    if (!readNextFrame(&buf, &len)) {
      videoFile.seek(0);
      continue;
    }
    if (jpeg.openRAM(buf, len, drawMCU)) {
      jpeg.decode(0, 0, 0);
      jpeg.close();
    }
  }
#endif
}

// -------------------- Web server task (Core 1) --------------------
#if ENABLE_STORAGE
void webTask(void *pvParameters) {
  for (;;) {
    server.handleClient();
    if (g_reloadVideo) {
      if (videoFile) videoFile.close();
      videoFile = FFat.open(VIDEO_PATH, "r");
      if (videoFile) {
        g_hasVideo = true;
        g_isPlaying = true;
        Serial.println("Video reloaded, playback resumed.");
      } else {
        g_hasVideo = false;
        Serial.println("Reload failed: video file not found.");
      }
      g_reloadVideo = false;
    }
    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}

// -------------------- HTML upload page --------------------
const char INDEX_HTML[] PROGMEM = R"HTML(
<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Video Player Upload</title>
<style>
  body{font-family:sans-serif;padding:24px;max-width:480px;margin:auto;
       background:#111;color:#eee}
  h2{margin-top:0}
  input[type=file]{display:block;margin:16px 0;color:#eee}
  input[type=submit]{padding:10px 20px;font-size:16px;background:#2b7;
                     color:#fff;border:0;border-radius:4px;cursor:pointer}
  .note{margin-top:24px;font-size:14px;color:#aaa;line-height:1.5}
</style></head><body>
<h2>Upload video.mjpeg</h2>
<form method="POST" action="/upload" enctype="multipart/form-data">
  <input type="file" name="video" accept=".mjpeg,.mjpg" required>
  <input type="submit" value="Upload">
</form>
<div class="note">
The file must be MJPEG encoded (use ffmpeg to convert).<br>
Playback will pause during upload and resume automatically when finished.
</div></body></html>
)HTML";

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleUploadDone() {
  server.send(200, "text/html",
    "<html><body style='font-family:sans-serif;padding:24px;background:#111;color:#eee'>"
    "<h3>Upload complete</h3>"
    "<p>Playback restarting with the new video.</p>"
    "<a href='/' style='color:#2b7'>Back</a>"
    "</body></html>");
  g_reloadVideo = true;
}

void handleUpload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    Serial.printf("Upload start: %s\n", upload.filename.c_str());
    g_isPlaying = false;
    if (videoFile) videoFile.close();
    g_hasVideo = false;
    FFat.remove(VIDEO_PATH);
    uploadFile = FFat.open(VIDEO_PATH, "w");
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (uploadFile) uploadFile.write(upload.buf, upload.currentSize);
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uploadFile) uploadFile.close();
    Serial.printf("Upload done: %u bytes\n", upload.totalSize);
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (uploadFile) uploadFile.close();
    FFat.remove(VIDEO_PATH);
    Serial.println("Upload aborted.");
  }
}
#endif  // ENABLE_STORAGE

// -------------------- Setup --------------------
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n== ESP32-S3 Video Player ==");

  // Display
  Serial.println("Initializing display...");
  if (!gfx->begin(80000000)) {
    Serial.println("gfx->begin() failed!");
  } else {
    Serial.println("Display OK");
  }
  gfx->invertDisplay(true);  // or false, whichever fixes it
  gfx->fillScreen(RGB565_BLACK);
  gfx->setTextColor(RGB565_WHITE, RGB565_BLACK);
  gfx->setTextSize(2);

#if ENABLE_STORAGE
  // Filesystem
  if (!FFat.begin(true)) {
    gfx->setCursor(10, 10);
    gfx->println("FS FAIL");
    Serial.println("FFat mount failed.");
    while (1) delay(1000);
  }

  videoFile = FFat.open(VIDEO_PATH, "r");
  if (videoFile) {
    g_hasVideo = true;
    Serial.printf("Video loaded: %u bytes\n", (unsigned)videoFile.size());
  } else {
    g_hasVideo = false;
    Serial.println("No video file yet — upload one via WiFi.");
  }

  // WiFi AP
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  IPAddress apIP = WiFi.softAPIP();
  Serial.printf("AP: %s  IP: %s\n", AP_SSID, apIP.toString().c_str());

  // Splash
  gfx->fillScreen(RGB565_BLACK);
  gfx->setCursor(10, 20);
  gfx->println("WiFi Upload");
  gfx->setCursor(10, 60);
  gfx->print("SSID:");
  gfx->setCursor(10, 85);
  gfx->println(AP_SSID);
  gfx->setCursor(10, 120);
  gfx->print("PASS:");
  gfx->setCursor(10, 145);
  gfx->println(AP_PASS);
  gfx->setCursor(10, 180);
  gfx->print("IP:");
  gfx->setCursor(10, 205);
  gfx->println(apIP.toString());
  if (!g_hasVideo) {
    gfx->setCursor(10, 250);
    gfx->setTextColor(RGB565_YELLOW, RGB565_BLACK);
#if DISPLAY_TEST
    gfx->println("DISPLAY TEST");
#else
    gfx->println("NO VIDEO");
#endif
    gfx->setTextColor(RGB565_WHITE, RGB565_BLACK);
  }
  delay(4000);
  gfx->fillScreen(RGB565_BLACK);

  // Web server
  server.on("/", HTTP_GET, handleRoot);
  server.on("/upload", HTTP_POST, handleUploadDone, handleUpload);
  server.begin();
  Serial.println("Web server started.");
#else  // no storage
  // Brief splash for hardware-only mode
  gfx->fillScreen(RGB565_BLACK);
  gfx->setCursor(10, 20);
  gfx->println("Hardware Test");
  gfx->setCursor(10, 60);
  gfx->setTextColor(RGB565_YELLOW, RGB565_BLACK);
#if DISPLAY_TEST
  gfx->println("DISPLAY TEST");
#endif
  gfx->setTextColor(RGB565_WHITE, RGB565_BLACK);
  Serial.println("Storage disabled (hardware test mode)");
  delay(2000);
  gfx->fillScreen(RGB565_BLACK);
#endif  // ENABLE_STORAGE

  // Tasks
  xTaskCreatePinnedToCore(stepperTask, "StepperTask", 4096, NULL, 2, NULL, 0);
#if ENABLE_BUTTON
  xTaskCreatePinnedToCore(buttonTask,  "ButtonTask",  2048, NULL, 1, NULL, 0);
#endif
  xTaskCreatePinnedToCore(videoTask,   "VideoTask",   8192, NULL, 1, NULL, 1);
#if ENABLE_STORAGE
  xTaskCreatePinnedToCore(webTask,     "WebTask",     8192, NULL, 1, NULL, 1);
#endif
}

void loop() {
  vTaskDelay(1000 / portTICK_PERIOD_MS);
}
