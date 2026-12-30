package com.vendor.myapp

import android.content.Context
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
    )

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
            val entry = hdr.entries.firstOrNull { it.path.equals("rom.json", ignoreCase = true) } ?: return null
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
        RomManifestMeta(
            romId = obj.optString("rom_id", fallback),
            title = obj.optString("title", fallback).ifBlank { fallback },
            resolution = "${w}x${h}",
        )
    }.getOrNull()

    /**
     * Unpacks the bundled reference Dev Mode sample project into app-private filesDir so
     * GamePlayerActivity can launch it in Dev Mode or pack it into a real MYROM1 binary.
     */
    fun ensureSampleDevProject(context: Context): File {
        val dir = File(context.filesDir, "dev_roms/grassfield_demo")
        dir.mkdirs()

        val romJson = File(dir, "rom.json")
        if (!romJson.exists()) {
            romJson.writeText(
                """
                {
                  "rom_id": "grassfield_demo",
                  "title": "Instanced Grass Demo",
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
                    customButtons.add(CustomHudButton(id, label, x, y, sizeDp, colorHex, mask))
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
}
