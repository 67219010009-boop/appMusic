package com.monoflac.remote

import android.content.Intent
import android.os.Bundle
import android.view.KeyEvent
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.viewModels
import com.monoflac.remote.data.OutputMode
import com.monoflac.remote.ui.MainViewModel
import com.monoflac.remote.ui.MonoFlacRemoteApp
import com.monoflac.remote.ui.MonoFlacTheme

class MainActivity : ComponentActivity() {
    private val vm: MainViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        handlePairingIntent(intent)
        setContent {
            MonoFlacTheme {
                MonoFlacRemoteApp(vm)
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        handlePairingIntent(intent)
    }

    private fun handlePairingIntent(intent: Intent?) {
        val data = intent?.dataString ?: return
        if (data.startsWith("monoflac://pair", ignoreCase = true)) {
            vm.applyPairingUri(data)
        }
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent?): Boolean {
        if (vm.uiState.value.outputMode == OutputMode.PC && vm.uiState.value.activeBaseUrl.isNotBlank()) {
            when (keyCode) {
                KeyEvent.KEYCODE_VOLUME_UP -> {
                    vm.adjustPcVolumeBy(0.05)
                    return true
                }
                KeyEvent.KEYCODE_VOLUME_DOWN -> {
                    vm.adjustPcVolumeBy(-0.05)
                    return true
                }
            }
        }
        return super.onKeyDown(keyCode, event)
    }
}
