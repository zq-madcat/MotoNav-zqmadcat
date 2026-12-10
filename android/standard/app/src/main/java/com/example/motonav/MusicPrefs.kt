package com.example.motonav

import android.content.Context

/**
 * v8.3.27 指定音乐播放器：圆屏按键时控制哪个播放器。
 *
 * - targetPkg    用户指定的播放器包名，空 = 自动（不自动启动）
 * - autoStart    「无音乐时自动启动播放器」开关，默认开
 * - lastPkg      最近一次被圆屏成功控制过的包名，只用于设置页给建议项，不参与自动决策
 */
object MusicPrefs {
    private const val PREFS = "music_prefs"
    private const val K_TARGET = "music_target_pkg"
    private const val K_AUTOSTART = "music_autostart"
    private const val K_LAST = "music_last_pkg"

    private fun p(c: Context) = c.applicationContext.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun target(c: Context): String = p(c).getString(K_TARGET, "").orEmpty()

    fun setTarget(c: Context, pkg: String) { p(c).edit().putString(K_TARGET, pkg).apply() }

    fun autoStart(c: Context): Boolean = p(c).getBoolean(K_AUTOSTART, true)

    fun setAutoStart(c: Context, on: Boolean) { p(c).edit().putBoolean(K_AUTOSTART, on).apply() }

    fun last(c: Context): String = p(c).getString(K_LAST, "").orEmpty()

    fun setLast(c: Context, pkg: String) {
        if (pkg.isNotEmpty() && pkg != c.packageName) p(c).edit().putString(K_LAST, pkg).apply()
    }
}
