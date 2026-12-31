package com.example.motonav

import android.app.Activity
import android.app.Application
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.Rect
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.TextView
import com.amap.api.maps.AMap
import com.amap.api.maps.CameraUpdateFactory
import com.amap.api.maps.TextureMapView
import com.amap.api.maps.model.CameraPosition
import com.amap.api.maps.model.CrossOverlay
import com.amap.api.maps.model.CrossOverlayOptions
import com.amap.api.maps.model.LatLng
import com.amap.api.maps.model.LatLngBounds
import com.autonavi.base.ae.gmap.gloverlay.AVectorCrossAttr
import java.util.concurrent.atomic.AtomicBoolean
import java.lang.ref.WeakReference
import kotlin.math.abs

/** 单独的 SDK 渲染器，不操作规划/导航地图的相机、路线与图层。 */
class AmapCaptureHost private constructor(private val context: Context,private val decor: ViewGroup,private val background: Boolean=false) : AmapSdkRaster.Host {
    private val handler=Handler(Looper.getMainLooper())
    private var size=1440
    private val box=FrameLayout(context)
    private val view=TextureMapView(context)
    private val map: AMap
    private var loaded=false
    private var alive=true
    private var serial=0
    private var pending: ((AmapSdkRaster.Shot?,String?) -> Unit)?=null
    private var started=0L
    private var withoutBuildings: IntArray?=null
    private var satelliteCapture=false
    private var captureStyle=MapStylePolicy.VICE_CITY
    init {
        box.clipChildren=true
        box.importantForAccessibility=View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
        view.onCreate(null)
        box.addView(view,FrameLayout.LayoutParams(size,size))
        // 保持真实渲染尺寸，正常界面只占背后一像素；诊断预览可展开同一个视图。
        decor.addView(box,0,FrameLayout.LayoutParams(1,1,Gravity.TOP or Gravity.END))
        map=view.map
        map.uiSettings.setAllGesturesEnabled(false)
        map.uiSettings.isZoomControlsEnabled=false
        map.uiSettings.isCompassEnabled=false
        map.uiSettings.isScaleControlsEnabled=false
        map.isMyLocationEnabled=false; map.isTrafficEnabled=false
        map.mapType=AMap.MAP_TYPE_NORMAL
        map.showBuildings(false); map.showIndoorMap(false); map.showMapText(captureStyle==MapStylePolicy.ORIGINAL)
        map.setOnMapLoadedListener { if (alive) { loaded=true; AmapSdkRaster.state="高德无字底图已就绪" } }
        val close=TextView(context).apply {
            text="×"; textSize=24f; gravity=Gravity.CENTER
            setTextColor(0xffffffff.toInt()); setBackgroundColor(0x99000000.toInt())
            setOnClickListener { setPreview(false) }
        }
        box.addView(close,FrameLayout.LayoutParams(dp(32),dp(32),Gravity.TOP or Gravity.END))
        setPreview(preview)
        view.onResume()
        AmapSdkRaster.state="高德地图初始化中"
        AmapSdkRaster.attach(this)
    }
    private fun dp(n: Int)=(n*context.resources.displayMetrics.density+0.5f).toInt()
    private fun setPreview(show: Boolean) {
        if(background) {
            box.layoutParams=FrameLayout.LayoutParams(256,256,Gravity.TOP or Gravity.END)
            view.pivotX=0f;view.pivotY=0f;view.scaleX=256f/size;view.scaleY=256f/size
            return
        }
        preview=show
        val width=if (show) dp(210) else 1
        box.layoutParams=FrameLayout.LayoutParams(width,width,Gravity.TOP or Gravity.END).apply { if (show) { topMargin=dp(80); rightMargin=dp(10) } }
        view.pivotX=0f; view.pivotY=0f; view.scaleX=width.toFloat()/size; view.scaleY=width.toFloat()/size
        if (show) box.bringToFront() else { decor.removeView(box); decor.addView(box,0) }
    }
    override fun capture(f: MapGeo.Frame,x0: Int,y0: Int,n: Int,satellite: Boolean,style: Int,done: (AmapSdkRaster.Shot?,String?) -> Unit) {
        if (!alive || !loaded) { done(null,"高德地图初始化中，稍后自动重试"); return }
        if (pending!=null) { done(null,"高德正在准备上一块底图"); return }
        pending=done; satelliteCapture=satellite;captureStyle=style; box.keepScreenOn=true
        map.mapType=if(satellite)AMap.MAP_TYPE_SATELLITE else AMap.MAP_TYPE_NORMAL
        val id=++serial
        started=SystemClock.elapsedRealtime()
        AmapSdkRaster.state="正在加载高德无字底图"
        val wanted=if(n==600)2880 else 1440
        val resized=size!=wanted
        if(resized) {
            size=wanted;view.layoutParams=FrameLayout.LayoutParams(size,size)
            setPreview(preview)
        }
        map.showBuildings(style==MapStylePolicy.ORIGINAL);withoutBuildings=null
        val margin=if(n==600)20.0 else 160.0
        val bounds=LatLngBounds(LatLng(f.lat(y0-n*(if(satelliteCapture)3.5 else 2.0)-margin),f.lng(x0-margin)),
            LatLng(f.lat(y0+margin),f.lng(x0+n*(if(satelliteCapture)3.5 else 2.0)+margin)))
        var cameraDone=false
        map.showMapText(captureStyle==MapStylePolicy.ORIGINAL)
        map.setOnCameraChangeListener(object: AMap.OnCameraChangeListener {
            override fun onCameraChange(p: CameraPosition?) {}
            override fun onCameraChangeFinish(p: CameraPosition?) {
                if (id==serial && !cameraDone) {
                    // 相机更新异步完成，必须沿用本次回调的位置，不能用更新前的相机覆盖缩放。
                    val tilt=0.05f
                    if(n==600 && p!=null && p.tilt<tilt-0.025f) {
                        map.moveCamera(CameraUpdateFactory.newCameraPosition(CameraPosition.Builder(p).tilt(tilt).build()))
                        return
                    }
                    cameraDone=true;handler.postDelayed({ request(id,f,x0,y0,n) },700)
                }
            }
        })
        handler.postDelayed({
            if(!alive || id!=serial)return@postDelayed
            map.moveCamera(CameraUpdateFactory.newLatLngBounds(bounds,size,size,0))
            handler.postDelayed({ if (id==serial && !cameraDone) { cameraDone=true; request(id,f,x0,y0,n) } },1800)
        },if(resized)300 else 0)
    }
    private fun request(id: Int,f: MapGeo.Frame,x0: Int,y0: Int,n: Int) {
        if (!alive || id!=serial || pending==null) return
        try {
            map.showMapText(captureStyle==MapStylePolicy.ORIGINAL)
            map.getMapScreenShot(object: AMap.OnMapScreenShotListener {
                override fun onMapScreenShot(bitmap: Bitmap?) {}
                override fun onMapScreenShot(bitmap: Bitmap?,status: Int) {
                    handler.post {
                        try {
                            if (!alive || id!=serial || pending==null) return@post
                            if (status!=1 || bitmap==null) {
                                if (SystemClock.elapsedRealtime()-started<38000) {
                                    AmapSdkRaster.state="高德底图尚未加载完整，保留当前地图等待重试"
                                    handler.postDelayed({ request(id,f,x0,y0,n) },1200)
                                } else finish(null,"高德底图加载未完成，保留当前地图")
                                return@post
                            }
                            require(bitmap.width==size && bitmap.height==size) { "高德截图尺寸异常" }
                            val camera=map.cameraPosition
                            if(n==600)require(camera.zoom>=17f){"楼块缩放级别不足，保留普通底图"}
                            require(abs(camera.tilt)<0.1 && minOf(abs(camera.bearing),abs(camera.bearing-360))<0.1) { "高德截图方向不正确" }
                            val north=f.lat(y0.toDouble()); val south=f.lat(y0-n*(if(satelliteCapture)3.5 else 2.0))
                            val west=f.lng(x0.toDouble()); val east=f.lng(x0+n*(if(satelliteCapture)3.5 else 2.0))
                            val projection=map.projection
                            val tl=projection.toScreenLocation(LatLng(north,west)); val tr=projection.toScreenLocation(LatLng(north,east))
                            val bl=projection.toScreenLocation(LatLng(south,west)); val br=projection.toScreenLocation(LatLng(south,east))
                            require(abs(tl.y-tr.y)<=2 && abs(tl.x-bl.x)<=2 && abs(bl.y-br.y)<=2 && abs(tr.x-br.x)<=2) { "高德截图坐标未对齐" }
                            require(tr.x-tl.x>=n-2 && bl.y-tl.y>=n-2) { "高德截图精度不足，保留当前地图" }
                            val pixels=IntArray(size*size)
                            bitmap.getPixels(pixels,0,size,0,0,size,size)
                            val reference=if(n==600)withoutBuildings else null
                            if(n==600) {
                                if(reference==null) {
                                    withoutBuildings=pixels
                                    map.showBuildings(true)
                                    handler.postDelayed({ request(id,f,x0,y0,n) },700)
                                    return@post
                                }
                                withoutBuildings=null
                            }
                            finish(AmapSdkRaster.Shot(pixels,size,size,tl.x.toDouble(),tl.y.toDouble(),tr.x.toDouble(),bl.y.toDouble(),reference),null)
                        } catch (_: OutOfMemoryError) { finish(null,"楼块取图内存不足，先显示普通底图") }
                        catch (e: Exception) { finish(null,e.message ?: "高德取图失败") }
                        finally { if (bitmap!=null && !bitmap.isRecycled) bitmap.recycle() }
                    }
                }
            })
        } catch (e: Exception) { finish(null,e.message ?: "高德截图请求失败") }
    }
    private fun finish(shot: AmapSdkRaster.Shot?,reason: String?) {
        val done=pending ?: return
        pending=null; serial++; box.keepScreenOn=false
        withoutBuildings=null
        map.setOnCameraChangeListener(null)
        AmapSdkRaster.state=reason ?: "高德完整底图已取到，正在准备圆屏数据"
        done(shot,reason)
    }
    override fun cancelCapture() { finish(null,"高德取图已暂停，保留当前地图") }

    /** 路口模型图矢量属性：绘制区域 (0,0)-(w,h)。opaqueBlack=true 用于截图兜底（不透明黑底，与圆屏黑底一致） */
    private fun newCrossAttr(w: Int, h: Int, opaqueBlack: Boolean): AVectorCrossAttr {
        val density = context.resources.displayMetrics.density
        return AVectorCrossAttr().apply {
            stAreaRect = Rect(0, 0, w, h)
            stAreaColor = if (opaqueBlack) Color.argb(255, 0, 0, 0) else Color.argb(217, 95, 95, 95)
            stArrowBorderColor = Color.argb(0, 0, 50, 20)
            fArrowBorderWidth = (22 * density + 0.5f).toInt()
            fArrowLineWidth = (18 * density + 0.5f).toInt()
            stArrowLineColor = Color.argb(255, 255, 253, 65)
            dayMode = true
        }
    }

    /** v8.3.49 唤醒隐藏地图的渲染：moveCamera 到当前视角（不变）→ resetRenderTime 让引擎再画几帧。
     *  只在没在抓底图时调用（不打断 capture 的相机/截图回调）。 */
    private fun wakeRender(amap: AMap) {
        try { amap.moveCamera(CameraUpdateFactory.newCameraPosition(amap.cameraPosition)) } catch (_: Throwable) {}
    }

    private fun removeCrossOverlay(o: CrossOverlay?) {
        if (o != null) try { o.remove() } catch (_: Throwable) {}
    }

    /** v8.3.49 路口模型图出图：
     *  - 阶段1：CrossOverlay(imageMode=true) 离屏出位图，同时每 400ms 唤醒渲染（隐藏地图空闲时 GL 不画帧 → native 不出图）；
     *  - 阶段2（2.5s 未出图）：兜底 —— 用显示模式把矢量画到隐藏地图左上 w×h（不透明黑底），getMapScreenShot 截 1440×1440 再裁剪。 */
    private fun createModelCrossBitmap(picBuf: ByteArray, w: Int, h: Int, done: (Bitmap?, String?) -> Unit, amap: AMap) {
        // v8.3.50 占位纹理从 2×2 全透明改成 32×32 橙色圆点（防 native 对空纹理直接放弃）
        val placeholder = try {
            Bitmap.createBitmap(32, 32, Bitmap.Config.ARGB_8888).also { b ->
                val c = android.graphics.Canvas(b)
                val p = android.graphics.Paint().apply { isAntiAlias = true; color = Color.argb(255, 255, 140, 0) }
                c.drawCircle(16f, 16f, 10f, p)
            }
        } catch (_: Throwable) { null }
        if (placeholder == null) { done(null, "占位图创建失败"); return }
        ModelCrossJob(picBuf, w, h, done, placeholder, amap).start()
    }

    /** v8.3.50 诊断：反射读 CrossOverlay 底层的 native 实例指针与是否已进 bundle（定位 CrossOverlay 为何不画/不出图） */
    private fun overlayDiag(tag: String, ov: CrossOverlay?) {
        try {
            if (ov == null) { crossDiag = "$tag ov=null"; return }
            val fa = CrossOverlay::class.java.getDeclaredField("a"); fa.isAccessible = true
            val ico = fa.get(ov) ?: run { crossDiag = "$tag a=null"; return }
            val gl = ico.javaClass.methods.firstOrNull { it.name == "getGLOverlay" }?.invoke(ico)
                ?: run { crossDiag = "$tag gl=null"; return }
            val ni = (gl.javaClass.methods.firstOrNull { it.name == "getNativeInstatnce" }?.invoke(gl) as? Long) ?: -1L
            var inBundle = false
            try {
                val fb = gl.javaClass.superclass.getDeclaredField("mIsInBundle"); fb.isAccessible = true
                inBundle = fb.getBoolean(gl)
            } catch (_: Throwable) {}
            crossDiag = "$tag ni=${if (ni != 0L) "0x" + java.lang.Long.toHexString(ni) else "0"} inBundle=$inBundle"
        } catch (e: Throwable) {
            crossDiag = "$tag diag异常:${e.message}"
        }
    }

    private inner class ModelCrossJob(
        private val picBuf: ByteArray, private val w: Int, private val h: Int,
        private val done: (Bitmap?, String?) -> Unit, private val placeholder: Bitmap,
        private val amap: AMap
    ) {
        private val finished = AtomicBoolean(false)
        private var overlay1: CrossOverlay? = null
        private var overlay2: CrossOverlay? = null
        private var wake: Runnable? = null
        private val src = if (amap === map) "host" else "nav"     // v8.3.51 诊断：host=AmapCaptureHost 隐藏地图，nav=导航界面 AMapNaviView 的可见地图

        fun finish(b: Bitmap?, err: String?) {
            if (!finished.compareAndSet(false, true)) return
            val w1 = wake; wake = null
            if (w1 != null) handler.removeCallbacks(w1)
            val o1 = overlay1; overlay1 = null
            val o2 = overlay2; overlay2 = null
            handler.post {
                removeCrossOverlay(o1); removeCrossOverlay(o2)
                done(b, err)
            }
        }

        fun start() {
            try {
                // addCrossVector 要求 getRes() 非空（占位纹理，imageMode 下不用于画图）
                val ov = amap.addCrossOverlay(CrossOverlayOptions().setAttribute(newCrossAttr(w, h, false)).setRes(placeholder))
                if (ov == null) { finish(null, "addCrossOverlay 返回 null"); return }
                overlay1 = ov
                ov.setGenerateCrossImageListener(object : CrossOverlay.GenerateCrossImageListener {
                    override fun onGenerateComplete(bitmap: Bitmap?, code: Int) {
                        handler.post {
                            if (bitmap == null || bitmap.width <= 0) finish(null, "imageMode 空图 code=$code")
                            else finish(bitmap, null)
                        }
                    }
                })
                ov.setImageMode(true)
                ov.setData(picBuf)
                handler.postDelayed({ if (overlay1 === ov) overlayDiag("$src imageMode", ov) }, 300)
            } catch (e: Throwable) {
                finish(null, e.message ?: "imageMode 异常"); return
            }
            val w1 = object : Runnable {
                var n = 0
                override fun run() {
                    if (finished.get()) return
                    // 可见导航地图一直在渲染，不用唤醒；隐藏地图空闲不画帧才要 wake（抓图进行中不打扰）
                    if (amap === map && pending == null) wakeRender(amap)
                    if (++n < 6) handler.postDelayed(this, 400)
                }
            }
            wake = w1
            handler.postDelayed(w1, 100)
            handler.postDelayed({ if (!finished.get()) startFallback() }, 2500)
        }

        fun startFallback() {
            if (finished.get()) return
            val old = overlay1; overlay1 = null
            removeCrossOverlay(old)
            try {
                val ov = amap.addCrossOverlay(CrossOverlayOptions().setAttribute(newCrossAttr(w, h, true)).setRes(placeholder))
                if (ov == null) { finish(null, "兜底 addCrossOverlay 返回 null"); return }
                overlay2 = ov
                ov.setImageMode(false)
                ov.setData(picBuf)
                ov.setVisible(true)
                handler.postDelayed({ if (overlay2 === ov) overlayDiag("$src fallback", ov) }, 300)
            } catch (e: Throwable) {
                finish(null, "兜底 overlay 异常：${e.message}"); return
            }
            if (amap === map) wakeRender(amap)
            tryShot(0)
        }

        fun tryShot(n: Int) {
            if (finished.get()) return
            if (n >= 4) { finish(null, "兜底截图失败（4 次）"); return }
            handler.postDelayed({
                if (finished.get()) return@postDelayed
                if (amap === map && pending != null) { tryShot(n); return@postDelayed }   // 等底图抓图结束再截
                if (amap === map) wakeRender(amap)
                val replied = AtomicBoolean(false)
                val retry = Runnable { if (!replied.get() && !finished.get()) tryShot(n + 1) }
                handler.postDelayed(retry, 1800)
                try {
                    amap.getMapScreenShot(object : AMap.OnMapScreenShotListener {
                        override fun onMapScreenShot(bitmap: Bitmap?) {}
                        override fun onMapScreenShot(bitmap: Bitmap?, status: Int) {
                            if (replied.getAndSet(true)) return
                            handler.removeCallbacks(retry)
                            handler.post {
                                if (finished.get()) return@post
                                if (status == 1 && bitmap != null && bitmap.width >= w && bitmap.height >= h) {
                                    val crop = try { Bitmap.createBitmap(bitmap, 0, 0, w, h) } catch (_: Throwable) { null }
                                    // v8.3.55：如果截出来的只是底图（overlay 没画上）不算成功——8.3.54 就误发过一张底图
                                    if (crop != null && !looksLikeBaseMap(crop)) { finish(crop, null); return@post }
                                    crop?.recycle()
                                }
                                tryShot(n + 1)
                            }
                        }
                    })
                } catch (e: Throwable) {
                    replied.set(true); handler.removeCallbacks(retry); tryShot(n + 1)
                }
            }, if (n == 0) 1200L else 400L)
        }
    }
    private fun destroy() {
        if (!alive) return
        alive=false; AmapSdkRaster.detach(this)
        handler.removeCallbacksAndMessages(null)
        view.onPause(); view.onDestroy(); decor.removeView(box)
    }
    companion object {
        private var current: AmapCaptureHost?=null
        private var activityRef=WeakReference<Activity>(null)
        private var preview=false
        @Volatile var crossDiag=""                    // v8.3.50 诊断：CrossOverlay 底层 native 实例/bundle 状态（诊断弹窗显示）
        private var serviceContext: Context?=null
        private var backgroundDisplay: MapCaptureDisplay?=null
        fun serviceStarted(context: Context) { serviceContext=context }
        fun serviceStopped(context: Context) {
            if(serviceContext!==context)return
            serviceContext=null
            if(backgroundDisplay!=null)destroyCurrent()
        }
        private fun destroyCurrent() {
            current?.destroy();current=null
            backgroundDisplay?.close();backgroundDisplay=null
        }
        /** 只在确实需要新地图且页面不在前台时创建，不空转占用后台资源。 */
        fun ensureBackground(): AmapSdkRaster.Host? {
            if (!MapStylePolicy.usesAmapCapture(MapFeeder.theme)) { destroyCurrent(); return null }
            if(current!=null && backgroundDisplay?.showing==false)destroyCurrent()
            current?.let{return it}
            if(activityRef.get()!=null){refresh();return current}
            val context=serviceContext ?: return null
            if(!MapProviderPolicy.usesAmap(MapFeeder.source,MapFeeder.theme) || !MapFeeder.enabled || !MapStylePolicy.usesAmapCapture(MapFeeder.theme) || !Keys.hasAmap(context))return null
            try {
                val surface=MapCaptureDisplay(context);backgroundDisplay=surface
                current=AmapCaptureHost(surface.viewContext,surface.decor,true)
            }catch(_:OutOfMemoryError){destroyCurrent();AmapSdkRaster.state="后台地图内存不足，保留已有地图"}
            catch(e:Exception){destroyCurrent();AmapSdkRaster.state="后台地图初始化失败：${e.message ?: "未知错误"}"}
            return current
        }
        fun togglePreview() { current?.let { it.setPreview(!preview) } }
        /** v8.3.47 路口模型图出图入口：复用当前高德地图实例（NavActivity 前台时由 activityResumed 创建）
         *  v8.3.51：优先用导航界面 AMapNaviView 自带的可见地图（导航中持续渲染，官方模型图出图就是在这种可见地图上），
         *  没有（导航界面不在前台）再退回 AmapCaptureHost 的隐藏地图。 */
        /**
         * v8.3.47 路口模型图出图入口，只用 NavActivity 的 `AMapNaviView` 可见地图（v8.3.51 起实测唯一能出图的地方）。
         * v8.3.60 方案A（鸿哥定）：锁屏/后台时高德 CrossOverlay 在离屏载体（隐藏 TextureMapView、虚拟屏 Presentation、
         * GL MapView 虚拟屏）上都画不出来（8.3.49~59 实测），直接跳过出图，不跑虚屏宿主、不浪费电。
         * 前台（NavActivity resumed）时 navMap 可用 → 正常出图。
         */
        fun createModelCross(picBuf: ByteArray, w: Int, h: Int, done: (Bitmap?, String?) -> Unit) {
            val navMap = try { (activityRef.get() as? NavActivity)?.naviMap() } catch (_: Throwable) { null }
            if (navMap == null) {
                crossDiag = "锁屏/后台：跳过出图（navMap 不可用）activity=${activityRef.get()?.javaClass?.simpleName ?: "无(paused/后台)"}"
                done(null, "锁屏/后台不出图（方案A）")
                return
            }
            val host = current
            if (host == null) { crossDiag="navMap 有但 host=null"; done(null, "没有高德地图宿主"); return }
            if (!host.alive) { crossDiag="host 已销毁"; done(null, "高德地图宿主已销毁"); return }
            crossDiag = "src=nav(导航界面可见地图) activity=${activityRef.get()?.javaClass?.simpleName}"
            host.handler.post {
                if (!host.alive) done(null, "高德地图宿主已销毁")
                else host.createModelCrossBitmap(picBuf, w, h, done, navMap)   // navMap 可用时不卡 host.loaded
            }
        }
        /** v8.3.55 判断一张「显示模式截图」是否只是底图（overlay 没画上）：fallback 的 stAreaColor 是不透明黑，
         *  画上了会以黑为主（黄箭头线条占比小）；没画上则是浅色地图。采样亮像素(luma>140) 占比 >50% 判为底图。 */
        private fun looksLikeBaseMap(bmp: Bitmap): Boolean {
            var bright = 0; var total = 0
            var y = 0
            while (y < bmp.height) {
                var x = 0
                while (x < bmp.width) {
                    val c = bmp.getPixel(x, y)
                    val r = (c shr 16) and 0xff; val g = (c shr 8) and 0xff; val b = c and 0xff
                    val l = (r * 299 + g * 587 + b * 114) / 1000
                    if (l > 140) bright++
                    total++
                    x += 4
                }
                y += 4
            }
            return total > 0 && bright * 2 > total
        }
        /** v8.3.53 诊断：当前前台 Activity 与导航界面地图是否可用（模拟/真实导航对照时看这一行） */
        fun frontState(): String = try {
            val a = activityRef.get()
            when (a) {
                null -> "无（App 后台 / NavActivity 已暂停）"
                is NavActivity -> "NavActivity 前台 navMap=${a.naviMap() != null}"
                else -> a.javaClass.simpleName
            }
        } catch (_: Throwable) { "?" }
        fun refresh() {
            val activity=activityRef.get()
            if(activity==null) {
                val context=serviceContext ?: return
                if(!MapProviderPolicy.usesAmap(MapFeeder.source,MapFeeder.theme) || !MapFeeder.enabled || !MapStylePolicy.usesAmapCapture(MapFeeder.theme) || !Keys.hasAmap(context))destroyCurrent()
                return
            }
            val needed=MapProviderPolicy.usesAmap(MapFeeder.source,MapFeeder.theme) && MapFeeder.enabled && MapStylePolicy.usesAmapCapture(MapFeeder.theme) && Keys.hasAmap(activity)
            if (needed && current==null) try { current=AmapCaptureHost(activity,activity.window.decorView as ViewGroup) }
            catch (e: Exception) { AmapSdkRaster.state="高德渲染器初始化失败：${e.message ?: "未知错误"}" }
            if (!needed) destroyCurrent()
        }
        fun install(app: Application) {
            AmapSdkRaster.setBackgroundProvider { ensureBackground() }
            app.registerActivityLifecycleCallbacks(object: Application.ActivityLifecycleCallbacks {
                override fun onActivityResumed(activity: Activity) {
                    if (activity !is MainActivity && activity !is RoutePlanActivity && activity !is NavActivity) return
                    if(backgroundDisplay!=null)destroyCurrent()
                    activityRef=WeakReference(activity); MapFeeder.load(activity); refresh()
                }
                override fun onActivityPaused(activity: Activity) {
                    if (activityRef.get()!==activity) return
                    destroyCurrent();activityRef.clear()
                }
                override fun onActivityCreated(a: Activity,b: Bundle?) {}
                override fun onActivityStarted(a: Activity) {}
                override fun onActivityStopped(a: Activity) {}
                override fun onActivitySaveInstanceState(a: Activity,b: Bundle) {}
                override fun onActivityDestroyed(a: Activity) { if (activityRef.get()===a) onActivityPaused(a) }
            })
        }
    }
}
