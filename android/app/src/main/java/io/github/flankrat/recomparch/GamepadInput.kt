package io.github.flankrat.recomparch

import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * The phone's controllers (Android's gamepads and joysticks) as the core reads them: up to four,
 * "Pad 1" being the first one used, each in input/gamepad.h's terms (PAD bits, sticks, triggers)
 * through NativeLibrary.setPad. The game's screen and the Controllers screen (press to bind)
 * both pass their key and motion events here.
 *
 * extra: the game's on-screen controls, added to Pad 1 (either can play; a stick moved on one
 * wins); onUsed: a controller was used on purpose (the on-screen controls make way).
 */
class GamepadInput(private val onUsed: () -> Unit = {}) {
    companion object {
        // input/gamepad.h's PAD bits
        const val DPAD_UP = 0x1; const val DPAD_DOWN = 0x2; const val DPAD_LEFT = 0x4; const val DPAD_RIGHT = 0x8
        const val START = 0x10; const val BACK = 0x20; const val LTHUMB = 0x40; const val RTHUMB = 0x80
        const val LB = 0x100; const val RB = 0x200; const val HOME = 0x400
        const val A = 0x1000; const val B = 0x2000; const val X = 0x4000; const val Y = 0x8000

        fun isPad(device: InputDevice?): Boolean {
            val s = device?.sources ?: return false
            return s and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
                s and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK
        }
    }

    /** One controller's state as the game reads it. */
    private class Pad {
        var keys = 0; var hat = 0
        var lx = 0; var ly = 0; var rx = 0; var ry = 0; var lt = 0; var rt = 0
        var digitalLt = false; var digitalRt = false
    }

    /** What the on-screen controls hold (added to Pad 1). */
    class Extra {
        var buttons = 0
        var lx = 0; var ly = 0; var rx = 0; var ry = 0
        var lt = 0; var rt = 0
        var shown = false   // the controls are on screen: Pad 1 counts as connected
    }

    private val pads = LinkedHashMap<Int, Pad>()   // by input device ID, in the order they were first used
    var extra: Extra? = null

    private fun bitOf(keyCode: Int): Int = when (keyCode) {
        KeyEvent.KEYCODE_BUTTON_A -> A
        KeyEvent.KEYCODE_BUTTON_B -> B
        KeyEvent.KEYCODE_BUTTON_X -> X
        KeyEvent.KEYCODE_BUTTON_Y -> Y
        KeyEvent.KEYCODE_BUTTON_L1 -> LB
        KeyEvent.KEYCODE_BUTTON_R1 -> RB
        KeyEvent.KEYCODE_BUTTON_START -> START
        KeyEvent.KEYCODE_BUTTON_SELECT -> BACK
        KeyEvent.KEYCODE_BUTTON_MODE -> HOME
        KeyEvent.KEYCODE_BUTTON_THUMBL -> LTHUMB
        KeyEvent.KEYCODE_BUTTON_THUMBR -> RTHUMB
        KeyEvent.KEYCODE_DPAD_UP -> DPAD_UP
        KeyEvent.KEYCODE_DPAD_DOWN -> DPAD_DOWN
        KeyEvent.KEYCODE_DPAD_LEFT -> DPAD_LEFT
        KeyEvent.KEYCODE_DPAD_RIGHT -> DPAD_RIGHT
        else -> 0
    }

    private fun padFor(deviceId: Int): Pad? {
        pads[deviceId]?.let { return it }
        if (pads.size >= 4) return null
        return Pad().also { pads[deviceId] = it }
    }

    /** The on-screen controls changed: Pad 1 again. */
    fun sendExtra() = send(0)

    /** A controller's state (by its index) to the core. */
    private fun send(index: Int) {
        if (index < 0) return
        val pad = pads.entries.elementAtOrNull(index)?.value
        var buttons = 0; var lx = 0; var ly = 0; var rx = 0; var ry = 0; var lt = 0; var rt = 0
        if (pad != null) {
            buttons = pad.keys or pad.hat
            lx = pad.lx; ly = pad.ly; rx = pad.rx; ry = pad.ry
            lt = if (pad.digitalLt) 255 else pad.lt
            rt = if (pad.digitalRt) 255 else pad.rt
        }
        val t = extra
        if (index == 0 && t != null) {
            buttons = buttons or t.buttons
            if (t.lx != 0 || t.ly != 0) { lx = t.lx; ly = t.ly }
            if (t.rx != 0 || t.ry != 0) { rx = t.rx; ry = t.ry }
            lt = maxOf(lt, t.lt); rt = maxOf(rt, t.rt)
        }
        NativeLibrary.setPad(index, pad != null || (index == 0 && t?.shown == true), buttons, lx, ly, rx, ry, lt, rt)
    }

    /** A key event: true when it was a controller's (and is taken). */
    fun onKey(event: KeyEvent): Boolean {
        if (!isPad(event.device)) return false
        val down = when (event.action) {
            KeyEvent.ACTION_DOWN -> true
            KeyEvent.ACTION_UP -> false
            else -> return true
        }
        val pad = padFor(event.deviceId) ?: return true
        when (event.keyCode) {
            KeyEvent.KEYCODE_BUTTON_L2 -> pad.digitalLt = down
            KeyEvent.KEYCODE_BUTTON_R2 -> pad.digitalRt = down
            else -> {
                val bit = bitOf(event.keyCode)
                if (bit == 0) return false
                pad.keys = if (down) pad.keys or bit else pad.keys and bit.inv()
            }
        }
        onUsed()
        send(pads.keys.indexOf(event.deviceId))
        return true
    }

    private fun stick(v: Float) = (v * 32767f).roundToInt().coerceIn(-32768, 32767)
    private fun trigger(v: Float) = (v * 255f).roundToInt().coerceIn(0, 255)

    /** A joystick event: true when it was a controller's. */
    fun onMotion(event: MotionEvent): Boolean {
        if (!isPad(event.device) || event.action != MotionEvent.ACTION_MOVE) return false
        val pad = padFor(event.deviceId) ?: return true
        pad.lx = stick(event.getAxisValue(MotionEvent.AXIS_X))
        pad.ly = -stick(event.getAxisValue(MotionEvent.AXIS_Y))     // (Android: down is +; the game: up is +)
        pad.rx = stick(event.getAxisValue(MotionEvent.AXIS_Z))
        pad.ry = -stick(event.getAxisValue(MotionEvent.AXIS_RZ))
        pad.lt = trigger(maxOf(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE)))
        pad.rt = trigger(maxOf(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS)))
        // a d-pad that reports as a hat (most controllers) rather than as key presses
        val hx = event.getAxisValue(MotionEvent.AXIS_HAT_X)
        val hy = event.getAxisValue(MotionEvent.AXIS_HAT_Y)
        pad.hat = (if (hx < -0.5f) DPAD_LEFT else 0) or (if (hx > 0.5f) DPAD_RIGHT else 0) or
            (if (hy < -0.5f) DPAD_UP else 0) or (if (hy > 0.5f) DPAD_DOWN else 0)
        if (pad.hat != 0 || maxOf(abs(pad.lx), abs(pad.ly), abs(pad.rx), abs(pad.ry)) > 12000 || pad.lt > 60 || pad.rt > 60)
            onUsed()   // (moved on purpose, not a stick resting off centre)
        send(pads.keys.indexOf(event.deviceId))
        return true
    }

    /** Every controller let go (the screen left). */
    fun releaseAll() {
        for (p in pads.values) { p.keys = 0; p.hat = 0; p.lx = 0; p.ly = 0; p.rx = 0; p.ry = 0; p.lt = 0; p.rt = 0; p.digitalLt = false; p.digitalRt = false }
        for (i in 0 until maxOf(1, pads.size)) send(i)
    }
}
