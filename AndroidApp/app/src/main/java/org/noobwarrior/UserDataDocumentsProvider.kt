package org.noobwarrior

import android.content.Context
import android.content.Intent
import android.database.Cursor
import android.database.MatrixCursor
import android.os.CancellationSignal
import android.os.Handler
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import android.provider.DocumentsContract.Root
import android.provider.DocumentsProvider
import android.webkit.MimeTypeMap
import java.io.File
import java.io.FileNotFoundException

class UserDataDocumentsProvider : DocumentsProvider() {
    companion object {
        private const val ROOT_ID = "userdata"
        private const val DOCUMENT_ID_PREFIX = "$ROOT_ID:"
        private const val MAX_SEARCH_RESULTS = 50
        private const val FALLBACK_MIME_TYPE = "application/octet-stream"
        private const val TEXT_MIME_TYPE = "text/plain"

        private val TEXT_EXTENSIONS = setOf("lua", "luau", "lhp", "md", "log", "ini", "cfg")

        private val DEFAULT_ROOT_PROJECTION = arrayOf(
            Root.COLUMN_ROOT_ID,
            Root.COLUMN_FLAGS,
            Root.COLUMN_ICON,
            Root.COLUMN_TITLE,
            Root.COLUMN_DOCUMENT_ID,
            Root.COLUMN_AVAILABLE_BYTES,
        )

        private val DEFAULT_DOCUMENT_PROJECTION = arrayOf(
            Document.COLUMN_DOCUMENT_ID,
            Document.COLUMN_MIME_TYPE,
            Document.COLUMN_DISPLAY_NAME,
            Document.COLUMN_LAST_MODIFIED,
            Document.COLUMN_FLAGS,
            Document.COLUMN_SIZE,
        )

        private const val ROOT_FLAGS = Root.FLAG_LOCAL_ONLY or
            Root.FLAG_SUPPORTS_CREATE or
            Root.FLAG_SUPPORTS_IS_CHILD or
            Root.FLAG_SUPPORTS_SEARCH

        private const val MOVABLE_DOCUMENT_FLAGS = Document.FLAG_SUPPORTS_DELETE or
            Document.FLAG_SUPPORTS_RENAME or
            Document.FLAG_SUPPORTS_COPY or
            Document.FLAG_SUPPORTS_MOVE

        private const val WRITE_MODES = ParcelFileDescriptor.MODE_WRITE_ONLY or ParcelFileDescriptor.MODE_READ_WRITE

        fun authority(context: Context) = "${context.packageName}.documents"

        fun browseIntent(context: Context): Intent {
            val rootUri = DocumentsContract.buildRootUri(authority(context), ROOT_ID)
            return Intent(Intent.ACTION_VIEW).setDataAndType(rootUri, Root.MIME_TYPE_ITEM)
        }
    }

    private lateinit var userDataDir: File
    private lateinit var authority: String

    private val appName: String?
        get() = context?.getString(R.string.app_name)

    override fun onCreate(): Boolean {
        val ctx = context ?: return false
        userDataDir = ctx.filesDir.canonicalFile
        authority = authority(ctx)
        return true
    }

    override fun queryRoots(projection: Array<out String>?): Cursor {
        val cursor = MatrixCursor(projection ?: DEFAULT_ROOT_PROJECTION)
        cursor.newRow().apply {
            add(Root.COLUMN_ROOT_ID, ROOT_ID)
            add(Root.COLUMN_FLAGS, ROOT_FLAGS)
            add(Root.COLUMN_ICON, R.mipmap.ic_launcher)
            add(Root.COLUMN_TITLE, appName)
            add(Root.COLUMN_DOCUMENT_ID, ROOT_ID)
            add(Root.COLUMN_AVAILABLE_BYTES, userDataDir.freeSpace)
        }
        return cursor
    }

    override fun queryDocument(documentId: String?, projection: Array<out String>?): Cursor {
        val document = resolveDocument(documentId ?: throw FileNotFoundException("No document ID"))
        return documentCursor(projection).also { it.addDocument(document) }
    }

    override fun queryChildDocuments(parentDocumentId: String, projection: Array<out String>?, sortOrder: String?): Cursor {
        val folder = resolveFolder(parentDocumentId)
        val cursor = documentCursor(projection)
        folder.listFiles().orEmpty()
            .sortedWith(compareBy({ !it.isDirectory }, { it.name.lowercase() }))
            .forEach { cursor.addDocument(it) }
        cursor.setNotificationUri(context?.contentResolver, childrenUriOf(folder))
        return cursor
    }

    override fun querySearchDocuments(rootId: String, query: String, projection: Array<out String>?): Cursor {
        val cursor = documentCursor(projection)
        userDataDir.walkTopDown()
            .filter { !it.isRoot() && it.name.contains(query, ignoreCase = true) }
            .take(MAX_SEARCH_RESULTS)
            .forEach { cursor.addDocument(it) }
        return cursor
    }

    override fun isChildDocument(parentDocumentId: String, documentId: String): Boolean {
        return try {
            resolveDocument(documentId).isWithin(resolveDocument(parentDocumentId))
        } catch (e: FileNotFoundException) {
            false
        }
    }

    override fun openDocument(documentId: String, mode: String, signal: CancellationSignal?): ParcelFileDescriptor {
        val file = resolveDocument(documentId)
        if (file.isDirectory) throw FileNotFoundException("$documentId is a folder")

        val accessMode = ParcelFileDescriptor.parseMode(mode)
        val opensForWriting = (accessMode and WRITE_MODES) != 0
        if (!opensForWriting) return ParcelFileDescriptor.open(file, accessMode)

        return ParcelFileDescriptor.open(file, accessMode, Handler(Looper.getMainLooper())) {
            notifyFolderChanged(file.parentFile)
        }
    }

    override fun createDocument(parentDocumentId: String, mimeType: String, displayName: String): String {
        val folder = resolveFolder(parentDocumentId)
        val newFile = firstAvailableFile(folder, validatedName(displayName))

        val created = if (mimeType == Document.MIME_TYPE_DIR) newFile.mkdir() else newFile.createNewFile()
        check(created) { "Failed to create ${newFile.name}" }

        notifyFolderChanged(folder)
        return documentIdOf(newFile)
    }

    override fun deleteDocument(documentId: String) {
        val file = resolveDocument(documentId).requireNotRoot("delete")
        val folder = file.parentFile

        check(file.deleteRecursively()) { "Failed to delete ${file.name}" }

        revokeDocumentPermission(documentId)
        notifyFolderChanged(folder)
    }

    override fun renameDocument(documentId: String, displayName: String): String {
        val file = resolveDocument(documentId).requireNotRoot("rename")
        val renamed = File(file.parentFile, validatedName(displayName))

        check(!renamed.exists()) { "${renamed.name} already exists" }
        check(file.renameTo(renamed)) { "Failed to rename ${file.name}" }

        revokeDocumentPermission(documentId)
        notifyFolderChanged(renamed.parentFile)
        return documentIdOf(renamed)
    }

    override fun copyDocument(sourceDocumentId: String, targetParentDocumentId: String): String {
        val source = resolveDocument(sourceDocumentId)
        val destinationFolder = resolveFolder(targetParentDocumentId).requireOutsideOf(source)
        val copy = firstAvailableFile(destinationFolder, source.name)

        check(source.copyRecursively(copy)) { "Failed to copy ${source.name}" }

        notifyFolderChanged(destinationFolder)
        return documentIdOf(copy)
    }

    override fun moveDocument(sourceDocumentId: String, sourceParentDocumentId: String, targetParentDocumentId: String): String {
        val source = resolveDocument(sourceDocumentId).requireNotRoot("move")
        val sourceFolder = resolveFolder(sourceParentDocumentId)
        val destinationFolder = resolveFolder(targetParentDocumentId).requireOutsideOf(source)
        val moved = firstAvailableFile(destinationFolder, source.name)

        check(source.renameTo(moved) || copyThenDelete(source, moved)) { "Failed to move ${source.name}" }

        revokeDocumentPermission(sourceDocumentId)
        notifyFolderChanged(sourceFolder)
        notifyFolderChanged(destinationFolder)
        return documentIdOf(moved)
    }

    private fun documentCursor(projection: Array<out String>?) =
        MatrixCursor(projection ?: DEFAULT_DOCUMENT_PROJECTION)

    private fun MatrixCursor.addDocument(file: File) {
        newRow().apply {
            add(Document.COLUMN_DOCUMENT_ID, documentIdOf(file))
            add(Document.COLUMN_MIME_TYPE, mimeTypeOf(file))
            add(Document.COLUMN_DISPLAY_NAME, if (file.isRoot()) appName else file.name)
            add(Document.COLUMN_LAST_MODIFIED, file.lastModified())
            add(Document.COLUMN_FLAGS, documentFlagsOf(file))
            add(Document.COLUMN_SIZE, if (file.isDirectory) null else file.length())
        }
    }

    private fun documentFlagsOf(file: File): Int {
        val writeFlag = when {
            !file.canWrite() -> 0
            file.isDirectory -> Document.FLAG_DIR_SUPPORTS_CREATE
            else -> Document.FLAG_SUPPORTS_WRITE
        }
        val movableFlags = if (file.isRoot()) 0 else MOVABLE_DOCUMENT_FLAGS
        return writeFlag or movableFlags
    }

    private fun mimeTypeOf(file: File): String {
        if (file.isDirectory) return Document.MIME_TYPE_DIR
        val extension = file.extension.lowercase()
        if (extension in TEXT_EXTENSIONS) return TEXT_MIME_TYPE
        return MimeTypeMap.getSingleton().getMimeTypeFromExtension(extension) ?: FALLBACK_MIME_TYPE
    }

    private fun documentIdOf(file: File): String {
        if (file.isRoot()) return ROOT_ID
        return DOCUMENT_ID_PREFIX + file.relativeTo(userDataDir).invariantSeparatorsPath
    }

    private fun resolveDocument(documentId: String): File {
        val file = when {
            documentId == ROOT_ID -> userDataDir
            documentId.startsWith(DOCUMENT_ID_PREFIX) ->
                File(userDataDir, documentId.removePrefix(DOCUMENT_ID_PREFIX)).canonicalFile
            else -> throw FileNotFoundException("Unknown document ID $documentId")
        }
        if (!file.isWithin(userDataDir) || !file.exists()) throw FileNotFoundException("No document at $documentId")
        return file
    }

    private fun resolveFolder(documentId: String): File {
        val folder = resolveDocument(documentId)
        require(folder.isDirectory) { "$documentId is not a folder" }
        return folder
    }

    private fun childrenUriOf(folder: File) =
        DocumentsContract.buildChildDocumentsUri(authority, documentIdOf(folder))

    private fun notifyFolderChanged(folder: File?) {
        if (folder == null || !folder.isWithin(userDataDir)) return
        context?.contentResolver?.notifyChange(childrenUriOf(folder), null)
    }

    private fun File.isRoot() = this == userDataDir

    private fun File.isWithin(folder: File) =
        this == folder || path.startsWith(folder.path + File.separator)

    private fun File.requireNotRoot(action: String): File {
        if (isRoot()) throw UnsupportedOperationException("Cannot $action the root folder")
        return this
    }

    private fun File.requireOutsideOf(source: File): File {
        require(!isWithin(source)) { "Cannot put ${source.name} inside itself" }
        return this
    }

    private fun copyThenDelete(source: File, destination: File): Boolean {
        if (!source.copyRecursively(destination)) return false
        source.deleteRecursively()
        return true
    }

    private fun validatedName(name: String): String {
        val cleaned = name.replace('/', '_').replace('\u0000', '_').trim()
        require(cleaned.isNotEmpty() && cleaned != "." && cleaned != "..") { "Invalid name: $name" }
        return cleaned
    }

    private fun firstAvailableFile(folder: File, name: String): File {
        val preferred = File(folder, name)
        if (!preferred.exists()) return preferred

        val hasExtension = name.lastIndexOf('.') > 0
        val stem = if (hasExtension) preferred.nameWithoutExtension else name
        val extension = if (hasExtension) ".${preferred.extension}" else ""
        return generateSequence(1) { it + 1 }
            .map { File(folder, "$stem ($it)$extension") }
            .first { !it.exists() }
    }
}
