# 本仓库的修改记录

本仓库是 **MotoNav 的个人修改版**，不是上游官方仓库。

- **上游项目**：[Koo0527/New-MotoNav](https://github.com/Koo0527/New-MotoNav)
  （更早的原始仓库 `zyn950929/MotoNav` 已被作者删除，账号公开仓库已清零；本仓库基线取自上述镜像）
- **基线版本**：`8.3.26`（安卓普通版 `versionCode 130`）
- **当前版本**：`8.3.43`（安卓普通版 `versionCode 147`）
- **许可**：[非商业使用条款](LICENSE.md)（沿用上游，未做任何修改）

按上游许可要求，本文件用于**明确标注修改内容**。

---

## 修改摘要

改动集中在一个功能：**圆屏指定音乐播放器**。上游版本中，圆屏的音乐控制只能作用于「已经在播放」的播放器；手机上没有播放器运行时，圆屏按播放键只会显示 `NO PLAYER`，不会启动任何应用。

本仓库让用户可以在 App 里指定一个播放器，使圆屏在没有播放器运行时把它唤醒并开始播放。

### 为什么上游做不到

两处限制叠加：

1. `MusicBridge.kt` 选择播放器的逻辑只按「正在播放 → 上次选中 → 列表第一个」三级兜底，没有任何用户偏好；
2. 更关键的是固件侧：没有播放器时，圆屏发出的事件是 `T,M,H,x,y,button`（H 表示触摸未命中），而 App 收到 `H` 直接丢弃。**按键其实到达了 App，被当成"点空了"扔掉了。**

幸运的是该事件自带 `button` 字段（0=上一首 / 1=播放 / 2=下一首），信息完整，因此**整个功能可以纯 App 实现，不需要重刷固件**。

---

## 版本 8.3.27（2026-12-10）

首次实现。

| 文件 | 类型 | 说明 |
|---|---|---|
| `MusicPrefs.kt` | 新增 | 三个配置项：指定播放器、自动启动开关、上次控制记录 |
| `MusicPicker.kt` | 新增 | 四路扫描本机已安装的播放器，加「显示全部应用」兜底 |
| `MusicLaunch.kt` | 新增 | 三级唤醒链、防抖、圆屏 ack 续命 |
| `MusicBridge.kt` | 修改 | 选择策略加入「指定播放器」一层；解析 `H` 事件里的 button；记录上次控制 |
| `MainActivity.kt` | 修改 | 「音乐播放器」设置卡片与选择对话框；调试信息三行 |
| `AndroidManifest.xml` | 修改 | `<queries>` 追加三条意图（包可见性） |
| `app/build.gradle.kts` | 修改 | 版本号；新增 `androidx.media:media:1.7.0` |

**设计取舍**（与上游行为的差异）：

- **正在播放的播放器永远优先**。指定的播放器只在「一个都没在放」时生效，绝不打断已经响着的声音。
- **未指定播放器时不自动启动**。保持上游行为不变，避免意外弹出 App。
- **导航进行中禁止把播放器弹到前台**。弹窗会把 MotoNav 挤到后台，可能让圆屏断连。
- 导航播报压低/暂停音乐的逻辑（`NaviVoice.kt`）**完全未改动**。

## 版本 8.3.28（2026-12-10）

真机实测暴露问题并修正：手机没有打开 MotoNav、也没有打开播放器时，按播放键无效。

**根因**：MotoNav 没有可见 Activity 时处于后台，`startActivity` 会被 Android 10+ 的后台启动限制**静默丢弃**——不抛异常、不返回失败，只在 logcat 留一行 `Background activity start blocked`。原实现因此把「根本没启动」误报成「已拉起但没响应」。

| # | 改动 | 目的 |
|---|---|---|
| 1 | L1 增加「显式 `ACTION_MEDIA_BUTTON` 广播」分支 | 除 `bindService` 外，唯一不碰 Activity 启动限制的手段 |
| 2 | L3 总超时 2.5 秒 → 5 秒 | 系统冻结后播放器冷启动较慢 |
| 3 | 新增 `stage` 分级诊断，写入调试信息 | 区分「无浏览器服务」「广播未开播」「L3 被拦」「开了不播」 |
| 4 | 失败文案纠正 | 不再谎报「已拉起」 |
| 5 | 新增 `SYSTEM_ALERT_WINDOW` 权限声明 + 设置页授权引导 | **这是 Android 官方列明的后台启动豁免条件之一**，是本功能可用的关键前提 |

## 版本 8.3.29（2026-12-15）—— 音乐页背景图

圆屏音乐页静置 15 秒进入屏保，屏保播放手机选的图片。配合固件 v7.12.18。

| 文件 | 类型 | 说明 |
|---|---|---|
| `BgFeeder.kt` | 新增 | 选图压缩（466×466 JPEG q82，居中裁方）、5 槽位串行发送（bulk type 7，id = 槽位）、响应 `T,BG,<槽位>` 补货、K/N 确认与重试 |
| `BleLink.kt` | 修改 | 通知分发加 `T,BG`（补货请求）；`K/N` 的 type 7 转给 BgFeeder；`resendAll` 里调 `BgFeeder.onLinkReady()` |
| `MainActivity.kt` | 修改 | 「圆屏设置」加「音乐页背景图」区：相册多选（`GetMultipleContents`）、清空、状态行 |
| `MotoNavApp.kt` | 修改 | 启动时 `BgFeeder.init(this)` |
| `app/build.gradle.kts` | 修改 | 版本号 133 / 8.3.29 |

**协议**：圆屏 → 手机 `T,BG,<槽位>`（刚退下来的槽位要补新图）；手机 → 圆屏 bulk type 7（`M 7 槽位 片数 片序 总字节 偏移 + 数据`），
收齐写 `/bgN.jpg` 后回 `K,7,<槽位>`（写盘失败回 `N,7,<槽位>`）。
bulk type 5/6 在手机端已分别被路口放大图（`CrossPacket`）与专辑封面（`CoverPacket`）预留，所以背景图用 **7**。
每次进程首次认证通过后把 5 个槽位填满；同一进程内重连不重发（内存里的槽位记录仍有效）。

## 版本 8.3.30（2026-12-15）—— 背景图裁剪

v8.3.29 选图后是自动按几何中心裁切，原图主体不在正中时没法调。改为选完图**逐张进裁剪页手动调位置**。

| 文件 | 类型 | 说明 |
|---|---|---|
| `BgCropActivity.kt` | 新增 | 裁剪页：圆形遮罩（圆内 = 圆屏可见范围）、单指拖图、双指捏合缩放（相对初始 1~5 倍）、自动居中 / 跳过 / 下一张(完成) / 全部自动居中；导出 466×466 JPEG q82；应用 EXIF 旋转；解码限最长边 ≤2400px |
| `BgFeeder.kt` | 修改 | `setImages` → `setCropped`（接收裁剪页导出的字节）；删掉原来的自动居中压缩与 `SIZE/QUALITY` 常量（移到 BgCropActivity） |
| `MainActivity.kt` | 修改 | 相册多选回调改为拉起 `BgCropActivity`（传 uri 列表，最多 `BgFeeder.MAX_IMAGES` 张）；返回后 toast |
| `AndroidManifest.xml` | 修改 | 注册 `BgCropActivity`（竖屏、`Theme.Material.NoActionBar`） |
| `app/build.gradle.kts` | 修改 | 版本号 134 / 8.3.30 |

交互约定：

- 初始为自动居中（短边刚好铺满圆）；拖动与缩放都受约束，图片边缘不会露进圆里。
- **圆形遮罩所见即所得**：圆 = 466×466 的内切圆（圆屏是圆的，正方形四角本来就被切掉），导出时视图圆的外接正方形（边长 2R）映射到整张 466×466。
- 「跳过」= 当前这张按自动居中导出并进入下一张；「全部自动居中」= 当前及剩余全部自动居中后直接完成；返回键 = 取消（不写盘，原来的相册保留）。
- 源图不保存（手机只存 466×466 成品）；想重裁需重新选图。

## 版本 8.3.31（2026-12-15）—— 背景图库管理页

手机端小图库（`files/bg/`，最多 30 张）原来只有「选择 / 清空」两个口子，看不到有哪些图、不能单删。
新增独立「背景图库」页面统一管理，设置页只留「管理」入口。

| 文件 | 类型 | 说明 |
|---|---|---|
| `BgGalleryActivity.kt` | 新增 | 3 列缩略图网格；角标 `圆屏槽 N`（青）/ `排队`；右上角 ✕ 单删；右上角「多选」勾选批量删；点图大图预览（可删）；底部「＋ 添加图片」（相册多选 → 裁剪页追加）、「清空图库」 |
| `BgFeeder.kt` | 修改 | 新增 `appendCropped()`（追加、截断 30）、`deleteAt()`（删指定下标后重新编号、清空槽位映射、已连接则 `startFull` 重填）、`slotOfImage()` / `slotStateValid()` / `isBusy()`、`onLibraryChanged` 回调；`setCropped` 与 `clear` 复用 `rewriteAll` |
| `BgCropActivity.kt` | 修改 | `intent(..., append = false)` 增加 `EXTRA_APPEND`：`appendCropped` vs `setCropped` |
| `MainActivity.kt` | 修改 | 设置页「背景图相册」改为「背景图库」+「管理」入口（`startActivity(BgGalleryActivity)`）；去掉直接相册/裁剪 launcher 与「清空」行 |
| `AndroidManifest.xml` | 修改 | 注册 `BgGalleryActivity`（竖屏、`Theme.Material.NoActionBar`） |
| `app/build.gradle.kts` | 修改 | 版本号 135 / 8.3.31 |

行为约定：

- 角标只在 `slotStateValid()`（本进程已同步过）时显示；否则副标题提示「连上圆屏后显示槽位角标」。App 重启后槽位映射未恢复，首次连接会全量重发。
- 删除只动手机图库；圆屏 FAT 里的旧图不删（圆屏继续轮换旧图，直到被新图覆盖）。删完若已连接 → 用剩下的图重填 5 个槽位（10~25 秒）。
- 「添加图片」= 追加（走裁剪页，`append=true`）；超过 30 张的部分丢弃并提示。

## 版本 8.3.32（2026-12-15）—— 屏保换图间隔可调

| 文件 | 类型 | 说明 |
|---|---|---|
| `BgFeeder.kt` | 修改 | 新增 `periodSec()` / `setPeriodSec()`（SharedPreferences `bg_prefs`，默认 30 秒，范围 5~300）；`setPeriodSec` 发 `#BGP,<秒>`（`BleLink.send` 会把 `#BGP` 记进重连补发）；`onLinkReady()` 里补发一次当前间隔 |
| `MainActivity.kt` | 修改 | 「音乐页背景图」区加「换图间隔」SeekBar（5~300 秒，松手保存并发送，拖动时右侧实时显示秒数） |
| `app/build.gradle.kts` | 修改 | 版本号 136 / 8.3.32 |

协议：`#BGP,<秒>`（固件 v7.12.19 起；旧固件不认识会忽略，无副作用）。

## 版本 8.3.33（2026-12-15）—— 滑块范围收窄到 5~30 秒

5~300 秒的滑块在短间隔段太密、难精确调到 5/8/12 秒这种值。`BgFeeder.PERIOD_MAX` 300 → **30**
（一档 1 秒，共 26 个位置）；`periodSec()` / `setPeriodSec()` 读旧值（若曾设过 >30）会被夹到 30。
固件不动：`#BGP,<秒>` 仍接受 5~300，App 只发 5~30 完全兼容。

## 版本 8.3.34（2026-12-15）—— 圆屏 50 槽位 + 洗牌循环 + 增量补传

圆屏存 50 张后屏保本地轮换就够了，手机只在有缺图时传。配合固件 v7.12.20。

| 文件 | 类型 | 说明 |
|---|---|---|
| `BgFeeder.kt` | 重写 | hash 对账：图库文件改名 `bg_<序号>_<CRC32 hash8>.jpg`（旧名自动迁移）；`slotHash[50]`（SharedPreferences `slot_hashes`）+ `deviceHave[50]`；`onDeviceList()` 收清单 → `reconcile()`：不在图库/未知的槽发 `#BGD` 清掉，未上屏的图用空槽补传；`onRefill()` 只在图库还有未上屏的图时传（全部在圆屏就不传）；`onAck` 成功才写槽位状态；`onLinkReady()` 发 `#BGP` 并等清单（2.5 秒超时兜底）；`MAX_IMAGES` 30 → 200；清空同时清圆屏槽位 |
| `BleLink.kt` | 修改 | `T,BG,L,...` 分发给 `onDeviceList`，`T,BG,<槽>` 仍给 `onRefill` |
| `BgGalleryActivity.kt` | 修改 | 每页最多 50 张缩略图 +「显示更多」；角标 `圆屏`/`排队`；副标题「圆屏存 x/50 张」 |
| `MainActivity.kt` | 修改 | 设置页文案（圆屏 50 张 / 手机 200 张） |
| `app/build.gradle.kts` | 修改 | 版本号 138 / 8.3.34 |

对账规则：

- 图库文件 `bg_<序号>_<hash8>.jpg`，hash = 内容 CRC32（8 位十六进制），看文件名即得
- 圆屏槽位里放哪张由 `slotHash[槽位]` 记录并持久化：图库删掉的图 → 对应槽发 `#BGD`；`slotHash` 为空的槽（如 App 重装后）也清掉重传
- 图库 > 50 张：前 50 张上圆屏；圆屏每换一张（`T,BG,<退下槽>`）手机把一张未上屏的图写进去（新图持续流入）；≤ 50 张时全部在圆屏，换图请求直接忽略

## 版本 8.3.35（2026-12-15）—— 跟随固件 v7.12.21：圆屏槽位 50 → 20

排查"偶发重启"的降压试验（电池供电、随机偶发、疑似电压跌落）：
`BgFeeder.SLOTS` 50 → 20（手机对账同步按 20 槽进行；图库上限 200 不变、图库页每页 50 不变）。
圆屏上原有的 0..19 槽保留，20..49 由固件启动时清掉（见 v7.12.21）。

## 版本 8.3.36（2026-12-15）—— 修复对账卡死 + 状态栏留白

实机现象：图库页「圆屏存 4/20 张」停着不动。根因：清多个槽时 App 逐条发 `#BGD,<槽>`，发送队列按前缀去重只发最后一条
（`BleLink.keyOf`），圆屏清单只在认证后发 3 次、用完就没机会再对账 → 卡死。

| 文件 | 类型 | 说明 |
|---|---|---|
| `BgFeeder.kt` | 修改 | `reconcile()` 清槽改为一条 `#BGD,0,1,5,...` 批量命令（固件 v7.12.22 支持），清槽后 500ms 发 `#BGL?` 让圆屏重报清单确认/续对账；`clear()` 同样一条清全部槽；`pump()` 加 12 秒确认超时（`ACK_TIMEOUT_MS`，带代次 `inFlightGen` 防误伤）：超时取消残余分片、重发一次；`reconcile()` 遇 `busy` 自动 250ms 后重试 |
| `BgGalleryActivity.kt` / `BgCropActivity.kt` | 修改 | 顶部 `setPadding(0, statusBarHeight(), 0, 0)`（Android 15 / targetSdk 35 强制 edge-to-edge，之前标题和「多选」被系统状态栏盖住） |
| `app/build.gradle.kts` | 修改 | 版本号 140 / 8.3.36 |

---

## 版本 8.3.37（2026-12-23）—— G 页海拔 + 指南针数据源

配合固件 v7.12.35（G 页改版为「海拔 + 水平气泡 + 指南针环」）。**连上蓝牙就推送，不依赖高德导航会话**。

| 文件 | 类型 | 说明 |
|---|---|---|
| `Altimeter.kt` | 新增 | 独立订阅模块：① 海拔 = `LocationManager(GPS)` 的 MSL 海拔（API 31+ 有则用 `mslAltitudeMeters`，否则 `altitude`），5 点滑动平均 + 5 m 取整，变化才发 `#A,<米>`，每 4 s 心跳重发；② 方位 = `TYPE_ROTATION_VECTOR`（缺省退化 加速度+磁场）算 azimuth 0..359，变化 ≥3° 即时发 `#H,<度>`，每 2 s 心跳重发；异常值（NaN/越界/≤0）丢弃；用 `BleLink.sendEvent`（不缓存、不重放旧值） |
| `BleLink.kt` | 修改 | `resendAll()` 末尾 `Altimeter.start(...)`（配对验证通过且就绪即启动，幂等）；`closeCurrent()` 开头 `Altimeter.stop()`（断连即停） |
| `app/build.gradle.kts` | 修改 | 版本号 141 / 8.3.37 |

权限沿用现有 `ACCESS_FINE_LOCATION` + `NavService` 前台服务（`FOREGROUND_SERVICE_TYPE_LOCATION`），无需新增权限。

---

## 版本 8.3.38（2026-12-24）—— 海拔精度改 1 米 + 抗旧值/抗低质定位

鸿哥反馈：圆屏海拔 10 而手机指南针 45.5（清缓存后 40 vs 46.5）。原实现 5 m 取整 + 5 点均值，
`start()` 直接吃 `getLastKnownLocation`（可能是很旧的缓存点），且心跳会无条件重发旧值让圆屏 15 s 超时永不触发。

| 文件 | 类型 | 说明 |
|---|---|---|
| `Altimeter.kt` | 修改 | ① `ALT_STEP` 5 → 1（1 m 步进）；② 新增 `ALT_MAX_VACC`=60 m：`hasVerticalAccuracy()` 且垂直误差超限的定位不进平均窗口；③ 新增 `ALT_LOC_MAX_AGE_MS`=30 s：时间戳过旧的缓存点直接丢弃；④ 新增 `ALT_STALE_MS`=20 s：超 20 s 无新定位就停发 `#A`，交给圆屏 15 s 超时显示 `--`，不再旧值续命；⑤ 值变化时打 `MotoNavAlt` 诊断日志（raw / avg / msl / vacc / n） |
| `MainActivity.kt` | 修改 | APP_VERSION 8.3.38；版本注释补 v8.3.38 行 |
| `app/build.gradle.kts` | 修改 | 版本号 142 / 8.3.38 |

圆屏固件无需改动（`snprintf("%d")` 本就是整数米显示）。

**仍存在的差异（非 bug）**：圆屏取 GPS 的 MSL 海拔（垂直精度 ±10~30 m），手机指南针的海拔多为气压传感器高度（0.1 m 级抖动），两套基准不同；1 m 步进只是让显示不再被 5 m 取整放大误差。

---

## 版本 8.3.39（2026-12-24）—— 「海拔诊断」进开发者选项

同一张办公桌上：小米指南针 49.6 m / 圆屏 5 m / iPhone 21 m，三者互不相等。要判断圆屏该跟谁对齐、以及
是否 `msl` 与 `altitude` 两字段在该机型上数值打架，需要把链路内部字段摊开（不依赖 adb）。

| 文件 | 类型 | 说明 |
|---|---|---|
| `Altimeter.kt` | 修改 | 新增只读诊断字段：`dElev`(loc.altitude 椭球高) / `dMsl`(mslAltitudeMeters) / `dHasMsl` / `dVacc` / `dAcc` / `dAgeS`（定位时间戳距今）/ `dAvg`(窗口均值) / `dWhy`(最近丢弃原因)；新增 `TYPE_PRESSURE` 只读订阅（`dPressureHpa`）与 `pressureToAlt()`（标准大气 1013.25 hPa 换算，仅诊断）；`diagText()` 返回多行；`start()/stop()` 重置；**不参与 `#A` 发送** |
| `MainActivity.kt` | 修改 | 开发者选项 `info.text` 插入 `Altimeter.diagText()`；APP_VERSION 8.3.39 |
| `app/build.gradle.kts` | 修改 | 版本号 143 / 8.3.39 |

---

## 版本 8.3.40（2026-12-24）—— 海拔诊断改按钮

鸿哥反馈 8.3.39 的「找不到这几行数据」：开发者选项是折叠卡片，诊断埋在 info 长文本中间，需要展开再滚很久。

| 文件 | 类型 | 说明 |
|---|---|---|
| `MainActivity.kt` | 修改 | `devSection` 顶部加「海拔诊断（点一下看数据）」按钮，点击弹 `AlertDialog` 显示 `Altimeter.diagText()`；连点 5 下打开的 toast 改为「点开卡片最上面就是按钮」 |
| `app/build.gradle.kts` | 修改 | 版本号 144 / 8.3.40 |

---

## 版本 8.3.43（2026-12-25）—— 指南针顺滑：陀螺驱动显示 + `#H` 发送门限收紧

鸿哥反馈 8.3.42：GPS 航向未就绪（磁航向顶着）时圆屏指南针**卡卡的、不流畅**。
排查：① 固件 G 页 100 ms 整屏重绘（10 fps，`PageNavigation.h gInstrumentPageTick`）；
② App `#H` 门限 `HEAD_STEP=3°` + `HEAD_MIN_GAP_MS=200ms` → 最多 5 次/秒、慢转要攒够 3° 才跳一步；
③ 磁航向阶段是磁力计直接驱动 `onHeading()`（磁力计采样慢+抖，没走陀螺）。

- `Altimeter.kt`：
  - `HEAD_STEP` 3→**1°**、`HEAD_MIN_GAP_MS` 200→**80 ms**（对齐圆屏 10 fps 重绘，最多 ~12 次/秒；BLE 小包无压力）。
  - `GAME_ROTATION_VECTOR` 注册速率 `SENSOR_DELAY_UI`→**`SENSOR_DELAY_GAME`**（~50 Hz）。
  - 新增 `headingValid`（有可显示起点）；`onGameYaw` 改为 `headingValid` 即每帧陀螺增量驱动 `fusedHeading` + `onHeading`（磁航向兜底阶段也顺滑）。
  - `TYPE_ROTATION_VECTOR`（fuseMode 且 `!fusedInit`）不再直接 `onHeading(magDeg)`，只做**慢拉**：`fusedHeading += wrap180(m−fusedHeading) × MAG_PULL_ALPHA(0.12)`；首次把磁航向设为起点。
  - `updateGpsHeading` 首次 GPS：`headingValid` 已有则沿用当前显示角，再照常 α=0.35 平滑拉正。
  - 诊断「显示来源」文案改「磁航向兜底（陀螺平滑驱动，GPS 未就绪）」。
- 未动固件（固件 G 页 10 fps 是上限；若仍不够顺下一步才考虑固件端插值/提帧）。
- 版本 147 / 8.3.43。产物 `MotoNav-8.3.43-指南针顺滑.apk`。

---

## 版本 8.3.42（2026-12-25）—— 融合航向未就绪时先用磁航向顶着显示

鸿哥反馈 8.3.41 体验：圆屏刚亮起（冷启动、还没骑起来）没有指南针——诊断显示
`融合状态=未初始化（等速度 ≥2.5 m/s 且 bearing 合格的 GPS 航向）`、`融合航向=—`、`待发 #H=—`，
「不至于开起车来才起一个指南针这么突兀」。要求先拿系统指南针（磁航向）顶着，有准确数据后再调过来。

- `Altimeter.kt` `sensorListener`：融合模式下 `TYPE_ROTATION_VECTOR` 仍写 `magHeading`；**若 `!fusedInit` 同步 `onHeading(magDeg)`**，
  即 GPS 航向未就绪期间 `#H` 用磁航向（不准确但可用）；`fusedInit` 一旦为 true 就不再走该分支。
- `updateGpsHeading`：首次有效 GPS 航向时 `fusedInit=true`，**起点取当前待发角 `headPending`**（正在显示的磁航向），
  随后按 `FUSE_ALPHA=0.35` 每次定位（1 s）平滑拉正到 GPS 航向（τ≈3 s），不从磁航向瞬跳；无磁力计（`headPending<0`）则直接以 GPS 航向为起点。
- 诊断：`融合状态` 未初始化时显示「未初始化 → 暂用磁航向显示（等速度…）」；新增 `显示来源=` 行（磁（旧逻辑）/ 磁航向（顶着，GPS 未就绪）/ 融合航向（陀螺 + GPS 校正））。
- 版本号 146 / 8.3.42。产物 `MotoNav-8.3.42-磁航向兜底.apk`（`aapt2` 确认包名 `com.motonav.u36…5542`）。

---

## 版本 8.3.41（2026-12-25）—— 方位改「融合航向」（GPS 航向 + 6 轴陀螺姿态，不再用磁力计）

鸿哥反馈：小米 15 Ultra 系统指南针持续跑偏、校准留不住（家中多台手机同地对比它最差），
G 页指南针环跟着偏。决定**不再信任手机磁力计**，改数据源（只动 App，`#H` 协议与圆屏固件不变）。

**实现（`Altimeter.kt`）**
- **姿态源**：优先 `TYPE_GAME_ROTATION_VECTOR`（陀螺+加速度 6 轴，Android 官方「无磁」姿态），
  取 `getOrientation` 的 yaw 逐帧差分累积为**融合航向**；`GAME_ROTATION_VECTOR` 不存在时退回旧磁方位。
  `TYPE_ROTATION_VECTOR` 在融合模式下仍注册，但只读作诊断对比（`mHeading`），不再发 `#H`。
- **GPS 校正**：`Location.hasBearing()` 且 `speed ≥ 2.5 m/s`（≈9 km/h）且 `bearingAccuracy ≤ 45°`（缺失视为可用）
  且定位时间戳不旧（30 s）时，按 `FUSE_ALPHA = 0.35`/次 把融合航向朝 GPS 航向拉正（1 s 一次 → τ≈3 s）。
  首次有效 GPS 航向作为绝对起点（冷启动在此之前不发 `#H`）；静止/低速纯陀螺保持。
  不达标原因记 `gpsWhy`（诊断显示）。
- **诊断**（开发者选项按钮改名「海拔 / 航向诊断」，弹窗标题同名）：新增「航向诊断」段——模式（融合/磁回退）、
  融合状态（未初始化 / 已初始化 · 最近 GPS 校正 Xs 前）、融合航向与待发 #H、磁航向（仅对比）、
  GPS 速度/bearing/精度、最近未采用原因；标题串改用 `$APP_VERSION`（顺手修掉硬编码 v8.3.39）。
- 版本号 145 / 8.3.41。产物 `MotoNav-8.3.41-融合航向.apk`（`aapt2` 确认包名 `com.motonav.u36…5542`）。

**已知边界（实测确认）**：隧道/高架下无 GPS 航向 → 只靠陀螺保持（会缓慢漂）；冷启动静止状态无方向（环带无字母）；
纯 GPS 航向精度随速度与遮挡变化（经验值 5~20°，未实测）。

---

## 固件 v7.12.11 ~ v7.12.13-pages.175c.10·11·12（2026-12-14）

音乐页的按钮太小，戴手套骑行时不好按。**画面一行未改，只换了触摸判定。** 三版迭代：

### v7.12.11 —— 三列分区（被取代）

`musicButtonAt()` 从「只认三个半径 49px 的圆」改为「圆内精确命中 + 圆外三列分区兜底」，
分界 `CX ± 78`，纵向 `200~440`。

实机测试后放弃：圆形优先的代价是**中列被两个圆挤到约 102px**，中间区反而更难点。

### v7.12.12 —— 连击操作（被取代）

参考蓝牙耳机：单击播放/暂停、双击下一首、三击上一首，全屏可点。
松手判定压到 4 帧（≈48ms）以识别快速连点。

实机测试后放弃：**误操作多**。整屏可点意味着任何擦碰都是一次点击，而单击就是播放/暂停；
320ms 连击窗口内的触摸也容易互相干扰。

### v7.12.13 / v7.12.14 —— 方向手势（当前版本）

| 手势 | 动作 |
|---|---|
| 点击 | 播放 / 暂停 |
| 上划 | 上一首 |
| 下划 | 下一首 |
| 左划 | 返回首页（原有，未变） |

选上下方向的理由：音乐页的上下方向本来就没被占用，只有左划返回首页，因此不冲突；
而且滑动手势**抬手即发、零延迟**，没有连击的等待。

| 项 | 实现 |
|---|---|
| 触发距离 | `MUSIC_SWIPE_PX` = 80px（约 8mm） |
| 方向判定 | 需 `2*|dy| > 3*|dx|`（偏离垂直约 56° 以内），斜划不会被当成切歌 |
| 防连发 | `MUSIC_SWIPE_GAP` = 300ms，一次手势只切一首 |
| 点击区 | **全屏**（v7.12.14 起）。v7.12.13 曾收窄为纵向 `150~450`、横向 `CX±110`，实机嫌小后放开 |
| 点击时长 | `MUSIC_TAP_HOLD` = 600ms 以内；扶着屏幕、袖子蹭过这类持续接触不算点击 |

播放/暂停的误触靠"限制按住时长"一道闸解决。点击区放开到全屏后，边缘擦碰不再被区域挡住，
只剩时间闸——若后续仍觉得误触，改动 `musicTapZone()` 的边界即可，函数签名保持不变。

松手判定恢复为原来的 7 帧（≈80ms），连击版的加速不再需要，共用触摸链路回到基线状态。

App 侧无需改动：发的仍是 `T,M,P/T/N` 或 `T,M,H,x,y,button` 单条事件，坐标用按钮中心。

### v7.12.15 —— 三列不等大（当前版本）

方向手势解决了误触，但**显示上无处安放**：纵向被歌名/歌手/歌词/状态占满，
在播放键上下加箭头会挤掉时间显示，且一旦画出可点的箭头，用户必然去点，
又回到"点了却执行别的东西"的老问题。所以回到横向三列，只是三列不再等大。

| 项 | 数值 |
|---|---|
| 中间播放键 | 半径 56（原 43），直径 112 |
| 左右切歌键 | 半径 33，直径 66 |
| 键心距 | `MUSIC_BTN_SIDE_X` = 125 |
| 中列分界 | `MUSIC_ZONE_HALF` = 88，即中列 176px、左右各 145px |
| 键心高度 | `MUSIC_BTN_Y` = 332（原 335，为放大后的圆让出底部） |

**这版的核心是把视觉尺寸和命中分区严格对齐**：中圆占 177~289、左圆占 75~141、右圆占 325~391，
而分界在 145 / 321——每个键都完整落在自己的命中列内，没有越界。
v7.12.11 失败的根因正是"圆形优先 + 分区兜底"让左圆右缘（182）吃掉了中列（从 155 起）。

上下划作为**第二入口**保留：上划=上一首（等同点左边）、下划=下一首，两条路径结果一致，不产生歧义。
点击仍要求按住 <600ms；滑动需 ≥80px 且 `2|dy|>3|dx|`，300ms 内不重复。

---

## 固件 v7.12.16 ~ v7.12.22-pages.175c.15·16·17·18·19·20·21 —— 音乐页背景图（2026-12-14/15）

### v7.12.16 / v7.12.17 —— 屏保最小验证（已被 v7.12.18 取代）

音乐页静置 15 秒，整屏显示 FAT 分区里的一张 JPEG（`src/pages/MusicBackground.h`）。
挂载 FAT 分区（label `ffat`，9.88MB），官方 `esp_jpeg` 解码到 PSRAM（466×466 RGB565，434KB）。
当时内置了一张图（`resources/BgImage.h`，v7.12.18 已删除）。修过两个 bug：进音乐页不重置屏保计时；解码失败每帧重试卡死。

### v7.12.18 —— 5 槽位流式轮换 + 交叉溶解

| 项 | 做法 |
|---|---|
| 槽位 | `/bg0.jpg` ~ `/bg4.jpg` 共 5 个，**上限从圆屏 flash 转移到手机存储** |
| 无图 | **黑屏**（内置图已删；v7.12.17 遗留的 `/bg0.jpg` 靠 `/bgmig` 标记一次性清理） |
| 换图 | 屏保中按设定间隔（默认 30 秒，v7.12.19 起可设）随机选一张不在显示的槽位（`bgPickSlot`），排除当前显示 |
| 动画 | 交叉溶解 1 秒 × 10fps：`old*(1-t)+new*t`（`bgOld`/`bgMix`/`bgPixels` 三块 434KB PSRAM 缓冲） |
| 补货 | 动画结束把**刚退出的槽位**通过事件 `T,BG,<槽位>` 请手机补一张新图 |
| 传输 | bulk type **7**（5=路口、6=封面已被手机端预留），`BulkReceiver.h` 开头分流到 `bgBulkReceive` |
| 确认 | 写盘成功 `K,7,<槽位>`，失败 `N,7,<槽位>`；id 即槽位 |
| 断连 | 本地有图的槽位继续轮换，只是不补货；黑屏时收到新图自动点亮 |
| 资源 | PSRAM 多占 2×434KB + 200KB 接收缓冲；FAT 5×50KB≈250KB |

### v7.12.19 —— 换图间隔可调

- 文本命令 `#BGP,<秒>`（`CommandReceiver.h`），范围 5~300 秒，默认 30；`bgPeriodMs` 取代原来的 `BG_PERIOD_MS` 宏
- `bgSetPeriodSec()`：写 NVS（`motonav/bgper`）；若正在屏保且不在动画中，立刻按新间隔重排下一次（`bgNextAt = millis() + bgPeriodMs`）
- `bgBegin()` 启动时从 NVS 读回 `bgper`
- 手机端：App v8.3.32 滑块设置 + `#BGP` 随重连自动补发

### v7.12.20 —— 50 槽位 + 洗牌循环 + 清单上报 + 清槽

| 项 | 做法 |
|---|---|
| 槽位 | `BG_SLOTS` 5 → **50**（`/bg0.jpg`~`/bg49.jpg`，50×50KB≈2.5MB，FAT 9.88MB 留足余量） |
| 轮换 | **洗牌循环**：`bgOrder[]` + Fisher-Yates（一轮内不重复、轮末重洗、第一张≠当前显示）；取代原随机 `bgPickSlot` |
| 清单 | 认证后随 CAP 连发 3 次 `T,BG,L,<张数>,<槽位>...`（`bgListMsg()`，Notifications.h `authNotifies` 块内） |
| 清槽 | 新命令 `#BGD,<槽位>` → `bgClearSlot()`：删 `/bgN.jpg` + `bgHave=false`（不打断正在显示的画面） |
| 换图请求 | `T,BG,<退下槽>` 保留：手机"图库还有未上屏的图"时才会补；≤50 张时手机直接忽略 |
| 补货 | 手机做增量对账：槽位里放哪张图用内容 hash（CRC32）记在手机侧，不占圆屏存储 |

### v7.12.21 —— 降压试验：槽位 50 → 20、动画帧数 10 → 5

实机偶发重启（电池供电、无规律）。第一轮排查不先改逻辑，只降负担：

- `BG_SLOTS` 50 → **20**（`BG_SLOTS_HWMAX 50` 保留作历史上限）；启动时清理超出范围的旧槽位文件 `/bg20..49`（`pruned N old slots`）
- `BG_ANIM_FPS` 10 → **5**（交叉溶解从 10 帧减到 5 帧，总时长仍 1 秒；每帧之间空闲更长、换图峰值电流更低）
- 手机端 App v8.3.35 同步把 `BgFeeder.SLOTS` 改成 20

（调查记录：串口监控 7 分钟未抓到重启，`Reset reason=` 未出现；期间屏保每张解码 176~300ms、正常轮换无重复。）

### v7.12.22 —— 批量清槽 + 清单查询

- `#BGD,<槽1>,<槽2>,...`：一条命令清多个槽（原来只认单槽；手机端多条同前缀会被去重只发最后一条，导致清不干净、对账卡死）
- `#BGL?`：手机请求重发一次已有清单（`bgListDirty`，在 `sendPendingAck` 里发 `bgListMsg()`）—— 清槽后确认/续对账
- 手机端 App v8.3.36 配合：批量 `#BGD` + 清槽后 `#BGL?` + 发图确认 12 秒超时重发

### v7.12.23 —— G 仪表页压弯倾角（当前版本）

纯固件本地功能，不改蓝牙协议、手机端无需改动。

- **算角度**（`GInstrumentMath.h`）：`Estimator` 记下车体竖直轴 `bodyUp`（静止直立观测到的重力方向；停车静止 3 秒会重设，即等红灯/停车自动归零），
  用 `bodyRight = unit(cross(forward, bodyUp))` 与当前重力 `up` 求投影 `asin(-dot(up, bodyRight))` 得侧倾角；
  **正 = 向右压，负 = 向左压**，弧度。俯仰（坡道）不影响该投影。
- **峰值**（`GInstrumentRuntime.h`）：`Output` 新增 `lean`（当前，度）与 `leanMax`（本程峰值，带符号），
  与 G 值共用 50ms 刷新节拍；`clear()`（G 页点右半 `CLEAR`）把峰值一并清零。
  采样激活沿用原逻辑：导航 / 巡航 / G 页打开时都记录（G 页不在前台也在后台累计）。
- **显示**（`PageNavigation.h` 的 `drawGInstrument`）：
  - 圆盘外圈一根指针随侧倾转动（右压右转，70° 封顶；≥25° 变橙、≥40° 变红）；
  - 底部一行由 `LAT/LONG` 改为 `LEAN R12  MAX L33`（当前角度 + 本次清零前最大峰值）。
  - 数据无效时回退原状态文案（`CALIBRATE IN APP` 等）不变。
- **注意**：倾角零点来自「最近一次静止稳定观测」；若在边撑（车身倾斜约 15°）上静止校准，读数会带该偏置，
  扶正车身停稳约 3 秒（或等红灯）即自动归零。手机端 G 记录（`#GS` 流）协议未变，仍只有 lateral/longitudinal 两轴。
- 版本号 `v7.12.23-pages.175c.22`；测试 `GInstrumentMathTest` / `GInstrumentRuntimeTest` / `FixedPagesTest` 已同步补充断言。

### v7.12.24 —— G 仪表行驶中热初始化（当前版本）

v7.12.23 实测发现：**行驶中打开 G 页拿不到倾角**——`Estimator` 原本只在 `Motion::Stopped` 且静止稳定 3 秒后
才初始化（确定重力方向与陀螺零偏），骑行中手机报 `#GM,1`（Moving）于是永远停在 `WAITING FOR STATIONARY`，
停车静止 3 秒后才出现黄点/倾角。

- `GInstrumentMath.h`：未初始化且 `motion != Stopped` 时，若 `mount.valid`（已校准过挂载，`mount.bias` 存有静止陀螺零偏），
  直接用当前加速度方向当初始重力 `up = unit(a)`、`mount.bias` 当陀螺零偏，立即开始跟踪；
  `bodyUp` 若本次开机从未静止观测过（`norm(bodyUp)<0.5`）先取当前姿态。
- 原有静止路径不变：停车静止满 3 秒仍会把 `up` / `bodyUp` / `runtimeBias` 校正回精确值。
- 已知取舍：直行时进入 G 页读数准确；**若在压弯中进入，当前姿态会被当作零点（约等于该弯的角度）**，等红灯/停车 3 秒后自动归零；
  俯仰（加速/刹车）不影响侧倾投影。
- 版本号 `v7.12.24-pages.175c.23`；`GInstrumentMathTest` 补充热初始化断言。

### v7.12.25 —— G 页手动一键归零（当前版本）

- 交互：G 页**上半屏（画布 y<200）长按 ≥600ms** = 归零——把当前重力方向记为车体竖直（此刻姿态 = 0°），
  `LEAN` 立即显示 `R 0`、指针回顶部；轻点不生效（防骑行误触）。顶部一行小字 `HOLD TOP: ZERO` 作提示。
  只归零当前零点，**不清 MAX 峰值**（峰值仍点下方 `CLEAR` 右半边清）。
- 实现：`Estimator::tare()`（`GInstrumentMath.h`）：`bodyUp = up; lean = 0; resetQuiet();`，不依赖手机 `#GM` 静止状态，
  也不等 3 秒静止校正；`gInstrumentTap(x,y,holdMs=0)`（`PageNavigation.h`）加按住时长判断，`IncomingCall.h` 松手处传入 `heldFor`。
- 说明：tare 后的零点就是「按下的那一刻姿态」；之后若再停车静止 3 秒，原静止校正仍会把零点校回重力方向（两者在扶直时一致）。
- 版本号 `v7.12.25-pages.175c.24`；`GInstrumentMathTest` / `FixedPagesTest` 补 tare 断言。

### v7.12.26 —— G 页界面重做（当前版本）

纯版面/视觉升级，功能与协议不变：

- 顶部：标题 `G METER`（两侧短装饰线）+ `HOLD TOP: ZERO` 提示；`ACCEL` / `BRAKE` 峰值改为左右两块（小标签 + 数值 `0.50g`）。
- 表盘（r=110）：外环 + 每 10° 刻度（30° 主刻度）、内参考环 + r=55 点线圈、淡十字；轨迹与当前点保留，
  当前点改三层光晕（暗晕 10px / 黄 6px / 白芯 2px）。
- 倾角指针：外圈弧段（r 80→105）+ 端点圆，颜色规则不变（<25° 黄、≥25° 橙、≥40° 红）。
- 操作提示改为两个胶囊框：左 `SCALE 1.0g`（点左半换量程）、右 `CLEAR`（点右半清峰值）；点击区随胶囊调整到画布 y 328..376
  （原 360..414）。上半屏长按归零不变。
- 倾角读数升为**大字**：小字 `MAX L 33` 在上，大号 `L 33`（size 4，带度圈）在下，颜色随角度；无效时显示状态文案。
- 测试 `FixedPagesTest` 同步更新文本断言与点击坐标。
- 版本号 `v7.12.26-pages.175c.25`。

### v7.12.27 —— G 页倾角改「水平仪气泡」（当前版本）

- 取消圆盘上的外圈指针；圆盘只保留刻度/轨迹/当前点。
- 新增**水平仪气泡管**（y 366..394，宽 244 圆角管）：`±60°` 满格、`1° = 1.8px`，中央长刻度 + `±10…±50` 短刻度；
  气泡（r=10，颜色 <25° 黄 / ≥25° 橙 / ≥40° 红，带暗晕与白芯）随倾角左右滑动，右压往右，超 ±60° 贴边。
- 读数行：大字当前角（size4，中心 x=182，带度圈）+ 右侧 `MAX L 33`（x=300）；无效时状态文案移到 y=404。
- `FixedPagesTest` 文本断言不变（`L 33` / `MAX L 33` 格式保持）。
- 版本号 `v7.12.27-pages.175c.26`。

### v7.12.28 —— 长按归零改为全清（当前版本）

- 实测反馈「长按清零时中间小圆点没有归位」：长按上半屏（≥600ms）现在除倾角 `tare()` 外，还 `gOutput.clear()`
  并把 `lateral/longitudinal` 置 0 —— 黄点立刻回中心，轨迹、ACCEL/BRAKE/L/R 与 LEAN 峰值一并清零。
- 注意：黄点归位后若车身仍有加速度/晃动，下一个 50ms 采样会按真实加速度重新偏移（正常现象）；静止时保持居中。
- 底部 `CLEAR` 按钮仍只清峰值，不动倾角零点。
- `FixedPagesTest` 补全清断言；版本号 `v7.12.28-pages.175c.27`。

### v7.12.29 —— 气泡量程改 ±45° 满格（B 方案，当前版本）

- 起因：±60° 满格时 1° 只走 1.8px，日常 10~25° 只占管长 1/6~1/4，看不出来；评估后鸿哥选 B 方案。
- 映射：`constrain(lean, ±45°) × 2.4px/°`，最大偏移仍 ±108px；刻度改画 ±10 / ±20 / ±30 / ±40（位置 24/48/72/96px）。
- 超过 ±45° 气泡贴边，但底部大字与 `MAX` 仍显示真实角度，颜色阈值（25° 橙 / 40° 红）不变。
- 版本号 `v7.12.29-pages.175c.28`。

### v7.12.30 —— 初始化不等静止：快速初始化 + 抗振静止判据 + 零点持久化（A+B+C，当前版本）

起因：圆屏装在摩托上，怠速震动让「连续 3 秒逐帧安静」的初始化永远凑不满；每次进 G 页（采样重启）都要重新过这一关。

- **A 快速初始化**（`GInstrumentMath.h`）：只要 `mount.valid`，进入采样后累计 **0.5 秒**的加速度/陀螺均值
  （`quickA/quickW/quickT`），窗口满且均值模长≈1g（|norm−1|<0.015）即 `initialized`，不再要求 `motion==Stopped` 或绝对静止；
  初始重力取加速度均值（发动机振动被平均掉），陀螺零偏优先 `mount.bias`、未保存时取窗口均值。窗口随 motion 变化重置。
- **B 抗振静止判据**（`stationary()` 重写）：不再看相邻样本差/方差；单帧明显离谱（|norm(a)−1|≥0.25 或 |w|>60dps）或逐帧偏离均值过大
  （a 偏 >0.08g 或 w 偏 >5dps）才清窗；满 168 帧（3 秒）要求均值模长≈1g、均值陀螺<15dps、后半窗均值与前半窗一致
  （|Δa|<0.02g、|Δw|<0.35dps）。`sample()` 的停止校正入场条件去掉了瞬时 `norm(omega)<0.03f`（改用均值判据）。
  这样怠速震动下红灯自动归零/自动挂载校准也能通过；骑行/转弯因均值在变不通过。
- **C 零点持久化**（`DeviceInstruments.h`）：`Estimator::bodyGen` 在静止校正/手动 tare/校准更新 `bodyUp` 时递增；
  `gBodyPersist()` 把 `bodyUp` 写 NVS 键 `"gbod"`（姿态变化 >~0.6° 才写，避免反复写 flash）；`gInstrumentBegin` 启动时读回。
  开机/重进 G 页直接沿用上次零点，不再拿当前姿态当零。
- 测试：`GInstrumentMathTest` 改「交替 ±2dps」断言（现在快速初始化且均值可采纳）、热初始化段改为 0.5 秒窗口断言，新增 B/C 断言。
  其余 `GInstrumentDriftTest`/`GInstrumentRecoveryTest` 按新判据核对过（`{0.3,0,1}` 因 |norm−1|=0.044>0.015 仍不初始化；dt=0.001 因 0.5 秒按 dt 累计仍不初始化）。
- 版本号 `v7.12.30-pages.175c.29`。

### v7.12.31 —— 手动归零把黄点真正归中（当前版本）

- 反馈「长按归零后中间小圆点还是不归中」：v7.12.28 只把 `gOutput.lateral/longitudinal` 瞬时置 0，但下一个 50ms 采样
  又用 `gEstimator.lateral/longitudinal`（= `a − up` 的投影）覆盖；`up` 是陀螺积分估计，骑行后有漂移，静止时 `a − up` 仍有残量 → 点继续偏。
- 修复：`Estimator` 增 `aFilt`（加速度低通 τ≈0.35s，`sample()` 维护）；`tare()` 现在先 `up = unit(aFilt)`（把重力方向对齐当前实测）
  再 `bodyUp = up` → `linear = a − up` 的稳态归零，黄点回中心并在静止时保持（怠速振动仍会有小抖动，属实测噪声）。
- 版本号 `v7.12.31-pages.175c.30`；`GInstrumentMathTest` 加「up 漂移 → 点偏 → tare → 点回中」断言。

### v7.12.32 —— 已校准挂载不再每次进 G 页自动重校（方案 1，当前版本）

- 现象：手持圆屏进 G 页一直 `KEEP STILL - CALIBRATING` 初始化不了；放桌面 3 秒才行，之后长按归零可用。
- 根因：每次进入 G 页（`visible` 或 `streaming` 由假变真）`AutoMount.poll()` 返回真 → `gInstrumentTick` 自动发起挂载校准
  （`gCalibration=true`）；校准期间 `gInstrumentSample` 跳过 `gEstimator.sample()`，所以 v7.12.30 的 0.5 秒快速初始化（与 `tare()` 同源）根本没机会跑；
  `CalibrationWindow` 要 3 秒均值稳定，手持抖动过不了。
- 改动（`DeviceInstruments.h` 一行）：`autoWaiting = gAutoMount.poll(visible,recording,motion) && !gEstimator.mount.valid;`
  —— 只有从未校准挂载（NVS 无 `gmount2`）才自动校准；已有挂载直接走 0.5 秒快速初始化。
- 漂移由停车 3 秒静止校正 / 手动长按归零接管（静止校正里仍会重算 `mount.forward`）；重新校准走手机 App 的 GC 入口。
- 版本号 `v7.12.32-pages.175c.31`。

### v7.12.33 —— G 点量程改 0.25 / 0.5 / 1.0 g（B 方案，当前版本）

- 反馈「中间小圆点运动范围小」：原来默认 1.0g 满格，日常 0.1~0.3g 只走 10~31px（盘半径 104）。
- 档位改为 **0.25 / 0.5 / 1.0 g**（去掉街道用不上的 2.0g），**默认 0.5g**：0.1/0.2/0.3g → 21/42/62px；
  切 0.25g 档最灵敏（0.1g→42px），1.0g 档看急刹峰值；点左半胶囊按 0.25→0.5→1.0→0.25 循环。
- 左胶囊文字同步显示档位（`SCALE 0.25g / 0.5g / 1.0g`，`%.1f` 无法显示 0.25 故改用三档字符串）。
- 轨迹与黄点共用 `point()` 映射，一起放大；超量程仍按原逻辑贴边显示方向。
- 说明：压弯稳态 `a ≈ up` → G 点本来就在中心，倾角看气泡；本次放大的是加减速/颠簸幅度。
- 版本号 `v7.12.33-pages.175c.32`。

### v7.12.34 —— Unknown 也允许静止校正（方案 1）

- 反馈「晃动圆屏黄点逐渐跑偏、回不来，只能手动归零」：黄点 = `a − up` 投影，`up` 是陀螺积分；晃动积累误差后 `up` 偏离重力。
  自动纠正只在 `motion==Stopped` 的停止校正里做；**未连手机/App 不在前台时 `motion=Unknown`，这一路完全不校正** → 只能长按 tare。
- 改动（`GInstrumentMath.h` 一处）：停止校正入场条件 `motion==Motion::Stopped` → **`motion!=Motion::Moving`**。
  效果：未连手机时晃动后放稳约 3 秒（均值稳定判据不变）→ `up` 校回重力、`bodyUp` 同步 → 黄点自动回中；
  晃动中不校（均值不稳）；`Moving` 禁止，保护压弯倾角与 G 值不被持续加速度污染。
- 语义变更：Unknown 视同非行驶，持续 3 秒以上的恒定小加速度在 Unknown 下会被当作重力（约 <3.5% 等效）；骑行导航/记录时手机会报 Moving，严格策略不受影响。
- 测试：`GInstrumentDriftTest` 三处「Unknown 不折力/不漂移」断言改用 `Motion::Moving`；其余不变。
- 版本号 `v7.12.34-pages.175c.33`。

### v7.12.35 —— G 页改版：海拔 + 水平气泡 + 指南针环

- 鸿哥实路反馈「G 点跑一段路后仍不能回原点，动态加速数据没多大用」→ 整页改版，**删掉 G 点表盘/轨迹/ACCEL/BRAKE/L/R 峰值/SCALE/CLEAR**。
- 新界面（466 圆屏，自上而下）：外围**指南针环**（环带 r=174..196，每 15° 刻度、45° 长刻度；N/E/S/W 字母随朝向绕环转，N 红）；
  标题 `ALTITUDE` → 提示 `HOLD TOP: ZERO` → **海拔大字**（size 8，无单位）→ 倾角行 `R 12`（色阶）+ `MAX R 31` →
  底部**水平气泡** 270×28（±45° 满格，1°=2.6px）；右侧分页点在环外（r≈205）不变。
- 协议新增两条（`#` 开头未占用，旧固件 `if(m.startsWith("#")) return;` 自动忽略，兼容）：
  - `#A,<米>` → `altitudeM`/`altAt`；**15 s 超时或 <=0 显示 `--`**（灰色）。
  - `#H,<度>` → `headingDeg`/`headingAt`（0..359，自动归一）；**5 s 超时只画环带，不画刻度/字母**。
- 触控：删掉 CLEAR/SCALE 点击；保留**上半屏（y<200）长按 ≥600ms = tare + 全清**。
- 新增变量在 `src/core/DeviceContext.h`；解析在 `src/protocol/CommandReceiver.h`；绘制与触控在 `src/pages/PageNavigation.h`。
- 数据由安卓 App 独立订阅（系统定位 GPS 海拔 + 旋转矢量方位角，连上蓝牙即推送，不依赖高德导航会话）。
- 测试：`tests/FixedPagesTest.cpp` 的 G 页断言改为新界面（文字/海拔 `--` 与超时/方位字母位置/无 CLEAR）。
- 版本号 `v7.12.35-pages.175c.34`。

### v7.12.36 —— G 页版面微调（指南针放大 + 海拔主位 + MAX 移到气泡下）

鸿哥看草图后的四轮调整定稿（草图 v4→v8）：
- **指南针环放大**：环带 r=174..196 → **r=180..204**（宽 22→24），刻度同步（短 r180→186、长 →192）；字母外移到 r=192；
  **N / S 外侧加三角指针**（顶点 r=214、底边 r=203 宽 14，N 红、S 白；E/W 不加）；右侧分页点 G 页外移 438 → **444**（`FixedPageLayout.h`，首页仍 438）。
- **海拔占主位**：size 8 → **size 11**，`y=176`（字区 176–264，视觉中心略偏上）；`altitudeM>0` 且 15 s 内才显示，否则 `--`。
- **标题/提示下移**：`ALTITUDE` y 70 → **94**，`HOLD TOP: ZERO` y 96 → **118**。
- **气泡变窄下移**：270×28（y=262，1°=2.6px，珠 12/10/4）→ **216×20（y=306，1°=2.2px，珠 10/8/3）**。
- **倾角只留 MAX**：删除黄色当前角大字；`MAX %c %2d` 移到气泡下方 `y=338`、size 3，并**按峰值色阶着色**（`leanColor(leanMax)`）；无效时同位置显示状态文案。
- 测试：`FixedPagesTest.cpp` 更新（分页点 444、只断言 MAX、不出现当前角文本）；本机无 C++ 编译器未实跑。
- 版本号 `v7.12.36-pages.175c.35`。

### v7.12.37 —— 删除自动静止校正 + 放宽挂载校准判据

鸿哥反馈：圆屏装车把上震动大，挂载校准（`KEEP STILL - CALIBRATING`）很难完成；而且行驶中停车等红灯也会自动校准、太频繁。
定案：① 校准不必精确，"大概"即可；② 不频繁校准，偏差大时长按归零一次。

**删除了什么（回退关键）**
1. `GInstrumentMath.h` `Estimator::sample()` 的**自动静止校正整段**（原 v7.12.30 B + v7.12.34）：
   `if(motion!=Motion::Moving){ stationary(a,w); 连续 3 秒均值稳定 → runtimeBias=meanW; up=unit(meanA); bodyUp=up; makeMount() 调整 mount; ++bodyGen; }`
   → 现在**停车/红灯/Unknown 都不会再改 `up` / `runtimeBias` / `bodyUp` / `mount`**。
   倾角零点只来自：NVS `gbod`、首次无零点时的初始姿态、**手动长按 `tare()`**。
2. `GInstrumentMath.h` 快速初始化：`if(norm(bodyUp)<0.5f)bodyUp=up;` → 加 `++bodyGen`（首次零点立即持久化，替代原静止校正的持久化路径）。
3. `GInstrumentRuntime.h` `CalibrationWindow::sample()`：原「168 帧（3 秒）静止 + 前后半窗一致 + 均值陀螺<15dps + 单帧 |a|∈1±0.25g、|w|<60dps」
   → 改为**连续 56 帧（~1 秒 @56Hz）加速度均值模长 ∈ 0.92–1.08g 即通过**；单帧模长 <0.6g 或 >1.4g 视为冲击清窗；不再看陀螺/半窗；
   250ms 断档重置与 15 s 超时 / `continuous` 自动重来 保留。
4. 测试跟随：`GInstrumentMathTest`（停车 4 秒不再把 30° 归零）、`GInstrumentRuntimeTest`（新的 1 秒窗口用例）、
   `GInstrumentDriftTest`（不自动恢复，tare 恢复）、`GInstrumentRecoveryTest` **删掉**依赖静止校正的 recoverTilt / slowTilt / verticalRecovery 三个用例。
5. `DeviceInstruments.h` 仅注释更新（逻辑不变）。

**语义变化 / 代价**：陀螺漂移不再被自动纠正 —— 长时间骑行倾角零点会慢慢偏，觉得偏差大时长按上半屏一次（tare）即归零。
**如何改回去**（万一不合用）：
- 代码：`git revert <本提交>`，或 `git checkout 2d39cea -- firmware/boards/175/MotoNav/GInstrumentMath.h firmware/boards/175/MotoNav/GInstrumentRuntime.h firmware/boards/175/MotoNav/DeviceInstruments.h firmware/tests/GInstrumentMathTest.cpp firmware/tests/GInstrumentRuntimeTest.cpp firmware/tests/GInstrumentDriftTest.cpp firmware/tests/GInstrumentRecoveryTest.cpp`（回到 v7.12.36 行为）
- 固件镜像：`firmware-build/MotoNav_universal_1.75_v7.12.36-pages.175c.35_panel0_app_0x10000.bin` 用 `motonav-flash.py flash` 烧回。
- 版本号 `v7.12.37-pages.175c.36`。

### v7.12.38 —— 手动长按归零感应区改到屏幕中央

鸿哥：「手动长按校正感应区域，请改到屏幕中间吧。这样操作合理一点。」
- `PageNavigation.h` `gInstrumentTap()`：长按（≥600 ms）感应区由「上半屏 `y<200`」改为**以屏幕圆心为心、半径 100px 的圆内**（覆盖中央海拔大字区，`G_HOLD_R=100`）；圆外点击/长按均无动作。判定在 `touchVectorToCanvas` 换算后的画布坐标上做。
- 提示文字 `HOLD TOP: ZERO` → **`HOLD CENTER: ZERO`**（y=118 不变，16 字符 ×6 = 96 px 放得下）。
- `FixedPagesTest.cpp`：断言文字改 `HOLD CENTER: ZERO`；长按用例改中心坐标（233,233），并补「屏幕上方 (233,366→画布 y=100) 长按不触发」。
- 版本号 `v7.12.38-pages.175c.37`。

### v7.12.39 —— 倾角「即时初始化」：去掉 0.5 秒/±1.5% 等待

鸿哥手持测试：G 页水平倾角很难出来（一直 `WAITING FOR STATIONARY`）。根因：v7.12.30 A 的快速初始化要求
0.5 秒窗口均值 `|meanA|-1| < 0.015`（±1.5%，约 0.86°），手持晃动均值常在 1.00±0.02~0.05g，永远过不了；且 `motion` 变化会清零重来。
鸿哥定：**G 页已不显示加速度，倾角只要"大概"，不必等校准。**

改动（`GInstrumentMath.h` `Estimator::sample()` 的 `if(!initialized)` → `mount.valid` 分支）：
- 删除 0.5 秒窗口（quickA/quickW/quickT/quickN）、`|meanA|-1|<0.015` 判据、`motion!=quickMotion` 清零；
- **第一帧模长在 0.5g~1.6g 的加速度即定 `up=unit(a)`，零等待出数**；明显不像重力的单帧（<0.5g / >1.6g）跳过等下一帧；
- 陀螺零偏：优先 `mount.bias`（App 校准存的值），否则取该帧 `w`（原来取窗口均值）；
- `bodyUp`：仍只在无零点时用当前姿态并 `++bodyGen` 持久化；手动长按 `tare()` 不变。
- 测试：`GInstrumentMathTest`（hot 改"第一帧即初始化"、0.3g→1.5g 用例、hardware 用显式 bias）、`GInstrumentDriftTest`（>1.6g 才跳过；普通帧第一帧就初始化）同步；**本机无 C++ 编译器，tests 未实跑**。
- 画面不变（继续用 v7.12.38 界面）。
- 版本号 `v7.12.39-pages.175c.38`。

### v7.12.40 —— 修 G 页顶部缺口（锁徽标擦除覆盖环带）+ N/S 指针放大（当前版本）

鸿哥照片实测：环带 12 点方向（`ALTITUDE` 的 A 正上方）有一个固定小缺口，指南针箭头转到那里也不显示，但屏保时该处正常。
**根因**：主循环 `MotoNav.ino:389` 每帧 `needFlush` 时都调 `controlDrawLock()`（DeviceControlRuntime.h），它无条件先执行
`TouchLockBadge::erase(CX)` → `fillRect(CX-44-9, 14, 19, 22, C_BLACK)` = 黑矩形 **x 180..198、y 14..35**；
G 页 100 ms 重绘后立即被这块黑色覆盖（未锁定时不再画回徽标）→ 环带+转到该位置的三角指针一起被抹掉。屏保时不重绘所以正常。
**修复**：`controlDrawLock()` 开头加 `if(page==3)return;` —— G 页跳过锁徽标擦除/绘制与锁反馈条（G 页整屏重绘自带清理；其它页照旧）。
**N/S 指针放大**：`fillTriangle` 坐标 r_tip 214→**222**、r_base 203→**202**、半宽 7→**11**（高 11→20、宽 14→22）。
- 版本号 `v7.12.40-pages.175c.39`。

### v7.12.41 —— 重启取证（导航中偶发重启排查）

鸿哥报告导航过程中圆屏自动重启几次。原固件只在 `setup()` 串口打印一次 `esp_reset_reason()`，不保存不显示，事后无法补读。
本版只增加诊断，不改任何导航/渲染逻辑：
- 新增 `src/power/ResetDiag.h`（MotoNav.ino 在 `<Arduino.h>` 后包含，早于 `HomePage.h`）：
  1. `resetDiagBegin()`（`setup()` 里 Serial 之后调用）读 `esp_reset_reason()`；
  2. 运行中在主循环每秒把 `uptimeSec / page / inNav / batPct / batMv` 写入 `RTC_NOINIT_ATTR` 内存（不写 flash；软复位/WDT/brownout 通常保留）；
  3. 每次启动把「本次复位原因 + 上一段运行快照」写 NVS 键 `motonav/rdrec`（每启动一次，断电后仍可查）；
  4. 串口打印 `RESETDIAG this=… prevUp=… prevPage=… prevNav=… prevBat=… src=rtc|nvs`。
- `HomePage.h drawWaiting()` 在 fw 行下方 y=410 增加一行常驻诊断：
  `RST <原因> P<页>N <上一段分钟>m <电量>%`，异常复位（非 1 上电 / 3 软件复位 / 8 深睡）显示红色，正常灰色。
  原因编码：0 UNKNOWN 1 POWERON 2 EXT 3 SW 4 PANIC 5 INT_WDT 6 TASK_WDT 7 WDT 8 DEEPSLEEP 9 BROWNOUT 10 SDIO 11 USB 12 JTAG 13 EFUSE 14 PWRGLITCH 15 CPU_LOCKUP。
  `P` 为重启时页面（0 导航/首页 1 天气 2 音乐 3 G 页），`N` 表示当时正在导航；`m` 为重启前连续运行分钟数。
- 版本号 `v7.12.41-pages.175c.40`。回退：`git revert <本提交>` 或烧回 `firmware-build/...v7.12.40-pages.175c.39..._app_0x10000.bin`。

### v7.12.42 —— G 页美化：环带提亮 + 指针加大 + 气泡加粗（当前版本）

鸿哥反馈：环带太淡看不清、气泡水平仪不够清晰、南北指针偏小。全部改动集中在 `PageNavigation.h` 的 `drawGInstrument()`，不动触控与数据。
- **环带**：半径 180..204 → **172..196**（整体内收 8 px，带宽仍 24）；填充 `0x18E3`→`0x3186`，内沿 `0x39E7`→`0x5AEB`，外沿 `0x39E7`→`0x8C71`。
- **刻度**：15° 刻度 `0x52AA`→`0xC618`，长 6→8 px（172→180）；45° 刻度改纯白，长 12→16 px（172→188）。
- **方位字母**：半径 192→184，字号 size 2→**size 3**（24 px 正好占满环带宽度）；N 红，E/S/W 提为白。
- **南北指针**：`r=202..222`、半宽 11 → **`r=196..229`、半宽 18**（底宽 22→36，长 20→33），底边贴环带外沿、尖离屏边 4 px。
- **气泡水平仪**：216×20 @ y=306 → **232×24 @ y=304**（圆角 12）；填充 `0x1082`→`0x2945`，描边 `0x5AEB`→`0x8C71`；内部刻度由 0°/±10/20/30/40 共 9 条改为 **0°/±25/±40 共 5 条**（±25/±40 正是变色阈值，颜色 `0xC618`，贯穿管高）；0° 中线改 2 px 白；珠 外环 `0x4208` r=10/主色 r=8/白点 r=3 → 外环 `0x5AEB` **r=11**/主色 **r=9**/白点 r=3.5；新增「中心→珠」暗色带（`blend565(0x2945,lc,96)`）。45° 时 99+11=110 ≤ 半管 116，不再贴边。
- **分页点**：G 页不再调用 `FixedPageLayout::drawPageDots()`（鸿哥定案；其他页不受影响）。
- 未改动：`ALTITUDE` / `HOLD CENTER: ZERO` / `MAX` 三行、仪表数据与相位逻辑、长按归零手势。
- 版本号 `v7.12.42-pages.175c.41`。回退：`git revert <本提交>` 或烧回 `firmware-build/...v7.12.41-pages.175c.40..._app_0x10000.bin`。

### v7.12.43 —— G 页互补滤波：气泡漂移缓慢拉回（方案 A）

鸿哥反馈：水平仪跑一段时间中间气泡就偏了、不自己回中。根因：`up` 每帧只做纯陀螺积分
（`GInstrumentMath.h` `Estimator::sample()`），v7.12.37 删掉自动静止校正后没有任何重力反馈，
残余零偏/温漂会一直累积成漂移（0.1°/s → 1 分钟 6°，气泡 2.2 px/°）。

- **新增互补滤波**（只动 `up`，**不动 `bodyUp` 零点、不动 `runtimeBias`**，所以停车/红灯不会重设零点）：
  每帧取低通加速度 `aFilt`，仅当 `|aFilt|` 落在 1 g 的 ±`upPullBand`（0.02 g）内时，
  把 `up` 朝 `aFilt` 方向缓慢拉回，`k = dt / upPullTau`（**upPullTau = 15 s**），权重 `1 − ((|a|−1)/band)²`。
- 加减速、压弯的向心加速度让 `|a|` 偏离 1 g → 权重自动降为 0，不校正（压弯读数不被拉平）。
- 代价（已知）：`|a|` 贴着 1 g 的持续小力（如 0.005 g）分不清重力还是加速度，会被慢慢折进重力；
  0.2 g 持续 20 s 残余约 0.0068（0.4°）。匀速直行时无影响（匀速时 `|a|=1 g` 本来就是重力）。
- 测试：`GInstrumentDriftTest` / `GInstrumentRecoveryTest` 里「漂移不自动恢复」「Moving 小力不折入」的断言按新语义更新；
  `GInstrumentMathTest` 不变（已验证仍通过）。
- 版本号 `v7.12.43-pages.175c.42`。回退：`git revert <本提交>` 或烧回 `firmware-build/...v7.12.42-pages.175c.41..._app_0x10000.bin`。

### v7.12.44 —— G 页 A+B：静止时慢速跟踪陀螺零偏（当前版本）

鸿哥 12-25 实路反馈：v7.12.43（方案 A）装车后气泡**仍会跑偏**。分析：A 只把 `up` 朝重力拉回，
陀螺零偏本身（温漂）没人跟，稳态误差 = 漂移率 × `upPullTau`（15 s）会一直留个尾巴
（0.3°/s 漂移 → 稳态 4.5° ≈ 气泡偏 10 px），所以上 A+B。

**方案 B（只改 `runtimeBias`，绝不碰 `bodyUp` 零点、也不改 `up`）**——区别于 v7.12.37 被否的「自动静止校正」（那次会连 `bodyUp` 一起改，停车等红灯就重设零点）：
- **判据（逐帧全满足才累计，任一帧不满足窗口清零）**：① `|aFilt|` 在 1 g ± `upPullBand`（0.02 g）内；
  ② `|w − runtimeBias| < biasRateMax`（**2.0 °/s**，车没在转；怠速振动瞬时值仍可过）。
  不要求「up 已与 aFilt 对齐」——A 的稳态误差本身可能就是几度，拿它当门槛会让最需要 B 的场景反而不触发。
- **窗口**：连续满足 `biasHoldSeconds`（**2.5 s**）后，`runtimeBias += (meanW − runtimeBias) × biasGain`（**0.05**），窗口重开；
  时间常数 ≈ 2.5 / 0.05 = **50 s（≈1 min）**。`reset()` / `tare()` 清窗口。
- **常量**在 `GInstrumentMath.h`：`biasRateMax=2.0f`、`biasHoldSeconds=2.5f`、`biasGain=0.05f`；`Estimator` 增 `biasSumW/biasHoldSec/biasHoldN` 与 `resetBiasHold()`。
- **测试**：`GInstrumentDriftTest` 末尾补 3 组用例（零偏 0.2→0.5 dps 静止 120 s 后 runtimeBias 收敛至 0.5±0.06 且 `bodyUp` 不变、气泡回中；在转 5 dps / 加速度 0.3 g 时 bias 保持）；`GInstrumentMathTest` 与其余断言无回归（Python 逐行仿真复算确认：case 数值与 12-24 记录一致）。
- 版本号 `v7.12.44-pages.175c.43`。回退：烧回 `firmware-build/...v7.12.43-pages.175c.42..._app_0x10000.bin`。

---

## 构建

与上游完全一致，构建脚本未改动：

```
Build-Personal.ps1          # 普通版
Build-Countdown.ps1         # 读秒版
```

注意事项（Windows）：

1. **工程路径不能含中文**。Android Gradle Plugin 会拒绝：`Your project path contains non-ASCII characters`。
   若项目放在中文目录下，可用符号链接映射到一个纯 ASCII 路径再构建。
2. 首次构建需联网下载 JDK、Android SDK、Gradle 与依赖。
3. 需自备 `personal.properties`（包名）与 `keystore/`（签名）；二者已在 `.gitignore` 中排除，不会进入仓库。
4. 连续两次构建可能遇到 `java.net.BindException: Address already in use`，是上一个 Gradle daemon 端口未释放，重跑一次即可。

## 固件烧录脚本

`scripts/motonav-flash.py`（2026-12-14 入库）——ESP32-S3 圆屏的烧录助手。
读出真实分区表后自动判定「只写 app 区」（路线 A）还是「重建分区表」（路线 B），
写入前强制再校验一次，任何写操作都要求显式 `--yes`。

需要 Python + esptool。**esptool 5.x 与 4.x 的命令行不兼容**：`write-flash` / `write_flash`、
`--flash-size` / `--flash_size` 两代写法不同，且 5.x 起 `--flash-size` 归属子命令，
放在全局位置会报 `No such option`。脚本按 5.x 编写。

项目根的 `tools/` 下另有一份同名副本（与 arduino-cli 等大文件放在一起，不入库），内容与仓库版一致。
脚本会自动向上寻找含 `downloads` / `firmware-build` / `backup` 的目录作为项目根，
也可用环境变量 `MOTONAV_ROOT` 显式指定，因此放在 `tools/` 或 `scripts/` 下都能正确定位。

## 已知限制

| 场景 | 表现 | 原因 |
|---|---|---|
| 未指定播放器 | 按键不启动任何 App | 刻意设计 |
| 别的播放器正在播放 | 控制的是它 | 刻意设计，不打断正在播放的声音 |
| 导航中且只能靠弹界面启动 | 不弹，圆屏报 `NO RESPONSE` | 弹窗会使 MotoNav 退到后台 |
| 播放器被系统冻结 | 首次可能失败 | 冷启动超过时限 |
| 冷启动后播放器停在首页、不理按键 | 被打开但不出声 | 播放器自身行为 |

## 未改动的部分

- **固件**（`firmware/`）：相对上游 `7.12.10-pages.5` 有本地修改（音乐页交互 + 背景图屏保），见上文固件章节。
- **iOS 工程**（`ios/`）：与上游 `0.16.0 Build12` 一致。
- **读秒版**（`android/countdown/`）：未修改，仍为 `8.3.26-single.31`。

---

## 许可与来源

本仓库沿用上游的 [非商业使用条款](LICENSE.md)，未作任何修改。

- 允许个人非商业使用、学习、编译、修改与**免费分享修改版**；
- 分享时须保留该条款、原有版权声明与项目来源，并标注修改内容（本文件即为此用）；
- 禁止任何形式的商业使用。

上游项目：[Koo0527/New-MotoNav](https://github.com/Koo0527/New-MotoNav)（原始仓库 `zyn950929/MotoNav` 已被作者删除）
界面参考致谢：[coolcoolmanman-design/MotoNav](https://github.com/coolcoolmanman-design/MotoNav)
