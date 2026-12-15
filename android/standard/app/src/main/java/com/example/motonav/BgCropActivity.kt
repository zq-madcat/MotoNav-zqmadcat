package com.example.motonav

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Path
import android.graphics.drawable.GradientDrawable
import android.media.ExifInterface
import android.net.Uri
import android.os.Bundle
import android.view.Gravity
import android.view.MotionEvent
import android.view.ScaleGestureDetector
import android.view.View
import android.view.Window
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import java.io.ByteArrayOutputStream

/**
 * v8.3.30 背景图裁剪：相册选完图后逐张进来调整「哪一块落在圆屏正中」。
 * 圆形遮罩里就是圆屏实际能看到的范围（466×466 的内切圆）；
 * 单指拖图移动、双指捏合缩放；不调就「下一张 / 跳过」用自动居中。
 * 「完成」后每张生成 466×466 JPEG，交给 BgFeeder.setCropped 写盘并同步圆屏。
 */
class BgCropActivity : Activity() {

    companion object {
        const val EXTRA_URIS = "uris"
        const val EXTRA_APPEND = "append"
        const val PX = 466
        const val QUALITY = 82

        /** append=true：结果追加到现有图库（图库页「添加图片」）；false：整体替换 */
        fun intent(ctx: Context, uris: List<Uri>, append: Boolean = false): Intent =
            Intent(ctx, BgCropActivity::class.java)
                .putParcelableArrayListExtra(EXTRA_URIS, ArrayList(uris))
                .putExtra(EXTRA_APPEND, append)
    }

    private val BG = Color.parseColor("#0E0A14")
    private val CARD = Color.parseColor("#1A1424")
    private val STROKE = Color.parseColor("#2C2338")
    private val TEXT = Color.parseColor("#F3EEF8")
    private val SUB = Color.parseColor("#9D93AB")
    private val PINK = Color.parseColor("#FF4FB4")
    private val CYAN = Color.parseColor("#43E1F0")

    private lateinit var cropView: CropView
    private lateinit var countLabel: TextView
    private lateinit var nextBtn: TextView
    private var uris: ArrayList<Uri> = ArrayList()
    private var index = 0
    private var appendMode = false
    private val results = ArrayList<ByteArray?>()

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()
    private fun toast(s: String) = Toast.makeText(this, s, Toast.LENGTH_SHORT).show()

    /** v8.3.36 状态栏高度：Android 15 起 targetSdk 35 强制 edge-to-edge，内容会画到状态栏下面 */
    private fun statusBarHeight(): Int {
        val id = resources.getIdentifier("status_bar_height", "dimen", "android")
        return if (id > 0) resources.getDimensionPixelSize(id) else 0
    }

    @Suppress("DEPRECATION")
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        requestWindowFeature(Window.FEATURE_NO_TITLE)
        window.statusBarColor = BG
        window.navigationBarColor = BG
        uris = intent.getParcelableArrayListExtra(EXTRA_URIS) ?: ArrayList()
        appendMode = intent.getBooleanExtra(EXTRA_APPEND, false)
        if (uris.isEmpty()) { finish(); return }
        buildUi()
        load(0)
    }

    override fun onDestroy() {
        if (::cropView.isInitialized) cropView.release()
        super.onDestroy()
    }

    private fun buildUi() {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(BG)
            setPadding(0, statusBarHeight(), 0, 0)      // v8.3.36 顶部让出系统状态栏
        }
        // 顶部：第几张 + 全部自动居中
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(18), dp(12), dp(18), dp(4))
        }
        countLabel = TextView(this).apply { setTextColor(TEXT); textSize = 16f }
        bar.addView(countLabel, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        bar.addView(TextView(this).apply {
            text = "全部自动居中"
            setTextColor(CYAN); textSize = 14f
            setPadding(dp(12), dp(8), dp(4), dp(8))
            setOnClickListener { autoAllRemaining() }
        })
        root.addView(bar)

        cropView = CropView(this)
        root.addView(cropView, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))

        root.addView(TextView(this).apply {
            text = "单指拖动图片 · 双指捏合缩放 · 圆圈内就是圆屏看到的范围"
            setTextColor(SUB); textSize = 12f; gravity = Gravity.CENTER
            setPadding(dp(16), dp(4), dp(16), dp(8))
        })

        val btns = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            setPadding(dp(12), dp(4), dp(12), dp(22))
        }
        btns.addView(btn("自动居中", CARD, TEXT) { cropView.fit() }, lpBtn())
        btns.addView(btn("跳过", CARD, SUB) { next(false) }, lpBtn())
        nextBtn = btn("下一张", PINK, Color.WHITE) { next(true) }
        btns.addView(nextBtn, lpBtn())
        root.addView(btns)
        setContentView(root)
    }

    private fun btn(text: String, bg: Int, fg: Int, onClick: () -> Unit) = TextView(this).apply {
        this.text = text
        textSize = 16f
        setTextColor(fg)
        gravity = Gravity.CENTER
        background = GradientDrawable().apply { cornerRadius = dp(24).toFloat(); setColor(bg) }
        setPadding(dp(4), dp(13), dp(4), dp(13))
        setOnClickListener { onClick() }
    }

    private fun lpBtn() = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
        leftMargin = dp(6); rightMargin = dp(6)
    }

    /** 解码一张图：限制到 ≤2400 像素并应用 EXIF 旋转（相机竖拍的照片） */
    private fun decode(uri: Uri): Bitmap? {
        return try {
            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, bounds) }
            if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null
            var sample = 1
            while (maxOf(bounds.outWidth, bounds.outHeight) / (sample * 2) > 2400) sample *= 2
            val opts = BitmapFactory.Options().apply {
                inSampleSize = sample
                inPreferredConfig = Bitmap.Config.ARGB_8888
            }
            var bmp = contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, opts) } ?: return null
            var deg = 0
            contentResolver.openInputStream(uri)?.use { ins ->
                when (ExifInterface(ins).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)) {
                    ExifInterface.ORIENTATION_ROTATE_90 -> deg = 90
                    ExifInterface.ORIENTATION_ROTATE_180 -> deg = 180
                    ExifInterface.ORIENTATION_ROTATE_270 -> deg = 270
                }
            }
            if (deg != 0) {
                val m = Matrix().apply { postRotate(deg.toFloat()) }
                val r = Bitmap.createBitmap(bmp, 0, 0, bmp.width, bmp.height, m, true)
                if (r !== bmp) { bmp.recycle(); bmp = r }
            }
            bmp
        } catch (_: Exception) { null }
    }

    private fun load(i: Int) {
        index = i
        countLabel.text = "第 ${i + 1} / ${uris.size} 张"
        nextBtn.text = if (i == uris.size - 1) "完成" else "下一张"
        val bmp = decode(uris[i])
        if (bmp == null) {
            toast("这张图读不出来，已跳过")
            while (results.size <= i) results.add(null)
            results[i] = null
            if (i >= uris.size - 1) finishWith() else load(i + 1)
            return
        }
        cropView.setBitmap(bmp)
    }

    /** 导出当前这张（keep=false 时用自动居中）并进入下一张；最后一张直接完成 */
    private fun next(keep: Boolean) {
        if (!keep) cropView.fit()
        val bytes = cropView.export()
        if (results.size <= index) { while (results.size <= index) results.add(null) }
        results[index] = bytes
        if (index >= uris.size - 1) { finishWith(); return }
        load(index + 1)
    }

    /** 当前这张及后面所有图都用自动居中，直接收尾 */
    private fun autoAllRemaining() {
        while (results.size <= index) results.add(null)
        if (results[index] == null) results[index] = cropView.autoBytes()
        for (i in index + 1 until uris.size) {
            while (results.size <= i) results.add(null)
            val bmp = decode(uris[i]) ?: continue
            cropView.setBitmap(bmp)
            cropView.fit()
            results[i] = cropView.export()
            cropView.release()
        }
        finishWith()
    }

    private fun finishWith() {
        val out = ArrayList<ByteArray>()
        for (b in results) if (b != null && b.isNotEmpty()) out.add(b)
        if (out.isEmpty()) {
            toast("没有可用的图片")
            setResult(RESULT_CANCELED)
            finish()
            return
        }
        if (appendMode) BgFeeder.appendCropped(applicationContext, out)
        else BgFeeder.setCropped(applicationContext, out)
        setResult(RESULT_OK)
        finish()
    }
}

/**
 * 裁剪视图：固定圆形窗口 + 可拖动缩放的图片。
 * 图片矩阵：视图坐标 = 图片坐标 * (base * scale) + (tx, ty)。
 * 约束：圆的外接正方形始终被图片完全覆盖（图片边缘不会露进圆里）。
 */
private class CropView(context: Context) : View(context) {

    private var bmp: Bitmap? = null
    private var base = 1f          // 「自动居中」时图片像素到视图像素的缩放
    private var scale = 1f         // 相对 base 的放大倍数（1..MAX_ZOOM）
    private var tx = 0f
    private var ty = 0f
    private var lastX = 0f
    private var lastY = 0f
    private var lastN = 0

    private val bmpPaint = Paint(Paint.FILTER_BITMAP_FLAG)
    private val maskPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xB4000000.toInt() }
    private val ringPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#43E1F0")
        style = Paint.Style.STROKE
        strokeWidth = dpF(2f)
    }
    private val crossPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0x40FFFFFF
        strokeWidth = dpF(1f)
    }
    private val maskPath = Path()
    private val matrix = Matrix()

    private val sc = ScaleGestureDetector(context, object : ScaleGestureDetector.SimpleOnScaleGestureListener() {
        override fun onScale(d: ScaleGestureDetector): Boolean {
            val b = bmp ?: return false
            if (width == 0) return false
            val k = (scale * d.scaleFactor).coerceIn(1f, MAX_ZOOM) / scale
            if (k == 1f) return true
            // 绕两指焦点缩放
            tx = d.focusX - (d.focusX - tx) * k
            ty = d.focusY - (d.focusY - ty) * k
            scale *= k
            clamp()
            invalidate()
            return true
        }
    })

    private fun dpF(v: Float) = v * resources.displayMetrics.density

    private fun radius(): Float = minOf(width, height) / 2f - dpF(14f)

    fun setBitmap(b: Bitmap) {
        val old = bmp
        bmp = b
        scale = 1f
        if (width > 0) fit()
        if (old != null && old !== b && !old.isRecycled) old.recycle()
    }

    /** 释放当前位图（离开前） */
    fun release() {
        bmp?.let { if (!it.isRecycled) it.recycle() }
        bmp = null
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (bmp != null) fit()
    }

    /** 自动居中：短边刚好铺满圆（2R），居中摆放 */
    fun fit() {
        val b = bmp ?: return
        if (width == 0 || height == 0) return
        val r = radius()
        base = (2f * r) / minOf(b.width, b.height)
        scale = 1f
        tx = width / 2f - b.width * base / 2f
        ty = height / 2f - b.height * base / 2f
        clamp()
        invalidate()
    }

    private fun clamp() {
        val b = bmp ?: return
        if (width == 0 || height == 0) return
        val s = base * scale
        val cx = width / 2f
        val cy = height / 2f
        val r = radius()
        val minTx = cx + r - b.width * s
        val maxTx = cx - r
        tx = if (minTx <= maxTx) tx.coerceIn(minTx, maxTx) else (minTx + maxTx) / 2f
        val minTy = cy + r - b.height * s
        val maxTy = cy - r
        ty = if (minTy <= maxTy) ty.coerceIn(minTy, maxTy) else (minTy + maxTy) / 2f
    }

    override fun onDraw(canvas: Canvas) {
        val b = bmp ?: return
        val s = base * scale
        matrix.setScale(s, s)
        matrix.postTranslate(tx, ty)
        canvas.drawBitmap(b, matrix, bmpPaint)

        val cx = width / 2f
        val cy = height / 2f
        val r = radius()
        // 圆外压暗（圆内 = 圆屏实际可见区域）
        maskPath.reset()
        maskPath.fillType = Path.FillType.EVEN_ODD
        maskPath.addRect(0f, 0f, width.toFloat(), height.toFloat(), Path.Direction.CW)
        maskPath.addCircle(cx, cy, r, Path.Direction.CW)
        canvas.drawPath(maskPath, maskPaint)
        canvas.drawCircle(cx, cy, r, ringPaint)
        // 中心小十字
        canvas.drawLine(cx - dpF(10f), cy, cx + dpF(10f), cy, crossPaint)
        canvas.drawLine(cx, cy - dpF(10f), cx, cy + dpF(10f), crossPaint)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (bmp == null) return false
        sc.onTouchEvent(event)
        val pc = event.pointerCount
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> { lastX = event.x; lastY = event.y }
            MotionEvent.ACTION_MOVE -> {
                if (pc == 1 && lastN == 1 && !sc.isInProgress) {
                    val dx = event.x - lastX
                    val dy = event.y - lastY
                    if (dx != 0f || dy != 0f) {
                        tx += dx; ty += dy
                        clamp()
                        invalidate()
                    }
                }
            }
        }
        lastX = event.x
        lastY = event.y
        lastN = pc
        return true
    }

    /** 视图圆的外接正方形 → 原图坐标裁切 → 466×466 JPEG */
    fun export(): ByteArray? {
        val b = bmp ?: return null
        if (width == 0 || height == 0) return null
        val s = base * scale
        val cx = width / 2f
        val cy = height / 2f
        val r = radius()
        val bw = b.width
        val bh = b.height
        val side = (2f * r / s).toInt().coerceIn(1, minOf(bw, bh))
        val x0 = ((cx - r - tx) / s).toInt().coerceIn(0, bw - side)
        val y0 = ((cy - r - ty) / s).toInt().coerceIn(0, bh - side)
        return try {
            val crop = Bitmap.createBitmap(b, x0, y0, side, side)
            val out = Bitmap.createScaledBitmap(crop, BgCropActivity.PX, BgCropActivity.PX, true)
            val bout = ByteArrayOutputStream()
            out.compress(Bitmap.CompressFormat.JPEG, BgCropActivity.QUALITY, bout)
            if (out !== crop) out.recycle()
            if (crop !== b) crop.recycle()
            bout.toByteArray()
        } catch (_: Exception) { null }
    }

    /** 不动当前画面：按自动居中的构图导出一份（用于「全部自动居中」） */
    fun autoBytes(): ByteArray? {
        val kTx = tx; val kTy = ty; val kS = scale
        fit()
        val out = export()
        tx = kTx; ty = kTy; scale = kS
        return out
    }

    companion object {
        private const val MAX_ZOOM = 5f
    }
}
