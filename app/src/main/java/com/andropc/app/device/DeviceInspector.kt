package com.andropc.app.device

import android.app.ActivityManager
import android.content.Context
import android.os.Build
import android.os.StatFs
import android.system.Os
import android.system.OsConstants

class DeviceInspector(private val context: Context) {
    fun inspect(): DeviceReport {
        val memory = ActivityManager.MemoryInfo()
        context.getSystemService(ActivityManager::class.java).getMemoryInfo(memory)
        val chip = if (Build.VERSION.SDK_INT >= 31) {
            "${Build.SOC_MANUFACTURER} ${Build.SOC_MODEL}".takeIf { Build.SOC_MODEL != Build.UNKNOWN }
        } else {
            null
        }
        return DeviceReport(
            model = "${Build.MANUFACTURER} ${Build.MODEL}",
            chip = chip,
            androidVersion = Build.VERSION.RELEASE,
            // The first entry is the real CPU; emulators may list arm64 later as a translated ABI.
            isArm64 = Build.SUPPORTED_ABIS.firstOrNull() == "arm64-v8a",
            totalRamBytes = memory.totalMem,
            freeStorageBytes = StatFs(context.filesDir.path).availableBytes,
            pageSizeBytes = Os.sysconf(OsConstants._SC_PAGESIZE),
            gpu = VulkanProbe.read(),
        )
    }
}
