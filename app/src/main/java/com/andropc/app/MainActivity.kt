package com.andropc.app

import android.graphics.Color
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import com.andropc.app.play.PlayActivity
import com.andropc.app.ui.AndroPcApp
import java.io.File

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val bars = SystemBarStyle.dark(Color.TRANSPARENT)
        enableEdgeToEdge(statusBarStyle = bars, navigationBarStyle = bars)
        setContent { AndroPcApp() }
        // Only the app itself or a computer that this phone allows can put the file there, see tools/visit.py.
        if (File(filesDir, "find-ways").delete()) startActivity(PlayActivity.forWays(this))
    }
}
