package org.noobwarrior.sdk

import android.app.Application
import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.util.UUID

class RobloxFileViewModel(application: Application, savedState: SavedStateHandle) : AndroidViewModel(application) {
    companion object {
        private const val EXTRA_URI = "uri"
        private const val EXTRA_CACHE_FILE = "cacheFile"
        private const val EXTRA_TITLE = "title"
        private const val CACHE_FOLDER = "roblox-preview"

        fun intentForUri(context: Context, activity: Class<*>, uri: Uri, title: String): Intent =
            Intent(context, activity)
                .putExtra(EXTRA_URI, uri.toString())
                .putExtra(EXTRA_TITLE, title)
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)

        suspend fun intentForBytes(context: Context, activity: Class<*>, bytes: ByteArray, title: String): Intent {
            val file = withContext(Dispatchers.IO) {
                File(context.cacheDir, CACHE_FOLDER).apply { mkdirs() }
                    .resolve(UUID.randomUUID().toString())
                    .apply { writeBytes(bytes) }
            }
            return Intent(context, activity)
                .putExtra(EXTRA_CACHE_FILE, file.absolutePath)
                .putExtra(EXTRA_TITLE, title)
        }
    }

    private val cacheFile: File? = savedState.get<String>(EXTRA_CACHE_FILE)?.let(::File)
    private val sourceUri: Uri? = savedState.get<String>(EXTRA_URI)?.let(Uri::parse)

    val title: String = savedState.get<String>(EXTRA_TITLE) ?: "Roblox file"

    private var file: RobloxFile? = null
    val children = mutableStateMapOf<Long, List<RobloxInstance>>()
    val expanded = mutableStateListOf<Long>()
    var loading by mutableStateOf(true)
        private set
    var error by mutableStateOf<String?>(null)
        private set
    var selected by mutableStateOf<RobloxInstance?>(null)
        private set
    var properties by mutableStateOf<List<RobloxProperty>>(emptyList())
        private set
    var source by mutableStateOf<String?>(null)

    init {
        viewModelScope.launch {
            try {
                val bytes = withContext(Dispatchers.IO) { readSource() }
                val opened = RobloxFile.open(bytes)
                file = opened
                children[RobloxFile.ROOT_KEY] = opened.children(RobloxFile.ROOT_KEY)
            } catch (e: RobloxFileOpenException) {
                error = e.message
            } catch (e: IOException) {
                error = e.message ?: "The file could not be read"
            } finally {
                loading = false
            }
        }
    }

    fun visibleRows(): List<Pair<RobloxInstance, Int>> {
        val rows = mutableListOf<Pair<RobloxInstance, Int>>()
        fun walk(key: Long, depth: Int) {
            children[key].orEmpty().forEach { instance ->
                rows += instance to depth
                if (instance.key in expanded) walk(instance.key, depth + 1)
            }
        }
        walk(RobloxFile.ROOT_KEY, 0)
        return rows
    }

    fun toggle(instance: RobloxInstance) {
        val opened = file ?: return
        if (instance.key in expanded) {
            expanded.remove(instance.key)
            return
        }
        viewModelScope.launch {
            if (instance.key !in children) children[instance.key] = opened.children(instance.key)
            expanded.add(instance.key)
        }
    }

    fun select(instance: RobloxInstance) {
        val opened = file ?: return
        selected = instance
        source = null
        viewModelScope.launch { properties = opened.properties(instance.key) }
    }

    fun showSource(instance: RobloxInstance) {
        val opened = file ?: return
        viewModelScope.launch { source = opened.source(instance.key) ?: "" }
    }

    fun clearSelection() {
        selected = null
        source = null
    }

    override fun onCleared() {
        file?.close()
        cacheFile?.delete()
    }

    private fun readSource(): ByteArray {
        cacheFile?.let { return it.readBytes() }
        val uri = sourceUri ?: throw IOException("Nothing to open")
        return getApplication<Application>().contentResolver.openInputStream(uri)?.use { it.readBytes() }
            ?: throw IOException("The file could not be read")
    }
}
