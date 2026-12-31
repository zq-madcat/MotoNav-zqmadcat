package com.example.motonav

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import androidx.core.content.ContextCompat
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * v8.3.37 G 页「海拔 + 指南针」数据源。
 *
 * 连上蓝牙（配对验证通过）后独立订阅系统定位与方位传感器，**不依赖高德导航会话**：
 *  - 海拔：LocationManager(GPS) 的 MSL 海拔（API 31+ 有则优先）或椭球高，5 点滑动平均 + 1 m 取整
 *    （v8.3.38 起由 5 m 改 1 m；同时丢弃垂直精度差于 60 m 的定位、超 20 s 无新定位就停发），
 *    变化才发 `#A,<米>`，另每 4 s 心跳重发一次（圆屏 15 s 超时显示 `--`）。
 *  - 方位（v8.3.41 起改「融合航向」，**不再依赖磁力计**——鸿哥的小米 15 Ultra 磁力计持续跑偏；
 *    v8.3.43 起显示由陀螺增量 50 Hz 驱动、`#H` 1°/80 ms 发送，磁航向兜底阶段也走陀螺平滑）：
 *    TYPE_GAME_ROTATION_VECTOR（陀螺+加速度 6 轴，无磁）的 yaw 逐帧差分累积航向；
 *    速度 ≥2.5 m/s 且 bearing 精度合格的 GPS 航向（Location.bearing）每次按 α=0.35 把融合航向拉正。
 *    静止时由陀螺保持；冷启动第一次有效 GPS 航向到来之前，先用磁航向顶着显示（v8.3.42，圆屏亮起就有指南针），
 *    第一次 GPS 航向一到就切回融合并从当前显示角度平滑拉正（不瞬跳）。
 *    GAME_ROTATION_VECTOR 不存在时退回旧的磁方位（TYPE_ROTATION_VECTOR / 加速度+磁场）。
 *    变化 ≥3° 即时发 `#H,<度>`，另每 2 s 心跳重发。
 * 由 [BleLink.resendAll] 启动、[BleLink.closeCurrent] 停止。
 */
object Altimeter {
    private const val TAG = "MotoNavAlt"
    private const val ALT_STEP = 1                 // 海拔显示步进（米，v8.3.38 由 5 改 1）
    private const val ALT_AVG_N = 5                // 海拔滑动平均点数
    private const val ALT_MAX_VACC = 60f           // 垂直误差大于此值（米）的定位不参与平均（v8.3.38）
    private const val ALT_STALE_MS = 20000L        // 超过此时长无新定位就停发，交圆屏 15 s 超时显示 --（v8.3.38）
    private const val ALT_LOC_MAX_AGE_MS = 30000L  // 只接受时间戳在此范围内的 Location（防止缓存旧点污染窗口）
    private const val ALT_HEARTBEAT_MS = 4000L     // 圆屏 15 s 超时；心跳间隔
    private const val HEAD_HEARTBEAT_MS = 2000L    // 圆屏 5 s 超时；心跳间隔
    private const val HEAD_STEP = 1                // 方位变化 ≥1° 才发（v8.3.43 由 3 改 1，更顺滑）
    private const val HEAD_MIN_GAP_MS = 80L        // 方位两次发送的最小间隔（v8.3.43 由 200 改 80，对齐圆屏 10 fps 重绘）
    // ---- v8.3.41 融合航向（GPS 航向 + 6 轴陀螺姿态，无磁力计）----
    private const val FUSE_MIN_SPEED = 2.5f        // m/s ≈ 9 km/h：低于此速度不用 GPS 航向校正（静止靠陀螺保持）
    private const val FUSE_BEARING_ACC = 45f       // °：bearingAccuracy 差于此值不采用
    private const val FUSE_ALPHA = 0.35f           // 每次定位把融合航向朝 GPS 航向收敛的比例（1 s/次 → τ≈3 s）
    private const val MAG_PULL_ALPHA = 0.12f       // v8.3.43：磁航向兜底阶段每次磁样本把融合航向朝磁航向收敛的比例（慢拉滤抖）

    @Volatile private var running = false
    private var lm: LocationManager? = null
    private var sm: SensorManager? = null
    private val handler = Handler(Looper.getMainLooper())
    private val altWindow = ArrayDeque<Double>()
    @Volatile private var altPending = -1          // 待发送的取整海拔（<=0 视为无效）
    @Volatile private var headPending = -1         // 待发送的方位角（0..359，-1 无效）
    @Volatile private var altSent = -1
    @Volatile private var headSent = -1
    private var altSentAt = 0L
    private var headSentAt = 0L
    @Volatile private var lastLocAt = 0L           // 最近一次被接受的海拔定位时刻（elapsedRealtime）

    // ---- v8.3.52 #GM 运动状态（对齐 iOS GMotionReporter）：圆屏水平仪自动回中只认原始 GPS 定位的运动证据 ----
    // 只用原始定位的速度/精度/年龄（不用导航或模拟速度）；0=停车(≤0.3 m/s) 1=运动(≥1 m/s) 2=未知。
    @Volatile private var locFixElapsedMs = 0L     // 定位自带时间戳（elapsedRealtimeNanos/1e6），防缓存旧点
    @Volatile private var locSpeedMs = Float.NaN
    @Volatile private var locSpeedAcc = Float.NaN
    @Volatile private var locHAcc = Float.NaN

    // ---- v8.3.39 诊断（开发者选项显示，不参与 #A 发送）----
    @Volatile private var dElev = Double.NaN       // 最近一次定位的 loc.altitude（椭球高）
    @Volatile private var dMsl = Double.NaN        // 最近一次定位的 loc.mslAltitudeMeters
    @Volatile private var dHasMsl = false
    @Volatile private var dVacc = Float.NaN
    @Volatile private var dAcc = Float.NaN
    @Volatile private var dAgeS = -1               // 该定位自带时间戳距今（秒）
    @Volatile private var dWhy = ""                // 最近一次丢弃原因
    @Volatile private var dAvg = Double.NaN        // 最近一次窗口均值
    @Volatile private var dPressureHpa = Float.NaN // 气压传感器最新值（hPa）；NaN=无传感器

    // ---- v8.3.41 融合航向状态 ----
    @Volatile private var fuseMode = false          // true=融合航向（GAME_ROTATION_VECTOR 存在），false=旧磁航向
    private var gameInit = false                    // GAME_ROTATION_VECTOR 已拿到首帧 yaw
    private var gamePrevYaw = 0.0                   // 上一帧 yaw（度）
    @Volatile private var fusedInit = false         // 融合航向已有 GPS 绝对基准（首次有效 GPS 航向）
    @Volatile private var headingValid = false      // 融合航向有可显示起点（磁航向兜底 或 GPS），可驱动 #H
    @Volatile private var fusedHeading = 0.0        // 融合航向（0..360，0=北 顺时针）
    @Volatile private var gpsBearingDeg = Double.NaN // 最近一次 GPS 航向（度）
    @Volatile private var gpsSpeedMs = Float.NaN    // 最近一次 GPS 速度（m/s）
    @Volatile private var gpsBAcc = Float.NaN       // 最近一次 bearingAccuracy（度，可能为 NaN）
    @Volatile private var gpsAt = 0L                // 最近一次被采用的 GPS 航向时刻（elapsedRealtime）
    @Volatile private var gpsWhy = ""               // 最近一次 GPS 航向未采用的原因
    @Volatile private var magHeading = -1           // 仅诊断对比：磁航向（0..359），-1=无

    /** 连上蓝牙（配对验证通过、发送就绪）后调用；可重复调用。 */
    @SuppressLint("MissingPermission")
    fun start(context: Context) {
        if (running) return
        val ctx = context.applicationContext
        if (ContextCompat.checkSelfPermission(ctx, Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED) {
            Log.i(TAG, "no location permission, altimeter off")
            return
        }
        val lm = ctx.getSystemService(Context.LOCATION_SERVICE) as? LocationManager
        val sm = ctx.getSystemService(Context.SENSOR_SERVICE) as? SensorManager
        if (lm == null || sm == null) return
        this.lm = lm; this.sm = sm
        altWindow.clear(); altPending = -1; headPending = -1; altSent = -1; headSent = -1
        altSentAt = 0L; headSentAt = 0L; lastLocAt = 0L
        locFixElapsedMs = 0L; locSpeedMs = Float.NaN; locSpeedAcc = Float.NaN; locHAcc = Float.NaN
        dElev = Double.NaN; dMsl = Double.NaN; dHasMsl = false; dVacc = Float.NaN; dAcc = Float.NaN
        dAgeS = -1; dWhy = ""; dAvg = Double.NaN; dPressureHpa = Float.NaN
        gameInit = false; gamePrevYaw = 0.0; fusedInit = false; headingValid = false; fusedHeading = 0.0
        gpsBearingDeg = Double.NaN; gpsSpeedMs = Float.NaN; gpsBAcc = Float.NaN; gpsAt = 0L; gpsWhy = ""
        magHeading = -1
        running = true
        try {
            lm.getLastKnownLocation(LocationManager.GPS_PROVIDER)?.let { onLocation(it) }
            lm.requestLocationUpdates(
                LocationManager.GPS_PROVIDER, 1000L, 0f, locationListener, Looper.getMainLooper()
            )
        } catch (e: Exception) {
            Log.i(TAG, "location updates unavailable: ${e.message}")
        }
        // v8.3.41 融合航向：优先 GAME_ROTATION_VECTOR（陀螺+加速度，无磁）；融合模式下 ROTATION_VECTOR 只作诊断对比
        val game = sm.getDefaultSensor(Sensor.TYPE_GAME_ROTATION_VECTOR)
        val rot = sm.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR)
        fuseMode = game != null
        when {
            game != null -> {
                // v8.3.43：GAME 提到 GAME 速率（~50 Hz），陀螺增量更细、显示更跟手；ROTATION_VECTOR 仍 UI 速率
                sm.registerListener(sensorListener, game, SensorManager.SENSOR_DELAY_GAME)
                if (rot != null) sm.registerListener(sensorListener, rot, SensorManager.SENSOR_DELAY_UI)
            }
            rot != null -> sm.registerListener(sensorListener, rot, SensorManager.SENSOR_DELAY_UI)
            else -> {
                sm.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)?.let {
                    sm.registerListener(sensorListener, it, SensorManager.SENSOR_DELAY_UI)
                }
                sm.getDefaultSensor(Sensor.TYPE_MAGNETIC_FIELD)?.let {
                    sm.registerListener(sensorListener, it, SensorManager.SENSOR_DELAY_UI)
                }
            }
        }
        // v8.3.39 气压传感器只读诊断（不参与 #A）
        sm.getDefaultSensor(Sensor.TYPE_PRESSURE)?.let {
            sm.registerListener(sensorListener, it, SensorManager.SENSOR_DELAY_UI)
        }
        handler.postDelayed(heartbeat, 1000L)
        Log.i(TAG, "started fuse=${game != null} rotVector=${rot != null} pressureSensor=${sm.getDefaultSensor(Sensor.TYPE_PRESSURE) != null}")
    }

    /** 断连/停止时调用。 */
    fun stop() {
        if (!running) return
        running = false
        handler.removeCallbacks(heartbeat)
        try { lm?.removeUpdates(locationListener) } catch (_: Exception) {}
        try { sm?.unregisterListener(sensorListener) } catch (_: Exception) {}
        lm = null; sm = null
        altWindow.clear(); altPending = -1; headPending = -1; altSent = -1; headSent = -1
        altSentAt = 0L; headSentAt = 0L; lastLocAt = 0L
        locFixElapsedMs = 0L; locSpeedMs = Float.NaN; locSpeedAcc = Float.NaN; locHAcc = Float.NaN
        accelVals = null; magVals = null
        gameInit = false; fusedInit = false; headingValid = false; gpsAt = 0L; gpsWhy = ""; magHeading = -1
    }

    private val locationListener = object : LocationListener {
        override fun onLocationChanged(location: Location) { onLocation(location) }
        @Deprecated("Deprecated in Java")
        override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) {}
        override fun onProviderEnabled(provider: String) {}
        override fun onProviderDisabled(provider: String) {}
    }

    private fun onLocation(loc: Location) {
        if (!running) return
        // v8.3.52 运动状态证据：放在海拔过滤之前，原始定位无论海拔是否可用都要记录速度/精度/时间
        locFixElapsedMs = loc.elapsedRealtimeNanos / 1_000_000L
        locHAcc = if (loc.hasAccuracy()) loc.accuracy else Float.NaN
        locSpeedMs = if (loc.hasSpeed()) loc.speed else Float.NaN
        locSpeedAcc = if (Build.VERSION.SDK_INT >= 26 && loc.hasSpeedAccuracy()) loc.speedAccuracyMetersPerSecond else Float.NaN
        // ---- v8.3.39 先记诊断：无论接受还是丢弃都能在开发者选项里看到 ----
        dElev = if (loc.hasAltitude()) loc.altitude else Double.NaN
        dHasMsl = Build.VERSION.SDK_INT >= 31 && loc.hasMslAltitude()
        dMsl = if (dHasMsl) loc.mslAltitudeMeters else Double.NaN
        dVacc = if (Build.VERSION.SDK_INT >= 31 && loc.hasVerticalAccuracy()) loc.verticalAccuracyMeters else Float.NaN
        dAcc = if (loc.hasAccuracy()) loc.accuracy else Float.NaN
        dAgeS = ((System.currentTimeMillis() - loc.time) / 1000L).toInt()
        updateGpsHeading(loc)   // v8.3.41 融合航向：GPS 航向校正（与海拔是否可用无关）
        // 时间戳过旧的缓存点（getLastKnownLocation 拿到的旧位置）丢弃，避免污染平均窗口（v8.3.38）
        if (System.currentTimeMillis() - loc.time > ALT_LOC_MAX_AGE_MS) { dWhy = "age ${dAgeS}s > 30s"; return }
        val useMsl = dHasMsl
        val alt: Double? = when {
            useMsl -> loc.mslAltitudeMeters
            loc.hasAltitude() -> loc.altitude
            else -> null
        }
        if (alt == null || alt.isNaN() || alt < -500.0 || alt > 9000.0) { dWhy = "alt 无效"; return }
        val vacc = dVacc
        if (!vacc.isNaN() && vacc > ALT_MAX_VACC) {
            dWhy = "vacc %.1f > 60".format(vacc)
            Log.i(TAG, "skip alt=%.1f vacc=%.1f msl=%s".format(alt, vacc, useMsl))
            return
        }
        lastLocAt = SystemClock.elapsedRealtime()
        altWindow.addLast(alt)
        while (altWindow.size > ALT_AVG_N) altWindow.removeFirst()
        var sum = 0.0
        for (v in altWindow) sum += v
        val avg = sum / altWindow.size
        dAvg = avg
        val rounded = (avg / ALT_STEP).roundToInt() * ALT_STEP
        if (rounded > 0 && rounded != altPending) {
            altPending = rounded
            Log.i(TAG, "alt raw=%.1f avg=%.1f -> %d (msl=%s vacc=%s n=%d)".format(
                alt, avg, rounded, useMsl, if (vacc.isNaN()) "-" else "%.1f".format(vacc), altWindow.size))
        }
    }

    private val rotMat = FloatArray(9)
    private val orient = FloatArray(3)
    private var accelVals: FloatArray? = null
    private var magVals: FloatArray? = null

    private val sensorListener = object : SensorEventListener {
        override fun onSensorChanged(e: SensorEvent) {
            if (!running) return
            when (e.sensor.type) {
                Sensor.TYPE_GAME_ROTATION_VECTOR -> {
                    SensorManager.getRotationMatrixFromVector(rotMat, e.values)
                    SensorManager.getOrientation(rotMat, orient)
                    onGameYaw(Math.toDegrees(orient[0].toDouble()))
                }
                Sensor.TYPE_ROTATION_VECTOR -> {
                    SensorManager.getRotationMatrixFromVector(rotMat, e.values)
                    SensorManager.getOrientation(rotMat, orient)
                    val magDeg = Math.toDegrees(orient[0].toDouble())
                    if (fuseMode) {
                        magHeading = (((magDeg.roundToInt() % 360) + 360) % 360)
                        // v8.3.43：磁航向兜底阶段不再直接驱动显示（磁力计采样慢+抖 → 卡顿），
                        // 只在每次磁样本把融合航向朝磁航向慢拉 MAG_PULL_ALPHA，显示由 onGameYaw 陀螺增量顺滑驱动。
                        if (!fusedInit && !magDeg.isNaN()) {
                            val m = wrap360(magDeg)
                            if (!headingValid) { fusedHeading = m; headingValid = true }
                            else fusedHeading = wrap360(fusedHeading + wrap180(m - fusedHeading) * MAG_PULL_ALPHA)
                            onHeading(fusedHeading)
                        }
                    } else onHeading(magDeg)
                }
                Sensor.TYPE_ACCELEROMETER -> { accelVals = e.values.clone(); combineHeading() }
                Sensor.TYPE_MAGNETIC_FIELD -> { magVals = e.values.clone(); combineHeading() }
                Sensor.TYPE_PRESSURE -> { dPressureHpa = e.values[0] }   // v8.3.39 只读诊断
            }
        }
        override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) {}
    }

    private fun combineHeading() {
        val a = accelVals ?: return
        val m = magVals ?: return
        if (SensorManager.getRotationMatrix(rotMat, null, a, m)) {
            SensorManager.getOrientation(rotMat, orient)
            onHeading(Math.toDegrees(orient[0].toDouble()))
        }
    }

    private fun wrap180(x: Double): Double { var v = x % 360.0; if (v > 180.0) v -= 360.0; if (v <= -180.0) v += 360.0; return v }
    private fun wrap360(x: Double): Double { var v = x % 360.0; if (v < 0.0) v += 360.0; return v }

    /**
     * v8.3.41 融合航向：GAME_ROTATION_VECTOR（陀螺+加速度，无磁）的 yaw 逐帧差分累积。
     * v8.3.43：只要 fusion 已有可显示起点（磁航向兜底或 GPS 基准）就由这里每帧驱动显示，
     * 磁航向阶段也走陀螺增量（顺滑），磁航向只在 ROTATION_VECTOR 回调里慢拉修正。
     */
    private fun onGameYaw(deg: Double) {
        if (deg.isNaN()) return
        if (!gameInit) { gameInit = true; gamePrevYaw = deg; return }
        val delta = wrap180(deg - gamePrevYaw)
        gamePrevYaw = deg
        if (!headingValid) return
        fusedHeading = wrap360(fusedHeading + delta)
        onHeading(fusedHeading)
    }

    /** v8.3.41 融合航向：速度够、bearing 精度合格的 GPS 运动方向，按 FUSE_ALPHA 把融合航向慢慢拉正；其余情况只记录原因。 */
    private fun updateGpsHeading(loc: Location) {
        if (!fuseMode) return
        val speed = if (loc.hasSpeed()) loc.speed else Float.NaN
        gpsSpeedMs = speed
        if (loc.hasBearing()) gpsBearingDeg = loc.bearing.toDouble()
        val bAcc = if (Build.VERSION.SDK_INT >= 26 && loc.hasBearingAccuracy()) loc.bearingAccuracyDegrees else Float.NaN
        gpsBAcc = bAcc
        if (!loc.hasBearing()) { gpsWhy = "定位无 bearing"; return }
        if (System.currentTimeMillis() - loc.time > ALT_LOC_MAX_AGE_MS) { gpsWhy = "定位旧（缓存点）"; return }
        if (speed.isNaN() || speed < FUSE_MIN_SPEED) { gpsWhy = "速度 %.1f m/s < %.1f".format(speed, FUSE_MIN_SPEED); return }
        if (!bAcc.isNaN() && bAcc > FUSE_BEARING_ACC) { gpsWhy = "bearing 精度 ±%.0f° 太差".format(bAcc); return }
        val b = wrap360(loc.bearing.toDouble())
        gpsAt = SystemClock.elapsedRealtime()
        if (!fusedInit) {
            fusedInit = true
            // v8.3.43：若此前已有显示起点（磁航向兜底，headingValid=true），fusedHeading 就是当前显示角，
            // 靠下面的 α 慢慢拉正（不瞬跳）；没有起点（无磁力计）就直接以 GPS 航向为起点。
            if (!headingValid) { fusedHeading = b; headingValid = true }
        }
        fusedHeading = wrap360(fusedHeading + wrap180(b - fusedHeading) * FUSE_ALPHA)
        gpsWhy = ""
        onHeading(fusedHeading)
    }

    /** 方位角：0=北，顺时针 0..359。变化 ≥3° 且间隔 ≥200 ms 立即发；其余交给心跳。 */
    private fun onHeading(degRaw: Double) {
        if (!running || degRaw.isNaN()) return
        val deg = (((degRaw.roundToInt() % 360) + 360) % 360)
        headPending = deg
        val now = SystemClock.elapsedRealtime()
        if (BleLink.verified && (headSent < 0 || headingDiff(deg, headSent) >= HEAD_STEP) && now - headSentAt >= HEAD_MIN_GAP_MS) {
            headSent = deg; headSentAt = now
            BleLink.sendEvent("#H,$deg")
        }
    }

    private fun headingDiff(a: Int, b: Int): Int = abs(((a - b + 540) % 360) - 180)

    /** v8.3.39 开发者选项用：摊开这条链路的全部原始字段，便于和手机指南针对比。 */
    fun diagText(): String {
        if (!running) return "海拔 / 航向诊断：未运行（未连蓝牙或未授定位权限）"
        val age = if (lastLocAt == 0L) "—" else "${(SystemClock.elapsedRealtime() - lastLocAt) / 1000}s"
        val sb = StringBuilder()
        sb.append("海拔 / 航向诊断（$APP_VERSION）\n")
        sb.append("alt(椭球高)=%.1f · msl=%.1f · hasMsl=%s\n".format(dElev, dMsl, dHasMsl))
        sb.append("vacc=%.1f · hacc=%.1f · 定位age=%ds\n".format(dVacc, dAcc, dAgeS))
        sb.append("窗口均值=%.1f → 发送 #A,%d（上次更新 %s 前）".format(dAvg, altPending, age))
        if (dWhy.isNotEmpty()) sb.append(" · 最近丢弃：").append(dWhy)
        sb.append("\n")
        sb.append(if (dPressureHpa.isNaN()) "气压传感器：无"
            else "气压=%.1f hPa → 标准大气海拔 %.1f m（仅诊断，未参与 #A）".format(dPressureHpa, pressureToAlt(dPressureHpa)))
        // ---- v8.3.41 融合航向诊断 ----
        val nowEl = SystemClock.elapsedRealtime()
        sb.append("\n\n航向诊断（v8.3.41 融合：GPS 航向 + 6 轴姿态，不用磁力计）\n")
        sb.append("模式=").append(if (fuseMode) "融合（GAME_ROTATION_VECTOR）" else "磁（回退旧逻辑）").append("\n")
        sb.append("融合状态=").append(
            if (!fusedInit) "未初始化 → 暂用磁航向显示（等速度 ≥${FUSE_MIN_SPEED} m/s 且 bearing 合格的 GPS 航向）"
            else if (gpsAt == 0L) "已初始化" else "已初始化 · 最近 GPS 校正 ${(nowEl - gpsAt) / 1000}s 前"
        ).append("\n")
        sb.append("显示来源=").append(
            if (!fuseMode) "磁（旧逻辑）"
            else if (!fusedInit) "磁航向兜底（陀螺平滑驱动，GPS 未就绪）"
            else "融合航向（陀螺 + GPS 校正）"
        ).append("\n")
        sb.append("融合航向=").append(if (fusedInit) "%.0f°".format(fusedHeading) else "—")
            .append(" · 待发 #H=").append(if (headPending >= 0) "${headPending}°" else "—").append("\n")
        sb.append("磁航向(仅对比)=").append(if (magHeading >= 0) "${magHeading}°" else "—").append("\n")
        sb.append("GPS：速度=").append(if (gpsSpeedMs.isNaN()) "—" else "%.1f km/h".format(gpsSpeedMs * 3.6))
            .append(" · bearing=").append(if (gpsBearingDeg.isNaN()) "—" else "%.0f°".format(gpsBearingDeg))
            .append(" · 精度=").append(if (gpsBAcc.isNaN()) "—" else "±%.0f°".format(gpsBAcc)).append("\n")
        sb.append("GPS 航向未采用：").append(if (gpsWhy.isEmpty()) "无（正常）" else gpsWhy)
        // ---- v8.3.52 #GM 运动状态诊断（圆屏水平仪自动回中用）----
        sb.append("\n\n运动状态 #GM（v8.3.52）：")
        sb.append(if (!BleLink.gMotionSupported) "圆屏未声明 CAP,GMOT（旧固件?）" else "现在会发 status=${motionStatus()}（0 停车 / 1 运动 / 2 未知）")
        return sb.toString()
    }

    private fun pressureToAlt(hpa: Float) = 44330.0 * (1.0 - Math.pow((hpa / 1013.25).toDouble(), 0.190284))

    /**
     * v8.3.52 #GM 运动状态（对齐 iOS GMotionReporter）：0=停车(速度≤0.3 m/s) 1=运动(速度≥1 m/s) 2=未知。
     * 定位年龄 0~2 s、水平精度 ≤20 m、有速度；速度精度有值时 ≤1.5 m/s（部分机型不提供，缺失则不卡这一项）。
     */
    fun motionStatus(): Int {
        if (!running || locFixElapsedMs <= 0L) return 2
        val age = SystemClock.elapsedRealtime() - locFixElapsedMs
        if (age < 0L || age > 2000L) return 2
        val hAcc = locHAcc; val sp = locSpeedMs; val sa = locSpeedAcc
        if (hAcc.isNaN() || hAcc !in 0f..20f || sp.isNaN() || sp < 0f) return 2
        if (!sa.isNaN() && sa > 1.5f) return 2
        return if (sp <= 0.3f) 0 else if (sp >= 1.0f) 1 else 2
    }

    /** 圆屏声明 CAP,GMOT 后立刻补发一次（不等 1 s 心跳）。 */
    fun refreshMotion() {
        if (BleLink.verified && BleLink.gMotionSupported) BleLink.sendEvent("#GM," + motionStatus())
    }

    private val heartbeat = object : Runnable {
        override fun run() {
            if (!running) return
            val now = SystemClock.elapsedRealtime()
            if (BleLink.verified) {
                val a = altPending
                if (a > 0 && now - lastLocAt <= ALT_STALE_MS && (a != altSent || now - altSentAt >= ALT_HEARTBEAT_MS)) {
                    altSent = a; altSentAt = now
                    BleLink.sendEvent("#A,$a")
                }
                val h = headPending
                if (h >= 0 && (h != headSent || now - headSentAt >= HEAD_HEARTBEAT_MS)) {
                    headSent = h; headSentAt = now
                    BleLink.sendEvent("#H,$h")
                }
                // v8.3.52 每秒上报 #GM 运动状态（圆屏 3 s 超时；圆屏水平仪长窗自动回中只认 #GM,1 的帧）
                if (BleLink.gMotionSupported) BleLink.sendEvent("#GM," + motionStatus())
            }
            handler.postDelayed(this, 1000L)
        }
    }
}
