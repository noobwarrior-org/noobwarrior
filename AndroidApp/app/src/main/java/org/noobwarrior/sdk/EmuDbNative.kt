package org.noobwarrior.sdk

internal object EmuDbNative {
    external fun open(path: String?, readOnly: Boolean): Long
    external fun lastOpenError(): String
    external fun close(handle: Long)
    external fun lastError(handle: Long): String

    external fun isDirty(handle: Long): Boolean
    external fun isMemory(handle: Long): Boolean
    external fun isReadOnly(handle: Long): Boolean
    external fun getFilePath(handle: Long): String

    external fun save(handle: Long): Int
    external fun saveAs(handle: Long, path: String): Int

    external fun getMeta(handle: Long): String
    external fun setMeta(handle: Long, key: String, value: String): Int
    external fun getIcon(handle: Long): ByteArray
    external fun setIcon(handle: Long, icon: ByteArray): Int

    external fun countItems(handle: Long, type: Int): Long
    external fun getColumns(handle: Long, type: Int): String
    external fun listItems(handle: Long, type: Int, search: String, limit: Int, offset: Int): String
    external fun getItem(handle: Long, type: Int, id: Long): String?
    external fun addItem(handle: Long, type: Int, row: String): Int
    external fun updateItem(handle: Long, type: Int, id: Long, row: String): Int
    external fun deleteItem(handle: Long, type: Int, id: Long): Int

    external fun executeSql(handle: Long, sql: String): String

    external fun assetData(handle: Long, assetId: Long): ByteArray?
    external fun assetVersions(handle: Long, assetId: Long): String
    external fun assetVersionData(handle: Long, assetId: Long, version: Int): ByteArray?
    external fun addAssetVersion(handle: Long, assetId: Long, data: ByteArray): Int
    external fun removeAssetVersion(handle: Long, assetId: Long, version: Int): Int
    external fun itemIndex(handle: Long, type: Int, search: String): LongArray
    external fun itemNames(handle: Long, type: Int, ids: LongArray): String
    external fun itemImage(handle: Long, type: Int, id: Long): ByteArray?
    external fun createImageAsset(handle: Long, name: String, image: ByteArray): Long
    external fun attachHeadshot(handle: Long, userId: Long, image: ByteArray): Int

    external fun probeTitle(path: String): String
    external fun probeIcon(path: String): ByteArray
    external fun defaultIcon(): ByteArray

    external fun fsList(handle: Long, parentId: Long): String
    external fun fsGetNode(handle: Long, id: Long): String?
    external fun fsNameExists(handle: Long, parentId: Long, name: String, excludeId: Long): Boolean
    external fun fsCreateFolder(handle: Long, parentId: Long, name: String): Long
    external fun fsCreateDocument(handle: Long, parentId: Long, name: String, content: ByteArray): Long
    external fun fsCreateShortcut(handle: Long, parentId: Long, name: String, itemType: Int, itemId: Long): Long
    external fun fsRename(handle: Long, id: Long, name: String): Boolean
    external fun fsMove(handle: Long, id: Long, newParentId: Long): Boolean
    external fun fsCopy(handle: Long, id: Long, destParentId: Long): Long
    external fun fsDelete(handle: Long, id: Long): Boolean
    external fun fsRead(handle: Long, id: Long): ByteArray?
    external fun fsWrite(handle: Long, id: Long, content: ByteArray): Boolean
}
