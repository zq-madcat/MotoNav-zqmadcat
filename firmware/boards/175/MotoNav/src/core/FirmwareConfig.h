#pragma once
// 版本、诊断选项及路口灯状态，保持原先位于 Arduino.h 之前的顺序。
#define FW_VERSION "v7.12.26-pages.175c.25"   // v7.12.26：G 页界面重做（带刻度的表盘、左右峰值指标、操作胶囊、倾角大字）
#include "../../TrafficLightLab.h"
TrafficLightLab trafficLightLab;
TrafficLightFrame trafficLightFrame;
uint32_t trafficLightPreviewUntil=0;
#define FPS_SELFTEST 0
#define FPS_SERIAL_DIAGNOSTICS 1

// 调试时想在串口监视器里看到每条收到的文字指令，把 0 改成 1
#define DEBUG_SERIAL 0

// 导航中超过这么久没收到任何消息（含心跳），就提示数据中断
#define STALE_MS 6000

// 三阶段的分界距离（米），可按需要调整
#define STAGE_FAR_M  500   // 超过这个距离：远处预告画面
#define STAGE_NEAR_M 100   // 小于等于这个距离：橙色警示
