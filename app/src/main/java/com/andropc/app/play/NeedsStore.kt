package com.andropc.app.play

import android.content.Context
import com.andropc.app.plan.NeedsReport
import java.io.File

/** Keeps the outcome of the last check of what games need. A new version of the app may do better, so it starts without one. */
class NeedsStore(context: Context) {
    private val file = File(context.filesDir, "needs.txt")
    private val installed = context.packageManager.getPackageInfo(context.packageName, 0).lastUpdateTime

    fun read(): NeedsReport? =
        if (file.exists() && file.lastModified() >= installed) NeedsReport.read(file.readText()).takeIf { it.works.isNotEmpty() } else null

    fun write(report: NeedsReport) = file.writeText(report.write())
}
