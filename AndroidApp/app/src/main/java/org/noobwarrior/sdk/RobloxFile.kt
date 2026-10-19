package org.noobwarrior.sdk

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray
import java.io.Closeable

internal object RobloxFileNative {
    external fun openBytes(bytes: ByteArray): Long
    external fun lastOpenError(): String
    external fun close(handle: Long)
    external fun children(handle: Long, key: Long): String
    external fun properties(handle: Long, key: Long): String
    external fun source(handle: Long, key: Long): String?
}

data class RobloxInstance(
    val key: Long,
    val className: String,
    val name: String,
    val childCount: Int,
    val isService: Boolean,
    val hasSource: Boolean,
) {
    val displayName: String
        get() = name.ifBlank { className }
}

data class RobloxProperty(
    val name: String,
    val text: String,
    val swatch: Int?,
    val bool: Boolean?,
)

class RobloxFileOpenException(message: String) : Exception(message)

class RobloxFile private constructor(private val handle: Long) : Closeable {
    companion object {
        const val ROOT_KEY = 0L

        val EXTENSIONS = setOf("rbxl", "rbxlx", "rbxm", "rbxmx")

        private val HEADER = "<roblox".toByteArray()
        private val BYTE_ORDER_MARK = byteArrayOf(0xEF.toByte(), 0xBB.toByte(), 0xBF.toByte())

        fun looksLikeRobloxFile(bytes: ByteArray): Boolean {
            var start = 0
            if (bytes.size >= BYTE_ORDER_MARK.size && BYTE_ORDER_MARK.indices.all { bytes[it] == BYTE_ORDER_MARK[it] }) {
                start = BYTE_ORDER_MARK.size
            }
            while (start < bytes.size && bytes[start].toInt().toChar().isWhitespace()) start++
            if (bytes.size - start < HEADER.size) return false
            return HEADER.indices.all { bytes[start + it] == HEADER[it] }
        }

        suspend fun open(bytes: ByteArray): RobloxFile = withContext(Dispatchers.IO) {
            val handle = RobloxFileNative.openBytes(bytes)
            if (handle == 0L) throw RobloxFileOpenException(RobloxFileNative.lastOpenError())
            RobloxFile(handle)
        }

        private fun parseColor(hex: String): Int = (0xFF000000 or hex.removePrefix("#").toLong(16)).toInt()
    }

    suspend fun children(key: Long): List<RobloxInstance> = withContext(Dispatchers.IO) {
        val array = JSONArray(RobloxFileNative.children(handle, key))
        List(array.length()) { index ->
            val json = array.getJSONObject(index)
            RobloxInstance(
                key = json.getLong("Key"),
                className = json.getString("ClassName"),
                name = json.optString("Name"),
                childCount = json.optInt("ChildCount"),
                isService = json.optBoolean("IsService"),
                hasSource = json.optBoolean("HasSource"),
            )
        }
    }

    suspend fun properties(key: Long): List<RobloxProperty> = withContext(Dispatchers.IO) {
        val array = JSONArray(RobloxFileNative.properties(handle, key))
        List(array.length()) { index ->
            val json = array.getJSONObject(index)
            RobloxProperty(
                name = json.getString("Name"),
                text = json.optString("Text"),
                swatch = json.optString("Swatch").takeIf { it.isNotEmpty() }?.let(::parseColor),
                bool = if (json.has("Bool")) json.getBoolean("Bool") else null,
            )
        }.sortedBy { it.name.lowercase() }
    }

    suspend fun source(key: Long): String? = withContext(Dispatchers.IO) { RobloxFileNative.source(handle, key) }

    override fun close() {
        RobloxFileNative.close(handle)
    }
}
