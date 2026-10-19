package org.noobwarrior.sdk

import android.util.LruCache
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

interface ItemLookup {
    suspend fun searchItems(type: ItemType, query: String): List<ItemSummary>
    fun cachedIcon(type: ItemType, id: Long, sizePx: Int): ImageBitmap?
    suspend fun loadIcon(type: ItemType, id: Long, sizePx: Int): ImageBitmap?
}

class ItemIcons(private val database: () -> EmuDatabase?) {
    companion object {
        const val LIST_PX = 96
        const val LARGE_PX = 256
        private const val CACHE_ENTRIES = 300
    }

    private val cache = LruCache<String, ImageBitmap>(CACHE_ENTRIES)

    fun cached(type: ItemType, id: Long, sizePx: Int): ImageBitmap? = cache.get(key(type, id, sizePx))

    suspend fun load(type: ItemType, id: Long, sizePx: Int): ImageBitmap? {
        val key = key(type, id, sizePx)
        cache.get(key)?.let { return it }
        val bytes = runCatching { database()?.image(type, id) }.getOrNull() ?: return null
        val bitmap = withContext(Dispatchers.Default) { Images.decodeSampled(bytes, sizePx)?.asImageBitmap() } ?: return null
        cache.put(key, bitmap)
        return bitmap
    }

    fun clear() {
        cache.evictAll()
    }

    private fun key(type: ItemType, id: Long, sizePx: Int) = "${type.ordinal}:$id:$sizePx"
}
