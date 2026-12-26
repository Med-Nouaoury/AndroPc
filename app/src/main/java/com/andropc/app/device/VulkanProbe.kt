package com.andropc.app.device

object VulkanProbe {
    init {
        System.loadLibrary("andropc")
    }

    private external fun nativeProbe(): String

    fun read(): GpuInfo? = GpuInfo.parse(nativeProbe())
}
