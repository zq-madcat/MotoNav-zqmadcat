package com.example.motonav

import android.graphics.Bitmap
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import java.util.concurrent.Executors

/**
 * 负责复杂路口放大图的缩放、转码与 BLE 推送管理。
 */
object CrossFeeder {
    // v8.3.47 与固件 v7.12.46 接管画面一致：模型图按 320×180 出图，来了不再缩放；实景图(如 400×400)等比缩进 320×180
    private const val TARGET_MAX_W = 320
    private const val TARGET_MAX_H = 180

    private val worker = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())
    private var crossId = 0
    private var revision = 0L
    private val log = ArrayDeque<String>()          // v8.3.46 诊断：保留最近 6 条，避免被后续 hide 覆盖
    @Volatile var isShowing = false
        private set
    /** v8.3.45 诊断：最近 6 条收到/编码/发送/隐藏记录（诊断弹窗显示） */
    @Volatile var lastInfo = "（还没发过路口放大图）"
        private set

    private fun hhmmss(): String = try { java.time.LocalTime.now().withNano(0).toString() } catch (_: Throwable) { "" }
    private fun note(line: String) {
        synchronized(log) {
            log.addLast("${hhmmss()} $line")
            while (log.size > 6) log.removeFirst()
            lastInfo = log.joinToString("\n")
        }
    }

    fun sendCross(bitmap: Bitmap) {
        if (bitmap.isRecycled) { note("收到图但已 recycle，跳过"); return }
        if (!BleLink.crossSupported) {
            note("收到 ${bitmap.width}×${bitmap.height}，但圆屏不支持 CAP,CROSS（固件未升级?），未发送")
            return
        }
        val expectedRevision = ++revision
        isShowing = true
        val origW = bitmap.width
        val origH = bitmap.height
        if (origW <= 0 || origH <= 0) { note("收到空尺寸图，跳过"); return }

        // 计算等比缩放尺寸
        val scale = minOf(TARGET_MAX_W.toFloat() / origW, TARGET_MAX_H.toFloat() / origH, 1.0f)
        val dstW = (((origW * scale).toInt().coerceIn(2, TARGET_MAX_W)) and -2).coerceAtLeast(2) // 偶数宽；不放大
        val dstH = (origH * scale).toInt().coerceIn(2, TARGET_MAX_H)
        note("收到 ${origW}×${origH} → 缩放 ${dstW}×${dstH}，编码中")

        val scaled = Bitmap.createScaledBitmap(bitmap, dstW, dstH, true)
        val argb = IntArray(dstW * dstH)
        scaled.getPixels(argb, 0, dstW, 0, 0, dstW, dstH)
        if (scaled !== bitmap) scaled.recycle()

        worker.execute {
            val t0 = SystemClock.elapsedRealtime()
            val encoded = CrossPacket.encode(argb, dstW, dstH)
            val ms = SystemClock.elapsedRealtime() - t0
            main.post {
                if (encoded == null) { note("编码失败（${dstW}×${dstH}）"); return@post }
                if (!isShowing || revision != expectedRevision || !BleLink.crossSupported) {
                    note("${dstW}×${dstH} 编码完成但已被新图/隐藏取代，未发送")
                    return@post
                }
                crossId = (crossId + 1) and 0xFF
                BleLink.sendBulk(CrossPacket.TYPE_CROSS, crossId, encoded.wireBytes)
                BleLink.send("#X,1")
                note("已发 ${origW}×${origH} → ${dstW}×${dstH}，包 ${encoded.wireBytes.size} B（编码 ${ms}ms，id=$crossId）")
            }
        }
    }

    fun hideCross() {
        revision++
        val was = isShowing
        isShowing = false
        BleLink.cancelBulk(CrossPacket.TYPE_CROSS)
        if (!was) return                                    // v8.3.47 之前没显示过就不发 #X,0、不记日志（模型图 show/hide 很频繁，避免刷屏）
        if (BleLink.crossSupported) {
            BleLink.send("#X,0")
            note("隐藏（发 #X,0）")
        } else {
            note("隐藏（圆屏不支持，未发 #X,0）")
        }
    }
}
