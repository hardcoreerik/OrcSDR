package com.orcsdr.tv

import android.content.Context
import android.content.Intent
import android.os.Bundle
import android.view.KeyEvent
import android.webkit.WebResourceError
import android.webkit.WebResourceRequest
import android.webkit.WebSettings
import android.webkit.WebView
import android.webkit.WebViewClient
import androidx.appcompat.app.AppCompatActivity

// Shows an OrcSDR web console full screen: the Tab5's own page, or the shared
// console on a Pi or PC (for example 192.168.1.218:3000). The address is the one
// last chosen on the connect screen; MENU, SETTINGS or a long press on BACK
// opens that screen, and so does a console that cannot be reached.
class ConsoleActivity : AppCompatActivity() {
    private lateinit var web: WebView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_console)
        web = findViewById(R.id.web)
        web.webViewClient = object : WebViewClient() {
            override fun onReceivedError(view: WebView, request: WebResourceRequest, error: WebResourceError) {
                if (request.isForMainFrame) openConnect()
            }
        }
        val settings = web.settings
        settings.javaScriptEnabled = true
        settings.domStorageEnabled = true
        settings.cacheMode = WebSettings.LOAD_NO_CACHE
        settings.mediaPlaybackRequiresUserGesture = false
        web.loadUrl(consoleUrl(chosenHost()))
    }

    private fun chosenHost(): String {
        intent.getStringExtra(ConnectActivity.EXTRA_HOST)?.let { return it }
        val saved = getSharedPreferences(ConnectActivity.PREFS, Context.MODE_PRIVATE)
            .getString(ConnectActivity.KEY_HOST, null)
        return if (saved.isNullOrBlank()) TAB5_HOST else saved
    }

    private fun openConnect() {
        startActivity(Intent(this, ConnectActivity::class.java))
        finish()
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        if (keyCode == KeyEvent.KEYCODE_MENU || keyCode == KeyEvent.KEYCODE_SETTINGS) {
            openConnect()
            return true
        }
        if (keyCode == KeyEvent.KEYCODE_BACK) event.startTracking()
        return super.onKeyDown(keyCode, event)
    }

    override fun onKeyLongPress(keyCode: Int, event: KeyEvent): Boolean {
        if (keyCode == KeyEvent.KEYCODE_BACK) {
            openConnect()
            return true
        }
        return super.onKeyLongPress(keyCode, event)
    }

    override fun onBackPressed() {
        if (web.canGoBack()) web.goBack() else super.onBackPressed()
    }

    override fun onDestroy() {
        web.destroy()
        super.onDestroy()
    }

    companion object {
        const val TAB5_HOST = "192.168.1.75"

        // "192.168.1.218:3000" -> "http://192.168.1.218:3000/"
        fun consoleUrl(host: String): String = "http://${host.trim().trimEnd('/')}/"
    }
}
