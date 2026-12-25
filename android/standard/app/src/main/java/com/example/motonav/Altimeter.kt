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
 *  - 方位：TYPE_ROTATION_VECTOR（缺失时退化为加速度+磁场），azimuth 0..359，
 *    变化 ≥3° 即时发 `#H,<度>`，另每 2 s 心跳重发（圆屏 5 s 超时只画环带不画字母）。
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
    private const val HEAD_STEP = 3                // 方位变化 ≥3° 才发
    private const val HEAD_MIN_GAP_MS = 200L       // 方位两次发送的最小间隔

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
        dElev = Double.NaN; dMsl = Double.NaN; dHasMsl = false; dVacc = Float.NaN; dAcc = Float.NaN
        dAgeS = -1; dWhy = ""; dAvg = Double.NaN; dPressureHpa = Float.NaN
        running = true
        try {
            lm.getLastKnownLocation(LocationManager.GPS_PROVIDER)?.let { onLocation(it) }
            lm.requestLocationUpdates(
                LocationManager.GPS_PROVIDER, 1000L, 0f, locationListener, Looper.getMainLooper()
            )
        } catch (e: Exception) {
            Log.i(TAG, "location updates unavailable: ${e.message}")
        }
        val rot = sm.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR)
        if (rot != null) {
            sm.registerListener(sensorListener, rot, SensorManager.SENSOR_DELAY_UI)
        } else {
            sm.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)?.let {
                sm.registerListener(sensorListener, it, SensorManager.SENSOR_DELAY_UI)
            }
            sm.getDefaultSensor(Sensor.TYPE_MAGNETIC_FIELD)?.let {
                sm.registerListener(sensorListener, it, SensorManager.SENSOR_DELAY_UI)
            }
        }
        // v8.3.39 气压传感器只读诊断（不参与 #A）
        sm.getDefaultSensor(Sensor.TYPE_PRESSURE)?.let {
            sm.registerListener(sensorListener, it, SensorManager.SENSOR_DELAY_UI)
        }
        handler.postDelayed(heartbeat, 1000L)
        Log.i(TAG, "started rotVector=${rot != null} pressureSensor=${sm.getDefaultSensor(Sensor.TYPE_PRESSURE) != null}")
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
        accelVals = null; magVals = null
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
        // ---- v8.3.39 先记诊断：无论接受还是丢弃都能在开发者选项里看到 ----
        dElev = if (loc.hasAltitude()) loc.altitude else Double.NaN
        dHasMsl = Build.VERSION.SDK_INT >= 31 && loc.hasMslAltitude()
        dMsl = if (dHasMsl) loc.mslAltitudeMeters else Double.NaN
        dVacc = if (Build.VERSION.SDK_INT >= 31 && loc.hasVerticalAccuracy()) loc.verticalAccuracyMeters else Float.NaN
        dAcc = if (loc.hasAccuracy()) loc.accuracy else Float.NaN
        dAgeS = ((System.currentTimeMillis() - loc.time) / 1000L).toInt()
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
                Sensor.TYPE_ROTATION_VECTOR -> {
                    SensorManager.getRotationMatrixFromVector(rotMat, e.values)
                    SensorManager.getOrientation(rotMat, orient)
                    onHeading(Math.toDegrees(orient[0].toDouble()))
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

    /** 方位角：0=北，顺时针 0..359（手机顶部指向）。变化 ≥3° 且间隔 ≥200 ms 立即发；其余交给心跳。 */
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
        if (!running) return "海拔诊断：未运行（未连蓝牙或未授定位权限）"
        val age = if (lastLocAt == 0L) "—" else "${(SystemClock.elapsedRealtime() - lastLocAt) / 1000}s"
        val sb = StringBuilder()
        sb.append("海拔诊断（v8.3.39）\n")
        sb.append("alt(椭球高)=%.1f · msl=%.1f · hasMsl=%s\n".format(dElev, dMsl, dHasMsl))
        sb.append("vacc=%.1f · hacc=%.1f · 定位age=%ds\n".format(dVacc, dAcc, dAgeS))
        sb.append("窗口均值=%.1f → 发送 #A,%d（上次更新 %s 前）".format(dAvg, altPending, age))
        if (dWhy.isNotEmpty()) sb.append(" · 最近丢弃：").append(dWhy)
        sb.append("\n")
        sb.append(if (dPressureHpa.isNaN()) "气压传感器：无"
            else "气压=%.1f hPa → 标准大气海拔 %.1f m（仅诊断，未参与 #A）".format(dPressureHpa, pressureToAlt(dPressureHpa)))
        return sb.toString()
    }

    private fun pressureToAlt(hpa: Float) = 44330.0 * (1.0 - Math.pow((hpa / 1013.25).toDouble(), 0.190284))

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
            }
            handler.postDelayed(this, 1000L)
        }
    }
}
