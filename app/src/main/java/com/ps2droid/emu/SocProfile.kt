package com.ps2droid.emu

import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import com.virtualapplications.play.PlayPerfConfig

enum class SocTier(
    val displayName: String,
    val familySummary: String,
    val gsThreads: Int,
    val simdNeon: Boolean,
    val pinBigCores: Boolean,
    val eeCycleBudget: Int,
    val frameSkip: Int,
    val recommendedFilter: VideoFilterMode,
    val playResFactor: Int,
    val playVulkanRecommended: Boolean,
    val tuningNotes: String
) {
    HELIO_G81_PLUS(
        displayName = "MediaTek Helio G81 / G85 / G88 / G91",
        familySummary = "2× Cortex-A75 + Mali-G52 MC2",
        gsThreads = 1,
        simdNeon = true,
        pinBigCores = true,
        eeCycleBudget = 80_000,
        frameSkip = 0,
        recommendedFilter = VideoFilterMode.BILINEAR,
        playResFactor = 1,
        playVulkanRecommended = false,
        tuningNotes = "NEON + afinación 2× A75 + Play! 1x OpenGL ES 3.0 estable en Mali-G52."
    ),
    HELIO_G96_G99_PLUS(
        displayName = "MediaTek Helio G96 / G99 / G100 / G200",
        familySummary = "2× Cortex-A76 + Mali-G57 MC2",
        gsThreads = 2,
        simdNeon = true,
        pinBigCores = true,
        eeCycleBudget = 110_000,
        frameSkip = 0,
        recommendedFilter = VideoFilterMode.BILINEAR,
        playResFactor = 1,
        playVulkanRecommended = false,
        tuningNotes = "NEON 2T + Play! 1x OpenGL ES 3.0 con filtrado bilineal en Mali-G57."
    ),
    DIMENSITY_7020_PVR(
        displayName = "MediaTek Dimensity 7020 / 7025",
        familySummary = "2× Cortex-A78 + IMG BXM-8-256",
        gsThreads = 2,
        simdNeon = true,
        pinBigCores = true,
        eeCycleBudget = 120_000,
        frameSkip = 0,
        recommendedFilter = VideoFilterMode.BILINEAR,
        playResFactor = 1,
        playVulkanRecommended = false,
        tuningNotes = "OpenGL ES 3.0 nativo estable para GPU IMG PowerVR/BXM + 2 hilos GS."
    ),
    DIMENSITY_7000_PLUS(
        displayName = "MediaTek Dimensity 7050 / 7200 / 7300+ / 8xxx / 9xxx",
        familySummary = "Cortex-A78/A715 + Mali-G68/G610/G615",
        gsThreads = 4,
        simdNeon = true,
        pinBigCores = true,
        eeCycleBudget = 160_000,
        frameSkip = 0,
        recommendedFilter = VideoFilterMode.PS2_CRT,
        playResFactor = 1,
        playVulkanRecommended = false,
        tuningNotes = "4 hilos GS + CRT PS2 + Play! 1x nativo (texturas exactas); 2x opcional en Mali-G610/G615."
    ),
    EXYNOS_1300_MALI(
        displayName = "Samsung Exynos 1330 / 1380",
        familySummary = "Cortex-A78 + Mali-G68 MP2/MP5",
        gsThreads = 2,
        simdNeon = true,
        pinBigCores = true,
        eeCycleBudget = 130_000,
        frameSkip = 0,
        recommendedFilter = VideoFilterMode.BILINEAR,
        playResFactor = 1,
        playVulkanRecommended = false,
        tuningNotes = "Cortex-A78 big-core + Play! 1x GLES 3.0 optimizado para Mali-G68."
    ),
    EXYNOS_1480_XCLIPSE(
        displayName = "Samsung Exynos 1480 / 1580 / 2200 / 2400+",
        familySummary = "Cortex-A78/A720 + Xclipse RDNA",
        gsThreads = 4,
        simdNeon = true,
        pinBigCores = true,
        eeCycleBudget = 180_000,
        frameSkip = 0,
        recommendedFilter = VideoFilterMode.PS2_CRT,
        playResFactor = 1,
        playVulkanRecommended = false,
        tuningNotes = "Máximo rendimiento: 4 hilos GS + Play! 1x nativo; 2x/Vulkan opcional (RDNA)."
    ),
    SNAPDRAGON_6XX(
        displayName = "Qualcomm Snapdragon 660 / 680 / 685 / 695",
        familySummary = "Kryo (A73/A76/A78) + Adreno 610/619",
        gsThreads = 2,
        simdNeon = true,
        pinBigCores = true,
        eeCycleBudget = 120_000,
        frameSkip = 0,
        recommendedFilter = VideoFilterMode.BILINEAR,
        playResFactor = 1,
        playVulkanRecommended = false,
        tuningNotes = "NEON + 2 hilos GS + Play! 1x GLES 3.0 para Adreno 610/619."
    ),
    SNAPDRAGON_6_GEN1_PLUS(
        displayName = "Qualcomm Snapdragon 6 Gen 1/3/4 · Serie 7 & 8",
        familySummary = "Kryo A78/A720 + Adreno 710+",
        gsThreads = 4,
        simdNeon = true,
        pinBigCores = true,
        eeCycleBudget = 180_000,
        frameSkip = 0,
        recommendedFilter = VideoFilterMode.PS2_CRT,
        playResFactor = 1,
        playVulkanRecommended = false,
        tuningNotes = "4 hilos GS + Play! 1x nativo; 2x/Vulkan opcional en Adreno 7xx/8xx."
    ),
    GENERIC_ARM64(
        displayName = "ARM64 Genérico Optimizado",
        familySummary = "ARMv8-A NEON + OpenGL ES 3.0",
        gsThreads = 2,
        simdNeon = true,
        pinBigCores = true,
        eeCycleBudget = 100_000,
        frameSkip = 0,
        recommendedFilter = VideoFilterMode.BILINEAR,
        playResFactor = 1,
        playVulkanRecommended = false,
        tuningNotes = "Perfil balanceado universal ARMv8-A con NEON y OpenGL ES 3.0."
    );

    fun toPlayPerfConfig(
        vulkanSupported: Boolean,
        audioEnabled: Boolean = true,
        widescreen: Boolean = false
    ): PlayPerfConfig = PlayPerfConfig(
        useVulkan = vulkanSupported && playVulkanRecommended,
        resFactor = playResFactor,
        bilinearFilter = false, // muestreo nativo PS2: evita texturas borrosas/artefactos
        ramReads = true,
        widescreen = widescreen,
        limitFramerate = true,
        audioEnabled = audioEnabled
    )
}

fun supportsVulkanHardware(context: Context): Boolean =
    context.packageManager.hasSystemFeature(PackageManager.FEATURE_VULKAN_HARDWARE_LEVEL)

data class DetectedHardware(
    val socRaw: String,
    val gpuVendor: String,
    val gpuRenderer: String,
    val tier: SocTier
)

object SocDetector {
    fun rawSocString(): String {
        val socModel = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            Build.SOC_MODEL.orEmpty()
        } else {
            ""
        }
        val socMfg = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            Build.SOC_MANUFACTURER.orEmpty()
        } else {
            ""
        }
        return listOf(socMfg, socModel, Build.HARDWARE, Build.BOARD)
            .filter { it.isNotBlank() && it != Build.UNKNOWN }
            .distinct()
            .joinToString(" / ")
            .ifBlank { "Android ARM64" }
    }

    fun detect(gpuVendor: String, gpuRenderer: String): DetectedHardware {
        val socRaw = rawSocString()
        val combined = "$socRaw $gpuVendor $gpuRenderer".uppercase()

        val tier = when {
            // Samsung Exynos 1480 / 1580 / 2200 / 2400+ (Xclipse AMD RDNA)
            combined.contains("XCLIPSE") ||
                combined.contains("S5E8845") || combined.contains("EXYNOS 1480") ||
                combined.contains("S5E8855") || combined.contains("EXYNOS 1580") ||
                combined.contains("S5E9925") || combined.contains("S5E9945") ||
                combined.contains("EXYNOS 2200") || combined.contains("EXYNOS 2400") ||
                combined.contains("EXYNOS 2500") -> SocTier.EXYNOS_1480_XCLIPSE

            // Samsung Exynos 1330 / 1380 (Mali-G68)
            combined.contains("S5E8535") || combined.contains("EXYNOS 1330") ||
                combined.contains("S5E8835") || combined.contains("EXYNOS 1380") ||
                combined.contains("EXYNOS 13") -> SocTier.EXYNOS_1300_MALI

            // Qualcomm Snapdragon 6 Gen 1 / 6 Gen 3 / 6 Gen 4 / 7 / 8 (Adreno 710+)
            combined.contains("SM6450") || combined.contains("SM6475") ||
                combined.contains("SM6650") || combined.contains("6 GEN") ||
                combined.contains("SM7") || combined.contains("SM8") ||
                Regex("ADRENO\\s*\\(TM\\)\\s*[789]\\d\\d").containsMatchIn(combined) ->
                SocTier.SNAPDRAGON_6_GEN1_PLUS

            // Qualcomm Snapdragon 660 / 662 / 665 / 680 / 685 / 695 (Adreno 610/619)
            combined.contains("SM6115") || combined.contains("SM6125") ||
                combined.contains("SM6225") || combined.contains("SM6375") ||
                combined.contains("SDM660") || combined.contains("QCOM") ||
                combined.contains("QUALCOMM") || combined.contains("ADRENO") ->
                SocTier.SNAPDRAGON_6XX

            // MediaTek Dimensity 7020 / 7025 (IMG PowerVR)
            combined.contains("MT6855") || combined.contains("7020") ||
                combined.contains("7025") ||
                (combined.contains("DIMENSITY") && (combined.contains("BXM") || combined.contains("POWERVR"))) ->
                SocTier.DIMENSITY_7020_PVR

            // MediaTek Dimensity 7050 / 7200 / 7300 / 7400 / 8xxx / 9xxx
            combined.contains("MT6877") || combined.contains("MT6886") ||
                combined.contains("MT6878") || combined.contains("MT689") ||
                combined.contains("MT698") || combined.contains("MT699") ||
                Regex("DIMENSITY\\s*[789]\\d\\d\\d").containsMatchIn(combined) ||
                combined.contains("MALI-G610") || combined.contains("MALI-G615") ||
                combined.contains("IMMORTALIS") -> SocTier.DIMENSITY_7000_PLUS

            // MediaTek Helio G96 / G99 / G100 / G200 (Mali-G57)
            combined.contains("MT6789") || combined.contains("MT6781") ||
                combined.contains("G96") || combined.contains("G99") ||
                combined.contains("G100") || combined.contains("G200") ||
                combined.contains("MALI-G57") -> SocTier.HELIO_G96_G99_PLUS

            // MediaTek Helio G81 / G85 / G88 / G91 (Mali-G52)
            combined.contains("MT6769") || combined.contains("MT6768") ||
                combined.contains("G81") || combined.contains("G85") ||
                combined.contains("G88") || combined.contains("G91") ||
                combined.contains("MALI-G52") -> SocTier.HELIO_G81_PLUS

            else -> SocTier.GENERIC_ARM64
        }

        return DetectedHardware(
            socRaw = socRaw,
            gpuVendor = gpuVendor,
            gpuRenderer = gpuRenderer,
            tier = tier
        )
    }
}
