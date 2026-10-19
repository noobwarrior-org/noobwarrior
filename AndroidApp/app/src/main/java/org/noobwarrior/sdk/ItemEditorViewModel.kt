package org.noobwarrior.sdk

import android.app.Application
import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.ImageBitmap
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.IOException

class ExportFile(val name: String, val bytes: ByteArray)

class ItemEditorViewModel(application: Application, savedState: SavedStateHandle) : AndroidViewModel(application), ItemLookup {
    companion object {
        private const val EXTRA_PATH = "path"
        private const val EXTRA_TYPE = "type"
        private const val EXTRA_ID = "id"
        private const val NEW_ITEM = -1L
        private const val ITEM_ICON_MAX_PX = 512

        fun intentFor(context: Context, activity: Class<*>, databasePath: String, type: ItemType, id: Long?): Intent =
            Intent(context, activity)
                .putExtra(EXTRA_PATH, databasePath)
                .putExtra(EXTRA_TYPE, type.ordinal)
                .putExtra(EXTRA_ID, id ?: NEW_ITEM)
    }

    private val resolver get() = getApplication<Application>().contentResolver
    private val path: String = savedState.get<String>(EXTRA_PATH) ?: ""
    private val type: ItemType = ItemType.entries[savedState.get<Int>(EXTRA_TYPE) ?: 0]
    private val requestedId: Long? = savedState.get<Long>(EXTRA_ID)?.takeIf { it != NEW_ITEM }

    private var db: EmuDatabase? = null
    private var acquired = false
    private val icons = ItemIcons { db }

    var editor by mutableStateOf<ItemEditorState?>(null)
        private set
    var loadError by mutableStateOf<String?>(null)
        private set
    var message by mutableStateOf<String?>(null)
        private set
    var toast by mutableStateOf<String?>(null)
        private set
    var robloxPreview by mutableStateOf<RobloxPreview?>(null)
        private set
    var finishedWithChanges by mutableStateOf(false)
        private set
    var pendingExport by mutableStateOf<ExportFile?>(null)
        private set

    init {
        viewModelScope.launch {
            try {
                val opened = OpenDatabases.acquire(path)
                acquired = true
                db = opened
                val sections = sectionsFor(opened, type)
                val id = requestedId
                editor = if (id == null) {
                    ItemEditorState.forNew(type, sections)
                } else {
                    val row = opened.get(type, id)
                    if (row == null) {
                        loadError = "${type.name} $id does not exist in this database"
                        return@launch
                    }
                    ItemEditorState.forExisting(type, id, sections, row).also { state ->
                        if (type == ItemType.Asset) state.existingVersions = opened.assetVersions(id)
                    }
                }
            } catch (e: EmuDatabaseException) {
                loadError = e.message?.takeIf { it.isNotBlank() } ?: "This database could not be opened"
            }
        }
    }

    fun consumeMessage() {
        message = null
    }

    fun consumeToast() {
        toast = null
    }

    fun consumeRobloxPreview() {
        robloxPreview = null
    }

    override suspend fun searchItems(type: ItemType, query: String): List<ItemSummary> =
        db?.list(type, query, DatabaseViewModel.PAGE_SIZE) ?: emptyList()

    override fun cachedIcon(type: ItemType, id: Long, sizePx: Int): ImageBitmap? = icons.cached(type, id, sizePx)

    override suspend fun loadIcon(type: ItemType, id: Long, sizePx: Int): ImageBitmap? = icons.load(type, id, sizePx)

    fun setPendingImage(uri: Uri) = launchSafely {
        val state = editor ?: return@launchSafely
        if (state.iconSource == IconSource.OwnData) {
            val bytes = readBytes(uri)
            if (!Images.isDecodable(bytes)) throw IOException("That file is not an image")
            state.replaceOwnImage(displayNameOf(uri), bytes)
            return@launchSafely
        }
        val png = withContext(Dispatchers.Default) { Images.readScaledPng(resolver, uri, ITEM_ICON_MAX_PX) }
            ?: throw IOException("That image could not be read")
        state.usePendingImage(png)
    }

    fun addDataVersion(uri: Uri) = launchSafely {
        val state = editor ?: return@launchSafely
        state.addData(displayNameOf(uri), readBytes(uri))
    }

    fun requestExport(version: Int) = launchSafely {
        val id = editor?.originalId ?: return@launchSafely
        val bytes = db?.assetVersionData(id, version) ?: return@launchSafely
        pendingExport = ExportFile("${exportStem()} v$version.${FileTypes.extensionFor(bytes)}", bytes)
    }

    fun requestExport(data: PendingData) {
        pendingExport = ExportFile(data.name, data.bytes)
    }

    fun consumeExport() {
        pendingExport = null
    }

    fun writeExport(export: ExportFile, uri: Uri) = launchSafely {
        withContext(Dispatchers.IO) {
            resolver.openOutputStream(uri, "wt")?.use { it.write(export.bytes) } ?: throw IOException("Could not write ${export.name}")
        }
        message = "Exported ${export.name}"
    }

    fun save() = launchSafely {
        val db = db ?: return@launchSafely
        val state = editor ?: return@launchSafely
        val parsed = state.buildRow() ?: return@launchSafely
        val newId = parsed["Id"] as Long
        val idIsTaken = state.originalId != newId && db.get(state.type, newId) != null
        if (idIsTaken) {
            state.errors["Id"] = "An item with this id already exists"
            return@launchSafely
        }

        var row = parsed
        val pendingImage = state.pendingImage
        if (pendingImage != null && state.iconSource == IconSource.ImageColumn) {
            val name = (row["Name"] as? String)?.takeIf { it.isNotBlank() } ?: "${state.type.name} $newId"
            row = row + ("ImageId" to db.createImageAsset("$name Icon", pendingImage))
        }

        val originalId = state.originalId
        if (originalId != null) state.removedVersions.forEach { db.removeAssetVersion(originalId, it) }

        if (state.isNew) db.add(state.type, row)
        else db.update(state.type, originalId!!, row + ("LastRecorded" to System.currentTimeMillis() / 1000))

        if (pendingImage != null && state.iconSource == IconSource.Headshot) db.attachHeadshot(newId, pendingImage)
        state.addedData.forEach { db.addAssetVersion(newId, it.bytes) }

        finishedWithChanges = true
    }

    fun delete() = launchSafely {
        val db = db ?: return@launchSafely
        val id = editor?.originalId ?: return@launchSafely
        db.delete(type, id)
        finishedWithChanges = true
    }

    fun preview(title: String) = launchSafely {
        val id = editor?.originalId ?: return@launchSafely
        val bytes = db?.assetData(id)
        if (bytes == null || !RobloxFile.looksLikeRobloxFile(bytes)) {
            toast = "This item can't be previewed"
            return@launchSafely
        }
        robloxPreview = RobloxPreview(bytes, title)
    }

    override fun onCleared() {
        if (acquired) OpenDatabases.release(path)
    }

    private suspend fun readBytes(uri: Uri): ByteArray = withContext(Dispatchers.IO) {
        resolver.openInputStream(uri)?.use { it.readBytes() } ?: throw IOException("That file could not be read")
    }

    private suspend fun displayNameOf(uri: Uri): String =
        ProjectsViewModel.displayNameOf(getApplication(), uri) ?: "Imported file"

    private fun exportStem(): String {
        val state = editor
        val name = (state?.values?.get("Name") as? String)?.takeIf { it.isNotBlank() }
        return ProjectsViewModel.safeFileName(name ?: "${type.name} ${state?.originalId ?: ""}").ifEmpty { type.name }
    }

    private suspend fun sectionsFor(db: EmuDatabase, type: ItemType): List<FieldSection> {
        val columns = if (ItemFields.hasHandWrittenFields(type)) emptyList() else db.columns(type)
        return ItemFields.sectionsFor(type, columns)
    }

    private fun launchSafely(block: suspend () -> Unit): Job = viewModelScope.launch {
        try {
            block()
        } catch (e: EmuDatabaseException) {
            message = e.message?.takeIf { it.isNotBlank() } ?: "Database error: ${e.response}"
        } catch (e: IOException) {
            message = e.message ?: "File error"
        }
    }
}
