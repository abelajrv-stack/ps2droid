package com.ps2droid.emu

import android.view.Surface
import java.nio.ByteBuffer

data class DebugSnapshotUi(
    val title: String = "Sin programa",
    val state: String = "RUNNING",
    val pc: String = "0x00100000",
    val instrHex: String = "0x00000000",
    val disasm: String = "nop",
    val frames: String = "0",
    val eeOps: String = "0",
    val vu0Ops: String = "0",
    val vu1Ops: String = "0",
    val iopOps: String = "0",
    val vif1Cmds: String = "0",
    val dmac: String = "0",
    val gif: String = "0",
    val gsPrim: String = "0",
    val spu2Voices: String = "0",
    val frameUs: String = "0",
    val neonMode: String = "NEON",
    val gsThreads: String = "1",
    val socProfile: String = "Auto",
    val regs: String = "",
    val logs: List<String> = emptyList()
)

object NativeEmulator {
    init {
        System.loadLibrary("ps2droid")
    }

    external fun nativeInit()
    external fun nativeDestroy()
    external fun nativeSetSurface(surface: Surface?)
    external fun nativeCopyFramebuffer(directBuffer: ByteBuffer): Boolean
    external fun nativeApplyPerfConfig(
        profileName: String,
        gsThreads: Int,
        simdEnabled: Boolean,
        frameSkip: Int,
        eeBudget: Int,
        pinBigCores: Boolean
    )
    external fun nativeGetCpuTopology(): String
    external fun nativeHasNeon(): Boolean
    external fun nativeSetAudioMuted(muted: Boolean)
    external fun nativeSetAudioActive(active: Boolean)
    external fun nativeLoadDemo(): Boolean
    external fun nativeLoadElf(bytes: ByteArray, label: String): String
    external fun nativeLoadIsoFd(fd: Int, label: String): String
    external fun nativeLoadBios(bytes: ByteArray, label: String): Boolean
    external fun nativeSaveState(): ByteArray
    external fun nativeLoadState(bytes: ByteArray): Boolean
    external fun nativeReset()
    external fun nativeSetPaused(paused: Boolean)
    external fun nativeStepInstruction()
    external fun nativeSetPadButtons(mask: Int)
    external fun nativeGetDebugSummary(): String

    fun parseDebugSummary(raw: String): DebugSnapshotUi {
        if (raw.isBlank()) return DebugSnapshotUi()
        val map = mutableMapOf<String, String>()
        val logs = mutableListOf<String>()
        raw.lineSequence().forEach { line ->
            val idx = line.indexOf('=')
            if (idx > 0) {
                val key = line.substring(0, idx)
                val value = line.substring(idx + 1)
                if (key == "LOG") {
                    logs.add(value)
                } else {
                    map[key] = value
                }
            }
        }
        return DebugSnapshotUi(
            title = map["TITLE"] ?: "PS2Droid",
            state = map["STATE"] ?: "RUNNING",
            pc = map["PC"] ?: "0x00000000",
            instrHex = map["INSTR"] ?: "0x00000000",
            disasm = map["DISASM"] ?: "nop",
            frames = map["FRAMES"] ?: "0",
            eeOps = map["EE_OPS"] ?: "0",
            vu0Ops = map["VU0_OPS"] ?: "0",
            vu1Ops = map["VU1_OPS"] ?: "0",
            iopOps = map["IOP_OPS"] ?: "0",
            vif1Cmds = map["VIF1"] ?: "0",
            dmac = map["DMAC"] ?: "0",
            gif = map["GIF"] ?: "0",
            gsPrim = map["GS_PRIM"] ?: "0",
            spu2Voices = map["SPU2"] ?: "0",
            frameUs = map["FRAME_US"] ?: "0",
            neonMode = map["NEON"] ?: "SCALAR",
            gsThreads = map["GS_THREADS"] ?: "1",
            socProfile = map["SOC_PROFILE"] ?: "Auto",
            regs = map["REGS"] ?: "",
            logs = logs
        )
    }
}
