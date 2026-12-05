package io.github.flankrat.recomparch

import android.os.Bundle
import android.view.InputDevice
import android.view.View
import android.widget.FrameLayout
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import androidx.activity.OnBackPressedCallback
import androidx.appcompat.app.AppCompatActivity
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import kotlin.math.abs
import kotlin.math.roundToInt
import kotlin.system.exitProcess

/**
 * The game's screen, in the app's ":game" process (AndroidManifest.xml): a full-screen surface
 * the game draws on with Vulkan, the game itself on a thread of its own, and the controllers.
 * The process ends when the game does, so every game starts in a fresh process like on the PC.
 */
class GameActivity : AppCompatActivity(), SurfaceHolder.Callback {
    companion object {
        const val EXTRA_DATA = "data"     // the release's data folder (NativeLibrary.listGames)
        private const val TOUCH = -1      // the on-screen controls' "device"
        private var started = false       // the game thread runs once per process

        // input/gamepad.h's PAD bits
        const val DPAD_UP = 0x1; const val DPAD_DOWN = 0x2; const val DPAD_LEFT = 0x4; const val DPAD_RIGHT = 0x8
        const val START = 0x10; const val BACK = 0x20; const val LTHUMB = 0x40; const val RTHUMB = 0x80
        const val LB = 0x100; const val RB = 0x200; const val HOME = 0x400
        const val A = 0x1000; const val B = 0x2000; const val X = 0x4000; const val Y = 0x8000
    }

    /** One controller's state as the game reads it. */
    private class Pad {
        var keys = 0; var hat = 0
        var lx = 0; var ly = 0; var rx = 0; var ry = 0; var lt = 0; var rt = 0
        var digitalLt = false; var digitalRt = false
    }
    private val pads = LinkedHashMap<Int, Pad>()   // by input device ID, in the order they were first used
    private lateinit var touch: TouchControls
    private var touchMode = "auto"
    private var touchState: TouchControls.State? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        NativeLibrary.setAppDir(filesDir.absolutePath)
        NativeLibrary.messageActivity = this
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        val view = SurfaceView(this)
        view.holder.addCallback(this)
        // the on-screen controls over the game (Settings > Touch controls: shown until a
        // controller is used, always, or never)
        touchMode = AppSettings.touchControls(this)
        touch = TouchControls(this, { st -> touchState = st; send(TOUCH) }, { gameMenu() })
        val root = object : FrameLayout(this) {
            // auto: touching the screen brings the controls back after a controller hid them
            override fun onInterceptTouchEvent(ev: MotionEvent): Boolean {
                if (ev.actionMasked == MotionEvent.ACTION_DOWN && touchMode == "auto" && touch.visibility != View.VISIBLE)
                    showTouch(true)
                return false
            }
        }
        root.addView(view)
        root.addView(touch)
        setContentView(root)
        showTouch(touchMode != "off")
        hideSystemBars()

        // Back: ask before ending the game (it saves only when the game itself saves)
        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() = gameMenu()
        })

        if (!started) {
            started = true
            val data = intent.getStringExtra(EXTRA_DATA) ?: ""
            // (a big stack: the game's main thread runs the recompiled code)
            Thread(null, {
                NativeLibrary.runGame(arrayOf("--data", data, "--skip-launcher"))
                runOnUiThread { finishAndRemoveTask() }
                exitProcess(0)
            }, "game", 64L shl 20).start()
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) hideSystemBars()
    }

    private fun hideSystemBars() {
        window.insetsController?.let {
            it.hide(WindowInsets.Type.systemBars())
            it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    private fun showTouch(show: Boolean) {
        if (!show) touch.releaseAll()
        touch.visibility = if (show) View.VISIBLE else View.GONE
    }

    /** The menu (Back, or the controls' menu button): go on, show or hide the controls, or quit. */
    private fun gameMenu() {
        val items = arrayOf(getString(R.string.resume),
            getString(if (touch.visibility == View.VISIBLE) R.string.hide_touch else R.string.show_touch),
            getString(R.string.quit))
        MaterialAlertDialogBuilder(this)
            .setTitle(R.string.app_name)
            .setItems(items) { _, which ->
                when (which) {
                    1 -> showTouch(touch.visibility != View.VISIBLE)
                    2 -> askQuit()
                }
            }
            .show()
    }

    private fun askQuit() {
        MaterialAlertDialogBuilder(this)
            .setTitle(R.string.quit_title)
            .setMessage(R.string.quit_text)
            .setPositiveButton(R.string.quit) { _, _ ->
                finishAndRemoveTask()
                exitProcess(0)
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    // ---- the surface the game draws on (window.cpp waits for it, and re-creates its Vulkan
    // surface when it changes: the app going to the background and back)
    override fun surfaceCreated(holder: SurfaceHolder) {}
    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) =
        NativeLibrary.surfaceChanged(holder.surface)
    override fun surfaceDestroyed(holder: SurfaceHolder) = NativeLibrary.surfaceDestroyed()

    override fun onDestroy() {
        if (NativeLibrary.messageActivity === this) NativeLibrary.messageActivity = null
        super.onDestroy()
    }

    // ---- controllers

    private fun isPad(device: InputDevice?): Boolean {
        val s = device?.sources ?: return false
        return s and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
            s and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK
    }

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

    /** A controller's state to the game. Player 1 is the first controller used and the
     *  on-screen controls together (either can play; a stick moved on one wins). */
    private fun send(deviceId: Int) {
        val index = if (deviceId == TOUCH) 0 else pads.keys.indexOf(deviceId)
        if (index < 0) return
        val pad = pads.entries.elementAtOrNull(index)?.value
        var buttons = 0; var lx = 0; var ly = 0; var rx = 0; var ry = 0; var lt = 0; var rt = 0
        if (pad != null) {
            buttons = pad.keys or pad.hat
            lx = pad.lx; ly = pad.ly; rx = pad.rx; ry = pad.ry
            lt = if (pad.digitalLt) 255 else pad.lt
            rt = if (pad.digitalRt) 255 else pad.rt
        }
        val t = touchState
        if (index == 0 && t != null) {
            buttons = buttons or t.buttons
            if (t.lx != 0 || t.ly != 0) { lx = t.lx; ly = t.ly }
            if (t.rx != 0 || t.ry != 0) { rx = t.rx; ry = t.ry }
            lt = maxOf(lt, t.lt); rt = maxOf(rt, t.rt)
        }
        NativeLibrary.setPad(index, pad != null || (index == 0 && touch.visibility == View.VISIBLE), buttons, lx, ly, rx, ry, lt, rt)
    }

    /** A controller was used: in "auto" the on-screen controls make way for it. */
    private fun controllerUsed() {
        if (touchMode == "auto" && touch.visibility == View.VISIBLE) showTouch(false)
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (!isPad(event.device)) return super.dispatchKeyEvent(event)
        val down = when (event.action) {
            KeyEvent.ACTION_DOWN -> true
            KeyEvent.ACTION_UP -> false
            else -> return true
        }
        val pad = padFor(event.deviceId) ?: return true
        controllerUsed()
        when (event.keyCode) {
            KeyEvent.KEYCODE_BUTTON_L2 -> pad.digitalLt = down
            KeyEvent.KEYCODE_BUTTON_R2 -> pad.digitalRt = down
            else -> {
                val bit = bitOf(event.keyCode)
                if (bit == 0) return super.dispatchKeyEvent(event)
                pad.keys = if (down) pad.keys or bit else pad.keys and bit.inv()
            }
        }
        send(event.deviceId)
        return true
    }

    private fun stick(v: Float) = (v * 32767f).roundToInt().coerceIn(-32768, 32767)
    private fun trigger(v: Float) = (v * 255f).roundToInt().coerceIn(0, 255)

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        if (!isPad(event.device) || event.action != MotionEvent.ACTION_MOVE) return super.dispatchGenericMotionEvent(event)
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
            controllerUsed()   // (moved on purpose, not a stick resting off centre)
        send(event.deviceId)
        return true
    }
}
