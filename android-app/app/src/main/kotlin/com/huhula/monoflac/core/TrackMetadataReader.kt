package com.huhula.monoflac.core

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.media.MediaExtractor
import android.media.MediaFormat
import android.media.MediaMetadataRetriever
import android.net.Uri
import android.provider.OpenableColumns
import java.io.BufferedReader
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.InputStreamReader

object TrackMetadataReader {

    fun readTrack(context: Context, uri: Uri): TrackItem {
        var title = "Unknown Title"
        var artist = "Unknown Artist"
        var album = "Unknown Album"
        var durationMs = 0L
        var bitrate = 0
        var sampleRate = 44100
        var bitDepth = 16
        var fileSize = 0L
        var lrcContent: String? = null
        var artworkPath: String? = null
        var rawDisplayName: String? = null

        // 1. Query ContentResolver for display name & size
        try {
            context.contentResolver.query(uri, null, null, null, null)?.use { cursor ->
                val nameIndex = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                val sizeIndex = cursor.getColumnIndex(OpenableColumns.SIZE)
                if (cursor.moveToFirst()) {
                    if (nameIndex != -1) {
                        val name = cursor.getString(nameIndex)
                        if (!name.isNullOrBlank()) {
                            rawDisplayName = name
                            val dot = name.lastIndexOf('.')
                            title = if (dot > 0) name.substring(0, dot) else name
                        }
                    }
                    if (sizeIndex != -1) {
                        fileSize = cursor.getLong(sizeIndex)
                    }
                }
            }
        } catch (_: Exception) {}

        // 2. Query MediaMetadataRetriever (Tags, duration, embedded picture)
        val retriever = MediaMetadataRetriever()
        var embeddedPic: ByteArray? = null
        try {
            retriever.setDataSource(context, uri)
            val rTitle = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_TITLE)
            if (!rTitle.isNullOrBlank()) title = rTitle

            val rArtist = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_ARTIST)
            if (!rArtist.isNullOrBlank()) artist = rArtist

            val rAlbum = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_ALBUM)
            if (!rAlbum.isNullOrBlank()) album = rAlbum

            val rDur = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION)?.toLongOrNull()
            if (rDur != null && rDur > 0) durationMs = rDur

            val rBitrate = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_BITRATE)?.toIntOrNull()
            if (rBitrate != null && rBitrate > 0) bitrate = rBitrate

            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.Q) {
                retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_SAMPLERATE)?.toIntOrNull()?.let {
                    if (it > 0) sampleRate = it
                }
            }
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.S) {
                retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_BITS_PER_SAMPLE)?.toIntOrNull()?.let {
                    if (it > 0) bitDepth = it
                }
            }

            embeddedPic = retriever.embeddedPicture
        } catch (_: Exception) {
        } finally {
            try { retriever.release() } catch (_: Exception) {}
        }

        // 3. Fallback extraction of audio sample rate & channel count via MediaExtractor
        if (sampleRate == 44100 || bitDepth == 16) {
            val extractor = MediaExtractor()
            try {
                extractor.setDataSource(context, uri, null)
                for (i in 0 until extractor.trackCount) {
                    val format = extractor.getTrackFormat(i)
                    val mime = format.getString(MediaFormat.KEY_MIME) ?: ""
                    if (mime.startsWith("audio/")) {
                        if (format.containsKey(MediaFormat.KEY_SAMPLE_RATE)) {
                            sampleRate = format.getInteger(MediaFormat.KEY_SAMPLE_RATE)
                        }
                        if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.N &&
                            format.containsKey(MediaFormat.KEY_PCM_ENCODING)
                        ) {
                            val enc = format.getInteger(MediaFormat.KEY_PCM_ENCODING)
                            bitDepth = when (enc) {
                                android.media.AudioFormat.ENCODING_PCM_8BIT -> 8
                                android.media.AudioFormat.ENCODING_PCM_16BIT -> 16
                                android.media.AudioFormat.ENCODING_PCM_24BIT_PACKED -> 24
                                android.media.AudioFormat.ENCODING_PCM_32BIT -> 32
                                android.media.AudioFormat.ENCODING_PCM_FLOAT -> 32
                                else -> 16
                            }
                        }
                        break
                    }
                }
            } catch (_: Exception) {
            } finally {
                try { extractor.release() } catch (_: Exception) {}
            }
        }

        // 4. Extract embedded Vorbis comment lyrics and FLAC picture block
        try {
            context.contentResolver.openInputStream(uri)?.use { stream ->
                val (vorbisLyrics, flacPic) = FlacTagParser.extractFromFlacStream(stream)
                if (vorbisLyrics != null) {
                    lrcContent = vorbisLyrics
                }
                if (embeddedPic == null && flacPic != null) {
                    embeddedPic = flacPic
                }
            }
        } catch (_: Exception) {}

        // Persist album artwork to app internal storage (filesDir/artwork)
        if (embeddedPic != null && embeddedPic.isNotEmpty()) {
            try {
                val artDir = File(context.filesDir, "artwork")
                if (!artDir.exists()) artDir.mkdirs()
                val artFile = File(artDir, "art_${Math.abs(uri.toString().hashCode())}.jpg")
                FileOutputStream(artFile).use { out ->
                    out.write(embeddedPic)
                }
                artworkPath = artFile.absolutePath
            } catch (_: Exception) {}
        }

        // If bitrate not retrieved, calculate from size and duration
        if (bitrate == 0 && fileSize > 0 && durationMs > 0) {
            bitrate = ((fileSize * 8 * 1000) / durationMs).toInt()
        }

        return TrackItem(
            uri = uri.toString(),
            title = title,
            artist = artist,
            album = album,
            durationMs = durationMs,
            sampleRate = sampleRate,
            bitDepth = bitDepth,
            bitrate = bitrate,
            fileSize = fileSize,
            lrcContent = lrcContent,
            artworkPath = artworkPath
        )
    }

    fun readLrcFromUri(context: Context, uri: Uri): String? {
        return try {
            context.contentResolver.openInputStream(uri)?.use { inputStream ->
                BufferedReader(InputStreamReader(inputStream, Charsets.UTF_8)).readText()
            }
        } catch (_: Exception) {
            null
        }
    }

    fun getArtworkBytes(track: TrackItem, maxDimension: Int = 512): ByteArray? {
        val path = track.artworkPath ?: return null
        return try {
            val file = File(path)
            if (!file.exists()) return null

            if (maxDimension <= 0) {
                return file.readBytes()
            }

            // Downsample thumbnail to avoid Binder TransactionTooLargeException
            val options = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeFile(file.absolutePath, options)
            var sampleSize = 1
            while (options.outWidth / sampleSize > maxDimension * 2 || options.outHeight / sampleSize > maxDimension * 2) {
                sampleSize *= 2
            }

            val decodeOpts = BitmapFactory.Options().apply { inSampleSize = sampleSize }
            val origBmp = BitmapFactory.decodeFile(file.absolutePath, decodeOpts) ?: return null

            val width = origBmp.width
            val height = origBmp.height
            val scale = minOf(maxDimension.toFloat() / width, maxDimension.toFloat() / height, 1.0f)
            val finalBmp = if (scale < 1.0f) {
                Bitmap.createScaledBitmap(origBmp, (width * scale).toInt(), (height * scale).toInt(), true)
            } else {
                origBmp
            }

            val baos = ByteArrayOutputStream()
            finalBmp.compress(Bitmap.CompressFormat.JPEG, 80, baos)
            baos.toByteArray()
        } catch (_: Exception) {
            null
        }
    }
}
