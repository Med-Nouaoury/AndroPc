package com.andropc.app.engine

import java.io.File
import java.io.IOException
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

/** How a program ended. [exitCode] is null when it had to be stopped. */
class ProgramRun(val exitCode: Int?, val milliseconds: Long, val output: String) {
    /** The test programs exit with 0 and print result=ok only when all their checks pass. */
    fun judge(): EngineTest {
        val passed = exitCode == 0 && output.lineSequence().any { it.trim() == "result=ok" }
        if (passed) return EngineTest.Passed(milliseconds, output)
        val end = if (exitCode == null) "stopped after $milliseconds ms" else "exit code $exitCode"
        return EngineTest.Failed(output + end)
    }

    companion object {
        private const val MAX_LOG = 64 * 1024

        /** Runs a program and collects what it prints. Blocks. */
        @Throws(IOException::class)
        fun start(command: List<String>, folder: File, environment: Map<String, String>, timeoutSeconds: Long): ProgramRun {
            val builder = ProcessBuilder(command).directory(folder).redirectErrorStream(true)
            builder.environment().putAll(environment)
            val start = System.nanoTime()
            val process = builder.start()
            process.outputStream.close()
            val output = StringBuffer()
            val reader = thread {
                try {
                    process.inputStream.bufferedReader().forEachLine {
                        if (output.length < MAX_LOG) output.append(it).append('\n')
                    }
                } catch (_: IOException) {
                    // The stream closes when the process is killed.
                }
            }
            val finished = process.waitFor(timeoutSeconds, TimeUnit.SECONDS)
            val milliseconds = (System.nanoTime() - start) / 1_000_000
            if (!finished) process.destroyForcibly()
            // Helpers the program left running may keep the stream open, so do not wait for its end.
            reader.join(1_000)
            return ProgramRun(if (finished) process.exitValue() else null, milliseconds, output.toString())
        }
    }
}
