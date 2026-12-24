#pragma once
// v7.12.41 重启取证（diagnostics）：
// 目标：导航中偶发重启时，能区分 brownout(9) / panic(4) / 看门狗(5/6/7) / 电源毛刺(14) / 软件复位(3)。
//   - esp_reset_reason() 只在本次启动有效，原固件仅在 setup 串口打印一次且不保存 → 事后无法补读。
//   - 运行中把 uptime/page/inNav/电量 写进 RTC_NOINIT 内存（不写 flash，每秒一次）；
//     复位（软复位/WDT/brownout）后 RTC 内存通常保留，可读出"重启前跑到第几秒、在哪个页面"。
//   - 每次启动再把「本次复位原因 + 上一段运行快照」写 NVS 键 "rdrec"（每启动只写一次），彻底断电也不丢。
//   - 显示在等待页底部：RST [原因] P[页]N [分钟]m [电量]%
//       P0=导航/首页 P1=天气 P2=音乐 P3=G 页；N=重启时正在导航；分钟=上一段运行时长（分钟）。
// 本文件只被 MotoNav.ino 包含一次（在 HomePage.h 之前），不要放进 tests 编译。
#include <Arduino.h>
#include <Preferences.h>
#include <esp_attr.h>
#include <esp_system.h>

#define RD_MAGIC 0x52445331UL   // 'RDS1'

RTC_NOINIT_ATTR uint32_t rdMagic;
RTC_NOINIT_ATTR uint32_t rdUptimeSec;
RTC_NOINIT_ATTR uint8_t  rdPage;
RTC_NOINIT_ATTR uint8_t  rdNav;
RTC_NOINIT_ATTR uint8_t  rdBatPct;
RTC_NOINIT_ATTR uint16_t rdBatMv;

// 本次启动读到的"上一次运行"记录（给界面显示 / 串口打印）
uint8_t  rdReason = 0;        // 本次启动的复位原因（esp_reset_reason()）
uint8_t  rdPrevHave = 0;      // 0 = 无任何记录（首次烧录 / NVS 被清）
uint8_t  rdPrevPage = 255;
uint8_t  rdPrevNav = 0;
uint8_t  rdPrevBatPct = 255;
uint16_t rdPrevBatMv = 0;
uint32_t rdPrevUptime = 0;
uint8_t  rdPrevFromRtc = 0;   // 1 = 快照来自 RTC 内存（最新），0 = 来自 NVS（可能是更早一次）

// 异常复位判定（用于显示变红）：非上电(1)、非软件复位(3)、非深睡唤醒(8)
static inline bool rdAbnormal(uint8_t r) { return !(r == 1 || r == 3 || r == 8); }

static void rdSaveRecord() {
  uint8_t buf[12] = {};
  buf[0] = rdReason;
  buf[1] = rdPrevPage;
  buf[2] = rdPrevNav;
  buf[3] = rdPrevBatPct;
  buf[4] = uint8_t(rdPrevBatMv);
  buf[5] = uint8_t(rdPrevBatMv >> 8);
  memcpy(buf + 6, &rdPrevUptime, 4);
  Preferences p;
  if (p.begin("motonav", false)) { p.putBytes("rdrec", buf, 12); p.end(); }
}

// 在 setup() 的 Serial.begin() 之后尽早调用：必须在任何其它复位前采到本次 reason。
void resetDiagBegin() {
  rdReason = (uint8_t)esp_reset_reason();
  if (rdMagic == RD_MAGIC) {
    // 运行中重启（软复位/WDT/brownout）：RTC 内存保留了上一段运行的现场
    rdPrevHave = 1; rdPrevFromRtc = 1;
    rdPrevUptime = rdUptimeSec; rdPrevPage = rdPage; rdPrevNav = rdNav;
    rdPrevBatPct = rdBatPct; rdPrevBatMv = rdBatMv;
  } else {
    // 冷启动（断电/烧录后）：退回 NVS 里保存的上一次启动留下的记录
    Preferences p;
    if (p.begin("motonav", true)) {
      if (p.getBytesLength("rdrec") == 12) {
        uint8_t buf[12] = {};
        if (p.getBytes("rdrec", buf, 12) == 12) {
          rdPrevHave = 1;
          rdPrevPage = buf[1]; rdPrevNav = buf[2]; rdPrevBatPct = buf[3];
          rdPrevBatMv = uint16_t(buf[4]) | (uint16_t(buf[5]) << 8);
          memcpy(&rdPrevUptime, buf + 6, 4);
        }
      }
      p.end();
    }
  }
  // 开启新会话（RTC 快照清零，随后 loop 每秒刷新）
  rdMagic = RD_MAGIC;
  rdUptimeSec = 0; rdPage = 0; rdNav = 0; rdBatPct = 255; rdBatMv = 0;
  rdSaveRecord();
  Serial.printf("RESETDIAG this=%u prevHave=%u prevUp=%lus prevPage=%u prevNav=%u prevBat=%u%%/%umV src=%s\n",
    rdReason, rdPrevHave, (unsigned long)rdPrevUptime, rdPrevPage, rdPrevNav,
    rdPrevBatPct, rdPrevBatMv, rdPrevFromRtc ? "rtc" : "nvs");
}
