package io.github.flankrat.recomparch

import android.content.Context
import androidx.preference.PreferenceDataStore

/**
 * The app's own settings, which only the Android app has (the game's are in config.ini,
 * through the core): kept in the app's SharedPreferences.
 */
object AppSettings {
    private const val FILE = "app"
    const val TOUCH_CONTROLS = "touch_controls"   // auto (until a controller is used), always, off

    private fun prefs(context: Context) = context.getSharedPreferences(FILE, Context.MODE_PRIVATE)

    fun touchControls(context: Context): String = prefs(context).getString(TOUCH_CONTROLS, "auto") ?: "auto"

    /** For a settings screen's preference that is one of these. */
    class Store(context: Context) : PreferenceDataStore() {
        private val p = prefs(context)
        override fun getString(key: String, defValue: String?) = p.getString(key, defValue)
        override fun putString(key: String, value: String?) { p.edit().putString(key, value).apply() }
        override fun getBoolean(key: String, defValue: Boolean) = p.getBoolean(key, defValue)
        override fun putBoolean(key: String, value: Boolean) { p.edit().putBoolean(key, value).apply() }
    }
}
