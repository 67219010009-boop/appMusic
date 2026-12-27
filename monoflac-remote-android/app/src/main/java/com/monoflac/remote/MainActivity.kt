package com.monoflac.remote

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.view.KeyEvent
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.core.content.ContextCompat
import com.monoflac.remote.data.OutputMode
import com.monoflac.remote.ui.MainViewModel
import com.monoflac.remote.ui.MonoFlacRemoteApp
import com.monoflac.remote.ui.MonoFlacTheme

class MainActivity : ComponentActivity() {
    private val vm: MainViewModel by viewModels()

    private val notifPermissionLauncher = registerForActivityResult(
        ActivityResultContracts.RequestPermission()
    ) { /* Notification provider picks up permission dynamically */ }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
            ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) !=
            PackageManager.PERMISSION_GRANTED
        ) {
            notifPermissionLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
        }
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
            vm.requestPairingFromIntent(data)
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
