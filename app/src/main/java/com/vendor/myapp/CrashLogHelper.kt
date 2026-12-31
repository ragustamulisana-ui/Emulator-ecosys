package com.vendor.myapp

import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.content.Context
import android.os.Build
import java.io.File
import java.io.PrintWriter
import java.io.StringWriter
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Lightweight local crash recorder so force-close details can be inspected and copied
 * directly from the launcher on devices without ADB/logcat access.
 */
object CrashLogHelper {
    private const val CRASH_FILE_NAME = "last_crash.txt"
    private const val PREFS_NAME = "myrom_crash_prefs"
    private const val KEY_LAST_EXIT_TS = "last_exit_ts"

    @Volatile
    private var installed = false

    fun install(context: Context) {
        if (installed) return
        synchronized(this) {
            if (installed) return
            val appCtx = context.applicationContext
            val previous = Thread.getDefaultUncaughtExceptionHandler()
            Thread.setDefaultUncaughtExceptionHandler { thread, throwable ->
                recordThrowable(appCtx, "Thread=${thread.name}", throwable)
                previous?.uncaughtException(thread, throwable)
            }
            installed = true
        }
    }

    fun recordThrowable(context: Context, tag: String, throwable: Throwable) {
        runCatching {
            val sw = StringWriter()
            PrintWriter(sw).use { pw -> throwable.printStackTrace(pw) }
            val ts = SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(Date())
            val report = buildString {
                appendLine("Time: $ts")
                appendLine("Type: JVM/Kotlin ($tag)")
                appendLine(sw.toString())
            }
            File(context.filesDir, CRASH_FILE_NAME).writeText(report, Charsets.UTF_8)
        }
    }

    fun readPendingCrash(context: Context): String? = runCatching {
        val file = File(context.filesDir, CRASH_FILE_NAME)
        if (file.isFile) {
            val text = file.readText(Charsets.UTF_8).trim()
            if (text.isNotEmpty()) return@runCatching text
        }
        checkHistoricalNativeExit(context)
    }.getOrNull()

    fun clearPendingCrash(context: Context) {
        runCatching {
            File(context.filesDir, CRASH_FILE_NAME).delete()
        }
    }

    private fun checkHistoricalNativeExit(context: Context): String? {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return null
        val am = context.getSystemService(ActivityManager::class.java) ?: return null
        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        val lastSeenTs = prefs.getLong(KEY_LAST_EXIT_TS, 0L)
        val reasons = am.getHistoricalProcessExitReasons(context.packageName, 0, 5)
        val latest = reasons.firstOrNull { info ->
            info.timestamp > lastSeenTs && (
                info.reason == ApplicationExitInfo.REASON_CRASH_NATIVE ||
                    info.reason == ApplicationExitInfo.REASON_CRASH ||
                    info.reason == ApplicationExitInfo.REASON_ANR
                )
        } ?: return null

        prefs.edit().putLong(KEY_LAST_EXIT_TS, latest.timestamp).apply()
        val reasonName = when (latest.reason) {
            ApplicationExitInfo.REASON_CRASH_NATIVE -> "NATIVE CRASH (SIGSEGV/SIGABRT)"
            ApplicationExitInfo.REASON_CRASH -> "APP CRASH"
            ApplicationExitInfo.REASON_ANR -> "ANR"
            else -> "EXIT(${latest.reason})"
        }
        val ts = SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(Date(latest.timestamp))
        val traceSnippet = runCatching {
            latest.traceInputStream?.bufferedReader()?.use { it.readText() }?.take(3500)
        }.getOrNull().orEmpty()

        return buildString {
            appendLine("Time: $ts")
            appendLine("Type: $reasonName")
            appendLine("Status: ${latest.status} | Process: ${latest.processName}")
            if (!latest.description.isNullOrBlank()) {
                appendLine("Description: ${latest.description}")
            }
            if (traceSnippet.isNotBlank()) {
                appendLine()
                appendLine(traceSnippet)
            }
        }
    }
}
