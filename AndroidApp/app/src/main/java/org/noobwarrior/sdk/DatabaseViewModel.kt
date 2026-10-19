package org.noobwarrior.sdk

import android.app.Application
import android.net.Uri
import android.util.LruCache
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.time.Instant
import java.time.YearMonth
import java.time.ZoneId

data class TimelineMarker(val month: YearMonth?, val startIndex: Int, val count: Int)

enum class FileSort(val label: String) { Name("Name"), Modified("Date modified"), Size("Size") }

class RobloxPreview(val bytes: ByteArray, val title: String)

enum class DatabaseSection { Overview, Items, Files }

data class ItemEditRequest(val type: ItemType, val id: Long?)

class DatabaseViewModel(application: Application, savedState: SavedStateHandle) : AndroidViewModel(application), ItemLookup {
    companion object {
        const val EXTRA_PATH = "path"
        const val PAGE_SIZE = 50
        private const val DATABASE_ICON_PX = 256
    }

    private val resolver get() = getApplication<Application>().contentResolver

    val file = File(savedState.get<String>(EXTRA_PATH) ?: "")

    private var db: EmuDatabase? = null
    private var acquired = false
    private val icons = ItemIcons { db }

    var section by mutableStateOf(DatabaseSection.Overview)
    var editRequest by mutableStateOf<ItemEditRequest?>(null)
        private set

    var openError by mutableStateOf<String?>(null)
        private set
    var isReady by mutableStateOf(false)
        private set
    var isDirty by mutableStateOf(false)
        private set
    var meta by mutableStateOf<DatabaseMeta?>(null)
        private set
    var icon by mutableStateOf<ByteArray?>(null)
        private set
    var counts by mutableStateOf<Map<ItemType, Long>>(emptyMap())
        private set
    var message by mutableStateOf<String?>(null)
        private set
    var toast by mutableStateOf<String?>(null)
        private set
    var robloxPreview by mutableStateOf<RobloxPreview?>(null)
        private set
    var finished by mutableStateOf(false)
        private set

    var selectedType by mutableStateOf(ItemType.Asset)
        private set
    var search by mutableStateOf("")
        private set
    var index by mutableStateOf(ItemIndex.EMPTY)
        private set
    var timeline by mutableStateOf<List<TimelineMarker>>(emptyList())
        private set
    private val namePages = HashMap<Int, MutableState<Map<Long, String>?>>()
    private val loadingPages = HashSet<Int>()
    private var itemsGeneration = 0
    private var itemsJob: Job? = null

    var folderPath by mutableStateOf<List<FsNode>>(emptyList())
        private set
    var folderItems by mutableStateOf<List<FsNode>>(emptyList())
        private set
    var fileSort by mutableStateOf(FileSort.Name)
        private set
    var fileGrid by mutableStateOf(false)
    var document by mutableStateOf<DocumentEditorState?>(null)
        private set

    var showSql by mutableStateOf(false)
    var sqlText by mutableStateOf("")
    var sqlResult by mutableStateOf<SqlResult?>(null)
        private set

    val currentFolderId: Long?
        get() = folderPath.lastOrNull()?.id

    init {
        viewModelScope.launch {
            try {
                db = OpenDatabases.acquire(file.absolutePath)
                acquired = true
                refreshProjectState()
                reloadItems()
                refreshFolder()
                isReady = true
            } catch (e: EmuDatabaseException) {
                openError = e.message?.takeIf { it.isNotBlank() } ?: "This database could not be opened"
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

    fun consumeEditRequest() {
        editRequest = null
    }

    fun onItemEdited() = launchSafely {
        icons.clear()
        refreshProjectState()
        reloadItems()
    }

    fun saveProject() = launchSafely {
        val db = db ?: return@launchSafely
        db.save()
        isDirty = db.isDirty()
        message = "Saved"
    }

    fun close(saveFirst: Boolean) = launchSafely {
        if (saveFirst) db?.save()
        finished = true
    }

    fun updateMeta(changes: Map<MetaKey, String>) = launchSafely {
        val db = db ?: return@launchSafely
        changes.forEach { (key, value) -> db.setMeta(key, value) }
        refreshProjectState()
        message = "Database details updated"
    }

    fun setIconFromImage(uri: Uri) = launchSafely {
        val db = db ?: return@launchSafely
        val png = withContext(Dispatchers.Default) { Images.readScaledPng(resolver, uri, DATABASE_ICON_PX) }
            ?: throw IOException("That image could not be read")
        db.setIcon(png)
        refreshProjectState()
    }

    fun resetIcon() = launchSafely {
        val db = db ?: return@launchSafely
        db.setIcon(EmuDatabase.defaultIcon())
        refreshProjectState()
    }

    fun selectType(type: ItemType) {
        if (type == selectedType) return
        selectedType = type
        reloadItems()
    }

    fun updateSearch(text: String) {
        search = text
        reloadItems()
    }

    fun namePage(page: Int): State<Map<Long, String>?> = namePages.getOrPut(page) { mutableStateOf(null) }

    fun ensureItemsLoaded(firstIndex: Int, lastIndex: Int) {
        if (index.size == 0) return
        val firstPage = (firstIndex / PAGE_SIZE).coerceAtLeast(0)
        val lastPage = ((lastIndex / PAGE_SIZE) + 1).coerceAtMost((index.size - 1) / PAGE_SIZE)
        for (page in firstPage..lastPage) loadPage(page)
    }

    override fun cachedIcon(type: ItemType, id: Long, sizePx: Int): ImageBitmap? = icons.cached(type, id, sizePx)

    override suspend fun loadIcon(type: ItemType, id: Long, sizePx: Int): ImageBitmap? = icons.load(type, id, sizePx)

    override suspend fun searchItems(type: ItemType, query: String): List<ItemSummary> =
        db?.list(type, query, PAGE_SIZE) ?: emptyList()

    fun runSql() = launchSafely {
        val db = db ?: return@launchSafely
        if (sqlText.isBlank()) return@launchSafely
        sqlResult = db.executeSql(sqlText)
        icons.clear()
        refreshProjectState()
        reloadItems()
        refreshFolder()
    }

    fun setSort(sort: FileSort) {
        fileSort = sort
        folderItems = sorted(folderItems)
    }

    fun openFolder(node: FsNode) = launchSafely {
        folderPath = folderPath + node
        refreshFolder()
    }

    fun navigateToDepth(depth: Int) = launchSafely {
        folderPath = folderPath.take(depth)
        refreshFolder()
    }

    fun navigateUp(): Boolean {
        if (folderPath.isEmpty()) return false
        navigateToDepth(folderPath.size - 1)
        return true
    }

    suspend fun foldersIn(parentId: Long?): List<FsNode> =
        db?.listFolder(parentId)?.filter { it.type == FsNodeType.Folder }?.sortedBy { it.name.lowercase() } ?: emptyList()

    fun createFolder(name: String) = fileOperation { db -> db.createFolder(currentFolderId, name.trim()) }

    fun createTextDocument(name: String) = fileOperation { db ->
        val id = db.createDocument(currentFolderId, name.trim(), ByteArray(0))
        db.node(id)?.let { openDocument(it) }
    }

    fun createShortcut(type: ItemType, item: ItemSummary) = fileOperation { db ->
        val name = item.name?.takeIf { it.isNotBlank() } ?: "${type.name} ${item.id}"
        db.createShortcut(currentFolderId, name, type, item.id)
    }

    fun importFile(uri: Uri) = fileOperation { db ->
        val displayName = ProjectsViewModel.displayNameOf(getApplication(), uri) ?: "Imported file"
        val bytes = withContext(Dispatchers.IO) {
            resolver.openInputStream(uri)?.use { it.readBytes() } ?: throw IOException("Could not read $displayName")
        }
        db.createDocument(currentFolderId, availableName(db, currentFolderId, displayName), bytes)
        message = "Imported $displayName"
    }

    fun exportFile(node: FsNode, uri: Uri) = launchSafely {
        val db = db ?: return@launchSafely
        val bytes = db.readDocument(node.id)
        withContext(Dispatchers.IO) {
            resolver.openOutputStream(uri, "wt")?.use { it.write(bytes) } ?: throw IOException("Could not write ${node.name}")
        }
        message = "Exported ${node.name}"
    }

    fun renameNode(node: FsNode, name: String) = fileOperation { db ->
        val trimmed = name.trim()
        if (db.nameExists(node.parentId, trimmed, excludeId = node.id)) {
            message = "Something named $trimmed is already in this folder"
            return@fileOperation
        }
        db.renameNode(node.id, trimmed)
    }

    fun copyNode(node: FsNode) = fileOperation { db -> db.copyNode(node.id, currentFolderId) }

    fun moveNode(node: FsNode, destinationId: Long?) = fileOperation { db ->
        db.moveNode(node.id, destinationId)
        message = "Moved ${node.name}"
    }

    fun deleteNode(node: FsNode) = fileOperation { db ->
        db.deleteNode(node.id)
        message = "Deleted ${node.name}"
    }

    fun openNode(node: FsNode) {
        when (node.type) {
            FsNodeType.Folder -> openFolder(node)
            FsNodeType.Shortcut -> {
                val type = node.shortcutType
                val id = node.shortcutItemId
                if (type == null || id == null) message = "This shortcut points at nothing"
                else editRequest = ItemEditRequest(type, id)
            }
            FsNodeType.Document -> launchSafely { openDocument(node) }
        }
    }

    fun saveDocument() = launchSafely {
        val db = db ?: return@launchSafely
        val state = document ?: return@launchSafely
        db.writeDocument(state.node.id, state.text.toByteArray())
        document = null
        refreshFolder()
        refreshDirty()
        message = "Saved ${state.node.name}"
    }

    fun closeDocument() {
        document = null
    }

    override fun onCleared() {
        if (acquired) OpenDatabases.release(file.absolutePath)
    }

    private suspend fun openDocument(node: FsNode) {
        val db = db ?: return
        val bytes = db.readDocument(node.id)
        if (node.extension in RobloxFile.EXTENSIONS) {
            if (RobloxFile.looksLikeRobloxFile(bytes)) robloxPreview = RobloxPreview(bytes, node.name)
            else toast = "This item can't be previewed"
            return
        }
        if (bytes.any { it == 0.toByte() }) {
            toast = "This item can't be previewed"
            return
        }
        document = DocumentEditorState(node, bytes.decodeToString())
    }

    private suspend fun refreshProjectState() {
        val db = db ?: return
        meta = db.meta()
        icon = db.icon()
        counts = ItemType.entries.associateWith { db.count(it) }
        isDirty = db.isDirty()
    }

    private suspend fun refreshDirty() {
        isDirty = db?.isDirty() ?: false
    }

    private suspend fun refreshFolder() {
        val db = db ?: return
        folderItems = sorted(db.listFolder(currentFolderId))
    }

    private fun sorted(nodes: List<FsNode>): List<FsNode> {
        val foldersFirst = compareBy<FsNode> { it.type != FsNodeType.Folder }
        return when (fileSort) {
            FileSort.Name -> nodes.sortedWith(foldersFirst.thenBy { it.name.lowercase() })
            FileSort.Modified -> nodes.sortedWith(foldersFirst.thenByDescending { it.modifiedAt })
            FileSort.Size -> nodes.sortedWith(foldersFirst.thenByDescending { it.size })
        }
    }

    private fun fileOperation(block: suspend (EmuDatabase) -> Unit) = launchSafely {
        val db = db ?: return@launchSafely
        block(db)
        refreshFolder()
        refreshDirty()
    }

    private suspend fun availableName(db: EmuDatabase, parentId: Long?, desired: String): String {
        if (!db.nameExists(parentId, desired)) return desired
        val dot = desired.lastIndexOf('.').takeIf { it > 0 }
        val stem = dot?.let { desired.substring(0, it) } ?: desired
        val extension = dot?.let { desired.substring(it) } ?: ""
        var number = 1
        while (db.nameExists(parentId, "$stem ($number)$extension")) number++
        return "$stem ($number)$extension"
    }

    private fun loadPage(page: Int) {
        val db = db ?: return
        val state = namePages.getOrPut(page) { mutableStateOf(null) }
        if (state.value != null || !loadingPages.add(page)) return
        val generation = itemsGeneration
        val type = selectedType
        val current = index
        val from = page * PAGE_SIZE
        val to = minOf(from + PAGE_SIZE, current.size)
        launchSafely {
            try {
                val names = db.names(type, current.ids(from, to))
                if (generation == itemsGeneration) state.value = names
            } finally {
                if (generation == itemsGeneration) loadingPages.remove(page)
            }
        }
    }

    private fun reloadItems() {
        val db = db ?: return
        itemsGeneration++
        itemsJob?.cancel()
        namePages.clear()
        loadingPages.clear()
        val generation = itemsGeneration
        val type = selectedType
        val query = search
        itemsJob = launchSafely {
            val loaded = db.index(type, query)
            val markers = withContext(Dispatchers.Default) { buildTimeline(loaded) }
            if (generation != itemsGeneration) return@launchSafely
            index = loaded
            timeline = markers
            ensureItemsLoaded(0, PAGE_SIZE)
        }
    }

    private fun buildTimeline(index: ItemIndex): List<TimelineMarker> {
        val zone = ZoneId.systemDefault()
        val markers = mutableListOf<TimelineMarker>()
        var currentMonth: YearMonth? = null
        var start = 0
        for (i in 0 until index.size) {
            val month = index.timestampAt(i)?.let { YearMonth.from(Instant.ofEpochSecond(it).atZone(zone)) }
            if (i == 0) currentMonth = month
            else if (month != currentMonth) {
                markers += TimelineMarker(currentMonth, start, i - start)
                currentMonth = month
                start = i
            }
        }
        if (index.size > 0) markers += TimelineMarker(currentMonth, start, index.size - start)
        return markers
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
