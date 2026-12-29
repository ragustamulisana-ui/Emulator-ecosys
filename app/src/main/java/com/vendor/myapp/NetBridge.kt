package com.vendor.myapp

import okhttp3.Call
import okhttp3.Callback
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import java.io.IOException
import java.util.concurrent.TimeUnit

/**
 * Asynchronous OkHttp backend invoked by LuaJIT `net.http_get` / `net.http_post` via JNI.
 */
class NetBridge(
    private val onResult: (requestId: Int, statusCode: Int, body: String, error: String) -> Unit,
) {
    private val client = OkHttpClient.Builder()
        .connectTimeout(10, TimeUnit.SECONDS)
        .readTimeout(15, TimeUnit.SECONDS)
        .build()

    fun execute(requestId: Int, method: String, url: String, body: String) {
        val req = runCatching {
            val builder = Request.Builder().url(url)
            if (method.equals("POST", ignoreCase = true)) {
                builder.post(body.toRequestBody("application/json; charset=utf-8".toMediaType()))
            } else {
                builder.get()
            }
            builder.build()
        }.getOrElse { err ->
            onResult(requestId, 0, "", err.message ?: "Invalid URL")
            return
        }

        client.newCall(req).enqueue(object : Callback {
            override fun onFailure(call: Call, e: IOException) {
                onResult(requestId, 0, "", e.message ?: "Network error")
            }

            override fun onResponse(call: Call, response: okhttp3.Response) {
                response.use { res ->
                    onResult(requestId, res.code, res.body?.string().orEmpty(), "")
                }
            }
        })
    }
}
