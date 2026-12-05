package io.github.flankrat.recomparch

import android.app.Activity
import android.view.Surface
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

/**
 * The core library's calls (librecomparch.so, runtime/platform/android/jni.cpp and app_jni.cpp)
 * and the one it makes back (showMessage). Both processes load it: the app's screens use the
 * game list and installer calls, the game's process (GameActivity) runs the game.
 */
object NativeLibrary {
    init {
        System.loadLibrary("recomparch")
    }

    // ---- both processes
    /** The app's own folder (filesDir): games, settings, saves and game code live under it. */
    @JvmStatic external fun setAppDir(dir: String)

    // ---- the game's process
    /** Runs the game on the calling thread until it ends (arguments as on the desktop). */
    @JvmStatic external fun runGame(args: Array<String>): Int
    @JvmStatic external fun surfaceChanged(surface: Surface?)
    @JvmStatic external fun surfaceDestroyed()
    /** One controller's state: buttons are input/gamepad.h's PAD bits, sticks -32768..32767, triggers 0..255. */
    @JvmStatic external fun setPad(index: Int, connected: Boolean, buttons: Int, lx: Int, ly: Int, rx: Int, ry: Int, lt: Int, rt: Int)

    // ---- the app's screens
    /** One row per installed release: data folder, game folder, release ID, title, release name, code library path, "1" if it's there. */
    @JvmStatic external fun listGames(): Array<String>
    /** Installs a disc image (blocks): "" when done, else why not ("wii-key: …" when the Wii key is needed). */
    @JvmStatic external fun installDisc(imagePath: String): String
    /** [bytes written, bytes in all (0 while unknown)] of the install running. */
    @JvmStatic external fun installProgress(): LongArray
    @JvmStatic external fun installCancel()
    /** Saves the Wii common key from the player's own key file: "" when done, else why not. */
    @JvmStatic external fun setWiiKey(path: String): String
    /** Copies a game's code library built elsewhere to where the game loads it from (testing). */
    @JvmStatic external fun importGameCode(source: String, codePath: String): String

    /** The activity a message from the game is shown over (GameActivity sets it). */
    @Volatile var messageActivity: Activity? = null

    /**
     * A message box from the game (called on the game's thread; it waits for the answer).
     * buttons: 0 OK, 1 OK/Cancel, 2 Yes/No/Cancel. Answers MsgResult: 0 OK, 1 Cancel, 2 Yes, 3 No.
     */
    @JvmStatic
    fun showMessage(title: String, text: String, buttons: Int, icon: Int): Int {
        val activity = messageActivity ?: return if (buttons == 0) 0 else 1
        var answer = if (buttons == 0) 0 else 1
        val done = CountDownLatch(1)
        activity.runOnUiThread {
            val b = MaterialAlertDialogBuilder(activity).setTitle(title).setMessage(text).setCancelable(false)
            when (buttons) {
                0 -> b.setPositiveButton(android.R.string.ok) { _, _ -> answer = 0 }
                1 -> b.setPositiveButton(android.R.string.ok) { _, _ -> answer = 0 }
                    .setNegativeButton(android.R.string.cancel) { _, _ -> answer = 1 }
                else -> b.setPositiveButton(R.string.yes) { _, _ -> answer = 2 }
                    .setNegativeButton(R.string.no) { _, _ -> answer = 3 }
                    .setNeutralButton(android.R.string.cancel) { _, _ -> answer = 1 }
            }
            b.setOnDismissListener { done.countDown() }
            if (activity.isFinishing) done.countDown() else b.show()
        }
        done.await(1, TimeUnit.HOURS)
        return answer
    }
}
