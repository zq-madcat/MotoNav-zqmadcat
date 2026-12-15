package com.example.motonav

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Bundle
import android.view.Gravity
import android.view.View
import android.view.Window
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import java.io.File

/**
 * v8.3.31 背景图库管理页（手机端小图库）：
 * 网格浏览全部 466×466 小图，角标显示「圆屏槽 N / 排队」；
 * 每张右上角 ✕ 单删、右上角「多选」批量删；点图看大图并可删；
 * 底部「添加图片」（相册多选 → 裁剪页 → 追加进图库）、「清空图库」。
 * 增删后由 BgFeeder 自动重新同步圆屏 5 个槽位（已连接时）。
 */
class BgGalleryActivity : Activity() {

    companion object {
        private const val REQ_PICK = 101
        private const val REQ_CROP = 102
        private const val PAGE = 50          // v8.3.34 每页最多显示 50 张缩略图（图库上限 200 张，分批显示）
    }

    private val BG = Color.parseColor("#0E0A14")
    private val CARD = Color.parseColor("#1A1424")
    private val TEXT = Color.parseColor("#F3EEF8")
    private val SUB = Color.parseColor("#9D93AB")
    private val PINK = Color.parseColor("#FF4FB4")
    private val CYAN = Color.parseColor("#43E1F0")
    private val RED = Color.parseColor("#FF5A6A")

    private lateinit var titleLabel: TextView
    private lateinit var subLabel: TextView
    private lateinit var multiBtn: TextView
    private lateinit var gridWrap: LinearLayout
    private lateinit var bottomBar: LinearLayout
    private lateinit var addBtn: TextView
    private lateinit var clearBtn: TextView

    private var files: List<File> = emptyList()
    private var multi = false
    private val selected = HashSet<Int>()
    private var shown = PAGE               // 当前显示到第几张（「显示更多」每次 +PAGE）

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()
    private fun toast(s: String) = Toast.makeText(this, s, Toast.LENGTH_SHORT).show()

    /** v8.3.36 状态栏高度：Android 15 起 targetSdk 35 强制 edge-to-edge，内容会画到状态栏下面 */
    private fun statusBarHeight(): Int {
        val id = resources.getIdentifier("status_bar_height", "dimen", "android")
        return if (id > 0) resources.getDimensionPixelSize(id) else 0
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        requestWindowFeature(Window.FEATURE_NO_TITLE)
        window.statusBarColor = BG
        window.navigationBarColor = BG
        BgFeeder.init(applicationContext)
        buildUi()
        reload()
    }

    override fun onResume() {
        super.onResume()
        BgFeeder.onLibraryChanged = { reload() }
        reload()
    }

    override fun onPause() {
        BgFeeder.onLibraryChanged = null
        super.onPause()
    }

    private fun buildUi() {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(BG)
            setPadding(0, statusBarHeight(), 0, 0)      // v8.3.36 顶栏让出系统状态栏，标题和「多选」不再被盖住
        }

        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(16), dp(14), dp(10), dp(6))
        }
        val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        titleLabel = TextView(this).apply { setTextColor(TEXT); textSize = 19f }
        subLabel = TextView(this).apply { setTextColor(SUB); textSize = 12f; setPadding(0, dp(2), 0, 0) }
        col.addView(titleLabel)
        col.addView(subLabel)
        bar.addView(col, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        multiBtn = TextView(this).apply {
            text = "多选"
            setTextColor(CYAN)
            textSize = 15f
            setPadding(dp(10), dp(10), dp(10), dp(10))
            setOnClickListener { toggleMulti() }
        }
        bar.addView(multiBtn)
        root.addView(bar)

        val sv = ScrollView(this)
        gridWrap = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(14), dp(6), dp(14), dp(12))
        }
        sv.addView(gridWrap)
        root.addView(sv, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))

        bottomBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            setPadding(dp(14), dp(8), dp(14), dp(22))
        }
        addBtn = btn("＋ 添加图片", PINK, Color.WHITE) { pickImages() }
        clearBtn = btn("清空图库", CARD, SUB) { confirmClear() }
        paintBottom()
        root.addView(bottomBar)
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

    private fun paintBottom() {
        bottomBar.removeAllViews()
        if (multi) {
            bottomBar.addView(btn("删除所选 (${selected.size})", RED, Color.WHITE) { confirmDelete(HashSet(selected)) }, lpBtn())
            bottomBar.addView(btn("取消多选", CARD, TEXT) { toggleMulti() }, lpBtn())
        } else {
            bottomBar.addView(addBtn, lpBtn())
            bottomBar.addView(clearBtn, lpBtn())
        }
    }

    private fun toggleMulti() {
        multi = !multi
        selected.clear()
        multiBtn.text = if (multi) "取消" else "多选"
        reload()
    }

    private fun reload() {
        files = BgFeeder.images()
        if (files.isEmpty() && multi) { multi = false; selected.clear() }
        selected.removeAll { it !in files.indices }
        multiBtn.text = if (multi) "取消" else "多选"
        multiBtn.visibility = if (files.isEmpty()) View.GONE else View.VISIBLE
        titleLabel.text = "背景图库 · ${files.size} / ${BgFeeder.MAX_IMAGES} 张"
        val onDev = BgFeeder.onDeviceCount()
        val base = when {
            onDev < 0 -> "圆屏最多存 ${BgFeeder.SLOTS} 张（连上圆屏后显示同步状态）"
            files.size > onDev -> "圆屏存 $onDev/${BgFeeder.SLOTS} 张 · 其余 ${files.size - onDev} 张在手机排队轮换"
            else -> "圆屏存 $onDev/${BgFeeder.SLOTS} 张 · 全部在圆屏（本地循环播放，不用再传）"
        }
        subLabel.text = if (files.isEmpty()) "还没有图片：点下面「＋ 添加图片」从相册选" else base
        buildGrid()
        paintBottom()
    }

    private fun buildGrid() {
        gridWrap.removeAllViews()
        if (files.isEmpty()) {
            gridWrap.addView(TextView(this).apply {
                text = "图库是空的\n点下面「＋ 添加图片」从相册选照片（可多选）"
                setTextColor(SUB); textSize = 14f; gravity = Gravity.CENTER
                setPadding(0, dp(56), 0, 0)
            })
            return
        }
        val cols = 3
        val cell = (resources.displayMetrics.widthPixels - dp(28)) / cols - dp(8)
        val showN = minOf(files.size, shown)
        var row: LinearLayout? = null
        for (i in 0 until showN) {
            if (i % cols == 0) {
                row = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
                gridWrap.addView(row, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT))
            }
            row!!.addView(makeCell(i), LinearLayout.LayoutParams(cell, cell).apply {
                leftMargin = dp(4); rightMargin = dp(4); topMargin = dp(4); bottomMargin = dp(4)
            })
        }
        if (files.size > showN) {
            gridWrap.addView(TextView(this).apply {
                text = "显示更多（还有 ${files.size - showN} 张）"
                setTextColor(CYAN); textSize = 13f; gravity = Gravity.CENTER
                setPadding(0, dp(14), 0, dp(6))
                setOnClickListener { shown += PAGE; reload() }
            }, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT))
        }
    }

    private fun thumb(f: File): Bitmap? = try {
        BitmapFactory.decodeFile(f.absolutePath, BitmapFactory.Options().apply { inSampleSize = 2 })
    } catch (_: Exception) { null }

    private fun makeCell(i: Int): View {
        val cell = FrameLayout(this).apply { setBackgroundColor(CARD) }
        val iv = ImageView(this).apply {
            scaleType = ImageView.ScaleType.CENTER_CROP
            setImageBitmap(thumb(files[i]))
        }
        cell.addView(iv, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))

        if (multi) {
            val on = i in selected
            val mark = TextView(this).apply {
                text = if (on) "✓" else ""
                textSize = 16f
                setTextColor(Color.WHITE)
                gravity = Gravity.CENTER
                background = GradientDrawable().apply {
                    shape = GradientDrawable.OVAL
                    setColor(if (on) PINK else 0x99000000.toInt())
                    setStroke(dp(2), if (on) PINK else Color.WHITE)
                }
            }
            cell.addView(mark, FrameLayout.LayoutParams(dp(26), dp(26)).apply {
                gravity = Gravity.TOP or Gravity.START
                leftMargin = dp(5); topMargin = dp(5)
            })
            cell.setOnClickListener {
                if (on) selected.remove(i) else selected.add(i)
                reload()
            }
            return cell
        }

        // 右上角 ✕：单删
        val x = TextView(this).apply {
            text = "✕"
            textSize = 13f
            setTextColor(Color.WHITE)
            gravity = Gravity.CENTER
            background = GradientDrawable().apply { shape = GradientDrawable.OVAL; setColor(0xB0000000.toInt()) }
        }
        cell.addView(x, FrameLayout.LayoutParams(dp(26), dp(26)).apply {
            gravity = Gravity.TOP or Gravity.END
            topMargin = dp(4); rightMargin = dp(4)
        })
        x.setOnClickListener { confirmDelete(setOf(i)) }
        cell.setOnClickListener { preview(i) }

        // 左下角状态角标：圆屏槽 N / 排队（未同步时不显示）
        val valid = BgFeeder.slotStateValid()
        val slot = BgFeeder.slotOfImage(i)
        if (valid) {
            val tag = TextView(this).apply {
                text = if (slot > 0) "圆屏" else "排队"
                textSize = 10f
                setTextColor(if (slot > 0) BG else Color.WHITE)
                background = GradientDrawable().apply {
                    cornerRadius = dp(6).toFloat()
                    setColor(if (slot > 0) CYAN else 0x99000000.toInt())
                }
                setPadding(dp(5), dp(2), dp(5), dp(2))
            }
            cell.addView(tag, FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT).apply {
                gravity = Gravity.BOTTOM or Gravity.START
                leftMargin = dp(5); bottomMargin = dp(5)
            })
        }
        // 右下角序号
        val num = TextView(this).apply {
            text = "#${i + 1}"
            textSize = 10f
            setTextColor(Color.WHITE)
            background = GradientDrawable().apply { cornerRadius = dp(6).toFloat(); setColor(0x99000000.toInt()) }
            setPadding(dp(5), dp(2), dp(5), dp(2))
        }
        cell.addView(num, FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.BOTTOM or Gravity.END
            rightMargin = dp(5); bottomMargin = dp(5)
        })
        return cell
    }

    /** 点击缩略图：放大预览 */
    private fun preview(i: Int) {
        if (i !in files.indices) return
        val bmp = try { BitmapFactory.decodeFile(files[i].absolutePath) } catch (_: Exception) { null }
        if (bmp == null) { toast("这张图读不出来"); return }
        val side = minOf(resources.displayMetrics.widthPixels, resources.displayMetrics.heightPixels) - dp(72)
        val iv = ImageView(this).apply {
            scaleType = ImageView.ScaleType.FIT_CENTER
            setImageBitmap(bmp)
        }
        val wrap = FrameLayout(this).apply {
            setPadding(dp(14), dp(14), dp(14), dp(14))
            addView(iv, FrameLayout.LayoutParams(side, side))
        }
        val valid = BgFeeder.slotStateValid()
        val slot = BgFeeder.slotOfImage(i)
        val st = when {
            !valid -> ""
            slot > 0 -> " · 在圆屏槽 $slot"
            else -> " · 排队待用"
        }
        val dlg = AlertDialog.Builder(this, AlertDialog.THEME_DEVICE_DEFAULT_DARK)
            .setTitle("第 ${i + 1} 张$st")
            .setView(wrap)
            .setPositiveButton("删除") { _, _ -> confirmDelete(setOf(i)) }
            .setNegativeButton("关闭", null)
            .create()
        dlg.setOnDismissListener { try { bmp.recycle() } catch (_: Exception) {} }
        dlg.show()
    }

    private fun confirmDelete(indices: Set<Int>) {
        if (indices.isEmpty()) return
        val msg = if (indices.size == 1) "删除第 ${indices.first() + 1} 张？" else "删除选中的 ${indices.size} 张？"
        AlertDialog.Builder(this, AlertDialog.THEME_DEVICE_DEFAULT_DARK)
            .setTitle(msg)
            .setMessage("只删手机图库里的图；圆屏上已经传过去的旧图不会被删除。删完若圆屏已连接，会自动用剩下的图重填 5 个槽位。")
            .setPositiveButton("删除") { _, _ ->
                multi = false
                selected.clear()
                BgFeeder.deleteAt(applicationContext, indices)   // 完成后 onLibraryChanged → reload
            }
            .setNegativeButton("取消", null)
            .show()
    }

    private fun confirmClear() {
        if (files.isEmpty()) { toast("图库已经是空的"); return }
        AlertDialog.Builder(this, AlertDialog.THEME_DEVICE_DEFAULT_DARK)
            .setTitle("清空手机图库？")
            .setMessage("手机里已选的 ${files.size} 张背景图全部删掉；圆屏 FAT 里已经传过去的图不受影响，会继续轮换。")
            .setPositiveButton("清空") { _, _ -> BgFeeder.clear() }
            .setNegativeButton("取消", null)
            .show()
    }

    private fun pickImages() {
        if (BgFeeder.isBusy()) { toast("上一批图片还在处理，稍等"); return }
        if (BgFeeder.count() >= BgFeeder.MAX_IMAGES) { toast("图库已满（${BgFeeder.MAX_IMAGES} 张），先删几张再添加"); return }
        try {
            val i = Intent(Intent.ACTION_GET_CONTENT)
                .setType("image/*")
                .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
                .addCategory(Intent.CATEGORY_OPENABLE)
            startActivityForResult(Intent.createChooser(i, "选择背景图"), REQ_PICK)
        } catch (_: Exception) { toast("没有可用的相册") }
    }

    @Suppress("DEPRECATION")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == REQ_PICK) {
            if (resultCode != RESULT_OK || data == null) return
            val uris = ArrayList<Uri>()
            val clip = data.clipData
            if (clip != null) {
                for (k in 0 until clip.itemCount) clip.getItemAt(k).uri?.let { uris.add(it) }
            } else data.data?.let { uris.add(it) }
            if (uris.isEmpty()) return
            val room = (BgFeeder.MAX_IMAGES - BgFeeder.count()).coerceAtLeast(0)
            if (room == 0) { toast("图库已满（${BgFeeder.MAX_IMAGES} 张）"); return }
            if (uris.size > room) toast("图库上限 ${BgFeeder.MAX_IMAGES} 张，只取前 $room 张")
            startActivityForResult(BgCropActivity.intent(this, uris.take(room), append = true), REQ_CROP)
        } else if (requestCode == REQ_CROP) {
            if (resultCode == RESULT_OK) {
                toast("正在保存…")
                reload()
            }
        }
    }
}
