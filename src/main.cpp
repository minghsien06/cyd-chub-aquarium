#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>

// ================= CYD 2.8吋 觸控獨立 SPI 腳位 =================
#define XPT2046_IRQ  36
#define XPT2046_MOSI 32
#define XPT2046_MISO 39
#define XPT2046_CLK  25
#define XPT2046_CS   33

SPIClass touchSPI = SPIClass(VSPI);
XPT2046_Touchscreen ts(XPT2046_CS, XPT2046_IRQ);
TFT_eSPI tft = TFT_eSPI();
TFT_eSprite canvas = TFT_eSprite(&tft);

const int W = 320;
const int H = 240;

// ================= 狀態與環境參數 =================
float simTime = 0;
float night = 0.0;        // 0: 白天, 1: 夜晚
float nightTarget = 0.0;
int flowLevel = 1;        // 0: 弱(LOW), 1: 中(MID), 2: 強(HIGH)
const char* flowLabels[3] = {"FLOW: LOW", "FLOW: MID", "FLOW: MAX"};

unsigned long lastTouchTime = 0;

// RGB565 色彩插值工具
uint16_t lerpColor565(uint8_t r1, uint8_t g1, uint8_t b1, uint8_t r2, uint8_t g2, uint8_t b2, float t) {
  uint8_t r = r1 + (r2 - r1) * t;
  uint8_t g = g1 + (g2 - g1) * t;
  uint8_t b = b1 + (b2 - b1) * t;
  return tft.color565(r, g, b);
}

// ================= 溪石、水草、氣泡與飼料 =================
struct Rock {
  int x, y, w, h;
};
Rock rocksMid[4] = {
  {35,  212, 76, 34},
  {115, 215, 58, 22},
  {200, 210, 88, 42},
  {285, 214, 70, 30}
};

struct Plant {
  int x, y;
  float len, phase;
  bool back;
};
const int NUM_PLANTS = 14;
Plant plants[NUM_PLANTS];

struct Bubble {
  float x, y, speed, wob;
  int r;
};
const int NUM_BUBBLES = 14;
Bubble bubbles[NUM_BUBBLES];

struct Food {
  float x, y, vx, vy;
  int life;
  bool active;
};
const int MAX_FOODS = 18;
Food foods[MAX_FOODS];

struct Ripple {
  float x, y, r, alpha;
  bool active;
};
const int MAX_RIPPLES = 5;
Ripple ripples[MAX_RIPPLES];

// ================= 溪哥 (Opsariichthys pachycephalus) =================
struct ChubFish {
  float x, y;
  float vx, vy;
  float len;
  float phase;
  float face;      // -1.0 ~ 1.0 平滑轉向縮放
  int dir;         // -1 或 1
  bool male;       // 雄魚具備鮮豔婚姻色橘紅魚鰭
  float excited;   // 搶食或受驚興奮度
  float tx, ty;    // 游動目標點
  int wanderTimer;
};

const int NUM_FISH = 3; // 2大1小台灣溪哥群游
ChubFish fishes[NUM_FISH];

// ================= 初始化場景與生物 =================
void initScene() {
  for (int i = 0; i < NUM_PLANTS; i++) {
    plants[i].x = random(15, W - 15);
    plants[i].y = 212 + random(-4, 8);
    plants[i].len = random(35, 85);
    plants[i].phase = random(0, 628) / 100.0;
    plants[i].back = (i % 2 == 0);
  }

  for (int i = 0; i < NUM_BUBBLES; i++) {
    bubbles[i].x = random(10, W - 10);
    bubbles[i].y = random(20, 205);
    bubbles[i].speed = random(30, 85) / 100.0;
    bubbles[i].wob = random(0, 628) / 100.0;
    bubbles[i].r = random(1, 3);
  }

  for (int i = 0; i < MAX_FOODS; i++) foods[i].active = false;
  for (int i = 0; i < MAX_RIPPLES; i++) ripples[i].active = false;

  float sizes[3] = {54.0, 46.0, 36.0};
  bool males[3]  = {true, false, true};
  for (int i = 0; i < NUM_FISH; i++) {
    fishes[i].x = random(60, W - 60);
    fishes[i].y = random(55, 165);
    fishes[i].vx = (i % 2 == 0 ? 0.5 : -0.5);
    fishes[i].vy = 0;
    fishes[i].len = sizes[i];
    fishes[i].phase = random(0, 628) / 100.0;
    fishes[i].dir = (fishes[i].vx >= 0) ? 1 : -1;
    fishes[i].face = fishes[i].dir;
    fishes[i].male = males[i];
    fishes[i].excited = 0;
    fishes[i].tx = random(40, W - 40);
    fishes[i].ty = random(50, 170);
    fishes[i].wanderTimer = random(60, 180);
  }
}

void spawnFood(int x, int y) {
  int spawned = 0;
  for (int i = 0; i < MAX_FOODS && spawned < 6; i++) {
    if (!foods[i].active) {
      foods[i].x = constrain(x + random(-14, 15), 10, W - 10);
      foods[i].y = constrain(y + random(-4, 6), 24, 195);
      foods[i].vx = random(-20, 21) / 100.0;
      foods[i].vy = random(15, 40) / 100.0;
      foods[i].life = random(300, 500);
      foods[i].active = true;
      spawned++;
    }
  }
  for (int i = 0; i < MAX_RIPPLES; i++) {
    if (!ripples[i].active) {
      ripples[i].x = x;
      ripples[i].y = y;
      ripples[i].r = 3;
      ripples[i].alpha = 1.0;
      ripples[i].active = true;
      break;
    }
  }
}

// ================= 繪製台灣溪流背景與光照 =================
void drawStreamBackground(float flow) {
  // 分段漸層模擬清澈溪水藍綠到深潭色
  int bands = 12;
  int bandH = H / bands;
  for (int i = 0; i < bands; i++) {
    float t = (float)i / (bands - 1);
    uint8_t dayR = 148 * (1 - t) + 28 * t;
    uint8_t dayG = 208 * (1 - t) + 76 * t;
    uint8_t dayB = 190 * (1 - t) + 70 * t;

    uint8_t ngtR = 14 * (1 - t) + 4 * t;
    uint8_t ngtG = 32 * (1 - t) + 12 * t;
    uint8_t ngtB = 42 * (1 - t) + 18 * t;

    canvas.fillRect(0, i * bandH, W, bandH + 1, lerpColor565(dayR, dayG, dayB, ngtR, ngtG, ngtB, night));
  }

  // 日間水面波光與斜射光束 (God rays)
  if (night < 0.7) {
    uint16_t rayCol = lerpColor565(175, 228, 208, 30, 60, 65, night);
    for (int i = 0; i < 4; i++) {
      int rx = 35 + i * 75 + sin(simTime * 0.4 + i * 1.5) * 14;
      canvas.fillTriangle(rx, 0, rx + 16, 0, rx + 42, 195, rayCol);
    }
  }

  // 水面波紋線
  uint16_t surfCol = lerpColor565(225, 248, 240, 45, 80, 90, night);
  for (int x = 0; x < W - 12; x += 12) {
    int y1 = 18 + sin(x * 0.04 + simTime * (2.0 + flow)) * 2;
    int y2 = 18 + sin((x + 12) * 0.04 + simTime * (2.0 + flow)) * 2;
    canvas.drawLine(x, y1, x + 12, y2, surfCol);
  }
}

// ================= 繪製水草、溪石與砂礫河床 =================
void drawPlants(bool isBack, float flow) {
  uint16_t col = isBack
    ? lerpColor565(56, 128, 92, 16, 42, 34, night)
    : lerpColor565(42, 148, 86, 12, 52, 36, night);

  for (int i = 0; i < NUM_PLANTS; i++) {
    if (plants[i].back != isBack) continue;
    float sway = sin(simTime * 1.3 + plants[i].phase) * 6.0 + flow * 14.0;
    int bx = plants[i].x;
    int by = plants[i].y;
    int tx = bx + sway;
    int ty = by - plants[i].len;
    int mx = bx + sway * 0.4;
    int my = by - plants[i].len * 0.55;

    canvas.drawLine(bx, by, mx, my, col);
    canvas.drawLine(mx, my, tx, ty, col);
    canvas.drawLine(bx + 1, by, mx + 1, my, col);
    canvas.drawLine(mx + 1, my, tx + 1, ty, col);
  }
}

void drawRocksAndBed() {
  uint16_t rockTop = lerpColor565(92, 102, 96, 26, 34, 36, night);
  uint16_t rockBot = lerpColor565(48, 56, 52, 14, 18, 20, night);
  uint16_t mossCol = lerpColor565(64, 118, 62, 18, 38, 24, night);

  for (int i = 0; i < 4; i++) {
    Rock &r = rocksMid[i];
    canvas.fillRoundRect(r.x - r.w / 2, r.y - r.h, r.w, r.h + 15, r.h / 2, rockBot);
    canvas.fillRoundRect(r.x - r.w / 2 + 2, r.y - r.h + 1, r.w - 4, r.h - 4, r.h / 2, rockTop);
    // 岩石頂部青苔
    canvas.fillEllipse(r.x, r.y - r.h + 3, r.w * 0.34, 4, mossCol);
  }

  // 砂礫河床
  uint16_t bedCol = lerpColor565(106, 104, 86, 22, 24, 20, night);
  uint16_t pebble1 = lerpColor565(132, 128, 108, 32, 34, 30, night);
  uint16_t pebble2 = lerpColor565(74, 76, 66, 16, 18, 16, night);
  canvas.fillRect(0, 206, W, 34, bedCol);

  for (int x = 6; x < W; x += 14) {
    canvas.fillEllipse(x, 211 + (x % 5), 5, 2, pebble1);
    canvas.fillEllipse(x + 7, 216 + (x % 4), 4, 2, pebble2);
  }
}

// ================= 繪製精細台灣溪哥 (Opsariichthys pachycephalus) =================
void drawChubFish(ChubFish &f) {
  float L = f.len * abs(f.face);
  if (L < 8) L = 8; // 轉身瞬間最小寬度防變形
  int dir = (f.face >= 0) ? 1 : -1;
  int cx = (int)f.x;
  int cy = (int)f.y;
  float bodyH = f.len * 0.23;

  // 尾擺與胸鰭拍動相位
  float tailWag = sin(f.phase - 1.8) * (f.len * 0.11) * (1.0 + f.excited * 0.5);
  float flap = sin(f.phase * 2.2) * 3.0;

  // 色彩定義（雄魚婚姻色偏橘紅，雌魚偏淡琥珀）
  uint16_t finCol = f.male
    ? lerpColor565(235, 118, 48, 95, 45, 22, night)
    : lerpColor565(218, 165, 86, 85, 62, 34, night);
  uint16_t backCol   = lerpColor565(72, 102, 108, 22, 34, 40, night);
  uint16_t flankCol  = lerpColor565(155, 198, 192, 54, 72, 72, night);
  uint16_t bellyCol  = lerpColor565(236, 236, 224, 92, 92, 86, night);
  uint16_t stripeCol = lerpColor565(42, 64, 70, 18, 26, 30, night);

  // 1. 叉型尾鰭 (Forked Caudal Fin)
  int tailBaseX = cx - dir * (L * 0.44);
  int tailTipX  = cx - dir * (L * 0.66);
  int tailMidX  = cx - dir * (L * 0.56);
  int tailY     = cy + tailWag * 0.5;
  canvas.fillTriangle(tailBaseX, cy, tailTipX, tailY - bodyH * 0.68 + tailWag, tailMidX, tailY + tailWag * 0.8, finCol);
  canvas.fillTriangle(tailBaseX, cy, tailTipX, tailY + bodyH * 0.68 + tailWag, tailMidX, tailY + tailWag * 0.8, finCol);

  // 2. 背鰭與臀鰭 (Dorsal & Anal Fin)
  canvas.fillTriangle(
    cx - dir * (L * 0.02), cy - bodyH * 0.42,
    cx - dir * (L * 0.22), cy - bodyH * 0.36,
    cx - dir * (L * 0.18), cy - bodyH * 0.98,
    finCol
  );
  canvas.fillTriangle(
    cx - dir * (L * 0.16), cy + bodyH * 0.38,
    cx - dir * (L * 0.36), cy + bodyH * 0.28,
    cx - dir * (L * 0.32), cy + bodyH * 0.92,
    finCol
  );

  // 3. 流線魚身（背部藍灰 -> 體側銀青 -> 腹部珠白）
  canvas.fillEllipse(cx, cy, L * 0.48, bodyH * 0.52, flankCol);
  canvas.fillEllipse(cx, cy - bodyH * 0.18, L * 0.44, bodyH * 0.32, backCol);
  canvas.fillEllipse(cx + dir * (L * 0.04), cy + bodyH * 0.22, L * 0.40, bodyH * 0.26, bellyCol);

  // 尖吻頭部修飾
  canvas.fillTriangle(
    cx + dir * (L * 0.52), cy,
    cx + dir * (L * 0.30), cy - bodyH * 0.34,
    cx + dir * (L * 0.30), cy + bodyH * 0.34,
    flankCol
  );

  // 4. 溪哥招牌特徵：貫穿體側的深色縱帶 + 雄魚腮蓋婚姻紅暈
  if (f.male) {
    uint16_t blush = lerpColor565(232, 112, 58, 85, 42, 24, night);
    canvas.fillCircle(cx + dir * (L * 0.24), cy + bodyH * 0.12, bodyH * 0.28, blush);
  }
  canvas.drawLine(cx + dir * (L * 0.46), cy, cx - dir * (L * 0.42), cy + 1, stripeCol);
  canvas.drawLine(cx + dir * (L * 0.36), cy - 1, cx - dir * (L * 0.38), cy, stripeCol);

  // 5. 胸鰭與腹鰭 (Pectoral & Pelvic Fin)
  canvas.fillTriangle(
    cx + dir * (L * 0.18), cy + bodyH * 0.18,
    cx + dir * (L * 0.02), cy + bodyH * 0.55 + flap,
    cx + dir * (L * 0.08), cy + bodyH * 0.25,
    finCol
  );
  canvas.fillTriangle(
    cx - dir * (L * 0.02), cy + bodyH * 0.40,
    cx - dir * (L * 0.14), cy + bodyH * 0.78,
    cx - dir * (L * 0.08), cy + bodyH * 0.40,
    finCol
  );

  // 6. 金色虹膜眼睛與高光點
  int ex = cx + dir * (L * 0.36);
  int ey = cy - bodyH * 0.12;
  int er = max(2, (int)(f.len * 0.045));
  uint16_t irisCol = lerpColor565(224, 184, 88, 100, 82, 42, night);
  canvas.fillCircle(ex, ey, er, irisCol);
  canvas.fillCircle(ex + dir, ey, max(1, er / 2), TFT_BLACK);
  canvas.drawPixel(ex + dir, ey - 1, TFT_WHITE);
}

// ================= 繪製極簡自然風格 HUD 與底部控制列 =================
void drawHUD() {
  uint16_t textCol = lerpColor565(240, 252, 246, 160, 195, 185, night);
  uint16_t subCol  = lerpColor565(200, 232, 220, 110, 145, 138, night);

  canvas.setTextColor(textCol);
  canvas.setTextSize(1);
  canvas.setCursor(10, 6);
  canvas.print("ZACCO CHUB - TAIWAN STREAM");
  canvas.setTextColor(subCol);
  canvas.setCursor(10, 17);
  canvas.print("Tap water: Feed | Tap fish: Dash");

  // 底部膠囊型半透明感按鈕列 (Y: 214 ~ 238)
  uint16_t barBg  = lerpColor565(18, 48, 42, 8, 22, 20, night);
  uint16_t btnBg  = lerpColor565(34, 78, 68, 16, 40, 36, night);
  uint16_t btnOn  = lerpColor565(75, 155, 132, 40, 95, 82, night);
  uint16_t border = lerpColor565(90, 150, 135, 38, 68, 62, night);

  canvas.fillRect(0, 212, W, 28, barBg);
  canvas.drawFastHLine(0, 212, W, border);

  // 按鈕 1: 餵食 (FEED)
  canvas.fillRoundRect(8, 215, 86, 22, 10, btnBg);
  canvas.drawRoundRect(8, 215, 86, 22, 10, border);
  canvas.setTextColor(textCol);
  canvas.setCursor(36, 222);
  canvas.print("FEED");

  // 按鈕 2: 水流強弱 (FLOW)
  canvas.fillRoundRect(104, 215, 112, 22, 10, btnBg);
  canvas.drawRoundRect(104, 215, 112, 22, 10, border);
  canvas.setCursor(128, 222);
  canvas.print(flowLabels[flowLevel]);

  // 按鈕 3: 日夜切換 (NIGHT / DAY)
  canvas.fillRoundRect(226, 215, 86, 22, 10, nightTarget > 0.5 ? btnOn : btnBg);
  canvas.drawRoundRect(226, 215, 86, 22, 10, border);
  canvas.setCursor(250, 222);
  canvas.print(nightTarget > 0.5 ? "DAY" : "NIGHT");
}

// ================= 觸控座標轉換 =================
void getTouchXY(int &sx, int &sy) {
  TS_Point p = ts.getPoint();
  sx = constrain(map(p.x, 200, 3800, 0, W), 0, W - 1);
  sy = constrain(map(p.y, 240, 3800, 0, H), 0, H - 1);
}

void setup() {
  Serial.begin(115200);
  pinMode(21, OUTPUT);
  digitalWrite(21, HIGH);

  tft.init();
  tft.setRotation(1);
  canvas.setColorDepth(16);
  canvas.createSprite(W, H);

  touchSPI.begin(XPT2046_CLK, XPT2046_MISO, XPT2046_MOSI, XPT2046_CS);
  ts.begin(touchSPI);
  ts.setRotation(1);

  randomSeed(analogRead(34));
  initScene();
}

void loop() {
  unsigned long now = millis();
  simTime += 0.025;
  night += (nightTarget - night) * 0.04;
  float flow = (flowLevel == 0) ? 0.25 : (flowLevel == 1 ? 0.70 : 1.50);

  // 1. 處理螢幕觸控
  if (ts.tirqTouched() && ts.touched() && (now - lastTouchTime > 200)) {
    lastTouchTime = now;
    int tx, ty;
    getTouchXY(tx, ty);

    if (ty >= 210) {
      if (tx < 100) {
        spawnFood(random(80, W - 80), 30); // 按下 FEED
      } else if (tx < 220) {
        flowLevel = (flowLevel + 1) % 3;   // 切換水流：弱 -> 中 -> 強
      } else {
        nightTarget = (nightTarget > 0.5) ? 0.0 : 1.0; // 切換日夜
      }
    } else if (ty > 20) {
      // 檢查是否點到魚隻（受驚衝刺躲避）
      bool startledAny = false;
      for (int i = 0; i < NUM_FISH; i++) {
        if (hypot(fishes[i].x - tx, fishes[i].y - ty) < fishes[i].len * 0.45) {
          fishes[i].excited = 1.0;
          fishes[i].vx += (fishes[i].x > tx ? 2.6 : -2.6);
          fishes[i].vy += (fishes[i].y > ty ? 1.4 : -1.4);
          fishes[i].tx = (fishes[i].x > tx) ? W - 45 : 45;
          fishes[i].ty = 175; // 躲向溪底岩石附近
          startledAny = true;
        }
      }
      if (!startledAny) spawnFood(tx, ty); // 沒點到魚則在水面投餵飼料
    }
  }

  // 2. 繪製背景、後景水草、溪石與河床
  drawStreamBackground(flow);
  drawPlants(true, flow);
  drawRocksAndBed();
  drawPlants(false, flow);

  // 3. 更新與繪製水面漣漪與飼料
  for (int i = 0; i < MAX_RIPPLES; i++) {
    if (!ripples[i].active) continue;
    ripples[i].r += 1.4;
    ripples[i].alpha *= 0.90;
    if (ripples[i].alpha < 0.05) ripples[i].active = false;
    else canvas.drawEllipse((int)ripples[i].x, (int)ripples[i].y, (int)ripples[i].r, (int)(ripples[i].r * 0.35), TFT_WHITE);
  }

  for (int i = 0; i < MAX_FOODS; i++) {
    if (!foods[i].active) continue;
    foods[i].life--;
    foods[i].x += foods[i].vx + flow * 0.45 + sin(simTime * 3.0 + foods[i].y * 0.05) * 0.2;
    foods[i].y += foods[i].vy;
    if (foods[i].life <= 0 || foods[i].y > 205 || foods[i].x < 4 || foods[i].x > W - 4) {
      foods[i].active = false;
    } else {
      canvas.fillCircle((int)foods[i].x, (int)foods[i].y, 2, tft.color565(196, 148, 84));
    }
  }

  // 4. 更新與繪製溪哥魚群
  for (int i = 0; i < NUM_FISH; i++) {
    ChubFish &f = fishes[i];
    f.wanderTimer--;
    f.excited = max(0.0f, f.excited - 0.008f);

    // 尋找最近飼料
    int foodIdx = -1;
    float minDist = 9999;
    for (int k = 0; k < MAX_FOODS; k++) {
      if (foods[k].active) {
        float d = hypot(foods[k].x - f.x, foods[k].y - f.y);
        if (d < minDist) { minDist = d; foodIdx = k; }
      }
    }

    float ax = 0, ay = 0;
    if (foodIdx != -1 && minDist < 180) {
      ax += (foods[foodIdx].x - f.x) / (minDist + 1) * 0.14;
      ay += (foods[foodIdx].y - f.y) / (minDist + 1) * 0.14;
      f.excited = min(1.0f, f.excited + 0.04f);

      // 魚嘴咬到飼料判定
      float mouthX = f.x + f.face * (f.len * 0.46);
      if (hypot(foods[foodIdx].x - mouthX, foods[foodIdx].y - f.y) < 12) {
        foods[foodIdx].active = false;
        f.excited = 1.0;
      }
    } else {
      if (f.wanderTimer <= 0) {
        f.wanderTimer = random(80, 220);
        f.tx = random(35, W - 35);
        f.ty = random(36, 180);
      }
      ax += (f.tx - f.x) * 0.0012;
      ay += (f.ty - f.y) * 0.0018;
      ax -= flow * 0.015; // 頂流逆游習性
    }

    f.vx = (f.vx + ax) * 0.96;
    f.vy = (f.vy + ay) * 0.94;
    float maxSp = 1.2 + f.excited * 1.8;
    float sp = hypot(f.vx, f.vy);
    if (sp > maxSp) { f.vx *= maxSp / sp; f.vy *= maxSp / sp; }

    f.x += f.vx + flow * 0.25;
    f.y += f.vy + sin(simTime * 1.6 + f.phase) * 0.15;

    // 邊界回彈
    if (f.x < 28)  f.vx += 0.08;
    if (f.x > W - 28) f.vx -= 0.08;
    if (f.y < 32)  f.vy += 0.06;
    if (f.y > 190) f.vy -= 0.06;

    if (abs(f.vx) > 0.08) f.dir = (f.vx > 0) ? 1 : -1;
    f.face += constrain(f.dir - f.face, -0.08f, 0.08f);
    f.phase += 0.12 + sp * 0.08 + f.excited * 0.08;

    drawChubFish(f);
  }

  // 5. 氣泡上升
  uint16_t bubCol = lerpColor565(225, 248, 245, 70, 105, 110, night);
  for (int i = 0; i < NUM_BUBBLES; i++) {
    bubbles[i].y -= bubbles[i].speed * (1.0 + flow * 0.3);
    bubbles[i].x += sin(simTime * 2.5 + bubbles[i].wob) * 0.3 + flow * 0.4;
    if (bubbles[i].y < 20) {
      bubbles[i].y = 205;
      bubbles[i].x = random(10, W - 10);
    }
    canvas.drawCircle((int)bubbles[i].x, (int)bubbles[i].y, bubbles[i].r, bubCol);
  }

  // 6. 疊加頂部標題與底部按鈕並推送到螢幕
  drawHUD();
  canvas.pushSprite(0, 0);
  delay(20);
}
