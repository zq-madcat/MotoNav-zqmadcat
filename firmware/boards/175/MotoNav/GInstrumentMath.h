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
// v7.12.45 抗振化：振动会让 |w − runtimeBias| 瞬时超过 2°/s，旧判据逐帧全满足才计数、任一帧超限就清零，
// 怠速/骑行振动下几乎永远不触发。改为 biasWindowSec 窗：只收 |aFilt| 贴 1 g（±biasAccelBand）的帧，
// 窗末用这些帧的陀螺均值（零均值振动自动抵消）判「没在转」后把 runtimeBias 朝均值收敛 biasGain。
// 时间常数 ≈ biasWindowSec / biasGain = 50 s。只改 runtimeBias，绝不碰 bodyUp / up。
constexpr float biasWindowSec = 3.0f;    // 统计窗长（秒）
constexpr float biasAccelBand = 0.05f;   // 窗内合格帧的 |aFilt| 带宽
constexpr float biasRateMax = 2.0f;      // °/s：窗均陀螺与当前 runtimeBias 之差上限，超过视为在转
constexpr float biasGain = 0.06f;        // 每窗收敛比例
// v7.12.45（长窗自动回中）直行稳速样本的长窗统计，只修横滚（侧倾）分量，不碰前后俯仰。
// 不依赖瞬时 |a|≈1g 的硬门限（振动整流会把 |aFilt| 均值推离 1g，使 A/B 全停摆），改看窗内单位方向平均的侧倾误差；
// 只在手机报告 Moving（#GM,1）时累计，停车/未知帧作废窗口（防止侧停/脚撑停车把歪零点学进 bodyUp——
// v7.12.37 被否的自动静止校正不再重来）。横滚观测只用重力在车体右轴（⊥前向）上的分量，
// 纵向加减速天然不污染它。
constexpr float autoWindowSec = 20.0f;   // 统计窗长（秒）
constexpr float autoYawMax = 8.0f;       // 绕车体竖轴横摆角速度 (°/s) 上限：超过视为转弯/压弯，该帧不计入
constexpr float autoAccelBand = 0.15f;   // |aFilt| 偏离 1g 超出此带（猛加速/冲击）该帧不计入
constexpr float autoMinGood = 0.5f;      // 合格帧占比下限，低于此值本窗作废
constexpr float autoCoherence = 0.99f;   // 窗内单位方向平均模长下限（≈8° RMS），方向散乱作废
constexpr float autoUpGain = 0.5f;       // 窗末把 up 绕前向轴拉向观测的增益
constexpr float autoBodyGain = 0.35f;    // 窗末把 bodyUp（零点）绕前向轴拉向观测的增益
// v7.12.45 慢速均值（双击回中定零点用，τ≈4 s）与稳态门槛
constexpr float tareSlowTau = 4.0f;
constexpr float tareLevelBand = 0.12f;   // |aSlow| 须在 1±此带内（明显加减速/向心加速度时拒绝回中）
constexpr float tareStillYaw = 20.0f;    // 慢速角速度模长 (°/s) 超过则拒绝回中（压弯/转弯中）
constexpr float tareAlignMin = 0.97f;    // 慢速均值方向与瞬时低通方向夹角余弦下限（≈14°，颠簸时别误拒）
enum class Motion : uint8_t { Stopped=0, Moving=1, Unknown=2 };
struct Vec { float x=0,y=0,z=0; };
inline Vec add(Vec a,Vec b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Vec mul(Vec a,float k){return {a.x*k,a.y*k,a.z*k};}
inline float dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec cross(Vec a,Vec b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline float norm(Vec a){return sqrtf(dot(a,a));}
inline Vec unit(Vec a){float n=norm(a);return n>0.0001f?mul(a,1/n):Vec{};}
inline Vec horizontal(Vec a,Vec up){return add(a,mul(up,-dot(a,up)));}
// v7.12.45 罗德里格旋转（axis 须单位向量）：自动回中绕车体前向轴修横滚用，轴向分量保持不变。
inline Vec rotate(Vec v,Vec axis,float angle){
  const float c=cosf(angle),s=sinf(angle);
  return add(add(mul(v,c),mul(cross(axis,v),s)),mul(axis,dot(axis,v)*(1.0f-c)));
}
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
  // v7.12.51 A 页俯仰（弧度，抬头为正）：−asin(dot(up, forward))；静止/归零时为 0，只用于 A 页俯仰梯轻微移动
  float pitch=0;
  // v7.12.31：加速度低通（τ≈0.35s）。手动归零时用它当重力方向，G 点（a−up 的投影）随之回中心。
  Vec aFilt{};bool aFiltValid=false;
  // v7.12.30 A：快速初始化窗口（挂载有效时用 ~0.5 秒加速度/陀螺均值定初始重力与零偏，不再等绝对静止）。
  Vec quickA{},quickW{};float quickT=0;int quickN=0;Motion quickMotion=Motion::Unknown;
  // v7.12.30 B：抗振均值静止判据的中点快照（前半窗均值）。
  Vec midA{},midW{};bool midSet=false;
  // v7.12.30 C：bodyUp 被静止校正/手动归零/校准更新时递增（上层据此写 NVS）。
  uint32_t bodyGen=0;
  // v7.12.50 初始化后 ~2 s 自愈窗口：传感器刚启动的头几帧可能是坏值（实测首帧能把 up 定歪 90°），
  // 窗口内单帧加速度模长合理但与 up 夹角 >~25° 时直接用该帧重定 up；首帧无零点时 bodyUp 延后到第 30 帧再设。
  uint16_t postInitFrames=0;
  // v7.12.45 慢速均值（双击回中用，τ≈4 s）与长窗自动回中统计
  Vec aSlow{},wSlow{};bool aSlowValid=false;
  Vec winSumA{};float winSec=0;int winN=0,winGood=0;
  float lastFixDeg=0;uint32_t winCount=0,winPass=0,autoFixCount=0,biasFixCount=0,tareCount=0;
  // v7.12.45 抗振零偏窗口（替代 v7.12.44 的逐帧连续累计）
  Vec biasSumW{};float biasWinSec=0;int biasWinN=0,biasWinGood=0;
  void resetBiasHold(){biasSumW={};biasWinSec=0;biasWinN=0;biasWinGood=0;}
  void resetAutoWindow(){winSumA={};winSec=0;winN=0;winGood=0;}
  void resetQuiet(){stable=0;meanA={};meanW={};gyroM2=0;quietSeconds=0;midA={};midW={};midSet=false;}
  void reset(){initialized=false;available=false;lean=0;pitch=0;quickA={};quickW={};quickT=0;quickN=0;quickMotion=Motion::Unknown;aFiltValid=false;aFilt={};aSlowValid=false;aSlow={};wSlow={};postInitFrames=0;resetQuiet();resetBiasHold();resetAutoWindow();}
  // v7.12.25 手动一键归零：把此刻的重力方向当车体竖直（当前姿态记为 0°），压弯/歪停时也能用。
  // v7.12.31：同时把 up 校正到低通加速度方向（= 当前重力实测），G 点（a−up 投影）随之回中心并保持。
  bool tare(){if(!initialized||!mount.valid)return false;if(aFiltValid)up=unit(aFilt);bodyUp=up;lean=0;++bodyGen;resetQuiet();resetBiasHold();++tareCount;return true;}
  // v7.12.45 双击回中（G 页）：用 4 s 慢速均值定零点，抗瞬时颠簸；只在稳态执行，防止行驶中/压弯中把歪零点写进 NVS。
  // 返回 0 成功；1 未初始化/未校准；2 NOT LEVEL（加减速、压弯、颠簸中，稍后再试）。
  int tareStable(){
    if(!initialized||!mount.valid)return 1;
    if(!aSlowValid||!aFiltValid)return 2;
    if(fabsf(norm(aSlow)-1.0f)>tareLevelBand)return 2;
    if(norm(wSlow)>tareStillYaw)return 2;
    if(dot(unit(aSlow),unit(aFilt))<tareAlignMin)return 2;
    up=unit(aSlow);bodyUp=up;lean=0;++bodyGen;resetQuiet();resetBiasHold();resetAutoWindow();++tareCount;
    return 0;
  }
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
    // v7.12.45 慢速均值（τ≈4 s）：双击回中用它定零点，抗瞬时颠簸/加速；wSlow 用扣掉 runtimeBias 后的角速度。
    // 只收模长合理（|a| 在 1±0.4 g）的帧：传感器刚启动/受冲击的单帧坏值不污染 4 s 均值（实测启动首帧可到 3 g）。
    // v7.12.50：初值还要求 |w−bias|<60°/s（实测启动首帧陀螺可到 200+°/s，会把 wSlow 拉高十几秒，导致双击一直 NOT LEVEL）；
    // 初值之后的更新不再卡 w，这样压弯/转弯时 wSlow 能及时变大、tareStable 才能拒绝。
    const Vec wc=add(w,mul(runtimeBias,-1.0f));
    if(!aSlowValid){
      if(fabsf(norm(a)-1.0f)<0.4f&&norm(wc)<60.0f){aSlow=a;wSlow=wc;aSlowValid=true;}
    }else if(fabsf(norm(a)-1.0f)<0.4f){
      const float k=fminf(1.0f,dt/tareSlowTau);
      aSlow=add(aSlow,mul(add(a,mul(aSlow,-1.0f)),k));
      wSlow=add(wSlow,mul(add(wc,mul(wSlow,-1.0f)),k));
    }
    if(!initialized){
      if(mount.valid){
        // v7.12.39 即时初始化（鸿哥：G 页已不需要显示加速度，倾角只要"大概"）：
        // 不再等 0.5 秒窗口、不再要求 |均值|−1|<1.5%、不再因 motion 变化清零重来；
        // 第一帧模长在 0.5g~1.6g 的加速度即当重力方向定 up，零等待出数（原来 0.5 秒窗口 + ±1.5% 判据
        // 手持晃动时几乎永远过不了，一直停在 WAITING FOR STATIONARY）。
        // 明显不像重力的单帧（磕碰/猛加速/手甩，<0.5g 或 >1.6g）跳过等下一帧。
        // 代价：第一帧若恰在甩手/加速中，零点会偏几度——行驶中直行长窗会自动修（v7.12.45），或双击屏幕中央回中。
        const float an=norm(a);
        if(!(an>0.5f&&an<1.6f))return;
        up=unit(a);
        runtimeBias=norm(mount.bias)>0.05f?mount.bias:w;
        initialized=true;postInitFrames=0;
        // v7.12.50：首次无零点时 bodyUp 的设置延后到 postInit 第 30 帧（此时首帧坏值已被下面的自愈纠正），
        // 不再拿第一帧（可能是坏的）当零点写进 NVS。
        resetQuiet();
      }else{
        // 未校准挂载：保留原静止路径（等挂载校准流程接管）。
        if(motion!=Motion::Stopped){resetQuiet();return;}
        bool quiet=stationary(a,w);if(stable>0)quietSeconds+=dt;
        if(!quiet||quietSeconds<3-0.0001f)return;
        up=unit(meanA);runtimeBias=meanW;initialized=true;bodyUp=up;++bodyGen;postInitFrames=0;resetQuiet();
      }
    }
    // v7.12.50 初始化后 ~2 s 自愈（见字段注释）：只在单帧加速度模长合理且与 up 夹角 >~25° 时重定 up，
    // 正常姿态变化（陀螺积分逐帧 ≤ 几度）不会触发。
    if(initialized&&postInitFrames<120) {
      ++postInitFrames;
      if(fabsf(norm(a)-1.0f)<0.2f&&dot(unit(a),up)<0.90f) up=unit(a);
      if(postInitFrames==30&&norm(bodyUp)<0.5f){bodyUp=up;++bodyGen;}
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
    // v7.12.45 抗振零偏窗口（替代 v7.12.44 的逐帧连续判据，只改 runtimeBias，bodyUp/up 一律不碰）：
    // 窗内只收 |aFilt| 贴 1g（±biasAccelBand）的帧；窗末若合格帧 ≥80% 且这些帧的陀螺均值与当前 bias
    // 之差 < biasRateMax（车没在转；振动零均值被平均抵消），就把 runtimeBias 朝均值收敛 biasGain。
    if(mount.valid&&aFiltValid) {
      biasWinSec+=dt;++biasWinN;
      if(fabsf(norm(aFilt)-1.0f)<biasAccelBand){biasSumW=add(biasSumW,w);++biasWinGood;}
      if(biasWinSec>=biasWindowSec) {
        if(biasWinGood*5>=biasWinN*4) {
          const Vec meanW=mul(biasSumW,1.0f/float(biasWinGood));
          const Vec diff=add(meanW,mul(runtimeBias,-1.0f));
          if(norm(diff)<biasRateMax) {
            runtimeBias=add(runtimeBias,mul(diff,biasGain));
            ++biasFixCount;
          }
        }
        resetBiasHold();
      }
    } else resetBiasHold();
    // v7.12.45 长窗自动回中（只修横滚/侧倾零点，不碰前后俯仰分量）：
    // 只在手机报告 Moving（#GM,1）时累计；任何非 Moving 帧清窗 → 停车/未知时永不改零点（v7.12.37 的教训）。
    // 窗末若合格帧 ≥ autoMinGood 且方向一致（|Σu|/N ≥ autoCoherence），按直行平均重力 gdir 在车体右轴
    // 上的投影得 leanObs（应≈0）、当前 up 得 leanCur：bodyUp 绕前向轴转 −leanObs·autoBodyGain 朝 gdir 对齐，
    // up 转 (leanCur−leanObs)·autoUpGain 朝 gdir 对齐。两者独立：只歪零点时 up 不动，只歪 up 时零点不动。
    // 纵向加速度沿前向轴，绕前向轴旋转不改前向分量 → 加减速不污染侧倾；压弯由横摆门限剔除。
    if(mount.valid&&aFiltValid) {
      if(motion!=Motion::Moving) resetAutoWindow();
      else {
        const float yaw=dot(add(w,mul(runtimeBias,-1.0f)),bodyUp);
        ++winN;winSec+=dt;
        if(fabsf(yaw)<autoYawMax&&fabsf(norm(aFilt)-1.0f)<autoAccelBand){winSumA=add(winSumA,unit(aFilt));++winGood;}
        if(winSec>=autoWindowSec) {
          ++winCount;
          const float ratio=float(winGood)/float(winN);
          const float coh=winGood?norm(winSumA)/float(winGood):0;
          const Vec right=unit(cross(mount.forward,bodyUp));
          if(ratio>=autoMinGood&&coh>=autoCoherence&&norm(right)>0.5f) {
            const Vec gdir=unit(winSumA);
            // 直行平均重力的侧倾读数 leanObs（应≈0）与当前 up 的读数 leanCur。
            // 零点 bodyUp 朝 gdir 对齐（绕前向轴转 −leanObs）；up 朝 gdir 对齐（转 leanCur−leanObs，
            // 即读数变化 leanObs−leanCur）——两者独立：只歪零点时 up 不动，只歪 up 时零点不动。
            float obs=-dot(gdir,right),cur=-dot(up,right);
            obs=obs>1?1:obs<-1?-1:obs;cur=cur>1?1:cur<-1?-1:cur;
            const float leanObs=asinf(obs),leanCur=asinf(cur);
            lastFixDeg=leanObs*57.2957795f;
            if(fabsf(leanObs)>0.0015f||fabsf(leanCur-leanObs)>0.0015f) {
              up=unit(rotate(up,mount.forward,(leanCur-leanObs)*autoUpGain));
              bodyUp=unit(rotate(bodyUp,mount.forward,-leanObs*autoBodyGain));
              ++bodyGen;++autoFixCount;++winPass;
            }
          }
          resetAutoWindow();
        }
      }
    } else resetAutoWindow();
    // v7.12.37 删除自动静止校正（停车等红灯不被重设零点）：零点只来自 NVS 存档（gbod）、
    // 首次无零点时的初始姿态、手动 tare()、校准；v7.12.45 起另有上面「移动中直行」的长窗慢修。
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
    // v7.12.51 A 页俯仰：up（上方向）在车体前向轴上的投影，抬头为正。只绕 right 轴的分量，roll 不影响它。
    float pf=-dot(up,mount.forward);
    pitch=asinf(pf>1?1:pf<-1?-1:pf);
  }
};
}
