package org.noobwarrior.sdk

import android.app.Application
import android.net.Uri
import android.provider.OpenableColumns
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException

data class ProjectEntry(val file: File, val title: String, val icon: ByteArray)

class ProjectsViewModel(application: Application) : AndroidViewModel(application) {
    companion object {
        const val DATABASE_EXTENSION = "nwdb"

        fun databasesDir(application: Application) = File(application.filesDir, "databases").apply { mkdirs() }

        fun safeFileName(name: String): String =
            name.trim().replace(Regex("[\\\\/:*?\"<>|\\u0000]"), "_").trimEnd('.')

        suspend fun displayNameOf(application: Application, uri: Uri): String? = withContext(Dispatchers.IO) {
            application.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
                if (cursor.moveToFirst()) cursor.getString(0) else null
            }
        }
    }

    private val databasesDir = databasesDir(application)

    var projects by mutableStateOf<List<ProjectEntry>?>(null)
        private set
    var message by mutableStateOf<String?>(null)
        private set
    var openDatabase by mutableStateOf<File?>(null)
        private set

    fun consumeMessage() {
        message = null
    }

    fun consumeOpenDatabase() {
        openDatabase = null
    }

    fun refresh() = launchSafely {
        val files = databasesDir.listFiles { file -> file.extension == DATABASE_EXTENSION }
            .orEmpty()
            .sortedBy { it.name.lowercase() }
        projects = files.map { file ->
            ProjectEntry(
                file = file,
                title = EmuDatabase.probeTitle(file.absolutePath).ifBlank { file.nameWithoutExtension },
                icon = EmuDatabase.probeIcon(file.absolutePath),
            )
        }
    }

    fun createProject(name: String) = launchSafely {
        val fileName = safeFileName(name)
        if (fileName.isEmpty()) {
            message = "Enter a name for the database"
            return@launchSafely
        }
        val file = File(databasesDir, "$fileName.$DATABASE_EXTENSION")
        if (file.exists()) {
            message = "${file.name} already exists"
            return@launchSafely
        }
        EmuDatabase.open(file.absolutePath).use { db ->
            db.setMeta(MetaKey.Title, name.trim())
            db.save()
        }
        refresh()
        openDatabase = file
    }

    fun importProject(uri: Uri) = launchSafely {
        val application = getApplication<Application>()
        val displayName = displayNameOf(application, uri) ?: "Imported.$DATABASE_EXTENSION"
        val target = firstAvailableFile(File(displayName).nameWithoutExtension.ifBlank { "Imported" })
        withContext(Dispatchers.IO) {
            val input = application.contentResolver.openInputStream(uri) ?: throw IOException("Could not read $displayName")
            input.use { source -> target.outputStream().use { source.copyTo(it) } }
        }
        refresh()
        message = "Imported ${target.name}"
    }

    private fun firstAvailableFile(baseName: String): File {
        val stem = safeFileName(baseName).ifEmpty { "Imported" }
        return generateSequence(0) { it + 1 }
            .map { index -> File(databasesDir, if (index == 0) "$stem.$DATABASE_EXTENSION" else "$stem ($index).$DATABASE_EXTENSION") }
            .first { !it.exists() }
    }

    private fun launchSafely(block: suspend () -> Unit) = viewModelScope.launch {
        try {
            block()
        } catch (e: EmuDatabaseException) {
            message = e.message?.takeIf { it.isNotBlank() } ?: "Database error: ${e.response}"
        } catch (e: IOException) {
            message = e.message ?: "File error"
        }
    }
}
