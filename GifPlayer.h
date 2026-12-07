#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <AnimatedGIF.h>
#include <vector>
#include <algorithm>

#ifndef PANEL_WIDTH
#define PANEL_WIDTH 64
#endif

#ifndef PANEL_RES_Y
#define PANEL_RES_Y 32
#endif

extern uint16_t frameCanvas[PANEL_WIDTH][PANEL_RES_Y];
extern uint16_t animSpeed;
extern bool isPaused;
extern bool isSleep;
extern unsigned long lastCycleTime;
extern Preferences prefs;

extern String normalizeStoragePath(String path);
extern String makeChildStoragePath(const String &folderPath, String entryName);
extern void clearBothDisplays();
extern void renderCanvasToDisplays(bool canvasTest = false);
extern void updateOledHUD(bool force = false);
extern void drawStandbyFace();
extern void stopCurrentPlayback();
extern int refreshAnimationCounter();

static AnimatedGIF isolatedGif;
static uint8_t *isolatedGifBuffer = nullptr;
static size_t isolatedGifSize = 0;
static int isolatedGifCanvasW = 0;
static int isolatedGifCanvasH = 0;
static bool isolatedGifPlaying = false;
static String currentGifPath = "";
static std::vector<String> isolatedGifFolders;

static uint16_t gifPrevCanvas[PANEL_WIDTH][PANEL_RES_Y];
static bool gifFrameHasBounds = false;
static bool gifResetBeforeNextFrame = false;
static int gifCurDispX = 0, gifCurDispY = 0, gifCurDispW = 0, gifCurDispH = 0;
static uint8_t gifCurDisposal = 0;
static int gifLastDispX = 0, gifLastDispY = 0, gifLastDispW = 0, gifLastDispH = 0;
static uint8_t gifLastDisposal = 0;
static unsigned long gifLastFrameTime = 0;
static int gifCurrentFrameDelay = 0;

inline bool isGifPath(const String &path) {
  String lower = path;
  lower.toLowerCase();
  return lower.endsWith(".gif");
}

inline bool isGifPlaying() {
  return isolatedGifPlaying;
}

inline const String& getCurrentGifPath() {
  return currentGifPath;
}

inline const std::vector<String>& getIsolatedGifFolders() {
  return isolatedGifFolders;
}

inline void resetIsolatedGifCanvas() {
  memset(frameCanvas, 0, sizeof(frameCanvas));
  memset(gifPrevCanvas, 0, sizeof(gifPrevCanvas));
  gifLastDisposal = 0;
  gifFrameHasBounds = false;
  gifResetBeforeNextFrame = false;
}

inline void stopGifPlayback() {
  if (isolatedGifPlaying) {
    isolatedGif.close();
    isolatedGifPlaying = false;
  }
  if (isolatedGifBuffer != nullptr) {
    free(isolatedGifBuffer);
    isolatedGifBuffer = nullptr;
    isolatedGifSize = 0;
  }
  isolatedGifCanvasW = 0;
  isolatedGifCanvasH = 0;
  currentGifPath = "";
  gifCurrentFrameDelay = 0;
  gifFrameHasBounds = false;
  gifResetBeforeNextFrame = false;
}

inline int scaleGifCoord(int value, int sourceSize, int targetSize) {
  if (sourceSize <= 0 || value <= 0) return 0;
  return (value * targetSize + sourceSize - 1) / sourceSize;
}

inline void isolatedGIFDraw(GIFDRAW *pDraw) {
  if (!gifFrameHasBounds) {
    gifFrameHasBounds = true;
    int sourceXStart = constrain(pDraw->iX, 0, isolatedGifCanvasW);
    int sourceYStart = constrain(pDraw->iY, 0, isolatedGifCanvasH);
    int sourceXEnd = constrain(pDraw->iX + pDraw->iWidth, 0, isolatedGifCanvasW);
    int sourceYEnd = constrain(pDraw->iY + pDraw->iHeight, 0, isolatedGifCanvasH);
    gifCurDispX = constrain(scaleGifCoord(sourceXStart, isolatedGifCanvasW, PANEL_WIDTH), 0, PANEL_WIDTH);
    gifCurDispY = constrain(scaleGifCoord(sourceYStart, isolatedGifCanvasH, PANEL_RES_Y), 0, PANEL_RES_Y);
    int x2 = constrain(scaleGifCoord(sourceXEnd, isolatedGifCanvasW, PANEL_WIDTH), 0, PANEL_WIDTH);
    int y2 = constrain(scaleGifCoord(sourceYEnd, isolatedGifCanvasH, PANEL_RES_Y), 0, PANEL_RES_Y);
    gifCurDispW = max(0, x2 - gifCurDispX);
    gifCurDispH = max(0, y2 - gifCurDispY);
    gifCurDisposal = pDraw->ucDisposalMethod;

    if (gifCurDisposal == 3) {
      memcpy(gifPrevCanvas, frameCanvas, sizeof(frameCanvas));
    }
  }

  uint8_t *s = pDraw->pPixels;
  uint16_t *usPalette = pDraw->pPalette;
  int sourceY = pDraw->iY + pDraw->y;
  int sourceXStart = max(0, pDraw->iX);
  int sourceXEnd = min(isolatedGifCanvasW, pDraw->iX + pDraw->iWidth);
  if (sourceY < 0 || sourceY >= isolatedGifCanvasH || sourceXStart >= sourceXEnd) return;

  for (int y = 0; y < PANEL_RES_Y; y++) {
    if ((y * isolatedGifCanvasH) / PANEL_RES_Y != sourceY) continue;

    for (int x = 0; x < PANEL_WIDTH; x++) {
      int sourceX = (x * isolatedGifCanvasW) / PANEL_WIDTH;
      if (sourceX < sourceXStart || sourceX >= sourceXEnd) continue;

      uint8_t colorIndex = s[sourceX - pDraw->iX];
      if (!pDraw->ucHasTransparency || colorIndex != pDraw->ucTransparent) {
        frameCanvas[x][y] = usPalette[colorIndex];
      }
    }
  }
}

inline void ensureGifStorage() {
  isolatedGif.begin(LITTLE_ENDIAN_PIXELS);
  if (!LittleFS.exists("/gifs")) {
    LittleFS.mkdir("/gifs");
  }
}

inline String sanitizeGifFilename(String raw) {
  raw.trim();
  int slashIdx = max(raw.lastIndexOf('/'), raw.lastIndexOf('\\'));
  if (slashIdx >= 0) raw = raw.substring(slashIdx + 1);

  String lower = raw;
  lower.toLowerCase();
  if (lower.endsWith(".gif")) {
    raw.remove(raw.length() - 4);
  }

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

  if (clean.length() == 0) {
    clean = "gif_" + String(millis() % 10000);
  }
  if (clean.length() > 22) {
    clean = clean.substring(0, 22);
  }
  return "/" + clean + ".gif";
}

inline String sanitizeGifFolder(String raw) {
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

inline std::vector<String> getGifList() {
  std::vector<String> list;
  isolatedGifFolders.clear();
  File root = LittleFS.open("/");
  if (!root) return list;

  File file = root.openNextFile();
  while (file) {
    String path = normalizeStoragePath(String(file.name()));
    if (file.isDirectory()) {
      String folderName = path.substring(1);
      String lowerFolder = folderName;
      lowerFolder.toLowerCase();
      if (folderName.indexOf('/') < 0 && lowerFolder != "frames" && lowerFolder != "faces") {
        isolatedGifFolders.push_back(folderName);
        File child = file.openNextFile();
        while (child) {
          String childPath = makeChildStoragePath(path, String(child.name()));
          if (!child.isDirectory() && isGifPath(childPath)) {
            list.push_back(childPath);
          }
          child.close();
          child = file.openNextFile();
        }
      }
    } else if (isGifPath(path)) {
      list.push_back(path);
    }
    file.close();
    file = root.openNextFile();
  }
  root.close();
  std::sort(list.begin(), list.end());
  std::sort(isolatedGifFolders.begin(), isolatedGifFolders.end());
  return list;
}

inline bool loadAndPlayGif(const String &path, bool saveToPrefs = true) {
  stopCurrentPlayback();
  File f = LittleFS.open(path, "r");
  if (!f || f.isDirectory()) return false;

  size_t fileSize = f.size();
  if (fileSize == 0 || fileSize > 4 * 1024 * 1024) {
    f.close();
    return false;
  }

  isolatedGifBuffer = (uint8_t *)ps_malloc(fileSize);
  if (!isolatedGifBuffer) isolatedGifBuffer = (uint8_t *)malloc(fileSize);
  if (!isolatedGifBuffer) {
    f.close();
    return false;
  }

  size_t bytesRead = f.read(isolatedGifBuffer, fileSize);
  f.close();
  if (bytesRead != fileSize) {
    free(isolatedGifBuffer);
    isolatedGifBuffer = nullptr;
    return false;
  }

  isolatedGifSize = fileSize;
  clearBothDisplays();
  resetIsolatedGifCanvas();

  if (!isolatedGif.open(isolatedGifBuffer, isolatedGifSize, isolatedGIFDraw)) {
    free(isolatedGifBuffer);
    isolatedGifBuffer = nullptr;
    isolatedGifSize = 0;
    return false;
  }

  isolatedGifCanvasW = isolatedGif.getCanvasWidth();
  isolatedGifCanvasH = isolatedGif.getCanvasHeight();
  if (isolatedGifCanvasW <= 0 || isolatedGifCanvasH <= 0) {
    stopGifPlayback();
    return false;
  }

  isolatedGifPlaying = true;
  currentGifPath = path;
  gifLastFrameTime = 0;
  gifCurrentFrameDelay = 0;
  lastCycleTime = millis();
  if (saveToPrefs) {
    prefs.putString("lastGif", path);
    prefs.putBool("lastWasFace", false);
  }
  refreshAnimationCounter();
  updateOledHUD(true);
  return true;
}

inline bool renameIsolatedGif(const String &oldRaw, const String &newRaw) {
  String oldPath = normalizeStoragePath(oldRaw);
  if (!isGifPath(oldPath) || !LittleFS.exists(oldPath)) return false;

  String safeName = sanitizeGifFilename(newRaw);
  int parentEnd = oldPath.lastIndexOf('/');
  String parent = parentEnd >= 0 ? oldPath.substring(0, parentEnd + 1) : "/";
  String newPath = parent + safeName.substring(1);
  if (oldPath == newPath) return true;

  bool wasCurrent = (isolatedGifPlaying && oldPath == currentGifPath);
  if (wasCurrent) stopGifPlayback();
  if (LittleFS.exists(newPath)) LittleFS.remove(newPath);
  if (!LittleFS.rename(oldPath, newPath)) {
    if (wasCurrent) loadAndPlayGif(oldPath, true);
    return false;
  }
  if (prefs.getString("lastGif", "") == oldPath) {
    prefs.putString("lastGif", newPath);
  }
  if (wasCurrent) {
    loadAndPlayGif(newPath, true);
  } else {
    refreshAnimationCounter();
    updateOledHUD(true);
  }
  return true;
}

inline bool deleteIsolatedGif(const String &rawPath) {
  String target = normalizeStoragePath(rawPath);
  if (!isGifPath(target) || !LittleFS.exists(target)) return false;

  bool wasCurrent = (isolatedGifPlaying && target == currentGifPath);
  if (wasCurrent) {
    stopGifPlayback();
    prefs.putString("lastGif", "");
  }
  bool ok = LittleFS.remove(target);
  refreshAnimationCounter();
  if (wasCurrent) {
    prefs.putBool("lastWasFace", true);
    drawStandbyFace();
  }
  updateOledHUD(true);
  return ok;
}

inline void renderCurrentGifFrame() {
  if (isolatedGifPlaying) {
    renderCanvasToDisplays(false);
  }
}

inline void updateGifPlayback() {
  if (!isolatedGifPlaying) return;
  if (isPaused) {
    updateOledHUD(false);
    return;
  }

  int baseDelay = (gifCurrentFrameDelay < 10) ? 20 : gifCurrentFrameDelay;
  unsigned long scaledDelay = (unsigned long)((baseDelay * 100UL) / max((uint16_t)1, animSpeed));
  if (millis() - gifLastFrameTime < scaledDelay) return;
  gifLastFrameTime = millis();

  if (gifResetBeforeNextFrame) {
    resetIsolatedGifCanvas();
    gifResetBeforeNextFrame = false;
  } else if (gifLastDisposal == 2) {
    int xEnd = min(PANEL_WIDTH, gifLastDispX + gifLastDispW);
    int yEnd = min(PANEL_RES_Y, gifLastDispY + gifLastDispH);
    for (int y = max(0, gifLastDispY); y < yEnd; y++) {
      for (int x = max(0, gifLastDispX); x < xEnd; x++) {
        frameCanvas[x][y] = 0x0000;
      }
    }
  } else if (gifLastDisposal == 3) {
    memcpy(frameCanvas, gifPrevCanvas, sizeof(frameCanvas));
  }

  gifFrameHasBounds = false;
  int res = isolatedGif.playFrame(false, &gifCurrentFrameDelay);
  if (res < 0) {
    stopGifPlayback();
    drawStandbyFace();
    updateOledHUD(true);
    return;
  }

  if (gifFrameHasBounds) {
    gifLastDisposal = gifCurDisposal;
    gifLastDispX = gifCurDispX;
    gifLastDispY = gifCurDispY;
    gifLastDispW = gifCurDispW;
    gifLastDispH = gifCurDispH;
    renderCanvasToDisplays(false);
    updateOledHUD(false);
  }

  if (res == 0) {
    gifResetBeforeNextFrame = true;
    isolatedGif.reset();
  }
}
