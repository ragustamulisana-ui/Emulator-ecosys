package com.vendor.myapp

import android.view.MotionEvent
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectDragGestures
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
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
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
        val stickSize: Dp = if (compactHeight || compactWidth) 108.dp else 128.dp

        // Left side: Virtual Analog Joystick OR D-Pad
        if (layout.showAnalogStick) {
            VirtualAnalogStick(
                size = stickSize,
                onAxisChanged = onAxisChanged,
                modifier = Modifier
                    .align(Alignment.BottomStart)
                    .padding(bottom = 8.dp),
            )
        } else if (layout.showDpad) {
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

        // Center bottom: START / SELECT
        if (layout.showStartSelect) {
            Row(
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .padding(bottom = 4.dp),
                horizontalArrangement = Arrangement.spacedBy(pillGap),
            ) {
                PillPadButton(
                    label = "SELECT",
                    contentDesc = stringResource(R.string.cd_btn_select),
                    tag = "pad_select",
                    pillWidth = pillWidth,
                    onPressedChange = { onButtonChanged(GameButtonMask.SELECT, it) },
                )
                PillPadButton(
                    label = "START",
                    contentDesc = stringResource(R.string.cd_btn_start),
                    tag = "pad_start",
                    pillWidth = pillWidth,
                    onPressedChange = { onButtonChanged(GameButtonMask.START, it) },
                )
            }
        }

        // Right side: standard ABXY diamond
        if (layout.showFaceButtons) {
            Column(
                modifier = Modifier.align(Alignment.BottomEnd),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) {
                FacePadButton(
                    label = layout.buttonLabels["Y"] ?: "Y",
                    accent = Color(0xFF38BDF8),
                    contentDesc = stringResource(R.string.cd_btn_y),
                    tag = "pad_y",
                    buttonSize = faceSize,
                    onPressedChange = { onButtonChanged(GameButtonMask.Y, it) },
                )
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(hGap),
                ) {
                    FacePadButton(
                        label = layout.buttonLabels["X"] ?: "X",
                        accent = Color(0xFFFBBF24),
                        contentDesc = stringResource(R.string.cd_btn_x),
                        tag = "pad_x",
                        buttonSize = faceSize,
                        onPressedChange = { onButtonChanged(GameButtonMask.X, it) },
                    )
                    FacePadButton(
                        label = layout.buttonLabels["B"] ?: "B",
                        accent = Color(0xFFF43F5E),
                        contentDesc = stringResource(R.string.cd_btn_b),
                        tag = "pad_b",
                        buttonSize = faceSize,
                        onPressedChange = { onButtonChanged(GameButtonMask.B, it) },
                    )
                }
                FacePadButton(
                    label = layout.buttonLabels["A"] ?: "A",
                    accent = Color(0xFF10B981),
                    contentDesc = stringResource(R.string.cd_btn_a),
                    tag = "pad_a",
                    buttonSize = faceSize,
                    onPressedChange = { onButtonChanged(GameButtonMask.A, it) },
                )
            }
        }

        // Free-positioned custom HUD buttons defined in rom.json ("custom_buttons": [...])
        val density = LocalDensity.current
        val boxW = maxWidth
        val boxH = maxHeight
        layout.customButtons.forEach { btn ->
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

@Composable
private fun VirtualAnalogStick(
    size: Dp,
    onAxisChanged: (lx: Float, ly: Float) -> Unit,
    modifier: Modifier = Modifier,
) {
    val density = LocalDensity.current
    val maxRadiusPx = with(density) { (size / 2 - 22.dp).toPx() }.coerceAtLeast(16f)
    var knobX by remember { mutableFloatStateOf(0f) }
    var knobY by remember { mutableFloatStateOf(0f) }

    Box(
        modifier = modifier
            .size(size)
            .clip(CircleShape)
            .background(Color(0xFF0E1720).copy(alpha = 0.65f))
            .border(1.5.dp, Color(0xFF334155), CircleShape)
            .testTag("virtual_analog_stick")
            .semantics { contentDescription = "Virtual analog stick" }
            .pointerInput(maxRadiusPx) {
                detectDragGestures(
                    onDragEnd = {
                        knobX = 0f
                        knobY = 0f
                        onAxisChanged(0f, 0f)
                    },
                    onDragCancel = {
                        knobX = 0f
                        knobY = 0f
                        onAxisChanged(0f, 0f)
                    },
                    onDrag = { change, dragAmount ->
                        change.consume()
                        val nx = knobX + dragAmount.x
                        val ny = knobY + dragAmount.y
                        val dist = hypot(nx, ny)
                        if (dist > maxRadiusPx) {
                            knobX = (nx / dist) * maxRadiusPx
                            knobY = (ny / dist) * maxRadiusPx
                        } else {
                            knobX = nx
                            knobY = ny
                        }
                        onAxisChanged(
                            (knobX / maxRadiusPx).coerceIn(-1f, 1f),
                            (knobY / maxRadiusPx).coerceIn(-1f, 1f),
                        )
                    },
                )
            },
        contentAlignment = Alignment.Center,
    ) {
        Box(
            modifier = Modifier
                .offset { IntOffset(knobX.roundToInt(), knobY.roundToInt()) }
                .size(44.dp)
                .clip(CircleShape)
                .background(Color(0xFF2EE6A6).copy(alpha = 0.45f))
                .border(2.dp, Color(0xFF2EE6A6), CircleShape),
        )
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
                        if (!pressed) {
                            pressed = true
                            onPressedChange(true)
                        }
                        true
                    }
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP, MotionEvent.ACTION_CANCEL -> {
                        if (pressed) {
                            pressed = false
                            onPressedChange(false)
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
                        if (!pressed) {
                            pressed = true
                            onPressedChange(true)
                        }
                        true
                    }
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP, MotionEvent.ACTION_CANCEL -> {
                        if (pressed) {
                            pressed = false
                            onPressedChange(false)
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
                    MotionEvent.ACTION_DOWN -> {
                        pressed = true
                        onPressedChange(true)
                        true
                    }
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                        pressed = false
                        onPressedChange(false)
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
