package org.noobwarrior.sdk

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import kotlin.random.Random

enum class IconSource { ImageColumn, OwnData, Headshot, StartPlace, None }

class PendingData(val name: String, val bytes: ByteArray)

class ItemEditorState(
    val type: ItemType,
    val originalId: Long?,
    val sections: List<FieldSection>,
    initialValues: Map<String, Any?>,
) {
    companion object {
        private const val IMAGE_COLUMN = "ImageId"
        private const val IMAGE_ASSET_TYPE = 1L

        fun forNew(type: ItemType, sections: List<FieldSection>): ItemEditorState {
            val now = System.currentTimeMillis() / 1000
            val values = sections.flatMap { it.fields }.associate { field ->
                field.column to when (val kind = field.kind) {
                    FieldKind.Id -> Random.nextInt(0, Int.MAX_VALUE).toString()
                    FieldKind.WholeNumber, FieldKind.Decimal -> if (field.required) "0" else ""
                    FieldKind.Toggle -> false
                    FieldKind.Timestamp -> now
                    is FieldKind.Choice -> kind.options.firstOrNull()?.value?.takeIf { field.required }
                    else -> ""
                }
            }
            return ItemEditorState(type, null, sections, values)
        }

        fun forExisting(type: ItemType, id: Long, sections: List<FieldSection>, row: ItemRow): ItemEditorState {
            val values = sections.flatMap { it.fields }.associate { field ->
                field.column to initialValue(field.kind, row[field.column])
            }
            return ItemEditorState(type, id, sections, values)
        }

        private fun initialValue(kind: FieldKind, raw: Any?): Any? = when (kind) {
            FieldKind.Toggle -> (raw as? Boolean) ?: ((raw as? Number)?.toLong()?.let { it != 0L } ?: false)
            FieldKind.Timestamp -> (raw as? Number)?.toLong()
            is FieldKind.Choice -> (raw as? Number)?.toLong()
            FieldKind.SingleLineText, FieldKind.MultiLineText -> raw?.toString() ?: ""
            FieldKind.Decimal -> (raw as? Number)?.toDouble()?.let(::formatDecimal) ?: raw?.toString() ?: ""
            FieldKind.Id, FieldKind.WholeNumber, is FieldKind.Reference -> when (raw) {
                null -> ""
                is Number -> raw.toLong().toString()
                else -> raw.toString()
            }
        }

        private fun formatDecimal(value: Double): String =
            if (value == Math.floor(value) && !value.isInfinite()) value.toLong().toString() else value.toString()
    }

    val values = mutableStateMapOf<String, Any?>().apply { putAll(initialValues) }
    val errors = mutableStateMapOf<String, String>()
    var hasChanges by mutableStateOf(false)
        private set
    var pendingImage by mutableStateOf<ByteArray?>(null)
        private set
    var existingVersions by mutableStateOf<List<AssetVersion>>(emptyList())
    val removedVersions = mutableStateListOf<Int>()
    val addedData = mutableStateListOf<PendingData>()

    val hasData: Boolean
        get() = addedData.isNotEmpty() || existingVersions.any { it.version !in removedVersions }

    val isNew: Boolean
        get() = originalId == null

    val fields: List<ItemField>
        get() = sections.flatMap { it.fields }

    val iconSource: IconSource
        get() = when (type) {
            ItemType.Asset -> if (values["Type"] == IMAGE_ASSET_TYPE) IconSource.OwnData else IconSource.ImageColumn
            ItemType.Badge, ItemType.DevProduct, ItemType.Group, ItemType.Pass, ItemType.Set -> IconSource.ImageColumn
            ItemType.User -> IconSource.Headshot
            ItemType.Universe -> IconSource.StartPlace
            ItemType.Bundle, ItemType.Outfit -> IconSource.None
        }

    val imageId: Long?
        get() = (values[IMAGE_COLUMN] as? String)?.trim()?.toLongOrNull()?.takeIf { it != 0L }

    fun set(field: ItemField, value: Any?) {
        values[field.column] = value
        errors.remove(field.column)
        hasChanges = true
    }

    fun usePendingImage(image: ByteArray) {
        pendingImage = image
        hasChanges = true
    }

    fun useExistingImage(assetId: Long) {
        pendingImage = null
        values[IMAGE_COLUMN] = assetId.toString()
        hasChanges = true
    }

    fun removeImage() {
        pendingImage = null
        values[IMAGE_COLUMN] = ""
        hasChanges = true
    }

    fun addData(name: String, bytes: ByteArray) {
        addedData.add(PendingData(name, bytes))
        hasChanges = true
    }

    fun discardAddedData(data: PendingData) {
        addedData.remove(data)
        hasChanges = true
    }

    fun toggleVersionRemoval(version: Int) {
        if (!removedVersions.remove(version)) removedVersions.add(version)
        hasChanges = true
    }

    fun replaceOwnImage(name: String, bytes: ByteArray) {
        addedData.clear()
        addData(name, bytes)
    }

    fun removeAllData() {
        addedData.clear()
        existingVersions.forEach { if (it.version !in removedVersions) removedVersions.add(it.version) }
        hasChanges = true
    }

    fun buildRow(): ItemRow? {
        errors.clear()
        val row = fields.associate { it.column to parse(it) }
        return if (errors.isEmpty()) row else null
    }

    private fun parse(field: ItemField): Any? {
        val raw = values[field.column]
        return when (val kind = field.kind) {
            FieldKind.Toggle -> raw as? Boolean ?: false
            FieldKind.Timestamp -> raw as? Long
            is FieldKind.Choice -> (raw as? Long) ?: if (field.required) fail(field, "Required") else null
            FieldKind.SingleLineText, FieldKind.MultiLineText -> {
                val text = raw as? String ?: ""
                if (field.required && text.isBlank()) fail(field, "Required") else text
            }
            FieldKind.Id, FieldKind.WholeNumber -> parseText(field, raw) { it.toLongOrNull() ?: fail(field, "Must be a whole number") }
            FieldKind.Decimal -> parseText(field, raw) { it.toDoubleOrNull() ?: fail(field, "Must be a number") }
            is FieldKind.Reference -> {
                val text = (raw as? String)?.trim().orEmpty()
                when {
                    (text.isEmpty() || text == "0") && field.required -> fail(field, "Choose a ${kind.type.name}")
                    text.isEmpty() || text == "0" -> null
                    else -> text.toLongOrNull() ?: fail(field, "Must be an item id")
                }
            }
        }
    }

    private inline fun parseText(field: ItemField, raw: Any?, convert: (String) -> Any?): Any? {
        val text = (raw as? String)?.trim().orEmpty()
        return when {
            text.isEmpty() && field.required -> fail(field, "Required")
            text.isEmpty() -> null
            else -> convert(text)
        }
    }

    private fun fail(field: ItemField, message: String): Nothing? {
        errors[field.column] = message
        return null
    }
}

class DocumentEditorState(val node: FsNode, val originalText: String) {
    var text by mutableStateOf(originalText)

    val hasChanges: Boolean
        get() = text != originalText
}
