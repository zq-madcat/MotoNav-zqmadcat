#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <limits>
#include <initializer_list>
#include "../boards/175/MotoNav/InstrumentCommands.h"
#include "../boards/175/MotoNav/GInstrumentMath.h"
#include "../boards/175/MotoNav/BootTone.h"
using namespace GInstrument;
int main(){
  int a=-1,b=-1;
  assert(InstrumentCommands::pair("BS,1,20","BS,",a,b)&&a==1&&b==20);
  for(const char *bad:{"BS,4294967297,20","BS,1,4294967316","BS,-1,20","BS,+1,20","BS, 1,20","BS,1,20x","BS,1,","BS,,20","BS,00000,20"})
    assert(!InstrumentCommands::pair(bad,"BS,",a,b));
  Estimator hardware;assert(makeMount({-0.079f,-0.088f,0.998f},{},1,0,hardware.mount));
  for(int i=0;i<168;i++)hardware.sample({-0.079f+(i%3-1)*0.001f,-0.088f,0.998f},{4.1f+(i%5-2)*0.04f,2.1f+(i%3-1)*0.04f,0.25f+(i%5-2)*0.06f},1.f/56,Motion::Stopped);
  assert(hardware.available&&fabsf(hardware.runtimeBias.x-4.1f)<0.02f&&fabsf(hardware.lateral)<0.01f&&fabsf(hardware.longitudinal)<0.01f);
  hardware.reset();for(int i=0;i<336;i++)hardware.sample({0,0,1},{4.1f+(i%2?2:-2),2.1f,0.25f},1.f/56,Motion::Stopped);
  // v7.12.30：挂载有效即快速初始化（不再要求逐帧安静）；交替 ±2dps 视为震动可容忍，均值稳定后被静止校正采纳。
  assert(hardware.initialized&&fabsf(hardware.runtimeBias.x-4.1f)<0.05f);
  hardware.reset();for(int i=0;i<336;i++)hardware.sample({0.3f,0,1},{4.1f,2.1f,0.25f},1.f/56,Motion::Stopped);assert(!hardware.initialized);
  Estimator e;assert(makeMount({0,0,1},{},1,0,e.mount));
  for(int i=0;i<168;i++)e.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Stopped);
  assert(e.available&&fabsf(e.lateral)<0.001f&&fabsf(e.longitudinal)<0.001f);
  // Sustained horizontal acceleration is not folded into the gravity estimate.
  for(int i=0;i<56*20;i++)e.sample({0.3f,0.2f,1},{0.2f,0,0},1.f/56,Motion::Unknown);
  assert(e.available&&fabsf(e.lateral+0.2f)<0.005f&&fabsf(e.longitudinal-0.3f)<0.005f);
  // Roll the bike 30 degrees with the matching gravity trace; static lean is zero.
  for(int i=1;i<=56;i++){
    float angle=i*(30.0f/56)*0.01745329252f;
    e.sample({0,sinf(angle),cosf(angle)},{30.2f,0,0},1.f/56,Motion::Stopped);
  }
  for(int i=0;i<56*5;i++)e.sample({0,0.5f,0.8660254f},{0.2f,0,0},1.f/56,Motion::Stopped);
  assert(e.available&&fabsf(e.lateral)<0.01f&&fabsf(e.longitudinal)<0.01f);
  // v7.12.23 压弯倾角：直立静止为 0；绕前向轴滚 30° 读数为 +30°（约定正 = 右压）。
  // v7.12.37 删除静止校正：停车 4 秒后车体竖直轴不再被改写，倾角保持 30°（以前会被归零）。
  Estimator roll;assert(makeMount({0,0,1},{},1,0,roll.mount));
  for(int i=0;i<168;i++)roll.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Stopped);
  assert(roll.available&&fabsf(roll.lean)<0.001f);
  for(int i=1;i<=56;i++){
    float a=i*(30.0f/56)*0.01745329252f;
    roll.sample({0,sinf(a),cosf(a)},{30.2f,0,0},1.f/56,Motion::Unknown);
  }
  assert(roll.available&&fabsf(roll.lean*57.2957795f-30.0f)<1.5f);
  for(int i=0;i<56*4;i++)roll.sample({0,0.5f,0.8660254f},{0.2f,0,0},1.f/56,Motion::Stopped);
  assert(roll.available&&fabsf(roll.lean*57.2957795f-30.0f)<1.5f);
  // v7.12.30 A 快速初始化：挂载有效即开始累计 ~0.5 秒加速度/陀螺均值，不再等 motion==Stopped 或绝对静止。
  Estimator hot;assert(makeMount({0,0,1},{0.2f,0,0},1,0,hot.mount));
  for(int i=0;i<27;i++)hot.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Moving);
  assert(!hot.initialized);
  for(int i=0;i<4;i++)hot.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Moving);
  assert(hot.initialized&&hot.available&&fabsf(hot.lean)<0.001f&&fabsf(hot.runtimeBias.x-0.2f)<0.02f);
  for(int i=1;i<=56;i++){float a=i*(30.0f/56)*0.01745329252f;
    hot.sample({0,sinf(a),cosf(a)},{30.2f,0,0},1.f/56,Motion::Moving);}
  assert(hot.available&&fabsf(hot.lean*57.2957795f-30.0f)<1.5f);
  for(int i=0;i<56*4;i++)hot.sample({0,0.5f,0.8660254f},{0.2f,0,0},1.f/56,Motion::Stopped);
  assert(hot.available&&fabsf(hot.lean*57.2957795f-30.0f)<1.5f);   // v7.12.37：停车不再归零
  // v7.12.30 B 抗振均值判据：交替抖动的陀螺/加速度仍算静止；持续斜坡加速不算。
  {Estimator sta;bool okB=false;
   for(int i=0;i<168;i++){float j=(i%2)?1.f:-1.f;okB=sta.stationary({0,j*0.05f,1},{4.1f+2*j,2.1f,0.25f});}
   assert(okB);
   sta.resetQuiet();bool drift=false;
   for(int i=0;i<168;i++){float f=i*(0.18f/168);drift=sta.stationary({0,f,1},{0,0,0});}
   assert(!drift);}
  // v7.12.30 C / v7.12.37：bodyGen 在首次无零点初始化（及手动 tare/校准）更新 bodyUp 时递增，上层据此写 NVS。
  {Estimator cg;assert(makeMount({0,0,1},{},1,0,cg.mount));
   for(int i=0;i<400;i++)cg.sample({0,0,1},{},1.f/56,Motion::Stopped);
   assert(cg.bodyGen>0&&fabsf(cg.bodyUp.z-1)<0.01f);}
  // v7.12.31 手动归零同时把 up 对齐低通加速度 → 黄点（lateral/longitudinal）回中心并保持。
  {Estimator gt;assert(makeMount({0,0,1},{},1,0,gt.mount));
   for(int i=0;i<168;i++)gt.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Stopped);
   gt.up=unit({0,0.06f,1});                     // 模拟陀螺积分漂移后的 up 偏斜
   gt.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Stopped);
   assert(fabsf(gt.lateral)>0.03f);             // 漂移让 G 点偏离中心
   assert(gt.tare());
   gt.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Stopped);
   assert(gt.available&&fabsf(gt.lateral)<0.005f&&fabsf(gt.longitudinal)<0.005f);}
  // v7.12.25 手动归零：倾斜 30° 中 tare 后当前读数为 0°；滚回直立后显示 -30°（零点就是 tare 那一刻的姿态）。
  Estimator zero;assert(makeMount({0,0,1},{},1,0,zero.mount));
  for(int i=0;i<168;i++)zero.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Stopped);
  for(int i=1;i<=56;i++){float a=i*(30.0f/56)*0.01745329252f;zero.sample({0,sinf(a),cosf(a)},{30.2f,0,0},1.f/56,Motion::Moving);}
  assert(zero.available&&fabsf(zero.lean*57.2957795f-30.0f)<1.5f);
  assert(zero.tare()&&fabsf(zero.lean)<0.0001f);
  for(int i=0;i<56;i++)zero.sample({0,0,1},{-29.8f,0,0},1.f/56,Motion::Moving);
  assert(zero.available&&fabsf(zero.lean*57.2957795f+30.0f)<1.5f);
  // A new startup on the side stand initializes from current gravity, not saved up.
  e.reset();for(int i=0;i<168;i++)e.sample({0,0.5f,0.8660254f},{0.4f,0,0},1.f/56,Motion::Stopped);
  assert(e.available&&fabsf(e.longitudinal)<0.005f&&fabsf(e.runtimeBias.x-0.4f)<0.001f);
  auto savedForward=e.mount.forward;e.reset();assert(e.mount.valid&&e.mount.forward.x==savedForward.x&&!e.initialized);
  for(int i=0;i<168;i++)e.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Stopped);assert(e.available);
  e.sample({4,0,1},{},1.f/56,Motion::Stopped);assert(!e.available&&!e.initialized);
  e.sample({std::numeric_limits<float>::quiet_NaN(),0,1},{},1.f/56,Motion::Stopped);assert(!e.available);
  e.sample({0,0,1},{512,0,0},1.f/56,Motion::Stopped);assert(!e.available);
  for(int i=0;i<168;i++)e.sample({0.3f,0,1},{5,0,0},1.f/56,Motion::Stopped);assert(!e.initialized);
  Mount m;assert(!makeMount({0,0,1},{},0,0,m));
  assert(makeMount({0,0,1},{},1,90,m));assert(fabsf(m.forward.y+1)<0.001f);
  assert(!makeMount({0,0,1},{},3,0,m));assert(!makeMount({0,0,1},{},1,360,m));
  int peak=0,nonzero=0;for(int i=0;i<BootTone::frames;i++){int n=abs(BootTone::sample(i));if(n>peak)peak=n;if(n)nonzero++;}
  assert(peak<=7000&&peak>6000&&nonzero>4000);assert(BootTone::sample(0)==0&&BootTone::sample(5599)==0);
  assert(BootTone::sample(2600)==0&&BootTone::sample(2750)==0);
  puts("PASS: stationary, sustained acceleration, gyro lean, side-stand startup, bias, saturation, degenerate mounts, boot envelope");
}
