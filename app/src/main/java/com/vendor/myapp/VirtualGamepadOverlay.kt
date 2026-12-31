package com.vendor.myapp

import android.view.MotionEvent
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.KeyboardArrowLeft
import androidx.compose.material.icons.automirrored.rounded.KeyboardArrowRight
import androidx.compose.material.icons.rounded.KeyboardArrowDown
import androidx.compose.material.icons.rounded.KeyboardArrowUp
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.PointerId
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.pointerInteropFilter
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.example.R
import kotlin.math.hypot
import kotlin.math.roundToInt

/**
 * Virtual HUD & Gamepad overlay dynamically configured from `rom.json` `controls` object.
 * Supports D-Pad, live virtual Analog Joystick, Face Buttons, Start/Select, AND free-positioned
 * `custom_buttons` (normalized 0..1 X/Y) for any 2D/3D game genre.
 */
@Composable
fun VirtualGamepadOverlay(
    layout: VirtualControlsLayout,
    onButtonChanged: (mask: Int, pressed: Boolean) -> Unit,
    onAxisChanged: (lx: Float, ly: Float) -> Unit = { _, _ -> },
    onRightAxisChanged: (rx: Float, ry: Float) -> Unit = { _, _ -> },
    modifier: Modifier = Modifier,
) {
    BoxWithConstraints(
        modifier = modifier
            .fillMaxSize()
            .windowInsetsPadding(WindowInsets.safeDrawing)
            .padding(horizontal = 16.dp, vertical = 10.dp)
            .alpha(layout.opacity)
    ) {
        val compactHeight = maxHeight < 330.dp
        val compactWidth = maxWidth < 560.dp

        val dpadSize: Dp = if (compactHeight || compactWidth) 48.dp else 54.dp
        val faceSize: Dp = if (compactHeight || compactWidth) 48.dp else 56.dp
        val hGap: Dp = if (compactWidth) 36.dp else 44.dp
        val pillWidth: Dp = if (compactWidth) 68.dp else 84.dp
        val pillGap: Dp = if (compactWidth) 10.dp else 18.dp
        val defaultStickSize: Dp = if (compactHeight || compactWidth) 108.dp else 128.dp

        val density = LocalDensity.current
        val boxW = maxWidth
        val boxH = maxHeight

        val leftStickSlot = layout.layoutSlots["left_stick"]
        val rightStickSlot = layout.layoutSlots["right_stick"]

        // Left side: Virtual Analog Joystick OR D-Pad
        if (layout.showAnalogStick && (leftStickSlot?.visible != false)) {
            val lSize = leftStickSlot?.sizeDp?.coerceIn(72f, 180f)?.dp ?: defaultStickSize
            if (leftStickSlot?.x != null && leftStickSlot.y != null) {
                val xPx = with(density) { (boxW * leftStickSlot.x - lSize / 2).toPx().roundToInt().coerceAtLeast(0) }
                val yPx = with(density) { (boxH * leftStickSlot.y - lSize / 2).toPx().roundToInt().coerceAtLeast(0) }
                Box(modifier = Modifier.offset { IntOffset(xPx, yPx) }) {
                    VirtualAnalogStick(
                        size = lSize,
                        accent = Color(0xFF2EE6A6),
                        tag = "virtual_analog_stick",
                        contentDesc = "Left analog stick",
                        trackpadMode = false,
                        onAxisChanged = onAxisChanged,
                    )
                }
            } else {
                VirtualAnalogStick(
                    size = lSize,
                    accent = Color(0xFF2EE6A6),
                    tag = "virtual_analog_stick",
                    contentDesc = "Left analog stick",
                    trackpadMode = false,
                    onAxisChanged = onAxisChanged,
                    modifier = Modifier
                        .align(Alignment.BottomStart)
                        .padding(bottom = 8.dp),
                )
            }
        } else if (layout.showDpad && (layout.layoutSlots["dpad"]?.visible != false)) {
            Column(
                modifier = Modifier.align(Alignment.BottomStart),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) {
                GamepadIconButton(
                    icon = Icons.Rounded.KeyboardArrowUp,
                    contentDesc = stringResource(R.string.cd_dpad_up),
                    tag = "pad_up",
                    buttonSize = dpadSize,
                    onPressedChange = { onButtonChanged(GameButtonMask.UP, it) },
                )
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(hGap),
                ) {
                    GamepadIconButton(
                        icon = Icons.AutoMirrored.Rounded.KeyboardArrowLeft,
                        contentDesc = stringResource(R.string.cd_dpad_left),
                        tag = "pad_left",
                        buttonSize = dpadSize,
                        onPressedChange = { onButtonChanged(GameButtonMask.LEFT, it) },
                    )
                    GamepadIconButton(
                        icon = Icons.AutoMirrored.Rounded.KeyboardArrowRight,
                        contentDesc = stringResource(R.string.cd_dpad_right),
                        tag = "pad_right",
                        buttonSize = dpadSize,
                        onPressedChange = { onButtonChanged(GameButtonMask.RIGHT, it) },
                    )
                }
                GamepadIconButton(
                    icon = Icons.Rounded.KeyboardArrowDown,
                    contentDesc = stringResource(R.string.cd_dpad_down),
                    tag = "pad_down",
                    buttonSize = dpadSize,
                    onPressedChange = { onButtonChanged(GameButtonMask.DOWN, it) },
                )
            }
        }

        // Optional Right Stick (Analog or Trackpad camera mode)
        if (layout.showRightStick && (rightStickSlot?.visible != false)) {
            val rSize = (rightStickSlot?.sizeDp ?: layout.rightStickSizeDp).coerceIn(72f, 180f).dp
            val isTrackpad = layout.rightStickMode == "trackpad"
            val rxNorm = rightStickSlot?.x ?: layout.rightStickX
            val ryNorm = rightStickSlot?.y ?: layout.rightStickY
            if (rxNorm != null && ryNorm != null) {
                val xPx = with(density) { (boxW * rxNorm - rSize / 2).toPx().roundToInt().coerceAtLeast(0) }
                val yPx = with(density) { (boxH * ryNorm - rSize / 2).toPx().roundToInt().coerceAtLeast(0) }
                Box(modifier = Modifier.offset { IntOffset(xPx, yPx) }) {
                    VirtualAnalogStick(
                        size = rSize,
                        accent = Color(0xFF38BDF8),
                        tag = "virtual_right_stick",
                        contentDesc = "Right camera stick",
                        trackpadMode = isTrackpad,
                        onAxisChanged = onRightAxisChanged,
                    )
                }
            } else {
                VirtualAnalogStick(
                    size = rSize,
                    accent = Color(0xFF38BDF8),
                    tag = "virtual_right_stick",
                    contentDesc = "Right camera stick",
                    trackpadMode = isTrackpad,
                    onAxisChanged = onRightAxisChanged,
                    modifier = Modifier
                        .align(Alignment.BottomEnd)
                        .padding(
                            end = if (layout.showFaceButtons) 168.dp else 8.dp,
                            bottom = 10.dp,
                        ),
                )
            }
        }

        // Center bottom / custom-positioned START & SELECT
        val selectSlot = layout.layoutSlots["SELECT"]
        val startSlot = layout.layoutSlots["START"]
        val hasCustomStartSelect = (selectSlot?.x != null && selectSlot.y != null) ||
            (startSlot?.x != null && startSlot.y != null)

        if (layout.showStartSelect) {
            if (hasCustomStartSelect) {
                listOf(
                    Triple("SELECT", GameButtonMask.SELECT, stringResource(R.string.cd_btn_select)),
                    Triple("START", GameButtonMask.START, stringResource(R.string.cd_btn_start)),
                ).forEach { (key, mask, cd) ->
                    val slot = layout.layoutSlots[key]
                    if (slot?.visible != false) {
                        val lbl = slot?.label ?: layout.buttonLabels[key] ?: key
                        val w = (slot?.sizeDp ?: pillWidth.value).coerceAtLeast(48f).dp
                        val sx = slot?.x ?: if (key == "SELECT") 0.42f else 0.58f
                        val sy = slot?.y ?: 0.90f
                        val xPx = with(density) { (boxW * sx - w / 2).toPx().roundToInt().coerceAtLeast(0) }
                        val yPx = with(density) { (boxH * sy - 24.dp).toPx().roundToInt().coerceAtLeast(0) }
                        Box(modifier = Modifier.offset { IntOffset(xPx, yPx) }) {
                            PillPadButton(
                                label = lbl,
                                contentDesc = cd,
                                tag = "pad_${key.lowercase()}",
                                pillWidth = w,
                                onPressedChange = { onButtonChanged(mask, it) },
                            )
                        }
                    }
                }
            } else {
                Row(
                    modifier = Modifier
                        .align(Alignment.BottomCenter)
                        .padding(bottom = 4.dp),
                    horizontalArrangement = Arrangement.spacedBy(pillGap),
                ) {
                    if (selectSlot?.visible != false) {
                        PillPadButton(
                            label = selectSlot?.label ?: layout.buttonLabels["SELECT"] ?: "SELECT",
                            contentDesc = stringResource(R.string.cd_btn_select),
                            tag = "pad_select",
                            pillWidth = pillWidth,
                            onPressedChange = { onButtonChanged(GameButtonMask.SELECT, it) },
                        )
                    }
                    if (startSlot?.visible != false) {
                        PillPadButton(
                            label = startSlot?.label ?: layout.buttonLabels["START"] ?: "START",
                            contentDesc = stringResource(R.string.cd_btn_start),
                            tag = "pad_start",
                            pillWidth = pillWidth,
                            onPressedChange = { onButtonChanged(GameButtonMask.START, it) },
                        )
                    }
                }
            }
        }

        // Face buttons (diamond default OR individually positioned via controls.layout.{A,B,X,Y})
        val faceSpecs = listOf(
            FaceSpec("Y", GameButtonMask.Y, Color(0xFF38BDF8), stringResource(R.string.cd_btn_y)),
            FaceSpec("X", GameButtonMask.X, Color(0xFFFBBF24), stringResource(R.string.cd_btn_x)),
            FaceSpec("B", GameButtonMask.B, Color(0xFFF43F5E), stringResource(R.string.cd_btn_b)),
            FaceSpec("A", GameButtonMask.A, Color(0xFF10B981), stringResource(R.string.cd_btn_a)),
        )
        val hasCustomFacePositions = faceSpecs.any { spec ->
            val s = layout.layoutSlots[spec.key]
            s?.x != null && s.y != null
        }

        if (layout.showFaceButtons) {
            if (hasCustomFacePositions) {
                faceSpecs.forEach { spec ->
                    val slot = layout.layoutSlots[spec.key]
                    if (slot?.visible != false) {
                        val sz = (slot?.sizeDp ?: faceSize.value).coerceAtLeast(48f).dp
                        val lbl = slot?.label ?: layout.buttonLabels[spec.key] ?: spec.key
                        val fx = slot?.x ?: when (spec.key) {
                            "Y" -> 0.86f
                            "X" -> 0.78f
                            "B" -> 0.93f
                            else -> 0.86f
                        }
                        val fy = slot?.y ?: when (spec.key) {
                            "Y" -> 0.56f
                            "X" -> 0.69f
                            "B" -> 0.69f
                            else -> 0.82f
                        }
                        val xPx = with(density) { (boxW * fx - sz / 2).toPx().roundToInt().coerceAtLeast(0) }
                        val yPx = with(density) { (boxH * fy - sz / 2).toPx().roundToInt().coerceAtLeast(0) }
                        Box(modifier = Modifier.offset { IntOffset(xPx, yPx) }) {
                            FacePadButton(
                                label = lbl,
                                accent = spec.accent,
                                contentDesc = spec.contentDesc,
                                tag = "pad_${spec.key.lowercase()}",
                                buttonSize = sz,
                                onPressedChange = { onButtonChanged(spec.mask, it) },
                            )
                        }
                    }
                }
            } else {
                Column(
                    modifier = Modifier.align(Alignment.BottomEnd),
                    horizontalAlignment = Alignment.CenterHorizontally,
                ) {
                    val slotY = layout.layoutSlots["Y"]
                    if (slotY?.visible != false) {
                        FacePadButton(
                            label = slotY?.label ?: layout.buttonLabels["Y"] ?: "Y",
                            accent = Color(0xFF38BDF8),
                            contentDesc = stringResource(R.string.cd_btn_y),
                            tag = "pad_y",
                            buttonSize = (slotY?.sizeDp ?: faceSize.value).coerceAtLeast(48f).dp,
                            onPressedChange = { onButtonChanged(GameButtonMask.Y, it) },
                        )
                    }
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(hGap),
                    ) {
                        val slotX = layout.layoutSlots["X"]
                        if (slotX?.visible != false) {
                            FacePadButton(
                                label = slotX?.label ?: layout.buttonLabels["X"] ?: "X",
                                accent = Color(0xFFFBBF24),
                                contentDesc = stringResource(R.string.cd_btn_x),
                                tag = "pad_x",
                                buttonSize = (slotX?.sizeDp ?: faceSize.value).coerceAtLeast(48f).dp,
                                onPressedChange = { onButtonChanged(GameButtonMask.X, it) },
                            )
                        }
                        val slotB = layout.layoutSlots["B"]
                        if (slotB?.visible != false) {
                            FacePadButton(
                                label = slotB?.label ?: layout.buttonLabels["B"] ?: "B",
                                accent = Color(0xFFF43F5E),
                                contentDesc = stringResource(R.string.cd_btn_b),
                                tag = "pad_b",
                                buttonSize = (slotB?.sizeDp ?: faceSize.value).coerceAtLeast(48f).dp,
                                onPressedChange = { onButtonChanged(GameButtonMask.B, it) },
                            )
                        }
                    }
                    val slotA = layout.layoutSlots["A"]
                    if (slotA?.visible != false) {
                        FacePadButton(
                            label = slotA?.label ?: layout.buttonLabels["A"] ?: "A",
                            accent = Color(0xFF10B981),
                            contentDesc = stringResource(R.string.cd_btn_a),
                            tag = "pad_a",
                            buttonSize = (slotA?.sizeDp ?: faceSize.value).coerceAtLeast(48f).dp,
                            onPressedChange = { onButtonChanged(GameButtonMask.A, it) },
                        )
                    }
                }
            }
        }

        // Free-positioned custom HUD buttons defined in rom.json ("custom_buttons": [...]) or controls.add_button()
        layout.customButtons.filter { it.visible }.forEach { btn ->
            val accent = parseHexColor(btn.colorHex)
            val sz = btn.sizeDp.coerceAtLeast(48f).dp
            val xPx = with(density) { (boxW * btn.x - sz / 2).toPx().roundToInt().coerceAtLeast(0) }
            val yPx = with(density) { (boxH * btn.y - sz / 2).toPx().roundToInt().coerceAtLeast(0) }
            Box(modifier = Modifier.offset { IntOffset(xPx, yPx) }) {
                FacePadButton(
                    label = btn.label,
                    accent = accent,
                    contentDesc = btn.label,
                    tag = "custom_pad_${btn.id.lowercase()}",
                    buttonSize = sz,
                    onPressedChange = { onButtonChanged(btn.mask, it) },
                )
            }
        }
    }
}

private data class FaceSpec(
    val key: String,
    val mask: Int,
    val accent: Color,
    val contentDesc: String,
)

@Composable
private fun VirtualAnalogStick(
    size: Dp,
    accent: Color,
    tag: String,
    contentDesc: String,
    trackpadMode: Boolean,
    onAxisChanged: (ax: Float, ay: Float) -> Unit,
    modifier: Modifier = Modifier,
) {
    val density = LocalDensity.current
    val maxRadiusPx = with(density) { (size / 2 - 22.dp).toPx() }.coerceAtLeast(16f)
    var knobX by remember { mutableFloatStateOf(0f) }
    var knobY by remember { mutableFloatStateOf(0f) }
    val currentOnAxisChanged by rememberUpdatedState(onAxisChanged)

    DisposableEffect(Unit) {
        onDispose {
            currentOnAxisChanged(0f, 0f)
        }
    }

    Box(
        modifier = modifier
            .size(size)
            .clip(if (trackpadMode) RoundedCornerShape(26.dp) else CircleShape)
            .background(Color(0xFF0E1720).copy(alpha = if (trackpadMode) 0.45f else 0.65f))
            .border(
                1.5.dp,
                if (trackpadMode) accent.copy(alpha = 0.55f) else Color(0xFF334155),
                if (trackpadMode) RoundedCornerShape(26.dp) else CircleShape,
            )
            .testTag(tag)
            .semantics { this.contentDescription = contentDesc }
            .pointerInput(maxRadiusPx, trackpadMode) {
                val centerX = this.size.width / 2f
                val centerY = this.size.height / 2f
                awaitEachGesture {
                    var activePointerId: PointerId? = null
                    var lastX = 0f
                    var lastY = 0f
                    try {
                        while (true) {
                            val event = awaitPointerEvent()
                            val changes = event.changes
                            if (activePointerId == null) {
                                val down = changes.firstOrNull { it.pressed && !it.previousPressed }
                                if (down != null) {
                                    activePointerId = down.id
                                    down.consume()
                                    if (trackpadMode) {
                                        lastX = down.position.x
                                        lastY = down.position.y
                                        knobX = 0f
                                        knobY = 0f
                                    } else {
                                        val dx = down.position.x - centerX
                                        val dy = down.position.y - centerY
                                        val dist = hypot(dx, dy)
                                        if (dist > maxRadiusPx) {
                                            knobX = (dx / dist) * maxRadiusPx
                                            knobY = (dy / dist) * maxRadiusPx
                                        } else {
                                            knobX = dx
                                            knobY = dy
                                        }
                                        currentOnAxisChanged(
                                            (knobX / maxRadiusPx).coerceIn(-1f, 1f),
                                            (knobY / maxRadiusPx).coerceIn(-1f, 1f),
                                        )
                                    }
                                } else if (changes.none { it.pressed }) {
                                    break
                                }
                            } else {
                                val active = changes.firstOrNull { it.id == activePointerId }
                                if (active == null || !active.pressed) {
                                    active?.consume()
                                    break
                                }
                                active.consume()
                                if (trackpadMode) {
                                    val dx = active.position.x - lastX
                                    val dy = active.position.y - lastY
                                    lastX = active.position.x
                                    lastY = active.position.y
                                    knobX = (dx * 1.4f).coerceIn(-maxRadiusPx, maxRadiusPx)
                                    knobY = (dy * 1.4f).coerceIn(-maxRadiusPx, maxRadiusPx)
                                    currentOnAxisChanged(
                                        (dx / maxRadiusPx).coerceIn(-1f, 1f),
                                        (dy / maxRadiusPx).coerceIn(-1f, 1f),
                                    )
                                } else {
                                    val dx = active.position.x - centerX
                                    val dy = active.position.y - centerY
                                    val dist = hypot(dx, dy)
                                    if (dist > maxRadiusPx) {
                                        knobX = (dx / dist) * maxRadiusPx
                                        knobY = (dy / dist) * maxRadiusPx
                                    } else {
                                        knobX = dx
                                        knobY = dy
                                    }
                                    currentOnAxisChanged(
                                        (knobX / maxRadiusPx).coerceIn(-1f, 1f),
                                        (knobY / maxRadiusPx).coerceIn(-1f, 1f),
                                    )
                                }
                            }
                        }
                    } finally {
                        knobX = 0f
                        knobY = 0f
                        currentOnAxisChanged(0f, 0f)
                    }
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        if (!trackpadMode) {
            Box(
                modifier = Modifier
                    .offset { IntOffset(knobX.roundToInt(), knobY.roundToInt()) }
                    .size(44.dp)
                    .clip(CircleShape)
                    .background(accent.copy(alpha = 0.45f))
                    .border(2.dp, accent, CircleShape),
            )
        } else {
            Text(
                text = "CAM",
                color = accent.copy(alpha = 0.7f),
                fontSize = 10.sp,
                fontWeight = FontWeight.Bold,
                letterSpacing = 1.sp,
            )
        }
    }
}

private fun parseHexColor(hex: String): Color = runCatching {
    Color(android.graphics.Color.parseColor(hex))
}.getOrDefault(Color(0xFF2EE6A6))

@OptIn(ExperimentalComposeUiApi::class)
@Composable
private fun GamepadIconButton(
    icon: ImageVector,
    contentDesc: String,
    tag: String,
    buttonSize: Dp = 52.dp,
    onPressedChange: (Boolean) -> Unit,
) {
    var pressed by remember { mutableStateOf(false) }
    var activePointerId by remember { mutableIntStateOf(MotionEvent.INVALID_POINTER_ID) }
    val currentOnPressedChange by rememberUpdatedState(onPressedChange)

    DisposableEffect(Unit) {
        onDispose {
            if (pressed) currentOnPressedChange(false)
        }
    }

    val bg = if (pressed) Color(0xFF10B981).copy(alpha = 0.48f) else Color(0xFF0E1720).copy(alpha = 0.72f)
    val border = if (pressed) Color(0xFF34D399) else Color(0xFF334155)

    Box(
        modifier = Modifier
            .size(buttonSize)
            .clip(RoundedCornerShape(14.dp))
            .background(bg)
            .border(1.5.dp, border, RoundedCornerShape(14.dp))
            .testTag(tag)
            .semantics { contentDescription = contentDesc }
            .pointerInteropFilter { ev ->
                when (ev.actionMasked) {
                    MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                        val pid = ev.getPointerId(ev.actionIndex)
                        if (activePointerId == MotionEvent.INVALID_POINTER_ID) {
                            activePointerId = pid
                            if (!pressed) {
                                pressed = true
                                currentOnPressedChange(true)
                            }
                        }
                        true
                    }
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                        val pid = ev.getPointerId(ev.actionIndex)
                        if (pid == activePointerId) {
                            activePointerId = MotionEvent.INVALID_POINTER_ID
                            if (pressed) {
                                pressed = false
                                currentOnPressedChange(false)
                            }
                        }
                        true
                    }
                    MotionEvent.ACTION_CANCEL -> {
                        activePointerId = MotionEvent.INVALID_POINTER_ID
                        if (pressed) {
                            pressed = false
                            currentOnPressedChange(false)
                        }
                        true
                    }
                    else -> false
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        Icon(
            imageVector = icon,
            contentDescription = null,
            tint = if (pressed) Color.White else Color(0xFFCBD5E1),
            modifier = Modifier.size(28.dp),
        )
    }
}

@OptIn(ExperimentalComposeUiApi::class)
@Composable
private fun FacePadButton(
    label: String,
    accent: Color,
    contentDesc: String,
    tag: String,
    buttonSize: Dp = 54.dp,
    onPressedChange: (Boolean) -> Unit,
) {
    var pressed by remember { mutableStateOf(false) }
    var activePointerId by remember { mutableIntStateOf(MotionEvent.INVALID_POINTER_ID) }
    val currentOnPressedChange by rememberUpdatedState(onPressedChange)

    DisposableEffect(Unit) {
        onDispose {
            if (pressed) currentOnPressedChange(false)
        }
    }

    val bg = if (pressed) accent.copy(alpha = 0.55f) else Color(0xFF0E1720).copy(alpha = 0.78f)
    val border = if (pressed) Color.White else accent.copy(alpha = 0.85f)

    Box(
        modifier = Modifier
            .size(buttonSize)
            .clip(CircleShape)
            .background(bg)
            .border(2.dp, border, CircleShape)
            .testTag(tag)
            .semantics { contentDescription = contentDesc }
            .pointerInteropFilter { ev ->
                when (ev.actionMasked) {
                    MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                        val pid = ev.getPointerId(ev.actionIndex)
                        if (activePointerId == MotionEvent.INVALID_POINTER_ID) {
                            activePointerId = pid
                            if (!pressed) {
                                pressed = true
                                currentOnPressedChange(true)
                            }
                        }
                        true
                    }
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                        val pid = ev.getPointerId(ev.actionIndex)
                        if (pid == activePointerId) {
                            activePointerId = MotionEvent.INVALID_POINTER_ID
                            if (pressed) {
                                pressed = false
                                currentOnPressedChange(false)
                            }
                        }
                        true
                    }
                    MotionEvent.ACTION_CANCEL -> {
                        activePointerId = MotionEvent.INVALID_POINTER_ID
                        if (pressed) {
                            pressed = false
                            currentOnPressedChange(false)
                        }
                        true
                    }
                    else -> false
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        val scaleFactor = if (buttonSize < 52.dp) 0.9f else 1.0f
        val adaptiveSp = when {
            label.length <= 1 -> 16f
            label.length == 2 -> 13f
            label.length == 3 -> 11f
            label.length == 4 -> 9.5f
            label.length == 5 -> 8.5f
            else -> 7.5f
        } * scaleFactor
        Text(
            text = label,
            color = if (pressed) Color.White else accent,
            fontSize = adaptiveSp.sp,
            fontWeight = FontWeight.Bold,
            maxLines = 1,
            softWrap = false,
            overflow = TextOverflow.Ellipsis,
            textAlign = TextAlign.Center,
            style = MaterialTheme.typography.labelMedium,
            modifier = Modifier.padding(horizontal = 4.dp),
        )
    }
}

@OptIn(ExperimentalComposeUiApi::class)
@Composable
private fun PillPadButton(
    label: String,
    contentDesc: String,
    tag: String,
    pillWidth: Dp = 84.dp,
    onPressedChange: (Boolean) -> Unit,
) {
    var pressed by remember { mutableStateOf(false) }
    var activePointerId by remember { mutableIntStateOf(MotionEvent.INVALID_POINTER_ID) }
    val currentOnPressedChange by rememberUpdatedState(onPressedChange)

    DisposableEffect(Unit) {
        onDispose {
            if (pressed) currentOnPressedChange(false)
        }
    }

    Box(
        modifier = Modifier
            .height(48.dp)
            .width(pillWidth)
            .clip(RoundedCornerShape(24.dp))
            .background(if (pressed) Color(0xFF334155) else Color(0xFF0E1720).copy(alpha = 0.72f))
            .border(1.dp, if (pressed) Color(0xFF34D399) else Color(0xFF475569), RoundedCornerShape(24.dp))
            .testTag(tag)
            .semantics { contentDescription = contentDesc }
            .pointerInteropFilter { ev ->
                when (ev.actionMasked) {
                    MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                        val pid = ev.getPointerId(ev.actionIndex)
                        if (activePointerId == MotionEvent.INVALID_POINTER_ID) {
                            activePointerId = pid
                            if (!pressed) {
                                pressed = true
                                currentOnPressedChange(true)
                            }
                        }
                        true
                    }
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                        val pid = ev.getPointerId(ev.actionIndex)
                        if (pid == activePointerId) {
                            activePointerId = MotionEvent.INVALID_POINTER_ID
                            if (pressed) {
                                pressed = false
                                currentOnPressedChange(false)
                            }
                        }
                        true
                    }
                    MotionEvent.ACTION_CANCEL -> {
                        activePointerId = MotionEvent.INVALID_POINTER_ID
                        if (pressed) {
                            pressed = false
                            currentOnPressedChange(false)
                        }
                        true
                    }
                    else -> false
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        Text(
            text = label,
            color = if (pressed) Color(0xFF34D399) else Color(0xFFCBD5E1),
            fontSize = 11.sp,
            fontWeight = FontWeight.SemiBold,
            letterSpacing = 1.sp,
        )
    }
}
