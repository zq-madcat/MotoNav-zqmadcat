package com.example.motonav

import android.app.SearchManager
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.media.session.MediaController
import android.media.session.MediaSessionManager
import android.media.session.PlaybackState
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.provider.MediaStore
import android.view.KeyEvent
// 注意：androidx.media:media 1.x 的这两个类实际保留在旧的 support 包名下（库的历史遗留），
// 不是 androidx.media.*，写成后者会 Unresolved reference。
import android.support.v4.media.MediaBrowserCompat
import android.support.v4.media.session.MediaControllerCompat

/**
 * v8.3.27 圆屏按键时把「指定的播放器」唤起来。
 *
 * 三级降级，能用静默的就绝不打扰导航画面：
 *
 *   L1  bindService 到目标的 MediaBrowserService → transportControls.play()  不切前台
 *   L2  INTENT_ACTION_MEDIA_PLAY_FROM_SEARCH 定向给目标包名                  可能切前台
 *   L3  getLaunchIntentForPackage 拉到前台 → 轮询会话 → 发媒体键             一定切前台
 *
 * 导航进行中（NaviBridge 正在收导航信息）**禁止 L3**：把播放器拉到前台会把 MotoNav
 * 挤到后台，HyperOS 的省电策略可能让圆屏掉线或地图停更，为了放首歌把导航搞断不划算。
 *
 * 圆屏回执照旧用 1/3/4（SENT / DONE / NO RESPONSE），不改固件。
 * 注意固件里 musicAck==1 会在 2.5 秒后自动变成 4，所以流程中每 2 秒重发一次 1 续命。
 */
object MusicLaunch {
    private val handler = Handler(Looper.getMainLooper())

    private const val L1_CONNECT_MS = 1500L
    private const val L1_VERIFY_MS = 900L
    private const val L2_WAIT_MS = 1500L
    private const val L3_TOTAL_MS = 5000L
    private const val L3_CONFIRM_MS = 900L
    private const val POLL_MS = 250L
    private const val DEBOUNCE_MS = 1500L
    private const val KEEPALIVE_MS = 2000L

    private var busy = false
    private var seq = 0
    private var lastAt = 0L
    private var keepAlive: Runnable? = null
    /** 卡在哪一级，显示在调试信息里，用来区分「没服务」「被拦截」「开了不播」 */
    private var stage = ""
    /**
     * L1 成功后不能立刻 disconnect：MediaBrowserService 在「没有客户端连接」时
     * 常见实现会 stopSelf，一断开可能把刚开始的播放又掐掉。留 30 秒再放。
     */
    private var heldBrowser: MediaBrowserCompat? = null

    /** 最近一次唤醒的说明，显示在 App 调试信息里 */
    @Volatile var lastNote: String = ""
        private set

    /** 是否处于导航中：用「收到过导航信息且还有下一步距离」作为启发式判断 */
    fun navigating(): Boolean = NaviBridge.uiHasInfo && NaviBridge.uiDist >= 0

    /** 当前是否具备自动拉起的条件（设置页用来给出提示） */
    fun ready(ctx: Context): String {
        val c = ctx.applicationContext
        val target = MusicPrefs.target(c)
        return when {
            target.isEmpty() -> "未指定播放器"
            !MusicPrefs.autoStart(c) -> "自动启动已关闭"
            !MusicPicker.installed(c, target) -> "指定的播放器未安装"
            else -> "就绪 · ${MusicPicker.labelOf(c, target)}"
        }
    }

    /**
     * 尝试唤醒指定播放器。
     * 返回 false 表示这次没有启动流程（未指定 / 开关关 / 未安装 / 防抖中），调用方自行回执照。
     */
    fun wake(ctx: Context, button: Int, done: (Boolean, String) -> Unit): Boolean {
        val c = ctx.applicationContext
        val target = MusicPrefs.target(c)
        if (target.isEmpty()) { lastNote = "未指定播放器"; return false }
        if (!MusicPrefs.autoStart(c)) { lastNote = "自动启动已关闭"; return false }
        if (!MusicPicker.installed(c, target)) { lastNote = "指定的播放器已卸载"; return false }
        val now = SystemClock.uptimeMillis()
        if (busy || now - lastAt < DEBOUNCE_MS) { lastNote = "正在启动中，忽略连按"; return false }

        busy = true
        lastAt = now
        stage = ""
        val my = ++seq
        lastNote = "正在启动 ${MusicPicker.labelOf(c, target)}"
        BleLink.sendEvent("#ZACK,1")
        startKeepAlive(my)

        fun finish(ok: Boolean, note: String) {
            if (my != seq) return
            stopKeepAlive()
            busy = false
            lastNote = if (stage.isEmpty()) note else "$note · $stage"
            BleLink.sendEvent(if (ok) "#ZACK,3" else "#ZACK,4")
            done(ok, note)
        }

        runL1(c, target, button) { ok1 ->
            if (my != seq) return@runL1
            if (ok1) { finish(true, "静默唤醒成功"); return@runL1 }
            if (stage.isEmpty()) stage = "L1未接通"
            if (navigating()) { stage += "→导航中不弹界面"; finish(false, "静默唤醒失败"); return@runL1 }
            runL2(c, target, button) { ok2 ->
                if (my != seq) return@runL2
                if (ok2) { finish(true, "搜索播放成功"); return@runL2 }
                runL3(c, target, button) { ok3, note3 -> finish(ok3, note3) }
            }
        }
        return true
    }

    // MARK: - L1 静默

    private fun runL1(c: Context, pkg: String, button: Int, onResult: (Boolean) -> Unit) {
        val comp = MusicPicker.browserServiceOf(c, pkg)
        if (comp == null) {
            // 播放器没导出媒体浏览服务：退一步发显式媒体键广播。
            // 显式广播（setPackage）不受后台启动限制，能唤醒注册了静态接收器的播放器。
            stage = "L1无浏览器服务→试广播"
            tryBroadcast(c, pkg, button, onResult)
            return
        }
        heldBrowser?.let { try { it.disconnect() } catch (_: Exception) {} }
        heldBrowser = null
        var finished = false
        var connected = false
        var browser: MediaBrowserCompat? = null
        fun end(ok: Boolean) {
            if (finished) return
            finished = true
            val b = browser
            if (b != null && ok) {
                heldBrowser = b                             // 成功后挂住 30 秒，别把刚起来的播放掐断
                handler.postDelayed({
                    try { b.disconnect() } catch (_: Exception) {}
                    if (heldBrowser === b) heldBrowser = null
                }, 30000)
            } else {
                try { b?.disconnect() } catch (_: Exception) {}
            }
            onResult(ok)
        }
        val cb = object : MediaBrowserCompat.ConnectionCallback() {
            override fun onConnected() {
                connected = true
                val token = try { browser?.sessionToken } catch (_: Exception) { null }
                if (token == null) { end(false); return }
                try {
                    val ctrl = MediaControllerCompat(c, token)
                    if (button == 0) ctrl.transportControls.skipToPrevious()
                    else if (button == 2) ctrl.transportControls.skipToNext()
                    else ctrl.transportControls.play()
                } catch (_: Exception) { end(false); return }
                handler.postDelayed({
                    val mc = sessionOf(c, pkg)
                    end(mc?.playbackState?.state == PlaybackState.STATE_PLAYING)
                }, L1_VERIFY_MS)
            }
            override fun onConnectionFailed() { end(false) }
            override fun onConnectionSuspended() { end(false) }
        }
        try {
            val b = MediaBrowserCompat(c, comp, cb, null)
            browser = b
            b.connect()
        } catch (_: Exception) { end(false); return }
        handler.postDelayed({ if (!connected) end(false) }, L1_CONNECT_MS)
    }

    /**
     * L1 备选：给目标包发显式媒体键广播。
     * 手机上什么都没打开时，这是除了 bindService 之外唯一不碰 Activity 启动限制的手段。
     * 显式广播（setPackage）不会被 Android 8+ 的隐式广播限制拦住，但不保证播放器有静态接收器。
     */
    private fun tryBroadcast(c: Context, pkg: String, button: Int, onResult: (Boolean) -> Unit) {
        val code = when (button) {
            0 -> KeyEvent.KEYCODE_MEDIA_PREVIOUS
            2 -> KeyEvent.KEYCODE_MEDIA_NEXT
            else -> KeyEvent.KEYCODE_MEDIA_PLAY
        }
        try {
            val now = SystemClock.uptimeMillis()
            c.sendBroadcast(Intent(Intent.ACTION_MEDIA_BUTTON).setPackage(pkg)
                .putExtra(Intent.EXTRA_KEY_EVENT, KeyEvent(now, now, KeyEvent.ACTION_DOWN, code, 0)))
            c.sendBroadcast(Intent(Intent.ACTION_MEDIA_BUTTON).setPackage(pkg)
                .putExtra(Intent.EXTRA_KEY_EVENT, KeyEvent(now, SystemClock.uptimeMillis(), KeyEvent.ACTION_UP, code, 0)))
        } catch (_: Exception) { stage = "L1广播异常"; onResult(false); return }
        handler.postDelayed({
            val playing = sessionOf(c, pkg)?.playbackState?.state == PlaybackState.STATE_PLAYING
            if (!playing) stage = "L1广播发出但未开播"
            onResult(playing)
        }, L1_VERIFY_MS)
    }

    // MARK: - L2 搜索播放（只有「播放」能用，换歌必须走 L3）

    private fun runL2(c: Context, pkg: String, button: Int, onResult: (Boolean) -> Unit) {
        if (button != 1) { stage += "→L2跳过"; onResult(false); return }
        val i = Intent(MediaStore.INTENT_ACTION_MEDIA_PLAY_FROM_SEARCH)
            .setPackage(pkg)
            .putExtra(SearchManager.QUERY, "")
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        try { c.startActivity(i) } catch (_: Exception) { stage += "→L2异常"; onResult(false); return }
        handler.postDelayed({
            val playing = sessionOf(c, pkg)?.playbackState?.state == PlaybackState.STATE_PLAYING
            if (!playing) stage += "→L2未生效"
            onResult(playing)
        }, L2_WAIT_MS)
    }

    // MARK: - L3 拉到前台

    private fun runL3(c: Context, pkg: String, button: Int, onResult: (Boolean, String) -> Unit) {
        val launch = try { c.packageManager.getLaunchIntentForPackage(pkg) } catch (_: Exception) { null }
        if (launch == null) { stage += "→L3无启动入口"; onResult(false, "找不到启动入口"); return }
        launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        try {
            c.startActivity(launch)
        } catch (e: Exception) {
            stage += "→L3抛异常"
            onResult(false, "启动被系统拦截（${e.javaClass.simpleName}）")
            return
        }
        poll(c, pkg, button) { ok ->
            if (ok) onResult(true, "已拉起并开始播放")
            else {
                // 关键：后台启动 Activity 被拦时系统不抛异常，这里只能如实说「没开播」，
                // 不谎报「已拉起」。要不要开权限、要不要保活，看调试信息里的 stage。
                stage += "→L3已调用但未开播"
                onResult(false, "已请求打开播放器，但它没开始播放")
            }
        }
    }

    private fun poll(c: Context, pkg: String, button: Int, onResult: (Boolean) -> Unit) {
        var sent = false
        val deadline = SystemClock.uptimeMillis() + L3_TOTAL_MS + L3_CONFIRM_MS
        val tick = object : Runnable {
            override fun run() {
                val mc = sessionOf(c, pkg)
                if (mc != null) {
                    if (!sent) {
                        sent = true
                        fire(mc, button)                       // 冷启动的会话先补一个按键
                        handler.postDelayed(this, L3_CONFIRM_MS)
                        return
                    }
                    if (mc.playbackState?.state == PlaybackState.STATE_PLAYING) { onResult(true); return }
                }
                if (SystemClock.uptimeMillis() >= deadline) { onResult(false); return }
                handler.postDelayed(this, POLL_MS)
            }
        }
        handler.postDelayed(tick, POLL_MS)
    }

    // MARK: - 工具

    private fun fire(mc: MediaController, button: Int) {
        val code = when (button) {
            0 -> KeyEvent.KEYCODE_MEDIA_PREVIOUS
            2 -> KeyEvent.KEYCODE_MEDIA_NEXT
            else -> KeyEvent.KEYCODE_MEDIA_PLAY
        }
        try {
            val now = SystemClock.uptimeMillis()
            val down = mc.dispatchMediaButtonEvent(KeyEvent(now, now, KeyEvent.ACTION_DOWN, code, 0))
            val up = mc.dispatchMediaButtonEvent(KeyEvent(now, SystemClock.uptimeMillis(), KeyEvent.ACTION_UP, code, 0))
            if (!down && !up) {
                when (button) {
                    0 -> mc.transportControls.skipToPrevious()
                    2 -> mc.transportControls.skipToNext()
                    else -> mc.transportControls.play()
                }
            }
        } catch (_: Exception) {}
    }

    private fun sessionOf(c: Context, pkg: String): MediaController? = try {
        if (!AmapProbe.notifEnabled(c)) null else {
            val msm = c.getSystemService(Context.MEDIA_SESSION_SERVICE) as MediaSessionManager
            msm.getActiveSessions(ComponentName(c, AmapNotifyListener::class.java))
                .firstOrNull { it.packageName == pkg }
        }
    } catch (_: Exception) { null }

    private fun startKeepAlive(my: Int) {
        stopKeepAlive()
        val r = object : Runnable {
            override fun run() {
                if (my != seq) return
                BleLink.sendEvent("#ZACK,1")     // 刷新固件里 2.5 秒的 ack 计时，避免中途闪 NO RESPONSE
                handler.postDelayed(this, KEEPALIVE_MS)
            }
        }
        keepAlive = r
        handler.postDelayed(r, KEEPALIVE_MS)
    }

    private fun stopKeepAlive() {
        keepAlive?.let { handler.removeCallbacks(it) }
        keepAlive = null
    }
}
