package com.sulthonfn.hamsterballport

import android.app.Activity
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.TextView
import java.util.Locale
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors

internal fun Activity.enableImmersiveFullscreen() {
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
        window.attributes.layoutInDisplayCutoutMode =
            WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
    }
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
        window.setDecorFitsSystemWindows(false)
        window.insetsController?.let { controller ->
            controller.hide(WindowInsets.Type.statusBars() or WindowInsets.Type.navigationBars())
            controller.systemBarsBehavior =
                WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    } else {
        @Suppress("DEPRECATION")
        window.decorView.systemUiVisibility = (
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                or View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                or View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                or View.SYSTEM_UI_FLAG_FULLSCREEN
            )
    }
}

class SetupActivity : Activity() {
    companion object {
        private const val REQUEST_IMPORT_ZIP = 1001
    }

    private val executor: ExecutorService = Executors.newSingleThreadExecutor()
    private lateinit var statusText: TextView
    private lateinit var progressBar: ProgressBar
    private lateinit var importButton: Button
    private var extracting = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableImmersiveFullscreen()

        val initialCheck = AssetStorage.validateAssets(this)
        if (initialCheck.isComplete) {
            launchGameAndFinish()
            return
        }

        buildUi(initialCheck.missingItems)
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            enableImmersiveFullscreen()
        }
    }

    override fun onDestroy() {
        executor.shutdownNow()
        super.onDestroy()
    }

    private fun buildUi(missingItems: List<String>) {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            setBackgroundColor(Color.parseColor("#101622"))
            val padH = dp(36)
            val padV = dp(24)
            setPadding(padH, padV, padH, padV)
        }

        val title = TextView(this).apply {
            text = "Hamsterball Port"
            setTextColor(Color.parseColor("#F8FAFC"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 28f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
        }
        root.addView(title)

        val subtitle = TextView(this).apply {
            text = "Impor arsip .ZIP berisi folder Levels/, Meshes/, dan Textures/ dari instalasi game asli."
            setTextColor(Color.parseColor("#CBD5E1"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            gravity = Gravity.CENTER
            val lp = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(10)
            }
            layoutParams = lp
        }
        root.addView(subtitle)

        statusText = TextView(this).apply {
            text = formatMissingText(missingItems)
            setTextColor(Color.parseColor("#FCD34D"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
            gravity = Gravity.CENTER
            val lp = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(14)
            }
            layoutParams = lp
        }
        root.addView(statusText)

        progressBar = ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal).apply {
            isIndeterminate = true
            visibility = View.GONE
            val lp = LinearLayout.LayoutParams(dp(360), dp(12)).apply {
                topMargin = dp(16)
            }
            layoutParams = lp
        }
        root.addView(progressBar)

        val buttonBg = GradientDrawable().apply {
            setColor(Color.parseColor("#0284C7"))
            cornerRadius = dp(10).toFloat()
        }
        importButton = Button(this).apply {
            text = "Import Assets (.ZIP)"
            isAllCaps = false
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
            typeface = Typeface.DEFAULT_BOLD
            background = buttonBg
            setPadding(dp(28), dp(12), dp(28), dp(12))
            val lp = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(20)
            }
            layoutParams = lp
            setOnClickListener {
                if (!extracting) {
                    openZipPicker()
                }
            }
        }
        root.addView(importButton)

        setContentView(root)
    }

    private fun openZipPicker() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "application/zip"
            putExtra(
                Intent.EXTRA_MIME_TYPES,
                arrayOf(
                    "application/zip",
                    "application/x-zip-compressed",
                    "application/octet-stream"
                )
            )
        }
        @Suppress("DEPRECATION")
        startActivityForResult(intent, REQUEST_IMPORT_ZIP)
    }

    @Deprecated("Uses standard Activity result callback without AndroidX dependency")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != REQUEST_IMPORT_ZIP || resultCode != RESULT_OK) {
            return
        }
        val uri: Uri = data?.data ?: return
        startImport(uri)
    }

    private fun startImport(zipUri: Uri) {
        extracting = true
        importButton.isEnabled = false
        importButton.alpha = 0.6f
        progressBar.visibility = View.VISIBLE
        statusText.setTextColor(Color.parseColor("#7DD3FC"))
        statusText.text = "Mengekstrak aset ke penyimpanan internal..."

        executor.execute {
            try {
                val summary = AssetStorage.extractZip(applicationContext, zipUri) { count, bytes, entry ->
                    val mb = bytes.toDouble() / (1024.0 * 1024.0)
                    runOnUiThread {
                        if (!isFinishing && !isDestroyed) {
                            statusText.text = String.format(
                                Locale.US,
                                "Mengekstrak %d file (%.1f MB)...\n%s",
                                count,
                                mb,
                                entry
                            )
                        }
                    }
                }

                val check = AssetStorage.validateAssets(applicationContext)
                runOnUiThread {
                    if (isFinishing || isDestroyed) return@runOnUiThread
                    if (check.isComplete) {
                        val mb = summary.bytesExtracted.toDouble() / (1024.0 * 1024.0)
                        statusText.setTextColor(Color.parseColor("#86EFAC"))
                        statusText.text = String.format(
                            Locale.US,
                            "Impor selesai (%d file, %.1f MB). Memulai game...",
                            summary.filesExtracted,
                            mb
                        )
                        launchGameAndFinish()
                    } else {
                        extracting = false
                        progressBar.visibility = View.GONE
                        importButton.isEnabled = true
                        importButton.alpha = 1.0f
                        statusText.setTextColor(Color.parseColor("#FCA5A5"))
                        statusText.text =
                            "Ekstraksi selesai (${summary.filesExtracted} file), tetapi aset belum lengkap:\n" +
                                formatMissingText(check.missingItems)
                    }
                }
            } catch (ex: Exception) {
                runOnUiThread {
                    if (isFinishing || isDestroyed) return@runOnUiThread
                    extracting = false
                    progressBar.visibility = View.GONE
                    importButton.isEnabled = true
                    importButton.alpha = 1.0f
                    statusText.setTextColor(Color.parseColor("#FCA5A5"))
                    statusText.text = "Gagal mengimpor ZIP: ${ex.message ?: ex.javaClass.simpleName}"
                }
            }
        }
    }

    private fun formatMissingText(missingItems: List<String>): String =
        if (missingItems.isEmpty()) {
            "Aset lengkap."
        } else {
            "Aset belum ditemukan:\n- " + missingItems.joinToString("\n- ")
        }

    private fun launchGameAndFinish() {
        startActivity(Intent(this, GameActivity::class.java))
        finish()
    }

    private fun dp(value: Int): Int =
        TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_DIP,
            value.toFloat(),
            resources.displayMetrics
        ).toInt()
}
