package com.example.motonav

import android.content.Context
import android.os.Handler
import android.os.Looper
import java.io.File
import java.util.concurrent.Executors
import java.util.zip.CRC32

/**
 * v8.3.34 音乐页背景图（固件 v7.12.20）：
 * 圆屏 FAT 有 SLOTS=50 个槽位 /bg0.jpg~/bg49.jpg；手机图库存全部（最多 MAX_IMAGES 张，466×466 JPEG）。
 *
 * 增量同步：
 * - 认证后圆屏上报已有清单 "T,BG,L,<张数>,<槽位>..."（onDeviceList）
 * - 手机按清单对账 reconcile()：圆屏上该有但缺的图才传；图库里已删掉的图发出 "#BGD,<槽>" 清槽
 * - 槽位里放的是哪张图用内容 hash（CRC32 8 位十六进制）记录，持久化在 SharedPreferences（slot_hashes），App 重启不丢
 * - 圆屏每换一张发 "T,BG,<退出的槽位>"：图库还有没上屏的图就挑一张写到该槽（新图流入）；全部已在圆屏则忽略（屏上本地循环）
 * - 图库文件命名 bg_<序号>_<hash8>.jpg：序号定顺序，hash 用于对账（删除后重编号不影响对账）
 */
object BgFeeder {
    const val TYPE_BG = 7
    const val SLOTS = 20              // v8.3.35 跟随固件 v7.12.21：先缩回 20 张试稳定性（原 50）
    const val MAX_IMAGES = 200
    const val PERIOD_MIN = 5          // v8.3.32 屏保换图间隔最小 5 秒
    const val PERIOD_MAX = 30         // v8.3.33 滑块范围 5~30 秒（一档 1 秒）；固件仍接受更大值
    const val PERIOD_DEFAULT = 30
    private const val PREFS = "bg_prefs"
    private const val K_PERIOD = "period_sec"
    private const val K_SLOT_HASH = "slot_hashes"
    private const val ACK_TIMEOUT_MS = 12000L          // v8.3.36 发一张图后等圆屏确认的超时（50KB 传输 2~5 秒 + 写盘）

    private val handler = Handler(Looper.getMainLooper())
    private val io = Executors.newSingleThreadExecutor()
    @Volatile private var ctx: Context? = null

    // 圆屏槽位状态（主线程访问）
    private val deviceHave = BooleanArray(SLOTS)        // 圆屏槽位是否有图（清单或本次 ack）
    private val slotHash = arrayOfNulls<String>(SLOTS)  // 圆屏槽位里放的是哪张图（hash，持久化）
    private var deviceKnown = false                     // 本次连接已收到过圆屏清单

    private val pending = ArrayDeque<Pair<Int, String>>()   // 待发送（槽位, 图片 hash）
    private val retried = HashSet<Int>()
    private var inFlightSlot = -1
    private var inFlightHash = ""
    private var inFlightGen = 0                         // v8.3.36 发送代次：防止超时回调误伤后发的一张
    @Volatile private var busy = false                  // 正在压缩/写盘/删除图片
    @Volatile var status = "未选择图片"
        private set
    /** 图库内容变化回调（主线程）；图库页用它刷新网格 */
    var onLibraryChanged: (() -> Unit)? = null

    fun init(context: Context) {
        if (ctx == null) {
            ctx = context.applicationContext
            loadSlotHashes()
            migrateNames()
        }
        if (count() > 0 && status == "未选择图片") status = "已选 ${count()} 张图"
    }

    private fun dir(): File? = ctx?.let { File(it.filesDir, "bg").apply { if (!exists()) mkdirs() } }

    fun images(): List<File> {
        val d = dir() ?: return emptyList()
        return d.listFiles { f -> f.isFile && f.name.endsWith(".jpg") }?.sortedBy { it.name } ?: emptyList()
    }

    fun count(): Int = images().size

    fun isBusy(): Boolean = busy

    /** 内容 hash（CRC32 8 位十六进制） */
    private fun crc8(data: ByteArray): String {
        val c = CRC32()
        c.update(data)
        return "%08x".format(c.value and 0xffffffffL)
    }

    /** 文件名里的 hash（bg_000_a1b2c3d4.jpg）；旧命名没有 hash 就现算 */
    private fun hashOfFile(f: File): String {
        val n = f.name
        if (n.startsWith("bg_")) {
            val h = n.substringAfterLast('_').substringBefore('.')
            if (h.length == 8) return h
        }
        return try { crc8(f.readBytes()) } catch (_: Exception) { "" }
    }

    /** v8.3.34 旧文件 bg_000.jpg → bg_000_<hash8>.jpg（io 线程，一次性） */
    private fun migrateNames() {
        io.execute {
            val d = dir() ?: return@execute
            val olds = d.listFiles { f ->
                f.isFile && Regex("bg_\\d{3}\\.jpg").matches(f.name)
            } ?: return@execute
            for (f in olds.sortedBy { it.name }) {
                val seq = f.name.substring(3, 6)
                val h = try { crc8(f.readBytes()) } catch (_: Exception) { continue }
                f.renameTo(File(d, "bg_${seq}_$h.jpg"))
            }
        }
    }

    /** 用给定内容整体重写图库（编号连续 bg_<序号>_<hash8>.jpg，io 线程） */
    private fun writeLibrary(d: File, datas: List<ByteArray>) {
        d.listFiles()?.forEach { it.delete() }
        datas.forEachIndexed { i, data ->
            try { File(d, "bg_%03d_%s.jpg".format(i, crc8(data))).writeBytes(data) } catch (_: Exception) {}
        }
    }

    // ---------- 槽位状态持久化 ----------

    private fun loadSlotHashes() {
        val c = ctx ?: return
        val s = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString(K_SLOT_HASH, "") ?: ""
        if (s.isEmpty()) return
        val parts = s.split(",")
        for (i in 0 until minOf(SLOTS, parts.size)) slotHash[i] = parts[i].ifEmpty { null }
    }

    private fun saveSlotHashes() {
        val c = ctx ?: return
        val s = (0 until SLOTS).joinToString(",") { slotHash[it] ?: "" }
        c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putString(K_SLOT_HASH, s).apply()
    }

    // ---------- 屏保换图间隔（v8.3.32） ----------

    /** 屏保换图间隔（秒），本地持久化 */
    fun periodSec(context: Context): Int {
        val v = context.applicationContext.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getInt(K_PERIOD, PERIOD_DEFAULT)
        return v.coerceIn(PERIOD_MIN, PERIOD_MAX)
    }

    /** 设置屏保换图间隔（秒）：存本地并发给圆屏（#BGP,<秒>，固件 v7.12.19 起；send 会随重连自动补发） */
    fun setPeriodSec(context: Context, sec: Int) {
        val v = sec.coerceIn(PERIOD_MIN, PERIOD_MAX)
        context.applicationContext.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putInt(K_PERIOD, v).apply()
        BleLink.send("#BGP,$v")
    }

    // ---------- 图库状态查询（给图库页） ----------

    /** 该图当前是否在圆屏槽位里：返回槽位号 1..SLOTS，不在返回 0 */
    fun slotOfImage(index: Int): Int {
        val f = images().getOrNull(index) ?: return 0
        val h = hashOfFile(f)
        for (s in 0 until SLOTS) if (slotHash[s] == h) return s + 1
        return 0
    }

    /** 圆屏槽位映射是否可信（本次连接收到过清单或已对账） */
    fun slotStateValid(): Boolean = deviceKnown

    /** 圆屏上当前有多少张图；未知返回 -1 */
    fun onDeviceCount(): Int = if (deviceKnown) deviceHave.count { it } else -1

    // ---------- 图库增删（v8.3.31） ----------

    /** v8.3.30 裁剪页的成果（每张已裁成 466×466 JPEG）：替换手机图库；连上圆屏则重新对账 */
    fun setCropped(context: Context, results: List<ByteArray>) {
        init(context)
        val list = results.filter { it.isNotEmpty() }
        if (list.isEmpty()) return
        if (busy) { status = "上一批图片还在处理…"; return }
        busy = true
        status = "正在保存图片…"
        io.execute {
            dir()?.let { writeLibrary(it, list) }
            handler.post {
                busy = false
                status = if (count() > 0) "已选 ${count()} 张图" else "图片处理失败"
                afterLibraryChange()
                onLibraryChanged?.invoke()
            }
        }
    }

    /** v8.3.31 图库页「添加图片」：把新裁好的图追加到现有图库（最多 MAX_IMAGES 张），再对账同步 */
    fun appendCropped(context: Context, results: List<ByteArray>) {
        init(context)
        val list = results.filter { it.isNotEmpty() }
        if (list.isEmpty()) return
        if (busy) { status = "上一批图片还在处理…"; return }
        busy = true
        status = "正在保存图片…"
        io.execute {
            val d = dir()
            if (d != null) {
                val old = images().mapNotNull { f -> try { f.readBytes() } catch (_: Exception) { null } }
                writeLibrary(d, (old + list).take(MAX_IMAGES))
            }
            handler.post {
                busy = false
                status = if (count() > 0) "已选 ${count()} 张图" else "图片处理失败"
                afterLibraryChange()
                onLibraryChanged?.invoke()
            }
        }
    }

    /** v8.3.31 图库页删除指定图片（images() 下标，0 起）。删完重新编号；圆屏上对应的槽会清掉 */
    fun deleteAt(context: Context, indices: Set<Int>) {
        init(context)
        if (indices.isEmpty() || busy) return
        busy = true
        status = "正在删除…"
        io.execute {
            val d = dir()
            if (d != null) {
                val remain = images().filterIndexed { i, _ -> i !in indices }
                val datas = remain.mapNotNull { f -> try { f.readBytes() } catch (_: Exception) { null } }
                writeLibrary(d, datas)
            }
            handler.post {
                busy = false
                status = if (count() > 0) "已选 ${count()} 张图" else "未选择图片"
                afterLibraryChange()
                onLibraryChanged?.invoke()
            }
        }
    }

    /** 清空手机图库；已连接时同时清掉圆屏上的槽位 */
    fun clear() {
        dir()?.listFiles()?.forEach { it.delete() }
        if (BleLink.verified) {
            val any = (0 until SLOTS).any { deviceHave[it] || slotHash[it] != null }
            if (any) {
                BleLink.send("#BGD," + (0 until SLOTS).joinToString(","))   // v8.3.36 一条命令清全部槽
                handler.postDelayed({ if (BleLink.verified) BleLink.send("#BGL?") }, 500)
            }
        }
        for (s in 0 until SLOTS) { deviceHave[s] = false; slotHash[s] = null }
        pending.clear()
        retried.clear()
        inFlightSlot = -1
        inFlightHash = ""
        saveSlotHashes()
        status = "未选择图片"
        onLibraryChanged?.invoke()
    }

    private fun afterLibraryChange() {
        if (!BleLink.verified) return
        deviceKnown = true          // 连接已建立，按当前槽位记录对账（清单随后到达会再校准）
        reconcile()
    }

    // ---------- 与圆屏对账 / 增量同步（v8.3.34） ----------

    /** BleLink 认证通过后调用（resendAll）：发换图间隔；等圆屏清单，超时 2.5 秒按现有记录兜底对账 */
    fun onLinkReady() {
        handler.post {
            ctx?.let { BleLink.send("#BGP," + periodSec(it)) }
            deviceKnown = false
            handler.postDelayed({
                handler.post {
                    if (!deviceKnown && BleLink.verified) {
                        deviceKnown = true
                        reconcile()
                    }
                }
            }, 2500)
        }
    }

    /** 圆屏上报已有图清单："T,BG,L,<张数>,<槽位>..."（p 是整条消息 split 后的数组） */
    fun onDeviceList(p: List<String>) {
        handler.post {
            for (i in 0 until SLOTS) deviceHave[i] = false
            for (k in 4 until p.size) {
                val s = p[k].toIntOrNull() ?: continue
                if (s in 0 until SLOTS) deviceHave[s] = true
            }
            deviceKnown = true
            reconcile()
            onLibraryChanged?.invoke()
        }
    }

    /** 对账：圆屏上不该在的槽清掉；图库里还没上屏的图用空槽补传 */
    private fun reconcile() {
        if (busy) { handler.postDelayed({ if (!busy) reconcile() }, 250); return }
        val hashes = images().map { hashOfFile(it) }
        val wanted = LinkedHashSet<String>()
        for (h in hashes) { if (h.isNotEmpty()) wanted.add(h); if (wanted.size >= SLOTS) break }

        // 1) 圆屏有图但不在图库 / 记录未知 → 清槽
        //    v8.3.36：#BGD 必须一条命令带多个槽位——同前缀多条会被 BleLink 发送队列去重只留最后一条
        val cleared = ArrayList<Int>()
        for (s in 0 until SLOTS) {
            if (!deviceHave[s]) {
                slotHash[s] = null
                continue
            }
            val h = slotHash[s]
            if (h == null || h !in wanted) {
                cleared.add(s)
                deviceHave[s] = false
                slotHash[s] = null
            }
        }
        if (cleared.isNotEmpty()) {
            BleLink.send("#BGD," + cleared.joinToString(","))
            // 清槽没有确认：稍后让圆屏重报一次清单，确认清掉并继续对账（固件 v7.12.22 #BGL?）
            handler.postDelayed({ if (BleLink.verified) BleLink.send("#BGL?") }, 500)
        }
        saveSlotHashes()

        // 2) 已经确定在圆屏上的图（含正在发送的那张）
        val placed = HashSet<String>()
        for (s in 0 until SLOTS) if (deviceHave[s]) slotHash[s]?.let { placed.add(it) }
        if (inFlightSlot >= 0 && inFlightHash.isNotEmpty()) placed.add(inFlightHash)

        // 3) 还没上屏的图 → 分配空槽（pending 里只放，ack 成功才写 slotHash/deviceHave）
        val free = (0 until SLOTS).filter { !deviceHave[it] && it != inFlightSlot }.toMutableList()
        pending.clear()
        for (k in hashes.indices) {
            if (k >= SLOTS) break
            val h = hashes[k]
            if (h.isEmpty() || h in placed) continue
            if (free.isEmpty()) break
            val slot = free.removeAt(0)
            placed.add(h)
            pending.addLast(Pair(slot, h))
        }
        pump()
        if (pending.isEmpty() && inFlightSlot < 0) setSyncedStatus()
    }

    /** 圆屏换图后发来 "T,BG,<槽位>"：图库还有没上屏的图就挑一张写到这个刚退出的槽；没有就忽略 */
    fun onRefill(slot: Int) {
        handler.post {
            if (slot !in 0 until SLOTS || !deviceKnown) return@post
            if (inFlightSlot == slot || pending.any { it.first == slot }) return@post
            val onDevice = HashSet<String>()
            for (s in 0 until SLOTS) if (deviceHave[s]) slotHash[s]?.let { onDevice.add(it) }
            if (inFlightHash.isNotEmpty()) onDevice.add(inFlightHash)
            for ((_, h) in pending) onDevice.add(h)
            val next = images().map { hashOfFile(it) }.firstOrNull { it.isNotEmpty() && it !in onDevice }
            if (next == null) return@post        // 全部图都已在圆屏：本地循环即可，不传
            pending.addLast(Pair(slot, next))
            pump()
        }
    }

    /** 圆屏对 bulk type 7 的确认：K=已写入 / N=写盘失败 */
    fun onAck(slot: Int, ok: Boolean) {
        handler.post {
            if (inFlightSlot != slot) return@post
            inFlightSlot = -1
            if (ok) {
                deviceHave[slot] = true
                slotHash[slot] = inFlightHash
                inFlightHash = ""
                saveSlotHashes()
                retried.remove(slot)
            } else if (retried.add(slot)) {
                pending.addFirst(Pair(slot, inFlightHash))
                inFlightHash = ""
            } else {
                inFlightHash = ""
            }
            pump()
            // 一批同步全部完成时才通知界面刷新（每张都刷会让图库页反复重建网格）
            if (pending.isEmpty() && inFlightSlot < 0) { setSyncedStatus(); onLibraryChanged?.invoke() }
        }
    }

    private fun setSyncedStatus() {
        if (busy) return
        val n = count()
        status = when {
            n == 0 -> "未选择图片"
            deviceKnown -> "已选 $n 张图（圆屏存 ${deviceHave.count { it }}/$SLOTS 张）"
            else -> "已选 $n 张图"
        }
    }

    private fun pump() {
        if (inFlightSlot >= 0) return
        if (pending.isEmpty()) { setSyncedStatus(); return }
        if (!BleLink.verified) return
        val (slot, hash) = pending.removeFirst()
        val f = images().firstOrNull { hashOfFile(it) == hash }
        if (f == null) { pump(); return }
        val bytes = try { f.readBytes() } catch (_: Exception) { null }
        if (bytes == null || bytes.isEmpty()) { pump(); return }
        inFlightSlot = slot
        inFlightHash = hash
        val gen = ++inFlightGen
        status = "正在发送背景图到槽位 ${slot + 1}/$SLOTS…"
        BleLink.sendBulk(TYPE_BG, slot, bytes)
        // v8.3.36 确认超时：以前没等到 K,7,<槽> 就永远卡住（同步停在某个数字）；超时后取消残余分片、重发一次
        handler.postDelayed({
            if (inFlightSlot != slot || inFlightGen != gen) return@postDelayed
            inFlightSlot = -1
            BleLink.cancelBulk(TYPE_BG)
            val h = inFlightHash
            inFlightHash = ""
            if (retried.add(slot)) {
                pending.addFirst(Pair(slot, h))
                status = "背景图确认超时，重试槽位 ${slot + 1}…"
            } else {
                status = "背景图确认超时（槽位 ${slot + 1}）"
            }
            pump()
        }, ACK_TIMEOUT_MS)
    }
}
