#pragma once
#include <cmath>
#include <cstdint>
namespace GInstrument {
constexpr float gravity = 9.80665f;
// v7.12.43（方案 A）互补滤波：up 朝实测重力方向拉回的时间常数（秒）。越大越稳、回中越慢；
// 稳态误差 ≈ 陀螺残余漂移率 × 该值。
constexpr float upPullTau = 15.0f;
// |a| 偏离 1g 到这个量（g）时拉回权重降为 0。加减速与压弯的向心加速度都让 |a| 偏离 1g，靠它挡在外。
constexpr float upPullBand = 0.02f;
// v7.12.44（方案 B）静止时慢速跟踪陀螺零偏 runtimeBias：
// A 只把 up 拉回重力方向，陀螺零偏本身（温漂）没人跟，稳态误差 = 漂移率 × upPullTau 会一直留个尾巴。
// 纯 IMU 判据：|aFilt| 贴 1 g（无加减速/压弯）且 |w − runtimeBias| < biasRateMax（车没在转），
// 连续 biasHoldSeconds 秒才认，之后每个窗口把 runtimeBias 朝窗口平均陀螺收敛 biasGain。
// 时间常数 ≈ biasHoldSeconds / biasGain = 50 s（≈1 min）。只改 runtimeBias，绝不碰 bodyUp / up。
constexpr float biasRateMax = 2.0f;      // °/s：|w − runtimeBias| 上限，超过视为在转
constexpr float biasHoldSeconds = 2.5f;  // 连续满足多少秒才认（@56 Hz ≈ 140 帧）
constexpr float biasGain = 0.05f;        // 每窗口收敛比例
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
  // v7.12.44（方案 B）静止零偏跟踪窗口：连续满足判据的陀螺累计和与时长。
  Vec biasSumW{};float biasHoldSec=0;int biasHoldN=0;
  void resetBiasHold(){biasSumW={};biasHoldSec=0;biasHoldN=0;}
  void resetQuiet(){stable=0;meanA={};meanW={};gyroM2=0;quietSeconds=0;midA={};midW={};midSet=false;}
  void reset(){initialized=false;available=false;lean=0;quickA={};quickW={};quickT=0;quickN=0;quickMotion=Motion::Unknown;aFiltValid=false;aFilt={};resetQuiet();resetBiasHold();}
  // v7.12.25 手动一键归零：把此刻的重力方向当车体竖直（当前姿态记为 0°），压弯/歪停时也能用。
  // v7.12.31：同时把 up 校正到低通加速度方向（= 当前重力实测），G 点（a−up 投影）随之回中心并保持。
  bool tare(){if(!initialized||!mount.valid)return false;if(aFiltValid)up=unit(aFilt);bodyUp=up;lean=0;++bodyGen;resetQuiet();resetBiasHold();return true;}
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
        // v7.12.39 即时初始化（鸿哥：G 页已不需要显示加速度，倾角只要"大概"）：
        // 不再等 0.5 秒窗口、不再要求 |均值|−1|<1.5%、不再因 motion 变化清零重来；
        // 第一帧模长在 0.5g~1.6g 的加速度即当重力方向定 up，零等待出数（原来 0.5 秒窗口 + ±1.5% 判据
        // 手持晃动时几乎永远过不了，一直停在 WAITING FOR STATIONARY）。
        // 明显不像重力的单帧（磕碰/猛加速/手甩，<0.5g 或 >1.6g）跳过等下一帧。
        // 代价：第一帧若恰在甩手/加速中，零点会偏几度且不会自动纠正——长按屏幕中央 tare 归零。
        const float an=norm(a);
        if(!(an>0.5f&&an<1.6f))return;
        up=unit(a);
        runtimeBias=norm(mount.bias)>0.05f?mount.bias:w;
        initialized=true;
        if(norm(bodyUp)<0.5f){bodyUp=up;++bodyGen;}   // v7.12.37：首次无零点时用当前姿态，并递增 bodyGen 让上层持久化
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
    // v7.12.43（方案 A）互补滤波：纯陀螺积分的 up 会随残余零偏/温漂持续漂移、气泡不回中。
    // 只在低通加速度模长贴近 1g 时把 up 朝实测重力方向缓慢拉回：
    //   权重 w = 1 − ((|a|−1)/upPullBand)²，k = dt / upPullTau × w。
    // 加减速、压弯的向心加速度都会让 |a| 偏离 1g → 权重自动降到 0，不校正。
    // 只动 up：bodyUp（倾角零点）与 runtimeBias 一律不碰，停车不会重设零点。
    if(aFiltValid) {
      const float dev=fabsf(norm(aFilt)-1.0f)/upPullBand;
      if(dev<1.0f) {
        const float k=dt/upPullTau*(1.0f-dev*dev);
        const Vec gdir=unit(aFilt);
        up=unit(add(up,mul(add(gdir,mul(up,-1.0f)),k)));
      }
    }
    // v7.12.44（方案 B）静止时零偏慢速跟踪（只改 runtimeBias，bodyUp 零点与 up 一律不动）。
    // 判据逐帧全满足才累计，任一帧不满足窗口清零：
    //   ① |aFilt| 在 1 g ± upPullBand 内（无加减速/压弯的向心加速度；静止时 |a| 恒等于 1）；
    //   ② |w − runtimeBias| < biasRateMax（车没在转；怠速振动瞬时值仍可过）。
    // 注意不要求「up 已与 aFilt 对齐」：A 的稳态误差 = 漂移率 × 15 s 本身就可能是几度，
    // 若拿它当门槛，恰恰是漂得最多的场景（最需要 B）反而不触发。
    // 连续 biasHoldSeconds 秒后把 runtimeBias 朝窗口平均陀螺收敛 biasGain（5%），窗口重开。
    if(mount.valid&&aFiltValid&&fabsf(norm(aFilt)-1.0f)<upPullBand&&norm(add(w,mul(runtimeBias,-1.0f)))<biasRateMax) {
      biasSumW=add(biasSumW,w);biasHoldSec+=dt;++biasHoldN;
      if(biasHoldSec>=biasHoldSeconds) {
        const Vec meanW=mul(biasSumW,1.0f/float(biasHoldN));
        runtimeBias=add(runtimeBias,mul(add(meanW,mul(runtimeBias,-1.0f)),biasGain));
        resetBiasHold();
      }
    } else resetBiasHold();
    // v7.12.37 删除自动静止校正：原 v7.12.30~34 会在 motion!=Moving、连续 3 秒均值稳定时
    // 把 up/runtimeBias/bodyUp 悄悄改回当前重力（停车等红灯就被重设零点，鸿哥反馈太频繁）。
    // 现在零点只来自三处：NVS 存档（gbod）、首次无零点时的初始姿态、手动长按 tare()。
    // v7.12.43：up 的漂移改由上面的互补滤波缓慢拉回（只动 up，零点 bodyUp 仍不动）。
    if(!mount.valid)return;
    Vec f=horizontal(mount.forward,up);if(norm(f)<0.15f)return;
    f=unit(f);Vec right=unit(cross(f,up));
    Vec linear=add(a,mul(up,-1));
    lateral=dot(linear,right);longitudinal=dot(linear,f);available=true;
    // 侧倾角：车体竖直轴固定，向右压 θ 时重力 up 在车体右轴（forward × bodyUp）上的分量 = -sin(θ)，
    // 所以取负号让「向右压为正」。俯仰不影响这个投影；v7.12.37 起 bodyUp 只在首次初始化/手动 tare/校准时变。
    Vec bodyRight=unit(cross(mount.forward,bodyUp));
    float side=-dot(up,bodyRight);
    lean=asinf(side>1?1:side<-1?-1:side);
  }
};
}
