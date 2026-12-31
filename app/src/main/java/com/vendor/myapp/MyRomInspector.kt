package com.vendor.myapp

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Shader
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32

/**
 * Pure Kotlin MYROM1 64-byte header + TOC reader/writer matching core/myrom_vfs.cpp byte-for-byte.
 * Reads ONLY the 64-byte header and TOC from disk via FileChannel/RandomAccessFile without loading
 * the entire archive into RAM.
 */
object MyRomInspector {
    const val HEADER_SIZE = 64
    private val MAGIC = "MYROM1".toByteArray(Charsets.US_ASCII)

    fun inspect(file: File): Result<MyRomHeaderInfo> = runCatching {
        require(file.exists() && file.isFile) { "File not found: ${file.absolutePath}" }
        RandomAccessFile(file, "r").use { raf ->
            require(raf.length() >= HEADER_SIZE) { "File smaller than 64-byte MYROM1 header" }
            val hdrBytes = ByteArray(HEADER_SIZE)
            raf.readFully(hdrBytes)
            val hdr = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)

            val magicBytes = ByteArray(6)
            hdr.get(magicBytes)
            val magic = String(magicBytes, Charsets.US_ASCII)
            require(magic == "MYROM1") { "Invalid magic '$magic' (expected MYROM1)" }

            val version = hdr.short.toInt() and 0xFFFF
            val flags = hdr.int
            val entryCount = hdr.int
            val tocOffset = hdr.long
            val tocSize = hdr.long
            val dataOffset = hdr.long
            val romSize = hdr.long
            val romIdCrc = hdr.int.toLong() and 0xFFFFFFFFL
            val headerCrc = hdr.int.toLong() and 0xFFFFFFFFL

            require(tocOffset >= 0 && tocSize >= 0 && tocOffset + tocSize <= raf.length()) {
                "Corrupt TOC bounds"
            }

            val tocBytes = ByteArray(tocSize.toInt())
            raf.seek(tocOffset)
            if (tocBytes.isNotEmpty()) raf.readFully(tocBytes)
            val tocBuf = ByteBuffer.wrap(tocBytes).order(ByteOrder.LITTLE_ENDIAN)

            val entries = ArrayList<MyRomTocEntry>(entryCount.coerceAtLeast(0))
            repeat(entryCount) {
                val hash64 = tocBuf.long
                val offset = tocBuf.long
                val compSize = tocBuf.long
                val rawSize = tocBuf.long
                val compression = tocBuf.get().toInt() and 0xFF
                val assetType = tocBuf.get().toInt() and 0xFF
                val pathLen = tocBuf.short.toInt() and 0xFFFF
                val pathBytes = ByteArray(pathLen)
                tocBuf.get(pathBytes)
                entries.add(
                    MyRomTocEntry(
                        hash64 = hash64,
                        offset = offset,
                        compressedSize = compSize,
                        rawSize = rawSize,
                        compression = compression,
                        assetType = assetType,
                        path = String(pathBytes, Charsets.UTF_8),
                    )
                )
            }

            MyRomHeaderInfo(
                magic = magic,
                version = version,
                flags = flags,
                entryCount = entryCount,
                tocOffset = tocOffset,
                tocSize = tocSize,
                dataOffset = dataOffset,
                romSize = romSize,
                romIdCrc32 = romIdCrc,
                headerCrc32 = headerCrc,
                entries = entries,
            )
        }
    }

    data class RomManifestMeta(
        val romId: String,
        val title: String,
        val resolution: String,
        val coverPath: String? = null,
    )

    private val DEFAULT_COVER_CANDIDATES = listOf(
        "cover.png", "cover.jpg", "cover.jpeg", "cover.webp",
        "icon.png", "icon.jpg", "icon.jpeg", "icon.webp",
        "logo.png", "logo.jpg", "logo.jpeg", "logo.webp",
        "assets/cover.png", "assets/cover.jpg", "assets/icon.png", "assets/logo.png",
        "textures/cover.png", "textures/cover.jpg", "textures/icon.png", "textures/logo.png",
    )

    private fun normalizeRelPath(raw: String): String =
        raw.replace('\\', '/').trim().removePrefix("./").trimStart('/')

    /**
     * Reads ONLY `rom.json` from a `.myrom` archive (uncompressed TOC entry) or Dev folder
     * without loading the full archive into RAM.
     */
    fun readManifestMeta(fileOrDir: File, header: MyRomHeaderInfo? = null): RomManifestMeta? = runCatching {
        val jsonText: String = if (fileOrDir.isDirectory) {
            val mf = File(fileOrDir, "rom.json")
            if (!mf.exists()) return null
            mf.readText(Charsets.UTF_8)
        } else {
            val hdr = header ?: inspect(fileOrDir).getOrNull() ?: return null
            val entry = hdr.entries.firstOrNull {
                normalizeRelPath(it.path).equals("rom.json", ignoreCase = true)
            } ?: return null
            if (entry.compression != 0 || entry.compressedSize <= 0L || entry.compressedSize > 262_144L) return null
            val bytes = ByteArray(entry.compressedSize.toInt())
            RandomAccessFile(fileOrDir, "r").use { raf ->
                raf.seek(entry.offset)
                raf.readFully(bytes)
            }
            String(bytes, Charsets.UTF_8)
        }
        val obj = JSONObject(jsonText)
        val fallback = fileOrDir.nameWithoutExtension.ifBlank { fileOrDir.name }
        val w = obj.optInt("internal_width", 960).coerceAtLeast(160)
        val h = obj.optInt("internal_height", 540).coerceAtLeast(90)
        val rawCover = obj.optString("cover", "").trim()
            .ifBlank { obj.optString("icon", "").trim() }
            .ifBlank { obj.optString("logo", "").trim() }
            .ifBlank { null }
        RomManifestMeta(
            romId = obj.optString("rom_id", fallback),
            title = obj.optString("title", fallback).ifBlank { fallback },
            resolution = "${w}x${h}",
            coverPath = rawCover?.let(::normalizeRelPath),
        )
    }.getOrNull()

    /**
     * Extracts ONLY the cover/icon/logo image bytes from a `.myrom` archive (RAW uncompressed entry)
     * or Dev folder, decodes & scales down if needed, and caches it under `filesDir/rom_covers/`.
     */
    fun extractCoverImage(
        context: Context,
        fileOrDir: File,
        header: MyRomHeaderInfo? = null,
        preferredCover: String? = null,
    ): String? = runCatching {
        val candidates = buildList {
            if (!preferredCover.isNullOrBlank()) add(normalizeRelPath(preferredCover))
            addAll(DEFAULT_COVER_CANDIDATES)
        }.distinctBy { it.lowercase() }

        val rawBytes: ByteArray = if (fileOrDir.isDirectory) {
            var matched: File? = null
            for (cand in candidates) {
                val direct = File(fileOrDir, cand)
                if (direct.isFile) {
                    matched = direct
                    break
                }
            }
            if (matched == null) {
                val files = fileOrDir.walkTopDown().maxDepth(3).filter { it.isFile }.toList()
                for (cand in candidates) {
                    matched = files.firstOrNull {
                        normalizeRelPath(it.relativeTo(fileOrDir).path).equals(cand, ignoreCase = true)
                    }
                    if (matched != null) break
                }
                if (matched == null) {
                    matched = files.firstOrNull { f ->
                        val name = f.name.lowercase()
                        (name.startsWith("cover.") || name.startsWith("icon.") || name.startsWith("logo.")) &&
                            (name.endsWith(".png") || name.endsWith(".jpg") || name.endsWith(".jpeg") || name.endsWith(".webp"))
                    }
                }
            }
            val file = matched ?: return null
            if (file.length() <= 0L || file.length() > 4_194_304L) return null
            file.readBytes()
        } else {
            val hdr = header ?: inspect(fileOrDir).getOrNull() ?: return null
            var entry: MyRomTocEntry? = null
            for (cand in candidates) {
                entry = hdr.entries.firstOrNull {
                    normalizeRelPath(it.path).equals(cand, ignoreCase = true)
                }
                if (entry != null) break
            }
            if (entry == null) {
                entry = hdr.entries.firstOrNull { e ->
                    val fileName = normalizeRelPath(e.path).substringAfterLast('/').lowercase()
                    (fileName.startsWith("cover.") || fileName.startsWith("icon.") || fileName.startsWith("logo.")) &&
                        (fileName.endsWith(".png") || fileName.endsWith(".jpg") || fileName.endsWith(".jpeg") || fileName.endsWith(".webp"))
                }
            }
            val target = entry ?: return null
            if (target.compression != 0 || target.compressedSize <= 0L || target.compressedSize > 4_194_304L) {
                return null
            }
            val bytes = ByteArray(target.compressedSize.toInt())
            RandomAccessFile(fileOrDir, "r").use { raf ->
                raf.seek(target.offset)
                raf.readFully(bytes)
            }
            bytes
        }

        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(rawBytes, 0, rawBytes.size, bounds)
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null

        var sample = 1
        while (bounds.outWidth / sample > 960 || bounds.outHeight / sample > 960) {
            sample *= 2
        }
        val decodeOpts = BitmapFactory.Options().apply { inSampleSize = sample }
        val bmp = BitmapFactory.decodeByteArray(rawBytes, 0, rawBytes.size, decodeOpts) ?: return null

        val coversDir = File(context.filesDir, "rom_covers").apply { mkdirs() }
        val keySeed = "${fileOrDir.absolutePath}|${fileOrDir.lastModified()}|${fileOrDir.length()}"
        val keyHex = java.lang.Long.toHexString(fnv1a64(keySeed))
        val outFile = File(coversDir, "$keyHex.png")
        outFile.outputStream().use { out ->
            bmp.compress(Bitmap.CompressFormat.PNG, 92, out)
        }
        bmp.recycle()
        outFile.absolutePath
    }.getOrNull()

    /**
     * Unpacks the bundled reference Dev Mode sample project into app-private filesDir so
     * GamePlayerActivity can launch it in Dev Mode or pack it into a real MYROM1 binary.
     */
    fun ensureSampleDevProject(context: Context): File {
        val dir = File(context.filesDir, "dev_roms/grassfield_demo")
        dir.mkdirs()

        val coverFile = File(dir, "cover.png")
        if (!coverFile.exists()) {
            writeSampleCoverPng(coverFile)
        }

        val romJson = File(dir, "rom.json")
        if (!romJson.exists()) {
            romJson.writeText(
                """
                {
                  "rom_id": "grassfield_demo",
                  "title": "Instanced Grass Demo",
                  "cover": "cover.png",
                  "entry": "main.lua",
                  "internal_width": 960,
                  "internal_height": 540,
                  "target_fps": 60,
                  "enable_bloom": true,
                  "enable_cas": true,
                  "cas_sharpness": 0.55,
                  "controls": {
                    "show_dpad": true,
                    "show_face_buttons": true,
                    "show_start_select": true,
                    "opacity": 0.80,
                    "labels": { "A": "JUMP", "B": "DASH", "X": "GLOW", "Y": "SAVE" }
                  }
                }
                """.trimIndent()
            )
        } else {
            runCatching {
                val txt = romJson.readText(Charsets.UTF_8)
                val obj = JSONObject(txt)
                if (obj.optString("rom_id") == "grassfield_demo" && !obj.has("cover")) {
                    obj.put("cover", "cover.png")
                    romJson.writeText(obj.toString(2))
                }
            }
        }

        val mainLua = File(dir, "main.lua")
        if (!mainLua.exists()) {
            mainLua.writeText(
                """
                -- MYROM1 Sample Entry Script (LuaJIT 2.1 + FFI Hardware Instancing)
                local ffi = require("ffi")
                ffi.cdef[[
                  int  myengine_update_instance_buffer_ffi(uint32_t mesh_id, const float* data, uint32_t float_count, uint32_t count);
                  void myengine_draw_instanced_ffi(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id, uint32_t count);
                ]]

                local COUNT = 2048
                local instances = ffi.new("float[?]", COUNT * 20)
                local mesh_id, tex_id = nil, 0
                local t = 0

                function on_init()
                    tex_id = gfx.load_texture("textures/grass.ktx", true) or 0
                    mesh_id = gfx.create_instanced_mesh("models/blade.glb", COUNT)
                    local saved = sys.load_json("slot0")
                    if not saved then
                        sys.save_json("slot0", '{"best_fps":60,"rom":"grassfield_demo"}')
                    end
                    audio.play_bgm("audio/breeze.ogg", true, 0.7)
                end

                function on_update(dt)
                    t = t + dt
                    local lx, ly = input.get_left_stick()
                    for i = 0, COUNT - 1 do
                        local base = i * 20
                        local sway = math.sin(t * 2.2 + i * 0.13) * 0.18 + lx * 0.25
                        instances[base + 0] = 1.0
                        instances[base + 5] = 1.0
                        instances[base + 10] = 1.0
                        instances[base + 12] = (i % 64) * 0.65 - 20.0
                        instances[base + 13] = 0.0
                        instances[base + 14] = math.floor(i / 64) * 0.65 - 10.0
                        instances[base + 15] = 1.0
                        instances[base + 16] = 0.18 + sway * 0.2
                        instances[base + 17] = 0.85
                        instances[base + 18] = 0.56
                        instances[base + 19] = 1.0
                    end
                    if mesh_id then
                        ffi.C.myengine_update_instance_buffer_ffi(mesh_id, instances, COUNT * 20, COUNT)
                    end
                end

                function on_draw()
                    if mesh_id then
                        ffi.C.myengine_draw_instanced_ffi(mesh_id, tex_id, 0, COUNT)
                    else
                        gfx.draw_sprite(0, 120, 120, 96, 96, 0.15, 0.88, 0.62, 1.0)
                    end
                end

                function on_draw_glow()
                    gfx.draw_sprite(0, 28, 22, 48, 48, 0.1, 0.8, 0.6, 0.45)
                end
                """.trimIndent()
            )
        }

        return dir
    }

    /**
     * Packs a raw Dev Mode directory into a real MYROM1 binary file (64-byte header + TOC + payload)
     * so vendors can test on-demand pread() inspection right inside the app.
     */
    fun packDirectoryToMyRom(srcDir: File, outFile: File, romId: String = srcDir.name): Result<MyRomHeaderInfo> =
        runCatching {
            val files = srcDir.walkTopDown().filter { it.isFile }.toList()
            val tocStream = ByteArrayOutputStream()
            val payloadMeta = ArrayList<Pair<File, ByteArray>>()

            val preTocEntries = files.map { f ->
                val rel = f.relativeTo(srcDir).path.replace('\\', '/')
                val bytes = f.readBytes()
                payloadMeta.add(f to bytes)
                Triple(rel, bytes, detectAssetType(rel))
            }

            // Compute TOC size first
            var tocSize = 0L
            for ((rel, _, _) in preTocEntries) {
                tocSize += 36L + rel.toByteArray(Charsets.UTF_8).size
            }
            val dataOffset = HEADER_SIZE + tocSize
            var runningOffset = dataOffset

            for ((rel, bytes, type) in preTocEntries) {
                val pathBytes = rel.toByteArray(Charsets.UTF_8)
                val entryBuf = ByteBuffer.allocate(36 + pathBytes.size).order(ByteOrder.LITTLE_ENDIAN)
                entryBuf.putLong(fnv1a64(rel))
                entryBuf.putLong(runningOffset)
                entryBuf.putLong(bytes.size.toLong())
                entryBuf.putLong(bytes.size.toLong())
                entryBuf.put(0.toByte()) // RAW
                entryBuf.put(type.toByte())
                entryBuf.putShort(pathBytes.size.toShort())
                entryBuf.put(pathBytes)
                tocStream.write(entryBuf.array())
                runningOffset += bytes.size
            }

            val tocBytes = tocStream.toByteArray()
            val totalSize = runningOffset
            val idCrc = crc32(romId.toByteArray(Charsets.UTF_8))

            val hdrBuf = ByteBuffer.allocate(HEADER_SIZE).order(ByteOrder.LITTLE_ENDIAN)
            hdrBuf.put(MAGIC)
            hdrBuf.putShort(1.toShort()) // version 1
            hdrBuf.putInt(1)             // flags: little-endian
            hdrBuf.putInt(preTocEntries.size)
            hdrBuf.putLong(HEADER_SIZE.toLong())
            hdrBuf.putLong(tocBytes.size.toLong())
            hdrBuf.putLong(dataOffset)
            hdrBuf.putLong(totalSize)
            hdrBuf.putInt(idCrc.toInt())
            val hdrBytes = hdrBuf.array()
            val headerCrc = crc32(hdrBytes.copyOfRange(0, 52))
            hdrBuf.putInt(headerCrc.toInt())

            outFile.parentFile?.mkdirs()
            outFile.outputStream().use { out ->
                out.write(hdrBytes)
                out.write(tocBytes)
                for ((_, bytes) in payloadMeta) out.write(bytes)
            }

            inspect(outFile).getOrThrow()
        }

    fun parseControlsLayout(json: String): VirtualControlsLayout {
        if (json.isBlank()) return VirtualControlsLayout()
        return runCatching {
            val obj = JSONObject(json)
            val labelsObj = obj.optJSONObject("labels")
            val labels = mutableMapOf(
                "A" to "A",
                "B" to "B",
                "X" to "X",
                "Y" to "Y",
                "START" to "START",
                "SELECT" to "SELECT",
            )
            if (labelsObj != null) {
                for (k in listOf("A", "B", "X", "Y", "START", "SELECT")) {
                    if (labelsObj.has(k)) labels[k] = labelsObj.getString(k)
                }
            }

            val slots = LinkedHashMap<String, ControlSlotLayout>()
            val layoutObj = obj.optJSONObject("layout")
            if (layoutObj != null) {
                val keys = layoutObj.keys()
                while (keys.hasNext()) {
                    val key = keys.next()
                    val slot = layoutObj.optJSONObject(key) ?: continue
                    val x = if (slot.has("x")) slot.optDouble("x").toFloat().coerceIn(0.03f, 0.97f) else null
                    val y = if (slot.has("y")) slot.optDouble("y").toFloat().coerceIn(0.06f, 0.95f) else null
                    val sz = when {
                        slot.has("size") -> slot.optDouble("size").toFloat()
                        slot.has("size_dp") -> slot.optDouble("size_dp").toFloat()
                        else -> null
                    }
                    val lbl = if (slot.has("label")) slot.optString("label") else null
                    val vis = slot.optBoolean("visible", true)
                    slots[key] = ControlSlotLayout(x = x, y = y, sizeDp = sz, label = lbl, visible = vis)
                }
            }

            val customButtons = ArrayList<CustomHudButton>()
            val customArr = obj.optJSONArray("custom_buttons")
            if (customArr != null) {
                for (i in 0 until customArr.length()) {
                    val b = customArr.optJSONObject(i) ?: continue
                    val id = b.optString("id", "BTN_$i")
                    val label = b.optString("label", id)
                    val x = b.optDouble("x", 0.85).toFloat().coerceIn(0.05f, 0.95f)
                    val y = b.optDouble("y", 0.70).toFloat().coerceIn(0.10f, 0.92f)
                    val sizeDp = b.optDouble("size", 54.0).toFloat().coerceIn(48f, 92f)
                    val colorHex = b.optString("color", "#2EE6A6")
                    val mask = b.optInt("mask", 1 shl (i % 16))
                    val visible = b.optBoolean("visible", true)
                    customButtons.add(CustomHudButton(id, label, x, y, sizeDp, colorHex, mask, visible))
                }
            }

            val leftSlot = slots["left_stick"]
            val rightSlot = slots["right_stick"]
            val showAnalog = if (obj.has("show_analog_stick")) {
                obj.optBoolean("show_analog_stick", false)
            } else {
                leftSlot != null && leftSlot.visible
            }
            val showRight = if (obj.has("show_right_stick")) {
                obj.optBoolean("show_right_stick", false)
            } else {
                rightSlot != null && rightSlot.visible
            }

            VirtualControlsLayout(
                showDpad = obj.optBoolean("show_dpad", true),
                showAnalogStick = showAnalog,
                showRightStick = showRight,
                rightStickMode = obj.optString("right_stick_mode", "analog").lowercase(),
                rightStickX = if (obj.has("right_stick_x")) obj.optDouble("right_stick_x").toFloat().coerceIn(0.05f, 0.95f) else rightSlot?.x,
                rightStickY = if (obj.has("right_stick_y")) obj.optDouble("right_stick_y").toFloat().coerceIn(0.08f, 0.94f) else rightSlot?.y,
                rightStickSizeDp = obj.optDouble("right_stick_size", (rightSlot?.sizeDp ?: 112f).toDouble()).toFloat().coerceIn(72f, 180f),
                showFaceButtons = obj.optBoolean("show_face_buttons", true),
                showStartSelect = obj.optBoolean("show_start_select", true),
                autoHideOnGamepad = obj.optBoolean("auto_hide_on_gamepad", false),
                opacity = obj.optDouble("opacity", 0.78).toFloat().coerceIn(0.25f, 1.0f),
                buttonLabels = labels,
                layoutSlots = slots,
                customButtons = customButtons,
            )
        }.getOrDefault(VirtualControlsLayout())
    }

    fun parseOverlayConfig(json: String): OverlayHudConfig {
        if (json.isBlank()) return OverlayHudConfig()
        return runCatching {
            val obj = JSONObject(json)
            val corner = obj.optString("stats_corner", "top_left").lowercase()
            OverlayHudConfig(
                showStats = obj.optBoolean("show_stats", true),
                statsCorner = if (corner in setOf("top_left", "top_right", "hidden")) corner else "top_left",
                safeAreaPadding = obj.optBoolean("safe_area_padding", true),
            )
        }.getOrDefault(OverlayHudConfig())
    }

    private fun detectAssetType(rel: String): Int = when (rel.substringAfterLast('.', "").lowercase()) {
        "lua" -> 1
        "json" -> 2
        "glb", "gltf" -> 3
        "ktx" -> 4
        "png", "jpg", "jpeg", "webp" -> 5
        "ogg", "wav", "mp3" -> 6
        "vert", "frag", "glsl" -> 7
        else -> 0
    }

    private fun fnv1a64(s: String): Long {
        var h = -3750763034362895579L // 0xcbf29ce484222325
        for (b in s.toByteArray(Charsets.UTF_8)) {
            h = h xor (b.toLong() and 0xFFL)
            h *= 1099511628211L
        }
        return h
    }

    private fun crc32(bytes: ByteArray): Long = CRC32().apply { update(bytes) }.value

    private fun writeSampleCoverPng(outFile: File) {
        runCatching {
            val w = 480
            val h = 300
            val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
            val c = Canvas(bmp)
            val skyPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                shader = LinearGradient(
                    0f, 0f, 0f, h.toFloat(),
                    intArrayOf(Color.rgb(12, 34, 48), Color.rgb(17, 75, 76), Color.rgb(16, 44, 34)),
                    floatArrayOf(0f, 0.58f, 1f),
                    Shader.TileMode.CLAMP,
                )
            }
            c.drawRect(0f, 0f, w.toFloat(), h.toFloat(), skyPaint)

            val sunPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.argb(120, 46, 230, 166)
            }
            c.drawCircle(w * 0.78f, h * 0.28f, 54f, sunPaint)
            sunPaint.color = Color.argb(60, 56, 189, 248)
            c.drawCircle(w * 0.78f, h * 0.28f, 84f, sunPaint)

            val hillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.rgb(18, 72, 54)
            }
            val hillPath = Path().apply {
                moveTo(0f, h * 0.72f)
                cubicTo(w * 0.25f, h * 0.55f, w * 0.58f, h * 0.80f, w.toFloat(), h * 0.62f)
                lineTo(w.toFloat(), h.toFloat())
                lineTo(0f, h.toFloat())
                close()
            }
            c.drawPath(hillPath, hillPaint)

            val bladePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                strokeWidth = 3f
                strokeCap = Paint.Cap.ROUND
            }
            for (i in 0 until 26) {
                val x = 18f + i * 18f
                val baseY = h * 0.86f + ((i % 3) * 10f)
                val tipH = 38f + ((i * 7) % 24)
                bladePaint.color = if (i % 2 == 0) Color.rgb(46, 230, 166) else Color.rgb(29, 178, 126)
                c.drawLine(x, baseY, x + ((i % 5) - 2) * 3f, baseY - tipH, bladePaint)
            }

            outFile.outputStream().use { out ->
                bmp.compress(Bitmap.CompressFormat.PNG, 92, out)
            }
            bmp.recycle()
        }
    }
}
