package io.github.flankrat.recomparch

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import kotlin.math.hypot
import kotlin.math.min

/**
 * On-screen controls drawn over the game: a GameCube controller's layout (main stick, C-stick,
 * D-pad, A B X Y, Z, L, R, Start) and a menu button. They report as controller 1 in the same
 * terms as a real gamepad (GamepadInput.setPad: input/gamepad.h's PAD bits, the sticks and the
 * triggers), so the core's built-in mapping turns them into the GameCube controller (A, B, X,
 * Y, Z = RB, L/R = the triggers, the right stick = C) or, in a Wii game, the bindings.
 *
 * Several fingers at once: each finger holds what it first touched. A stick follows the finger
 * from where it went down (no need to hit its centre), up to its radius. A finger that touches
 * none of them aims the Wii Remote pointer (onPointer: 0..1 across the view), as the mouse does
 * on a PC. Their size, opacity and buzz are the app's settings (AppSettings).
 */
@SuppressLint("ViewConstructor")
class TouchControls(context: Context, private val onChange: (State) -> Unit, private val onMenu: () -> Unit,
                    private val onPointer: (Float, Float, Boolean) -> Unit) : View(context) {
    /** What the controls hold now. */
    class State {
        var buttons = 0
        var lx = 0; var ly = 0; var rx = 0; var ry = 0
        var lt = 0; var rt = 0
    }

    private enum class Kind { BUTTON, STICK, DPAD, MENU }
    private class Control(val kind: Kind, val label: String, val bit: Int, val trigger: Int = 0) {
        var cx = 0f; var cy = 0f; var r = 0f            // where (a circle; the D-pad's square half size)
        var held = false
        var dx = 0f; var dy = 0f                         // a stick's offset, -1..1
        var dpad = 0                                     // the D-pad's direction bits
    }

    private val main = Control(Kind.STICK, "", 0)
    private val cStick = Control(Kind.STICK, "C", 1)
    private val dpad = Control(Kind.DPAD, "", 0)
    private val a = Control(Kind.BUTTON, "A", GamepadInput.A)
    private val b = Control(Kind.BUTTON, "B", GamepadInput.B)
    private val x = Control(Kind.BUTTON, "X", GamepadInput.X)
    private val y = Control(Kind.BUTTON, "Y", GamepadInput.Y)
    private val z = Control(Kind.BUTTON, "Z", GamepadInput.RB)
    private val l = Control(Kind.BUTTON, "L", 0, trigger = 1)
    private val r = Control(Kind.BUTTON, "R", 0, trigger = 2)
    private val start = Control(Kind.BUTTON, "START", GamepadInput.START)
    private val menu = Control(Kind.MENU, "☰", 0)
    private val controls = listOf(main, cStick, dpad, a, b, x, y, z, l, r, start, menu)

    // the D-pad's four arms (placed in onSizeChanged)
    private val dpadBits = intArrayOf(GamepadInput.DPAD_UP, GamepadInput.DPAD_DOWN, GamepadInput.DPAD_LEFT, GamepadInput.DPAD_RIGHT)
    private val dpadRects = Array(4) { RectF() }

    private val fingers = HashMap<Int, Control>()                // pointer ID -> what it holds
    private val anchor = HashMap<Int, Pair<Float, Float>>()      // a stick's finger: where it went down
    private val state = State()

    private var pointerId = -1                                   // the finger aiming the pointer, if any
    private var scale = AppSettings.touchScale(context) / 100f
    private var opacity = AppSettings.touchOpacity(context) / 100f
    private var haptics = AppSettings.haptics(context)

    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val ring = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; color = Color.argb(150, 255, 255, 255) }
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.argb(200, 255, 255, 255); textAlign = Paint.Align.CENTER; isFakeBoldText = true }

    init {
        isHapticFeedbackEnabled = true
    }

    /** The settings changed (the game menu's Touch controls): size, opacity and buzz again. */
    fun reloadSettings() {
        scale = AppSettings.touchScale(context) / 100f
        opacity = AppSettings.touchOpacity(context) / 100f
        haptics = AppSettings.haptics(context)
        onSizeChanged(width, height, width, height)
        invalidate()
    }

    /** An alpha times the opacity setting. */
    private fun a(alpha: Int) = (alpha * opacity).toInt().coerceIn(0, 255)

    private fun buzz() {
        if (haptics) performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)
    }

    /** Lays the controls out for the screen: sizes from its shorter side (times the size setting). */
    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        if (w == 0 || h == 0) return
        val u = min(w, h) / 10f * scale              // one unit: a tenth of the shorter side
        ring.strokeWidth = u * 0.06f
        ring.color = Color.argb(a(150), 255, 255, 255)
        text.color = Color.argb(a(200), 255, 255, 255)
        text.textSize = u * 0.45f
        fun at(c: Control, cx: Float, cy: Float, r: Float) { c.cx = cx; c.cy = cy; c.r = r }
        // left: the main stick low, the D-pad above it, L at the top
        at(main, u * 2.6f, h - u * 2.6f, u * 1.6f)
        at(dpad, u * 2.0f, h - u * 6.2f, u * 0.95f)
        at(l, u * 1.4f, u * 1.3f, u * 0.75f)
        // right: A big with B, X and Y around it as on the GameCube controller, the C-stick low
        val ax = w - u * 3.0f; val ay = h - u * 3.4f
        at(a, ax, ay, u * 0.95f)
        at(b, ax - u * 1.65f, ay + u * 1.05f, u * 0.6f)
        at(x, ax + u * 1.8f, ay - u * 0.45f, u * 0.65f)
        at(y, ax - u * 0.35f, ay - u * 1.8f, u * 0.65f)
        at(cStick, w - u * 1.3f, h - u * 1.1f, u * 0.9f)
        at(r, w - u * 1.4f, u * 1.3f, u * 0.75f)
        at(z, w - u * 1.4f, u * 3.0f, u * 0.6f)
        // middle: Start low, the menu at the top
        at(start, w / 2f, h - u * 0.9f, u * 0.55f)
        at(menu, w / 2f, u * 0.7f, u * 0.45f)
        val s = dpad.r; val t = s / 3f; val cx = dpad.cx; val cy = dpad.cy
        dpadRects[0].set(cx - t, cy - s, cx + t, cy - t)
        dpadRects[1].set(cx - t, cy + t, cx + t, cy + s)
        dpadRects[2].set(cx - s, cy - t, cx - t, cy + t)
        dpadRects[3].set(cx + t, cy - t, cx + s, cy + t)
    }

    override fun onDraw(canvas: Canvas) {
        for (c in controls) {
            fill.color = if (c.held) Color.argb(a(120), 255, 255, 255) else Color.argb(a(55), 255, 255, 255)
            when (c.kind) {
                Kind.STICK -> {
                    canvas.drawCircle(c.cx, c.cy, c.r, ring)
                    val kx = c.cx + c.dx * c.r * 0.6f; val ky = c.cy + c.dy * c.r * 0.6f
                    fill.color = if (c.held) Color.argb(a(150), 255, 255, 255) else Color.argb(a(80), 255, 255, 255)
                    canvas.drawCircle(kx, ky, c.r * 0.45f, fill)
                    if (c.label.isNotEmpty()) canvas.drawText(c.label, kx, ky + text.textSize * 0.35f, text)
                }
                Kind.DPAD -> {
                    val t = c.r / 3f
                    for (k in dpadBits.indices) {
                        fill.color = if (c.dpad and dpadBits[k] != 0) Color.argb(a(130), 255, 255, 255) else Color.argb(a(55), 255, 255, 255)
                        canvas.drawRoundRect(dpadRects[k], t * 0.3f, t * 0.3f, fill)
                    }
                }
                else -> {
                    canvas.drawCircle(c.cx, c.cy, c.r, fill)
                    canvas.drawCircle(c.cx, c.cy, c.r, ring)
                    val size = text.textSize
                    if (c.label.length > 2) text.textSize = size * 0.6f
                    canvas.drawText(c.label, c.cx, c.cy + text.textSize * 0.35f, text)
                    text.textSize = size
                }
            }
        }
    }

    /** The control a finger going down at (px, py) takes: the nearest one within reach. */
    private fun hit(px: Float, py: Float): Control? {
        var best: Control? = null
        var bestD = Float.MAX_VALUE
        for (c in controls) {
            if (fingers.containsValue(c) && c.kind != Kind.BUTTON) continue
            val reach = if (c.kind == Kind.STICK) c.r * 1.3f else c.r * 1.35f
            val d = hypot(px - c.cx, py - c.cy)
            if (d <= reach && d / reach < bestD) { best = c; bestD = d / reach }
        }
        return best
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val i = e.actionIndex
                val id = e.getPointerId(i)
                val c = hit(e.getX(i), e.getY(i))
                if (c == null) {
                    // (no control there: this finger aims the pointer, if none does yet)
                    if (pointerId < 0) {
                        pointerId = id
                        onPointer(e.getX(i) / width, e.getY(i) / height, true)
                    }
                    return true
                }
                if (c.kind == Kind.MENU) { buzz(); onMenu(); return true }
                fingers[id] = c
                anchor[id] = e.getX(i) to e.getY(i)
                c.held = true
                buzz()
                move(c, id, e.getX(i), e.getY(i))
            }
            MotionEvent.ACTION_MOVE -> for (i in 0 until e.pointerCount) {
                val id = e.getPointerId(i)
                fingers[id]?.let { move(it, id, e.getX(i), e.getY(i)) }
                if (id == pointerId) onPointer(e.getX(i) / width, e.getY(i) / height, true)
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP, MotionEvent.ACTION_CANCEL -> {
                val up = e.getPointerId(e.actionIndex)
                if (e.actionMasked == MotionEvent.ACTION_CANCEL || up == pointerId) {
                    if (pointerId >= 0) onPointer(0.5f, 0.5f, false)
                    pointerId = -1
                }
                val ids = if (e.actionMasked == MotionEvent.ACTION_CANCEL) fingers.keys.toList() else listOf(up)
                for (id in ids) {
                    val c = fingers.remove(id) ?: continue
                    anchor.remove(id)
                    if (!fingers.containsValue(c)) { c.held = false; c.dx = 0f; c.dy = 0f; c.dpad = 0 }
                }
            }
        }
        update()
        return true
    }

    /** A finger moved on what it holds: a stick's offset from where it went down; the D-pad's direction. */
    private fun move(c: Control, id: Int, px: Float, py: Float) {
        when (c.kind) {
            Kind.STICK -> {
                val (ox, oy) = anchor[id] ?: (c.cx to c.cy)
                var dx = (px - ox) / (c.r * 0.8f); var dy = (py - oy) / (c.r * 0.8f)
                val len = hypot(dx, dy)
                if (len > 1f) { dx /= len; dy /= len }
                c.dx = dx; c.dy = dy
            }
            Kind.DPAD -> {
                val dx = px - c.cx; val dy = py - c.cy
                val dead = c.r * 0.25f
                c.dpad = (if (dx < -dead) GamepadInput.DPAD_LEFT else 0) or (if (dx > dead) GamepadInput.DPAD_RIGHT else 0) or
                    (if (dy < -dead) GamepadInput.DPAD_UP else 0) or (if (dy > dead) GamepadInput.DPAD_DOWN else 0)
            }
            else -> {}
        }
    }

    /** The controls' state to the game, and redrawn. */
    private fun update() {
        var buttons = 0
        var lt = 0; var rt = 0
        for (c in controls) {
            if (!c.held) continue
            buttons = buttons or c.bit
            if (c.kind == Kind.DPAD) buttons = buttons or c.dpad
            if (c.trigger == 1) lt = 255
            if (c.trigger == 2) rt = 255
        }
        state.buttons = buttons
        state.lt = lt; state.rt = rt
        // (the game's stick Y points up, the screen's down)
        state.lx = (main.dx * 32767).toInt(); state.ly = (-main.dy * 32767).toInt()
        state.rx = (cStick.dx * 32767).toInt(); state.ry = (-cStick.dy * 32767).toInt()
        onChange(state)
        invalidate()
    }

    /** Lets go of everything (hidden, or the app left). */
    fun releaseAll() {
        fingers.clear(); anchor.clear()
        if (pointerId >= 0) onPointer(0.5f, 0.5f, false)
        pointerId = -1
        for (c in controls) { c.held = false; c.dx = 0f; c.dy = 0f; c.dpad = 0 }
        update()
    }
}
