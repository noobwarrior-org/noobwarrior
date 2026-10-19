package org.noobwarrior.sdk

import android.util.Base64
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.Closeable

typealias ItemRow = Map<String, Any?>

data class DatabaseMeta(
    val title: String,
    val description: String,
    val version: String,
    val author: String,
    val isMutable: Boolean,
)

enum class MetaKey(val key: String) {
    Title("Title"),
    Description("Description"),
    Version("Version"),
    Author("Author"),
}

data class ColumnInfo(
    val name: String,
    val declaredType: String,
    val notNull: Boolean,
    val defaultValue: String?,
    val isPrimaryKey: Boolean,
)

data class ItemSummary(val id: Long, val name: String?, val timestamp: Long?)

class ItemIndex(private val pairs: LongArray) {
    companion object {
        val EMPTY = ItemIndex(LongArray(0))
    }

    val size: Int
        get() = pairs.size / 2

    fun idAt(index: Int): Long = pairs[index * 2]

    fun timestampAt(index: Int): Long? = pairs[index * 2 + 1].takeIf { it != Long.MIN_VALUE }

    fun ids(from: Int, to: Int): LongArray = LongArray(to - from) { idAt(from + it) }
}

data class AssetVersion(val version: Int, val storedSize: Long?)

enum class FsNodeType { Folder, Document, Shortcut }

data class FsNode(
    val id: Long,
    val parentId: Long?,
    val name: String,
    val type: FsNodeType,
    val size: Long,
    val createdAt: Long,
    val modifiedAt: Long,
    val shortcutType: ItemType?,
    val shortcutItemId: Long?,
) {
    val extension: String
        get() = name.substringAfterLast('.', "").lowercase()
}

sealed interface SqlResult {
    data class Rows(val rows: List<ItemRow>) : SqlResult
    data class Error(val message: String) : SqlResult
}

class EmuDatabase private constructor(private val handle: Long) : Closeable {
    companion object {
        private const val BLOB_KEY = "\$base64"

        suspend fun open(path: String, readOnly: Boolean = false): EmuDatabase = openHandle(path, readOnly)

        suspend fun createInMemory(): EmuDatabase = openHandle(null, readOnly = false)

        suspend fun probeTitle(path: String): String = withContext(Dispatchers.IO) { EmuDbNative.probeTitle(path) }

        suspend fun probeIcon(path: String): ByteArray = withContext(Dispatchers.IO) { EmuDbNative.probeIcon(path) }

        suspend fun defaultIcon(): ByteArray = withContext(Dispatchers.IO) { EmuDbNative.defaultIcon() }

        private const val ROOT_PARENT = -1L
        private const val NO_ID = -1L

        private fun Long?.orRoot(): Long = this ?: ROOT_PARENT

        private fun JSONObject.toFsNode() = FsNode(
            id = getLong("Id"),
            parentId = if (isNull("ParentId")) null else getLong("ParentId"),
            name = getString("Name"),
            type = FsNodeType.entries.getOrElse(getInt("Type")) { FsNodeType.Document },
            size = optLong("Size"),
            createdAt = optLong("CreatedAt"),
            modifiedAt = optLong("ModifiedAt"),
            shortcutType = if (isNull("ShortcutItemType")) null else ItemType.entries.getOrNull(getInt("ShortcutItemType")),
            shortcutItemId = if (isNull("ShortcutItemId")) null else getLong("ShortcutItemId"),
        )

        private suspend fun openHandle(path: String?, readOnly: Boolean): EmuDatabase =
            withContext(Dispatchers.IO) { openBlocking(path, readOnly) }

        internal fun openBlocking(path: String?, readOnly: Boolean): EmuDatabase {
            val handle = EmuDbNative.open(path, readOnly)
            if (handle == 0L) throw EmuDatabaseException(SqlResponse.CantOpen, EmuDbNative.lastOpenError())
            return EmuDatabase(handle)
        }

        private fun JSONObject.toRow(): ItemRow = keys().asSequence().associateWith { fromJson(get(it)) }

        private fun JSONArray.toRows(): List<ItemRow> = List(length()) { getJSONObject(it).toRow() }

        private fun fromJson(value: Any?): Any? = when {
            value == null || value == JSONObject.NULL -> null
            value is JSONObject && value.has(BLOB_KEY) -> Base64.decode(value.getString(BLOB_KEY), Base64.NO_WRAP)
            else -> value
        }

        private fun toJson(value: Any?): Any = when (value) {
            null -> JSONObject.NULL
            is ByteArray -> JSONObject().put(BLOB_KEY, Base64.encodeToString(value, Base64.NO_WRAP))
            is Int, is Long, is Double, is Boolean, is String -> value
            is Float -> value.toDouble()
            is Short -> value.toLong()
            is Byte -> value.toLong()
            else -> throw IllegalArgumentException("Unsupported column value: ${value::class.simpleName}")
        }

        private fun ItemRow.toJsonString(): String =
            JSONObject().also { json -> forEach { (column, value) -> json.put(column, toJson(value)) } }.toString()
    }

    private suspend fun <T> io(block: () -> T): T = withContext(Dispatchers.IO) { block() }

    private fun requireSuccess(code: Int): SqlResponse {
        val response = SqlResponse.fromCode(code)
        if (!response.succeeded) throw EmuDatabaseException(response, EmuDbNative.lastError(handle))
        return response
    }

    suspend fun isDirty(): Boolean = io { EmuDbNative.isDirty(handle) }

    suspend fun isInMemory(): Boolean = io { EmuDbNative.isMemory(handle) }

    suspend fun isReadOnly(): Boolean = io { EmuDbNative.isReadOnly(handle) }

    suspend fun filePath(): String = io { EmuDbNative.getFilePath(handle) }

    suspend fun save() {
        io { requireSuccess(EmuDbNative.save(handle)) }
    }

    suspend fun saveAs(path: String) {
        io { requireSuccess(EmuDbNative.saveAs(handle, path)) }
    }

    suspend fun meta(): DatabaseMeta = io {
        val json = JSONObject(EmuDbNative.getMeta(handle))
        DatabaseMeta(
            title = json.optString("Title"),
            description = json.optString("Description"),
            version = json.optString("Version"),
            author = json.optString("Author"),
            isMutable = json.optBoolean("Mutable", true),
        )
    }

    suspend fun setMeta(key: MetaKey, value: String) {
        io { requireSuccess(EmuDbNative.setMeta(handle, key.key, value)) }
    }

    suspend fun icon(): ByteArray = io { EmuDbNative.getIcon(handle) }

    suspend fun setIcon(icon: ByteArray) {
        io { requireSuccess(EmuDbNative.setIcon(handle, icon)) }
    }

    suspend fun count(type: ItemType): Long = io { EmuDbNative.countItems(handle, type.ordinal) }

    suspend fun columns(type: ItemType): List<ColumnInfo> = io {
        JSONArray(EmuDbNative.getColumns(handle, type.ordinal)).toRows().map { column ->
            ColumnInfo(
                name = column["name"] as String,
                declaredType = column["type"] as? String ?: "",
                notNull = (column["notnull"] as? Number)?.toInt() == 1,
                defaultValue = column["dflt_value"]?.toString(),
                isPrimaryKey = ((column["pk"] as? Number)?.toInt() ?: 0) > 0,
            )
        }
    }

    suspend fun list(type: ItemType, search: String = "", limit: Int = 50, offset: Int = 0): List<ItemSummary> = io {
        JSONArray(EmuDbNative.listItems(handle, type.ordinal, search, limit, offset)).toRows().map { row ->
            ItemSummary(
                id = (row["Id"] as Number).toLong(),
                name = row["Name"] as? String,
                timestamp = (row["Timestamp"] as? Number)?.toLong(),
            )
        }
    }

    suspend fun index(type: ItemType, search: String = ""): ItemIndex =
        io { ItemIndex(EmuDbNative.itemIndex(handle, type.ordinal, search)) }

    suspend fun names(type: ItemType, ids: LongArray): Map<Long, String> = io {
        val json = JSONObject(EmuDbNative.itemNames(handle, type.ordinal, ids))
        json.keys().asSequence().associate { it.toLong() to json.getString(it) }
    }

    suspend fun image(type: ItemType, id: Long): ByteArray? = io { EmuDbNative.itemImage(handle, type.ordinal, id) }

    suspend fun createImageAsset(name: String, image: ByteArray): Long =
        io { requireCreated(EmuDbNative.createImageAsset(handle, name, image), "the image asset") }

    suspend fun attachHeadshot(userId: Long, image: ByteArray) {
        io { requireSuccess(EmuDbNative.attachHeadshot(handle, userId, image)) }
    }

    suspend fun assetData(assetId: Long): ByteArray? = io { EmuDbNative.assetData(handle, assetId) }

    suspend fun assetVersions(assetId: Long): List<AssetVersion> = io {
        JSONArray(EmuDbNative.assetVersions(handle, assetId)).toRows().map { row ->
            AssetVersion(
                version = (row["Version"] as Number).toInt(),
                storedSize = (row["Size"] as? Number)?.toLong(),
            )
        }
    }

    suspend fun assetVersionData(assetId: Long, version: Int): ByteArray =
        io {
            EmuDbNative.assetVersionData(handle, assetId, version)
                ?: throw EmuDatabaseException(SqlResponse.MissingBlob, "Version $version has no data")
        }

    suspend fun addAssetVersion(assetId: Long, data: ByteArray): Int = io {
        EmuDbNative.addAssetVersion(handle, assetId, data).also {
            if (it < 0) throw EmuDatabaseException(SqlResponse.Failed, "Could not add a new version to asset $assetId")
        }
    }

    suspend fun removeAssetVersion(assetId: Long, version: Int) {
        io { requireSuccess(EmuDbNative.removeAssetVersion(handle, assetId, version)) }
    }

    suspend fun listFolder(parentId: Long?): List<FsNode> = io {
        val array = JSONArray(EmuDbNative.fsList(handle, parentId.orRoot()))
        List(array.length()) { array.getJSONObject(it).toFsNode() }
    }

    suspend fun node(id: Long): FsNode? = io { EmuDbNative.fsGetNode(handle, id)?.let { JSONObject(it).toFsNode() } }

    suspend fun nameExists(parentId: Long?, name: String, excludeId: Long? = null): Boolean = io {
        EmuDbNative.fsNameExists(handle, parentId.orRoot(), name, excludeId ?: NO_ID)
    }

    suspend fun createFolder(parentId: Long?, name: String): Long =
        io { requireCreated(EmuDbNative.fsCreateFolder(handle, parentId.orRoot(), name), name) }

    suspend fun createDocument(parentId: Long?, name: String, content: ByteArray): Long =
        io { requireCreated(EmuDbNative.fsCreateDocument(handle, parentId.orRoot(), name, content), name) }

    suspend fun createShortcut(parentId: Long?, name: String, type: ItemType, itemId: Long): Long =
        io { requireCreated(EmuDbNative.fsCreateShortcut(handle, parentId.orRoot(), name, type.ordinal, itemId), name) }

    suspend fun renameNode(id: Long, name: String) {
        io { requireFsSuccess(EmuDbNative.fsRename(handle, id, name), "Could not rename to $name") }
    }

    suspend fun moveNode(id: Long, newParentId: Long?) {
        io { requireFsSuccess(EmuDbNative.fsMove(handle, id, newParentId.orRoot()), "Could not move there") }
    }

    suspend fun copyNode(id: Long, destParentId: Long?): Long =
        io { requireCreated(EmuDbNative.fsCopy(handle, id, destParentId.orRoot()), "the copy") }

    suspend fun deleteNode(id: Long) {
        io { requireFsSuccess(EmuDbNative.fsDelete(handle, id), "Could not delete") }
    }

    suspend fun readDocument(id: Long): ByteArray =
        io { EmuDbNative.fsRead(handle, id) ?: throw EmuDatabaseException(SqlResponse.NotFound, "Could not read the document") }

    suspend fun writeDocument(id: Long, content: ByteArray) {
        io { requireFsSuccess(EmuDbNative.fsWrite(handle, id, content), "Could not save the document") }
    }

    private fun requireCreated(id: Long, what: String): Long {
        if (id < 0) throw EmuDatabaseException(SqlResponse.Failed, "Could not create $what")
        return id
    }

    private fun requireFsSuccess(succeeded: Boolean, message: String) {
        if (!succeeded) throw EmuDatabaseException(SqlResponse.Failed, message)
    }

    suspend fun get(type: ItemType, id: Long): ItemRow? = io {
        EmuDbNative.getItem(handle, type.ordinal, id)?.let { JSONObject(it).toRow() }
    }

    suspend fun add(type: ItemType, row: ItemRow) {
        io { requireSuccess(EmuDbNative.addItem(handle, type.ordinal, row.toJsonString())) }
    }

    suspend fun update(type: ItemType, id: Long, row: ItemRow) {
        io { requireSuccess(EmuDbNative.updateItem(handle, type.ordinal, id, row.toJsonString())) }
    }

    suspend fun delete(type: ItemType, id: Long) {
        io { requireSuccess(EmuDbNative.deleteItem(handle, type.ordinal, id)) }
    }

    suspend fun executeSql(sql: String): SqlResult = io {
        val json = JSONObject(EmuDbNative.executeSql(handle, sql))
        if (json.has("error")) SqlResult.Error(json.getString("error"))
        else SqlResult.Rows(json.getJSONArray("rows").toRows())
    }

    override fun close() {
        EmuDbNative.close(handle)
    }
}
