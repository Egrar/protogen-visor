#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include <pgmspace.h>
#include <math.h>

extern uint16_t frameCanvas[64][32];
extern uint32_t standbyFaceColor;
extern bool micOk;
extern bool micEnabled;
extern bool mouthAlwaysOn;
extern uint32_t mouthColorHex;
extern uint8_t mouthPosY;
extern uint8_t mouthWidth;
extern float micSmoothLevel;

// 0: Активное лицо (.face или классика), 1: Счастлив (^ ^), 2: Злой (> <), 3: Удивлён (O O), 4: Сонный (- -), 5: Любовь (<3), 6: Запасной режим
uint8_t protoEmotion = 0;
bool protoGlow = true;
bool protoLookAround = false;

// Максимум пикселей раскрытия рта по вертикали (2..4 px)
uint8_t mouthMaxOpenPx = 3;

// Цвет открытого рта по умолчанию — жёлтый
uint32_t activeMouthColorHex = 0xFFFF00;

String currentFacePath = "/faces/classic.face";
uint64_t customFaceRows[32];
bool customFaceLoaded = false;

// Базовое лицо (64x32) — используется как шаблон и фолбэк
const uint64_t DEFAULT_FACE_64x32[32] PROGMEM = {
  0x0000000000000000ULL, // Y=0
  0x0000000000000000ULL, // Y=1
  0x0000000000000000ULL, // Y=2
  0x0000000000000000ULL, // Y=3
  0x003FC00000000000ULL, // Y=4  верхняя дуга глаза
  0x01FFFF0000000000ULL, // Y=5
  0x03FFFFC000000000ULL, // Y=6
  0x07E01FF000000000ULL, // Y=7
  0x0FC003FC00000780ULL, // Y=8  глаз + верх ноздри
  0x1F8000FF00000FE0ULL, // Y=9
  0x1F00003FC0000C70ULL, // Y=10 острый угол глаза + ноздря
  0x1F00000FE0000038ULL, // Y=11
  0x1F80003FC0000018ULL, // Y=12
  0x0FC000FF00000000ULL, // Y=13
  0x07E007FC00000000ULL, // Y=14
  0x03FFFFF000000000ULL, // Y=15
  0x00FFFF8000000000ULL, // Y=16 нижняя дуга глаза
  0x001FC0000000000CULL, // Y=17 начало морды справа
  0x000000000000003CULL, // Y=18
  0x00000000000000F0ULL, // Y=19
  0x300001F0000003C0ULL, // Y=20 левая скула + центральный пик рта
  0x380007F800000F00ULL, // Y=21
  0x1C000FC000003C00ULL, // Y=22
  0x1E001F000000F000ULL, // Y=23
  0x0F003C000003C000ULL, // Y=24
  0x07807800000F0000ULL, // Y=25
  0x03C0F000003C0000ULL, // Y=26
  0x01FFE00000F00000ULL, // Y=27 левая впадина
  0x007F800007E00000ULL, // Y=28 правый уступ внизу
  0x000000001FC00000ULL, // Y=29 нижний уголок
  0x0000000000000000ULL, // Y=30
  0x0000000000000000ULL  // Y=31
};

const uint64_t SPR_EYE_CLOSED[20] PROGMEM = {
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL,
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL,
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x07FFFF0000000000ULL, 0x1FFFFFFC00000000ULL,
  0x1F8003FE00000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL,
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL
};

const uint64_t SPR_EYE_HAPPY[20] PROGMEM = {
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL,
  0x0000000000000000ULL, 0x0007E00000000000ULL, 0x003FF80000000000ULL, 0x00FFFE0000000000ULL,
  0x03F83F8000000000ULL, 0x07E00FC000000000ULL, 0x0FC007E000000000ULL, 0x1F8003F000000000ULL,
  0x1F0001F000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL,
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL
};

const uint64_t SPR_EYE_ANGRY[20] PROGMEM = {
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL,
  0x0000000000000000ULL, 0x07C0000000000000ULL, 0x1FF0000000000000ULL, 0x1FFC000000000000ULL,
  0x1F3F000000000000ULL, 0x1F0FC00000000000ULL, 0x1F03F00000000000ULL, 0x1F80FC0000000000ULL,
  0x0FC03F0000000000ULL, 0x07F00FC000000000ULL, 0x01FFFF8000000000ULL, 0x003FF00000000000ULL,
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL
};

const uint64_t SPR_EYE_SURPRISED[20] PROGMEM = {
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x003FE00000000000ULL,
  0x01FFF80000000000ULL, 0x03F0FC0000000000ULL, 0x07C03E0000000000ULL, 0x0F801F0000000000ULL,
  0x1F000F8000000000ULL, 0x1F000F8000000000ULL, 0x1F000F8000000000ULL, 0x1F000F8000000000ULL,
  0x0F801F0000000000ULL, 0x07C03E0000000000ULL, 0x03F0FC0000000000ULL, 0x01FFF80000000000ULL,
  0x003FE00000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL
};

const uint64_t SPR_EYE_LOVE[20] PROGMEM = {
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL,
  0x00F01E0000000000ULL, 0x03FC7F8000000000ULL, 0x07FFFFC000000000ULL, 0x0FFFFFE000000000ULL,
  0x0FFFFFE000000000ULL, 0x07FFFFC000000000ULL, 0x03FFFF8000000000ULL, 0x01FFFF0000000000ULL,
  0x00FFFE0000000000ULL, 0x003FF80000000000ULL, 0x000FE00000000000ULL, 0x0003800000000000ULL,
  0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL, 0x0000000000000000ULL
};

static inline uint16_t feColor565(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

static inline uint16_t feScale565(uint16_t c, uint8_t alpha) {
  uint8_t r = (((c >> 11) & 0x1F) * alpha) >> 8;
  uint8_t g = (((c >> 5) & 0x3F) * alpha) >> 8;
  uint8_t b = ((c & 0x1F) * alpha) >> 8;
  return (r << 11) | (g << 5) | b;
}

void fePutPixel(int x, int y, uint16_t col, bool bloom) {
  if (x < 0 || x >= 64 || y < 0 || y >= 32) return;
  frameCanvas[x][y] = col;
  if (!bloom) return;
  uint16_t halo = feScale565(col, 62);
  const int dx[4] = {-1, 1, 0, 0};
  const int dy[4] = {0, 0, -1, 1};
  for (int i = 0; i < 4; i++) {
    int nx = x + dx[i], ny = y + dy[i];
    if (nx >= 0 && nx < 64 && ny >= 0 && ny < 32 && frameCanvas[nx][ny] == 0) {
      frameCanvas[nx][ny] = halo;
    }
  }
}

uint64_t readProgmemRow64(const uint64_t* arr, int idx) {
  return pgm_read_dword(&arr[idx]) | ((uint64_t)pgm_read_dword(((const uint8_t*)&arr[idx]) + 4) << 32);
}

void ensureDefaultFaceFile() {
  if (!LittleFS.exists("/faces")) {
    LittleFS.mkdir("/faces");
  }
  if (!LittleFS.exists("/faces/classic.face")) {
    File f = LittleFS.open("/faces/classic.face", "w");
    if (f) {
      uint64_t rows[32];
      for (int y = 0; y < 32; y++) rows[y] = readProgmemRow64(DEFAULT_FACE_64x32, y);
      f.write((uint8_t*)rows, sizeof(rows));
      f.close();
    }
  }
}

bool loadFaceFromFile(const String &path) {
  File f = LittleFS.open(path, "r");
  if (!f || f.isDirectory() || f.size() != sizeof(customFaceRows)) {
    if (f) f.close();
    return false;
  }
  size_t rd = f.read((uint8_t*)customFaceRows, sizeof(customFaceRows));
  f.close();
  if (rd == sizeof(customFaceRows)) {
    currentFacePath = path;
    customFaceLoaded = true;
    return true;
  }
  return false;
}

struct AdaptedMouthContour {
  bool foundDrawn = false;
  int xStart = 0;
  int xEnd = 63;
  int8_t centerY[64];
  uint8_t shapeWeight[64];
  int anchorY = 24;
};

static AdaptedMouthContour detectDrawnMouthContour() {
  AdaptedMouthContour contour;
  int fallbackY = constrain((int)mouthPosY, 18, 30);
  contour.anchorY = fallbackY;
  contour.xStart = 0;
  contour.xEnd = 63;

  for (int x = 0; x < 64; x++) {
    contour.centerY[x] = (int8_t)fallbackY;
    contour.shapeWeight[x] = 6;
  }

  int colMinY[64];
  int colMaxY[64];
  int colCount[64];
  int faceLeftX = 63;
  int faceRightX = 0;
  bool anyFacePixel = false;

  for (int x = 0; x < 64; x++) {
    colMinY[x] = 32;
    colMaxY[x] = -1;
    colCount[x] = 0;
    for (int y = 18; y <= 31; y++) {
      if (frameCanvas[x][y] != 0) {
        anyFacePixel = true;
        if (x < faceLeftX) faceLeftX = x;
        if (x > faceRightX) faceRightX = x;
        if (y < colMinY[x]) colMinY[x] = y;
        if (y > colMaxY[x]) colMaxY[x] = y;
        colCount[x]++;
      }
    }
  }

  if (!anyFacePixel) {
    int halfW = constrain((int)mouthWidth / 2, 4, 32);
    contour.xStart = max(0, 32 - halfW);
    contour.xEnd = min(63, 32 + halfW);
    return contour;
  }

  int desiredHalfW = constrain((int)mouthWidth / 2, 4, 32);
  int faceCenterX = (faceLeftX + faceRightX) / 2;
  int halfSpan = max(faceCenterX - faceLeftX, faceRightX - faceCenterX);
  int useHalfW = max(halfSpan, min(desiredHalfW, 32));

  contour.xStart = max(0, faceCenterX - useHalfW);
  contour.xEnd = min(63, faceCenterX + useHalfW);

  int sumCenter = 0;
  int activeCols = 0;
  int maxThickness = 1;

  for (int x = contour.xStart; x <= contour.xEnd; x++) {
    if (colCount[x] > 0) {
      int t = max(1, colMaxY[x] - colMinY[x] + 1);
      if (t > maxThickness) maxThickness = t;
    }
  }

  for (int x = contour.xStart; x <= contour.xEnd; x++) {
    if (colCount[x] > 0) {
      contour.foundDrawn = true;
      int t = max(1, colMaxY[x] - colMinY[x] + 1);
      int cY = (colMinY[x] + colMaxY[x]) / 2;
      if (t > 4) {
        int bestY = colMinY[x];
        int bestDist = abs(colMinY[x] - fallbackY);
        for (int y = colMinY[x] + 1; y <= colMaxY[x]; y++) {
          if (frameCanvas[x][y] != 0) {
            int d = abs(y - fallbackY);
            if (d < bestDist) {
              bestDist = d;
              bestY = y;
            }
          }
        }
        cY = bestY;
      }
      cY = constrain(cY, 18, 30);
      contour.centerY[x] = (int8_t)cY;
      contour.shapeWeight[x] = (uint8_t)constrain((t * 10) / maxThickness, 3, 10);
      sumCenter += cY;
      activeCols++;
    }
  }

  if (activeCols > 0) {
    contour.anchorY = constrain((sumCenter + activeCols / 2) / activeCols, 18, 30);
  }

  int lastKnownIdx = -1;
  for (int x = contour.xStart; x <= contour.xEnd; x++) {
    if (colCount[x] > 0) {
      if (lastKnownIdx >= 0 && x > lastKnownIdx + 1) {
        int y0 = contour.centerY[lastKnownIdx];
        int y1 = contour.centerY[x];
        uint8_t w0 = contour.shapeWeight[lastKnownIdx];
        uint8_t w1 = contour.shapeWeight[x];
        int steps = x - lastKnownIdx;
        for (int k = 1; k < steps; k++) {
          int ix = lastKnownIdx + k;
          contour.centerY[ix] = (int8_t)(y0 + ((y1 - y0) * k) / steps);
          contour.shapeWeight[ix] = (uint8_t)(w0 + (((int)w1 - (int)w0) * k) / steps);
        }
      }
      lastKnownIdx = x;
    }
  }

  if (lastKnownIdx >= 0) {
    for (int x = contour.xStart; x < lastKnownIdx; x++) {
      if (colCount[x] == 0) {
        contour.centerY[x] = contour.centerY[lastKnownIdx];
        contour.shapeWeight[x] = contour.shapeWeight[lastKnownIdx];
      }
    }
    for (int x = lastKnownIdx + 1; x <= contour.xEnd; x++) {
      if (colCount[x] == 0) {
        contour.centerY[x] = contour.centerY[lastKnownIdx];
        contour.shapeWeight[x] = contour.shapeWeight[lastKnownIdx];
      }
    }
  }

  return contour;
}

void renderVerticalMouthOverlay(uint16_t faceCol) {
  (void)faceCol;
  if (!micOk || !micEnabled) return;

  static bool speechLatched = false;
  float level = micSmoothLevel;
  if (mouthAlwaysOn) {
    speechLatched = true;
  } else if (speechLatched) {
    if (level < 4.5f) speechLatched = false;
  } else {
    if (level >= 7.0f) speechLatched = true;
  }

  if (!speechLatched) return;

  AdaptedMouthContour contour = detectDrawnMouthContour();

  uint8_t maxPx = constrain(mouthMaxOpenPx, (uint8_t)2, (uint8_t)4);
  int openPx = 1;
  if (mouthAlwaysOn && level < 7.0f) {
    openPx = 1;
  } else {
    float norm = constrain((level - 7.0f) / 60.0f, 0.0f, 1.0f);
    openPx = (int)lroundf(1.0f + norm * (float)(maxPx - 1));
    openPx = constrain(openPx, 1, (int)maxPx);
  }

  uint32_t colHex = (standbyFaceColor != 0) ? standbyFaceColor : mouthColorHex;
  if (colHex == 0) colHex = activeMouthColorHex;
  uint8_t mr = (colHex >> 16) & 0xFF;
  uint8_t mg = (colHex >> 8) & 0xFF;
  uint8_t mb = colHex & 0xFF;
  uint16_t mCol = feColor565(mr, mg, mb);

  int x0 = constrain(contour.xStart, 0, 63);
  int x1 = constrain(contour.xEnd, x0, 63);
  int spanX = max(1, x1 - x0);

  int smoothCenter[64];
  int rawSpan[64];
  int smoothSpan[64];

  for (int x = 0; x < 64; x++) {
    smoothCenter[x] = constrain(contour.foundDrawn ? (int)contour.centerY[x] : contour.anchorY, 18, 30);
    rawSpan[x] = 1;
    smoothSpan[x] = 1;
  }

  for (int pass = 0; pass < 2; pass++) {
    int tmp[64];
    for (int x = x0; x <= x1; x++) {
      int l = (x > x0) ? smoothCenter[x - 1] : smoothCenter[x];
      int c = smoothCenter[x];
      int r = (x < x1) ? smoothCenter[x + 1] : smoothCenter[x];
      tmp[x] = (l + 2 * c + r + 2) / 4;
    }
    for (int x = x0; x <= x1; x++) {
      smoothCenter[x] = tmp[x];
    }
  }

  for (int x = x0; x <= x1; x++) {
    float t = (float)(x - x0) / (float)spanX;
    float arch = 0.72f + 0.28f * sinf(t * 3.14159265f);
    float shapeMix = 0.80f + 0.20f * ((float)contour.shapeWeight[x] / 10.0f);
    int h = (int)lroundf((float)openPx * arch * shapeMix);
    rawSpan[x] = constrain(h, 1, (int)maxPx);
  }

  for (int x = x0; x <= x1; x++) {
    int l = (x > x0) ? rawSpan[x - 1] : rawSpan[x];
    int c = rawSpan[x];
    int r = (x < x1) ? rawSpan[x + 1] : rawSpan[x];
    smoothSpan[x] = constrain((l + 2 * c + r + 2) / 4, 1, (int)maxPx);
  }

  for (int x = x0; x <= x1; x++) {
    int baseY = smoothCenter[x];
    int clearMinY = max(18, baseY - (int)maxPx - 2);
    int clearMaxY = min(31, baseY + (int)maxPx + 2);
    for (int y = clearMinY; y <= clearMaxY; y++) {
      frameCanvas[x][y] = 0;
    }
  }

  for (int x = x0; x <= x1; x++) {
    int baseY = smoothCenter[x];
    int localSpan = smoothSpan[x];
    int topExpand = localSpan / 2;
    int botExpand = localSpan - topExpand;

    int yTop = constrain(baseY - topExpand, 18, 31);
    int yBot = constrain(baseY + botExpand, yTop, 31);

    for (int y = yTop; y <= yBot; y++) {
      frameCanvas[x][y] = mCol;
    }

    if (protoGlow) {
      uint16_t halo = feScale565(mCol, 52);
      if (yTop - 1 >= 18 && frameCanvas[x][yTop - 1] == 0) {
        frameCanvas[x][yTop - 1] = halo;
      }
      if (yBot + 1 <= 31 && frameCanvas[x][yBot + 1] == 0) {
        frameCanvas[x][yBot + 1] = halo;
      }
    }
  }
}

void renderVectorProtogenFace() {
  memset(frameCanvas, 0, sizeof(frameCanvas));

  uint8_t r = (standbyFaceColor >> 16) & 0xFF;
  uint8_t g = (standbyFaceColor >> 8) & 0xFF;
  uint8_t b = standbyFaceColor & 0xFF;
  uint16_t mainCol = feColor565(r, g, b);

  for (int y = 0; y < 32; y++) {
    uint64_t rowBits = customFaceLoaded ? customFaceRows[y] : readProgmemRow64(DEFAULT_FACE_64x32, y);

    if (y < 18) {
      const uint64_t* overrideEye = nullptr;
      if (protoEmotion == 4)      overrideEye = SPR_EYE_CLOSED;
      else if (protoEmotion == 1) overrideEye = SPR_EYE_HAPPY;
      else if (protoEmotion == 2) overrideEye = SPR_EYE_ANGRY;
      else if (protoEmotion == 3) overrideEye = SPR_EYE_SURPRISED;
      else if (protoEmotion == 5) overrideEye = SPR_EYE_LOVE;

      if (overrideEye != nullptr) {
        uint64_t eyeMask = 0xFFFFFFFF00000000ULL;
        rowBits = (rowBits & ~eyeMask) | (readProgmemRow64(overrideEye, y) & eyeMask);
      }
    }

    if (rowBits == 0) continue;

    for (int x = 0; x < 64; x++) {
      if (rowBits & (1ULL << (63 - x))) {
        fePutPixel(x, y, mainCol, protoGlow);
      }
    }
  }

  renderVerticalMouthOverlay(mainCol);
}
