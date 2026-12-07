#include <esp_now.h>
#include <esp_wifi.h>
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>
#include <JPEGDEC.h>
#include <Preferences.h>
#include <Wire.h>
#include <VL53L0X.h>
#include <ESP_I2S.h>
#include <driver/gpio.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <vector>
#include <algorithm>
#include <math.h>
#include "FaceEngine.h"
#include "GifPlayer.h"

// --- Опции наличия модулей (1 = проверять/использовать, 0 = принудительно отключить) ---
#define ENABLE_HUB75 1
#define ENABLE_OLED  1
#define ENABLE_TOF   1
#define ENABLE_MIC   1
#define ENABLE_BAT   1

// --- Настройки Wi-Fi точки доступа ---
const char* AP_SSID = "ProtogenVisor";
const char* AP_PASS = "01010101";

// --- Пины HUB75 для ESP32-S3 N16R8 ---
#define R1_PIN  4
#define G1_PIN  6
#define B1_PIN  5
#define R2_PIN  7
#define G2_PIN  16
#define B2_PIN  15
#define A_PIN   17
#define B_PIN   8
#define C_PIN   18
#define D_PIN   9
#define E_PIN   -1
#define CLK_PIN 11
#define LAT_PIN 12
#define OE_PIN  13

// --- Пин кнопки / сенсора (сон / переключение) ---
#define BTN_PIN 1

// --- Пины I2C для OLED 128x64 и дальномера VL53L0X (UL53LDK) ---
#define OLED_SDA 41
#define OLED_SCL 42
#define OLED_ADDR 0x3C
#define VL53_XSHUT_PIN 14

// --- Пины цифрового I2S-микрофона INMP441 ---
#define MIC_WS  38
#define MIC_SCK 39
#define MIC_SD  40

#define PANEL_WIDTH 64
#define PANEL_RES_Y 32
#define PANEL_CHAIN 2
#define PANEL_RES_X (PANEL_WIDTH * PANEL_CHAIN)
#define BAT_ADC_PIN 2
const float BAT_DIVIDER = 4.0f;

float batteryVoltage = 0.0f;
int batteryPercent = 0;

MatrixPanel_I2S_DMA *dma_display = nullptr;
Adafruit_SSD1306 oled(128, 64, &Wire, -1);
VL53L0X tofSensor;
I2SClass micI2S;

bool hub75Ok = false;
bool oledOk = false;
bool tofOk = false;
bool micOk = false;
bool batOk = false;
uint8_t oledAddress = OLED_ADDR;

// Буферы кадров и вывода
uint16_t frameCanvas[PANEL_WIDTH][PANEL_RES_Y];
uint16_t canvasTestBackup[PANEL_WIDTH][PANEL_RES_Y];
uint8_t oledLumaBuf[PANEL_WIDTH][PANEL_RES_Y];

// Предвычисленные таблицы гамма-коррекции и баланса RGB
uint8_t lutR[256];
uint8_t lutG[256];
uint8_t lutB[256];

unsigned long lastOledUpdate = 0;
int cachedAnimationIndex = 0;
int cachedTotalAnimations = 0;
const char* FRAME_SEQUENCE_ROOT = "/frames";
const char* BOOP_FACE_PATH = "/faces/boop.face";
const size_t MAX_JPEG_FRAME_SIZE = 128 * 1024;
const size_t MAX_SEQUENCE_FRAMES = 300;

const uint8_t bayer4x4[4][4] = {
  {  15, 135,  45, 165 },
  { 195,  75, 225, 105 },
  {  60, 180,  30, 150 },
  { 240, 120, 210,  90 }
};

JPEGDEC jpegDecoder;
File jpegFrameFile;
WebServer server(80);
Preferences prefs;

// Состояние покадровой JPEG-анимации
bool frameSequencePlaying = false;
String currentAnimationPath = "";
std::vector<String> currentSequenceFrames;
int currentSequenceFrameIndex = -1;
unsigned long lastFrameTime = 0;

// Сохраняемые настройки экранов и цвета
uint8_t brightness = 80;
uint8_t oledBrightness = 120;
uint8_t oledThreshold = 35;
bool oledDither = false;
uint8_t jpegBaseFps = 10;
uint16_t animSpeed = 100;
uint16_t autoCycleSec = 0;
bool flipX = false;
bool invertColors = false;
bool monoHub75 = false;
bool sensorHighMode = false;
bool btnSleepMode = true;

// Настройки и состояние дальномера VL53L0X (Буп-сенсор)
bool boopEnabled = true;
uint16_t boopDistMm = 50;
uint16_t boopHoldMs = 1500;
uint16_t lastTofMm = 8190;
uint8_t boopConsecutiveHits = 0;
bool isBooping = false;
unsigned long boopReleaseTimer = 0;
String preBoopFacePath = "/faces/classic.face";
String preBoopAnimPath = "";
bool preBoopWasAnim = false;

// Калибровка цвета HUB75
uint8_t gammaTenths = 22;
uint8_t gainR = 100;
uint8_t gainG = 100;
uint8_t gainB = 100;

// Настройки и состояние микрофона
bool micEnabled = true;
bool mouthAlwaysOn = false;
uint16_t micNoiseFloor = 120;
uint8_t micSensitivity = 100;
uint32_t mouthColorHex = 0xFFFF00;
uint8_t mouthPosY = 25;
uint8_t mouthWidth = 40;
uint8_t standbyFaceStyle = 0;
uint32_t standbyFaceColor = 0x00E6FF;

float micSmoothLevel = 0.0f;

// Оперативные режимы
bool isPaused = false;
bool isSleep = false;
bool hub75RowTest = false;
bool wasSleepBeforeRowTest = false;
bool hub75CanvasTest = false;
bool wasSleepBeforeCanvasTest = false;
unsigned long lastCycleTime = 0;

// 0 = только лица (/faces), 1 = только анимации (JPEG + GIF), 2 = всё вместе
uint8_t cycleTargetMode = 0;
bool isLivePreview = false;

// Кнопка / сенсор
bool btnPrevState = false;
bool btnLongHandled = false;
unsigned long btnPressStart = 0;

// Загрузка покадровой JPEG-анимации и GIF
String uploadedFilePath = "";
File frameUploadFile;
bool frameUploadActive = false;
bool frameUploadFailed = false;
bool frameUploadCreatedStaging = false;
String frameUploadTargetPath = "";
String frameUploadStagingPath = "";
String frameUploadError = "";
std::vector<String> frameUploadNames;

static File gifUploadFile;
static String gifUploadedPath = "";

// --- Предварительные объявления функций ---
String normalizeStoragePath(String path);
bool isAnimationPlaying();
String getActiveAnimationPath();
void stopCurrentPlayback();
void drawStandbyFace();
void renderCanvasToDisplays(bool canvasTest);
void updateOledHUD(bool force);
std::vector<String> getAnimationList();
bool loadAndPlayAnimation(const String &path, bool saveToPrefs);
void applyBrightness(uint8_t newBri, bool save);
void setSleepState(bool sleepOn);

bool i2cAddressResponds(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

bool initTofSensor() {
#if !ENABLE_TOF
  tofOk = false;
  return false;
#else
  if (!i2cAddressResponds(0x29)) {
    tofOk = false;
    return false;
  }

  pinMode(VL53_XSHUT_PIN, OUTPUT);
  digitalWrite(VL53_XSHUT_PIN, LOW);
  delay(10);
  digitalWrite(VL53_XSHUT_PIN, HIGH);
  delay(20);

  tofSensor.setBus(&Wire);
  tofSensor.setTimeout(50);
  if (!tofSensor.init()) {
    tofOk = false;
    return false;
  }
  tofSensor.setMeasurementTimingBudget(33000);
  tofSensor.startContinuous();
  tofOk = true;
  return true;
#endif
}

void setTofHardwareSleep(bool sleepOn) {
#if !ENABLE_TOF
  (void)sleepOn;
  return;
#else
  if (!tofOk) return;
  if (sleepOn) {
    tofSensor.stopContinuous();
    digitalWrite(VL53_XSHUT_PIN, LOW);
    isBooping = false;
    boopConsecutiveHits = 0;
  } else {
    initTofSensor();
  }
#endif
}

void setSleepState(bool sleepOn) {
  if (isSleep == sleepOn) return;
  isSleep = sleepOn;
  setTofHardwareSleep(isSleep);

  if (isSleep) {
    if (dma_display && hub75Ok) dma_display->clearScreen();
  } else {
    if (isBooping) {
      isBooping = false;
      if (preBoopWasAnim && preBoopAnimPath.length() > 0) {
        loadAndPlayAnimation(preBoopAnimPath, false);
      } else {
        loadFaceFromFile(preBoopFacePath);
        drawStandbyFace();
      }
    } else if (isAnimationPlaying()) {
      renderCanvasToDisplays(false);
    } else {
      drawStandbyFace();
    }
  }
  updateOledHUD(true);
}

void restoreFromBoop() {
  if (!isBooping) return;
  isBooping = false;
  boopConsecutiveHits = 0;

  if (preBoopWasAnim && preBoopAnimPath.length() > 0 && LittleFS.exists(preBoopAnimPath)) {
    loadAndPlayAnimation(preBoopAnimPath, false);
  } else {
    String fallback = LittleFS.exists(preBoopFacePath) ? preBoopFacePath : "/faces/classic.face";
    if (loadFaceFromFile(fallback)) {
      protoEmotion = 0;
      drawStandbyFace();
    }
  }
  updateOledHUD(true);
}

void updateBoopSensor() {
  if (!tofOk || !boopEnabled || isSleep || isLivePreview) {
    if (isBooping) restoreFromBoop();
    return;
  }

  Wire.beginTransmission(0x29);
  Wire.write(0x13);
  if (Wire.endTransmission(false) != 0) return;
  if (Wire.requestFrom((uint8_t)0x29, (uint8_t)1) != 1) return;
  if ((Wire.read() & 0x07) == 0) return;

  uint16_t dist = tofSensor.readRangeContinuousMillimeters();
  if (tofSensor.timeoutOccurred()) return;
  lastTofMm = dist;

  bool inRange = (dist >= 10 && dist <= boopDistMm);

  if (inRange) {
    if (boopConsecutiveHits < 3) boopConsecutiveHits++;
    boopReleaseTimer = millis();

    if (boopConsecutiveHits >= 3 && !isBooping) {
      if (LittleFS.exists(BOOP_FACE_PATH)) {
        preBoopWasAnim = isAnimationPlaying();
        if (preBoopWasAnim) {
          preBoopAnimPath = getActiveAnimationPath();
        } else {
          preBoopFacePath = currentFacePath.length() > 0 ? currentFacePath : "/faces/classic.face";
        }

        stopCurrentPlayback();
        if (loadFaceFromFile(BOOP_FACE_PATH)) {
          currentFacePath = BOOP_FACE_PATH;
          isBooping = true;
          protoEmotion = 0;
          drawStandbyFace();
          updateOledHUD(true);
        }
      }
    }
  } else {
    boopConsecutiveHits = 0;
    if (isBooping && (millis() - boopReleaseTimer >= boopHoldMs)) {
      restoreFromBoop();
    }
  }
}

uint8_t sanitizeJpegFps(int fps) {
  if (fps == 5 || fps == 10 || fps == 15 || fps == 24) return (uint8_t)fps;
  return 10;
}

unsigned long getScaledFrameDelayMs() {
  unsigned long effectiveFps = ((unsigned long)jpegBaseFps * (unsigned long)animSpeed) / 100UL;
  if (effectiveFps < 1UL) effectiveFps = 1UL;
  unsigned long delayMs = 1000UL / effectiveFps;
  return (delayMs < 10UL) ? 10UL : delayMs;
}

void updateBattery() {
#if !ENABLE_BAT
  batOk = false;
  batteryVoltage = 0.0f;
  batteryPercent = 0;
  return;
#else
  static unsigned long lastBatMs = 0;
  if (lastBatMs != 0 && millis() - lastBatMs < 2000) return;
  lastBatMs = millis();

  uint32_t mvSum = 0;
  for (int i = 0; i < 8; i++) {
    mvSum += analogReadMilliVolts(BAT_ADC_PIN);
  }
  float v = (mvSum / 8.0f / 1000.0f) * BAT_DIVIDER;
  batteryVoltage = (batteryVoltage < 1.0f) ? v : (batteryVoltage * 0.7f + v * 0.3f);

  if (batteryVoltage < 2.0f) {
    batOk = false;
    batteryPercent = 0;
    return;
  }

  batOk = true;
  int pct = (int)((batteryVoltage - 9.60f) / (12.60f - 9.60f) * 100.0f);
  batteryPercent = constrain(pct, 0, 100);
#endif
}

String sanitizeFaceName(String raw) {
  raw.trim();
  if (raw.endsWith(".face")) raw.remove(raw.length() - 5);
  String clean = "";
  for (size_t i = 0; i < raw.length(); i++) {
    char c = raw[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '-') {
      clean += c;
    } else if (c == ' ') clean += '_';
  }
  if (clean.length() == 0) clean = "face_" + String(millis() % 10000);
  if (clean.length() > 20) clean = clean.substring(0, 20);
  return clean;
}

std::vector<String> getFaceList() {
  std::vector<String> list;
  File dir = LittleFS.open("/faces");
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return list;
  }
  File f = dir.openNextFile();
  while (f) {
    String p = normalizeStoragePath(String(f.name()));
    if (!p.startsWith("/faces/")) p = "/faces/" + p.substring(p.lastIndexOf('/') + 1);
    if (!f.isDirectory() && p.endsWith(".face")) list.push_back(p);
    f.close();
    f = dir.openNextFile();
  }
  dir.close();
  std::sort(list.begin(), list.end());
  return list;
}

void activateFace(const String &path, bool save = true) {
  isLivePreview = false;
  isBooping = false;
  boopConsecutiveHits = 0;
  stopCurrentPlayback();
  if (loadFaceFromFile(path)) {
    protoEmotion = 0;
    if (isSleep) {
      setSleepState(false);
    }
    isPaused = false;
    if (save && path != BOOP_FACE_PATH) {
      prefs.putString("lastFace", path);
      prefs.putBool("lastWasFace", true);
    }
    drawStandbyFace();
    updateOledHUD(true);
  }
}

void playNextItem(int dir = 1) {
  isBooping = false;
  boopConsecutiveHits = 0;
  if (cycleTargetMode == 0) {
    std::vector<String> allFaces = getFaceList();
    std::vector<String> faces;
    for (const String &f : allFaces) {
      if (f != BOOP_FACE_PATH) faces.push_back(f);
    }
    if (faces.empty()) faces = allFaces;
    if (faces.empty()) return;

    int idx = 0;
    for (size_t i = 0; i < faces.size(); i++) {
      if (faces[i] == currentFacePath) { idx = (int)i; break; }
    }
    int nextIdx = (idx + dir + (int)faces.size()) % (int)faces.size();
    activateFace(faces[nextIdx], true);
  } else if (cycleTargetMode == 1) {
    std::vector<String> anims = getAnimationList();
    if (anims.empty()) return;
    String curAnim = getActiveAnimationPath();
    int idx = -1;
    for (size_t i = 0; i < anims.size(); i++) {
      if (anims[i] == curAnim) { idx = (int)i; break; }
    }
    int nextIdx = (idx + dir + (int)anims.size()) % (int)anims.size();
    prefs.putBool("lastWasFace", false);
    loadAndPlayAnimation(anims[nextIdx], true);
  } else {
    std::vector<String> allFaces = getFaceList();
    std::vector<String> items;
    for (const String &f : allFaces) {
      if (f != BOOP_FACE_PATH) items.push_back(f);
    }
    std::vector<String> anims = getAnimationList();
    items.insert(items.end(), anims.begin(), anims.end());
    if (items.empty()) return;
    String cur = isAnimationPlaying() ? getActiveAnimationPath() : currentFacePath;
    int idx = 0;
    for (size_t i = 0; i < items.size(); i++) {
      if (items[i] == cur) { idx = (int)i; break; }
    }
    int nextIdx = (idx + dir + (int)items.size()) % (int)items.size();
    if (items[nextIdx].startsWith("/faces/")) {
      activateFace(items[nextIdx], true);
    } else {
      prefs.putBool("lastWasFace", false);
      loadAndPlayAnimation(items[nextIdx], true);
    }
  }
}

void rebuildColorLUT() {
  float gammaVal = gammaTenths / 10.0f;
  float rScale = gainR / 100.0f;
  float gScale = gainG / 100.0f;
  float bScale = gainB / 100.0f;

  for (int i = 0; i < 256; i++) {
    float norm = i / 255.0f;
    float corrected = powf(norm, gammaVal) * 255.0f;
    lutR[i] = (uint8_t)constrain((int)(corrected * rScale + 0.5f), 0, 255);
    lutG[i] = (uint8_t)constrain((int)(corrected * gScale + 0.5f), 0, 255);
    lutB[i] = (uint8_t)constrain((int)(corrected * bScale + 0.5f), 0, 255);
  }
}

void resetCanvasState() {
  memset(frameCanvas, 0, sizeof(frameCanvas));
  memset(oledLumaBuf, 0, sizeof(oledLumaBuf));
}

void clearBothDisplays() {
  if (dma_display && hub75Ok) dma_display->clearScreen();
  resetCanvasState();
}

String sanitizeFolderName(String raw) {
  raw.trim();
  String clean = "";
  for (size_t i = 0; i < raw.length(); i++) {
    char c = raw[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '-') {
      clean += c;
    } else if (c == ' ') {
      clean += '_';
    }
  }
  if (clean.length() > 22) clean = clean.substring(0, 22);
  return clean;
}

String sanitizeJpegFrameFilename(String raw) {
  raw.trim();
  int slashIdx = max(raw.lastIndexOf('/'), raw.lastIndexOf('\\'));
  if (slashIdx >= 0) raw = raw.substring(slashIdx + 1);

  String lower = raw;
  lower.toLowerCase();
  String extension;
  if (lower.endsWith(".jpeg")) {
    extension = ".jpeg";
    raw.remove(raw.length() - 5);
  } else if (lower.endsWith(".jpg")) {
    extension = ".jpg";
    raw.remove(raw.length() - 4);
  } else {
    return "";
  }

  String clean = "";
  for (size_t i = 0; i < raw.length(); i++) {
    char c = raw[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
      clean += c;
    }
  }
  if (clean.length() == 0) return "";
  if (clean.length() > 32) clean = clean.substring(0, 32);
  return clean + extension;
}

bool isJpegFramePath(String path) {
  path.toLowerCase();
  return path.endsWith(".jpg") || path.endsWith(".jpeg");
}

bool isFrameSequencePath(const String &path) {
  return path.startsWith("/frames/") && path.length() > 8;
}

String normalizeStoragePath(String path) {
  if (!path.startsWith("/")) path = "/" + path;
  while (path.length() > 1 && path.endsWith("/")) {
    path.remove(path.length() - 1);
  }
  return path;
}

String makeChildStoragePath(const String &folderPath, String entryName) {
  String path = normalizeStoragePath(entryName);
  if (path.indexOf('/', 1) < 0) path = folderPath + path;
  return path;
}

String hexColorString(uint32_t col) {
  char buf[8];
  snprintf(buf, sizeof(buf), "#%06X", (unsigned int)(col & 0xFFFFFF));
  return String(buf);
}

void initMicrophone() {
#if !ENABLE_MIC
  micOk = false;
  return;
#else
  micI2S.setPins(MIC_SCK, MIC_WS, -1, MIC_SD);
  if (micI2S.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT)) {
    micOk = true;
  } else {
    micOk = false;
  }
#endif
}

uint16_t readRawMicAmplitude() {
  if (!micOk) return 0;
  size_t avail = micI2S.available();
  if (avail < sizeof(int32_t) * 16) return 0;

  int32_t samples[128];
  size_t toRead = (avail < sizeof(samples)) ? avail : sizeof(samples);
  size_t bytesRead = micI2S.readBytes((char *)samples, toRead);
  int count = bytesRead / sizeof(int32_t);
  if (count < 8) return 0;

  int64_t mean = 0;
  for (int i = 0; i < count; i++) {
    mean += (samples[i] >> 14);
  }
  mean /= count;

  uint64_t sumAbs = 0;
  for (int i = 0; i < count; i++) {
    int32_t v = (samples[i] >> 14) - (int32_t)mean;
    sumAbs += (v < 0) ? -v : v;
  }
  return (uint16_t)(sumAbs / count);
}

void updateMicrophone() {
  if (!micOk || !micEnabled) {
    micSmoothLevel = 0.0f;
    return;
  }

  uint16_t amp = readRawMicAmplitude();
  float effective = (amp > micNoiseFloor) ? (float)(amp - micNoiseFloor) : 0.0f;
  float target = (effective * (micSensitivity / 100.0f)) / 14.0f;
  if (target > 100.0f) target = 100.0f;

  if (target > micSmoothLevel) {
    micSmoothLevel = micSmoothLevel * 0.45f + target * 0.55f;
  } else {
    micSmoothLevel = micSmoothLevel * 0.78f + target * 0.22f;
  }
}

void calibrateMicNoise() {
  if (!micOk) return;
  uint32_t acc = 0;
  int valid = 0;
  for (int i = 0; i < 25; i++) {
    uint16_t a = readRawMicAmplitude();
    if (a > 0) {
      acc += a;
      valid++;
    }
    delay(15);
  }
  if (valid > 0) {
    micNoiseFloor = (uint16_t)((acc / valid) * 1.25f) + 25;
    prefs.putUShort("micNoise", micNoiseFloor);
  }
}

void renderCanvasToDisplays(bool canvasTest) {
  (void)canvasTest;
  const bool doFlip = flipX;
  const bool doMono = monoHub75;
  const bool doInv = invertColors;
  const bool hasHub = (dma_display && hub75Ok);

  for (int y = 0; y < PANEL_RES_Y; y++) {
    for (int x = 0; x < PANEL_WIDTH; x++) {
      int16_t srcX = doFlip ? (PANEL_WIDTH - 1 - x) : x;
      uint16_t rawCol = frameCanvas[srcX][y];

      uint8_t r8 = ((rawCol >> 11) & 0x1F);
      r8 = (r8 << 3) | (r8 >> 2);
      uint8_t g8 = ((rawCol >> 5) & 0x3F);
      g8 = (g8 << 2) | (g8 >> 4);
      uint8_t b8 = (rawCol & 0x1F);
      b8 = (b8 << 3) | (b8 >> 2);

      uint8_t luma = (uint8_t)((r8 * 77 + g8 * 150 + b8 * 29) >> 8);

      if (doMono) {
        r8 = g8 = b8 = luma;
      }
      if (doInv) {
        r8 = 255 - r8;
        g8 = 255 - g8;
        b8 = 255 - b8;
        luma = 255 - luma;
      }

      oledLumaBuf[x][y] = luma;

      if (hasHub) {
        uint16_t finalCol = dma_display->color565(lutR[r8], lutG[g8], lutB[b8]);
        dma_display->drawPixel(x, y, finalCol);
        dma_display->drawPixel(PANEL_RES_X - 1 - x, y, finalCol);
      }
    }
  }
}

void drawHub75RowTest() {
  if (!dma_display || !hub75Ok) return;
  for (int y = 0; y < PANEL_RES_Y; y++) {
    uint8_t red = (uint8_t)(y * 255 / (PANEL_RES_Y - 1));
    uint16_t rowColor = dma_display->color565(red, 255 - red, 0);
    for (int x = 0; x < PANEL_RES_X; x++) {
      dma_display->drawPixel(x, y, rowColor);
    }
  }
}

void applyOledBrightness(uint8_t newBri, bool save = true) {
  oledBrightness = newBri;
  if (oledOk) {
    if (oledBrightness == 0) {
      oled.ssd1306_command(SSD1306_DISPLAYOFF);
    } else {
      oled.ssd1306_command(SSD1306_DISPLAYON);
      oled.ssd1306_command(SSD1306_SETCONTRAST);
      oled.ssd1306_command(oledBrightness);
    }
  }
  if (save) {
    prefs.putUChar("oledBri", oledBrightness);
  }
}

void updateOledHUD(bool force) {
  if (!oledOk || oledBrightness == 0) return;
  unsigned long now = millis();
  if (!force && (now - lastOledUpdate < 70)) return;
  lastOledUpdate = now;

  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);

  oled.setCursor(0, 1);
  oled.print("PROTOGEN HUD");
  if (cachedTotalAnimations > 0) {
    char cntBuf[26];
    snprintf(cntBuf, sizeof(cntBuf), "[%d/%d]", cachedAnimationIndex, cachedTotalAnimations);
    int16_t xPos = 128 - (int16_t)strlen(cntBuf) * 6;
    oled.setCursor(xPos, 1);
    oled.print(cntBuf);
  }
  oled.drawLine(0, 10, 127, 10, SSD1306_WHITE);

  oled.drawRect(1, 12, 66, 34, SSD1306_WHITE);
  if (!isSleep) {
    bool isAnim = isAnimationPlaying();
    for (int y = 0; y < PANEL_RES_Y; y++) {
      const uint8_t *dithRow = bayer4x4[y & 3];
      for (int x = 0; x < PANEL_WIDTH; x++) {
        uint8_t luma = oledLumaBuf[x][y];
        bool isWhite = false;
        if (luma >= oledThreshold) {
          isWhite = oledDither ? (luma > dithRow[x & 3]) : true;
        } else if (!isAnim && luma > 10) {
          isWhite = true;
        }
        if (isWhite) {
          oled.drawPixel(2 + x, 13 + y, SSD1306_WHITE);
        }
      }
    }
  } else {
    oled.setCursor(19, 25);
    oled.print("SLEEP");
  }

  String activeAnim = getActiveAnimationPath();
  String faceName = "STANDBY";
  if (isSleep) {
    faceName = "SLEEP";
  } else if (isBooping) {
    faceName = "BOOP!";
  } else if (isAnimationPlaying() && activeAnim.length() > 1) {
    if (isFrameSequencePath(activeAnim)) {
      faceName = activeAnim.substring(String(FRAME_SEQUENCE_ROOT).length() + 1);
    } else {
      faceName = activeAnim.substring(activeAnim.lastIndexOf('/') + 1);
      if (faceName.endsWith(".gif") || faceName.endsWith(".GIF")) {
        faceName.remove(faceName.length() - 4);
      }
    }
  } else if (currentFacePath.length() > 1) {
    faceName = currentFacePath.substring(currentFacePath.lastIndexOf('/') + 1);
    if (faceName.endsWith(".face")) faceName.remove(faceName.length() - 5);
  }
  if (faceName.length() > 9) faceName = faceName.substring(0, 9);

  oled.setCursor(70, 13);
  oled.print(faceName);

  int visorPct = hub75Ok ? map(brightness, 0, 255, 0, 100) : 0;
  int oledPct = map(oledBrightness, 0, 255, 0, 100);
  oled.setCursor(70, 22);
  if (hub75Ok) oled.printf("VIS:%d%%", visorPct);
  else oled.print("VIS:OFF");

  oled.setCursor(70, 30);
  oled.printf("HUD:%d%%", oledPct);

  oled.setCursor(70, 38);
  oled.print("MIC:");
  oled.drawRect(95, 38, 32, 7, SSD1306_WHITE);
  if (micOk && micEnabled) {
    int barW = map((int)micSmoothLevel, 0, 100, 0, 30);
    if (barW > 0) oled.fillRect(96, 39, barW, 5, SSD1306_WHITE);
  } else {
    oled.drawLine(96, 44, 125, 39, SSD1306_WHITE);
  }

  oled.drawLine(0, 48, 127, 48, SSD1306_WHITE);

  oled.drawRect(0, 52, 16, 8, SSD1306_WHITE);
  oled.fillRect(16, 54, 2, 4, SSD1306_WHITE);
  oled.setCursor(21, 52);
  if (batOk) {
    int fillW = map(batteryPercent, 0, 100, 0, 12);
    if (fillW > 0) oled.fillRect(2, 54, fillW, 4, SSD1306_WHITE);
    oled.printf("%d%% %.1fV", batteryPercent, batteryVoltage);
  } else {
    oled.print("NO BAT");
  }

  const char* modeStr = "MANUAL";
  char autoBuf[12];
  char fpsBuf[12];
  if (isSleep) {
    modeStr = "SLEEP";
  } else if (isPaused) {
    modeStr = "PAUSED";
  } else if (autoCycleSec > 0) {
    snprintf(autoBuf, sizeof(autoBuf), "AUTO:%ds", autoCycleSec);
    modeStr = autoBuf;
  } else if (frameSequencePlaying) {
    snprintf(fpsBuf, sizeof(fpsBuf), "%uFPS", (unsigned)jpegBaseFps);
    modeStr = fpsBuf;
  } else if (isGifPlaying()) {
    modeStr = "GIF";
  } else if (micEnabled && micOk) {
    modeStr = "MIC:ON";
  } else if (flipX) {
    modeStr = "FLIP:ON";
  }
  int16_t modeX = 128 - (int16_t)strlen(modeStr) * 6;
  oled.setCursor(modeX, 52);
  oled.print(modeStr);

  oled.display();
}

int32_t readJpegFile(JPEGFILE *file, uint8_t *buffer, int32_t length) {
  return ((File *)file->fHandle)->read(buffer, length);
}

int32_t seekJpegFile(JPEGFILE *file, int32_t position) {
  return ((File *)file->fHandle)->seek(position);
}

void closeJpegFile(void *handle) {
  ((File *)handle)->close();
}

int drawJpegBlock(JPEGDRAW *block) {
  if (!block || !block->pPixels || block->iWidth <= 0 || block->iHeight <= 0) return 0;
  int width = block->iWidthUsed > 0 ? block->iWidthUsed : block->iWidth;
  for (int y = 0; y < block->iHeight; y++) {
    int canvasY = block->y + y;
    if (canvasY < 0 || canvasY >= PANEL_RES_Y) continue;
    for (int x = 0; x < width; x++) {
      int canvasX = block->x + x;
      if (canvasX >= 0 && canvasX < PANEL_WIDTH) {
        frameCanvas[canvasX][canvasY] = block->pPixels[y * block->iWidth + x];
      }
    }
  }
  return 1;
}

bool decodeJpegFrame(const String &path) {
  if (jpegFrameFile) jpegFrameFile.close();
  jpegFrameFile = LittleFS.open(path, "r");
  if (!jpegFrameFile || jpegFrameFile.isDirectory()) {
    if (jpegFrameFile) jpegFrameFile.close();
    return false;
  }

  size_t frameSize = jpegFrameFile.size();
  if (frameSize == 0 || frameSize > MAX_JPEG_FRAME_SIZE) {
    jpegFrameFile.close();
    return false;
  }

  if (!jpegDecoder.open(&jpegFrameFile, (int32_t)frameSize,
                        closeJpegFile, readJpegFile, seekJpegFile, drawJpegBlock)) {
    jpegDecoder.close();
    return false;
  }

  if (jpegDecoder.getJPEGType() != JPEG_MODE_BASELINE ||
      jpegDecoder.getWidth() != PANEL_WIDTH ||
      jpegDecoder.getHeight() != PANEL_RES_Y) {
    jpegDecoder.close();
    return false;
  }

  jpegDecoder.setPixelType(RGB565_LITTLE_ENDIAN);
  memset(frameCanvas, 0, sizeof(frameCanvas));
  bool decoded = jpegDecoder.decode(0, 0, 0) != 0;
  jpegDecoder.close();
  return decoded;
}

void drawStandbyFace() {
  if (isSleep) {
    clearBothDisplays();
    return;
  }
  renderVectorProtogenFace();
  renderCanvasToDisplays(false);
}

bool isAnimationPlaying() {
  return frameSequencePlaying || isGifPlaying();
}

String getActiveAnimationPath() {
  if (frameSequencePlaying) return currentAnimationPath;
  if (isGifPlaying()) return getCurrentGifPath();
  return "";
}

void stopCurrentPlayback() {
  stopGifPlayback();
  frameSequencePlaying = false;
  currentSequenceFrames.clear();
  currentSequenceFrameIndex = -1;
  currentAnimationPath = "";
}

std::vector<String> getJpegFrames(const String &sequencePath) {
  std::vector<String> frames;
  File directory = LittleFS.open(sequencePath, "r");
  if (!directory || !directory.isDirectory()) {
    if (directory) directory.close();
    return frames;
  }

  File entry = directory.openNextFile();
  while (entry) {
    String path = makeChildStoragePath(sequencePath, String(entry.name()));
    if (!entry.isDirectory() && isJpegFramePath(path)) {
      frames.push_back(path);
    }
    entry.close();
    entry = directory.openNextFile();
  }
  directory.close();
  std::sort(frames.begin(), frames.end());
  return frames;
}

std::vector<String> getFrameSequenceList() {
  std::vector<String> list;
  File root = LittleFS.open(FRAME_SEQUENCE_ROOT, "r");
  if (!root || !root.isDirectory()) {
    if (root) root.close();
    return list;
  }

  File entry = root.openNextFile();
  while (entry) {
    String path = normalizeStoragePath(String(entry.name()));
    bool isDirectory = entry.isDirectory();
    entry.close();
    if (isDirectory) {
      if (!path.startsWith("/frames/")) path = makeChildStoragePath(FRAME_SEQUENCE_ROOT, path);
      String name = path.substring(path.lastIndexOf('/') + 1);
      if (!name.startsWith(".upload_") && !getJpegFrames(path).empty()) {
        list.push_back(path);
      }
    }
    entry = root.openNextFile();
  }
  root.close();
  std::sort(list.begin(), list.end());
  return list;
}

std::vector<String> getAnimationList() {
  std::vector<String> list = getFrameSequenceList();
  std::vector<String> gifs = getGifList();
  list.insert(list.end(), gifs.begin(), gifs.end());
  std::sort(list.begin(), list.end());
  return list;
}

int refreshAnimationCounter() {
  std::vector<String> list = getAnimationList();
  String cur = getActiveAnimationPath();
  cachedTotalAnimations = (int)list.size();
  cachedAnimationIndex = 0;
  for (size_t i = 0; i < list.size(); i++) {
    if (list[i] == cur) {
      cachedAnimationIndex = (int)i + 1;
      break;
    }
  }
  return cachedTotalAnimations;
}

bool loadAndPlayFrameSequence(const String &path, bool saveToPrefs = true) {
  std::vector<String> frames = getJpegFrames(path);
  if (frames.empty()) return false;

  stopCurrentPlayback();
  clearBothDisplays();
  if (!decodeJpegFrame(frames[0])) return false;

  currentSequenceFrames = frames;
  currentSequenceFrameIndex = 0;
  frameSequencePlaying = true;
  currentAnimationPath = path;
  lastFrameTime = millis();
  lastCycleTime = millis();
  renderCanvasToDisplays(false);
  if (saveToPrefs) {
    prefs.putString("lastAnimation", path);
    prefs.putBool("lastWasFace", false);
  }
  refreshAnimationCounter();
  updateOledHUD(true);
  return true;
}

bool loadAndPlayAnimation(const String &path, bool saveToPrefs) {
  if (isFrameSequencePath(path)) return loadAndPlayFrameSequence(path, saveToPrefs);
  if (isGifPath(path)) return loadAndPlayGif(path, saveToPrefs);
  return false;
}

void applyBrightness(uint8_t newBri, bool save) {
  brightness = constrain(newBri, 5, 255);
  if (dma_display && hub75Ok) {
    dma_display->setBrightness8(brightness);
  }
  if (save) {
    prefs.putUChar("bri", brightness);
  }
  updateOledHUD(true);
}

void configureButtonPin() {
  if (sensorHighMode) {
    pinMode(BTN_PIN, INPUT_PULLDOWN);
  } else {
    pinMode(BTN_PIN, INPUT_PULLUP);
  }
}

void handleRoot() {
  size_t totalKB = LittleFS.totalBytes() / 1024;
  size_t usedKB = LittleFS.usedBytes() / 1024;
  size_t freeKB = (totalKB > usedKB) ? (totalKB - usedKB) : 0;
  std::vector<String> jpegList = getFrameSequenceList();
  std::vector<String> gifList = getGifList();
  const std::vector<String> &gifFolders = getIsolatedGifFolders();
  bool hasBoopFace = LittleFS.exists(BOOP_FACE_PATH);

  String html = "<!DOCTYPE html><html lang='ru'><head><meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  html += "<title>Protogen Visor</title><style>";
  html += "body{font-family:sans-serif;background:#0f172a;color:#f1f5f9;max-width:500px;margin:16px auto;padding:0 14px;}";
  html += "h2{color:#38bdf8;margin:8px 0 14px;} .card{background:#1e293b;padding:14px;border-radius:12px;margin-bottom:14px;}";
  html += ".lbl{display:flex;justify-content:space-between;align-items:center;font-size:14px;margin-bottom:6px;color:#cbd5e1;}";
  html += "input[type=range]{width:100%;accent-color:#38bdf8;margin:4px 0 10px;}";
  html += "input[type=color]{width:56px;height:34px;padding:2px;border:1px solid #334155;border-radius:8px;background:#0f172a;cursor:pointer;}";
  html += "input[type=text]{width:100%;box-sizing:border-box;background:#0f172a;color:#f1f5f9;border:1px solid #334155;padding:9px 10px;border-radius:8px;margin:6px 0;font-size:14px;}";
  html += ".grid{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-top:8px;}";
  html += "button,a.btn,select{background:#0284c7;color:#fff;border:none;padding:9px 10px;border-radius:8px;text-decoration:none;font-size:13px;cursor:pointer;text-align:center;}";
  html += "button.sec,a.sec{background:#334155;} button.on{background:#059669;} button.warn{background:#d97706;}";
  html += "a.del{background:#dc2626;padding:7px 10px;} a.ren{background:#475569;padding:7px 10px;}";
  html += ".acts{display:flex;gap:5px;align-items:center;}";
  html += ".row{display:flex;justify-content:space-between;align-items:center;padding:8px 0;border-bottom:1px solid #334155;gap:8px;}";
  html += ".fname{word-break:break-all;font-size:14px;} .active{color:#34d399;font-weight:bold;} .meta{font-size:12px;color:#94a3b8;margin-top:6px;}";
  html += "select{width:100%;background:#334155;text-align:left;} input[type=file]{width:100%;margin:8px 0;color:#cbd5e1;}";
  html += ".pbox{background:#020617;border:1px solid #334155;border-radius:8px;padding:8px;margin-top:8px;display:none;}";
  html += ".pstage{width:100%;max-width:256px;aspect-ratio:2/1;display:block;margin:0 auto;image-rendering:pixelated;border:1px solid #38bdf8;border-radius:4px;background:#000;}";
  html += ".pstrip{display:flex;gap:4px;overflow-x:auto;margin-top:8px;padding-bottom:4px;}";
  html += ".pthumb{width:48px;height:24px;object-fit:fill;image-rendering:pixelated;border:1px solid #334155;border-radius:3px;cursor:pointer;flex:0 0 auto;background:#000;}";
  html += ".pthumb.cur{border-color:#38bdf8;box-shadow:0 0 0 1px #38bdf8;}";
  html += "</style></head><body><div style='display:flex;justify-content:space-between;align-items:center;'>";
  html += "<h2>Protogen Visor</h2>";
  if (batOk) {
    html += "<b style='color:#34d399;font-size:15px;'>🔋 " + String(batteryPercent) + "% (" + String(batteryVoltage, 2) + " В)</b></div>";
  } else {
    html += "<span style='color:#94a3b8;font-size:13px;'>🔋 Нет данных АКБ</span></div>";
  }

  html += "<div class='card'>";
  html += "<div class='lbl'><span>👃 Дальномер VL53L0X (Буп-сенсор)</span><b>" + String(tofOk ? ("ОК (" + String(lastTofMm) + " мм)") : "Не подключен") + "</b></div>";
  html += "<div class='grid' style='margin-bottom:10px;'>";
  html += "<button class='" + String(boopEnabled ? "on" : "sec") + "' onclick=\"cmd('boop')\">" + String(boopEnabled ? "👋 Буп: ВКЛ" : "🚫 Буп: ВЫКЛ") + "</button>";
  html += "<a class='btn sec' href='/editor'>🎨 Нарисовать boop</a>";
  html += "</div>";
  html += "<div class='lbl'><span>Дистанция срабатывания</span><b id='boopDistVal'>" + String(boopDistMm / 10.0f, 1) + " см (" + String(boopDistMm) + " мм)</b></div>";
  html += "<input type='range' min='20' max='200' step='5' value='" + String(boopDistMm) + "' oninput=\"setVal('boopdist',this.value,'boopDistVal',(this.value/10).toFixed(1)+' см ('+this.value+' мм)')\">";
  html += "<div class='lbl'><span>Удержание эмоции после бупа</span><b id='boopHoldVal'>" + String(boopHoldMs / 1000.0f, 1) + " сек</b></div>";
  html += "<input type='range' min='300' max='5000' step='100' value='" + String(boopHoldMs) + "' oninput=\"setVal('boophold',this.value,'boopHoldVal',(this.value/1000).toFixed(1)+' сек')\">";
  html += "<div class='meta'>Рисунок: <b>/faces/boop.face</b> — " + String(hasBoopFace ? "<span style='color:#34d399'>найден ✔</span>" : "<span style='color:#fbbf24'>не создан (сохрани лицо с именем boop)</span>") + " • Сон XSHUT на GPIO " + String(VL53_XSHUT_PIN) + "</div></div>";

  html += "<div class='card'>";
  html += "<div class='lbl'><span>Реакция лица на голос (INMP441)</span><b>" + String(micOk ? "Микрофон ОК" : "Нет микрофона") + "</b></div>";
  html += "<div class='grid' style='margin-bottom:12px;'>";
  html += "<button class='" + String(micEnabled ? "on" : "sec") + "' onclick=\"cmd('mic')\">" + String(micEnabled ? "🎙 Микрофон: ВКЛ" : "🔇 Микрофон: ВЫКЛ") + "</button>";
  html += "<button class='sec' onclick=\"cmd('calmic')\">🎛 Калибровать шум</button>";
  html += "</div>";
  html += "<div class='lbl'><span>Чувствительность голоса</span><b id='micVal'>" + String(micSensitivity) + "%</b></div>";
  html += "<input type='range' min='20' max='250' step='5' value='" + String(micSensitivity) + "' oninput=\"setVal('micsens',this.value,'micVal',this.value+'%')\">";
  html += "<div class='meta'>Порог тишины: " + String(micNoiseFloor) + " • OLED: " + String(oledOk ? "ОК" : "нет") + " • HUB75: " + String(hub75Ok ? "ОК" : "нет") + "</div></div>";

  html += "<div class='card'><div style='display:flex;justify-content:space-between;align-items:center;'>";
  html += "<b>😀 Лица (пиксель-арт 64×32)</b><a class='btn' style='background:#059669' href='/editor'>🎨 Рисовать лицо</a></div>";

  html += "<div class='lbl' style='margin-top:12px'><span>Цвет лиц</span>";
  html += "<div style='display:flex;align-items:center;gap:8px;'>";
  html += "<b id='faceColHex'>" + hexColorString(standbyFaceColor) + "</b>";
  html += "<input id='faceColPick' type='color' value='" + hexColorString(standbyFaceColor) + "' oninput=\"setFaceColor(this.value)\">";
  html += "</div></div>";

  html += "<div class='grid' style='grid-template-columns:repeat(4,1fr);margin-bottom:8px;'>";
  html += "<button class='sec' onclick=\"setFaceColor('#00E6FF')\">Голубой</button>";
  html += "<button class='sec' onclick=\"setFaceColor('#FF9E7D')\">Персик</button>";
  html += "<button class='sec' onclick=\"setFaceColor('#C084FC')\">Сирень</button>";
  html += "<button class='sec' onclick=\"setFaceColor('#34D399')\">Мята</button></div>";

  html += "<div class='lbl' style='margin-top:10px'><span>Что листать кнопкой и пультом ESP32-C3:</span></div>";
  html += "<select onchange=\"fetch('/api?cyclemode='+this.value)\">";
  html += "<option value='0'" + String(cycleTargetMode == 0 ? " selected" : "") + ">Только нарисованные лица</option>";
  html += "<option value='1'" + String(cycleTargetMode == 1 ? " selected" : "") + ">Только анимации (JPEG + GIF)</option>";
  html += "<option value='2'" + String(cycleTargetMode == 2 ? " selected" : "") + ">Всё вместе (лица + анимации)</option>";
  html += "</select>";

  std::vector<String> faces = getFaceList();
  for (const String &fp : faces) {
    String fn = fp.substring(7); fn.remove(fn.length() - 5);
    bool isCurFace = (!isAnimationPlaying() && fp == currentFacePath);
    html += "<div class='row'><span class='fname " + String(isCurFace ? "active" : "") + "'>" + fn + (fn == "boop" ? " 👃" : "") + "</span><div class='acts'>";
    html += "<button onclick=\"cmd('setface=" + fn + "')\">Вкл</button>";
    if (fn != "classic") html += "<a class='btn del' href='/facedel?name=" + fn + "'>✕</a>";
    html += "</div></div>";
  }
  html += "</div>";

  html += "<div class='card'>";
  html += "<div class='lbl'><span>Гамма-коррекция матриц</span><b id='gamVal'>" + String(gammaTenths / 10.0f, 1) + "</b></div>";
  html += "<input id='gamRange' type='range' min='10' max='28' step='1' value='" + String(gammaTenths) + "' oninput=\"setVal('gamma',this.value,'gamVal',(this.value/10).toFixed(1))\">";

  html += "<div class='lbl'><span>Баланс красного (R)</span><b id='grVal'>" + String(gainR) + "%</b></div>";
  html += "<input id='grRange' type='range' min='30' max='100' value='" + String(gainR) + "' oninput=\"setVal('gr',this.value,'grVal',this.value+'%')\">";

  html += "<div class='lbl'><span>Баланс зелёного (G)</span><b id='ggVal'>" + String(gainG) + "%</b></div>";
  html += "<input id='ggRange' type='range' min='30' max='100' value='" + String(gainG) + "' oninput=\"setVal('gg',this.value,'ggVal',this.value+'%')\">";

  html += "<div class='lbl'><span>Баланс синего (B)</span><b id='gbVal'>" + String(gainB) + "%</b></div>";
  html += "<input id='gbRange' type='range' min='30' max='100' value='" + String(gainB) + "' oninput=\"setVal('gb',this.value,'gbVal',this.value+'%')\">";

  html += "<button class='sec' style='width:100%' onclick=\"cmd('resetcol')\">Сбросить цвет (Гамма 2.2 / RGB 100%)</button>";
  html += "</div>";

  html += "<div class='card'>";
  html += "<div class='lbl'><span>Яркость матриц (HUB75)</span><b id='briVal'>" + String(brightness) + " / 255</b></div>";
  html += "<input id='briRange' type='range' min='5' max='255' value='" + String(brightness) + "' oninput=\"setVal('bri',this.value,'briVal',this.value+' / 255')\">";
  html += "<div class='grid' style='grid-template-columns:repeat(4,1fr);margin-bottom:14px;'>";
  html += "<button class='sec' onclick='setBri(30)'>Ночь</button>";
  html += "<button class='sec' onclick='setBri(80)'>Норма</button>";
  html += "<button class='sec' onclick='setBri(150)'>Ярко</button>";
  html += "<button class='sec' onclick='setBri(220)'>Макс</button></div>";

  html += "<div class='lbl'><span>Яркость OLED 128×64 (Ч/Б HUD)</span><b id='oledVal'>" + String(oledBrightness == 0 ? "Выкл" : String(oledBrightness) + " / 255") + "</b></div>";
  html += "<input id='oledRange' type='range' min='0' max='255' value='" + String(oledBrightness) + "' oninput=\"setVal('oled',this.value,'oledVal',this.value==0?'Выкл':this.value+' / 255')\">";
  html += "<div class='grid' style='grid-template-columns:repeat(4,1fr);margin-bottom:12px;'>";
  html += "<button class='sec' onclick='setOled(0)'>Выкл</button>";
  html += "<button class='sec' onclick='setOled(15)'>Мин</button>";
  html += "<button class='sec' onclick='setOled(120)'>Средне</button>";
  html += "<button class='sec' onclick='setOled(255)'>Макс</button></div>";

  html += "<div class='lbl'><span>Порог Ч/Б для превью OLED</span><b id='thrVal'>" + String(oledThreshold) + "</b></div>";
  html += "<input id='thrRange' type='range' min='10' max='220' value='" + String(oledThreshold) + "' oninput=\"setVal('thresh',this.value,'thrVal',this.value)\">";
  html += "<div class='grid' style='margin-bottom:14px;'>";
  html += "<button class='" + String(!oledDither ? "on" : "sec") + "' onclick=\"cmd('dither0')\">OLED: Чёткий Ч/Б</button>";
  html += "<button class='" + String(oledDither ? "on" : "sec") + "' onclick=\"cmd('dither1')\">OLED: Полутона</button>";
  html += "</div>";

  html += "<div class='lbl'><span>Базовый FPS JPEG-анимации:</span></div>";
  html += "<select id='fpsSelect' onchange=\"setFps(this.value)\">";
  int fpsOpts[] = {5, 10, 15, 24};
  for (int i = 0; i < 4; i++) {
    html += "<option value='" + String(fpsOpts[i]) + "'" + String(jpegBaseFps == fpsOpts[i] ? " selected" : "") + ">" + String(fpsOpts[i]) + " FPS</option>";
  }
  html += "</select>";

  html += "<div class='lbl' style='margin-top:10px'><span>Скорость анимаций</span><b id='spdVal'>" + String(animSpeed) + "%</b></div>";
  html += "<input id='spdRange' type='range' min='25' max='250' step='5' value='" + String(animSpeed) + "' oninput=\"setVal('speed',this.value,'spdVal',this.value+'%')\">";

  html += "<div class='grid'>";
  html += "<button class='" + String(isPaused ? "warn" : "sec") + "' onclick=\"cmd('pause')\">" + String(isPaused ? "▶ Продолжить" : "⏸ Пауза") + "</button>";
  html += "<button class='sec' onclick=\"cmd('next')\">⏭ След. элемент</button>";
  html += "<button class='" + String(flipX ? "on" : "sec") + "' onclick=\"cmd('flip')\">⇄ Отразить X</button>";
  html += "<button class='" + String(invertColors ? "on" : "sec") + "' onclick=\"cmd('invert')\">◑ Инверсия</button>";
  html += "<button class='" + String(monoHub75 ? "on" : "sec") + "' onclick=\"cmd('mono')\">◐ Монохром (Ч/Б)</button>";
  html += "<button class='" + String(isSleep ? "warn" : "sec") + "' onclick=\"cmd('sleep')\">" + String(isSleep ? "☀ Вкл экран" : "🌙 Сон (Выкл)") + "</button>";
  html += "<button class='" + String(hub75RowTest ? "warn" : "sec") + "' onclick=\"cmd('rowtest')\">" + String(hub75RowTest ? "⏹ Остановить тест строк" : "🧪 Тест строк HUB75") + "</button>";
  html += "<button class='" + String(hub75CanvasTest ? "warn" : "sec") + "' onclick=\"cmd('canvastest')\">" + String(hub75CanvasTest ? "⏹ Остановить тест рендера" : "🧪 Тест canvas/рендера") + "</button>";
  html += "</div></div>";

  html += "<div class='card'>";
  html += "<div class='lbl'><span>Автосмена эмоций (слайд-шоу):</span></div>";
  html += "<select onchange=\"fetch('/api?cycle='+this.value)\">";
  int opts[] = {0, 10, 30, 60, 180};
  const char* labels[] = {"Выключено", "Каждые 10 секунд", "Каждые 30 секунд", "Раз в 1 минуту", "Раз в 3 минуты"};
  for (int i = 0; i < 5; i++) {
    html += "<option value='" + String(opts[i]) + "'" + String(autoCycleSec == opts[i] ? " selected" : "") + ">" + String(labels[i]) + "</option>";
  }
  html += "</select>";

  html += "<div class='lbl' style='margin-top:12px;'><span>Тип входа на GPIO 1:</span></div>";
  html += "<select onchange=\"fetch('/api?sensor='+this.value)\">";
  html += "<option value='0'" + String(!sensorHighMode ? " selected" : "") + ">Обычная кнопка (на GND)</option>";
  html += "<option value='1'" + String(sensorHighMode ? " selected" : "") + ">Сенсор касания TTP223 (сигнал 3.3В)</option>";
  html += "</select>";

  html += "<div class='lbl' style='margin-top:12px;'><span>Короткое нажатие на GPIO 1:</span></div>";
  html += "<select onchange=\"fetch('/api?btnsleep='+this.value)\">";
  html += "<option value='1'" + String(btnSleepMode ? " selected" : "") + ">Сон / Пробуждение (гасит визор и дальномер)</option>";
  html += "<option value='0'" + String(!btnSleepMode ? " selected" : "") + ">Следующий элемент (выход из сна если спит)</option>";
  html += "</select></div>";

  html += "<div class='card'><b>Загрузить покадровую JPEG-анимацию</b>";
  html += "<form id='jpegForm' method='POST' action='/frameupload' enctype='multipart/form-data' onsubmit=\"return submitJpegForm(this)\">";
  html += "<input id='sequenceName' type='text' maxlength='22' placeholder='Имя анимации латиницей (например: blink)' required>";
  html += "<input id='jpegFiles' type='file' name='frames' accept='.jpg,.jpeg,image/jpeg' multiple required onchange='onJpegFilesSelected(this)'>";
  html += "<div id='jpegCount' class='meta'>Кадров выбрано: 0 (макс. 300)</div>";
  html += "<div id='jpegWarn' class='meta' style='color:#fbbf24;'></div>";
  html += "<div id='jpegPreviewBox' class='pbox'>";
  html += "<img id='jpegPreviewStage' class='pstage' alt='Предпросмотр кадра'>";
  html += "<div id='jpegPreviewInfo' class='meta' style='text-align:center;'>Кадр 0 / 0</div>";
  html += "<div class='grid' style='margin-top:6px;'>";
  html += "<button type='button' id='jpegPlayBtn' class='sec' onclick='togglePreviewPlay()'>▶ Предпросмотр</button>";
  html += "<button type='button' class='sec' onclick='stepPreviewFrame(1)'>⏭ След. кадр</button>";
  html += "</div>";
  html += "<div id='jpegStrip' class='pstrip'></div></div>";
  html += "<button id='jpegSubmitBtn' type='submit' style='width:100%;margin-top:8px;'>Загрузить все кадры</button></form>";
  html += "<div class='meta'>Формат каждого кадра: baseline JPEG 64×32 (не progressive), до 128 КБ на кадр. Имена вида 0001.jpg, 0002.jpg… сортируются по алфавиту.</div></div>";

  html += "<div class='card'><b>JPEG-анимации (/frames):</b>";
  if (jpegList.empty()) {
    html += "<p class='meta'>Пока нет загруженных JPEG-анимаций.</p>";
  } else {
    for (const String &name : jpegList) {
      bool isCur = (frameSequencePlaying && name == currentAnimationPath);
      int slash = name.lastIndexOf('/');
      String shortName = (slash >= 0) ? name.substring(slash + 1) : name;
      String details = String(getJpegFrames(name).size()) + " кадров";
      html += "<div class='row'><span class='fname " + String(isCur ? "active" : "") + "'>";
      html += shortName + " (" + details + ")</span><div class='acts'>";
      html += "<a class='btn' href='/play?name=" + name + "'>Вкл</a>";
      html += "<a class='btn ren' href='#' onclick=\"renFile('" + name + "','" + shortName + "');return false;\">✎</a>";
      html += "<a class='btn del' href='/delete?name=" + name + "'>✕</a></div></div>";
    }
  }
  html += "</div>";

  html += "<div class='card'><b>🎞 GIF-анимации (изолированный модуль /gifs)</b>";
  html += "<form method='POST' action='/gifupload' enctype='multipart/form-data' onsubmit=\"this.action='/gifupload?cname='+encodeURIComponent(document.getElementById('gifName').value)+'&amp;folder='+encodeURIComponent(document.getElementById('gifFolder').value)\">";
  html += "<input id='gifName' type='text' maxlength='22' placeholder='Имя GIF латиницей (необязательно, напр. wave)'>";
  html += "<input id='gifFolder' type='text' maxlength='22' list='gifFoldersList' placeholder='Папка в памяти (по умолчанию: gifs)'>";
  html += "<datalist id='gifFoldersList'>";
  for (const String &fld : gifFolders) {
    html += "<option value='" + fld + "'>";
  }
  html += "</datalist>";
  html += "<input type='file' name='gif' accept='.gif,image/gif' required>";
  html += "<button type='submit' style='width:100%'>Загрузить GIF</button></form>";

  if (gifList.empty()) {
    html += "<p class='meta'>Пока нет загруженных GIF-файлов.</p>";
  } else {
    for (const String &gp : gifList) {
      bool isCurGif = (isGifPlaying() && gp == getCurrentGifPath());
      int slash = gp.lastIndexOf('/');
      String shortGif = (slash >= 0) ? gp.substring(slash + 1) : gp;
      String folderLbl = (slash > 0) ? gp.substring(1, slash) : "root";
      String baseGif = shortGif;
      if (baseGif.endsWith(".gif") || baseGif.endsWith(".GIF")) {
        baseGif.remove(baseGif.length() - 4);
      }
      File gf = LittleFS.open(gp, "r");
      size_t gsz = gf ? gf.size() : 0;
      if (gf) gf.close();
      html += "<div class='row'><span class='fname " + String(isCurGif ? "active" : "") + "'>";
      html += "[" + folderLbl + "] " + shortGif + " (" + String(gsz / 1024) + " КБ)</span><div class='acts'>";
      html += "<a class='btn' href='/play?name=" + gp + "'>Вкл</a>";
      html += "<a class='btn ren' href='#' onclick=\"renGif('" + gp + "','" + baseGif + "');return false;\">✎</a>";
      html += "<a class='btn del' href='/gifdelete?name=" + gp + "'>✕</a></div></div>";
    }
  }
  html += "<div class='meta'>Память Flash: свободно " + String(freeKB / 1024.0, 1) + " МБ из " + String(totalKB / 1024.0, 1) + " МБ</div></div>";

  html += "<script>";
  html += "let tmr, colTmr; function setVal(k,v,id,txt){document.getElementById(id).innerText=txt;clearTimeout(tmr);tmr=setTimeout(()=>fetch('/api?'+k+'='+v),50);}";
  html += "function setFaceColor(hex){const norm=hex.toUpperCase();const p=document.getElementById('faceColPick');const l=document.getElementById('faceColHex');if(p)p.value=norm;if(l)l.innerText=norm;clearTimeout(colTmr);colTmr=setTimeout(()=>fetch('/api?facecol='+encodeURIComponent(norm.replace('#',''))),50);}";
  html += "function setFps(v){fetch('/api?fps='+v).then(()=>location.reload());}";
  html += "function setBri(v){setVal('bri',v,'briVal',v+' / 255');document.getElementById('briRange').value=v;}";
  html += "function setOled(v){setVal('oled',v,'oledVal',v==0?'Выкл':v+' / 255');document.getElementById('oledRange').value=v;}";
  html += "function cmd(c){fetch('/api?'+c+'=1').then(()=>location.reload());}";
  html += "function renFile(oldP,cur){let n=prompt('Новое имя JPEG-анимации (латиницей):',cur);if(n&&n.trim()){location.href='/rename?old='+encodeURIComponent(oldP)+'&new='+encodeURIComponent(n.trim());}}";
  html += "function renGif(oldP,cur){let n=prompt('Новое имя GIF (латиницей):',cur);if(n&&n.trim()){location.href='/gifrename?old='+encodeURIComponent(oldP)+'&new='+encodeURIComponent(n.trim());}}";
  html += "let pItems=[],pUrls=[],pIdx=0,pTimer=null,pPlaying=false;";
  html += "function stopPreviewPlay(){pPlaying=false;if(pTimer){clearInterval(pTimer);pTimer=null;}const b=document.getElementById('jpegPlayBtn');if(b)b.innerText='▶ Предпросмотр';}";
  html += "function clearPreviewUrls(){for(const u of pUrls)URL.revokeObjectURL(u);pUrls=[];}";
  html += "function showPreviewFrame(i){if(!pItems.length)return;pIdx=(i+pItems.length)%pItems.length;const it=pItems[pIdx];document.getElementById('jpegPreviewStage').src=it.url;document.getElementById('jpegPreviewInfo').innerText='Кадр '+(pIdx+1)+' / '+pItems.length+' — '+it.name+' ('+it.w+'×'+it.h+')';const thumbs=document.querySelectorAll('.pthumb');thumbs.forEach((el,k)=>el.classList.toggle('cur',k===pIdx));if(thumbs[pIdx])thumbs[pIdx].scrollIntoView({block:'nearest',inline:'center'});}";
  html += "function stepPreviewFrame(d){stopPreviewPlay();showPreviewFrame(pIdx+d);}";
  html += "function togglePreviewPlay(){if(!pItems.length)return;if(pPlaying){stopPreviewPlay();return;}pPlaying=true;document.getElementById('jpegPlayBtn').innerText='⏸ Стоп';const fps=parseInt(document.getElementById('fpsSelect').value||'10',10);const spd=parseInt(document.getElementById('spdRange').value||'100',10);const ms=Math.max(20,Math.round(1000/Math.max(1,fps*spd/100)));pTimer=setInterval(()=>showPreviewFrame(pIdx+1),ms);}";
  html += "async function onJpegFilesSelected(inp){stopPreviewPlay();clearPreviewUrls();pItems=[];pIdx=0;const files=inp.files?Array.from(inp.files):[];const cntEl=document.getElementById('jpegCount');const warnEl=document.getElementById('jpegWarn');const boxEl=document.getElementById('jpegPreviewBox');const stripEl=document.getElementById('jpegStrip');cntEl.innerText='Кадров выбрано: '+files.length+' (макс. 300)';cntEl.style.color=files.length>300?'#f87171':'#94a3b8';warnEl.innerText='';stripEl.innerHTML='';if(!files.length){boxEl.style.display='none';return;}files.sort((a,b)=>a.name.localeCompare(b.name));boxEl.style.display='block';let badSize=0,bigKb=0;for(let k=0;k<files.length;k++){const f=files[k];const url=URL.createObjectURL(f);pUrls.push(url);if(f.size>131072)bigKb++;const img=new Image();await new Promise(res=>{img.onload=res;img.onerror=res;img.src=url;});const w=img.naturalWidth||0,h=img.naturalHeight||0;if(w!==64||h!==32)badSize++;pItems.push({name:f.name,url,w,h});const th=document.createElement('img');th.src=url;th.className='pthumb'+(k===0?' cur':'');th.title=f.name+' ('+w+'×'+h+')';th.onclick=()=>{stopPreviewPlay();showPreviewFrame(k);};stripEl.appendChild(th);}let warns=[];if(badSize>0)warns.push('Не 64×32: '+badSize+' кадр.');if(bigKb>0)warns.push('Больше 128 КБ: '+bigKb+' кадр.');warnEl.innerText=warns.join(' • ');showPreviewFrame(0);}";
  html += "function submitJpegForm(frm){const n=document.getElementById('sequenceName').value.trim();const f=document.getElementById('jpegFiles').files;if(!n){alert('Введите имя анимации!');return false;}if(!f||f.length===0){alert('Выберите JPEG-кадры!');return false;}if(f.length>300){alert('Максимум 300 кадров за раз!');return false;}stopPreviewPlay();const btn=document.getElementById('jpegSubmitBtn');btn.disabled=true;btn.innerText='Загрузка и проверка кадров...';frm.action='/frameupload?sequence='+encodeURIComponent(n);return true;}";
  html += "</script></body></html>";

  server.send(200, "text/html", html);
}

void handleApi() {
  bool needRedraw = false;
  if (server.hasArg("boop")) {
    boopEnabled = !boopEnabled;
    prefs.putBool("boopEn", boopEnabled);
    if (!boopEnabled && isBooping) restoreFromBoop();
  }
  if (server.hasArg("boopdist")) {
    boopDistMm = (uint16_t)constrain(server.arg("boopdist").toInt(), 20, 200);
    prefs.putUShort("boopDist", boopDistMm);
  }
  if (server.hasArg("boophold")) {
    boopHoldMs = (uint16_t)constrain(server.arg("boophold").toInt(), 300, 5000);
    prefs.putUShort("boopHold", boopHoldMs);
  }
  if (server.hasArg("btnsleep")) {
    btnSleepMode = (server.arg("btnsleep").toInt() == 1);
    prefs.putBool("btnSleep", btnSleepMode);
  }

  if (server.hasArg("cyclemode")) {
    cycleTargetMode = (uint8_t)constrain(server.arg("cyclemode").toInt(), 0, 2);
    prefs.putUChar("cycleMode", cycleTargetMode);
  }
  if (server.hasArg("prev")) {
    setSleepState(false);
    isPaused = false;
    playNextItem(-1);
  }
  if (server.hasArg("setface")) {
    activateFace("/faces/" + sanitizeFaceName(server.arg("setface")) + ".face", true);
  }

  if (server.hasArg("emo"))  { protoEmotion = (uint8_t)constrain(server.arg("emo").toInt(), 0, 6); needRedraw = true; }
  if (server.hasArg("glow")) { protoGlow = !protoGlow; needRedraw = true; }
  if (server.hasArg("look")) { protoLookAround = !protoLookAround; needRedraw = true; }
  if (server.hasArg("showface")) {
    if (hub75RowTest || hub75CanvasTest) {
      server.send(409, "text/plain", "Exit display test before showing the standby face");
      return;
    }
    isBooping = false;
    stopCurrentPlayback();
    currentAnimationPath = "";
    prefs.putString("lastAnimation", "");
    prefs.putString("lastGif", "");
    prefs.putBool("lastWasFace", true);
    isPaused = false;
    setSleepState(false);
    refreshAnimationCounter();
    drawStandbyFace();
    updateOledHUD(true);
    server.send(200, "text/plain", "OK");
    return;
  }

  if (server.hasArg("canvastest")) {
    if (!dma_display || !hub75Ok) {
      server.send(409, "text/plain", "HUB75 matrix is not active");
      return;
    }
    if (hub75RowTest) {
      server.send(409, "text/plain", "Exit HUB75 row test before starting canvas test");
      return;
    }
    if (!hub75CanvasTest) {
      wasSleepBeforeCanvasTest = isSleep;
      setSleepState(false);
      hub75CanvasTest = true;
      memcpy(canvasTestBackup, frameCanvas, sizeof(frameCanvas));
      for (int y = 0; y < PANEL_RES_Y; y++) {
        uint8_t red = (uint8_t)(y * 255 / (PANEL_RES_Y - 1));
        uint16_t rowColor = dma_display->color565(red, 255 - red, 0);
        for (int x = 0; x < PANEL_WIDTH; x++) {
          frameCanvas[x][y] = rowColor;
        }
      }
      renderCanvasToDisplays(true);
    } else {
      hub75CanvasTest = false;
      memcpy(frameCanvas, canvasTestBackup, sizeof(frameCanvas));
      setSleepState(wasSleepBeforeCanvasTest);
      if (!isSleep) {
        if (isAnimationPlaying()) renderCanvasToDisplays(false);
        else drawStandbyFace();
      }
    }
    updateOledHUD(true);
    server.send(200, "text/plain", "OK");
    return;
  }

  if (server.hasArg("rowtest")) {
    if (!dma_display || !hub75Ok) {
      server.send(409, "text/plain", "HUB75 matrix is not active");
      return;
    }
    if (hub75CanvasTest) {
      server.send(409, "text/plain", "Exit canvas test before starting HUB75 row test");
      return;
    }
    if (!hub75RowTest) {
      wasSleepBeforeRowTest = isSleep;
      setSleepState(false);
      hub75RowTest = true;
      drawHub75RowTest();
    } else {
      hub75RowTest = false;
      setSleepState(wasSleepBeforeRowTest);
      if (!isSleep) {
        if (isAnimationPlaying()) renderCanvasToDisplays(false);
        else drawStandbyFace();
      }
    }
    updateOledHUD(true);
    server.send(200, "text/plain", "OK");
    return;
  }

  if (hub75RowTest || hub75CanvasTest) {
    server.send(409, "text/plain", "Exit display test before changing settings");
    return;
  }

  if (server.hasArg("facestyle")) {
    standbyFaceStyle = (uint8_t)constrain(server.arg("facestyle").toInt(), 0, 2);
    prefs.putUChar("faceStyle", standbyFaceStyle);
    needRedraw = true;
  }
  if (server.hasArg("facecol")) {
    standbyFaceColor = (uint32_t)strtoul(server.arg("facecol").c_str(), nullptr, 16) & 0xFFFFFF;
    mouthColorHex = standbyFaceColor;
    prefs.putUInt("faceColor", standbyFaceColor);
    prefs.putUInt("mCol", mouthColorHex);
    needRedraw = true;
  }

  if (server.hasArg("mic")) {
    micEnabled = !micEnabled;
    prefs.putBool("micEn", micEnabled);
    needRedraw = true;
    updateOledHUD(true);
  }
  if (server.hasArg("malways")) {
    mouthAlwaysOn = !mouthAlwaysOn;
    prefs.putBool("mAlways", mouthAlwaysOn);
    needRedraw = true;
  }
  if (server.hasArg("calmic")) {
    calibrateMicNoise();
  }
  if (server.hasArg("micsens")) {
    micSensitivity = (uint8_t)constrain(server.arg("micsens").toInt(), 20, 250);
    prefs.putUChar("micSens", micSensitivity);
  }
  if (server.hasArg("mcol")) {
    mouthColorHex = (uint32_t)strtoul(server.arg("mcol").c_str(), nullptr, 16) & 0xFFFFFF;
    prefs.putUInt("mCol", mouthColorHex);
    needRedraw = true;
  }
  if (server.hasArg("my")) {
    mouthPosY = (uint8_t)constrain(server.arg("my").toInt(), 18, 29);
    prefs.putUChar("mPosY", mouthPosY);
    needRedraw = true;
  }
  if (server.hasArg("mw")) {
    mouthWidth = (uint8_t)constrain(server.arg("mw").toInt(), 12, 56);
    prefs.putUChar("mWidth", mouthWidth);
    needRedraw = true;
  }
  if (server.hasArg("gamma")) {
    gammaTenths = (uint8_t)constrain(server.arg("gamma").toInt(), 10, 28);
    prefs.putUChar("gamma", gammaTenths);
    rebuildColorLUT();
    needRedraw = true;
  }
  if (server.hasArg("gr")) {
    gainR = (uint8_t)constrain(server.arg("gr").toInt(), 30, 100);
    prefs.putUChar("gainR", gainR);
    rebuildColorLUT();
    needRedraw = true;
  }
  if (server.hasArg("gg")) {
    gainG = (uint8_t)constrain(server.arg("gg").toInt(), 30, 100);
    prefs.putUChar("gainG", gainG);
    rebuildColorLUT();
    needRedraw = true;
  }
  if (server.hasArg("gb")) {
    gainB = (uint8_t)constrain(server.arg("gb").toInt(), 30, 100);
    prefs.putUChar("gainB", gainB);
    rebuildColorLUT();
    needRedraw = true;
  }
  if (server.hasArg("resetcol")) {
    gammaTenths = 22;
    gainR = 100;
    gainG = 100;
    gainB = 100;
    prefs.putUChar("gamma", gammaTenths);
    prefs.putUChar("gainR", gainR);
    prefs.putUChar("gainG", gainG);
    prefs.putUChar("gainB", gainB);
    rebuildColorLUT();
    needRedraw = true;
  }
  if (server.hasArg("bri")) {
    applyBrightness((uint8_t)server.arg("bri").toInt(), true);
  }
  if (server.hasArg("oled")) {
    uint8_t v = (uint8_t)constrain(server.arg("oled").toInt(), 0, 255);
    applyOledBrightness(v, true);
    if (v > 0) updateOledHUD(true);
  }
  if (server.hasArg("thresh")) {
    oledThreshold = (uint8_t)constrain(server.arg("thresh").toInt(), 10, 220);
    prefs.putUChar("oledThr", oledThreshold);
    updateOledHUD(true);
  }
  if (server.hasArg("dither0")) {
    oledDither = false;
    prefs.putBool("oledDith", false);
    updateOledHUD(true);
  }
  if (server.hasArg("dither1")) {
    oledDither = true;
    prefs.putBool("oledDith", true);
    updateOledHUD(true);
  }
  if (server.hasArg("fps")) {
    jpegBaseFps = sanitizeJpegFps(server.arg("fps").toInt());
    prefs.putUChar("jpegFps", jpegBaseFps);
    lastFrameTime = millis();
    updateOledHUD(true);
  }
  if (server.hasArg("speed")) {
    animSpeed = constrain(server.arg("speed").toInt(), 25, 250);
    prefs.putUShort("speed", animSpeed);
    updateOledHUD(true);
  }
  if (server.hasArg("cycle")) {
    autoCycleSec = server.arg("cycle").toInt();
    lastCycleTime = millis();
    prefs.putUShort("cycle", autoCycleSec);
    updateOledHUD(true);
  }
  if (server.hasArg("sensor")) {
    sensorHighMode = (server.arg("sensor").toInt() == 1);
    prefs.putBool("sensor", sensorHighMode);
    configureButtonPin();
  }
  if (server.hasArg("pause")) {
    isPaused = !isPaused;
    updateOledHUD(true);
  }
  if (server.hasArg("flip")) {
    flipX = !flipX;
    prefs.putBool("flipX", flipX);
    needRedraw = true;
    updateOledHUD(true);
  }
  if (server.hasArg("invert")) {
    invertColors = !invertColors;
    prefs.putBool("inv", invertColors);
    needRedraw = true;
    updateOledHUD(true);
  }
  if (server.hasArg("mono")) {
    monoHub75 = !monoHub75;
    prefs.putBool("mono", monoHub75);
    needRedraw = true;
    updateOledHUD(true);
  }
  if (server.hasArg("sleep")) {
    setSleepState(!isSleep);
  }
  if (server.hasArg("next")) {
    setSleepState(false);
    isPaused = false;
    playNextItem(1);
  }

  if (needRedraw && !isSleep) {
    if (isAnimationPlaying()) renderCanvasToDisplays(false);
    else drawStandbyFace();
  }
  server.send(200, "text/plain", "OK");
}

void handleGifUpload() {
  HTTPUpload &upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    stopCurrentPlayback();
    if (gifUploadFile) gifUploadFile.close();
    String cname = server.hasArg("cname") ? server.arg("cname") : "";
    cname.trim();
    String safeName = sanitizeGifFilename(cname.length() > 0 ? cname : upload.filename);
    String folder = sanitizeGifFolder(server.hasArg("folder") ? server.arg("folder") : "gifs");
    if (folder.length() == 0) folder = "gifs";
    String folderPath = "/" + folder;
    if (!LittleFS.exists(folderPath)) LittleFS.mkdir(folderPath.c_str());
    gifUploadedPath = folderPath + safeName;
    gifUploadFile = LittleFS.open(gifUploadedPath, "w");
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (gifUploadFile) gifUploadFile.write(upload.buf, upload.currentSize);
  } else if (upload.status == UPLOAD_FILE_END) {
    if (gifUploadFile) {
      gifUploadFile.close();
      setSleepState(false);
      isPaused = false;
      loadAndPlayGif(gifUploadedPath, true);
    }
  }
}

void handleGifRename() {
  if (server.hasArg("old") && server.hasArg("new")) {
    renameIsolatedGif(server.arg("old"), server.arg("new"));
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleGifDelete() {
  if (server.hasArg("name")) {
    deleteIsolatedGif(server.arg("name"));
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void failFrameUpload(const String &message) {
  frameUploadFailed = true;
  if (frameUploadError.length() == 0) frameUploadError = message;
  if (frameUploadFile) frameUploadFile.close();
}

bool removeFlatFrameDirectory(const String &path) {
  File directory = LittleFS.open(path, "r");
  if (!directory || !directory.isDirectory()) {
    if (directory) directory.close();
    return false;
  }

  bool removedAll = true;
  File entry = directory.openNextFile();
  while (entry) {
    String childPath = makeChildStoragePath(path, String(entry.name()));
    bool childIsDirectory = entry.isDirectory();
    entry.close();
    if (childIsDirectory || !LittleFS.remove(childPath)) removedAll = false;
    entry = directory.openNextFile();
  }
  directory.close();
  return removedAll && LittleFS.rmdir(path);
}

void cleanupStaleFrameUploads() {
  File root = LittleFS.open(FRAME_SEQUENCE_ROOT, "r");
  if (!root || !root.isDirectory()) {
    if (root) root.close();
    return;
  }

  File entry = root.openNextFile();
  while (entry) {
    String path = normalizeStoragePath(String(entry.name()));
    bool isDirectory = entry.isDirectory();
    entry.close();
    String name = path.substring(path.lastIndexOf('/') + 1);
    if (isDirectory && name.startsWith(".upload_")) {
      removeFlatFrameDirectory(path);
    }
    entry = root.openNextFile();
  }
  root.close();
}

void beginFrameSequenceUpload() {
  frameUploadActive = true;
  frameUploadFailed = false;
  frameUploadCreatedStaging = false;
  frameUploadTargetPath = "";
  frameUploadStagingPath = "";
  frameUploadError = "";
  frameUploadNames.clear();

  String sequenceName = sanitizeFolderName(server.arg("sequence"));
  if (sequenceName.length() == 0) {
    failFrameUpload("Укажи имя анимации латиницей, цифрами, '_' или '-'.");
    return;
  }

  if (!LittleFS.exists(FRAME_SEQUENCE_ROOT) && !LittleFS.mkdir(FRAME_SEQUENCE_ROOT)) {
    failFrameUpload("Не удалось создать каталог /frames.");
    return;
  }

  frameUploadTargetPath = String(FRAME_SEQUENCE_ROOT) + "/" + sequenceName;
  if (LittleFS.exists(frameUploadTargetPath)) {
    failFrameUpload("Анимация с таким именем уже существует.");
    return;
  }

  frameUploadStagingPath = String(FRAME_SEQUENCE_ROOT) + "/.upload_" + String(micros());
  if (!LittleFS.mkdir(frameUploadStagingPath.c_str())) {
    failFrameUpload("Не удалось создать временную папку загрузки.");
    return;
  }
  frameUploadCreatedStaging = true;
}

void handleFrameSequenceUpload() {
  HTTPUpload &upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    if (!frameUploadActive) beginFrameSequenceUpload();
    if (frameUploadFailed) return;

    String frameName = sanitizeJpegFrameFilename(upload.filename);
    if (frameName.length() == 0) {
      failFrameUpload("Принимаются только файлы .jpg и .jpeg.");
      return;
    }
    if (frameUploadNames.size() >= MAX_SEQUENCE_FRAMES) {
      failFrameUpload("Максимум 300 кадров в одной анимации.");
      return;
    }
    if (std::find(frameUploadNames.begin(), frameUploadNames.end(), frameName) != frameUploadNames.end()) {
      failFrameUpload("Имена кадров должны быть уникальными.");
      return;
    }

    uploadedFilePath = frameUploadStagingPath + "/" + frameName;
    frameUploadFile = LittleFS.open(uploadedFilePath, "w");
    if (!frameUploadFile) {
      failFrameUpload("Не удалось создать файл кадра.");
      return;
    }
    frameUploadNames.push_back(frameName);
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (!frameUploadFailed && frameUploadFile) {
      size_t written = frameUploadFile.write(upload.buf, upload.currentSize);
      if (written != upload.currentSize || frameUploadFile.size() > MAX_JPEG_FRAME_SIZE) {
        failFrameUpload("Ошибка записи кадра или превышен лимит 128 КБ.");
      }
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (frameUploadFile) {
      frameUploadFile.flush();
      size_t savedSize = frameUploadFile.size();
      frameUploadFile.close();
      if (!frameUploadFailed && (savedSize == 0 || savedSize > MAX_JPEG_FRAME_SIZE)) {
        failFrameUpload("Кадр пустой или превышает лимит 128 КБ.");
      }
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    failFrameUpload("Загрузка кадров прервана.");
    if (frameUploadCreatedStaging) removeFlatFrameDirectory(frameUploadStagingPath);
    frameUploadActive = false;
    frameUploadFailed = false;
    frameUploadCreatedStaging = false;
    frameUploadTargetPath = "";
    frameUploadStagingPath = "";
    frameUploadError = "";
    frameUploadNames.clear();
  }
}

void finishFrameSequenceUpload() {
  if (frameUploadFile) frameUploadFile.close();
  if (!frameUploadActive && frameUploadError.length() == 0) {
    server.send(400, "text/plain", "JPEG-кадры не получены.");
    return;
  }

  String error = frameUploadError;
  if (!frameUploadFailed && frameUploadNames.empty()) {
    error = "Выбери хотя бы один JPEG-кадр.";
  }

  if (error.length() == 0 && LittleFS.exists(frameUploadTargetPath)) {
    error = "Анимация с таким именем уже существует.";
  }

  std::vector<String> frames;
  if (error.length() == 0) {
    frames = getJpegFrames(frameUploadStagingPath);
    if (frames.size() != frameUploadNames.size()) {
      error = "Последовательность кадров загружена не полностью.";
    }
  }

  if (error.length() == 0) {
    for (const String &framePath : frames) {
      if (!decodeJpegFrame(framePath)) {
        error = "Некорректный кадр. Нужен baseline JPEG 64×32.";
        break;
      }
    }
  }

  if (error.length() == 0 && !LittleFS.rename(frameUploadStagingPath, frameUploadTargetPath)) {
    error = "Не удалось переместить анимацию в /frames.";
  }

  String targetPath = frameUploadTargetPath;
  String stagingPath = frameUploadStagingPath;
  bool cleanupStaging = frameUploadCreatedStaging && error.length() > 0;
  frameUploadActive = false;
  frameUploadFailed = false;
  frameUploadCreatedStaging = false;
  frameUploadTargetPath = "";
  frameUploadStagingPath = "";
  frameUploadError = "";
  frameUploadNames.clear();

  if (cleanupStaging) removeFlatFrameDirectory(stagingPath);
  if (error.length() > 0) {
    server.send(400, "text/plain", error);
    return;
  }

  setSleepState(false);
  isPaused = false;
  prefs.putBool("lastWasFace", false);
  if (!loadAndPlayFrameSequence(targetPath, true)) {
    server.send(500, "text/plain", "Не удалось запустить JPEG-анимацию.");
    return;
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleRename() {
  if (server.hasArg("old") && server.hasArg("new")) {
    String oldPath = normalizeStoragePath(server.arg("old"));
    if (isFrameSequencePath(oldPath)) {
      std::vector<String> sequences = getFrameSequenceList();
      String safeName = sanitizeFolderName(server.arg("new"));
      String newPath = String(FRAME_SEQUENCE_ROOT) + "/" + safeName;
      bool oldIsSequence = std::find(sequences.begin(), sequences.end(), oldPath) != sequences.end();
      if (oldIsSequence && safeName.length() > 0 && oldPath != newPath && !LittleFS.exists(newPath)) {
        bool wasCurrent = (frameSequencePlaying && oldPath == currentAnimationPath);
        if (wasCurrent) stopCurrentPlayback();
        if (LittleFS.rename(oldPath, newPath)) {
          if (prefs.getString("lastAnimation", "") == oldPath) {
            prefs.putString("lastAnimation", newPath);
          }
          if (wasCurrent) loadAndPlayFrameSequence(newPath, true);
          else refreshAnimationCounter();
        } else if (wasCurrent) {
          loadAndPlayFrameSequence(oldPath, true);
        }
      }
    }
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void handlePlay() {
  if (server.hasArg("name")) {
    setSleepState(false);
    isPaused = false;
    prefs.putBool("lastWasFace", false);
    loadAndPlayAnimation(server.arg("name"), true);
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleDelete() {
  if (server.hasArg("name")) {
    String target = normalizeStoragePath(server.arg("name"));
    bool wasCurrent = (frameSequencePlaying && target == currentAnimationPath);
    if (isFrameSequencePath(target)) {
      std::vector<String> sequences = getFrameSequenceList();
      bool knownSequence = std::find(sequences.begin(), sequences.end(), target) != sequences.end();
      if (!knownSequence) {
        server.send(404, "text/plain", "JPEG sequence not found.");
        return;
      }
      if (wasCurrent) {
        stopCurrentPlayback();
        prefs.putString("lastAnimation", "");
      }
      if (!removeFlatFrameDirectory(target)) {
        server.send(500, "text/plain", "Could not remove JPEG sequence directory.");
        return;
      }
      refreshAnimationCounter();
      if (wasCurrent) {
        prefs.putBool("lastWasFace", true);
        drawStandbyFace();
      }
      updateOledHUD(true);
    }
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleButton() {
  bool active = sensorHighMode ? (digitalRead(BTN_PIN) == HIGH) : (digitalRead(BTN_PIN) == LOW);

  if (active && !btnPrevState) {
    btnPressStart = millis();
    btnLongHandled = false;
  } else if (active && btnPrevState) {
    if (!btnLongHandled && (millis() - btnPressStart >= 1200)) {
      btnLongHandled = true;
      uint8_t nextBri = 30;
      if (brightness < 60) nextBri = 80;
      else if (brightness < 120) nextBri = 140;
      else if (brightness < 180) nextBri = 200;
      applyBrightness(nextBri, true);
    }
  } else if (!active && btnPrevState) {
    unsigned long dur = millis() - btnPressStart;
    if (!btnLongHandled && dur >= 40) {
      if (btnSleepMode) {
        setSleepState(!isSleep);
      } else if (isSleep) {
        setSleepState(false);
      } else {
        isPaused = false;
        playNextItem(1);
      }
    }
  }
  btnPrevState = active;
}

void handleEditor() {
  std::vector<String> faces = getFaceList();
  String curHex = hexColorString(standbyFaceColor);
  String html = "<!DOCTYPE html><html lang='ru'><head><meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width,initial-scale=1,user-scalable=no'>";
  html += "<title>Редактор лиц 64x32</title><style>";
  html += "body{font-family:sans-serif;background:#0f172a;color:#f1f5f9;max-width:740px;margin:10px auto;padding:0 10px;}";
  html += ".top{display:flex;justify-content:space-between;align-items:center;margin-bottom:8px;}";
  html += "canvas{width:100%;aspect-ratio:2/1;background:#020617;border:2px solid #38bdf8;border-radius:8px;touch-action:none;image-rendering:pixelated;cursor:crosshair;}";
  html += ".bar{display:flex;flex-wrap:wrap;gap:6px;margin:10px 0;align-items:center;}";
  html += "button,a.btn,select,input{background:#1e293b;color:#f1f5f9;border:1px solid #334155;padding:8px 11px;border-radius:8px;font-size:13px;text-decoration:none;cursor:pointer;}";
  html += "input[type=color]{width:48px;height:36px;padding:2px;}";
  html += "button.act{background:#0284c7;border-color:#38bdf8;} button.ok{background:#059669;} button.warn{background:#d97706;}";
  html += "</style></head><body>";
  html += "<div class='top'><b>🎨 Редактор эмоций (64×32)</b><a class='btn' href='/'>← На главную</a></div>";
  html += "<canvas id='cv' width='64' height='32'></canvas>";

  html += "<div class='bar'>";
  html += "<button id='tPen' class='act' onclick='setTool(1)'>✏️ Кисть 1px</button>";
  html += "<button id='tBold' onclick='setTool(2)'>🖌 Кисть 2px</button>";
  html += "<button id='tEra' onclick='setTool(0)'>🧽 Ластик</button>";
  html += "<button onclick='shiftGrid(-1,0)'>◀</button><button onclick='shiftGrid(1,0)'>▶</button>";
  html += "<button onclick='shiftGrid(0,-1)'>▲</button><button onclick='shiftGrid(0,1)'>▼</button>";
  html += "<button onclick='mirrorX()'>⇄ Отзеркалить</button>";
  html += "<button class='warn' onclick='clearGrid()'>🗑 Очистить</button>";
  html += "<label style='display:flex;align-items:center;gap:6px;font-size:13px;'>Цвет: <input id='edCol' type='color' value='" + curHex + "' oninput='onEditorColorChange(this.value)'></label>";
  html += "</div>";

  html += "<div class='bar'>";
  html += "<select id='tpl' onchange='loadFace(this.value)'>";
  html += "<option value=''>-- Загрузить лицо как шаблон --</option>";
  for (const String &f : faces) {
    String sn = f.substring(7); sn.remove(sn.length() - 5);
    html += "<option value='" + sn + "'>" + sn + "</option>";
  }
  html += "</select>";
  html += "<label style='display:flex;align-items:center;gap:5px;font-size:13px;'><input type='checkbox' id='live' checked onchange='pushLive()'> Живой вывод на визор</label>";
  html += "</div>";

  html += "<div class='bar'>";
  html += "<input id='fname' type='text' maxlength='20' placeholder='Имя лица латиницей (для бупа: boop)' style='flex:1;'>";
  html += "<button class='ok' onclick='saveFace()'>💾 Сохранить лицо</button>";
  html += "</div>";

  html += "<script>";
  html += "let g=Array.from({length:32},()=>Array(64).fill(0)),tool=1,draw=false,faceColor='" + curHex + "',colSyncTimer=null;";
  html += "const cv=document.getElementById('cv'),ctx=cv.getContext('2d');";
  html += "function render(){ctx.fillStyle='#020617';ctx.fillRect(0,0,64,32);";
  html += "ctx.fillStyle='#1e293b';for(let y=0;y<32;y+=4)for(let x=0;x<64;x+=4)ctx.fillRect(x,y,1,1);";
  html += "ctx.fillStyle=faceColor;";
  html += "for(let y=0;y<32;y++)for(let x=0;x<64;x++)if(g[y][x])ctx.fillRect(x,y,1,1);}";
  html += "function onEditorColorChange(hex){faceColor=hex.toUpperCase();render();clearTimeout(colSyncTimer);colSyncTimer=setTimeout(()=>{fetch('/api?facecol='+encodeURIComponent(faceColor.replace('#',''))).then(()=>{if(document.getElementById('live').checked)pushLive();});},50);}";
  html += "function setTool(t){tool=t;['tPen','tBold','tEra'].forEach((id,i)=>document.getElementById(id).className=(i===(t===1?0:t===2?1:2)?'act':''));}";
  html += "function paint(e){const r=cv.getBoundingClientRect(),cx=(e.touches?e.touches[0].clientX:e.clientX),cy=(e.touches?e.touches[0].clientY:e.clientY);";
  html += "let x=Math.floor((cx-r.left)/r.width*64),y=Math.floor((cy-r.top)/r.height*32);";
  html += "if(x<0||x>=64||y<0||y>=32)return;";
  html += "let v=tool>0?1:0;g[y][x]=v;if(tool===2){if(x+1<64)g[y][x+1]=v;if(y+1<32)g[y+1][x]=v;if(x+1<64&&y+1<32)g[y+1][x+1]=v;}";
  html += "render();}";
  html += "cv.onmousedown=e=>{draw=true;paint(e);};cv.onmousemove=e=>{if(draw)paint(e);};window.onmouseup=()=>{if(draw){draw=false;pushLive();}};";
  html += "cv.ontouchstart=e=>{e.preventDefault();draw=true;paint(e);};cv.ontouchmove=e=>{e.preventDefault();if(draw)paint(e);};cv.ontouchend=()=>{draw=false;pushLive();};";
  html += "function toHex(){let s='';for(let y=0;y<32;y++){let hi=0,lo=0;for(let x=0;x<32;x++)if(g[y][x])hi=(hi|(1<<(31-x)))>>>0;for(let x=32;x<64;x++)if(g[y][x])lo=(lo|(1<<(63-x)))>>>0;s+=hi.toString(16).padStart(8,'0')+lo.toString(16).padStart(8,'0');}return s;}";
  html += "function fromHex(s){for(let y=0;y<32;y++){let hi=parseInt(s.substr(y*16,8),16)>>>0,lo=parseInt(s.substr(y*16+8,8),16)>>>0;for(let x=0;x<32;x++)g[y][x]=(hi&(1<<(31-x)))?1:0;for(let x=32;x<64;x++)g[y][x]=(lo&(1<<(63-x)))?1:0;}render();pushLive();}";
  html += "function pushLive(){if(document.getElementById('live').checked)fetch('/api/facepreview?data='+toHex());}";
  html += "function loadFace(n){if(!n)return;document.getElementById('fname').value=n;fetch('/api/faceget?name='+encodeURIComponent(n)).then(r=>r.text()).then(fromHex);}";
  html += "function saveFace(){let n=document.getElementById('fname').value.trim();if(!n){alert('Введите имя лица!');return;}fetch('/api/facesave?name='+encodeURIComponent(n)+'&data='+toHex()).then(()=>{alert('Сохранено: '+n);location.href='/';});}";
  html += "function clearGrid(){g=Array.from({length:32},()=>Array(64).fill(0));render();pushLive();}";
  html += "function mirrorX(){g=g.map(r=>[...r].reverse());render();pushLive();}";
  html += "function shiftGrid(dx,dy){let ng=Array.from({length:32},()=>Array(64).fill(0));for(let y=0;y<32;y++)for(let x=0;x<64;x++){let nx=(x+dx+64)%64,ny=(y+dy+32)%32;ng[ny][nx]=g[y][x];}g=ng;render();pushLive();}";
  html += "loadFace('classic');";
  html += "</script></body></html>";
  server.send(200, "text/html", html);
}

void parseHexRows64(const String &hexStr, uint64_t outRows[32]) {
  for (int y = 0; y < 32; y++) {
    if ((int)hexStr.length() < (y + 1) * 16) { outRows[y] = 0; continue; }
    uint32_t hi = (uint32_t)strtoul(hexStr.substring(y * 16, y * 16 + 8).c_str(), nullptr, 16);
    uint32_t lo = (uint32_t)strtoul(hexStr.substring(y * 16 + 8, y * 16 + 16).c_str(), nullptr, 16);
    outRows[y] = ((uint64_t)hi << 32) | (uint64_t)lo;
  }
}

void handleFaceGet() {
  String name = sanitizeFaceName(server.arg("name"));
  String path = "/faces/" + name + ".face";
  uint64_t rows[32] = {0};
  File f = LittleFS.open(path, "r");
  if (f && f.size() == sizeof(rows)) {
    f.read((uint8_t*)rows, sizeof(rows));
    f.close();
  }
  char out[513];
  for (int y = 0; y < 32; y++) {
    snprintf(out + y * 16, 17, "%08X%08X",
             (unsigned int)(rows[y] >> 32),
             (unsigned int)(rows[y] & 0xFFFFFFFFULL));
  }
  server.send(200, "text/plain", out);
}

void handleFacePreview() {
  if (!server.hasArg("data")) { server.send(400, "text/plain", "No data"); return; }
  isBooping = false;
  stopCurrentPlayback();
  setSleepState(false);
  isLivePreview = true;
  protoEmotion = 0;
  parseHexRows64(server.arg("data"), customFaceRows);
  customFaceLoaded = true;
  drawStandbyFace();
  server.send(200, "text/plain", "OK");
}

void handleFaceSave() {
  if (!server.hasArg("name") || !server.hasArg("data")) { server.send(400, "text/plain", "Bad args"); return; }
  String name = sanitizeFaceName(server.arg("name"));
  String path = "/faces/" + name + ".face";
  uint64_t rows[32];
  parseHexRows64(server.arg("data"), rows);
  if (!LittleFS.exists("/faces")) LittleFS.mkdir("/faces");
  File f = LittleFS.open(path, "w");
  if (f) {
    f.write((uint8_t*)rows, sizeof(rows));
    f.close();
    if (name == "boop") {
      isLivePreview = false;
      isBooping = false;
      String restorePath = prefs.getString("lastFace", "/faces/classic.face");
      if (!LittleFS.exists(restorePath)) restorePath = "/faces/classic.face";
      activateFace(restorePath, false);
    } else {
      activateFace(path, true);
    }
  }
  server.send(200, "text/plain", "OK");
}

void handleFaceDelete() {
  String name = sanitizeFaceName(server.arg("name"));
  if (name != "classic") {
    String path = "/faces/" + name + ".face";
    if (path == currentFacePath) activateFace("/faces/classic.face", true);
    LittleFS.remove(path);
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleRemoteStatus() {
  String json = "{";
  json += "\"batOk\":" + String(batOk ? "true" : "false") + ",";
  json += "\"bat\":" + String(batteryPercent) + ",";
  json += "\"volt\":" + String(batteryVoltage, 2) + ",";
  json += "\"bri\":" + String(brightness) + ",";
  json += "\"fps\":" + String(jpegBaseFps) + ",";
  json += "\"sleep\":" + String(isSleep ? "true" : "false") + ",";
  json += "\"boop\":" + String(isBooping ? "true" : "false") + ",";
  json += "\"tofOk\":" + String(tofOk ? "true" : "false") + ",";
  json += "\"tofMm\":" + String(lastTofMm) + ",";
  json += "\"oledOk\":" + String(oledOk ? "true" : "false") + ",";
  json += "\"micOk\":" + String(micOk ? "true" : "false") + ",";
  json += "\"hub75Ok\":" + String(hub75Ok ? "true" : "false") + ",";
  json += "\"mode\":" + String(cycleTargetMode) + ",";
  json += "\"isAnim\":" + String(isAnimationPlaying() ? "true" : "false") + ",";
  json += "\"current\":\"" + (isAnimationPlaying() ? getActiveAnimationPath() : currentFacePath) + "\"";
  json += "}";
  server.send(200, "application/json", json);
}

typedef struct __attribute__((packed)) {
  uint32_t magic;
  uint8_t  cmd;
  uint8_t  param;
} RemoteCmdPacket;

typedef struct __attribute__((packed)) {
  uint32_t magic;
  uint8_t  batPercent;
  uint16_t batMillivolt;
  uint8_t  brightness;
  uint8_t  cycleMode;
  uint8_t  flags;
  char     name[22];
} VisorTelemetryPacket;

volatile uint8_t pendingRemoteCmd = 0;
volatile uint8_t pendingRemoteParam = 0;
uint8_t lastRemoteMac[6] = {0};
bool hasRemoteMac = false;

void sendTelemetryToRemote() {
  if (!hasRemoteMac) return;
  VisorTelemetryPacket tel = {};
  tel.magic = 0x50524F54;
  tel.batPercent = batOk ? (uint8_t)batteryPercent : 0;
  tel.batMillivolt = batOk ? (uint16_t)(batteryVoltage * 1000.0f) : 0;
  tel.brightness = brightness;
  tel.cycleMode = cycleTargetMode;
  tel.flags = (isSleep ? 1 : 0) | (isPaused ? 2 : 0) | (isAnimationPlaying() ? 4 : 0);

  String curName = isAnimationPlaying() ? getActiveAnimationPath() : currentFacePath;
  if (isFrameSequencePath(curName)) {
    curName = curName.substring(String(FRAME_SEQUENCE_ROOT).length() + 1);
  } else {
    int slash = curName.lastIndexOf('/');
    if (slash >= 0) curName = curName.substring(slash + 1);
    if (curName.endsWith(".face")) curName.remove(curName.length() - 5);
    else if (curName.endsWith(".gif") || curName.endsWith(".GIF")) curName.remove(curName.length() - 4);
  }
  if (curName.length() >= sizeof(tel.name)) curName = curName.substring(0, sizeof(tel.name) - 1);
  memcpy(tel.name, curName.c_str(), curName.length() + 1);

  esp_now_send(lastRemoteMac, (uint8_t*)&tel, sizeof(tel));
}

void onVisorEspNowRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len != sizeof(RemoteCmdPacket)) return;
  const RemoteCmdPacket *pkt = (const RemoteCmdPacket *)data;
  if (pkt->magic != 0x50524F54) return;

  memcpy(lastRemoteMac, info->src_addr, 6);
  hasRemoteMac = true;
  pendingRemoteCmd = pkt->cmd;
  pendingRemoteParam = pkt->param;
}

void initVisorEspNow() {
  if (esp_now_init() != ESP_OK) return;
  esp_now_register_recv_cb(onVisorEspNowRecv);
}

void processPendingRemoteCmd() {
  if (pendingRemoteCmd == 0) return;
  uint8_t cmd = pendingRemoteCmd;
  uint8_t param = pendingRemoteParam;
  (void)param;
  pendingRemoteCmd = 0;

  if (hasRemoteMac && !esp_now_is_peer_exist(lastRemoteMac)) {
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, lastRemoteMac, 6);
    peer.channel = 1;
    peer.encrypt = false;
    esp_now_add_peer(&peer);
  }

  switch (cmd) {
    case 1:
      setSleepState(false); isPaused = false;
      playNextItem(1);
      break;
    case 2:
      setSleepState(false); isPaused = false;
      playNextItem(-1);
      break;
    case 3:
      cycleTargetMode = (cycleTargetMode + 1) % 3;
      prefs.putUChar("cycleMode", cycleTargetMode);
      updateOledHUD(true);
      break;
    case 4: {
      uint8_t nextBri = 30;
      if (brightness < 60) nextBri = 80;
      else if (brightness < 120) nextBri = 140;
      else if (brightness < 180) nextBri = 200;
      applyBrightness(nextBri, true);
      break;
    }
    case 5:
      setSleepState(!isSleep);
      break;
    case 6:
      isPaused = !isPaused;
      updateOledHUD(true);
      break;
    case 7:
      break;
  }
  sendTelemetryToRemote();
}

void setup() {
  Serial.begin(115200);
  delay(800);
  randomSeed(micros());
  resetCanvasState();

  if (LittleFS.begin(true)) {
    ensureDefaultFaceFile();
    ensureGifStorage();
    if (LittleFS.exists(FRAME_SEQUENCE_ROOT) || LittleFS.mkdir(FRAME_SEQUENCE_ROOT)) {
      cleanupStaleFrameUploads();
    }
  } else {
    ensureDefaultFaceFile();
  }

  prefs.begin("visor", false);
  brightness = prefs.getUChar("bri", 80);
  oledBrightness = prefs.getUChar("oledBri", 120);
  if (oledBrightness == 0) oledBrightness = 120;
  oledThreshold = prefs.getUChar("oledThr", 35);
  oledDither = prefs.getBool("oledDith", false);
  jpegBaseFps = sanitizeJpegFps(prefs.getUChar("jpegFps", 10));
  animSpeed = constrain(prefs.getUShort("speed", 100), 25, 250);
  autoCycleSec = prefs.getUShort("cycle", 0);
  cycleTargetMode = constrain(prefs.getUChar("cycleMode", 0), 0, 2);
  flipX = prefs.getBool("flipX", false);
  invertColors = prefs.getBool("inv", false);
  monoHub75 = prefs.getBool("mono", false);
  sensorHighMode = prefs.getBool("sensor", false);
  btnSleepMode = prefs.getBool("btnSleep", true);
  standbyFaceStyle = constrain(prefs.getUChar("faceStyle", 0), 0, 2);
  standbyFaceColor = prefs.getUInt("faceColor", 0x00E6FF) & 0xFFFFFF;

  boopEnabled = prefs.getBool("boopEn", true);
  boopDistMm = constrain(prefs.getUShort("boopDist", 50), 20, 200);
  boopHoldMs = constrain(prefs.getUShort("boopHold", 1500), 300, 5000);

  gammaTenths = prefs.getUChar("gamma", 22);
  gainR = prefs.getUChar("gainR", 100);
  gainG = prefs.getUChar("gainG", 100);
  gainB = prefs.getUChar("gainB", 100);
  rebuildColorLUT();

  micEnabled = prefs.getBool("micEn", true);
  mouthAlwaysOn = prefs.getBool("mAlways", false);
  micNoiseFloor = prefs.getUShort("micNoise", 120);
  micSensitivity = prefs.getUChar("micSens", 100);
  mouthColorHex = prefs.getUInt("mCol", standbyFaceColor);
  mouthPosY = prefs.getUChar("mPosY", 25);
  mouthWidth = prefs.getUChar("mWidth", 40);

  String savedFace = prefs.getString("lastFace", "/faces/classic.face");
  bool lastWasFace = prefs.getBool("lastWasFace", cycleTargetMode == 0);
  String savedAnimation = prefs.getString("lastAnimation", "");
  String savedGif = prefs.getString("lastGif", "");

  configureButtonPin();
#if ENABLE_BAT
  pinMode(BAT_ADC_PIN, INPUT);
#endif
  updateBattery();

#if ENABLE_OLED || ENABLE_TOF
  Wire.begin(OLED_SDA, OLED_SCL);
  Wire.setClock(100000);
  delay(30);
#endif

#if ENABLE_OLED
  if (i2cAddressResponds(OLED_ADDR)) oledAddress = OLED_ADDR;
  else if (i2cAddressResponds(0x3D)) oledAddress = 0x3D;
  else oledAddress = 0;

  if (oledAddress != 0 && oled.begin(SSD1306_SWITCHCAPVCC, oledAddress)) {
    oledOk = true;
    applyOledBrightness(oledBrightness, false);
  } else {
    oledOk = false;
  }
#else
  oledOk = false;
#endif

  initTofSensor();

#if ENABLE_HUB75
  HUB75_I2S_CFG::i2s_pins _pins = {
    R1_PIN, G1_PIN, B1_PIN,
    R2_PIN, G2_PIN, B2_PIN,
    A_PIN, B_PIN, C_PIN, D_PIN, E_PIN,
    LAT_PIN, OE_PIN, CLK_PIN
  };

  HUB75_I2S_CFG mxconfig(PANEL_WIDTH, PANEL_RES_Y, PANEL_CHAIN, _pins);
  mxconfig.i2sspeed = HUB75_I2S_CFG::HZ_20M;
  mxconfig.latch_blanking = 8;
  mxconfig.driver = HUB75_I2S_CFG::FM6124;

  const int hubPins[] = {
    R1_PIN, G1_PIN, B1_PIN, R2_PIN, G2_PIN, B2_PIN,
    A_PIN, B_PIN, C_PIN, D_PIN, CLK_PIN, LAT_PIN, OE_PIN
  };
  for (int p : hubPins) {
    gpio_set_drive_capability((gpio_num_t)p, GPIO_DRIVE_CAP_3);
  }

  dma_display = new MatrixPanel_I2S_DMA(mxconfig);
  if (dma_display && dma_display->begin()) {
    hub75Ok = true;
    dma_display->setBrightness8(brightness);
  } else {
    hub75Ok = false;
  }
#else
  hub75Ok = false;
#endif

  initMicrophone();

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASS, 1);
  initVisorEspNow();

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api", HTTP_GET, handleApi);
  server.on("/frameupload", HTTP_POST, finishFrameSequenceUpload, handleFrameSequenceUpload);
  server.on("/gifupload", HTTP_POST, []() {
    server.sendHeader("Location", "/");
    server.send(303);
  }, handleGifUpload);
  server.on("/gifrename", HTTP_GET, handleGifRename);
  server.on("/gifdelete", HTTP_GET, handleGifDelete);
  server.on("/rename", HTTP_GET, handleRename);
  server.on("/play", HTTP_GET, handlePlay);
  server.on("/delete", HTTP_GET, handleDelete);
  server.on("/editor", HTTP_GET, handleEditor);
  server.on("/api/faceget", HTTP_GET, handleFaceGet);
  server.on("/api/facepreview", HTTP_GET, handleFacePreview);
  server.on("/api/facesave", HTTP_GET, handleFaceSave);
  server.on("/facedel", HTTP_GET, handleFaceDelete);
  server.on("/api/status", HTTP_GET, handleRemoteStatus);
  server.begin();

  refreshAnimationCounter();
  bool started = false;
  if (lastWasFace && LittleFS.exists(savedFace) && loadFaceFromFile(savedFace)) {
    drawStandbyFace();
    updateOledHUD(true);
    started = true;
  }
  if (!started && savedAnimation.length() > 0 && isFrameSequencePath(savedAnimation) && LittleFS.exists(savedAnimation)) {
    started = loadAndPlayFrameSequence(savedAnimation, false);
  }
  if (!started && savedGif.length() > 0 && isGifPath(savedGif) && LittleFS.exists(savedGif)) {
    started = loadAndPlayGif(savedGif, false);
  }
  if (!started && LittleFS.exists("/faces/classic.face") && loadFaceFromFile("/faces/classic.face")) {
    drawStandbyFace();
    updateOledHUD(true);
    started = true;
  }
  if (!started) {
    drawStandbyFace();
    updateOledHUD(true);
  }
}

void loop() {
  server.handleClient();
  processPendingRemoteCmd();
  if ((hub75RowTest || hub75CanvasTest) && hub75Ok) return;
  handleButton();

  if (isSleep) return;

  updateBoopSensor();
  updateMicrophone();
  updateBattery();

  if (!isBooping && autoCycleSec > 0 && !isPaused && (millis() - lastCycleTime >= (unsigned long)autoCycleSec * 1000UL)) {
    lastCycleTime = millis();
    playNextItem(1);
  }

  if (isGifPlaying()) {
    updateGifPlayback();
  } else if (frameSequencePlaying) {
    if (isPaused) {
      updateOledHUD(false);
      return;
    }

    if (currentSequenceFrames.empty()) {
      stopCurrentPlayback();
      drawStandbyFace();
      updateOledHUD(true);
    } else {
      unsigned long scaledDelay = getScaledFrameDelayMs();
      if (millis() - lastFrameTime >= scaledDelay) {
        lastFrameTime = millis();
        currentSequenceFrameIndex = (currentSequenceFrameIndex + 1) % (int)currentSequenceFrames.size();
        const String &framePath = currentSequenceFrames[currentSequenceFrameIndex];
        if (!decodeJpegFrame(framePath)) {
          stopCurrentPlayback();
          drawStandbyFace();
          updateOledHUD(true);
        } else {
          renderCanvasToDisplays(false);
          updateOledHUD(false);
        }
      }
    }
  } else {
    if (millis() - lastFrameTime >= 25) {
      lastFrameTime = millis();
      renderVectorProtogenFace();
      renderCanvasToDisplays(false);
      updateOledHUD(false);
    }
  }
}
