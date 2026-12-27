package com.monoflac.remote.ui

import android.Manifest
import android.content.pm.PackageManager
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageAnalysis
import androidx.camera.core.Preview
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.camera.view.PreviewView
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.google.zxing.*
import com.google.zxing.common.HybridBinarizer
import java.nio.ByteBuffer
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference

/**
 * Copies the CameraX Y-plane into a tightly packed width*height byte array,
 * handling rowStride padding and non-unit pixelStride present on Xiaomi/Samsung/Qualcomm devices.
 */
internal fun extractTightYPlane(
    buf: ByteBuffer,
    width: Int,
    height: Int,
    rowStride: Int,
    pixelStride: Int
): ByteArray {
    val out = ByteArray(width * height)
    val dup = buf.duplicate()
    val basePos = dup.position()
    val limit = dup.limit()
    if (pixelStride == 1 && rowStride == width) {
        val copyLen = minOf(out.size, limit - basePos)
        dup.get(out, 0, copyLen)
        return out
    }
    var dstOffset = 0
    for (row in 0 until height) {
        val rowStart = basePos + row * rowStride
        if (rowStart >= limit) break
        if (pixelStride == 1) {
            val copyLen = minOf(width, limit - rowStart)
            dup.position(rowStart)
            dup.get(out, dstOffset, copyLen)
        } else {
            for (col in 0 until width) {
                val srcIdx = rowStart + col * pixelStride
                if (srcIdx >= limit) break
                out[dstOffset + col] = dup.get(srcIdx)
            }
        }
        dstOffset += width
    }
    return out
}

@Composable
fun QrScannerScreen(
    onScanned: (String) -> Unit,
    onClose: () -> Unit
) {
    val context = LocalContext.current
    val lifecycleOwner = LocalLifecycleOwner.current
    var hasPermission by remember {
        mutableStateOf(
            ContextCompat.checkSelfPermission(context, Manifest.permission.CAMERA) ==
                PackageManager.PERMISSION_GRANTED
        )
    }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) {
        hasPermission = it
    }

    LaunchedEffect(Unit) {
        if (!hasPermission) launcher.launch(Manifest.permission.CAMERA)
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(MonoColors.Background)
    ) {
        if (hasPermission) {
            val handled = remember { AtomicBoolean(false) }
            val disposed = remember { AtomicBoolean(false) }
            val cameraProviderRef = remember { AtomicReference<ProcessCameraProvider?>(null) }
            val executor = remember { Executors.newSingleThreadExecutor() }
            DisposableEffect(Unit) {
                onDispose {
                    disposed.set(true)
                    runCatching { cameraProviderRef.getAndSet(null)?.unbindAll() }
                    executor.shutdown()
                }
            }

            AndroidView(
                modifier = Modifier.fillMaxSize(),
                factory = { ctx ->
                    val previewView = PreviewView(ctx)
                    val cameraFuture = ProcessCameraProvider.getInstance(ctx)
                    cameraFuture.addListener({
                        if (disposed.get()) return@addListener
                        val provider = runCatching { cameraFuture.get() }.getOrNull() ?: return@addListener
                        cameraProviderRef.set(provider)
                        val preview = Preview.Builder().build().also {
                            it.setSurfaceProvider(previewView.surfaceProvider)
                        }
                        val analysis = ImageAnalysis.Builder()
                            .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
                            .build()
                        val reader = MultiFormatReader().apply {
                            setHints(mapOf(DecodeHintType.POSSIBLE_FORMATS to listOf(BarcodeFormat.QR_CODE)))
                        }
                        analysis.setAnalyzer(executor) { proxy ->
                            try {
                                if (handled.get() || disposed.get()) return@setAnalyzer
                                val plane = proxy.planes.firstOrNull() ?: return@setAnalyzer
                                val bytes = extractTightYPlane(
                                    buf = plane.buffer,
                                    width = proxy.width,
                                    height = proxy.height,
                                    rowStride = plane.rowStride,
                                    pixelStride = plane.pixelStride
                                )
                                val src = PlanarYUVLuminanceSource(
                                    bytes, proxy.width, proxy.height, 0, 0, proxy.width, proxy.height, false
                                )
                                val bitmap = BinaryBitmap(HybridBinarizer(src))
                                val result = runCatching { reader.decodeWithState(bitmap) }.getOrNull()
                                val text = result?.text
                                if (!text.isNullOrBlank() && handled.compareAndSet(false, true)) {
                                    previewView.post { onScanned(text) }
                                }
                            } finally {
                                reader.reset()
                                proxy.close()
                            }
                        }
                        runCatching {
                            provider.unbindAll()
                            provider.bindToLifecycle(
                                lifecycleOwner,
                                CameraSelector.DEFAULT_BACK_CAMERA,
                                preview,
                                analysis
                            )
                        }
                    }, ContextCompat.getMainExecutor(ctx))
                    previewView
                }
            )
        } else {
            Text(
                "Camera permission is required to scan the MonoFLAC QR code.",
                color = MonoColors.TextSecondary,
                modifier = Modifier.align(Alignment.Center).padding(24.dp)
            )
        }

        Surface(
            color = MonoColors.Surface.copy(alpha = 0.92f),
            shape = RoundedCornerShape(14.dp),
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .padding(24.dp)
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.padding(horizontal = 16.dp, vertical = 10.dp)
            ) {
                Text("Point at MonoFLAC Remote QR", color = MonoColors.TextPrimary)
                Spacer(Modifier.width(12.dp))
                TextButton(onClick = onClose) {
                    Text("Cancel", color = MonoColors.Accent)
                }
            }
        }
    }
}
