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
  // v7.12.37 删除静止校正：up 被陀螺漂移带偏后，停车 5 秒也不会自动拉回（偏差保留，靠手动 tare 归零）。
  e.up=unit({0.02f,0,1});
  for(int i=0;i<56*5;i++)e.sample({0,0,1},{},1.f/56,Motion::Stopped);
  assert(e.available&&fabsf(e.longitudinal+0.02f)<0.005f);
  // v7.12.34：行驶中(Moving)不得把持续小力慢慢折进重力（静止校正已删，此条仍成立）。
  for(int i=0;i<56*60;i++)e.sample({0.005f,0,1},{},1.f/56,Motion::Moving);
  assert(e.available&&fabsf(e.longitudinal-0.005f)<0.0005f);
  // v7.12.39 即时初始化只看单帧模长：只有明显不像重力的帧（>1.6g，持续猛加速）会被跳过不初始化；
  // 普通 0.5g~1.6g 内的帧（即使带小加速度或运动状态未知）第一帧就会初始化——这就是「不做校准」的语义。
  for(Motion motion:{Motion::Moving,Motion::Unknown}) {
    e.reset();
    for(int i=0;i<56*5;i++)e.sample({1.5f,0,1},{},1.f/56,motion);
    assert(!e.initialized&&!e.available);
  }
  // 5 分钟残余陀螺零偏漂移：v7.12.37 删除静止校正后，停车 5 秒不再自动拉回；手动 tare 一次即可归零。
  for(int i=0;i<168;i++)e.sample({0,0,1},{},1.f/56,Motion::Stopped);
  for(int i=0;i<56*300;i++)e.sample({0,0,1},{0.08f,0.08f,0.08f},1.f/56,Motion::Moving);
  assert(fabsf(e.lateral)>0.1f||fabsf(e.longitudinal)>0.1f);
  for(int i=0;i<56*5;i++)e.sample({0,0,1},{0.08f,0.08f,0.08f},1.f/56,Motion::Stopped);
  assert(e.available&&(fabsf(e.lateral)>0.1f||fabsf(e.longitudinal)>0.1f));   // 不再自动恢复
  assert(e.tare());                                                             // 手动长按归零
  for(int i=0;i<56*3;i++)e.sample({0,0,1},{0.08f,0.08f,0.08f},1.f/56,Motion::Stopped);
  assert(e.available&&fabsf(e.lateral)<0.01f&&fabsf(e.longitudinal)<0.01f);
  for(Motion motion:{Motion::Moving})for(float force:{0.05f,0.1f,0.2f,0.3f}) {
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
  e.sample({0,0,1},{},std::numeric_limits<float>::quiet_NaN(),Motion::Stopped);
  assert(!e.initialized&&!e.available);
  for(int i=0;i<168;i++)e.sample({0,0,1},{},0.001f,Motion::Stopped);
  assert(!e.initialized);
  puts("PASS: trusted stop restores gravity without tilt; unknown motion preserves force");
}
