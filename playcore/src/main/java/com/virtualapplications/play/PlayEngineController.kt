package com.virtualapplications.play

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.view.Surface
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.io.FileOutputStream
import java.util.zip.ZipInputStream

data class PlayPerfConfig(
    val useVulkan: Boolean = false,
    val resFactor: Int = 1,
    val bilinearFilter: Boolean = false,
    val widescreen: Boolean = false,
    val limitFramerate: Boolean = true,
    val audioEnabled: Boolean = true,
    val ramReads: Boolean = true
)

data class PlayStatsSnapshot(
    val initialized: Boolean = false,
    val hasGame: Boolean = false,
    val running: Boolean = false,
    val title: String = "Sin disco PS2 cargado",
    val frames: Int = 0,
    val drawCalls: Int = 0,
    val backendLabel: String = "GLES3",
    val resFactor: Int = 1
)

/**
 * Thread-safe Kotlin bridge to the Play! (libPlay.so, BSD) native PS2 engine.
 * Handles HLE BIOS boot, ISO/CSO/CHD/ISZ/ELF streaming over SAF URIs, SurfaceView
 * OpenGL ES 3.0 / Vulkan switching, SoC performance preferences, and DualShock 2 I/O.
 */
object PlayEngineController {
    @Volatile
    var isInitialized: Boolean = false
        private set

    @Volatile
    var hasLoadedGame: Boolean = false
        private set

    @Volatile
    var isRunning: Boolean = false
        private set

    @Volatile
    var loadedTitle: String = "Sin disco PS2 cargado"
        private set

    @Volatile
    private var lastPerf: PlayPerfConfig = PlayPerfConfig()

    @Volatile
    private var currentSurface: Surface? = null

    private val lock = Any()

    fun ensureInitialized(context: Context): Boolean = synchronized(lock) {
        if (isInitialized) return true
        return try {
            val appCtx = context.applicationContext
            NativeInterop.setFilesDirPath(appCtx.filesDir.absolutePath)
            NativeInterop.setCacheDirPath(appCtx.cacheDir.absolutePath)
            NativeInterop.setAssetManager(appCtx.assets)
            NativeInterop.setContentResolver(appCtx.contentResolver)

            if (!NativeInterop.isVirtualMachineCreated()) {
                NativeInterop.createVirtualMachine()
            }

            SettingsManager.registerPreferenceBoolean("renderer.opengl.forcebilineartextures", false)
            SettingsManager.registerPreferenceBoolean("ps2.limitframerate", true)
            SettingsManager.registerPreferenceBoolean("renderer.widescreen", false)
            SettingsManager.registerPreferenceBoolean("renderer.ramreads.enabled", true)

            isInitialized = true
            applyPreferences(lastPerf)
            true
        } catch (t: Throwable) {
            false
        }
    }

    fun applyPreferences(cfg: PlayPerfConfig) {
        lastPerf = cfg
        if (!isInitialized) return
        synchronized(lock) {
            SettingsManager.setPreferenceInteger("video.gshandler", if (cfg.useVulkan) 1 else 0)
            SettingsManager.setPreferenceInteger("renderer.opengl.resfactor", cfg.resFactor.coerceIn(1, 3))
            SettingsManager.setPreferenceBoolean("renderer.opengl.forcebilineartextures", cfg.bilinearFilter)
            SettingsManager.setPreferenceBoolean("renderer.widescreen", cfg.widescreen)
            SettingsManager.setPreferenceBoolean("ps2.limitframerate", cfg.limitFramerate)
            SettingsManager.setPreferenceBoolean("audio.enableoutput", cfg.audioEnabled)
            SettingsManager.setPreferenceBoolean("renderer.ramreads.enabled", cfg.ramReads)
            SettingsManager.setPreferenceInteger("renderer.presentationmode", 1) // Fit
            SettingsManager.save()
            NativeInterop.notifyPreferencesChanged()

            val surf = currentSurface
            if (surf != null && surf.isValid && hasLoadedGame) {
                NativeInterop.setupGsHandler(surf)
            }
        }
    }

    fun attachSurface(surface: Surface?) {
        synchronized(lock) {
            if (!isInitialized) {
                if (surface != null && surface.isValid) currentSurface = surface
                return
            }
            if (surface != null && surface.isValid) {
                currentSurface = surface
                if (hasLoadedGame) {
                    try { NativeInterop.setupGsHandler(surface) } catch (_: Throwable) {}
                }
            }
        }
    }

    fun detachSurface() {
        synchronized(lock) {
            currentSurface = null
            if (isInitialized && isRunning) {
                NativeInterop.pauseVirtualMachine()
                isRunning = false
            }
        }
    }

    fun resume() {
        if (!isInitialized || !hasLoadedGame) return
        val surf = currentSurface
        if (surf == null || !surf.isValid) return
        synchronized(lock) {
            NativeInterop.resumeVirtualMachine()
            isRunning = true
        }
    }

    fun pause() {
        if (!isInitialized) return
        synchronized(lock) {
            if (isRunning) {
                NativeInterop.pauseVirtualMachine()
                isRunning = false
            }
        }
    }

    fun setAudioMuted(muted: Boolean) {
        if (!isInitialized) return
        synchronized(lock) {
            lastPerf = lastPerf.copy(audioEnabled = !muted)
            SettingsManager.setPreferenceBoolean("audio.enableoutput", !muted)
            NativeInterop.notifyPreferencesChanged()
        }
    }

    fun saveState(slot: Int = 1): Boolean {
        if (!isInitialized || !hasLoadedGame) return false
        return try {
            NativeInterop.saveState(slot)
            true
        } catch (_: Throwable) {
            false
        }
    }

    fun loadState(slot: Int = 1): Boolean {
        if (!isInitialized || !hasLoadedGame) return false
        return try {
            NativeInterop.loadState(slot)
            true
        } catch (_: Throwable) {
            false
        }
    }

    fun resetCurrentGame(): Pair<Boolean, String> {
        val prevPath = currentGamePath ?: return false to "No hay disco cargado"
        return launchPath(prevPath, loadedTitle)
    }

    @Volatile
    private var currentGamePath: String? = null

    suspend fun launchFromUri(context: Context, uri: Uri, displayName: String): Pair<Boolean, String> {
        val res = try {
            launchFromUriIo(context, uri, displayName)
        } catch (t: Throwable) {
            false to "Error al abrir $displayName: ${t.message ?: t.javaClass.simpleName}"
        }
        if (res.first) {
            withContext(Dispatchers.Main) { startRendering() }
        }
        return res
    }

    private suspend fun launchFromUriIo(context: Context, uri: Uri, displayName: String): Pair<Boolean, String> =
        withContext(Dispatchers.IO) {
            if (!ensureInitialized(context)) {
                return@withContext false to "No se pudo inicializar libPlay.so."
            }

            runCatching {
                context.contentResolver.takePersistableUriPermission(
                    uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION
                )
            }

            val lower = displayName.lowercase()
            if (lower.endsWith(".7z") || lower.endsWith(".rar")) {
                return@withContext false to "Descomprime $displayName (.7z/.rar) a .iso/.cso/.chd primero (o usa .zip)."
            }

            val magic = ByteArray(4)
            val isZip = context.contentResolver.openInputStream(uri)?.use {
                it.read(magic) == 4 && magic[0] == 'P'.code.toByte() && magic[1] == 'K'.code.toByte()
            } ?: false

            var targetPath = uri.toString()
            var bootTitle = displayName

            if (lower.endsWith(".zip") || isZip) {
                val extracted = extractDiscFromZip(context, uri)
                    ?: return@withContext false to "El archivo .zip no contiene ningún .iso, .cso, .chd, .isz o .elf válido."
                targetPath = extracted.absolutePath
                bootTitle = extracted.name
            } else {
                val ext = lower.substringAfterLast('.', "")
                val needsExtCopy = ext in setOf("chd", "cso", "isz", "cue", "mds", "elf") &&
                    !targetPath.lowercase().endsWith(".$ext")
                if (needsExtCopy) {
                    val dst = File(context.cacheDir, "play_boot_image.$ext")
                    context.contentResolver.openInputStream(uri)?.use { input ->
                        FileOutputStream(dst).use { output ->
                            input.copyTo(output, bufferSize = 64 * 1024)
                        }
                    } ?: return@withContext false to "No se pudo leer $displayName."
                    targetPath = dst.absolutePath
                }
            }

            bootOnly(targetPath, bootTitle)
        }

    /** Boots the disc image / ELF (no GS handler, no resume). Safe to call from any thread. */
    private fun bootOnly(path: String, title: String): Pair<Boolean, String> = synchronized(lock) {
        return try {
            pause()
            if (BootablesInterop.IsBootableExecutablePath(path) || path.lowercase().endsWith(".elf")) {
                NativeInterop.loadElf(path)
            } else {
                NativeInterop.bootDiskImage(path)
            }
            currentGamePath = path
            loadedTitle = title
            hasLoadedGame = true
            StatsManager.clearStats()
            true to "Play! inició: $title"
        } catch (t: Throwable) {
            hasLoadedGame = false
            isRunning = false
            false to "Error al arrancar disco: ${t.message ?: t.javaClass.simpleName}"
        }
    }

    /** Creates the GS handler on the current (Main) thread and resumes the VM. */
    private fun startRendering() = synchronized(lock) {
        try {
            val surf = currentSurface
            if (hasLoadedGame && surf != null && surf.isValid) {
                NativeInterop.setupGsHandler(surf)
                NativeInterop.resumeVirtualMachine()
                isRunning = true
            }
        } catch (_: Throwable) {
            isRunning = false
        }
    }

    private fun launchPath(path: String, title: String): Pair<Boolean, String> {
        val r = bootOnly(path, title)
        if (r.first) startRendering()
        return r
    }

    private fun extractDiscFromZip(context: Context, uri: Uri): File? {
        val supported = listOf(".iso", ".cso", ".chd", ".isz", ".elf")
        context.contentResolver.openInputStream(uri)?.use { raw ->
            ZipInputStream(raw).use { zis ->
                var entry = zis.nextEntry
                while (entry != null) {
                    if (!entry.isDirectory) {
                        val ename = entry.name.substringAfterLast('/')
                        val elower = ename.lowercase()
                        if (supported.any { elower.endsWith(it) }) {
                            val outFile = File(context.cacheDir, "play_zip_$ename")
                            FileOutputStream(outFile).use { fos ->
                                val buf = ByteArray(64 * 1024)
                                while (true) {
                                    val n = zis.read(buf)
                                    if (n <= 0) break
                                    fos.write(buf, 0, n)
                                }
                            }
                            return outFile
                        }
                    }
                    entry = zis.nextEntry
                }
            }
        }
        return null
    }

    fun pollStats(): PlayStatsSnapshot {
        if (!isInitialized) return PlayStatsSnapshot()
        val frames = StatsManager.getFrames()
        val draws = StatsManager.getDrawCalls()
        StatsManager.clearStats()
        return PlayStatsSnapshot(
            initialized = true,
            hasGame = hasLoadedGame,
            running = isRunning,
            title = loadedTitle,
            frames = frames,
            drawCalls = draws,
            backendLabel = if (lastPerf.useVulkan) "Vulkan" else "GLES3",
            resFactor = lastPerf.resFactor
        )
    }

    fun setButton(buttonConst: Int, pressed: Boolean) {
        if (!isInitialized) return
        InputManager.setButtonState(buttonConst, pressed)
    }

    fun setAnalogAxis(axisConst: Int, value: Float) {
        if (!isInitialized) return
        InputManager.setAxisState(axisConst, value.coerceIn(-1f, 1f))
    }
}
