package com.ps2droid.emu

import android.content.Context
import android.content.res.Configuration
import android.net.Uri
import android.opengl.GLSurfaceView
import android.os.Bundle
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.VolumeOff
import androidx.compose.material.icons.automirrored.filled.VolumeUp
import androidx.compose.material.icons.filled.BugReport
import androidx.compose.material.icons.filled.FolderOpen
import androidx.compose.material.icons.filled.Memory
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.Restore
import androidx.compose.material.icons.filled.Save
import androidx.compose.material.icons.filled.SkipNext
import androidx.compose.material.icons.filled.Speed
import androidx.compose.material.icons.filled.SportsEsports
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import com.virtualapplications.play.InputManagerConstants
import com.virtualapplications.play.PlayEngineController
import com.virtualapplications.play.PlayPerfConfig
import com.virtualapplications.play.PlayStatsSnapshot
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.util.zip.ZipInputStream

private val BgObsidian = Color(0xFF070B14)
private val CardSurface = Color(0xFF101829)
private val PsBlue = Color(0xFF2979FF)
private val PsCyan = Color(0xFF00E5FF)
private val PsGreen = Color(0xFF22C55E)
private val BorderSubtle = Color(0xFF223152)

enum class EngineMode(val label: String) {
    PLAY("Play! · ISOs"),
    EDU("Edu · C++20")
}

class MainActivity : ComponentActivity() {
    private var padMask = 0

    @Volatile
    private var currentEngineMode: EngineMode = EngineMode.PLAY

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        installCrashLogger()
        window.addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        runCatching { if ((getSystemService(android.content.Context.POWER_SERVICE) as android.os.PowerManager).isSustainedPerformanceModeSupported) window.setSustainedPerformanceMode(true) }
        showPreviousCrashIfAny()
        PlayEngineController.ensureInitialized(this)
        NativeEmulator.nativeInit()
        // Edu Core starts paused & muted while Play! Real-Game Core is active by default
        NativeEmulator.nativeSetPaused(true)
        NativeEmulator.nativeSetAudioMuted(true)

        setContent {
            MaterialTheme(
                colorScheme = darkColorScheme(
                    primary = PsBlue,
                    secondary = PsCyan,
                    background = BgObsidian,
                    surface = CardSurface,
                    onBackground = Color.White,
                    onSurface = Color(0xFFE6EEFF)
                )
            ) {
                PS2EmulatorScreen(
                    onEngineChanged = { mode -> currentEngineMode = mode },
                    onButtonChanged = { bit, pressed -> updatePadBit(bit, pressed) }
                )
            }
        }
    }

    private fun installCrashLogger() {
        val prev = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { t, e ->
            runCatching {
                java.io.File(filesDir, "last_crash.txt").writeText(
                    "Thread: ${t.name}\n" + android.util.Log.getStackTraceString(e)
                )
            }
            prev?.uncaughtException(t, e)
        }
    }

    private fun showPreviousCrashIfAny() {
        val f = java.io.File(filesDir, "last_crash.txt")
        if (!f.exists()) return
        val text = runCatching { f.readText().take(3000) }.getOrDefault("")
        f.delete()
        if (text.isBlank()) return
        android.app.AlertDialog.Builder(this)
            .setTitle("PS2Droid se cerró inesperadamente")
            .setMessage(text)
            .setPositiveButton("OK", null)
            .show()
    }

    override fun onPause() {
        super.onPause()
        PlayEngineController.pause()
        NativeEmulator.nativeSetAudioMuted(true)
        if (currentEngineMode == EngineMode.EDU) NativeEmulator.nativeSetAudioActive(false)
    }

    override fun onResume() {
        super.onResume()
        if (currentEngineMode == EngineMode.EDU) {
            NativeEmulator.nativeSetAudioActive(true)
            NativeEmulator.nativeSetAudioMuted(false)
        } else {
            PlayEngineController.resume()
        }
    }

    override fun onDestroy() {
        super.onDestroy()
        if (isFinishing) {
            PlayEngineController.detachSurface()
            NativeEmulator.nativeDestroy()
        }
    }

    private fun updatePadBit(bit: Int, pressed: Boolean) {
        padMask = if (pressed) (padMask or bit) else (padMask and bit.inv())
        NativeEmulator.nativeSetPadButtons(padMask)
        GamepadButtons.toPlayButton(bit)?.let { playBtn ->
            PlayEngineController.setButton(playBtn, pressed)
        }
    }

    private fun mapKeyCode(keyCode: Int): Int? = when (keyCode) {
        KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_W -> GamepadButtons.UP
        KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_S -> GamepadButtons.DOWN
        KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_A -> GamepadButtons.LEFT
        KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_D -> GamepadButtons.RIGHT
        KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_J -> GamepadButtons.CROSS
        KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_K -> GamepadButtons.CIRCLE
        KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_U -> GamepadButtons.SQUARE
        KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_I -> GamepadButtons.TRIANGLE
        KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_ENTER -> GamepadButtons.START
        KeyEvent.KEYCODE_BUTTON_SELECT -> GamepadButtons.SELECT
        KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_Q -> GamepadButtons.L1
        KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_E -> GamepadButtons.R1
        KeyEvent.KEYCODE_BUTTON_L2 -> GamepadButtons.L2
        KeyEvent.KEYCODE_BUTTON_R2 -> GamepadButtons.R2
        KeyEvent.KEYCODE_BUTTON_THUMBL -> GamepadButtons.L3
        KeyEvent.KEYCODE_BUTTON_THUMBR -> GamepadButtons.R3
        else -> null
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent?): Boolean {
        val bit = mapKeyCode(keyCode)
        if (bit != null) {
            updatePadBit(bit, true)
            return true
        }
        return super.onKeyDown(keyCode, event)
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent?): Boolean {
        val bit = mapKeyCode(keyCode)
        if (bit != null) {
            updatePadBit(bit, false)
            return true
        }
        return super.onKeyUp(keyCode, event)
    }

    override fun onGenericMotionEvent(event: MotionEvent?): Boolean {
        if (event != null && event.actionMasked == MotionEvent.ACTION_MOVE) {
            PlayEngineController.setAnalogAxis(
                InputManagerConstants.ANALOG_LEFT_X,
                event.getAxisValue(MotionEvent.AXIS_X)
            )
            PlayEngineController.setAnalogAxis(
                InputManagerConstants.ANALOG_LEFT_Y,
                event.getAxisValue(MotionEvent.AXIS_Y)
            )
            PlayEngineController.setAnalogAxis(
                InputManagerConstants.ANALOG_RIGHT_X,
                event.getAxisValue(MotionEvent.AXIS_Z)
            )
            PlayEngineController.setAnalogAxis(
                InputManagerConstants.ANALOG_RIGHT_Y,
                event.getAxisValue(MotionEvent.AXIS_RZ)
            )
        }
        return super.onGenericMotionEvent(event)
    }
}

private suspend fun loadEduGameFromUri(context: Context, uri: Uri, displayName: String): Pair<Boolean, String> =
    withContext(Dispatchers.IO) {
        val lower = displayName.lowercase()
        if (lower.endsWith(".7z") || lower.endsWith(".rar") || lower.endsWith(".chd") || lower.endsWith(".cso")) {
            return@withContext false to "En Edu Core usa .iso/.elf/.zip; para .chd/.cso usa el motor Play!."
        }

        val magic = ByteArray(4)
        val isZip = context.contentResolver.openInputStream(uri)?.use {
            it.read(magic) == 4 && magic[0] == 'P'.code.toByte() && magic[1] == 'K'.code.toByte()
        } ?: false

        if (lower.endsWith(".zip") || isZip) {
            context.contentResolver.openInputStream(uri)?.use { raw ->
                ZipInputStream(raw).use { zis ->
                    var entry = zis.nextEntry
                    while (entry != null) {
                        if (!entry.isDirectory) {
                            val ename = entry.name.substringAfterLast('/')
                            val elower = ename.lowercase()
                            if (elower.endsWith(".iso")) {
                                val tmpIso = File(context.cacheDir, "edu_streamed_disc.iso")
                                FileOutputStream(tmpIso).use { fos ->
                                    val buf = ByteArray(64 * 1024)
                                    while (true) {
                                        val n = zis.read(buf)
                                        if (n <= 0) break
                                        fos.write(buf, 0, n)
                                    }
                                }
                                ParcelFileDescriptor.open(tmpIso, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                                    val res = NativeEmulator.nativeLoadIsoFd(pfd.fd, ename)
                                    tmpIso.delete()
                                    return@withContext (res == "OK") to if (res == "OK") "Edu Core ISO: $ename" else "Error ISO: $res"
                                }
                            } else if (elower.endsWith(".elf")) {
                                val bytes = zis.readBytes()
                                val res = NativeEmulator.nativeLoadElf(bytes, ename)
                                return@withContext (res == "OK") to if (res == "OK") "Edu Core ELF: $ename" else "Error ELF: $res"
                            }
                        }
                        entry = zis.nextEntry
                    }
                }
            }
            return@withContext false to "El .zip no contiene ningún archivo .iso o .elf."
        }

        if (lower.endsWith(".iso")) {
            val pfd = context.contentResolver.openFileDescriptor(uri, "r")
                ?: return@withContext false to "No se pudo abrir el descriptor del ISO."
            pfd.use {
                val res = NativeEmulator.nativeLoadIsoFd(it.fd, displayName)
                return@withContext (res == "OK") to if (res == "OK") "Edu Core ISO: $displayName" else "Error ISO: $res"
            }
        }

        val bytes = context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
            ?: return@withContext false to "No se pudo leer $displayName"
        val res = NativeEmulator.nativeLoadElf(bytes, displayName)
        return@withContext (res == "OK") to if (res == "OK") "Edu Core ELF: $displayName" else "Error ELF: $res"
    }

private suspend fun loadBiosFromUri(context: Context, uri: Uri, displayName: String): Pair<Boolean, String> =
    withContext(Dispatchers.IO) {
        val lower = displayName.lowercase()
        if (lower.endsWith(".7z") || lower.endsWith(".rar")) {
            return@withContext false to "Descomprime el archivo .7z/.rar a .bin o .zip primero."
        }

        val rawBytes = context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
            ?: return@withContext false to "No se pudo leer el archivo BIOS."

        val isZip = lower.endsWith(".zip") ||
            (rawBytes.size >= 4 && rawBytes[0] == 'P'.code.toByte() && rawBytes[1] == 'K'.code.toByte())

        if (isZip) {
            ZipInputStream(rawBytes.inputStream()).use { zis ->
                var bestName: String? = null
                var bestBytes: ByteArray? = null
                var entry = zis.nextEntry
                while (entry != null) {
                    if (!entry.isDirectory) {
                        val ename = entry.name.substringAfterLast('/')
                        val elower = ename.lowercase()
                        if (elower.endsWith(".bin") || elower.endsWith(".rom") || elower.endsWith(".bios") || !elower.contains('.')) {
                            val baos = ByteArrayOutputStream()
                            val buf = ByteArray(16 * 1024)
                            while (true) {
                                val n = zis.read(buf)
                                if (n <= 0) break
                                baos.write(buf, 0, n)
                                if (baos.size() > 4 * 1024 * 1024 + 1024) break
                            }
                            val data = baos.toByteArray()
                            if (data.size in (64 * 1024)..(4 * 1024 * 1024)) {
                                bestName = ename
                                bestBytes = data
                                break
                            }
                        }
                    }
                    entry = zis.nextEntry
                }
                if (bestBytes != null && bestName != null) {
                    val ok = NativeEmulator.nativeLoadBios(bestBytes, bestName)
                    return@withContext ok to if (ok) "BIOS verificada (Edu Core): $bestName" else "El archivo dentro del .zip no es una BIOS PS2 válida."
                }
            }
            return@withContext false to "No se encontró una BIOS .bin (512KB–4MB) dentro de $displayName."
        }

        val ok = NativeEmulator.nativeLoadBios(rawBytes, displayName)
        return@withContext ok to if (ok) "BIOS verificada (Edu Core): $displayName" else "Archivo BIOS inválido (.bin 512KB–4MB o .zip)."
    }

@Composable
fun PS2EmulatorScreen(
    onEngineChanged: (EngineMode) -> Unit,
    onButtonChanged: (bit: Int, pressed: Boolean) -> Unit
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val isLandscape = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE
    val vulkanSupported = remember { supportsVulkanHardware(context) }

    var engineMode by remember { mutableStateOf(EngineMode.PLAY) }
    var eduPaused by remember { mutableStateOf(false) }
    var playPaused by remember { mutableStateOf(false) }
    var audioMuted by remember { mutableStateOf(false) }
    var showDebugger by remember { mutableStateOf(true) }
    var showSocSheet by remember { mutableStateOf(false) }
    var isLoadingFile by remember { mutableStateOf(false) }

    var eduSnapshot by remember { mutableStateOf(DebugSnapshotUi()) }
    var playStats by remember { mutableStateOf(PlayStatsSnapshot()) }

    var detectedHw by remember {
        mutableStateOf(SocDetector.detect("Hardware Android", "OpenGL ES 3.0"))
    }
    var selectedTier by remember { mutableStateOf(detectedHw.tier) }
    var gsThreads by remember { mutableStateOf(detectedHw.tier.gsThreads) }
    var simdNeon by remember { mutableStateOf(detectedHw.tier.simdNeon) }
    var pinBigCores by remember { mutableStateOf(detectedHw.tier.pinBigCores) }
    var filterMode by remember { mutableStateOf(detectedHw.tier.recommendedFilter) }
    var playPerf by remember {
        mutableStateOf(detectedHw.tier.toPlayPerfConfig(vulkanSupported))
    }
    var cpuTopology by remember { mutableStateOf("") }
    var hasAutoApplied by remember { mutableStateOf(false) }

    val eduStateFile = remember { File(context.filesDir, "quick_slot1.ps2state") }

    fun pushEduPerfConfig(
        tier: SocTier = selectedTier,
        threads: Int = gsThreads,
        neon: Boolean = simdNeon,
        pin: Boolean = pinBigCores
    ) {
        NativeEmulator.nativeApplyPerfConfig(
            profileName = tier.displayName,
            gsThreads = threads,
            simdEnabled = neon,
            frameSkip = tier.frameSkip,
            eeBudget = tier.eeCycleBudget,
            pinBigCores = pin
        )
        cpuTopology = NativeEmulator.nativeGetCpuTopology()
    }

    fun pushPlayPerfConfig(cfg: PlayPerfConfig) {
        playPerf = cfg
        PlayEngineController.applyPreferences(cfg.copy(audioEnabled = !audioMuted))
    }

    fun switchEngine(target: EngineMode) {
        if (engineMode == target) return
        engineMode = target
        onEngineChanged(target)
        if (target == EngineMode.PLAY) {
            NativeEmulator.nativeSetPaused(true)
            NativeEmulator.nativeSetAudioMuted(true)
            NativeEmulator.nativeSetAudioActive(false)
            PlayEngineController.setAudioMuted(audioMuted)
            if (!playPaused) PlayEngineController.resume()
        } else {
            PlayEngineController.pause()
            NativeEmulator.nativeSetAudioActive(true)
            NativeEmulator.nativeSetPaused(eduPaused)
            NativeEmulator.nativeSetAudioMuted(audioMuted)
        }
    }

    // Apply initial SoC preset on startup for both cores
    LaunchedEffect(Unit) {
        pushEduPerfConfig(selectedTier, gsThreads, simdNeon, pinBigCores)
        PlayEngineController.applyPreferences(playPerf)
        while (true) {
            if (engineMode == EngineMode.EDU) {
                eduSnapshot = NativeEmulator.parseDebugSummary(NativeEmulator.nativeGetDebugSummary())
            } else {
                playStats = PlayEngineController.pollStats()
            }
            cpuTopology = NativeEmulator.nativeGetCpuTopology()
            delay(150)
        }
    }

    val glRenderer = remember {
        Ps2GlRenderer { vendor, renderer ->
            val hw = SocDetector.detect(vendor, renderer)
            detectedHw = hw
            if (!hasAutoApplied) {
                hasAutoApplied = true
                selectedTier = hw.tier
                gsThreads = hw.tier.gsThreads
                simdNeon = hw.tier.simdNeon
                pinBigCores = hw.tier.pinBigCores
                filterMode = hw.tier.recommendedFilter
                NativeEmulator.nativeApplyPerfConfig(
                    profileName = hw.tier.displayName,
                    gsThreads = hw.tier.gsThreads,
                    simdEnabled = hw.tier.simdNeon,
                    frameSkip = hw.tier.frameSkip,
                    eeBudget = hw.tier.eeCycleBudget,
                    pinBigCores = hw.tier.pinBigCores
                )
            }
        }
    }

    LaunchedEffect(filterMode) {
        glRenderer.filterMode = filterMode
    }

    fun queryDisplayName(uri: Uri, fallback: String): String {
        context.contentResolver.query(uri, null, null, null, null)?.use { cursor ->
            val idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
            if (idx >= 0 && cursor.moveToFirst()) {
                return cursor.getString(idx) ?: fallback
            }
        }
        return fallback
    }

    val gamePicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            val name = queryDisplayName(uri, "disc.iso")
            val lower = name.lowercase()
            isLoadingFile = true
            scope.launch {
                val forcePlay = engineMode == EngineMode.PLAY ||
                    lower.endsWith(".chd") || lower.endsWith(".cso") || lower.endsWith(".isz")
                val (ok, msg) = if (forcePlay) {
                    switchEngine(EngineMode.PLAY)
                    PlayEngineController.launchFromUri(context, uri, name)
                } else {
                    loadEduGameFromUri(context, uri, name)
                }
                isLoadingFile = false
                if (ok) {
                    if (forcePlay) playPaused = false else eduPaused = false
                }
                Toast.makeText(context, msg, if (ok) Toast.LENGTH_SHORT else Toast.LENGTH_LONG).show()
            }
        }
    }

    val biosPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            val name = queryDisplayName(uri, "ps2_bios.bin")
            isLoadingFile = true
            scope.launch {
                val (ok, msg) = loadBiosFromUri(context, uri, name)
                isLoadingFile = false
                Toast.makeText(context, msg, if (ok) Toast.LENGTH_SHORT else Toast.LENGTH_LONG).show()
            }
        }
    }

    fun quickSave() {
        if (engineMode == EngineMode.PLAY) {
            val ok = PlayEngineController.saveState(1)
            Toast.makeText(
                context,
                if (ok) "Estado Play! guardado (Slot 1)" else "Carga un juego primero para guardar",
                Toast.LENGTH_SHORT
            ).show()
        } else {
            val data = NativeEmulator.nativeSaveState()
            if (data.isNotEmpty()) {
                eduStateFile.writeBytes(data)
                val kb = data.size / 1024
                Toast.makeText(context, "Estado Edu guardado ($kb KB)", Toast.LENGTH_SHORT).show()
            }
        }
    }

    fun quickLoad() {
        if (engineMode == EngineMode.PLAY) {
            val ok = PlayEngineController.loadState(1)
            Toast.makeText(
                context,
                if (ok) "Estado Play! restaurado (Slot 1)" else "No hay estado Play! guardado aún",
                Toast.LENGTH_SHORT
            ).show()
        } else {
            if (!eduStateFile.exists()) {
                Toast.makeText(context, "Aún no hay estado Edu guardado", Toast.LENGTH_SHORT).show()
                return
            }
            val ok = NativeEmulator.nativeLoadState(eduStateFile.readBytes())
            Toast.makeText(
                context,
                if (ok) "Estado Edu restaurado" else "Error al cargar el estado",
                Toast.LENGTH_SHORT
            ).show()
        }
    }

    fun togglePause() {
        if (engineMode == EngineMode.PLAY) {
            playPaused = !playPaused
            if (playPaused) PlayEngineController.pause() else PlayEngineController.resume()
        } else {
            eduPaused = !eduPaused
            NativeEmulator.nativeSetPaused(eduPaused)
        }
    }

    fun toggleAudio() {
        audioMuted = !audioMuted
        if (engineMode == EngineMode.PLAY) {
            PlayEngineController.setAudioMuted(audioMuted)
        } else {
            NativeEmulator.nativeSetAudioMuted(audioMuted)
        }
    }

    val activePaused = if (engineMode == EngineMode.PLAY) playPaused else eduPaused

    Surface(
        modifier = Modifier.fillMaxSize(),
        color = BgObsidian
    ) {
        if (isLandscape) {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .windowInsetsPadding(WindowInsets.safeDrawing)
                    .padding(horizontal = 8.dp, vertical = 4.dp)
            ) {
                Ps2DualViewport(
                    engineMode = engineMode,
                    glRenderer = glRenderer,
                    eduSnapshot = eduSnapshot,
                    playStats = playStats,
                    isLoading = isLoadingFile,
                    onPickIso = { gamePicker.launch(arrayOf("*/*")) },
                    onStartDemo = {
                        switchEngine(EngineMode.EDU)
                        NativeEmulator.nativeLoadDemo()
                        eduPaused = false
                    },
                    modifier = Modifier
                        .align(Alignment.Center)
                        .fillMaxHeight()
                        .aspectRatio(640f / 448f)
                )

                // Left controller + core switch column
                Column(
                    modifier = Modifier
                        .align(Alignment.CenterStart)
                        .fillMaxHeight(),
                    verticalArrangement = Arrangement.SpaceBetween
                ) {
                    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                        Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                            SmallActionChip("ISO/CHD", Icons.Default.FolderOpen) {
                                gamePicker.launch(arrayOf("*/*"))
                            }
                            SmallActionChip(
                                if (engineMode == EngineMode.PLAY) "Play!" else "Edu",
                                Icons.Default.SportsEsports
                            ) {
                                switchEngine(if (engineMode == EngineMode.PLAY) EngineMode.EDU else EngineMode.PLAY)
                            }
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                            ShoulderTriggerButton("L2", GamepadButtons.L2, onButtonChanged)
                            ShoulderTriggerButton("L1", GamepadButtons.L1, onButtonChanged)
                        }
                    }
                    DpadCluster(onButtonChanged = onButtonChanged, alpha = 0.78f)
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        PillPadButton("SELECT", GamepadButtons.SELECT, onButtonChanged)
                        PillPadButton("START", GamepadButtons.START, onButtonChanged)
                    }
                }

                // Right actions + face buttons column
                Column(
                    modifier = Modifier
                        .align(Alignment.CenterEnd)
                        .fillMaxHeight(),
                    horizontalAlignment = Alignment.End,
                    verticalArrangement = Arrangement.SpaceBetween
                ) {
                    Column(
                        horizontalAlignment = Alignment.End,
                        verticalArrangement = Arrangement.spacedBy(4.dp)
                    ) {
                        Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                            SmallIconAction(Icons.Default.Save, "Guardar Estado") { quickSave() }
                            SmallIconAction(Icons.Default.Restore, "Cargar Estado") { quickLoad() }
                            SmallIconAction(
                                if (audioMuted) Icons.AutoMirrored.Filled.VolumeOff else Icons.AutoMirrored.Filled.VolumeUp,
                                "Audio"
                            ) { toggleAudio() }
                            SmallIconAction(Icons.Default.Speed, "SoC") { showSocSheet = true }
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                            ShoulderTriggerButton("R1", GamepadButtons.R1, onButtonChanged)
                            ShoulderTriggerButton("R2", GamepadButtons.R2, onButtonChanged)
                        }
                    }
                    FaceButtonCluster(onButtonChanged = onButtonChanged, alpha = 0.78f)
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        SmallIconAction(
                            if (activePaused) Icons.Default.PlayArrow else Icons.Default.Pause,
                            "Pausa"
                        ) { togglePause() }
                        SmallIconAction(Icons.Default.Refresh, "Reiniciar / Demo") {
                            if (engineMode == EngineMode.PLAY) {
                                val (ok, msg) = PlayEngineController.resetCurrentGame()
                                playPaused = false
                                Toast.makeText(context, msg, Toast.LENGTH_SHORT).show()
                            } else {
                                NativeEmulator.nativeLoadDemo()
                                eduPaused = false
                            }
                        }
                    }
                }
            }
        } else {
            // Portrait Layout
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .windowInsetsPadding(WindowInsets.safeDrawing)
                    .padding(horizontal = 12.dp, vertical = 6.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                // Row 1: Brand + Subtitle + Dual-Core Toggle + 3 icon actions
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Column(modifier = Modifier.weight(1f).padding(end = 6.dp)) {
                        Text(
                            text = "PS2Droid",
                            color = Color.White,
                            fontWeight = FontWeight.Bold,
                            fontSize = 16.sp
                        )
                        Text(
                            text = if (engineMode == EngineMode.PLAY) playStats.title else eduSnapshot.title,
                            color = PsCyan,
                            fontSize = 10.5.sp,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                    }

                    Row(
                        horizontalArrangement = Arrangement.spacedBy(5.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        SmallIconAction(
                            if (audioMuted) Icons.AutoMirrored.Filled.VolumeOff else Icons.AutoMirrored.Filled.VolumeUp,
                            "Audio",
                            tint = if (audioMuted) Color(0xFFF87171) else PsCyan
                        ) { toggleAudio() }
                        SmallIconAction(Icons.Default.Speed, "Optimización SoC", tint = PsCyan) {
                            showSocSheet = true
                        }
                        SmallIconAction(
                            Icons.Default.BugReport,
                            "Inspector",
                            bg = if (showDebugger) PsBlue else CardSurface
                        ) { showDebugger = !showDebugger }
                    }
                }

                // Row 2: Dual-Core Selector (Play! Commercial Engine vs PS2Droid Edu Core)
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    EngineMode.entries.forEach { mode ->
                        val active = engineMode == mode
                        Surface(
                            onClick = { switchEngine(mode) },
                            modifier = Modifier.weight(1f),
                            shape = RoundedCornerShape(9.dp),
                            color = if (active) PsBlue.copy(alpha = 0.28f) else CardSurface,
                            border = BorderStroke(1.dp, if (active) PsCyan else BorderSubtle)
                        ) {
                            Row(
                                modifier = Modifier.padding(horizontal = 8.dp, vertical = 6.dp),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.Center
                            ) {
                                Icon(
                                    if (mode == EngineMode.PLAY) Icons.Default.SportsEsports else Icons.Default.Memory,
                                    contentDescription = null,
                                    tint = if (active) PsCyan else Color(0xFF94A3B8),
                                    modifier = Modifier.size(14.dp)
                                )
                                Spacer(Modifier.width(5.dp))
                                Text(
                                    text = mode.label,
                                    color = if (active) Color.White else Color(0xFFCBD5E1),
                                    fontSize = 11.5.sp,
                                    fontWeight = FontWeight.SemiBold,
                                    maxLines = 1
                                )
                            }
                        }
                    }
                }

                // Row 3: Quick file loaders + Demo 3D
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    SmallActionChip(
                        if (engineMode == EngineMode.PLAY) "Abrir ISO / CSO / CHD / ZIP" else "Abrir ELF / ISO / ZIP",
                        Icons.Default.FolderOpen,
                        Modifier.weight(1f)
                    ) {
                        gamePicker.launch(arrayOf("*/*"))
                    }
                    if (engineMode == EngineMode.EDU) {
                        SmallActionChip("BIOS", Icons.Default.FolderOpen) {
                            biosPicker.launch(arrayOf("*/*"))
                        }
                    }
                    SmallActionChip("Demo 3D", Icons.Default.Memory) {
                        switchEngine(EngineMode.EDU)
                        NativeEmulator.nativeLoadDemo()
                        eduPaused = false
                    }
                }

                // PS2 Viewport (Play! OpenGL/Vulkan SurfaceView OR Edu Core GLES3)
                Ps2DualViewport(
                    engineMode = engineMode,
                    glRenderer = glRenderer,
                    eduSnapshot = eduSnapshot,
                    playStats = playStats,
                    isLoading = isLoadingFile,
                    onPickIso = { gamePicker.launch(arrayOf("*/*")) },
                    onStartDemo = {
                        switchEngine(EngineMode.EDU)
                        NativeEmulator.nativeLoadDemo()
                        eduPaused = false
                    },
                    modifier = Modifier
                        .fillMaxWidth()
                        .aspectRatio(640f / 448f)
                )

                // Execution + Save State Control Bar
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Button(
                        onClick = { togglePause() },
                        modifier = Modifier.weight(1f),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (activePaused) Color(0xFF16A34A) else PsBlue
                        ),
                        contentPadding = PaddingValues(vertical = 7.dp)
                    ) {
                        Icon(
                            if (activePaused) Icons.Default.PlayArrow else Icons.Default.Pause,
                            contentDescription = null,
                            modifier = Modifier.size(16.dp)
                        )
                        Spacer(Modifier.width(3.dp))
                        Text(if (activePaused) "Play" else "Pausa", fontSize = 11.sp)
                    }

                    if (engineMode == EngineMode.EDU) {
                        OutlinedButton(
                            onClick = {
                                eduPaused = true
                                NativeEmulator.nativeStepInstruction()
                                eduSnapshot = NativeEmulator.parseDebugSummary(NativeEmulator.nativeGetDebugSummary())
                            },
                            contentPadding = PaddingValues(horizontal = 8.dp, vertical = 7.dp)
                        ) {
                            Icon(Icons.Default.SkipNext, contentDescription = "Paso", modifier = Modifier.size(16.dp))
                        }
                    }

                    OutlinedButton(
                        onClick = { quickSave() },
                        contentPadding = PaddingValues(horizontal = 8.dp, vertical = 7.dp)
                    ) {
                        Icon(Icons.Default.Save, contentDescription = "Guardar Estado", modifier = Modifier.size(16.dp))
                    }

                    OutlinedButton(
                        onClick = { quickLoad() },
                        contentPadding = PaddingValues(horizontal = 8.dp, vertical = 7.dp)
                    ) {
                        Icon(Icons.Default.Restore, contentDescription = "Cargar Estado", modifier = Modifier.size(16.dp))
                    }

                    OutlinedButton(
                        onClick = {
                            if (engineMode == EngineMode.PLAY) {
                                val (_, msg) = PlayEngineController.resetCurrentGame()
                                playPaused = false
                                Toast.makeText(context, msg, Toast.LENGTH_SHORT).show()
                            } else {
                                NativeEmulator.nativeLoadDemo()
                                eduPaused = false
                            }
                        },
                        contentPadding = PaddingValues(horizontal = 8.dp, vertical = 7.dp)
                    ) {
                        Icon(Icons.Default.Refresh, contentDescription = "Reiniciar", modifier = Modifier.size(16.dp))
                    }
                }

                // Live Inspector Panel (tailored to active core)
                if (showDebugger) {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .weight(1f, fill = false)
                            .heightIn(max = 118.dp)
                            .clip(RoundedCornerShape(10.dp))
                            .background(CardSurface)
                            .border(1.dp, BorderSubtle, RoundedCornerShape(10.dp))
                            .padding(8.dp)
                            .verticalScroll(rememberScrollState()),
                        verticalArrangement = Arrangement.spacedBy(2.dp)
                    ) {
                        Text(
                            text = "SoC: ${selectedTier.displayName} (${detectedHw.gpuRenderer})",
                            color = Color(0xFF4ADE80),
                            fontFamily = FontFamily.Monospace,
                            fontSize = 9.5.sp,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                        if (engineMode == EngineMode.PLAY) {
                            Text(
                                text = "Motor Play! (IOP HLE + VU1 JIT/JIT64 + ${playStats.backendLabel} ${playStats.resFactor}x)",
                                color = PsCyan,
                                fontFamily = FontFamily.Monospace,
                                fontSize = 10.sp,
                                fontWeight = FontWeight.Bold
                            )
                            Text(
                                text = "FPS=${playStats.frames} | DrawCalls=${playStats.drawCalls} | Audio=${if (audioMuted) "OFF" else "OpenSL ES"}",
                                color = Color(0xFFA5B4FC),
                                fontFamily = FontFamily.Monospace,
                                fontSize = 9.5.sp
                            )
                            Text(
                                text = "Formatos directos: .ISO, .CSO, .CHD, .ISZ, .ELF, .ZIP (sin necesidad de BIOS externa).",
                                color = Color(0xFF94A3B8),
                                fontFamily = FontFamily.Monospace,
                                fontSize = 9.sp
                            )
                        } else {
                            Text(
                                text = "EE  PC=${eduSnapshot.pc} [${eduSnapshot.instrHex}] ${eduSnapshot.disasm}",
                                color = PsCyan,
                                fontFamily = FontFamily.Monospace,
                                fontSize = 10.sp,
                                fontWeight = FontWeight.Bold
                            )
                            Text(
                                text = "VU0=${eduSnapshot.vu0Ops} | VU1=${eduSnapshot.vu1Ops} | IOP=${eduSnapshot.iopOps} | VIF1=${eduSnapshot.vif1Cmds} | SPU2=${eduSnapshot.spu2Voices}v",
                                color = Color(0xFFA5B4FC),
                                fontFamily = FontFamily.Monospace,
                                fontSize = 9.5.sp
                            )
                            if (eduSnapshot.regs.isNotBlank()) {
                                Text(
                                    text = eduSnapshot.regs,
                                    color = Color(0xFFCBD5E1),
                                    fontFamily = FontFamily.Monospace,
                                    fontSize = 9.5.sp
                                )
                            }
                            eduSnapshot.logs.forEach { logLine ->
                                Text(
                                    text = "▸ $logLine",
                                    color = Color(0xFF94A3B8),
                                    fontFamily = FontFamily.Monospace,
                                    fontSize = 9.sp,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                            }
                        }
                    }
                }

                Spacer(modifier = Modifier.weight(1f))

                // Compact Shoulder Triggers row (L2, L1, SELECT, START, R1, R2)
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        ShoulderTriggerButton("L2", GamepadButtons.L2, onButtonChanged)
                        ShoulderTriggerButton("L1", GamepadButtons.L1, onButtonChanged)
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        PillPadButton("SELECT", GamepadButtons.SELECT, onButtonChanged)
                        PillPadButton("START", GamepadButtons.START, onButtonChanged)
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        ShoulderTriggerButton("R1", GamepadButtons.R1, onButtonChanged)
                        ShoulderTriggerButton("R2", GamepadButtons.R2, onButtonChanged)
                    }
                }

                // Virtual DualShock 2 D-Pad + Face Buttons
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(vertical = 2.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    DpadCluster(onButtonChanged = onButtonChanged)
                    FaceButtonCluster(onButtonChanged = onButtonChanged)
                }
            }
        }
    }

    if (showSocSheet) {
        SocOptimizationDialog(
            detectedHw = detectedHw,
            cpuTopology = cpuTopology,
            selectedTier = selectedTier,
            vulkanSupported = vulkanSupported,
            playPerf = playPerf,
            gsThreads = gsThreads,
            simdNeon = simdNeon,
            pinBigCores = pinBigCores,
            filterMode = filterMode,
            onSelectTier = { tier ->
                selectedTier = tier
                gsThreads = tier.gsThreads
                simdNeon = tier.simdNeon
                pinBigCores = tier.pinBigCores
                filterMode = tier.recommendedFilter
                pushEduPerfConfig(tier, tier.gsThreads, tier.simdNeon, tier.pinBigCores)
                pushPlayPerfConfig(tier.toPlayPerfConfig(vulkanSupported, audioEnabled = !audioMuted, widescreen = playPerf.widescreen))
            },
            onPlayPerfChange = { cfg -> pushPlayPerfConfig(cfg) },
            onThreadsChange = { t ->
                gsThreads = t
                pushEduPerfConfig(threads = t)
            },
            onSimdChange = { v ->
                simdNeon = v
                pushEduPerfConfig(neon = v)
            },
            onPinBigChange = { v ->
                pinBigCores = v
                pushEduPerfConfig(pin = v)
            },
            onFilterChange = { f -> filterMode = f },
            onDismiss = { showSocSheet = false }
        )
    }
}

@Composable
private fun Ps2DualViewport(
    engineMode: EngineMode,
    glRenderer: Ps2GlRenderer,
    eduSnapshot: DebugSnapshotUi,
    playStats: PlayStatsSnapshot,
    isLoading: Boolean = false,
    onPickIso: () -> Unit,
    onStartDemo: () -> Unit,
    modifier: Modifier = Modifier
) {
    Box(
        modifier = modifier
            .clip(RoundedCornerShape(12.dp))
            .border(1.5.dp, BorderSubtle, RoundedCornerShape(12.dp))
            .background(Color.Black)
    ) {
        if (engineMode == EngineMode.PLAY) {
            AndroidView(
                modifier = Modifier.fillMaxSize(),
                factory = { ctx ->
                    SurfaceView(ctx).apply {
                        holder.addCallback(object : SurfaceHolder.Callback {
                            override fun surfaceCreated(holder: SurfaceHolder) {}
                            override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
                                val surf = holder.surface
                                if (surf != null && surf.isValid) {
                                    PlayEngineController.attachSurface(surf)
                                    if (PlayEngineController.hasLoadedGame) {
                                        PlayEngineController.resume()
                                    }
                                }
                            }
                            override fun surfaceDestroyed(holder: SurfaceHolder) {
                                PlayEngineController.detachSurface()
                            }
                        })
                    }
                }
            )

            if (!playStats.hasGame && !isLoading) {
                Box(
                    modifier = Modifier
                        .fillMaxSize()
                        .background(Color(0xE0070B14))
                        .padding(16.dp),
                    contentAlignment = Alignment.Center
                ) {
                    Column(
                        horizontalAlignment = Alignment.CenterHorizontally,
                        verticalArrangement = Arrangement.spacedBy(8.dp)
                    ) {
                        Text(
                            text = "Motor Play! Listo · BIOS HLE Integrada",
                            color = PsCyan,
                            fontWeight = FontWeight.Bold,
                            fontSize = 13.sp,
                            textAlign = TextAlign.Center
                        )
                        Text(
                            text = "Soporta ISOs comerciales de PS2 (.iso, .cso, .chd, .isz, .zip) sin BIOS externa.",
                            color = Color(0xFFCBD5E1),
                            fontSize = 11.sp,
                            textAlign = TextAlign.Center
                        )
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Button(
                                onClick = onPickIso,
                                colors = ButtonDefaults.buttonColors(containerColor = PsBlue),
                                contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp)
                            ) {
                                Icon(Icons.Default.FolderOpen, contentDescription = null, modifier = Modifier.size(15.dp))
                                Spacer(Modifier.width(5.dp))
                                Text("Abrir ISO", fontSize = 11.5.sp)
                            }
                            OutlinedButton(
                                onClick = onStartDemo,
                                contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp)
                            ) {
                                Text("Demo 3D (Edu)", fontSize = 11.5.sp, color = PsCyan)
                            }
                        }
                    }
                }
            }

            // Play! HUD badges
            Box(
                modifier = Modifier
                    .align(Alignment.TopStart)
                    .padding(7.dp)
                    .clip(RoundedCornerShape(6.dp))
                    .background(Color(0xAA070B14))
                    .padding(horizontal = 7.dp, vertical = 3.dp)
            ) {
                Text(
                    text = "Play! · ${playStats.backendLabel} ${playStats.resFactor}x · ${playStats.frames} FPS",
                    color = PsCyan,
                    fontSize = 9.5.sp,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold
                )
            }
            Box(
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .padding(7.dp)
                    .clip(RoundedCornerShape(6.dp))
                    .background(Color(0xAA070B14))
                    .padding(horizontal = 7.dp, vertical = 3.dp)
            ) {
                val st = if (!playStats.hasGame) "READY" else if (playStats.running) "RUNNING" else "PAUSED"
                val stCol = if (!playStats.hasGame) PsCyan else if (playStats.running) Color(0xFF4ADE80) else Color(0xFFFACC15)
                Text(
                    text = "$st · ${playStats.drawCalls} DC",
                    color = stCol,
                    fontSize = 9.5.sp,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold
                )
            }
        } else {
            AndroidView(
                modifier = Modifier.fillMaxSize(),
                factory = { ctx ->
                    GLSurfaceView(ctx).apply {
                        setEGLContextClientVersion(3)
                        setRenderer(glRenderer)
                        renderMode = GLSurfaceView.RENDERMODE_CONTINUOUSLY
                    }
                }
            )

            Box(
                modifier = Modifier
                    .align(Alignment.TopStart)
                    .padding(7.dp)
                    .clip(RoundedCornerShape(6.dp))
                    .background(Color(0xAA070B14))
                    .padding(horizontal = 7.dp, vertical = 3.dp)
            ) {
                val ms = (eduSnapshot.frameUs.toFloatOrNull() ?: 0f) / 1000f
                Text(
                    text = "Edu · ${eduSnapshot.neonMode} · ${eduSnapshot.gsThreads}T · ${"%.2f".format(ms)}ms",
                    color = PsCyan,
                    fontSize = 9.5.sp,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold
                )
            }

            Box(
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .padding(7.dp)
                    .clip(RoundedCornerShape(6.dp))
                    .background(Color(0xAA070B14))
                    .padding(horizontal = 7.dp, vertical = 3.dp)
            ) {
                val stateColor = when (eduSnapshot.state) {
                    "RUNNING" -> Color(0xFF4ADE80)
                    "PAUSED" -> Color(0xFFFACC15)
                    else -> Color(0xFFF87171)
                }
                Text(
                    text = "${eduSnapshot.state} · F:${eduSnapshot.frames}",
                    color = stateColor,
                    fontSize = 9.5.sp,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold
                )
            }
        }

        if (isLoading) {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(Color(0xCC070B14)),
                contentAlignment = Alignment.Center
            ) {
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    CircularProgressIndicator(color = PsCyan, modifier = Modifier.size(32.dp))
                    Text("Cargando disco PS2...", color = Color.White, fontSize = 12.sp)
                }
            }
        }
    }
}

@Composable
private fun SocOptimizationDialog(
    detectedHw: DetectedHardware,
    cpuTopology: String,
    selectedTier: SocTier,
    vulkanSupported: Boolean,
    playPerf: PlayPerfConfig,
    gsThreads: Int,
    simdNeon: Boolean,
    pinBigCores: Boolean,
    filterMode: VideoFilterMode,
    onSelectTier: (SocTier) -> Unit,
    onPlayPerfChange: (PlayPerfConfig) -> Unit,
    onThreadsChange: (Int) -> Unit,
    onSimdChange: (Boolean) -> Unit,
    onPinBigChange: (Boolean) -> Unit,
    onFilterChange: (VideoFilterMode) -> Unit,
    onDismiss: () -> Unit
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = CardSurface,
        title = {
            Text(
                "Optimización Dual-Core por SoC",
                color = Color.White,
                fontWeight = FontWeight.Bold,
                fontSize = 16.sp
            )
        },
        text = {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(max = 440.dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(8.dp))
                        .background(BgObsidian)
                        .border(1.dp, BorderSubtle, RoundedCornerShape(8.dp))
                        .padding(9.dp),
                    verticalArrangement = Arrangement.spacedBy(3.dp)
                ) {
                    Text("HARDWARE DETECTADO", color = PsCyan, fontSize = 10.sp, fontWeight = FontWeight.Bold)
                    Text("SoC: ${detectedHw.socRaw}", color = Color.White, fontSize = 11.sp, fontFamily = FontFamily.Monospace)
                    Text("GPU: ${detectedHw.gpuRenderer}", color = Color(0xFFE2E8F0), fontSize = 11.sp, fontFamily = FontFamily.Monospace)
                    Text("CPU: $cpuTopology", color = Color(0xFF94A3B8), fontSize = 10.sp, fontFamily = FontFamily.Monospace)
                    Text(selectedTier.tuningNotes, color = Color(0xFF4ADE80), fontSize = 11.sp)
                }

                // Play! Engine Graphics & Performance Options
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(8.dp))
                        .background(BgObsidian)
                        .border(1.dp, BorderSubtle, RoundedCornerShape(8.dp))
                        .padding(9.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    Text("MOTOR PLAY! (JUEGOS REALES .ISO)", color = PsCyan, fontSize = 10.5.sp, fontWeight = FontWeight.Bold)
                    Text("Backend gráfico:", color = Color.White, fontSize = 11.5.sp)
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        FilterChip(
                            selected = !playPerf.useVulkan,
                            onClick = { onPlayPerfChange(playPerf.copy(useVulkan = false)) },
                            label = { Text("OpenGL ES 3.0", fontSize = 11.sp) }
                        )
                        FilterChip(
                            selected = playPerf.useVulkan,
                            enabled = vulkanSupported,
                            onClick = { onPlayPerfChange(playPerf.copy(useVulkan = true)) },
                            label = { Text(if (vulkanSupported) "Vulkan" else "Vulkan (N/D)", fontSize = 11.sp) }
                        )
                    }
                    Text("Resolución interna: ${playPerf.resFactor}x", color = Color.White, fontSize = 11.5.sp)
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        listOf(1 to "1x Nativa", 2 to "2x HD", 3 to "3x FHD").forEach { (factor, label) ->
                            FilterChip(
                                selected = playPerf.resFactor == factor,
                                onClick = { onPlayPerfChange(playPerf.copy(resFactor = factor)) },
                                label = { Text(label, fontSize = 11.sp) }
                            )
                        }
                    }
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Text("Widescreen 16:9", color = Color.White, fontSize = 11.5.sp)
                        Switch(
                            checked = playPerf.widescreen,
                            onCheckedChange = { onPlayPerfChange(playPerf.copy(widescreen = it)) }
                        )
                    }
                    Text("Filtro de texturas:", color = Color.White, fontSize = 11.5.sp)
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        FilterChip(
                            selected = !playPerf.bilinearFilter,
                            onClick = { onPlayPerfChange(playPerf.copy(bilinearFilter = false)) },
                            label = { Text("Nativo PS2", fontSize = 11.sp) }
                        )
                        FilterChip(
                            selected = playPerf.bilinearFilter,
                            onClick = { onPlayPerfChange(playPerf.copy(bilinearFilter = true)) },
                            label = { Text("Suave (bilineal)", fontSize = 11.sp) }
                        )
                    }
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Text("Lecturas RAM del GS (efectos/texturas dinámicas)", color = Color.White, fontSize = 11.5.sp)
                        Switch(
                            checked = playPerf.ramReads,
                            onCheckedChange = { onPlayPerfChange(playPerf.copy(ramReads = it)) }
                        )
                    }
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Text("Limitador FPS (60 Hz)", color = Color.White, fontSize = 11.5.sp)
                        Switch(
                            checked = playPerf.limitFramerate,
                            onCheckedChange = { onPlayPerfChange(playPerf.copy(limitFramerate = it)) }
                        )
                    }
                }

                Text("Perfil de chip (Auto / Manual):", color = Color.White, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    SocTier.entries.forEach { tier ->
                        val active = tier == selectedTier
                        Surface(
                            onClick = { onSelectTier(tier) },
                            shape = RoundedCornerShape(8.dp),
                            color = if (active) PsBlue.copy(alpha = 0.28f) else BgObsidian,
                            border = BorderStroke(1.dp, if (active) PsCyan else BorderSubtle)
                        ) {
                            Column(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(horizontal = 10.dp, vertical = 7.dp)
                            ) {
                                Text(tier.displayName, color = Color.White, fontSize = 11.5.sp, fontWeight = FontWeight.Bold)
                                Text("${tier.familySummary} · ${tier.gsThreads}T GS · Play! ${tier.playResFactor}x", color = Color(0xFF94A3B8), fontSize = 10.sp)
                            }
                        }
                    }
                }

                Text("Edu Core (Rasterizador Software + Debug):", color = PsCyan, fontSize = 10.5.sp, fontWeight = FontWeight.Bold)
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Text("ARM64 NEON SIMD (4 px/ciclo)", color = Color.White, fontSize = 12.sp)
                    Switch(checked = simdNeon, onCheckedChange = onSimdChange)
                }

                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Text("Fijar EE a núcleos Big (A75/A76/A78)", color = Color.White, fontSize = 12.sp)
                    Switch(checked = pinBigCores, onCheckedChange = onPinBigChange)
                }

                Text("Hilos GS Edu Core: $gsThreads", color = Color.White, fontSize = 12.sp)
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    listOf(1, 2, 3, 4).forEach { n ->
                        FilterChip(
                            selected = gsThreads == n,
                            onClick = { onThreadsChange(n) },
                            label = { Text("${n}T", fontSize = 11.sp) }
                        )
                    }
                }

                Text("Filtro GPU Edu Core:", color = Color.White, fontSize = 12.sp)
                Row(
                    modifier = Modifier.horizontalScroll(rememberScrollState()),
                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    VideoFilterMode.entries.forEach { mode ->
                        FilterChip(
                            selected = filterMode == mode,
                            onClick = { onFilterChange(mode) },
                            label = { Text(mode.label, fontSize = 11.sp) }
                        )
                    }
                }
            }
        },
        confirmButton = {
            Button(onClick = onDismiss) {
                Text("Listo")
            }
        }
    )
}

@Composable
private fun SmallActionChip(
    label: String,
    icon: androidx.compose.ui.graphics.vector.ImageVector,
    modifier: Modifier = Modifier,
    onClick: () -> Unit
) {
    Surface(
        onClick = onClick,
        modifier = modifier,
        shape = RoundedCornerShape(8.dp),
        color = CardSurface,
        border = BorderStroke(1.dp, BorderSubtle)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.Center
        ) {
            Icon(icon, contentDescription = null, tint = PsCyan, modifier = Modifier.size(14.dp))
            Spacer(Modifier.width(4.dp))
            Text(label, color = Color.White, fontSize = 10.5.sp, fontWeight = FontWeight.Medium, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

@Composable
private fun SmallIconAction(
    icon: androidx.compose.ui.graphics.vector.ImageVector,
    desc: String,
    tint: Color = Color.White,
    bg: Color = CardSurface,
    onClick: () -> Unit
) {
    Surface(
        onClick = onClick,
        modifier = Modifier.size(34.dp),
        shape = RoundedCornerShape(8.dp),
        color = bg,
        border = BorderStroke(1.dp, BorderSubtle)
    ) {
        Box(contentAlignment = Alignment.Center) {
            Icon(icon, contentDescription = desc, tint = tint, modifier = Modifier.size(17.dp))
        }
    }
}

@Composable
private fun ShoulderTriggerButton(
    label: String,
    bit: Int,
    onButtonChanged: (bit: Int, pressed: Boolean) -> Unit
) {
    var pressed by remember { mutableStateOf(false) }
    Box(
        modifier = Modifier
            .width(44.dp)
            .height(25.dp)
            .clip(RoundedCornerShape(8.dp))
            .background(if (pressed) PsBlue else CardSurface.copy(alpha = 0.85f))
            .border(1.dp, if (pressed) PsCyan else BorderSubtle, RoundedCornerShape(8.dp))
            .pointerInput(bit) {
                detectTapGestures(
                    onPress = {
                        pressed = true
                        onButtonChanged(bit, true)
                        tryAwaitRelease()
                        pressed = false
                        onButtonChanged(bit, false)
                    }
                )
            },
        contentAlignment = Alignment.Center
    ) {
        Text(
            text = label,
            color = Color(0xFFE2E8F0),
            fontSize = 9.5.sp,
            fontWeight = FontWeight.Bold
        )
    }
}

@Composable
private fun DpadCluster(
    onButtonChanged: (bit: Int, pressed: Boolean) -> Unit,
    alpha: Float = 1f
) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        PadButtonCell("▲", Color(0xFF94A3B8), GamepadButtons.UP, onButtonChanged, alpha)
        Row(horizontalArrangement = Arrangement.spacedBy(38.dp)) {
            PadButtonCell("◀", Color(0xFF94A3B8), GamepadButtons.LEFT, onButtonChanged, alpha)
            PadButtonCell("▶", Color(0xFF94A3B8), GamepadButtons.RIGHT, onButtonChanged, alpha)
        }
        PadButtonCell("▼", Color(0xFF94A3B8), GamepadButtons.DOWN, onButtonChanged, alpha)
    }
}

@Composable
private fun FaceButtonCluster(
    onButtonChanged: (bit: Int, pressed: Boolean) -> Unit,
    alpha: Float = 1f
) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        PadButtonCell("△", Color(0xFF34D399), GamepadButtons.TRIANGLE, onButtonChanged, alpha)
        Row(horizontalArrangement = Arrangement.spacedBy(38.dp)) {
            PadButtonCell("□", Color(0xFFF472B6), GamepadButtons.SQUARE, onButtonChanged, alpha)
            PadButtonCell("○", Color(0xFFF87171), GamepadButtons.CIRCLE, onButtonChanged, alpha)
        }
        PadButtonCell("✕", Color(0xFF60A5FA), GamepadButtons.CROSS, onButtonChanged, alpha)
    }
}

@Composable
private fun PadButtonCell(
    symbol: String,
    accent: Color,
    bit: Int,
    onButtonChanged: (bit: Int, pressed: Boolean) -> Unit,
    alpha: Float = 1f
) {
    var pressed by remember { mutableStateOf(false) }
    Box(
        modifier = Modifier
            .size(44.dp)
            .clip(CircleShape)
            .background(if (pressed) accent.copy(alpha = 0.4f) else CardSurface.copy(alpha = alpha))
            .border(1.5.dp, if (pressed) accent else BorderSubtle, CircleShape)
            .pointerInput(bit) {
                detectTapGestures(
                    onPress = {
                        pressed = true
                        onButtonChanged(bit, true)
                        tryAwaitRelease()
                        pressed = false
                        onButtonChanged(bit, false)
                    }
                )
            },
        contentAlignment = Alignment.Center
    ) {
        Text(
            text = symbol,
            color = accent,
            fontSize = 18.sp,
            fontWeight = FontWeight.Bold
        )
    }
}

@Composable
private fun PillPadButton(
    label: String,
    bit: Int,
    onButtonChanged: (bit: Int, pressed: Boolean) -> Unit
) {
    var pressed by remember { mutableStateOf(false) }
    Box(
        modifier = Modifier
            .width(58.dp)
            .height(25.dp)
            .clip(RoundedCornerShape(12.dp))
            .background(if (pressed) PsBlue else CardSurface.copy(alpha = 0.85f))
            .border(1.dp, BorderSubtle, RoundedCornerShape(12.dp))
            .pointerInput(bit) {
                detectTapGestures(
                    onPress = {
                        pressed = true
                        onButtonChanged(bit, true)
                        tryAwaitRelease()
                        pressed = false
                        onButtonChanged(bit, false)
                    }
                )
            },
        contentAlignment = Alignment.Center
    ) {
        Text(
            text = label,
            color = Color(0xFFCBD5E1),
            fontSize = 8.5.sp,
            fontWeight = FontWeight.Bold
        )
    }
}
