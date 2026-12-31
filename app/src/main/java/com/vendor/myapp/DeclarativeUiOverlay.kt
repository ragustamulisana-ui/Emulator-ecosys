package com.vendor.myapp

import android.graphics.BitmapFactory
import android.util.LruCache
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.automirrored.rounded.VolumeOff
import androidx.compose.material.icons.automirrored.rounded.VolumeUp
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.Backpack
import androidx.compose.material.icons.rounded.Check
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Explore
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Menu
import androidx.compose.material.icons.rounded.Pause
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Remove
import androidx.compose.material.icons.rounded.Save
import androidx.compose.material.icons.rounded.Settings
import androidx.compose.material.icons.rounded.ShoppingBag
import androidx.compose.material.icons.rounded.TaskAlt
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.VerticalDivider
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.zIndex
import com.example.R
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject

@Immutable
data class DeclarativeNode(
    val id: String = "",
    val type: String = "box",
    val props: Map<String, Any?> = emptyMap(),
    val children: List<DeclarativeNode> = emptyList(),
)

private object DeclarativeImageCache {
    private val cache = object : LruCache<String, ImageBitmap>(48) {}

    fun get(path: String): ImageBitmap? = synchronized(cache) { cache.get(path) }

    fun put(path: String, bmp: ImageBitmap) {
        synchronized(cache) { cache.put(path, bmp) }
    }
}

internal fun parseDeclarativeNode(obj: JSONObject): DeclarativeNode {
    val type = obj.optString("type", "box").trim().lowercase().ifBlank { "box" }
    val id = obj.optString("id", "").trim()
    val props = linkedMapOf<String, Any?>()

    obj.optJSONObject("style")?.let { styleObj ->
        collectJsonMap(styleObj, props)
    }

    val keys = obj.keys()
    while (keys.hasNext()) {
        val k = keys.next()
        if (k == "type" || k == "id" || k == "children" || k == "style") continue
        props[k] = unwrapJsonValue(obj.opt(k))
    }

    val children = mutableListOf<DeclarativeNode>()
    obj.optJSONArray("children")?.let { arr ->
        for (i in 0 until arr.length()) {
            val childObj = arr.optJSONObject(i) ?: continue
            children.add(parseDeclarativeNode(childObj))
        }
    }
    return DeclarativeNode(id = id, type = type, props = props, children = children)
}

internal fun patchDeclarativeNode(
    node: DeclarativeNode,
    targetId: String,
    patchProps: JSONObject,
): DeclarativeNode {
    if (node.id == targetId && targetId.isNotBlank()) {
        val merged = node.props.toMutableMap()
        patchProps.optJSONObject("style")?.let { styleObj ->
            collectJsonMap(styleObj, merged)
        }
        val keys = patchProps.keys()
        while (keys.hasNext()) {
            val k = keys.next()
            if (k == "children" || k == "style" || k == "id") continue
            merged[k] = unwrapJsonValue(patchProps.opt(k))
        }
        val updatedChildren = if (patchProps.has("children")) {
            val arr = patchProps.optJSONArray("children")
            val list = mutableListOf<DeclarativeNode>()
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    arr.optJSONObject(i)?.let { list.add(parseDeclarativeNode(it)) }
                }
            }
            list
        } else {
            node.children
        }
        val newType = (merged.remove("type") as? String)?.trim()?.lowercase()?.ifBlank { node.type } ?: node.type
        return node.copy(type = newType, props = merged, children = updatedChildren)
    }

    if (node.children.isEmpty()) return node
    var changed = false
    val newChildren = node.children.map { child ->
        val patched = patchDeclarativeNode(child, targetId, patchProps)
        if (patched !== child) changed = true
        patched
    }
    return if (changed) node.copy(children = newChildren) else node
}

internal fun removeDeclarativeNode(node: DeclarativeNode, targetId: String): DeclarativeNode? {
    if (node.id == targetId && targetId.isNotBlank()) return null
    if (node.children.isEmpty()) return node
    var changed = false
    val nextChildren = mutableListOf<DeclarativeNode>()
    for (child in node.children) {
        val kept = removeDeclarativeNode(child, targetId)
        if (kept !== child) changed = true
        if (kept != null) nextChildren.add(kept)
    }
    return if (changed) node.copy(children = nextChildren) else node
}

private fun collectJsonMap(src: JSONObject, dst: MutableMap<String, Any?>) {
    val keys = src.keys()
    while (keys.hasNext()) {
        val k = keys.next()
        dst[k] = unwrapJsonValue(src.opt(k))
    }
}

private fun unwrapJsonValue(v: Any?): Any? = when (v) {
    null, JSONObject.NULL -> null
    is JSONObject -> linkedMapOf<String, Any?>().also { collectJsonMap(v, it) }
    is JSONArray -> List(v.length()) { idx -> unwrapJsonValue(v.opt(idx)) }
    else -> v
}

@Composable
fun DeclarativeUiOverlay(
    root: DeclarativeNode,
    bridge: EngineBridge,
    onEvent: (id: String, event: String, value: String) -> Unit,
    modifier: Modifier = Modifier,
) {
    val useSafeArea = root.boolProp("safe_area", true)
    Box(
        modifier = modifier
            .fillMaxSize()
            .then(if (useSafeArea) Modifier.windowInsetsPadding(WindowInsets.safeDrawing) else Modifier)
            .testTag("declarative_ui_root"),
    ) {
        RenderDeclarativeNode(
            node = root,
            bridge = bridge,
            onEvent = onEvent,
            boxScope = this,
            isRoot = true,
        )
    }
}

@Composable
private fun RenderDeclarativeNode(
    node: DeclarativeNode,
    bridge: EngineBridge,
    onEvent: (id: String, event: String, value: String) -> Unit,
    boxScope: BoxScope? = null,
    rowScope: RowScope? = null,
    colScope: ColumnScope? = null,
    isRoot: Boolean = false,
) {
    if (!node.boolProp("visible", true)) return

    var mod = buildBaseModifier(node, boxScope, rowScope, colScope)
    if (isRoot &&
        (node.type == "box" || node.type == "container" || node.type == "overlay" || node.type == "safe_area") &&
        !node.props.containsKey("width") &&
        !node.props.containsKey("height")
    ) {
        mod = mod.fillMaxSize()
    }

    when (node.type) {
        "box", "container", "overlay", "safe_area" -> {
            if (node.type == "safe_area" || node.boolProp("safe_area", false)) {
                mod = mod.windowInsetsPadding(WindowInsets.safeDrawing)
            }
            val onClickId = node.id.takeIf { it.isNotBlank() && node.boolProp("clickable", false) }
            if (onClickId != null) {
                mod = mod.clickable { onEvent(onClickId, "click", node.strProp("value")) }
            }
            val contentAlign = parseAlignment(node.strProp("align", "top_start"))
            Box(modifier = mod, contentAlignment = contentAlign) {
                val sorted = node.children.sortedBy { it.floatProp("z_index", 0f) }
                for (child in sorted) {
                    RenderDeclarativeNode(child, bridge, onEvent, boxScope = this)
                }
            }
        }

        "row" -> {
            val gap = node.floatProp("gap", 8f).dp
            val hAlign = parseHorizontalArrangement(node.strProp("align", ""), gap)
            val vAlign = parseVerticalAlignment(node.strProp("valign", "center"))
            Row(
                modifier = mod,
                horizontalArrangement = hAlign,
                verticalAlignment = vAlign,
            ) {
                for (child in node.children) {
                    RenderDeclarativeNode(child, bridge, onEvent, rowScope = this)
                }
            }
        }

        "column", "col" -> {
            val gap = node.floatProp("gap", 8f).dp
            val vArr = parseVerticalArrangement(node.strProp("valign", ""), gap)
            val hAlign = parseHorizontalAlignment(node.strProp("align", "start"))
            Column(
                modifier = mod,
                verticalArrangement = vArr,
                horizontalAlignment = hAlign,
            ) {
                for (child in node.children) {
                    RenderDeclarativeNode(child, bridge, onEvent, colScope = this)
                }
            }
        }

        "scroll" -> {
            val isHorizontal = node.strProp("direction", "vertical").equals("horizontal", ignoreCase = true)
            val gap = node.floatProp("gap", 8f).dp
            if (isHorizontal) {
                Row(
                    modifier = mod.horizontalScroll(rememberScrollState()),
                    horizontalArrangement = Arrangement.spacedBy(gap),
                    verticalAlignment = parseVerticalAlignment(node.strProp("valign", "center")),
                ) {
                    for (child in node.children) {
                        RenderDeclarativeNode(child, bridge, onEvent, rowScope = this)
                    }
                }
            } else {
                Column(
                    modifier = mod.verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(gap),
                    horizontalAlignment = parseHorizontalAlignment(node.strProp("align", "start")),
                ) {
                    for (child in node.children) {
                        RenderDeclarativeNode(child, bridge, onEvent, colScope = this)
                    }
                }
            }
        }

        "card" -> {
            val radius = node.floatProp("radius", 16f).dp
            val bg = parseHexColor(node.strProp("bg")) ?: Color(0xFF0E1822).copy(alpha = 0.94f)
            val borderCol = parseHexColor(node.strProp("border_color")) ?: Color(0xFF284157)
            val borderW = node.floatProp("border_width", 1f).dp
            val pad = node.floatProp("padding", 14f).dp
            val gap = node.floatProp("gap", 8f).dp
            val cardMod = applySizingAndMargin(node, Modifier, boxScope, rowScope, colScope)
                .then(if (node.id.isNotBlank()) Modifier.testTag("decl_ui_${node.id}") else Modifier)
            Surface(
                shape = RoundedCornerShape(radius),
                color = bg,
                tonalElevation = 4.dp,
                shadowElevation = 6.dp,
                modifier = cardMod.then(
                    if (borderW > 0.dp) Modifier.border(borderW, borderCol, RoundedCornerShape(radius)) else Modifier
                ),
            ) {
                Column(
                    modifier = Modifier.padding(pad),
                    verticalArrangement = Arrangement.spacedBy(gap),
                    horizontalAlignment = parseHorizontalAlignment(node.strProp("align", "start")),
                ) {
                    for (child in node.children) {
                        RenderDeclarativeNode(child, bridge, onEvent, colScope = this)
                    }
                }
            }
        }

        "modal" -> {
            val dismissable = node.boolProp("dismissable", true)
            val modalId = node.id.ifBlank { "modal" }
            val scrimAlpha = node.floatProp("scrim_alpha", 0.62f).coerceIn(0f, 0.95f)
            val radius = node.floatProp("radius", 20f).dp
            val bg = parseHexColor(node.strProp("bg")) ?: Color(0xFF0C151F)
            val borderCol = parseHexColor(node.strProp("border_color")) ?: Color(0xFF2F4C66)
            val title = node.strProp("title")
            val gap = node.floatProp("gap", 10f).dp

            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .zIndex(node.floatProp("z_index", 50f))
                    .background(Color.Black.copy(alpha = scrimAlpha))
                    .clickable(
                        interactionSource = remember { MutableInteractionSource() },
                        indication = null,
                    ) {
                        if (dismissable) onEvent(modalId, "close", "")
                    }
                    .padding(start = 18.dp, top = 56.dp, end = 18.dp, bottom = 10.dp),
                contentAlignment = Alignment.Center,
            ) {
                Surface(
                    shape = RoundedCornerShape(radius),
                    color = bg,
                    tonalElevation = 8.dp,
                    shadowElevation = 14.dp,
                    modifier = Modifier
                        .widthIn(max = 560.dp)
                        .fillMaxWidth(node.floatProp("width_fraction", 0.92f).coerceIn(0.4f, 1f))
                        .border(1.2.dp, borderCol, RoundedCornerShape(radius))
                        .clickable(
                            interactionSource = remember { MutableInteractionSource() },
                            indication = null,
                        ) {}
                        .testTag("decl_ui_$modalId"),
                ) {
                    Column(
                        modifier = Modifier.padding(node.floatProp("padding", 16f).dp),
                        verticalArrangement = Arrangement.spacedBy(gap),
                    ) {
                        if (title.isNotBlank() || dismissable) {
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.SpaceBetween,
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                Text(
                                    text = title,
                                    color = Color(0xFFF1F5F9),
                                    fontSize = 17.sp,
                                    fontWeight = FontWeight.Bold,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                    modifier = Modifier.weight(1f),
                                )
                                if (dismissable) {
                                    IconButton(
                                        onClick = { onEvent(modalId, "close", "") },
                                        modifier = Modifier.testTag("decl_ui_${modalId}_close"),
                                    ) {
                                        Icon(
                                            imageVector = Icons.Rounded.Close,
                                            contentDescription = stringResource(R.string.cd_close_dialog),
                                            tint = Color(0xFF94A3B8),
                                            modifier = Modifier.size(20.dp),
                                        )
                                    }
                                }
                            }
                        }
                        for (child in node.children) {
                            RenderDeclarativeNode(child, bridge, onEvent, colScope = this)
                        }
                    }
                }
            }
        }

        "text" -> {
            val text = node.strProp("text")
            val fontSize = node.floatProp("size", node.floatProp("font_size", 14f)).sp
            val color = parseHexColor(node.strProp("color")) ?: Color(0xFFF1F5F9)
            val bold = node.boolProp("bold", false) ||
                node.strProp("weight").equals("bold", ignoreCase = true)
            val fontFamily = when (node.strProp("font").lowercase()) {
                "mono", "monospace" -> FontFamily.Monospace
                "serif" -> FontFamily.Serif
                else -> FontFamily.SansSerif
            }
            val textAlign = when (node.strProp("align").lowercase()) {
                "center" -> TextAlign.Center
                "right", "end" -> TextAlign.End
                else -> TextAlign.Start
            }
            val maxLines = node.intProp("max_lines", Int.MAX_VALUE).coerceAtLeast(1)
            Text(
                text = text,
                color = color,
                fontSize = fontSize,
                fontWeight = if (bold) FontWeight.Bold else FontWeight.Normal,
                fontFamily = fontFamily,
                textAlign = textAlign,
                maxLines = maxLines,
                overflow = TextOverflow.Ellipsis,
                modifier = mod,
            )
        }

        "image" -> {
            val path = node.strProp("path", node.strProp("src"))
            var bitmap by remember(path) { mutableStateOf(DeclarativeImageCache.get(path)) }
            LaunchedEffect(path) {
                if (path.isNotBlank() && DeclarativeImageCache.get(path) == null) {
                    val decoded = withContext(Dispatchers.IO) {
                        val bytes = bridge.readRomAsset(path)
                        if (bytes != null && bytes.isNotEmpty()) {
                            BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.asImageBitmap()
                        } else null
                    }
                    if (decoded != null) {
                        DeclarativeImageCache.put(path, decoded)
                        bitmap = decoded
                    }
                }
            }
            val tint = parseHexColor(node.strProp("tint"))
            val scale = when (node.strProp("crop", node.strProp("content_scale", "fit")).lowercase()) {
                "crop", "cover" -> ContentScale.Crop
                "fill" -> ContentScale.FillBounds
                else -> ContentScale.Fit
            }
            val bmp = bitmap
            if (bmp != null) {
                Image(
                    bitmap = bmp,
                    contentDescription = node.strProp("alt", path.substringAfterLast('/')),
                    contentScale = scale,
                    colorFilter = tint?.let { ColorFilter.tint(it) },
                    modifier = mod,
                )
            } else {
                Box(
                    modifier = mod.background(Color(0xFF162433)),
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(
                        imageVector = Icons.Rounded.Info,
                        contentDescription = null,
                        tint = Color(0xFF64748B),
                        modifier = Modifier.size(18.dp),
                    )
                }
            }
        }

        "progress" -> {
            val value = node.floatProp("value", 0f)
            val max = node.floatProp("max", 100f).coerceAtLeast(0.001f)
            val fraction = (value / max).coerceIn(0f, 1f)
            val fillCol = parseHexColor(node.strProp("color")) ?: Color(0xFF34D399)
            val trackCol = parseHexColor(node.strProp("track", node.strProp("track_color"))) ?: Color(0xFF1E293B)
            val barH = node.floatProp("bar_height", 8f).dp
            val label = node.strProp("label")
            Column(modifier = mod, verticalArrangement = Arrangement.spacedBy(4.dp)) {
                if (label.isNotBlank()) {
                    Text(
                        text = label,
                        color = Color(0xFFCBD5E1),
                        fontSize = 11.sp,
                        fontWeight = FontWeight.Medium,
                    )
                }
                LinearProgressIndicator(
                    progress = { fraction },
                    color = fillCol,
                    trackColor = trackCol,
                    modifier = Modifier
                        .fillMaxWidth()
                        .height(barH)
                        .clip(RoundedCornerShape(999.dp)),
                )
            }
        }

        "divider" -> {
            val col = parseHexColor(node.strProp("color")) ?: Color(0xFF263B4D)
            val thick = node.floatProp("thickness", 1f).dp
            if (node.boolProp("vertical", false)) {
                VerticalDivider(modifier = mod, thickness = thick, color = col)
            } else {
                HorizontalDivider(modifier = mod, thickness = thick, color = col)
            }
        }

        "spacer" -> {
            Spacer(modifier = mod)
        }

        "badge" -> {
            val text = node.strProp("text")
            val bg = parseHexColor(node.strProp("bg")) ?: Color(0xFF132E27)
            val fg = parseHexColor(node.strProp("color")) ?: Color(0xFF34D399)
            val borderCol = parseHexColor(node.strProp("border_color")) ?: fg.copy(alpha = 0.45f)
            Surface(
                shape = RoundedCornerShape(999.dp),
                color = bg,
                modifier = applySizingAndMargin(node, Modifier, boxScope, rowScope, colScope)
                    .border(1.dp, borderCol, RoundedCornerShape(999.dp))
                    .then(if (node.id.isNotBlank()) Modifier.testTag("decl_ui_${node.id}") else Modifier),
            ) {
                Text(
                    text = text,
                    color = fg,
                    fontSize = node.floatProp("size", 11f).sp,
                    fontWeight = FontWeight.Bold,
                    modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp),
                )
            }
        }

        "button" -> {
            val btnId = node.id.ifBlank { "button" }
            val label = node.strProp("text", node.strProp("label", btnId))
            val enabled = node.boolProp("enabled", true)
            val variant = node.strProp("variant", "filled").lowercase()
            val bg = parseHexColor(node.strProp("bg")) ?: Color(0xFF10B981)
            val fg = parseHexColor(node.strProp("color")) ?: if (variant == "filled") Color(0xFF052E16) else Color(0xFFF1F5F9)
            val radius = node.floatProp("radius", 12f).dp
            val valuePayload = node.strProp("value", label)
            val btnMod = applySizingAndMargin(node, Modifier, boxScope, rowScope, colScope)
                .heightIn(min = 48.dp)
                .testTag("decl_ui_$btnId")
            val iconVec = lookupMaterialIcon(node.strProp("icon"))

            when (variant) {
                "outlined" -> OutlinedButton(
                    onClick = { onEvent(btnId, "click", valuePayload) },
                    enabled = enabled,
                    shape = RoundedCornerShape(radius),
                    contentPadding = PaddingValues(horizontal = 16.dp, vertical = 10.dp),
                    modifier = btnMod,
                ) {
                    if (iconVec != null) {
                        Icon(iconVec, contentDescription = null, tint = fg, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(6.dp))
                    }
                    Text(label, color = fg, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                "tonal" -> FilledTonalButton(
                    onClick = { onEvent(btnId, "click", valuePayload) },
                    enabled = enabled,
                    shape = RoundedCornerShape(radius),
                    colors = ButtonDefaults.filledTonalButtonColors(containerColor = bg, contentColor = fg),
                    contentPadding = PaddingValues(horizontal = 16.dp, vertical = 10.dp),
                    modifier = btnMod,
                ) {
                    if (iconVec != null) {
                        Icon(iconVec, contentDescription = null, tint = fg, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(6.dp))
                    }
                    Text(label, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                else -> Button(
                    onClick = { onEvent(btnId, "click", valuePayload) },
                    enabled = enabled,
                    shape = RoundedCornerShape(radius),
                    colors = ButtonDefaults.buttonColors(containerColor = bg, contentColor = fg),
                    contentPadding = PaddingValues(horizontal = 16.dp, vertical = 10.dp),
                    modifier = btnMod,
                ) {
                    if (iconVec != null) {
                        Icon(iconVec, contentDescription = null, tint = fg, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(6.dp))
                    }
                    Text(label, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
        }

        "icon_button" -> {
            val btnId = node.id.ifBlank { "icon_btn" }
            val iconName = node.strProp("icon", "info")
            val iconVec = lookupMaterialIcon(iconName) ?: Icons.Rounded.Info
            val tint = parseHexColor(node.strProp("color")) ?: Color.White
            val bg = parseHexColor(node.strProp("bg")) ?: Color(0xFF132230).copy(alpha = 0.85f)
            val radius = node.floatProp("radius", 12f).dp
            val desc = node.strProp("alt", iconName)
            IconButton(
                onClick = { onEvent(btnId, "click", node.strProp("value", iconName)) },
                enabled = node.boolProp("enabled", true),
                modifier = applyMarginOnly(node)
                    .clip(RoundedCornerShape(radius))
                    .background(bg)
                    .testTag("decl_ui_$btnId"),
            ) {
                Icon(
                    imageVector = iconVec,
                    contentDescription = desc,
                    tint = tint,
                    modifier = Modifier.size(20.dp),
                )
            }
        }

        "toggle" -> {
            val tgId = node.id.ifBlank { "toggle" }
            val label = node.strProp("label", node.strProp("text"))
            var checked by remember(tgId, node.props["checked"], node.props["value"]) {
                mutableStateOf(node.boolProp("checked", node.boolProp("value", false)))
            }
            Row(
                modifier = applySizingAndMargin(node, Modifier, boxScope, rowScope, colScope)
                    .heightIn(min = 48.dp)
                    .clip(RoundedCornerShape(10.dp))
                    .clickable {
                        checked = !checked
                        onEvent(tgId, "toggle", if (checked) "true" else "false")
                    }
                    .padding(horizontal = 6.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween,
            ) {
                if (label.isNotBlank()) {
                    Text(
                        text = label,
                        color = parseHexColor(node.strProp("color")) ?: Color(0xFFE2E8F0),
                        fontSize = 14.sp,
                        fontWeight = FontWeight.Medium,
                        modifier = Modifier
                            .weight(1f, fill = false)
                            .padding(end = 12.dp),
                    )
                }
                Switch(
                    checked = checked,
                    onCheckedChange = { next ->
                        checked = next
                        onEvent(tgId, "toggle", if (next) "true" else "false")
                    },
                    colors = SwitchDefaults.colors(
                        checkedThumbColor = Color(0xFF052E16),
                        checkedTrackColor = Color(0xFF34D399),
                    ),
                    modifier = Modifier.testTag("decl_ui_$tgId"),
                )
            }
        }

        "slider" -> {
            val slId = node.id.ifBlank { "slider" }
            val minV = node.floatProp("min", 0f)
            val maxV = node.floatProp("max", 1f).coerceAtLeast(minV + 0.001f)
            val initV = node.floatProp("value", minV).coerceIn(minV, maxV)
            val label = node.strProp("label")
            var sliderVal by remember(slId, initV) { mutableFloatStateOf(initV) }
            val accent = parseHexColor(node.strProp("color")) ?: Color(0xFF38BDF8)

            Column(
                modifier = applySizingAndMargin(node, Modifier, boxScope, rowScope, colScope)
                    .padding(horizontal = 4.dp),
            ) {
                if (label.isNotBlank()) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                    ) {
                        Text(label, color = Color(0xFFE2E8F0), fontSize = 13.sp, fontWeight = FontWeight.Medium)
                        Text(
                            text = String.format("%.2f", sliderVal),
                            color = Color(0xFF94A3B8),
                            fontSize = 12.sp,
                            fontFamily = FontFamily.Monospace,
                        )
                    }
                }
                Slider(
                    value = sliderVal,
                    onValueChange = { next ->
                        sliderVal = next
                        onEvent(slId, "change", next.toString())
                    },
                    valueRange = minV..maxV,
                    colors = SliderDefaults.colors(thumbColor = accent, activeTrackColor = accent),
                    modifier = Modifier.testTag("decl_ui_$slId"),
                )
            }
        }

        "tab_bar" -> {
            val tbId = node.id.ifBlank { "tab_bar" }
            val tabs = (node.props["tabs"] as? List<*>) ?: emptyList<Any?>()
            val selectedStr = node.strProp("selected", node.strProp("active", "1"))
            val selectedIdx = selectedStr.toIntOrNull()
            val activeBg = parseHexColor(node.strProp("active_bg")) ?: Color(0xFF10B981)
            val activeFg = parseHexColor(node.strProp("active_color")) ?: Color(0xFF052E16)

            Row(
                modifier = applySizingAndMargin(node, Modifier, boxScope, rowScope, colScope)
                    .horizontalScroll(rememberScrollState()),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                tabs.forEachIndexed { idx, rawTab ->
                    val map = rawTab as? Map<*, *>
                    val tabId = map?.get("id")?.toString() ?: (idx + 1).toString()
                    val tabLabel = map?.get("label")?.toString()
                        ?: map?.get("text")?.toString()
                        ?: rawTab?.toString()
                        ?: "Tab ${idx + 1}"
                    val isSel = (selectedStr == tabId) || (selectedIdx != null && selectedIdx == idx + 1)
                    Surface(
                        shape = RoundedCornerShape(999.dp),
                        color = if (isSel) activeBg else Color(0xFF132230),
                        modifier = Modifier
                            .heightIn(min = 48.dp)
                            .clip(RoundedCornerShape(999.dp))
                            .border(
                                1.dp,
                                if (isSel) activeBg else Color(0xFF284157),
                                RoundedCornerShape(999.dp),
                            )
                            .clickable { onEvent(tbId, "change", tabId) }
                            .testTag("decl_ui_${tbId}_$tabId"),
                    ) {
                        Box(
                            modifier = Modifier.padding(horizontal = 16.dp, vertical = 12.dp),
                            contentAlignment = Alignment.Center,
                        ) {
                            Text(
                                text = tabLabel,
                                color = if (isSel) activeFg else Color(0xFFCBD5E1),
                                fontSize = 13.sp,
                                fontWeight = if (isSel) FontWeight.Bold else FontWeight.Medium,
                            )
                        }
                    }
                }
            }
        }

        "grid_list" -> {
            val gridId = node.id.ifBlank { "grid_list" }
            val cols = node.intProp("columns", 3).coerceIn(1, 8)
            val gap = node.floatProp("gap", 8f).dp
            val items = (node.props["items"] as? List<*>) ?: emptyList<Any?>()
            val rows = items.chunked(cols)
            Column(
                modifier = mod,
                verticalArrangement = Arrangement.spacedBy(gap),
            ) {
                for (rowItems in rows) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.spacedBy(gap),
                    ) {
                        for (cIdx in 0 until cols) {
                            val rawItem = rowItems.getOrNull(cIdx) as? Map<*, *>
                            if (rawItem == null) {
                                Spacer(Modifier.weight(1f))
                            } else {
                                val itemId = rawItem["id"]?.toString().orEmpty().ifBlank { "$gridId#$cIdx" }
                                val title = rawItem["title"]?.toString()
                                    ?: rawItem["label"]?.toString()
                                    ?: rawItem["name"]?.toString()
                                    ?: itemId
                                val badge = rawItem["badge"]?.toString() ?: rawItem["count"]?.toString()
                                val selected = rawItem["selected"] as? Boolean ?: false
                                val bg = parseHexColor(rawItem["bg"]?.toString()) ?: Color(0xFF132230)
                                val borderCol = if (selected) Color(0xFF34D399) else Color(0xFF284157)
                                Surface(
                                    shape = RoundedCornerShape(12.dp),
                                    color = bg,
                                    modifier = Modifier
                                        .weight(1f)
                                        .heightIn(min = 56.dp)
                                        .clip(RoundedCornerShape(12.dp))
                                        .border(if (selected) 1.6.dp else 1.dp, borderCol, RoundedCornerShape(12.dp))
                                        .clickable { onEvent(gridId, "click", itemId) }
                                        .testTag("decl_ui_${gridId}_$itemId"),
                                ) {
                                    Column(
                                        modifier = Modifier.padding(10.dp),
                                        verticalArrangement = Arrangement.spacedBy(4.dp),
                                    ) {
                                        Row(
                                            modifier = Modifier.fillMaxWidth(),
                                            horizontalArrangement = Arrangement.SpaceBetween,
                                            verticalAlignment = Alignment.CenterVertically,
                                        ) {
                                            Text(
                                                text = title,
                                                color = Color(0xFFF1F5F9),
                                                fontSize = 12.sp,
                                                fontWeight = FontWeight.SemiBold,
                                                maxLines = 1,
                                                overflow = TextOverflow.Ellipsis,
                                                modifier = Modifier.weight(1f),
                                            )
                                            if (!badge.isNullOrBlank()) {
                                                Text(
                                                    text = badge,
                                                    color = Color(0xFF34D399),
                                                    fontSize = 11.sp,
                                                    fontWeight = FontWeight.Bold,
                                                    fontFamily = FontFamily.Monospace,
                                                )
                                            }
                                        }
                                        val sub = rawItem["subtitle"]?.toString()
                                        if (!sub.isNullOrBlank()) {
                                            Text(
                                                text = sub,
                                                color = Color(0xFF94A3B8),
                                                fontSize = 10.sp,
                                                maxLines = 1,
                                                overflow = TextOverflow.Ellipsis,
                                            )
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        "input_text" -> {
            val inId = node.id.ifBlank { "input_text" }
            val placeholder = node.strProp("placeholder", node.strProp("hint"))
            val label = node.strProp("label")
            val initText = node.strProp("value")
            var textVal by remember(inId, initText) { mutableStateOf(initText) }
            OutlinedTextField(
                value = textVal,
                onValueChange = { next ->
                    textVal = next
                    onEvent(inId, "change", next)
                },
                singleLine = node.boolProp("single_line", true),
                label = if (label.isNotBlank()) ({ Text(label) }) else null,
                placeholder = if (placeholder.isNotBlank()) ({ Text(placeholder, color = Color(0xFF64748B)) }) else null,
                keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done),
                keyboardActions = KeyboardActions(onDone = { onEvent(inId, "submit", textVal) }),
                colors = OutlinedTextFieldDefaults.colors(
                    focusedTextColor = Color.White,
                    unfocusedTextColor = Color(0xFFE2E8F0),
                    focusedBorderColor = Color(0xFF38BDF8),
                    unfocusedBorderColor = Color(0xFF334E68),
                ),
                modifier = applySizingAndMargin(node, Modifier, boxScope, rowScope, colScope)
                    .testTag("decl_ui_$inId"),
            )
        }
    }
}

private fun buildBaseModifier(
    node: DeclarativeNode,
    boxScope: BoxScope?,
    rowScope: RowScope?,
    colScope: ColumnScope?,
): Modifier {
    var m = applySizingAndMargin(node, Modifier, boxScope, rowScope, colScope)
    val radius = node.floatProp("radius", 0f)
    val shape = RoundedCornerShape(radius.dp)
    if (radius > 0f) m = m.clip(shape)

    val bg = parseHexColor(node.strProp("bg"))
    if (bg != null) m = m.background(bg, shape)

    val borderCol = parseHexColor(node.strProp("border_color"))
    val borderW = node.floatProp("border_width", if (borderCol != null) 1f else 0f)
    if (borderCol != null && borderW > 0f) {
        m = m.border(borderW.dp, borderCol, shape)
    }

    val pad = node.floatProp("padding", 0f)
    val padH = node.floatProp("padding_h", pad)
    val padV = node.floatProp("padding_v", pad)
    if (padH > 0f || padV > 0f) {
        m = m.padding(horizontal = padH.dp, vertical = padV.dp)
    }

    val alphaVal = node.floatProp("alpha", 1f)
    if (alphaVal < 0.999f) {
        m = m.alpha(alphaVal.coerceIn(0f, 1f))
    }

    val z = node.floatProp("z_index", 0f)
    if (z != 0f) m = m.zIndex(z)

    if (node.id.isNotBlank()) m = m.testTag("decl_ui_${node.id}")
    return m
}

private fun applyMarginOnly(node: DeclarativeNode): Modifier {
    val margin = node.floatProp("margin", 0f)
    val mh = node.floatProp("margin_h", margin)
    val mv = node.floatProp("margin_v", margin)
    val start = node.floatProp("margin_start", node.floatProp("margin_left", mh))
    val end = node.floatProp("margin_end", node.floatProp("margin_right", mh))
    val top = node.floatProp("margin_top", mv)
    val bottom = node.floatProp("margin_bottom", mv)
    return if (start > 0f || end > 0f || top > 0f || bottom > 0f) {
        Modifier.padding(start = start.dp, top = top.dp, end = end.dp, bottom = bottom.dp)
    } else Modifier
}

private fun applySizingAndMargin(
    node: DeclarativeNode,
    base: Modifier,
    boxScope: BoxScope?,
    rowScope: RowScope?,
    colScope: ColumnScope?,
): Modifier {
    var m = base
    if (boxScope != null && node.props.containsKey("align")) {
        with(boxScope) {
            m = m.align(parseAlignment(node.strProp("align", "top_start")))
        }
    }
    val wWeight = node.floatProp("weight", 0f)
    if (wWeight > 0f) {
        if (rowScope != null) with(rowScope) { m = m.weight(wWeight) }
        if (colScope != null) with(colScope) { m = m.weight(wWeight) }
    }

    m = m.then(applyMarginOnly(node))

    when (val wRaw = node.props["width"]) {
        is String -> if (wRaw.equals("fill", true) || wRaw.equals("match", true)) m = m.fillMaxWidth()
        is Number -> {
            val f = wRaw.toFloat()
            m = if (f < 0f) m.fillMaxWidth() else m.width(f.dp)
        }
    }
    when (val hRaw = node.props["height"]) {
        is String -> if (hRaw.equals("fill", true) || hRaw.equals("match", true)) m = m.fillMaxHeight()
        is Number -> {
            val f = hRaw.toFloat()
            m = if (f < 0f) m.fillMaxHeight() else m.height(f.dp)
        }
    }
    val maxW = node.floatProp("max_width", 0f)
    if (maxW > 0f) m = m.widthIn(max = maxW.dp)
    return m
}

private fun parseAlignment(raw: String): Alignment = when (raw.lowercase()) {
    "center" -> Alignment.Center
    "top_center" -> Alignment.TopCenter
    "top_end", "top_right" -> Alignment.TopEnd
    "center_start", "center_left" -> Alignment.CenterStart
    "center_end", "center_right" -> Alignment.CenterEnd
    "bottom_start", "bottom_left" -> Alignment.BottomStart
    "bottom_center" -> Alignment.BottomCenter
    "bottom_end", "bottom_right" -> Alignment.BottomEnd
    else -> Alignment.TopStart
}

private fun parseHorizontalArrangement(align: String, gap: androidx.compose.ui.unit.Dp): Arrangement.Horizontal =
    when (align.lowercase()) {
        "space_between" -> Arrangement.SpaceBetween
        "space_around" -> Arrangement.SpaceAround
        "space_evenly" -> Arrangement.SpaceEvenly
        "center" -> Arrangement.spacedBy(gap, Alignment.CenterHorizontally)
        "end", "right" -> Arrangement.spacedBy(gap, Alignment.End)
        else -> Arrangement.spacedBy(gap, Alignment.Start)
    }

private fun parseVerticalArrangement(align: String, gap: androidx.compose.ui.unit.Dp): Arrangement.Vertical =
    when (align.lowercase()) {
        "space_between" -> Arrangement.SpaceBetween
        "space_around" -> Arrangement.SpaceAround
        "center" -> Arrangement.spacedBy(gap, Alignment.CenterVertically)
        "bottom", "end" -> Arrangement.spacedBy(gap, Alignment.Bottom)
        else -> Arrangement.spacedBy(gap, Alignment.Top)
    }

private fun parseHorizontalAlignment(align: String): Alignment.Horizontal = when (align.lowercase()) {
    "center" -> Alignment.CenterHorizontally
    "end", "right" -> Alignment.End
    else -> Alignment.Start
}

private fun parseVerticalAlignment(align: String): Alignment.Vertical = when (align.lowercase()) {
    "top" -> Alignment.Top
    "bottom" -> Alignment.Bottom
    else -> Alignment.CenterVertically
}

private fun parseHexColor(raw: String?): Color? {
    val s = raw?.trim().orEmpty()
    if (s.isEmpty() || !s.startsWith("#")) return null
    val hex = s.removePrefix("#")
    val parsed = hex.toLongOrNull(16) ?: return null
    return when (hex.length) {
        6 -> Color(0xFF000000L or parsed)
        8 -> Color(parsed)
        else -> null
    }
}

private fun lookupMaterialIcon(name: String): ImageVector? = when (name.trim().lowercase()) {
    "close" -> Icons.Rounded.Close
    "settings", "gear" -> Icons.Rounded.Settings
    "bag", "inventory", "backpack" -> Icons.Rounded.Backpack
    "shop", "store" -> Icons.Rounded.ShoppingBag
    "map", "explore" -> Icons.Rounded.Explore
    "quest", "task" -> Icons.Rounded.TaskAlt
    "save" -> Icons.Rounded.Save
    "reload", "refresh" -> Icons.Rounded.Refresh
    "play" -> Icons.Rounded.PlayArrow
    "pause" -> Icons.Rounded.Pause
    "sound", "volume" -> Icons.AutoMirrored.Rounded.VolumeUp
    "mute" -> Icons.AutoMirrored.Rounded.VolumeOff
    "add", "plus" -> Icons.Rounded.Add
    "remove", "minus" -> Icons.Rounded.Remove
    "check", "ok" -> Icons.Rounded.Check
    "back" -> Icons.AutoMirrored.Rounded.ArrowBack
    "menu" -> Icons.Rounded.Menu
    "info" -> Icons.Rounded.Info
    else -> null
}

private fun DeclarativeNode.strProp(key: String, default: String = ""): String =
    props[key]?.toString()?.takeIf { it != "null" } ?: default

private fun DeclarativeNode.floatProp(key: String, default: Float): Float = when (val v = props[key]) {
    is Number -> v.toFloat()
    is String -> v.toFloatOrNull() ?: default
    else -> default
}

private fun DeclarativeNode.intProp(key: String, default: Int): Int = when (val v = props[key]) {
    is Number -> v.toInt()
    is String -> v.toIntOrNull() ?: default
    else -> default
}

private fun DeclarativeNode.boolProp(key: String, default: Boolean): Boolean = when (val v = props[key]) {
    is Boolean -> v
    is Number -> v.toInt() != 0
    is String -> v.equals("true", ignoreCase = true) || v == "1"
    else -> default
}
