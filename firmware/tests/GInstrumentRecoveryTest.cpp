#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../boards/175/MotoNav/GInstrumentMath.h"
using namespace GInstrument;

// v7.12.37 删除自动静止校正：原 recoverTilt()（倾斜后停车靠静止校正恢复重力）、slowTilt() 与
// verticalRecovery() 都依赖该行为（或依赖它顺带做的 makeMount 姿态修正），已移除；
// 保留不依赖静止校正的 physicalAxes() 与 movingTilt()。
void physicalAxes() {
  Estimator e;assert(makeMount({0,0,1},{},1,0,e.mount));
  for(int i=0;i<168;i++)e.sample({0,0,1},{},1.f/56,Motion::Stopped);
  // Measured board axes: USB rear=-X, face=+Z. Forward=+X and right=-Y.
  e.sample({0.25f,-0.4f,1},{},1.f/56,Motion::Stopped);
  assert(e.available&&fabsf(e.longitudinal-0.25f)<0.001f&&fabsf(e.lateral-0.4f)<0.001f);
  e.sample({-0.3f,0.2f,1},{},1.f/56,Motion::Stopped);
  assert(fabsf(e.longitudinal+0.3f)<0.001f&&fabsf(e.lateral+0.2f)<0.001f);
  assert(makeMount({0,0,1},{},1,90,e.mount));
  e.sample({-0.2f,-0.3f,1},{},1.f/56,Motion::Stopped);
  assert(fabsf(e.longitudinal-0.3f)<0.001f&&fabsf(e.lateral-0.2f)<0.001f);
  // Screen-back reference is physically -Z when mounted upright, not the screen face.
  Estimator upright;assert(makeMount({1,0,0},{},0,0,upright.mount));
  for(int i=0;i<168;i++)upright.sample({1,0,0},{},1.f/56,Motion::Stopped);
  upright.sample({1,-0.2f,-0.3f},{},1.f/56,Motion::Stopped);
  assert(upright.available&&fabsf(upright.longitudinal-0.3f)<0.001f&&fabsf(upright.lateral-0.2f)<0.001f);
  // A vertical dashboard is valid too: the screen back resolves the vertical USB reference.
  assert(makeMount({1,0,0},{},1,0,upright.mount));
  upright.sample({1,-0.2f,-0.3f},{},1.f/56,Motion::Stopped);
  assert(upright.available&&fabsf(upright.longitudinal-0.3f)<0.001f&&fabsf(upright.lateral-0.2f)<0.001f);
}

void movingTilt() {
  Estimator e;e.mount={{1,0,0},{},1,0,true};
  for(int i=0;i<168;i++)e.sample({0,0,1},{},1.f/56,Motion::Stopped);
  for(int i=1;i<=28;i++) {
    float a=i*(20.0f/28)*0.01745329252f;
    e.sample({sinf(a),0,cosf(a)},{0,-40,0},1.0f/56,Motion::Unknown);
  }
  // Real force after a tilt must survive while the vehicle is moving or speed is unknown.
  // v7.12.43：互补滤波 upPullBand=0.02 g 内（如 0.2 g，|a|=1.0198）的持续力会被缓慢折入重力，
  // 这里用 band 外的 0.25 g（|a|=1.0308）验证不被折入。
  for(int i=0;i<56*20;i++)e.sample({0.5769f,0,0.8545f},{},1.0f/56,Motion::Unknown);
  assert(e.available&&fabsf(e.longitudinal-0.25f)<0.005f);
}

int main(int argc,char **argv) {
  if(argc==1||!strcmp(argv[1],"axes"))physicalAxes();
  if(argc==1)movingTilt();
  puts("PASS: sustained acceleration and USB-rear physical axes (v7.12.37: 静止校正相关用例已删)");
}
