package com.ps2droid.emu

import android.content.Context
import android.content.res.Configuration
import android.net.Uri
import android.opengl.GLSurfaceView
import android.os.Bundle
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import android.view.KeyEvent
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
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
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
private val BorderSubtle = Color(0xFF223152)

class MainActivity : ComponentActivity() {
    private var padMask = 0

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        NativeEmulator.nativeInit()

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
                    onButtonChanged = { bit, pressed -> updatePadBit(bit, pressed) }
                )
            }
        }
    }

    override fun onPause() {
        super.onPause()
        NativeEmulator.nativeSetAudioMuted(true)
    }

    override fun onResume() {
        super.onResume()
        NativeEmulator.nativeSetAudioMuted(false)
    }

    override fun onDestroy() {
        super.onDestroy()
        if (isFinishing) {
            NativeEmulator.nativeDestroy()
        }
    }

    private fun updatePadBit(bit: Int, pressed: Boolean) {
        padMask = if (pressed) (padMask or bit) else (padMask and bit.inv())
        NativeEmulator.nativeSetPadButtons(padMask)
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
        KeyEvent.KEYCODE_BUTTON_L1 -> GamepadButtons.L1
        KeyEvent.KEYCODE_BUTTON_R1 -> GamepadButtons.R1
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
}

private suspend fun loadGameFromUri(context: Context, uri: Uri, displayName: String): Pair<Boolean, String> =
    withContext(Dispatchers.IO) {
        val lower = displayName.lowercase()
        if (lower.endsWith(".7z") || lower.endsWith(".rar") || lower.endsWith(".chd") || lower.endsWith(".cso")) {
            return@withContext false to "Formato comprimido no soportado directo ($displayName). Extrae el .iso o .elf primero (o usa .zip)."
        }

        // Peek first 4 bytes to detect ZIP magic ("PK\x03\x04") even if extension is unusual
        val magic = ByteArray(4)
        val isZip = context.contentResolver.openInputStream(uri)?.use { it.read(magic) == 4 && magic[0] == 'P'.code.toByte() && magic[1] == 'K'.code.toByte() } ?: false

        if (lower.endsWith(".zip") || isZip) {
            context.contentResolver.openInputStream(uri)?.use { raw ->
                ZipInputStream(raw).use { zis ->
                    var entry = zis.nextEntry
                    while (entry != null) {
                        if (!entry.isDirectory) {
                            val ename = entry.name.substringAfterLast('/')
                            val elower = ename.lowercase()
                            if (elower.endsWith(".iso")) {
                                val tmpIso = File(context.cacheDir, "streamed_disc.iso")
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
                                    return@withContext (res == "OK") to if (res == "OK") "ISO cargado: $ename" else "Error ISO: $res"
                                }
                            } else if (elower.endsWith(".elf")) {
                                val bytes = zis.readBytes()
                                val res = NativeEmulator.nativeLoadElf(bytes, ename)
                                return@withContext (res == "OK") to if (res == "OK") "ELF cargado: $ename" else "Error ELF: $res"
                            }
                        }
                        entry = zis.nextEntry
                    }
                }
            }
            return@withContext false to "El .zip no contiene ningún archivo .iso o .elf válido."
        }

        if (lower.endsWith(".iso")) {
            val pfd = context.contentResolver.openFileDescriptor(uri, "r")
                ?: return@withContext false to "No se pudo abrir el descriptor del ISO."
            pfd.use {
                val res = NativeEmulator.nativeLoadIsoFd(it.fd, displayName)
                return@withContext (res == "OK") to if (res == "OK") "ISO cargado: $displayName" else "Error ISO: $res"
            }
        }

        val bytes = context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
            ?: return@withContext false to "No se pudo leer el archivo $displayName"
        val res = NativeEmulator.nativeLoadElf(bytes, displayName)
        return@withContext (res == "OK") to if (res == "OK") "ELF cargado: $displayName" else "Error ELF: $res"
    }

private suspend fun loadBiosFromUri(context: Context, uri: Uri, displayName: String): Pair<Boolean, String> =
    withContext(Dispatchers.IO) {
        val lower = displayName.lowercase()
        if (lower.endsWith(".7z") || lower.endsWith(".rar")) {
            return@withContext false to "Descomprime el archivo .7z/.rar a .bin o .zip primero."
        }

        val rawBytes = context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
            ?: return@withContext false to "No se pudo leer el archivo BIOS."

        // Auto-extract .zip BIOS archives (like ps2-0200a-20040614-100909.zip!)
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
                    return@withContext ok to if (ok) "BIOS extraída y verificada: $bestName" else "El archivo dentro del .zip no es una BIOS PS2 válida."
                }
            }
            return@withContext false to "No se encontró una BIOS .bin (512KB–4MB) dentro de $displayName."
        }

        val ok = NativeEmulator.nativeLoadBios(rawBytes, displayName)
        return@withContext ok to if (ok) "BIOS verificada: $displayName" else "Archivo BIOS inválido (debe ser .bin de 512KB–4MB o .zip)."
    }

@Composable
fun PS2EmulatorScreen(
    onButtonChanged: (bit: Int, pressed: Boolean) -> Unit
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val isLandscape = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE

    var paused by remember { mutableStateOf(false) }
    var audioMuted by remember { mutableStateOf(false) }
    var showDebugger by remember { mutableStateOf(true) }
    var showSocSheet by remember { mutableStateOf(false) }
    var isLoadingFile by remember { mutableStateOf(false) }
    var snapshot by remember { mutableStateOf(DebugSnapshotUi()) }

    var detectedHw by remember {
        mutableStateOf(SocDetector.detect("Detectando...", "OpenGL ES 3.0"))
    }
    var selectedTier by remember { mutableStateOf(detectedHw.tier) }
    var gsThreads by remember { mutableStateOf(detectedHw.tier.gsThreads) }
    var simdNeon by remember { mutableStateOf(detectedHw.tier.simdNeon) }
    var pinBigCores by remember { mutableStateOf(detectedHw.tier.pinBigCores) }
    var filterMode by remember { mutableStateOf(detectedHw.tier.recommendedFilter) }
    var cpuTopology by remember { mutableStateOf("") }
    var hasAutoApplied by remember { mutableStateOf(false) }

    val stateFile = remember { File(context.filesDir, "quick_slot1.ps2state") }

    fun pushPerfConfig(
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

    LaunchedEffect(Unit) {
        cpuTopology = NativeEmulator.nativeGetCpuTopology()
        while (true) {
            snapshot = NativeEmulator.parseDebugSummary(NativeEmulator.nativeGetDebugSummary())
            cpuTopology = NativeEmulator.nativeGetCpuTopology()
            delay(100)
        }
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
            val name = queryDisplayName(uri, "game.elf")
            isLoadingFile = true
            scope.launch {
                val (ok, msg) = loadGameFromUri(context, uri, name)
                isLoadingFile = false
                if (ok) paused = false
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
        val data = NativeEmulator.nativeSaveState()
        if (data.isNotEmpty()) {
            stateFile.writeBytes(data)
            val kb = data.size / 1024
            Toast.makeText(context, "Estado guardado ($kb KB comprimido)", Toast.LENGTH_SHORT).show()
        }
    }

    fun quickLoad() {
        if (!stateFile.exists()) {
            Toast.makeText(context, "Aún no hay estado guardado", Toast.LENGTH_SHORT).show()
            return
        }
        val ok = NativeEmulator.nativeLoadState(stateFile.readBytes())
        Toast.makeText(
            context,
            if (ok) "Estado restaurado" else "Error al cargar el estado",
            Toast.LENGTH_SHORT
        ).show()
    }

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
                Ps2ViewportBox(
                    glRenderer = glRenderer,
                    snapshot = snapshot,
                    isLoading = isLoadingFile,
                    modifier = Modifier
                        .align(Alignment.Center)
                        .fillMaxHeight()
                        .aspectRatio(640f / 448f)
                )

                Column(
                    modifier = Modifier
                        .align(Alignment.CenterStart)
                        .fillMaxHeight(),
                    verticalArrangement = Arrangement.SpaceBetween
                ) {
                    Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                        SmallActionChip("ISO/ELF", Icons.Default.FolderOpen) { gamePicker.launch(arrayOf("*/*")) }
                        SmallActionChip("Demo", Icons.Default.Memory) {
                            NativeEmulator.nativeLoadDemo()
                            paused = false
                        }
                    }
                    DpadCluster(onButtonChanged = onButtonChanged, alpha = 0.78f)
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        PillPadButton("SELECT", GamepadButtons.SELECT, onButtonChanged)
                        PillPadButton("START", GamepadButtons.START, onButtonChanged)
                    }
                }

                Column(
                    modifier = Modifier
                        .align(Alignment.CenterEnd)
                        .fillMaxHeight(),
                    horizontalAlignment = Alignment.End,
                    verticalArrangement = Arrangement.SpaceBetween
                ) {
                    Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                        SmallIconAction(Icons.Default.Save, "Guardar Estado") { quickSave() }
                        SmallIconAction(Icons.Default.Restore, "Cargar Estado") { quickLoad() }
                        SmallIconAction(
                            if (audioMuted) Icons.AutoMirrored.Filled.VolumeOff else Icons.AutoMirrored.Filled.VolumeUp,
                            "Audio SPU2"
                        ) {
                            audioMuted = !audioMuted
                            NativeEmulator.nativeSetAudioMuted(audioMuted)
                        }
                        SmallIconAction(Icons.Default.Speed, "SoC") { showSocSheet = true }
                    }
                    FaceButtonCluster(onButtonChanged = onButtonChanged, alpha = 0.78f)
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        SmallIconAction(
                            if (paused) Icons.Default.PlayArrow else Icons.Default.Pause,
                            "Pausa"
                        ) {
                            paused = !paused
                            NativeEmulator.nativeSetPaused(paused)
                        }
                        SmallIconAction(Icons.Default.Refresh, "Reiniciar") {
                            NativeEmulator.nativeLoadDemo()
                            paused = false
                        }
                    }
                }
            }
        } else {
            // Portrait Layout with clean Safe-Drawing Insets and non-overlapping 2-line header
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .windowInsetsPadding(WindowInsets.safeDrawing)
                    .padding(horizontal = 12.dp, vertical = 6.dp),
                verticalArrangement = Arrangement.spacedBy(7.dp)
            ) {
                // Row 1: Brand + Subtitle + 3 compact exact-32dp icon actions (never overflows!)
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Column(modifier = Modifier.weight(1f).padding(end = 8.dp)) {
                        Text(
                            text = "PS2Droid",
                            color = Color.White,
                            fontWeight = FontWeight.Bold,
                            fontSize = 16.sp
                        )
                        Text(
                            text = snapshot.title,
                            color = PsCyan,
                            fontSize = 10.5.sp,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                    }

                    Row(
                        horizontalArrangement = Arrangement.spacedBy(6.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        SmallIconAction(
                            if (audioMuted) Icons.AutoMirrored.Filled.VolumeOff else Icons.AutoMirrored.Filled.VolumeUp,
                            "Audio SPU2",
                            tint = if (audioMuted) Color(0xFFF87171) else PsCyan
                        ) {
                            audioMuted = !audioMuted
                            NativeEmulator.nativeSetAudioMuted(audioMuted)
                        }
                        SmallIconAction(Icons.Default.Speed, "Optimización SoC", tint = PsCyan) {
                            showSocSheet = true
                        }
                        SmallIconAction(
                            Icons.Default.BugReport,
                            "Inspector",
                            bg = if (showDebugger) PsBlue else CardSurface
                        ) {
                            showDebugger = !showDebugger
                        }
                    }
                }

                // Row 2: Quick file & demo loaders
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    SmallActionChip("Abrir ISO / ELF / ZIP", Icons.Default.FolderOpen, Modifier.weight(1f)) {
                        gamePicker.launch(arrayOf("*/*"))
                    }
                    SmallActionChip("Cargar BIOS", Icons.Default.FolderOpen) {
                        biosPicker.launch(arrayOf("*/*"))
                    }
                    SmallActionChip("Demo 3D", Icons.Default.Memory) {
                        NativeEmulator.nativeLoadDemo()
                        paused = false
                    }
                }

                // OpenGL ES 3.0 PS2 Viewport
                Ps2ViewportBox(
                    glRenderer = glRenderer,
                    snapshot = snapshot,
                    isLoading = isLoadingFile,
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
                        onClick = {
                            paused = !paused
                            NativeEmulator.nativeSetPaused(paused)
                        },
                        modifier = Modifier.weight(1f),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (paused) Color(0xFF16A34A) else PsBlue
                        ),
                        contentPadding = PaddingValues(vertical = 7.dp)
                    ) {
                        Icon(
                            if (paused) Icons.Default.PlayArrow else Icons.Default.Pause,
                            contentDescription = null,
                            modifier = Modifier.size(16.dp)
                        )
                        Spacer(Modifier.width(3.dp))
                        Text(if (paused) "Play" else "Pausa", fontSize = 11.sp)
                    }

                    OutlinedButton(
                        onClick = {
                            paused = true
                            NativeEmulator.nativeStepInstruction()
                            snapshot = NativeEmulator.parseDebugSummary(NativeEmulator.nativeGetDebugSummary())
                        },
                        contentPadding = PaddingValues(horizontal = 8.dp, vertical = 7.dp)
                    ) {
                        Icon(Icons.Default.SkipNext, contentDescription = "Paso", modifier = Modifier.size(16.dp))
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
                            NativeEmulator.nativeLoadDemo()
                            paused = false
                        },
                        contentPadding = PaddingValues(horizontal = 8.dp, vertical = 7.dp)
                    ) {
                        Icon(Icons.Default.Refresh, contentDescription = "Demo", modifier = Modifier.size(16.dp))
                    }
                }

                // Live Hardware Inspector
                if (showDebugger) {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .weight(1f, fill = false)
                            .heightIn(max = 140.dp)
                            .clip(RoundedCornerShape(10.dp))
                            .background(CardSurface)
                            .border(1.dp, BorderSubtle, RoundedCornerShape(10.dp))
                            .padding(9.dp)
                            .verticalScroll(rememberScrollState()),
                        verticalArrangement = Arrangement.spacedBy(3.dp)
                    ) {
                        Text(
                            text = "SoC: ${selectedTier.displayName} (${detectedHw.gpuRenderer})",
                            color = Color(0xFF4ADE80),
                            fontFamily = FontFamily.Monospace,
                            fontSize = 9.5.sp,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                        Text(
                            text = "EE  PC=${snapshot.pc} [${snapshot.instrHex}] ${snapshot.disasm}",
                            color = PsCyan,
                            fontFamily = FontFamily.Monospace,
                            fontSize = 10.sp,
                            fontWeight = FontWeight.Bold
                        )
                        Text(
                            text = "VU0=${snapshot.vu0Ops} | IOP=${snapshot.iopOps} | VIF1=${snapshot.vif1Cmds} | SPU2=${snapshot.spu2Voices}v | GS=${snapshot.gsPrim}",
                            color = Color(0xFFA5B4FC),
                            fontFamily = FontFamily.Monospace,
                            fontSize = 9.5.sp
                        )
                        if (snapshot.regs.isNotBlank()) {
                            Text(
                                text = snapshot.regs,
                                color = Color(0xFFCBD5E1),
                                fontFamily = FontFamily.Monospace,
                                fontSize = 9.5.sp
                            )
                        }
                        snapshot.logs.forEach { logLine ->
                            Text(
                                text = "▸ $logLine",
                                color = Color(0xFF94A3B8),
                                fontFamily = FontFamily.Monospace,
                                fontSize = 9.sp,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis
                            )
                        }
                    }
                }

                Spacer(modifier = Modifier.weight(1f))

                // Virtual DualShock 2 Controls
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(vertical = 2.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    DpadCluster(onButtonChanged = onButtonChanged)
                    Column(
                        horizontalAlignment = Alignment.CenterHorizontally,
                        verticalArrangement = Arrangement.spacedBy(10.dp)
                    ) {
                        PillPadButton("SELECT", GamepadButtons.SELECT, onButtonChanged)
                        PillPadButton("START", GamepadButtons.START, onButtonChanged)
                    }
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
                pushPerfConfig(tier, tier.gsThreads, tier.simdNeon, tier.pinBigCores)
            },
            onThreadsChange = { t ->
                gsThreads = t
                pushPerfConfig(threads = t)
            },
            onSimdChange = { v ->
                simdNeon = v
                pushPerfConfig(neon = v)
            },
            onPinBigChange = { v ->
                pinBigCores = v
                pushPerfConfig(pin = v)
            },
            onFilterChange = { f -> filterMode = f },
            onDismiss = { showSocSheet = false }
        )
    }
}

@Composable
private fun Ps2ViewportBox(
    glRenderer: Ps2GlRenderer,
    snapshot: DebugSnapshotUi,
    isLoading: Boolean = false,
    modifier: Modifier = Modifier
) {
    Box(
        modifier = modifier
            .clip(RoundedCornerShape(12.dp))
            .border(1.5.dp, BorderSubtle, RoundedCornerShape(12.dp))
            .background(Color.Black)
    ) {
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
            val ms = (snapshot.frameUs.toFloatOrNull() ?: 0f) / 1000f
            Text(
                text = "GLES3 · ${snapshot.neonMode} · ${snapshot.gsThreads}T · ${"%.2f".format(ms)}ms",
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
            val stateColor = when (snapshot.state) {
                "RUNNING" -> Color(0xFF4ADE80)
                "PAUSED" -> Color(0xFFFACC15)
                else -> Color(0xFFF87171)
            }
            Text(
                text = "${snapshot.state} · F:${snapshot.frames}",
                color = stateColor,
                fontSize = 9.5.sp,
                fontFamily = FontFamily.Monospace,
                fontWeight = FontWeight.Bold
            )
        }

        if (isLoading) {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(Color(0xBB070B14)),
                contentAlignment = Alignment.Center
            ) {
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    CircularProgressIndicator(color = PsCyan, modifier = Modifier.size(32.dp))
                    Text("Leyendo archivo PS2...", color = Color.White, fontSize = 12.sp)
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
    gsThreads: Int,
    simdNeon: Boolean,
    pinBigCores: Boolean,
    filterMode: VideoFilterMode,
    onSelectTier: (SocTier) -> Unit,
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
                "Optimización por SoC ARM64",
                color = Color.White,
                fontWeight = FontWeight.Bold,
                fontSize = 17.sp
            )
        },
        text = {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(8.dp))
                        .background(BgObsidian)
                        .border(1.dp, BorderSubtle, RoundedCornerShape(8.dp))
                        .padding(8.dp),
                    verticalArrangement = Arrangement.spacedBy(3.dp)
                ) {
                    Text("SoC: ${detectedHw.socRaw}", color = PsCyan, fontSize = 11.sp, fontFamily = FontFamily.Monospace)
                    Text("GPU GLES 3.0: ${detectedHw.gpuRenderer}", color = Color(0xFFE2E8F0), fontSize = 11.sp, fontFamily = FontFamily.Monospace)
                    Text("CPU: $cpuTopology", color = Color(0xFF94A3B8), fontSize = 10.sp, fontFamily = FontFamily.Monospace)
                    Text(selectedTier.tuningNotes, color = Color(0xFF4ADE80), fontSize = 11.sp)
                }

                Text("Perfil de chip:", color = Color.White, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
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
                                Text("${tier.familySummary} · ${tier.gsThreads}T GS", color = Color(0xFF94A3B8), fontSize = 10.sp)
                            }
                        }
                    }
                }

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

                Text("Hilos del rasterizador GS: $gsThreads", color = Color.White, fontSize = 12.sp)
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    listOf(1, 2, 3, 4).forEach { n ->
                        FilterChip(
                            selected = gsThreads == n,
                            onClick = { onThreadsChange(n) },
                            label = { Text("${n}T", fontSize = 11.sp) }
                        )
                    }
                }

                Text("Filtro GPU OpenGL ES 3.0:", color = Color.White, fontSize = 12.sp)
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
                Text("Cerrar")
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
            Text(label, color = Color.White, fontSize = 11.sp, fontWeight = FontWeight.Medium, maxLines = 1)
        }
    }
}

// Uses Surface instead of Material 3 IconButton so it respects exact 32.dp size without hidden 48dp expansion!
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
private fun DpadCluster(
    onButtonChanged: (bit: Int, pressed: Boolean) -> Unit,
    alpha: Float = 1f
) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        PadButtonCell("▲", Color(0xFF94A3B8), GamepadButtons.UP, onButtonChanged, alpha)
        Row(horizontalArrangement = Arrangement.spacedBy(42.dp)) {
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
        Row(horizontalArrangement = Arrangement.spacedBy(42.dp)) {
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
            .size(46.dp)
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
            .width(64.dp)
            .height(27.dp)
            .clip(RoundedCornerShape(14.dp))
            .background(if (pressed) PsBlue else CardSurface.copy(alpha = 0.85f))
            .border(1.dp, BorderSubtle, RoundedCornerShape(14.dp))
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
            fontSize = 9.sp,
            fontWeight = FontWeight.Bold
        )
    }
}
