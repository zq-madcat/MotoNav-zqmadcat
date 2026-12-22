#pragma once
#include <cmath>
#include <cstdint>
namespace GInstrument {
constexpr float gravity = 9.80665f;
enum class Motion : uint8_t { Stopped=0, Moving=1, Unknown=2 };
struct Vec { float x=0,y=0,z=0; };
inline Vec add(Vec a,Vec b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Vec mul(Vec a,float k){return {a.x*k,a.y*k,a.z*k};}
inline float dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec cross(Vec a,Vec b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline float norm(Vec a){return sqrtf(dot(a,a));}
inline Vec unit(Vec a){float n=norm(a);return n>0.0001f?mul(a,1/n):Vec{};}
inline Vec horizontal(Vec a,Vec up){return add(a,mul(up,-dot(a,up)));}
struct Mount { Vec forward{},bias{}; int ref=1,angle=0; bool valid=false; };
// Values are in sensor coordinates, independent of display rotation.
inline bool makeMount(Vec up,Vec bias,int ref,int angle,Mount &out){
  if(ref<0||ref>2||angle<0||angle>359)return false;
  // 1.75C measured axes: USB points -X, screen face +Z; USB-rear right is -Y.
  Vec axis=ref==0?Vec{0,0,-1}:ref==1?Vec{1,0,0}:Vec{0,-1,0};
  Vec f=horizontal(axis,up);
  // USB can point down on a vertical dash; screen-back preserves the forward limit there.
  if(norm(f)<0.15f&&ref==1)f=horizontal({0,0,up.x<0?1.0f:-1.0f},up);
  if(norm(f)<0.15f)return false;
  f=unit(f);float a=angle*0.01745329252f;
  out={add(mul(f,cosf(a)),mul(cross(f,up),sinf(a))),bias,ref,angle,true};return true;
}
struct Estimator {
  Mount mount{};Vec runtimeBias{},up{},meanA{},meanW{},firstA{},firstW{};int stable=0;float gyroM2=0;
  float quietSeconds=0;
  bool initialized=false,available=false;float lateral=0,longitudinal=0;
  // v7.12.23 压弯倾角：bodyUp 是车体竖直轴（静止观察到的重力方向，传感器坐标，不随压弯改变），
  // 当前重力 up 在车体右轴上的投影取反正弦即侧倾角；lean 正 = 向右压，弧度。
  Vec bodyUp{};float lean=0;
  // v7.12.31：加速度低通（τ≈0.35s）。手动归零时用它当重力方向，G 点（a−up 的投影）随之回中心。
  Vec aFilt{};bool aFiltValid=false;
  // v7.12.30 A：快速初始化窗口（挂载有效时用 ~0.5 秒加速度/陀螺均值定初始重力与零偏，不再等绝对静止）。
  Vec quickA{},quickW{};float quickT=0;int quickN=0;Motion quickMotion=Motion::Unknown;
  // v7.12.30 B：抗振均值静止判据的中点快照（前半窗均值）。
  Vec midA{},midW{};bool midSet=false;
  // v7.12.30 C：bodyUp 被静止校正/手动归零/校准更新时递增（上层据此写 NVS）。
  uint32_t bodyGen=0;
  void resetQuiet(){stable=0;meanA={};meanW={};gyroM2=0;quietSeconds=0;midA={};midW={};midSet=false;}
  void reset(){initialized=false;available=false;lean=0;quickA={};quickW={};quickT=0;quickN=0;quickMotion=Motion::Unknown;aFiltValid=false;aFilt={};resetQuiet();}
  // v7.12.25 手动一键归零：把此刻的重力方向当车体竖直（当前姿态记为 0°），压弯/歪停时也能用。
  // v7.12.31：同时把 up 校正到低通加速度方向（= 当前重力实测），G 点（a−up 投影）随之回中心并保持。
  bool tare(){if(!initialized||!mount.valid)return false;if(aFiltValid)up=unit(aFilt);bodyUp=up;lean=0;++bodyGen;resetQuiet();return true;}
  // v7.12.30 B 抗振静止判据：不再看相邻样本差/方差（发动机振动会把它们打散），改为看均值——
  // 单帧明显离谱（冲击/大角速度）或逐帧偏离均值过大（真在转/在加速）才清窗；满 168 帧（3 秒）要求：
  // 均值模长≈1g、均值陀螺<15dps（工厂零偏可大）、后半窗均值与前半窗一致（方向没在变）。
  bool stationary(Vec a,Vec w){
    if(!(fabsf(norm(a)-1)<0.25f)||norm(w)>60.0f){resetQuiet();return false;}
    if(!stable){firstA=a;firstW=w;}
    else if(norm(add(a,mul(meanA,-1)))>0.08f||norm(add(w,mul(meanW,-1)))>5.0f){resetQuiet();return false;}
    ++stable;meanA=add(meanA,mul(add(a,mul(meanA,-1)),1.0f/stable));
    Vec delta=add(w,mul(meanW,-1));meanW=add(meanW,mul(delta,1.0f/stable));
    gyroM2+=dot(delta,add(w,mul(meanW,-1)));
    if(stable==84){midA=meanA;midW=meanW;midSet=true;}
    if(stable<168)return false;
    bool ok=midSet&&fabsf(norm(meanA)-1)<0.035f&&norm(meanW)<15.0f
            &&norm(add(meanA,mul(midA,-1)))<0.02f&&norm(add(meanW,mul(midW,-1)))<0.35f;
    if(!ok)resetQuiet();
    return ok;
  }
  void sample(Vec a,Vec w,float dt=1.0f/56,Motion motion=Motion::Unknown){
    available=false;
    if(!std::isfinite(norm(a))||!std::isfinite(norm(w))||!std::isfinite(dt)||dt<=0||dt>0.1f||fabsf(a.x)>=3.99f||fabsf(a.y)>=3.99f||fabsf(a.z)>=3.99f||fabsf(w.x)>=511||fabsf(w.y)>=511||fabsf(w.z)>=511){reset();return;}
    // v7.12.31：加速度低通（τ≈0.35s @56Hz），供手动归零对齐重力用。
    if(!aFiltValid){aFilt=a;aFiltValid=true;}
    else aFilt=add(aFilt,mul(add(a,mul(aFilt,-1)),0.06f));
    if(!initialized){
      if(mount.valid){
        // v7.12.30 A 快速初始化：挂载有效就立刻开始累计，不再要求 motion==Stopped 或 3 秒绝对静止。
        // 用 ~0.5 秒的加速度矢量均值做初始重力（发动机振动被平均掉）；陀螺零偏优先取校准保存值，
        // 未保存（极小）时取窗口均值。直行/静止时准；若在压弯中进入，当前姿态会被当成零点。
        if(motion!=quickMotion){quickA={};quickW={};quickT=0;quickN=0;quickMotion=motion;}
        quickA=add(quickA,a);quickW=add(quickW,w);++quickN;quickT+=dt;
        if(quickT<0.5f)return;
        Vec ma=mul(quickA,1.0f/quickN),mw=mul(quickW,1.0f/quickN);
        quickA={};quickW={};quickT=0;quickN=0;
        if(fabsf(norm(ma)-1)>=0.015f)return;   // 明显不是纯重力（持续加速等）：重新累计下一窗
        up=unit(ma);
        runtimeBias=norm(mount.bias)>0.05f?mount.bias:mw;
        initialized=true;
        if(norm(bodyUp)<0.5f)bodyUp=up;        // 本次开机还没静止观测过（也没存过零点）：先用当前姿态
        resetQuiet();
      }else{
        // 未校准挂载：保留原静止路径（等挂载校准流程接管）。
        if(motion!=Motion::Stopped){resetQuiet();return;}
        bool quiet=stationary(a,w);if(stable>0)quietSeconds+=dt;
        if(!quiet||quietSeconds<3-0.0001f)return;
        up=unit(meanA);runtimeBias=meanW;initialized=true;bodyUp=up;++bodyGen;resetQuiet();
      }
    }
    Vec omega=mul(add(w,mul(runtimeBias,-1)),0.01745329252f);
    up=unit(add(up,mul(cross(omega,up),-dt)));
    // Only an independent stop observation may turn acceleration into a gravity reference.
    // v7.12.30 B：不再用瞬时 |omega|<0.03 当入场条件（震动瞬时角速度会把它挡掉），由 stationary 的均值判据把关。
    // v7.12.34：Unknown（未连手机/App 不在前台）也当作非行驶，允许静止校正——否则手持/桌面晃动后 up 漂移永远回不来；
    // 只有行驶中(Moving)禁止，保护压弯倾角与 G 值不被持续加速度污染。
    if(motion!=Motion::Moving) {
      bool quiet=stationary(a,w);
      if(stable>0)quietSeconds+=dt;
      if(quiet&&quietSeconds>=3-0.0001f) {
        runtimeBias=meanW;up=unit(meanA);bodyUp=up;Mount adjusted;
        if(mount.valid&&makeMount(up,meanW,mount.ref,mount.angle,adjusted))mount=adjusted;
        ++bodyGen;resetQuiet();
      }
    }else resetQuiet();
    if(!mount.valid)return;
    Vec f=horizontal(mount.forward,up);if(norm(f)<0.15f)return;
    f=unit(f);Vec right=unit(cross(f,up));
    Vec linear=add(a,mul(up,-1));
    lateral=dot(linear,right);longitudinal=dot(linear,f);available=true;
    // 侧倾角：车体竖直轴固定，向右压 θ 时重力 up 在车体右轴（forward × bodyUp）上的分量 = -sin(θ)，
    // 所以取负号让「向右压为正」。俯仰不影响这个投影；停车重新观测会把 bodyUp 归零。
    Vec bodyRight=unit(cross(mount.forward,bodyUp));
    float side=-dot(up,bodyRight);
    lean=asinf(side>1?1:side<-1?-1:side);
  }
};
}
