#pragma once
// v7.12.45 路口放大图（bulk type 5，CrossPacket 编码）。
// 手机端 CrossPacket.encode()：16 色 RGB565 调色板 + 4-bit RLE + Deflate(zlib)。
// 包格式：0..1 w(u16)，2..3 h(u16)，4..5 flags(u16)，6..37 16×u16 调色板，
//         38..41 rawRleLen(u32)，42.. zlib(Deflate) 压缩的 4-bit RLE 流。
// 4-bit RLE：每字节 高4位 = run-1（0..14 表示 1..15 个像素，15 表示 16+下一个字节），低4位 = 调色板索引。
// 与 Android 端 CrossFeeder / CrossPacket 配套：收齐回 "K,5,<id>"，解码失败回 "N,5,<id>"；
// 手机随后发 "#X,1" 显示或 "#X,0" 隐藏。由 MotoNav.ino 按依赖顺序包含（在 BulkReceiver.h 之前），仅编译一次。
// v7.12.46：显示区从"左上角 192×120 叠加"改为"出现时接管整屏"（drawCrossPage），手机按 320×180 出图（模型图/实景图等比居中）
// v7.12.47：接管整屏实测"底部地图消失、一片黑"体验差 → 改回叠加但不缩水：原页面照常画，320×180 图叠在中间偏上（y 116~296）；
//           地图页：地图照常渲染（车头 y=262 被图盖，底部徽标/距离仍露出）；导航页：车速/状态栏照常，距离/路名/底部移到图下方重排
#define CROSS_BULK_TYPE    5
#define CROSS_RX_MAX       (64 * 1024)      // 单张接收上限（实际通常 1~5KB）
#define CROSS_MAX_W        320
#define CROSS_MAX_H        180
#define CROSS_MAX_PIXELS   (CROSS_MAX_W * CROSS_MAX_H)
#define CROSS_FLAG_PALETTE 0x8000
#define CROSS_FLAG_DEFLATE 0x2000
// 叠加显示时图中心 y（屏幕中心 x=CX）。v7.12.48：显示尺寸缩到 ≤288×162（320×180 的 90%），中心 y=206 → 图 y 125~287
#define CROSS_PAGE_CY      206
#define CROSS_DRAW_MAX_W   288      // v7.12.48 显示上限（原图 320×180 稍缩小，四周多留给地图/页面）
#define CROSS_DRAW_MAX_H   162
#define CROSS_FRAME_COLOR  C_CYAN   // v7.12.48 1px 细边框

uint8_t  *crossRx = nullptr;            // 接收缓冲（PSRAM）
uint16_t *crossPixels = nullptr;        // 解码后的 RGB565 像素（PSRAM，原始尺寸）
uint16_t *crossScaled = nullptr;        // v7.12.48 缩放后的显示像素（PSRAM，≤288×162，解码后做一次双线性缩放）
uint8_t  *crossRle = nullptr;           // RLE 临时缓冲（PSRAM，最大 w*h）
int       crossW = 0, crossH = 0;       // 原始解码尺寸
int       crossOutW = 0, crossOutH = 0; // v7.12.48 显示尺寸（缩放后）
int       crossRxId = -1;
uint32_t  crossRxTotal = 0;
uint16_t  crossRxParts = 0, crossRxGot = 0;
bool      crossRxDone = false;
uint8_t   crossRxMask[512];
bool      crossValid = false;           // 已解码出可用图片
bool      crossOn = false;              // 手机要求显示（#X,1 / #X,0）

static tinfl_decompressor *crossInflater = nullptr;

void crossReset() {
  crossValid = false; crossOn = false;
  crossW = 0; crossH = 0; crossOutW = 0; crossOutH = 0;
  crossRxId = -1; crossRxTotal = 0; crossRxParts = 0; crossRxGot = 0; crossRxDone = false;
  memset(crossRxMask, 0, sizeof(crossRxMask));
}

void crossInit() {
  crossRx = (uint8_t *)ps_malloc(CROSS_RX_MAX);
  crossPixels = (uint16_t *)ps_malloc(CROSS_MAX_PIXELS * 2);
  crossScaled = (uint16_t *)ps_malloc(CROSS_MAX_PIXELS * 2);
  crossRle = (uint8_t *)ps_malloc(CROSS_MAX_PIXELS);
  crossReset();
  Serial.printf("CROSS init rx=%d pix=%d scaled=%d rle=%d\n",
                crossRx != nullptr, crossPixels != nullptr, crossScaled != nullptr, crossRle != nullptr);
}

// v7.12.48 把解码后的图一次双线性缩到 ≤ CROSS_DRAW_MAX_W×CROSS_DRAW_MAX_H（保持比例，不放大）。
// 只在收到新图时做一次，之后每帧 crossDraw() 直接贴缩放后的缓冲，不拖慢帧率。
void crossScale() {
  crossOutW = 0; crossOutH = 0;
  if (!crossPixels || !crossScaled || crossW < 2 || crossH < 2) return;
  const int mw = CROSS_DRAW_MAX_W, mh = CROSS_DRAW_MAX_H;
  int dw, dh;
  if ((long)crossW * mh >= (long)crossH * mw) {          // 宽受限（16:9 的 320×180 走这里 → 288×162）
    dw = crossW > mw ? mw : crossW;
    dh = (int)(((long)crossH * dw + crossW / 2) / crossW);
  } else {                                               // 高受限（方图/竖图）
    dh = crossH > mh ? mh : crossH;
    dw = (int)(((long)crossW * dh + crossH / 2) / crossH);
  }
  if (dw > mw) dw = mw;
  if (dh > mh) dh = mh;
  if (dw < 2) dw = 2;
  if (dh < 2) dh = 2;
  if (dw == crossW && dh == crossH) {                    // 源本来就够小：直接拷贝
    memcpy(crossScaled, crossPixels, (size_t)crossW * crossH * 2);
    crossOutW = dw; crossOutH = dh;
    return;
  }
  const uint32_t sx = ((uint32_t)(crossW - 1) << 16) / (uint32_t)(dw - 1);
  const uint32_t sy = ((uint32_t)(crossH - 1) << 16) / (uint32_t)(dh - 1);
  for (int y = 0; y < dh; y++) {
    const uint32_t fy = (uint32_t)y * sy;
    int y0 = (int)(fy >> 16), y1 = y0 + 1;
    const int wy = (int)((fy >> 8) & 0xFF);
    if (y1 >= crossH) y1 = crossH - 1;
    const uint16_t *r0 = crossPixels + (size_t)y0 * crossW;
    const uint16_t *r1 = crossPixels + (size_t)y1 * crossW;
    uint16_t *o = crossScaled + (size_t)y * dw;
    for (int x = 0; x < dw; x++) {
      const uint32_t fx = (uint32_t)x * sx;
      int x0 = (int)(fx >> 16), x1 = x0 + 1;
      const int wx = (int)((fx >> 8) & 0xFF);
      if (x1 >= crossW) x1 = crossW - 1;
      const uint16_t p00 = r0[x0], p01 = r0[x1], p10 = r1[x0], p11 = r1[x1];
      const int w00 = (256 - wx) * (256 - wy), w01 = wx * (256 - wy);
      const int w10 = (256 - wx) * wy, w11 = wx * wy;
      const int r = (((p00 >> 11) & 31) * w00 + ((p01 >> 11) & 31) * w01 + ((p10 >> 11) & 31) * w10 + ((p11 >> 11) & 31) * w11) >> 16;
      const int g = (((p00 >> 5) & 63) * w00 + ((p01 >> 5) & 63) * w01 + ((p10 >> 5) & 63) * w10 + ((p11 >> 5) & 63) * w11) >> 16;
      const int b = ((p00 & 31) * w00 + (p01 & 31) * w01 + (p10 & 31) * w10 + (p11 & 31) * w11) >> 16;
      o[x] = (uint16_t)((r << 11) | (g << 5) | b);
    }
  }
  crossOutW = dw; crossOutH = dh;
}

// 解码完整 CrossPacket 包：Deflate 解压 → 4-bit RLE → 调色板展开为 RGB565。
bool crossDecode(const uint8_t *p, uint32_t len) {
  if (!p || !crossPixels || !crossRle || len < 42) return false;
  int w = rdu16(p), h = rdu16(p + 2), flags = rdu16(p + 4);
  if (w < 2 || w > CROSS_MAX_W || h < 2 || h > CROSS_MAX_H) return false;
  if (!(flags & CROSS_FLAG_PALETTE) || !(flags & CROSS_FLAG_DEFLATE)) return false;
  const uint32_t rleLen = (uint32_t)rd32(p + 38);
  const uint32_t pixels = (uint32_t)w * h;
  if (rleLen == 0 || rleLen > pixels) return false;          // RLE 最坏每像素 1 字节
  uint16_t pal[16];
  for (int i = 0; i < 16; i++) pal[i] = rdu16(p + 6 + 2 * i);

  if (!crossInflater) crossInflater = (tinfl_decompressor *)malloc(sizeof(tinfl_decompressor));
  if (!crossInflater) return false;
  tinfl_init(crossInflater);
  size_t inBytes = len - 42, outBytes = rleLen;
  tinfl_status st = tinfl_decompress(crossInflater, p + 42, &inBytes,
      crossRle, crossRle, &outBytes,
      TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  if (st != TINFL_STATUS_DONE || outBytes != rleLen) return false;

  uint32_t rp = 0, q = 0;
  while (q < pixels) {
    if (rp >= rleLen) return false;
    uint8_t b = crossRle[rp++];
    uint32_t run = (uint32_t)(b >> 4) + 1;
    const uint16_t col = pal[b & 15];
    if (run == 16) {
      if (rp >= rleLen) return false;
      run += crossRle[rp++];
    }
    if (q + run > pixels) return false;
    for (uint32_t k = 0; k < run; k++) crossPixels[q++] = col;
  }
  crossW = w; crossH = h; crossValid = true;
  crossScale();                                            // v7.12.48 缩到显示尺寸（≤288×162）
  return true;
}

// bulk type 5 分包接收（格式同其他 bulk：'M' type id parts(2) seq(2) total(4) off(4) + data）
void crossBulkReceive(const uint8_t *d, int n) {
  if (!crossRx || n < 15) return;
  int id = d[2];
  int parts = d[3] | (d[4] << 8), seq = d[5] | (d[6] << 8);
  uint32_t total = (uint32_t)rd32(d + 7), off = (uint32_t)rd32(d + 11);
  if (total == 0 || total > CROSS_RX_MAX || parts == 0 || parts > 4096 || seq >= parts) return;
  if (id != crossRxId || total != crossRxTotal || parts != crossRxParts) {   // 新的一份：从头收
    crossRxId = id; crossRxTotal = total; crossRxParts = parts;
    crossRxGot = 0; crossRxDone = false;
    memset(crossRxMask, 0, sizeof(crossRxMask));
  }
  if (crossRxDone) { pendingAck = "K," + String(CROSS_BULK_TYPE) + "," + String(id); return; }
  uint32_t len = n - 15;
  if (off >= total) return;
  if (off + len > total) len = total - off;
  if (!(crossRxMask[seq >> 3] & (1 << (seq & 7)))) {
    memcpy(crossRx + off, d + 15, len);
    crossRxMask[seq >> 3] |= (1 << (seq & 7));
    crossRxGot++;
  }
  if (crossRxGot >= crossRxParts) {
    if (crossDecode(crossRx, crossRxTotal)) {
      crossRxDone = true;
      pendingAck = "K," + String(CROSS_BULK_TYPE) + "," + String(id);
    } else {
      crossValid = false;
      crossRxDone = false; crossRxGot = 0;
      memset(crossRxMask, 0, sizeof(crossRxMask));
      pendingAck = "N," + String(CROSS_BULK_TYPE) + "," + String(id);
    }
    navDirty = true;
  }
}

// 是否有可显示的放大图（手机已发图且要求显示）
bool crossActive() {
  return crossOn && crossValid && crossPixels && crossW >= 2 && crossH >= 2;
}

// 叠加绘制放大图（居中偏上，v7.12.48 用缩放后的 ≤288×162 缓冲 + 1px 细边框）
void crossDraw() {
  if (!crossActive()) return;
  const bool scaled = (crossScaled != nullptr && crossOutW >= 2 && crossOutH >= 2);
  const int w = scaled ? crossOutW : crossW;
  const int h = scaled ? crossOutH : crossH;
  const uint16_t *pix = scaled ? crossScaled : crossPixels;
  const int dx = CX - w / 2;
  const int dy = CROSS_PAGE_CY - h / 2;
  uint16_t *fb = gfx->getFramebuffer();
  if (fb) {
    for (int j = 0; j < h; j++) {
      const int yy = dy + j;
      if (yy < 0 || yy >= LCD_HEIGHT) continue;
      const uint16_t *src = pix + j * w;
      for (int i = 0; i < w; i++) {
        const int xx = dx + i;
        if (xx < 0 || xx >= LCD_WIDTH) continue;
        fb[yy * LCD_WIDTH + xx] = src[i];
      }
    }
  } else {
    gfx->draw16bitRGBBitmap(dx, dy, (uint16_t *)pix, w, h);
  }
  gfx->drawRect(dx - 1, dy - 1, w + 2, h + 2, CROSS_FRAME_COLOR);   // v7.12.48 1px 青色细边框
}
