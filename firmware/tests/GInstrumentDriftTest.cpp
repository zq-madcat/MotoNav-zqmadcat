#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include "../boards/175/MotoNav/GInstrumentMath.h"
using namespace GInstrument;

int main() {
  Estimator e;assert(makeMount({0,0,1},{},1,0,e.mount));
  for(int i=0;i<168;i++)e.sample({0,0,1},{},1.f/56,Motion::Stopped);
  // v7.12.43（方案 A）互补滤波：up 被陀螺漂移带偏 ~1.15° 后，静止时被缓慢拉回重力（τ≈15 s）。
  // 5 秒只拉回约 28%（偏差还在但明显变小）；再跑 60 秒基本归位。
  e.up=unit({0.02f,0,1});
  for(int i=0;i<56*5;i++)e.sample({0,0,1},{},1.f/56,Motion::Stopped);
  assert(e.available&&fabsf(e.longitudinal)<0.0175f&&fabsf(e.longitudinal)>0.008f);
  for(int i=0;i<56*60;i++)e.sample({0,0,1},{},1.f/56,Motion::Stopped);
  assert(e.available&&fabsf(e.longitudinal)<0.002f);
  // v7.12.43 方案 A 的固有代价：|a| 贴 1g 的持续小力（0.005 g）分不清重力还是加速度，会被慢慢折进重力；
  // 但 0.3 g 的持续加速（|a|=1.044，超出 upPullBand）权重为 0，不折入。
  {Estimator s;assert(makeMount({0,0,1},{},1,0,s.mount));
   for(int i=0;i<168;i++)s.sample({0,0,1},{},1.f/56,Motion::Stopped);
   for(int i=0;i<56*60;i++)s.sample({0.005f,0,1},{},1.f/56,Motion::Moving);
   assert(s.available&&fabsf(s.longitudinal)<0.001f);}
  {Estimator s;assert(makeMount({0,0,1},{},1,0,s.mount));
   for(int i=0;i<168;i++)s.sample({0,0,1},{},1.f/56,Motion::Stopped);
   for(int i=0;i<56*60;i++)s.sample({0.3f,0,1},{},1.f/56,Motion::Moving);
   assert(s.available&&fabsf(s.longitudinal-0.3f)<0.005f);}
  // v7.12.39 即时初始化只看单帧模长：只有明显不像重力的帧（>1.6g，持续猛加速）会被跳过不初始化；
  // 普通 0.5g~1.6g 内的帧（即使带小加速度或运动状态未知）第一帧就会初始化——这就是「不做校准」的语义。
  for(Motion motion:{Motion::Moving,Motion::Unknown}) {
    e.reset();
    for(int i=0;i<56*5;i++)e.sample({1.5f,0,1},{},1.f/56,motion);
    assert(!e.initialized&&!e.available);
  }
  // 5 分钟残余陀螺零偏漂移：v7.12.43 起被互补滤波按在稳态（≈漂移率×τ），不再越漂越远。
  for(int i=0;i<168;i++)e.sample({0,0,1},{},1.f/56,Motion::Stopped);
  for(int i=0;i<56*300;i++)e.sample({0,0,1},{0.08f,0.08f,0.08f},1.f/56,Motion::Moving);
  assert(e.available&&fabsf(e.lateral)<0.05f&&fabsf(e.longitudinal)<0.05f);
  assert(e.tare());                                                             // 手动长按归零
  for(int i=0;i<56*3;i++)e.sample({0,0,1},{0.08f,0.08f,0.08f},1.f/56,Motion::Stopped);
  assert(e.available&&fabsf(e.lateral)<0.01f&&fabsf(e.longitudinal)<0.01f);
  // v7.12.43：force 加大到 band 外（0.25/0.3 g → |a|≥1.031，权重 0）才不会被折进重力。
  for(Motion motion:{Motion::Moving})for(float force:{0.25f,0.3f}) {
    Estimator t;assert(makeMount({0,0,1},{},1,0,t.mount));
    for(int i=0;i<168;i++)t.sample({0,0,1},{},1.f/56,Motion::Stopped);
    for(int i=1;i<=56;i++) {
      float angle=(20.f*i/56)*0.01745329252f;
      t.sample({sinf(angle),0,cosf(angle)},{0,-20,0},1.f/56,motion);
    }
    const Vec up{ sinf(20.f*0.01745329252f),0,cosf(20.f*0.01745329252f) };
    const Vec forward=unit(horizontal({1,0,0},up));
    const Vec a=add(up,mul(forward,force));
    for(int i=0;i<56*60;i++)t.sample(a,{},1.f/56,motion);
    assert(t.available&&fabsf(t.longitudinal-force)<fmaxf(0.005f,force*0.05f)&&fabsf(t.lateral)<0.01f);
  }
  // Installation angle and yaw must not exchange the longitudinal and lateral channels.
  for(float pitch:{0.f,45.f,85.f,90.f})for(int yaw:{0,35,90}) {
    const float radians=pitch*0.01745329252f;
    const Vec up{sinf(radians),0,cosf(radians)};
    Estimator t;assert(makeMount(up,{},1,yaw,t.mount));
    for(int i=0;i<168;i++)t.sample(up,{},1.f/56,Motion::Stopped);
    Vec forward=t.mount.forward,right=unit(cross(forward,up));
    for(int axis=0;axis<2;axis++)for(float force:{-0.3f,0.3f}) {
      t.sample(add(up,mul(axis?right:forward,force)),{},1.f/56,Motion::Unknown);
      assert(t.available);
      assert(fabsf(t.longitudinal-(axis?0:force))<0.01f&&fabsf(t.lateral-(axis?force:0))<0.01f);
    }
  }
  // v7.12.44（方案 B）静止时零偏慢速跟踪：温漂把陀螺零偏从 0.2 漂到 0.5 dps，静止 ~2 分钟后 runtimeBias 跟上，
  // bodyUp（倾角零点）不动、气泡被 A 拉回中心。只改 runtimeBias、不碰 bodyUp / up（区别于 v7.12.37 被否的自动静止校正）。
  {
    Estimator b;assert(makeMount({0,0,1},{0.2f,0,0},1,0,b.mount));
    for(int i=0;i<168;i++)b.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Stopped);
    const Vec body0=b.bodyUp;
    assert(fabsf(b.runtimeBias.x-0.2f)<0.01f);
    for(int i=0;i<56*120;i++)b.sample({0,0,1},{0.5f,0,0},1.f/56,Motion::Stopped);
    assert(fabsf(b.runtimeBias.x-0.5f)<0.06f&&b.runtimeBias.x>0.25f);
    assert(norm(add(b.bodyUp,mul(body0,-1)))<0.001f);
    assert(b.available&&fabsf(b.lateral)<0.05f);
  }
  // 方案 B 只在静止时动作：车在转（|w−bias| 超 biasRateMax）或加速度偏离 1 g（超 upPullBand）时 bias 保持原值。
  {
    Estimator mv;assert(makeMount({0,0,1},{0.2f,0,0},1,0,mv.mount));
    for(int i=0;i<168;i++)mv.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Stopped);
    for(int i=0;i<56*30;i++)mv.sample({0,0,1},{5.0f,0,0},1.f/56,Motion::Moving);
    assert(fabsf(mv.runtimeBias.x-0.2f)<0.001f);
    Estimator ac;assert(makeMount({0,0,1},{0.2f,0,0},1,0,ac.mount));
    for(int i=0;i<168;i++)ac.sample({0,0,1},{0.2f,0,0},1.f/56,Motion::Stopped);
    for(int i=0;i<56*30;i++)ac.sample({0.3f,0,1},{0.2f,0,0},1.f/56,Motion::Moving);
    assert(fabsf(ac.runtimeBias.x-0.2f)<0.001f);
  }
  e.sample({0,0,1},{},std::numeric_limits<float>::quiet_NaN(),Motion::Stopped);
  assert(!e.initialized&&!e.available);
  for(int i=0;i<168;i++)e.sample({0,0,1},{},0.001f,Motion::Stopped);
  assert(!e.initialized);
  puts("PASS: trusted stop restores gravity without tilt; unknown motion preserves force");
}
