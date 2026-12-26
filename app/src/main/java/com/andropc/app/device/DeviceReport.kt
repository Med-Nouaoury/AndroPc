package com.andropc.app.device

enum class GpuFamily { ADRENO, MALI, XCLIPSE, POWERVR, OTHER }

data class GpuInfo(
    val name: String,
    val vendorId: Long,
    val apiMajor: Int,
    val apiMinor: Int,
    val driver: String?,
    val isSoftware: Boolean,
    val textureCompressionBc: Boolean,
    val geometryShader: Boolean,
    val clipDistance: Boolean,
    val transformFeedback: Boolean,
    val robustness2: Boolean,
) {
    val family: GpuFamily
        get() = when (vendorId) {
            0x5143L -> GpuFamily.ADRENO
            0x13B5L -> GpuFamily.MALI
            0x144DL -> GpuFamily.XCLIPSE
            0x1010L -> GpuFamily.POWERVR
            else -> GpuFamily.OTHER
        }

    fun supportsVulkan(major: Int, minor: Int): Boolean =
        apiMajor > major || (apiMajor == major && apiMinor >= minor)

    companion object {
        private const val TYPE_CPU = "4"

        /** Reads the "key=value" lines written by vulkan_probe.cpp; null when there is no driver. */
        fun parse(text: String): GpuInfo? {
            val values = text.lineSequence()
                .filter { '=' in it }
                .associate { it.substringBefore('=') to it.substringAfter('=') }
            val name = values["name"] ?: return null
            val api = values["api"].orEmpty().split('.').mapNotNull { it.toIntOrNull() }
            fun flag(key: String) = values[key] == "1"
            return GpuInfo(
                name = name,
                vendorId = values["vendor"]?.toLongOrNull() ?: 0,
                apiMajor = api.getOrElse(0) { 1 },
                apiMinor = api.getOrElse(1) { 0 },
                driver = values["driver"]?.takeIf { it.isNotBlank() },
                isSoftware = values["type"] == TYPE_CPU,
                textureCompressionBc = flag("bc"),
                geometryShader = flag("geometry"),
                clipDistance = flag("clipDistance"),
                transformFeedback = flag("transformFeedback"),
                robustness2 = flag("robustness2"),
            )
        }
    }
}

data class DeviceReport(
    val model: String,
    val chip: String?,
    val androidVersion: String,
    val isArm64: Boolean,
    val totalRamBytes: Long,
    val freeStorageBytes: Long,
    val pageSizeBytes: Long,
    val gpu: GpuInfo?,
) {
    val problems: List<DeviceProblem>
        get() = buildList {
            if (!isArm64) add(DeviceProblem.NOT_ARM64)
            // x86 programs assume 4 KB memory pages.
            if (pageSizeBytes > 4096) add(DeviceProblem.LARGE_PAGES)
            when {
                gpu == null || gpu.isSoftware -> add(DeviceProblem.NO_VULKAN)
                !gpu.supportsVulkan(1, 1) -> add(DeviceProblem.OLD_VULKAN)
                !gpu.supportsVulkan(1, 3) -> add(DeviceProblem.VULKAN_BELOW_1_3)
            }
            if (gpu != null && !gpu.textureCompressionBc) add(DeviceProblem.NO_BC_TEXTURES)
            if (totalRamBytes < 5_500_000_000L) add(DeviceProblem.LOW_RAM)
            if (freeStorageBytes < 10_000_000_000L) add(DeviceProblem.LOW_STORAGE)
        }

    val verdict: DeviceVerdict
        get() = when {
            problems.any { it.blocking } -> DeviceVerdict.UNSUPPORTED
            problems.isEmpty() -> DeviceVerdict.GOOD
            else -> DeviceVerdict.LIMITED
        }
}

enum class DeviceProblem(val blocking: Boolean) {
    NOT_ARM64(true),
    LARGE_PAGES(true),
    NO_VULKAN(true),
    OLD_VULKAN(true),
    VULKAN_BELOW_1_3(false),
    NO_BC_TEXTURES(false),
    LOW_RAM(false),
    LOW_STORAGE(false),
}

enum class DeviceVerdict { GOOD, LIMITED, UNSUPPORTED }
