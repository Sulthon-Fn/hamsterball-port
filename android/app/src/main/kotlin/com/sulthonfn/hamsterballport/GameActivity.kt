package com.sulthonfn.hamsterballport

import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.util.TypedValue
import android.view.Gravity
import android.widget.RelativeLayout
import android.widget.TextView
import org.libsdl.app.SDLActivity

class GameActivity : SDLActivity() {
    override fun getLibraries(): Array<String> = arrayOf("SDL3", "main")

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableImmersiveFullscreen()
        addCornerControlBadges()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            enableImmersiveFullscreen()
        }
    }

    /**
     * Adds subtle non-interactive visual hints for the top-left (RESET) and top-right (CAM)
     * touch control zones handled inside C++ InputMapper. All touch events pass straight
     * through to SDLSurface.
     */
    private fun addCornerControlBadges() {
        val layout = SDLActivity.getContentView() as? RelativeLayout ?: return

        val margin = dp(12)

        val resetBadge = createBadge("RESET").apply {
            layoutParams = RelativeLayout.LayoutParams(
                RelativeLayout.LayoutParams.WRAP_CONTENT,
                RelativeLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                addRule(RelativeLayout.ALIGN_PARENT_TOP)
                addRule(RelativeLayout.ALIGN_PARENT_LEFT)
                setMargins(margin, margin, margin, margin)
            }
        }
        layout.addView(resetBadge)

        val camBadge = createBadge("CAM").apply {
            layoutParams = RelativeLayout.LayoutParams(
                RelativeLayout.LayoutParams.WRAP_CONTENT,
                RelativeLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                addRule(RelativeLayout.ALIGN_PARENT_TOP)
                addRule(RelativeLayout.ALIGN_PARENT_RIGHT)
                setMargins(margin, margin, margin, margin)
            }
        }
        layout.addView(camBadge)
    }

    private fun createBadge(label: String): TextView {
        val bg = GradientDrawable().apply {
            setColor(Color.parseColor("#660F172A"))
            setStroke(dp(1), Color.parseColor("#88E2E8F0"))
            cornerRadius = dp(8).toFloat()
        }
        return TextView(this).apply {
            text = label
            setTextColor(Color.parseColor("#DDE2E8F0"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = bg
            val padH = dp(12)
            val padV = dp(6)
            setPadding(padH, padV, padH, padV)
            isClickable = false
            isFocusable = false
        }
    }

    private fun dp(value: Int): Int =
        TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_DIP,
            value.toFloat(),
            resources.displayMetrics
        ).toInt()
}
