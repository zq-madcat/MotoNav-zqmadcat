#pragma once
// 音乐页面、手势换页和数据中断提示。由 MotoNav.ino 按依赖顺序包含，仅编译一次。
#include "../../GInstrumentMath.h"
#include "../../GInstrumentRuntime.h"
#include "../../FixedPageLayout.h"
extern GInstrument::Estimator gEstimator;
extern GInstrument::Output gOutput;
extern int gState;
static inline uint16_t leanColor(float deg){float a=fabsf(deg);return a>=40?C_RED:a>=25?C_ORANGE:C_YELLOW;}
// v7.12.42 G 页美化（鸿哥定案）：环带缩到 r=172..196 并整体提亮（填充 0x3186 / 内沿 0x5AEB / 外沿 0x8C71、
// 刻度分级 15°→0xC618 长 8、45°→白 长 16、方位字母 size 3）；N/S 指针放大到 r=196..229、半宽 18（底宽 36、长 33）；
// 气泡水平仪 232×24（y=304）、只留 0°/±25/±40 刻度、珠 r=11 + 中心→珠色带；G 页不再画分页点。
// 数据：altitudeM/altAt（#A,<米>，15 s 超时显示 --）、headingDeg/headingAt（#H,<度>，5 s 超时不画字母）。
#define ALT_TIMEOUT_MS 15000
#define HEAD_TIMEOUT_MS 5000
// v7.12.45 G 页回中交互：长按（震动下按不稳，且行驶中容易把歪零点写进 NVS）改为「双击」。
// 单击只显示 TAP AGAIN 等第二次；双击调 tareStable()：用 4 s 慢速均值定零点，稳态检查不过显示 NOT LEVEL 不改零点。
// v7.12.50 放宽：感应区 r≤110 → 200（几乎整屏，不用瞄准）；双击间隔 600→900 ms；
// 单次按住 300 ms 起算长按的拒绝改为 1200 ms（戴手套/震动点按偏慢，300 ms 上限会把很多双击当长按丢掉）。
#define G_HOLD_R 200
#define G_DOUBLE_MS 900
uint32_t gLastTapAt=0,gZeroHintUntil=0;
char gZeroHint[16]="";
void drawGInstrument() {
  gfx->fillScreen(C_BLACK);onWaitScreen=false;frameIsMap=false;
  const uint32_t now=millis();
  char label[40];

  // 外围指南针环：环带 r=172..196（宽 24），每 15° 刻度（45° 长刻度）；N/E/S/W 随朝向绕环转
  // （屏幕上位置 = 方位角 - 当前朝向；N 红、其余白），N/S 外侧带三角指针（顶点 r=229、底边 r=196、半宽 18）。
  // 无朝向数据只画环带，不画刻度/字母/指针。
  for(int r=173;r<=195;r++)gfx->drawCircle(CX,CX,r,0x3186);
  gfx->drawCircle(CX,CX,172,0x5AEB);gfx->drawCircle(CX,CX,196,0x8C71);
  if(headingAt&&uint32_t(now-headingAt)<HEAD_TIMEOUT_MS) {
    for(int a=15;a<360;a+=15) {
      if((a%90)==0)continue;                                       // N/E/S/W 四个位置留给字母
      const float rad=a*0.01745329252f;const float s=sinf(rad),c=cosf(rad);
      const int r1=(a%45)==0?188:180;
      gfx->drawLine(lroundf(CX+s*172),lroundf(CX-c*172),lroundf(CX+s*r1),lroundf(CX-c*r1),(a%45)==0?C_WHITE:0xC618);
    }
    static const char dirs[4]={'N','E','S','W'};
    for(int i=0;i<4;i++) {
      const float th=(i*90-headingDeg)*0.01745329252f;
      const float s=sinf(th),c=cosf(th);
      int x=lroundf(CX+s*184),y=lroundf(CX-c*184);
      char t[2]={dirs[i],0};
      printCentered(t,x,y-12,3,i==0?C_RED:C_WHITE);                 // v7.12.42：size 3（24px 正好占满 172..196）
      if(i==0||i==2) {   // N/S 三角指针（u=(s,-c) 为方位单位向量，p=(c,s) 为其垂线）
        // v7.12.42：顶点 r=229、底边 r=196、半宽 18（底宽 36、长 33）
        gfx->fillTriangle(
          lroundf(CX+s*229),lroundf(CX-c*229),
          lroundf(CX+s*196+c*18),lroundf(CX-c*196+s*18),
          lroundf(CX+s*196-c*18),lroundf(CX-c*196-s*18),
          i==0?C_RED:C_WHITE);
      }
    }
  }

  // 顶部：标题 + 回中提示（v7.12.45：中央 r≤110 圆内双击 = tareStable + 全清；提示行兼作操作反馈）
  printCentered("ALTITUDE",CX,94,2,C_CYAN);
  {
    const char *gHint="DOUBLE TAP: ZERO";uint16_t gHintC=C_GREY;
    if(gZeroHint[0]&&int32_t(gZeroHintUntil-millis())>0) {
      gHint=gZeroHint;
      gHintC=!strcmp(gZeroHint,"ZEROED")?C_GREEN:(!strcmp(gZeroHint,"NOT LEVEL")||!strcmp(gZeroHint,"NOT READY"))?C_ORANGE:C_GREY;
    }
    printCentered(gHint,CX,112,2,gHintC);
  }

  // 海拔大字（无单位，进入即米）：size 11、y=176（视觉中心 ≈ 屏幕中心略上）；15 s 内更新且 >0 才显示，否则 --
  if(altAt&&uint32_t(now-altAt)<ALT_TIMEOUT_MS&&altitudeM>0) {
    snprintf(label,sizeof(label),"%d",altitudeM);
    printCentered(label,CX,176,11,C_WHITE);
  } else printCentered("--",CX,176,11,C_GREY);

  // 底部水平气泡：232×24，y=304，±45° 满格（1°=2.2px；珠最大偏移 99px + 半径 11 = 110 < 半管 116）
  // v7.12.42：管身加宽加高、填充 0x2945 / 描边 0x8C71；只留 0°/±25/±40 五条刻度（±25/±40 正是黄→橙、橙→红的变色阈值）
  const int tubeY=304,tubeH=24,tubeW=232,tubeCy=tubeY+tubeH/2;
  gfx->fillRoundRect(CX-tubeW/2,tubeY,tubeW,tubeH,tubeH/2,0x2945);
  gfx->drawRoundRect(CX-tubeW/2,tubeY,tubeW,tubeH,tubeH/2,0x8C71);
  const bool gValid=gOutput.valid;
  const int gBx=gValid?lroundf(CX+constrain(gOutput.lean,-45.0f,45.0f)*2.2f):CX;
  const uint16_t gLc=gValid?leanColor(gOutput.lean):C_WHITE;
  if(gValid&&gBx!=CX) gfx->fillRect(min(CX,gBx),tubeCy-3,abs(gBx-CX),6,blend565(0x2945,gLc,96));   // 中心 → 珠色带
  for(int k=0;k<4;k++) {                                            // ±25°、±40° 阈值刻度
    const int ox=lroundf((k&1?40:25)*2.2f);
    gfx->drawFastVLine(k<2?CX-ox:CX+ox,tubeY+4,tubeH-8,0xC618);
  }
  gfx->drawFastVLine(CX-1,tubeY+4,tubeH-8,C_WHITE);gfx->drawFastVLine(CX,tubeY+4,tubeH-8,C_WHITE);   // 0° 中线 2 px 白
  if(gValid) {
    aaDisc(gBx,tubeCy,11,0x5AEB);aaDisc(gBx,tubeCy,9,gLc);aaDisc(gBx,tubeCy,3.5f,C_WHITE);
  }

  // 气泡下方：只显示 MAX 峰值（size 3，按峰值色阶着色 <25 黄 / >=25 橙 / >=40 红）；无效显示状态文案
  if(gOutput.valid) {
    snprintf(label,sizeof(label),"MAX %c %2d",gOutput.leanMax<0?'L':'R',(int)lroundf(fabsf(gOutput.leanMax)));
    printCentered(label,CX,338,3,leanColor(gOutput.leanMax));
  } else {
    const char *msg=gState==0?"CALIBRATE IN APP":gState==3?"KEEP STILL - CALIBRATING":
      gState==1?"WAITING FOR STATIONARY":gState==4?"CALIBRATION REJECTED":"G DATA UNAVAILABLE";
    printCentered(msg,CX,338,2,C_GREY);
  }
  // v7.12.42：G 页不画分页点（鸿哥定案）
  needFlush=true;
}
// ================= v7.12.51 A 页（ALTITUDE / 姿态海拔页，独立于 G 页） =================
// 鸿哥 2026-12-31 定案：满屏姿态仪（天空蓝/地面橙，地平线按滚转旋转、按俯仰轻微平移）+ 中央俯仰梯（±10/20/30 长线、
// ±5/15/25 短线，步距 2px/°）+ 顶部滚转刻度弧（r=150、±60°）+ 顶部固定三角指针 + 外圈指南针环（照 G 页原设计）
// + 底部深色底板（ALTITUDE + 海拔大字，#A 原逻辑 15s 超时 --）+ 底板下 MAX 峰值 / 状态文案 + 顶部双击回中提示。
// 数据：roll=gEstimator.lean、pitch=gEstimator.pitch（抬头正）、heading/altitude 同 G 页（#H/#A）。
#define A_SKY 0x2CDA        // v7.12.52 调亮：天空蓝（约 #2E9BD6，参考图色）
#define A_GND 0xE383        // v7.12.52 调亮：地面橙（约 #E2701C，参考图色）
#define A_INK 0x0000        // 橙地上的深色字
#define A_PLATE 0x18E3      // 底部海拔底板深灰
#define A_HINT 0x0841       // 亮天空上的深色提示字（亮蓝底白字看不清，v7.12.52 改深色）
#define A_PITCH_PX_PER_DEG 8.0f   // 俯仰每 1° 平移像素（加速/刹车轻微移动；实际俯仰 1~4° → 8~32px）
#define A_PITCH_MAX_PX 30.0f
#define A_LADDER_PX_PER_DEG 2.0f  // 俯仰梯 1° 间距
void drawAltimeterPage() {
  gfx->fillScreen(A_SKY);
  onWaitScreen=false;frameIsMap=false;
  const uint32_t now=millis();
  char label[40];
  const bool gValid=gOutput.valid;
  const float roll=gValid?gEstimator.lean:0.0f;
  const float pdeg=gValid?gEstimator.pitch*57.2957795f:0.0f;
  const float pitchShift=constrain(pdeg*A_PITCH_PX_PER_DEG,-A_PITCH_MAX_PX,A_PITCH_MAX_PX);
  const float sa=sinf(roll),ca=cosf(roll);
  const float cy=(float)CX;
  // 1) 天空/地面逐行填色（姿态系 va = -(x-CX)*sa + (y-CY-pitchShift)*ca，va<0 为天空）
  for(int y=0;y<LCD_HEIGHT;y++) {
    const float v1=(y+0.5f)-cy-pitchShift;
    if(fabsf(sa)<0.0008f) {
      gfx->drawFastHLine(0,y,LCD_WIDTH,v1*ca<0?A_SKY:A_GND);
    } else {
      const float ub=(v1*ca)/sa;
      int cut=(int)lroundf(cy+ub);
      if(cut<0)cut=0;else if(cut>LCD_WIDTH)cut=LCD_WIDTH;
      if(sa>0) {   // 天空在 u>ub：左地面右天空
        if(cut>0)gfx->fillRect(0,y,cut,1,A_GND);
        if(cut<LCD_WIDTH)gfx->fillRect(cut,y,LCD_WIDTH-cut,1,A_SKY);
      } else {     // 天空在 u<ub：左天空右地面
        if(cut>0)gfx->fillRect(0,y,cut,1,A_SKY);
        if(cut<LCD_WIDTH)gfx->fillRect(cut,y,LCD_WIDTH-cut,1,A_GND);
      }
    }
  }
  // 姿态系 -> 屏幕：x = CX + ua*ca - va*sa ; y = CY + ua*sa + va*ca + pitchShift（地平线/俯仰梯随俯仰平移）
  auto scr=[&](float ua,float va,int &x,int &y) {
    x=(int)lroundf(cy+ua*ca-va*sa);y=(int)lroundf(cy+ua*sa+va*ca+pitchShift);
  };
  // 不随俯仰平移的变换（顶部滚转弧：固定在屏幕上随滚转转动，与顶部固定指针配套）
  auto scrF=[&](float ua,float va,int &x,int &y) {
    x=(int)lroundf(cy+ua*ca-va*sa);y=(int)lroundf(cy+ua*sa+va*ca);
  };
  // 2) 地平线（白 2px）
  { int x1,y1,x2,y2;scr(-270.0f,0.0f,x1,y1);scr(270.0f,0.0f,x2,y2);
    gfx->drawLine(x1,y1,x2,y2,C_WHITE);gfx->drawLine(x1,y1+1,x2,y2+1,C_WHITE); }
  // 3) 俯仰梯（长线 ±10/20/30，短线 ±5/15/25）
  for(int k=-30;k<=30;k+=5) {
    if(!k)continue;
    const float L=(k%10==0)?(abs(k)==10?36.0f:abs(k)==20?30.0f:24.0f):14.0f;
    const float va=k*A_LADDER_PX_PER_DEG;
    int x1,y1,x2,y2;scr(-L,va,x1,y1);scr(L,va,x2,y2);
    gfx->drawLine(x1,y1,x2,y2,C_WHITE);
    if(k%10==0)gfx->drawLine(x1,y1+1,x2,y2+1,C_WHITE);
  }
  // 4) 顶部滚转刻度弧（r=150，θ=-60..60° 每 15° 一档；弧线 + 刻度随滚转转动）
  { int px=0,py=0;
    for(int deg=-60;deg<=60;deg+=2) {
      const float th=deg*0.01745329252f;int x,y;scrF(150.0f*sinf(th),-150.0f*cosf(th),x,y);
      if(deg>-60)gfx->drawLine(px,py,x,y,0xBDF7);
      px=x;py=y;
    }
    for(int deg=-60;deg<=60;deg+=15) {
      const float th=deg*0.01745329252f,s=sinf(th),c=cosf(th);
      const float r1=(deg%30==0)?162.0f:156.0f;
      int xa,ya,xb,yb;scrF(150.0f*s,-150.0f*c,xa,ya);scrF(r1*s,-r1*c,xb,yb);
      gfx->drawLine(xa,ya,xb,yb,C_WHITE);
    }
  }
  // 5) 顶部固定三角指针（屏幕系，尖朝上指弧顶 r150≈y83）
  gfx->fillTriangle(CX,92,CX-8,106,CX+8,106,C_WHITE);
  // 6) 中心固定符号（屏幕系）
  gfx->drawLine(CX-36,CX,CX-14,CX,C_WHITE);gfx->drawLine(CX-36,CX+1,CX-14,CX+1,C_WHITE);
  gfx->drawLine(CX+14,CX,CX+36,CX,C_WHITE);gfx->drawLine(CX+14,CX+1,CX+36,CX+1,C_WHITE);
  gfx->drawCircle(CX,CX,6,C_WHITE);
  // 7) 外圈指南针环（照 G 页原设计：环带 r=172..196 / 15°,45° 刻度 / N,E,S,W / N,S 指针）
  for(int r=173;r<=195;r++)gfx->drawCircle(CX,CX,r,0x3186);
  gfx->drawCircle(CX,CX,172,0x5AEB);gfx->drawCircle(CX,CX,196,0x8C71);
  if(headingAt&&uint32_t(now-headingAt)<HEAD_TIMEOUT_MS) {
    for(int a=15;a<360;a+=15) {
      if((a%90)==0)continue;
      const float rad=a*0.01745329252f;const float s=sinf(rad),c=cosf(rad);
      const int r1=(a%45)==0?188:180;
      gfx->drawLine(lroundf(CX+s*172),lroundf(CX-c*172),lroundf(CX+s*r1),lroundf(CX-c*r1),(a%45)==0?C_WHITE:0xC618);
    }
    static const char dirs[4]={'N','E','S','W'};
    for(int i=0;i<4;i++) {
      const float th=(i*90-headingDeg)*0.01745329252f;
      const float s=sinf(th),c=cosf(th);
      int x=lroundf(CX+s*184),y=lroundf(CX-c*184);
      char t[2]={dirs[i],0};
      printCentered(t,x,y-12,3,i==0?C_RED:C_WHITE);
      if(i==0||i==2) {
        // v7.12.52：亮天空/亮橙地面上，红 N 指针（和白色 S 指针）对比不够 → 先画外扩 3px 的黑边三角，再画原色内芯
        gfx->fillTriangle(
          lroundf(CX+s*232),lroundf(CX-c*232),
          lroundf(CX+s*193+c*21),lroundf(CX-c*193+s*21),
          lroundf(CX+s*193-c*21),lroundf(CX-c*193-s*21),
          C_BLACK);
        gfx->fillTriangle(
          lroundf(CX+s*229),lroundf(CX-c*229),
          lroundf(CX+s*196+c*18),lroundf(CX-c*196+s*18),
          lroundf(CX+s*196-c*18),lroundf(CX-c*196-s*18),
          i==0?C_RED:C_WHITE);
      }
    }
  }
  // 8) 底部海拔底板：ALTITUDE + 海拔大字（#A 原逻辑：15 s 内且 >0 才显示，否则 --）
  gfx->fillRoundRect(CX-104,296,208,82,16,A_PLATE);
  gfx->drawRoundRect(CX-104,296,208,82,16,0x8C71);
  printCentered("ALTITUDE",CX,303,1,C_CYAN);
  if(altAt&&uint32_t(now-altAt)<ALT_TIMEOUT_MS&&altitudeM>0) {
    snprintf(label,sizeof(label),"%d",altitudeM);
    printCentered(label,CX,312,8,C_WHITE);
  } else printCentered("--",CX,312,8,C_GREY);
  // 9) 底板下方：MAX 峰值（深色字在橙地上）或状态文案
  if(gOutput.valid) {
    snprintf(label,sizeof(label),"MAX %c %2d",gOutput.leanMax<0?'L':'R',(int)lroundf(fabsf(gOutput.leanMax)));
    printCentered(label,CX,384,2,A_INK);
  } else {
    const char *msg=gState==0?"CALIBRATE IN APP":gState==3?"KEEP STILL - CALIBRATING":
      gState==1?"WAITING FOR STATIONARY":gState==4?"CALIBRATION REJECTED":"G DATA UNAVAILABLE";
    printCentered(msg,CX,384,2,A_INK);
  }
  // 10) 顶部提示行（与 G 页共用 gZeroHint / gZeroHintUntil）
  {
    const char *gHint="DOUBLE TAP: ZERO";uint16_t gHintC=A_HINT;
    if(gZeroHint[0]&&int32_t(gZeroHintUntil-now)>0) {
      gHint=gZeroHint;
      gHintC=!strcmp(gZeroHint,"ZEROED")?0x03C0:(!strcmp(gZeroHint,"NOT LEVEL")||!strcmp(gZeroHint,"NOT READY"))?0xC000:A_HINT;
    }
    printCentered(gHint,CX,62,2,gHintC);
  }
  needFlush=true;
}
void gInstrumentPageTick() {
  static uint32_t last=0;
  if((page!=3&&page!=4)||callOn||pairOn||sliding||millis()-last<100)return;
  last=millis();
  if(page==4)drawAltimeterPage();else drawGInstrument();   // v7.12.51 A 页（page 4）10fps
}

// ---- v5.5 跟手换页 ----
// 触摸坐标和画面方向相反时改成 1（拖动时画面往手指反方向走就是反了）
#define TOUCH_FLIP_X 1      // v5.5.1 实测左右是反的
#define TOUCH_FLIP_Y 1      // 实机坐标确认：上下也反向；点按和手势使用同一校正
#define DRAG_START  16        // 手指移动超过这么多像素才开始拖
uint16_t *slideOld = nullptr, *slideNew = nullptr;
int16_t chordHalf[LCD_HEIGHT];   // 每一行在圆里的半宽（圆外不用算）
bool chordReady = false;
void drawNavFrame();

// v7.12.15 音乐页回到三列，但三列不等大：中间播放键放大、左右切歌键缩小。
// 关键是视觉尺寸和命中分区一一对齐——上一版"圆形优先 + 分区兜底"就是因为
// 圆的边缘越界吃掉了中列，才让中间反而更难按。
#define MUSIC_BTN_Y       332    // 三键圆心所在的 y
#define MUSIC_BTN_SIDE_X  125    // 左右键圆心到屏幕中心的距离（中间键在 CX）
#define MUSIC_BTN_R_SIDE   33    // 左右切歌键半径
#define MUSIC_BTN_R_MAIN   56    // 中间播放键半径
#define MUSIC_ZONE_HALF    88    // 中列半宽：分界 x = CX ± 88，中列 176px、左右各 145px
// 上下划作为同一动作的第二入口保留：上划=上一首（等同点左边），下划=下一首，结果一致不冲突。
#define MUSIC_SWIPE_PX     80    // 上下划触发距离（约 8mm）
#define MUSIC_SWIPE_GAP   300    // 两次滑动的最小间隔（毫秒），防同一次手势连续触发
uint32_t musicSwipeAt = 0;       // 最近一次滑动切歌的时刻
bool musicVerticalSwipe(int dx, int dy);   // 定义在下面，dragMove 先用到

// v7.8 音乐页：歌名/歌手图片栏 5/6；#Z,有会话,播放中,按钮位掩码。
void drawMusic() {
  gfx->fillScreen(C_BLACK);
  onWaitScreen = false;
  frameIsMap = false;
  printCentered("MUSIC", CX, 65, 4, C_CYAN);
  bool linked = bleConnected && bleAuthed;
  if (hidMusicMode && linked && !appleMedia.available) {
    printCentered("PHONE MEDIA KEYS", CX, 158, 2, C_WHITE);
    printCentered("OPEN MUSIC APP ON PHONE", CX, 210, 2, C_GREY);
  } else if (linked) {
    drawTextImg(5, 158, 0xFF);
    drawTextImg(6, 210, 0xBB);
  } else printCentered("PHONE OFFLINE", CX, 170, 3, C_GREY);
  bool showLyrics = linked && hidMusicMode && musicLyrics && appleMedia.available && imgs[12].showW > 0;
  if (showLyrics) drawTextImg(12, 242, 0xDD);
  const char *feedback[] = {"", "SENT", "PHONE RECEIVED", "DONE", "NO RESPONSE", "NO PLAYER", "HID SENT", "HID NOT READY", "HID SEND FAILED", "AMS SENT", "AMS SEND FAILED", "AMS QUEUED"};
  String state = linked && musicHave ? (musicPlaying ? "PLAYING" : "PAUSED") : "NO PLAYER";
  if (hidMusicMode) {
    state = !hidMediaReady() ? (appleMedia.controlMask() ? "AMS MEDIA READY" : "PAIR HID IN PHONE SETTINGS") : !appleMedia.available ? "HID READY / AMS UNAVAILABLE"
      : !appleMedia.playback.known ? "STATE UNKNOWN" : appleMedia.playback.state == 1 ? "PLAYING" : appleMedia.playback.state == 0 ? "PAUSED" : "SEEKING";
  }
  if (musicAck > 0 && musicAck <= 11) state = feedback[musicAck];
  printCentered(state, CX, showLyrics ? 272 : 257, 2, musicAck == 4 ? C_ORANGE : C_GREY);
  // v7.12.15 三列不等大：中间播放键半径 56，左右切歌键 33。
  // 每个键都完整落在自己的命中列里（左列 <145、中列 145~321、右列 >321），
  // 所以"看到哪个按哪个"和实际触发一定一致，不存在边缘越界。
  {
    const int y = MUSIC_BTN_Y;
    const bool enSide = hidMusicMode ? (hidMediaReady() || appleMedia.controlReady(0)) : linked && musicHave;
    const bool enMain = hidMusicMode ? (hidMediaReady() || appleMedia.controlReady(1)) : linked && musicHave;
    const uint16_t cs = enSide ? C_WHITE : C_GREY, cm = enMain ? C_WHITE : C_GREY;
    for (int k = 0; k < 2; k++) {                      // k=0 左（上一首） k=1 右（下一首）
      const int x = k ? CX + MUSIC_BTN_SIDE_X : CX - MUSIC_BTN_SIDE_X;
      const int btn = k ? 2 : 0;
      const int sign = k ? 1 : -1;
      aaDisc(x, y, MUSIC_BTN_R_SIDE, enSide && musicPressed == btn ? 0x0470 : enSide ? 0x19A7 : 0x1082);
      gfx->fillTriangle(x - sign * 9, y - 12, x - sign * 9, y + 12, x + sign * 8, y, cs);
      gfx->fillRect(x + sign * 12 - 2, y - 12, 5, 24, cs);
    }
    aaDisc(CX, y, MUSIC_BTN_R_MAIN, enMain && musicPressed == 1 ? 0x0470 : enMain ? 0x19A7 : 0x1082);
    if (hidMusicMode && !appleMedia.playback.known) {
      gfx->fillTriangle(CX - 24, y - 19, CX - 24, y + 19, CX + 1, y, cm);
      gfx->fillRect(CX + 9, y - 19, 7, 38, cm); gfx->fillRect(CX + 21, y - 19, 7, 38, cm);
    } else if (musicPlaying) {
      gfx->fillRect(CX - 17, y - 19, 11, 38, cm);
      gfx->fillRect(CX + 6, y - 19, 11, 38, cm);
    } else gfx->fillTriangle(CX - 12, y - 22, CX - 12, y + 22, CX + 22, y, cm);
  }
  if (hidMusicMode && appleMedia.available) {
    double duration = AppleMediaData::duration(appleMedia.values[3].text.c_str());
    if (duration > 0 && appleMedia.playback.known) {
      double elapsed = appleMedia.playback.elapsed + appleMedia.playback.rate * (millis() - appleMedia.playbackAt) / 1000.0;
      int sec = (int)constrain(elapsed, 0.0, duration), total = (int)duration;
      char time[32]; snprintf(time, sizeof(time), "%d:%02d / %d:%02d", sec/60, sec%60, total/60, total%60);
      printCentered(time, CX, 392, 2, C_GREY);
    }
  } else printCentered("SWIPE LEFT TO RETURN", CX, 402, 2, C_GREY);
  drawPageDots();
  needFlush = true;
}

// 拖动状态
bool dragging = false;
int dragTarget = 0, dragSign = 1;
int dragWeatherDetail = 0;
bool dragHoriz = true;
float dragP = 0, dragV = 0;                 // 新页面已经进来多少像素；速度（像素/毫秒）
unsigned long dragT = 0;

uint16_t *shownFrame() {
  if (fbBuf[1] && flushSrc) return flushSrc;
  return gfx->getFramebuffer();
}

static inline uint16_t dim565(uint16_t c, uint32_t k) {   // k: 0~32，32 = 原样
  uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
  return (uint16_t)(((r * k >> 5) << 11) | ((g * k >> 5) << 5) | (b * k >> 5));
}

// 画一个页面到画布（不改当前页）
void renderPage(int p, int detail) {
  int keep = page;
  int keepDetail = wxDetail;
  bool ks = sliding;
  page = p; sliding = false;
  if (p == 3) drawGInstrument();
  else if (p == 4) drawAltimeterPage();
  else if (p == 2) drawMusic();
  else if (p == 1) { wxDetail = detail; drawWeather(); }
  else if (inNav) drawNavFrame();
  else drawWaiting(bleConnected ? WAIT_READY : WAIT_NOLINK);
  page = keep; wxDetail = keepDetail; sliding = ks;
}

// 准备滑动：存下屏幕上的旧画面，在画布上画好目标页面存起来
bool slidePrepare(int target, int detail) {
  const size_t BYTES = (size_t)LCD_WIDTH * LCD_HEIGHT * 2;
  if (!slideOld) slideOld = (uint16_t *)heap_caps_malloc(BYTES, MALLOC_CAP_SPIRAM);
  if (!slideNew) slideNew = (uint16_t *)heap_caps_malloc(BYTES, MALLOC_CAP_SPIRAM);
  if (!slideOld || !slideNew) return false;
  if (!chordReady) {
    for (int y = 0; y < LCD_HEIGHT; y++) {
      float d = y + 0.5f - LCD_HEIGHT / 2.0f, r = LCD_WIDTH / 2.0f + 1;
      chordHalf[y] = d * d < r * r ? (int16_t)ceilf(sqrtf(r * r - d * d)) : 0;
    }
    chordReady = true;
  }
  if (fbBuf[1]) { flushWait(); xSemaphoreGive(flushDone); }   // 等正在推的那帧推完，旧画面才完整
  memcpy(slideOld, shownFrame(), BYTES);
  renderPage(target, detail);
  memcpy(slideNew, gfx->getFramebuffer(), BYTES);
  sliding = true;
  needFlush = false; frameIsMap = false;
  return true;
}

// 合成一帧：新页面已经进来 p 像素（盖在上面），旧页面往同方向退 30%、变暗，交界处一道阴影
void slideCompose(int p) {
  const int W = LCD_WIDTH, H = LCD_HEIGHT;
  if (p < 0) p = 0;
  if (p > (dragHoriz ? W : H)) p = dragHoriz ? W : H;
  uint16_t *fb = gfx->getFramebuffer();
  int full = dragHoriz ? W : H;
  int q = p * 3 / 10;                                   // 旧页面退后的距离
  uint32_t k0 = 32 - (uint32_t)(p * 13 / full);         // 旧页面整体亮度：100% → 约 60%
  const int SH = 22;                                    // 阴影宽度
  if (dragHoriz) {
    static uint8_t colK[LCD_WIDTH];
    for (int x = 0; x < W; x++) {
      int dist = dragSign > 0 ? x - p : (W - p - 1) - x;   // 离交界多远（旧页面这一侧）
      uint32_t k = k0;
      if (p > 0 && dist < SH) k = k * (14 + dist * 18 / SH) / 32;
      colK[x] = (uint8_t)k;
    }
    for (int y = 0; y < H; y++) {
      int h = chordHalf[y];
      if (!h) continue;
      int xa = max(0, W / 2 - h), xb = min(W, W / 2 + h);
      uint16_t *row = fb + (size_t)y * W;
      const uint16_t *o = slideOld + (size_t)y * W, *n = slideNew + (size_t)y * W;
      if (dragSign > 0) {                               // 新页面从左边进来
        int a = xa, b = min(p, xb);
        if (b > a) memcpy(row + a, n + (W - p) + a, (b - a) * 2);
        for (int x = max(p, xa); x < xb; x++) row[x] = colK[x] >= 32 ? o[x - q] : dim565(o[x - q], colK[x]);
      } else {                                          // 新页面从右边进来
        int a = max(W - p, xa), b = xb;
        if (b > a) memcpy(row + a, n + (a - (W - p)), (b - a) * 2);
        for (int x = xa; x < min(W - p, xb); x++) row[x] = colK[x] >= 32 ? o[x + q] : dim565(o[x + q], colK[x]);
      }
      // 新页面前沿一道细亮边，看得出是一张“卡片”盖过来
      if (p > 1 && p < W - 1) {
        int ex = dragSign > 0 ? p - 1 : W - p;
        if (ex >= xa && ex < xb) row[ex] = 0x4A69;
        int ex2 = ex + (dragSign > 0 ? -1 : 1);
        if (ex2 >= xa && ex2 < xb) row[ex2] = 0x2945;
      }
    }
  } else {
    for (int y = 0; y < H; y++) {
      int h = chordHalf[y];
      if (!h) continue;
      int xa = max(0, W / 2 - h), xb = min(W, W / 2 + h);
      uint16_t *row = fb + (size_t)y * W;
      bool isNew = dragSign > 0 ? y < p : y >= H - p;
      if (isNew) {
        int sy = dragSign > 0 ? y + (H - p) : y - (H - p);
        memcpy(row + xa, slideNew + (size_t)sy * W + xa, (xb - xa) * 2);
        int edge = dragSign > 0 ? p - 1 : H - p;                // 前沿细亮边
        if (p > 1 && p < H - 1 && (y == edge || y == edge + (dragSign > 0 ? -1 : 1))) {
          uint16_t ec = y == edge ? 0x4A69 : 0x2945;
          for (int x = xa; x < xb; x++) row[x] = ec;
        }
      } else {
        int sy = dragSign > 0 ? y - q : y + q;
        int dist = dragSign > 0 ? y - p : (H - p - 1) - y;
        uint32_t k = k0;
        if (p > 0 && dist < SH) k = k * (14 + dist * 18 / SH) / 32;
        const uint16_t *o = slideOld + (size_t)sy * W;
        for (int x = xa; x < xb; x++) row[x] = k >= 32 ? o[x] : dim565(o[x], k);
      }
    }
  }
  flushAsync();                                         // 两块画布轮流：推这一帧的同时画下一帧
  needFlush = false; frameIsMap = false;
}

// 换页完成
void slideCommit() {
  const size_t BYTES = (size_t)LCD_WIDTH * LCD_HEIGHT * 2;
  sliding = false; dragging = false;
  page = dragTarget;
  if (page == 1) wxDetail = dragWeatherDetail;
  pageAt = millis();
  memcpy(gfx->getFramebuffer(), slideNew, BYTES);
  needFlush = true; frameIsMap = false;
  if (page == 3 || page == 4) {
    onWaitScreen = false;
  } else if (page == 2) {
    onWaitScreen = false; musicDirty = true; pendingEvt = "T,M,Q";
    bgIdleAt = millis();                              // v7.12.16 刚进音乐页要重新计时，否则会立刻屏保
  } else if (page == 1) {
    onWaitScreen = false;
    wxDirty = false;
    if (!wxHave || millis() - wxAt > 15UL * 60 * 1000) { pendingEvt = "T,W"; wxAskAt = millis(); }
  } else {
    if (inNav) navDirty = true;
    else { riderPrevF = -1; riderPrevZ = -2; catForce = true; }
  }
}

// 没换成：回到原页面
void slideCancel() {
  sliding = false; dragging = false;
  renderPage(page, wxDetail);
  if (page == 3 || page == 4) onWaitScreen = false;
  else if (page == 2) musicDirty = true;
  else if (page == 1) wxDirty = false;
  else if (inNav) navDirty = true;
  else { onWaitScreen = true; catForce = true; }
  needFlush = true;
}

// 从 p0 顺势滑到 p1（先快后慢）；ms = 时长
void slideAnimate(float p0, float p1, int ms) {
  unsigned long t0 = millis();
  for (;;) {
    float t = (millis() - t0) / (float)ms;
    if (t >= 1) break;
    float e = 1 - (1 - t) * (1 - t) * (1 - t);         // ease-out
    slideCompose((int)(p0 + (p1 - p0) * e));
  }
  slideCompose((int)p1);
}

// 触摸向量统一换算：先修正芯片坐标的镜像，再按刷屏的逆旋转映射到画布。
// 位移和相对屏幕中心的点都使用这一个函数，避免旋转后点按与手势方向不一致。
void touchVectorToCanvas(float &dx, float &dy) {
  if (TOUCH_FLIP_X) dx = -dx;
  if (TOUCH_FLIP_Y) dy = -dy;
  float ox = dx, oy = dy;
  if (rotFree) { dx = ox * rotCosF + oy * rotSinF; dy = -ox * rotSinF + oy * rotCosF; }
  else if (screenRot == 1) { dx = oy; dy = -ox; }
  else if (screenRot == 2) { dx = -ox; dy = -oy; }
  else if (screenRot == 3) { dx = -oy; dy = ox; }
}

// 手指在拖：(dx, dy) = 从按下到现在的位移
void dragMove(int dx, int dy, unsigned long now) {
  float vx = dx, vy = dy;
  touchVectorToCanvas(vx, vy);
  dx = (int)lroundf(vx); dy = (int)lroundf(vy);
  if (!dragging) {
    if (page == 2 && musicVerticalSwipe(dx, dy)) return;   // v7.12.13 上下划切歌，不参与换页
    int threshold = page == 2 ? 36 : DRAG_START;
    if (abs(dx) < threshold && abs(dy) < threshold) return;
    dragHoriz = abs(dx) >= abs(dy);
    int d = dragHoriz ? dx : dy;
    dragSign = d > 0 ? 1 : -1;
    const auto next = FixedPageLayout::move(page, wxDetail, dragHoriz, dragSign);
    if (!next.allowed) return;
    dragTarget = next.page; dragWeatherDetail = next.detail;
    if (!slidePrepare(dragTarget, dragWeatherDetail)) return;
    dragging = true;
    dragP = 0; dragV = 0; dragT = now;
  }
  float p = (dragHoriz ? dx : dy) * dragSign;
  if (p < 0) p = 0;
  float dt = now - dragT;
  if (dt > 0) dragV = dragV * 0.5f + ((p - dragP) / dt) * 0.5f;
  dragP = p; dragT = now;
  slideCompose((int)p);
}

// 松手：拖过 30% 或者往前甩出去 → 顺势滑完；否则弹回
void dragEnd() {
  if (!dragging) return;
  int full = dragHoriz ? LCD_WIDTH : LCD_HEIGHT;
  bool go = dragP > full * 0.3f || (dragV > 0.35f && dragP > 24);
  if (dragV < -0.35f) go = false;                       // 往回甩：取消
  float target = go ? full : 0;
  float left = fabsf(target - dragP);
  int ms = 140 + (int)(260 * left / full);
  if (go && dragV > 0.5f) ms = max(140, (int)(ms * 0.75f));   // 甩得快就滑得快
  slideAnimate(dragP, target, ms);
  if (go) slideCommit(); else slideCancel();
}

// 来电等情况：直接放弃拖动
void dragAbort() {
  if (!dragging) return;
  sliding = false; dragging = false;
  if (page == 3 || page == 4) onWaitScreen = false;
  else if (page == 2) musicDirty = true; else if (page == 1) wxDirty = true; else if (inNav) navDirty = true;
}

// 将触摸点换算到画布坐标。
// v7.12.35：G 页去掉 CLEAR/SCALE 胶囊；v7.12.38：感应区改到屏幕中央（圆心 r≤100 圆内）。
// v7.12.45：**去掉长按**（骑行中一手按不稳、震动下 600ms 长按易失败，且瞬时姿态可能是歪的）——
// 改为中央 r≤110 圆内双击（两次短点，间隔 ≤G_DOUBLE_MS）：调 tareStable() 用 4 s 慢速均值定零点，
// 加速/压弯/颠簸中拒绝（NOT LEVEL），成功显示 ZEROED；单击显示 TAP AGAIN 等第二次。圆外点击无动作。
void gInstrumentTap(int x,int y,unsigned long holdMs=0) {
  float dx=x-CX,dy=y-CX;touchVectorToCanvas(dx,dy);x=lroundf(CX+dx);y=lroundf(CX+dy);
  const int gx=x-CX,gy=y-CX;
  if(gx*gx+gy*gy>G_HOLD_R*G_HOLD_R)return;
  const uint32_t now=millis();
  if(holdMs>=1200){gLastTapAt=0;return;}                  // v7.12.50：按住 ≥1.2 s 视为扶着屏幕，不算点击
  if(gLastTapAt&&uint32_t(now-gLastTapAt)<=G_DOUBLE_MS) {
    gLastTapAt=0;
    const int r=gEstimator.tareStable();
    snprintf(gZeroHint,sizeof(gZeroHint),"%s",r==0?"ZEROED":r==1?"NOT READY":"NOT LEVEL");
    gZeroHintUntil=now+(r==0?1500u:2000u);
    if(r==0){gOutput.clear();gOutput.lateral=0;gOutput.longitudinal=0;}   // 倾角零点、MAX 峰值全清
    if(page==4)drawAltimeterPage();else drawGInstrument();
  } else {
    gLastTapAt=now;
    snprintf(gZeroHint,sizeof(gZeroHint),"TAP AGAIN");
    gZeroHintUntil=now+G_DOUBLE_MS;
    if(page==4)drawAltimeterPage();else drawGInstrument();
  }
}

// v7.12.15 三列分区：左=上一首、中=播放/暂停、右=下一首。
// 纵向不限（整屏高都算），横向以 CX±88 分界——正好等于三个键视觉范围的间隙，
// 所以"看到哪个按哪个"与实际触发一致。
int musicButtonAt(int x, int y) {
  (void)y;
  float dx = x - CX, dy = y - CX;
  touchVectorToCanvas(dx, dy);
  x = lroundf(CX + dx);
  if (x < CX - MUSIC_ZONE_HALF) return 0;
  if (x > CX + MUSIC_ZONE_HALF) return 2;
  return 1;
}

// 把一次按键真正发给手机（原 musicTap 的主体）。
void musicSendTap(int button) {
  if (callOn || pairOn || !bleConnected || !bleAuthed) return;
  const int bx = CX + (button - 1) * 100, by = 335;
  if (hidMusicMode) {
    bool hidReady = hidMediaReady();
    if (!hidReady && !appleMedia.controlReady(button)) { musicAck = 7; musicAckUntil = millis() + 2500; musicDirty = true; return; }
    if (hidTapAt && millis() - hidTapAt < 120) return;
    hidTapAt = millis();
    if (!hidReady) {
      musicAck = appleMedia.control(button) ? 11 : 10; musicAckUntil = millis() + 2500; musicDirty = true; return;
    }
    if (!hidPulses.enqueue(button)) { musicAck = 8; musicAckUntil = millis() + 2500; musicDirty = true; }
    return; // no T,M,P/T/N: do not also control Apple Music through the App
  }
  if (!musicHave) { pendingEvt = String("T,M,H,") + bx + "," + by + "," + button; return; }
  pendingEvt = String("T,M,") + (button == 0 ? "P" : button == 1 ? "T" : "N") + "," + bx + "," + by + "," + button;
  musicAck = 1; musicAckUntil = millis() + 2500; musicDirty = true;
}

// 点击：抬手即发，落在哪一列就是哪个动作。
void musicTap(int x, int y) {
  if (dragging || page != 2 || callOn || pairOn) return;
  musicSendTap(musicButtonAt(x, y));
}

// 上下划切歌：向上=上一首(0)，向下=下一首(2)。同一次手势只触发一次。
void musicSwipe(int dy) {
  if (page != 2 || callOn || pairOn) return;
  if (millis() - musicSwipeAt < MUSIC_SWIPE_GAP) return;
  musicSwipeAt = millis();
  const int button = dy < 0 ? 0 : 2;
  musicPressed = button;                             // 点亮对应按钮作为反馈
  musicDirty = true;
  musicSendTap(button);
}

// 竖直方向够长、且明显比横向长（2*|dy| > 3*|dx|，超过约 56°）才算切歌手势。
// 返回 true 表示这次拖动已被当作切歌，不要再拿去换页。
bool musicVerticalSwipe(int dx, int dy) {
  const int ax = abs(dx), ay = abs(dy);
  if (ay < MUSIC_SWIPE_PX) return false;
  if (ay * 2 <= ax * 3) return false;
  musicSwipe(dy);
  return true;
}

// 固定页面不因导航距离自动跳转；音乐回执照常刷新。
void musicTick() {
  if (musicAckUntil && (long)(millis() - musicAckUntil) >= 0) {
    if (musicAck == 1) { musicAck = 4; musicAckUntil = millis() + 2500; }
    else { musicAck = 0; musicAckUntil = 0; }
    musicDirty = true;
  }
  if (page != 2 || callOn || pairOn || sliding) return;
  if (bgShowing) { bgTick(); musicDirty = false; return; }   // v7.12.18 屏保：只跑背景图节拍，不重绘界面
  if (musicDirty) { musicDirty = false; drawMusic(); }
  if (bgIdleAt && millis() - bgIdleAt >= BG_IDLE_MS) bgEnter();   // 闲置超时 → 整屏铺图
}

// 天气列共享请求和数据；保持用户手动选中的页面。
void weatherTick() {
  if (page != 1 || callOn || pairOn || sliding) return;
  unsigned long now = millis();
  // 还没数据或数据旧了：30 秒再要一次
  if (bleConnected && (!wxHave || now - wxAt > 15UL * 60 * 1000) && now - wxAskAt > 30000) { pendingEvt = "T,W"; wxAskAt = now; }
  if (wxDirty) { wxDirty = false; drawWeather(); }
}

void drawStaleOverlay() {
  drawRedRing();
  printCentered("NO DATA", CX, 412, 3, C_RED);
  needFlush = true;
}
