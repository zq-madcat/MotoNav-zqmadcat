package com.example.motonav

import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.graphics.drawable.Drawable
import android.service.media.MediaBrowserService

/**
 * v8.3.27 本机已安装的音乐播放器候选。
 *
 * App 要分发给朋友使用，各人装的播放器不可预知，所以候选**全部运行时扫描**，
 * 不出现任何写死的包名或名单。安卓没有「音乐播放器」官方类目，采用四路并集：
 *
 *   1. 注册了耳机线控接收器（ACTION_MEDIA_BUTTON）的 —— 播放器基本都会注册，主力
 *   2. 导出了 MediaBrowserService 的
 *   3. 声明了安卓官方「音乐」分类（CATEGORY_APP_MUSIC）的 —— 国产 App 声明得少，补充
 *   4. 历史上播放过的 / 当前有会话的 —— 兜底最可靠
 *
 * 四路都扫不到时，设置页还有「显示全部已安装应用」出口（见 allApps）。
 */
object MusicPicker {
    data class App(val pkg: String, val label: String, val icon: Drawable?)

    /** 四路并集，按应用名排序 */
    fun candidates(ctx: Context): List<App> {
        val out = LinkedHashMap<String, App>()
        fun add(pkg: String?) {
            if (pkg.isNullOrEmpty() || out.containsKey(pkg)) return
            describe(ctx, pkg)?.let { out[pkg] = it }
        }
        query(ctx, Intent(Intent.ACTION_MEDIA_BUTTON)).forEach { add(it) }
        query(ctx, Intent(MediaBrowserService.SERVICE_INTERFACE)).forEach { add(it) }
        query(ctx, Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_APP_MUSIC)).forEach { add(it) }
        add(MusicPrefs.last(ctx))
        sessionPackages(ctx).forEach { add(it) }
        return out.values.sortedBy { it.label }
    }

    /** 兜底：所有有桌面图标的 App。不申请 QUERY_ALL_PACKAGES，避免商店审核敏感项 */
    fun allApps(ctx: Context): List<App> {
        val i = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
        return try {
            ctx.packageManager.queryIntentActivities(i, 0)
                .mapNotNull { it.activityInfo?.packageName }
                .distinct()
                .mapNotNull { describe(ctx, it) }
                .sortedBy { it.label }
        } catch (_: Exception) { emptyList() }
    }

    /** 目标 App 的 MediaBrowserService，L1 静默唤醒用；它没导出就返回 null */
    fun browserServiceOf(ctx: Context, pkg: String): ComponentName? = try {
        ctx.packageManager.queryIntentServices(Intent(MediaBrowserService.SERVICE_INTERFACE), 0)
            .firstOrNull { it.serviceInfo?.packageName == pkg }
            ?.serviceInfo
            ?.let { ComponentName(it.packageName, it.name) }
    } catch (_: Exception) { null }

    /** 设置页每 300 毫秒刷一次，应用名缓存起来，避免反复打 PackageManager */
    private val labelCache = HashMap<String, String>()

    fun labelOf(ctx: Context, pkg: String): String =
        labelCache.getOrPut(pkg) { describe(ctx, pkg)?.label ?: pkg }

    fun installed(ctx: Context, pkg: String): Boolean = try {
        ctx.packageManager.getApplicationInfo(pkg, 0); true
    } catch (_: Exception) { false }

    private fun query(ctx: Context, i: Intent): List<String> = try {
        val pm = ctx.packageManager
        pm.queryIntentActivities(i, 0).mapNotNull { it.activityInfo?.packageName } +
            pm.queryIntentServices(i, 0).mapNotNull { it.serviceInfo?.packageName } +
            pm.queryBroadcastReceivers(i, 0).mapNotNull { it.activityInfo?.packageName }
    } catch (_: Exception) { emptyList() }

    private fun describe(ctx: Context, pkg: String): App? {
        if (pkg == ctx.packageName) return null                       // 不把自己当候选人
        val pm = ctx.packageManager
        val ai = try { pm.getApplicationInfo(pkg, 0) } catch (_: Exception) { return null }
        if (pm.getLaunchIntentForPackage(pkg) == null) return null     // 没有桌面入口的多半是后台组件
        val label = try { pm.getApplicationLabel(ai).toString() } catch (_: Exception) { pkg }
        val icon = try { pm.getApplicationIcon(ai) } catch (_: Exception) { null }
        return App(pkg, label, icon)
    }

    private fun sessionPackages(ctx: Context): List<String> = try {
        if (!AmapProbe.notifEnabled(ctx)) emptyList() else {
            val msm = ctx.getSystemService(Context.MEDIA_SESSION_SERVICE) as android.media.session.MediaSessionManager
            msm.getActiveSessions(ComponentName(ctx, AmapNotifyListener::class.java)).map { it.packageName }
        }
    } catch (_: Exception) { emptyList() }
}
