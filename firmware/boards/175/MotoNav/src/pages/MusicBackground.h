#pragma once
// v7.12.20 音乐页背景图（屏保）：图片存 FAT 分区 BG_SLOTS 个槽位 /bg0.jpg~ /bg49.jpg。
// 屏保中按设定间隔换一张（洗牌循环：一轮内不重复，轮末重洗），交叉溶解过渡；无图时黑屏（不再内置图片）。
// 同步：认证后圆屏上报已有图清单 "T,BG,L,<张数>,<槽位>..."；手机据清单增量补传（bulk type 7，id = 槽位）；
// 手机可用 "#BGD,<槽位>" 清槽。换图后仍发 "T,BG,<旧槽位>"——图库里还有没上屏的图时手机用它流入新图。
// 由 MotoNav.ino 按依赖顺序包含（在 MapState.h / BulkReceiver.h 之前），仅编译一次。
#include <FFat.h>
#include <esp_heap_caps.h>
#include "jpeg_decoder.h"

#define BG_W          LCD_WIDTH
#define BG_H          LCD_HEIGHT
#define BG_BYTES      (BG_W * BG_H * 2)                    // 466*466*2 = 434312
#define BG_IDLE_MS    15000                                // 无人操作多久进屏保
#define BG_PERIOD_DEFAULT_S 30                             // 屏保换图间隔默认 30 秒（手机 #BGP,<秒> 可改 5~300，存 NVS "bgper"）
#define BG_PERIOD_MIN_S     5
#define BG_PERIOD_MAX_S     300
#define BG_SLOTS      20                                   // v7.12.21 先缩回 20 张试稳定性（v7.12.20 为 50，历史最大见 HWMAX）
#define BG_SLOTS_HWMAX 50                                  // 历史用过的最大槽位数：启动时清理超出 BG_SLOTS 的旧文件
#define BG_RX_MAX     204800                               // 单张 JPEG 接收上限（50KB 图留足余量）
#define BG_ANIM_MS    1000                                 // 交叉溶解时长
#define BG_ANIM_FPS   5                                    // v7.12.21 交叉溶解帧率 10 → 5（帧数减半，降低换图时 CPU/功耗峰值；总时长仍 1 秒）
#define BG_ANIM_FRAMES (BG_ANIM_MS * BG_ANIM_FPS / 1000)   // 10 步
// bulk 类型编号：1 地图 / 2 路线 / 3 栅格 / 4 原路线 / 5 路口放大(手机端预留) / 6 专辑封面(手机端预留) / 7 背景图
#define BG_BULK_TYPE  7

uint16_t *bgPixels = nullptr;    // 解码缓冲：屏保显示用，也存当前图
uint16_t *bgOld = nullptr;       // 交叉溶解：旧图
uint16_t *bgMix = nullptr;       // 交叉溶解：新图（解码目标）
uint8_t  *bgRx = nullptr;        // bulk type 7 接收缓冲
bool bgMounted = false;          // FAT 是否挂上
bool bgShowing = false;          // 正在屏保中（无图黑屏也算）
bool bgHave[BG_SLOTS] = {};      // 槽位是否有可用图片
int  bgCur = -1;                 // 当前显示槽位，-1 = 黑屏/无图
int  bgNext = -1;                // 正在交叉溶解的目标槽位
uint32_t bgPeriodMs = (uint32_t)BG_PERIOD_DEFAULT_S * 1000UL;   // 屏保换图间隔（v7.12.19 可设）
uint32_t bgIdleAt = 0;           // 最后一次触摸的时刻
uint32_t bgNextAt = 0;           // 下次换图时刻
uint32_t bgRetryAt = 0;          // 解码失败冷却截止，避免每帧重试把主循环卡死
// 交叉溶解动画状态
bool     bgAnimOn = false;
uint32_t bgAnimT0 = 0;
int      bgAnimStep = -1;
// bulk type 7 接收状态
int      bgRxSlot = -1;
uint32_t bgRxTotal = 0;
uint16_t bgRxParts = 0, bgRxGot = 0;
bool     bgRxDone = false;
uint8_t  bgRxMask[512];
int bgOrder[BG_SLOTS];           // v7.12.20 洗牌循环：本轮播放顺序（槽位号）
int bgOrderN = 0, bgOrderPos = 0;
String   pendingBgReq = "";      // 待发给手机的新图请求 "T,BG,<槽位>"（图库还有未上屏的图时手机才发）
bool     bgListDirty = false;    // v7.12.22 手机发了 "#BGL?"：下一轮 sendPendingAck 重发一次已有清单
extern String pendingAck;        // 定义在 MapState.h：本文件先于它包含，背景图确认走同一通道（"K,7,<槽位>"）

static inline uint32_t bgRd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void bgSlotPath(int slot, char *out, size_t n) {
  snprintf(out, n, "/bg%d.jpg", slot);
}

// 把槽位里的 JPEG 解到 dst（必须是 BG_BYTES 的 uint16 缓冲）。成功返回 true；失败不改 dst 之外的状态。
static bool bgDecodeSlot(int slot, uint16_t *dst) {
  if (!bgMounted || !dst) return false;
  char path[16];
  bgSlotPath(slot, path, sizeof(path));
  File f = FFat.open(path, "r");
  if (!f) { Serial.printf("BG: open %s failed\n", path); return false; }
  const size_t len = f.size();
  if (len < 128 || len > BG_RX_MAX) { f.close(); Serial.printf("BG: bad size %u\n", (unsigned)len); return false; }
  uint8_t *jpg = (uint8_t *)heap_caps_malloc(len, MALLOC_CAP_SPIRAM);
  if (!jpg) { f.close(); Serial.println("BG: no mem for jpeg"); return false; }
  const size_t got = f.read(jpg, len);
  f.close();
  if (got != len) { free(jpg); Serial.println("BG: short read"); return false; }

  esp_jpeg_image_cfg_t cfg = {};
  cfg.indata = jpg;
  cfg.indata_size = len;
  cfg.out_format = JPEG_IMAGE_FORMAT_RGB565;
  cfg.out_scale = JPEG_IMAGE_SCALE_0;

  esp_jpeg_image_output_t info = {};
  esp_err_t err = esp_jpeg_get_image_info(&cfg, &info);
  if (err != ESP_OK) { free(jpg); Serial.printf("BG: header err=%d\n", (int)err); return false; }
  if (info.width != BG_W || info.height != BG_H)
    Serial.printf("BG: WARN image %ux%u != %dx%d\n", info.width, info.height, BG_W, BG_H);

  cfg.outbuf = (uint8_t *)dst;
  cfg.outbuf_size = BG_BYTES;
  const uint32_t t0 = millis();
  err = esp_jpeg_decode(&cfg, &info);
  const uint32_t dt = millis() - t0;
  free(jpg);
  Serial.printf("BG: decode slot %d %s %ux%u %lums\n", slot, err == ESP_OK ? "ok" : "FAIL",
                info.width, info.height, (unsigned long)dt);
  return err == ESP_OK;
}

// v7.12.19 手机设置屏保换图间隔（秒，5~300）：写 NVS；屏保中立刻按新间隔重排下一次
void bgSetPeriodSec(int sec) {
  if (sec < BG_PERIOD_MIN_S) sec = BG_PERIOD_MIN_S;
  if (sec > BG_PERIOD_MAX_S) sec = BG_PERIOD_MAX_S;
  if ((uint32_t)sec * 1000UL == bgPeriodMs) return;
  bgPeriodMs = (uint32_t)sec * 1000UL;
  Preferences pr;
  if (pr.begin("motonav", false)) { pr.putInt("bgper", sec); pr.end(); }
  if (bgShowing && bgCur >= 0 && !bgAnimOn) bgNextAt = millis() + bgPeriodMs;
  Serial.printf("BG: period %d s\n", sec);
}

void bgBegin() {
  {
    Preferences pr;
    if (pr.begin("motonav", true)) {
      int s = pr.getInt("bgper", BG_PERIOD_DEFAULT_S);
      pr.end();
      if (s < BG_PERIOD_MIN_S) s = BG_PERIOD_MIN_S;
      if (s > BG_PERIOD_MAX_S) s = BG_PERIOD_MAX_S;
      bgPeriodMs = (uint32_t)s * 1000UL;
    }
  }
  bgMounted = FFat.begin(false, "/ffat", 5, "ffat");
  if (!bgMounted) {
    Serial.println("BG: mount failed, formatting once");
    bgMounted = FFat.begin(true, "/ffat", 5, "ffat");
  }
  if (bgMounted) {
    Serial.printf("BG: ffat ok, total=%u KB used=%u KB\n",
                  (unsigned)(FFat.totalBytes() / 1024), (unsigned)(FFat.usedBytes() / 1024));
    // v7.12.18 一次性迁移：v7.12.17 曾把内置图 seed 到 /bg0.jpg，删掉它（以后无图即黑屏）
    if (!FFat.exists("/bgmig")) {
      if (FFat.exists("/bg0.jpg")) { FFat.remove("/bg0.jpg"); Serial.println("BG: removed legacy seeded /bg0.jpg"); }
      File m = FFat.open("/bgmig", FILE_WRITE);
      if (m) { m.write('1'); m.close(); }
    }
    int haveCnt = 0;
    for (int i = 0; i < BG_SLOTS; i++) {
      char path[16];
      bgSlotPath(i, path, sizeof(path));
      bgHave[i] = FFat.exists(path);
      if (bgHave[i]) haveCnt++;
    }
    // v7.12.21 槽位从 50 缩回 20：删掉超出范围的历史槽位文件（/bg20..49），免得白占 FAT
    int pruned = 0;
    for (int i = BG_SLOTS; i < BG_SLOTS_HWMAX; i++) {
      char path[16];
      bgSlotPath(i, path, sizeof(path));
      if (FFat.exists(path)) { FFat.remove(path); pruned++; }
    }
    if (pruned) Serial.printf("BG: pruned %d old slots\n", pruned);
    Serial.printf("BG: %d of %d slots have image\n", haveCnt, BG_SLOTS);
  } else Serial.println("BG: ffat FAIL");

  if (!bgPixels) bgPixels = (uint16_t *)heap_caps_malloc(BG_BYTES, MALLOC_CAP_SPIRAM);
  if (!bgOld)    bgOld    = (uint16_t *)heap_caps_malloc(BG_BYTES, MALLOC_CAP_SPIRAM);
  if (!bgMix)    bgMix    = (uint16_t *)heap_caps_malloc(BG_BYTES, MALLOC_CAP_SPIRAM);
  if (!bgRx)     bgRx     = (uint8_t *)heap_caps_malloc(BG_RX_MAX, MALLOC_CAP_SPIRAM);
  Serial.printf("BG: buf %s, psram free=%u KB\n", (bgPixels && bgOld && bgMix && bgRx) ? "ok" : "FAIL",
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  bgIdleAt = millis();
}

// v7.12.20 洗牌循环：把当前有图的槽位随机排一轮（Fisher-Yates），尽量让第一张不是正在显示的
static void bgBuildOrder() {
  bgOrderN = 0;
  for (int i = 0; i < BG_SLOTS; i++) if (bgHave[i]) bgOrder[bgOrderN++] = i;
  for (int i = bgOrderN - 1; i > 0; i--) {
    int j = (int)(esp_random() % (uint32_t)(i + 1));
    int t = bgOrder[i]; bgOrder[i] = bgOrder[j]; bgOrder[j] = t;
  }
  if (bgOrderN > 1 && bgOrder[0] == bgCur) {
    int j = 1 + (int)(esp_random() % (uint32_t)(bgOrderN - 1));
    int t = bgOrder[0]; bgOrder[0] = bgOrder[j]; bgOrder[j] = t;
  }
  bgOrderPos = 0;
}

// 取下一张要显示的槽位（一轮内不重复，轮末重洗）；没有图返回 -1。被清槽的自动跳过。
static int bgNextSlot() {
  for (int round = 0; round < 3; round++) {
    if (bgOrderPos >= bgOrderN) {
      bgBuildOrder();
      if (bgOrderN == 0) return -1;
    }
    while (bgOrderPos < bgOrderN) {
      int s = bgOrder[bgOrderPos++];
      if (bgHave[s]) return s;
    }
  }
  return -1;
}

// v7.12.20 圆屏已有图清单："T,BG,L,<张数>,<槽位>,<槽位>..."（认证后随 CAP 连发 3 次）
String bgListMsg() {
  String s = "T,BG,L";
  int n = 0;
  for (int i = 0; i < BG_SLOTS; i++) if (bgHave[i]) n++;
  s += "," + String(n);
  for (int i = 0; i < BG_SLOTS; i++) if (bgHave[i]) { s += ","; s += String(i); }
  return s;
}

// v7.12.20 清掉某个槽位（手机删除/替换图片时）：删文件 + bgHave=false。正显示的槽被清也不打断当前画面
void bgClearSlot(int slot) {
  if (slot < 0 || slot >= BG_SLOTS) return;
  char path[16];
  bgSlotPath(slot, path, sizeof(path));
  if (FFat.exists(path)) FFat.remove(path);
  bgHave[slot] = false;
  Serial.printf("BG: clear slot %d\n", slot);
}

// 屏保内显示一张静态图（不含动画）。成功返回 true。
static bool bgShowSlot(int slot) {
  if (slot < 0 || !bgDecodeSlot(slot, bgPixels)) return false;
  bgCur = slot;
  gfx->draw16bitRGBBitmap(0, 0, bgPixels, BG_W, BG_H);
  flushAsync();
  needFlush = false;
  return true;
}

// 进屏保：选一张图直接显示；无图则黑屏。返回 true 表示已进入屏保。
bool bgEnter() {
  if (!bgPixels) return false;
  bgShowing = true;
  bgAnimOn = false;
  bgNextAt = millis() + bgPeriodMs;
  int slot = bgNextSlot();
  if (slot < 0 && bgCur >= 0) slot = bgCur;        // 只剩当前这一张：继续显示它
  if (slot >= 0 && bgShowSlot(slot)) {
    Serial.printf("BG: enter slot %d\n", slot);
  } else {
    bgCur = -1;
    gfx->fillScreen(C_BLACK);
    needFlush = true;
    Serial.println("BG: enter black (no image)");
  }
  return true;
}

// 退出屏保：交回音乐页重绘。
void bgLeave() {
  if (!bgShowing) return;
  bgShowing = false;
  bgAnimOn = false;
  musicDirty = true;
}

// 交叉溶解一帧：bgPixels[i] = bgOld[i]*(1-t) + bgMix[i]*t，t = step/BG_ANIM_FRAMES
static void bgMixFrame(int step) {
  const uint32_t t = (uint32_t)step * 256 / BG_ANIM_FRAMES;   // 0..256
  const uint32_t it = 256 - t;
  const uint32_t n = (uint32_t)BG_W * BG_H;
  for (uint32_t i = 0; i < n; i++) {
    const uint16_t o = bgOld[i], w = bgMix[i];
    const uint32_t r = ((((o >> 11) & 31) * it) + (((w >> 11) & 31) * t)) >> 8;
    const uint32_t g = ((((o >> 5) & 63) * it) + (((w >> 5) & 63) * t)) >> 8;
    const uint32_t b = (((o & 31) * it) + ((w & 31) * t)) >> 8;
    bgPixels[i] = (uint16_t)((r << 11) | (g << 5) | b);
  }
}

// 到点换一张：旧图留底 → 解码新图到 bgMix → 启动交叉溶解。
// 动画结束时由 bgTick 把 bgCur 切到 bgNext 并请求手机补货刚退出的槽位。
static void bgRotate() {
  uint32_t now = millis();
  bgNextAt = now + bgPeriodMs;                    // 先排下一轮，失败也不空转
  if ((int32_t)(now - bgRetryAt) < 0) return;
  int slot = bgNextSlot();
  if (slot < 0 || slot == bgCur) return;            // 没有别的图：继续显示当前
  memcpy(bgOld, bgPixels, BG_BYTES);
  if (!bgDecodeSlot(slot, bgMix)) { bgRetryAt = millis() + 5000; bgNextAt = millis() + 5000; return; }
  bgNext = slot;
  bgAnimOn = true;
  bgAnimT0 = millis();
  bgAnimStep = -1;
  Serial.printf("BG: rotate %d -> %d\n", bgCur, slot);
}

// 屏保节拍：驱动交叉溶解动画、黑屏后新图到达时点亮、换图排程。由 musicTick 在屏保中每帧调用。
void bgTick() {
  if (!bgShowing) return;
  const uint32_t now = millis();
  if (bgAnimOn) {
    int step = (int)((now - bgAnimT0) * BG_ANIM_FPS / 1000);
    if (step > BG_ANIM_FRAMES) step = BG_ANIM_FRAMES;
    if (step != bgAnimStep) {
      bgAnimStep = step;
      bgMixFrame(step);
      gfx->draw16bitRGBBitmap(0, 0, bgPixels, BG_W, BG_H);
      flushAsync();
      needFlush = false;
      if (step >= BG_ANIM_FRAMES) {                 // 动画结束（最后一帧 bgPixels 即新图）
        bgAnimOn = false;
        const int left = bgCur;                     // 退出的槽位：请手机补一张新图
        bgCur = bgNext;
        bgNextAt = now + bgPeriodMs;
        if (left >= 0) pendingBgReq = "T,BG," + String(left);
        Serial.printf("BG: show slot %d (left %d)\n", bgCur, left);
      }
    }
    return;
  }
  if (bgCur < 0) {                                  // 黑屏：有新图就点亮
    int slot = bgNextSlot();
    if (slot < 0) return;
    if ((int32_t)(now - bgRetryAt) < 0) return;
    if (bgShowSlot(slot)) {
      bgNextAt = now + bgPeriodMs;
      Serial.printf("BG: show slot %d\n", slot);
    } else bgRetryAt = now + 5000;
    return;
  }
  if (bgNextAt && (int32_t)(now - bgNextAt) >= 0) bgRotate();
}

// bulk type 7 接收：'M' 7 <槽位> 总片数(2) 片序号(2) 总字节(4) 偏移(4) + 数据。
// 收齐后写入 /bgN.jpg 并回 K,7,<槽位>；失败回 N,7,<槽位>。由 BulkReceiver.h 的 handleBulk 分流过来。
void bgBulkReceive(const uint8_t *d, int n) {
  if (n < 15 || !bgRx || !bgMounted) return;
  const int slot = d[2];
  const int parts = d[3] | (d[4] << 8), seq = d[5] | (d[6] << 8);
  const uint32_t total = bgRd32(d + 7), off = bgRd32(d + 11);
  if (slot < 0 || slot >= BG_SLOTS || total < 128 || total > BG_RX_MAX ||
      parts == 0 || parts > 4096 || seq >= parts || off >= total) return;
  if (slot == bgRxSlot && total == bgRxTotal && parts == bgRxParts && bgRxDone) {   // 重复包：再确认一次
    pendingAck = "K," + String(BG_BULK_TYPE) + "," + String(slot);
    return;
  }
  if (slot != bgRxSlot || total != bgRxTotal || parts != bgRxParts) {   // 新的一份：从头开始收
    bgRxSlot = slot; bgRxTotal = total; bgRxParts = parts; bgRxGot = 0; bgRxDone = false;
    memset(bgRxMask, 0, sizeof(bgRxMask));
    bgHave[slot] = false;                           // 写盘前该槽位不可选（旧文件可能已被覆盖）
  }
  uint32_t len = (uint32_t)(n - 15);
  if (off + len > total) len = total - off;
  if (!(bgRxMask[seq >> 3] & (1 << (seq & 7)))) {
    memcpy(bgRx + off, d + 15, len);
    bgRxMask[seq >> 3] |= (1 << (seq & 7));
    bgRxGot++;
  }
  if (bgRxGot >= bgRxParts) {
    bgRxDone = true;
    char path[16];
    bgSlotPath(slot, path, sizeof(path));
    bool ok = false;
    File f = FFat.open(path, FILE_WRITE);
    if (f) { ok = (f.write(bgRx, total) == total); f.close(); }
    if (ok) {
      bgHave[slot] = true;
      pendingAck = "K," + String(BG_BULK_TYPE) + "," + String(slot);
      Serial.printf("BG: rx slot %d %u bytes ok\n", slot, (unsigned)total);
    } else {
      bgHave[slot] = false;
      pendingAck = "N," + String(BG_BULK_TYPE) + "," + String(slot);
      Serial.printf("BG: rx slot %d write FAIL\n", slot);
    }
  }
}
