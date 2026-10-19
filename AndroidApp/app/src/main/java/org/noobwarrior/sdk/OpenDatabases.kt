package org.noobwarrior.sdk

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

object OpenDatabases {
    private class Entry(val db: EmuDatabase, var references: Int)

    private val lock = Any()
    private val entries = HashMap<String, Entry>()

    suspend fun acquire(path: String): EmuDatabase = withContext(Dispatchers.IO) {
        synchronized(lock) {
            entries[path]?.let { entry ->
                entry.references++
                return@synchronized entry.db
            }
            EmuDatabase.openBlocking(path, readOnly = false).also { entries[path] = Entry(it, 1) }
        }
    }

    fun release(path: String) {
        val closing = synchronized(lock) {
            val entry = entries[path] ?: return
            entry.references--
            if (entry.references > 0) return
            entries.remove(path)
            entry.db
        }
        closing.close()
    }
}
