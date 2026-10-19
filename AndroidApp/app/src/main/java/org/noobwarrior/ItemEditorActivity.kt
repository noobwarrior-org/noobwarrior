@file:OptIn(ExperimentalMaterial3Api::class)

package org.noobwarrior

import android.app.Activity
import android.os.Bundle
import android.text.format.Formatter
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DatePicker
import androidx.compose.material3.DatePickerDialog
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExposedDropdownMenu
import androidx.compose.material3.ExposedDropdownMenuAnchorType
import androidx.compose.material3.ExposedDropdownMenuBox
import androidx.compose.material3.ExposedDropdownMenuDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItem
import androidx.compose.material3.ListItemDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TimePicker
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.rememberDatePickerState
import androidx.compose.material3.rememberTimePickerState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.noobwarrior.sdk.AssetVersion
import org.noobwarrior.sdk.ChoiceOption
import org.noobwarrior.sdk.FieldKind
import org.noobwarrior.sdk.IconSource
import org.noobwarrior.sdk.Images
import org.noobwarrior.sdk.ItemEditorState
import org.noobwarrior.sdk.ItemEditorViewModel
import org.noobwarrior.sdk.ItemField
import org.noobwarrior.sdk.ItemIcons
import org.noobwarrior.sdk.ItemType
import org.noobwarrior.sdk.PendingData
import org.noobwarrior.sdk.RobloxFileViewModel
import org.noobwarrior.sdk.ui.DiscardDialog
import org.noobwarrior.sdk.ui.EmptyState
import org.noobwarrior.sdk.ui.ItemPickerDialog
import org.noobwarrior.sdk.ui.SectionCard
import org.noobwarrior.sdk.ui.Thumbnail
import org.noobwarrior.ui.theme.AndroidAppTheme
import java.time.Instant
import java.time.LocalDateTime
import java.time.LocalTime
import java.time.ZoneId
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.time.format.FormatStyle

class ItemEditorActivity : ComponentActivity() {
    private val viewModel: ItemEditorViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            AndroidAppTheme {
                ItemEditorUi(viewModel, onFinish = { changed ->
                    setResult(if (changed) Activity.RESULT_OK else Activity.RESULT_CANCELED)
                    finish()
                })
            }
        }
    }
}

private val DATE_TIME_FORMAT: DateTimeFormatter = DateTimeFormatter.ofLocalizedDateTime(FormatStyle.MEDIUM, FormatStyle.SHORT)

@Composable
private fun ItemEditorUi(viewModel: ItemEditorViewModel, onFinish: (Boolean) -> Unit) {
    val context = LocalContext.current
    val snackbar = remember { SnackbarHostState() }
    val exportLauncher = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("*/*")) { uri ->
        val export = viewModel.pendingExport
        viewModel.consumeExport()
        if (uri != null && export != null) viewModel.writeExport(export, uri)
    }
    LaunchedEffect(viewModel.message) {
        viewModel.message?.let {
            viewModel.consumeMessage()
            snackbar.showSnackbar(it)
        }
    }
    LaunchedEffect(viewModel.toast) {
        viewModel.toast?.let {
            viewModel.consumeToast()
            Toast.makeText(context, it, Toast.LENGTH_SHORT).show()
        }
    }
    LaunchedEffect(viewModel.robloxPreview) {
        viewModel.robloxPreview?.let { preview ->
            viewModel.consumeRobloxPreview()
            context.startActivity(
                RobloxFileViewModel.intentForBytes(context, RobloxFileActivity::class.java, preview.bytes, preview.title),
            )
        }
    }
    LaunchedEffect(viewModel.pendingExport) {
        viewModel.pendingExport?.let { exportLauncher.launch(it.name) }
    }
    LaunchedEffect(viewModel.finishedWithChanges) {
        if (viewModel.finishedWithChanges) onFinish(true)
    }

    val editor = viewModel.editor
    val loadError = viewModel.loadError
    when {
        loadError != null -> Scaffold(
            topBar = {
                TopAppBar(
                    title = { Text("Item unavailable") },
                    navigationIcon = {
                        IconButton(onClick = { onFinish(false) }) {
                            Icon(painterResource(R.drawable.arrow_back_24px), contentDescription = "Back")
                        }
                    },
                )
            },
        ) { padding -> EmptyState(loadError, Modifier.padding(padding)) }
        editor == null -> Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) { CircularProgressIndicator() }
        else -> ItemEditorScreen(viewModel, editor, snackbar, onClose = { onFinish(false) })
    }
}

@Composable
private fun ItemEditorScreen(
    viewModel: ItemEditorViewModel,
    editor: ItemEditorState,
    snackbar: SnackbarHostState,
    onClose: () -> Unit,
) {
    var confirmDiscard by rememberSaveable { mutableStateOf(false) }
    var confirmDelete by rememberSaveable { mutableStateOf(false) }
    val requestBack = { if (editor.hasChanges) confirmDiscard = true else onClose() }
    BackHandler(onBack = requestBack)

    val name = (editor.values["Name"] as? String)?.takeIf { it.isNotBlank() }
    val title = when {
        editor.isNew -> "New ${editor.type.name}"
        name != null -> name
        else -> "${editor.type.name} ${editor.originalId}"
    }

    Scaffold(
        topBar = {
            TopAppBar(
                title = { Text(title, maxLines = 1, overflow = TextOverflow.Ellipsis) },
                navigationIcon = {
                    IconButton(onClick = requestBack) {
                        Icon(painterResource(R.drawable.arrow_back_24px), contentDescription = "Back")
                    }
                },
                actions = {
                    if (editor.type == ItemType.Asset && !editor.isNew) {
                        IconButton(onClick = { viewModel.preview(title) }) {
                            Icon(painterResource(R.drawable.account_tree_24px), contentDescription = "Open in Explorer")
                        }
                    }
                    if (!editor.isNew) {
                        IconButton(onClick = { confirmDelete = true }) {
                            Icon(painterResource(R.drawable.delete_24px), contentDescription = "Delete")
                        }
                    }
                    IconButton(onClick = viewModel::save) {
                        Icon(painterResource(R.drawable.save_24px), contentDescription = "Save item")
                    }
                },
            )
        },
        snackbarHost = { SnackbarHost(snackbar) },
    ) { padding ->
        LazyColumn(
            contentPadding = PaddingValues(
                start = 16.dp,
                end = 16.dp,
                top = padding.calculateTopPadding() + 8.dp,
                bottom = padding.calculateBottomPadding() + 16.dp,
            ),
            verticalArrangement = Arrangement.spacedBy(16.dp),
        ) {
            item(key = "icon") { ItemIconCard(viewModel, editor) }
            items(editor.sections, key = { it.title }) { section ->
                SectionCard(section.title) {
                    Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        section.fields.forEach { field -> FieldEditor(viewModel, editor, field) }
                    }
                }
            }
            if (editor.type == ItemType.Asset) {
                item(key = "data") { AssetDataCard(viewModel, editor) }
            }
        }
    }

    if (confirmDiscard) {
        DiscardDialog(
            onDiscard = { confirmDiscard = false; onClose() },
            onKeepEditing = { confirmDiscard = false },
            text = "Your changes to this item have not been saved.",
        )
    }

    if (confirmDelete) {
        AlertDialog(
            onDismissRequest = { confirmDelete = false },
            title = { Text("Delete ${editor.type.name}?") },
            text = { Text("\"$title\" and everything that depends on it will be removed from this database.") },
            confirmButton = {
                TextButton(onClick = {
                    confirmDelete = false
                    viewModel.delete()
                }) { Text("Delete", color = MaterialTheme.colorScheme.error) }
            },
            dismissButton = { TextButton(onClick = { confirmDelete = false }) { Text("Cancel") } },
        )
    }
}

@Composable
private fun ItemIconCard(viewModel: ItemEditorViewModel, editor: ItemEditorState) {
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri ->
        uri?.let(viewModel::setPendingImage)
    }
    var choosingExisting by remember { mutableStateOf(false) }
    val source = editor.iconSource
    val pending = editor.pendingImage
    val newestAdded = editor.addedData.lastOrNull()?.bytes
    val hasData = editor.hasData
    val imageId = editor.imageId
    val originalId = editor.originalId
    val preview by produceState<ImageBitmap?>(null, source, pending, newestAdded, hasData, imageId, originalId) {
        value = when {
            source == IconSource.OwnData && newestAdded != null -> decodeLarge(newestAdded)
            source == IconSource.OwnData && !hasData -> null
            pending != null -> decodeLarge(pending)
            source == IconSource.ImageColumn && imageId != null ->
                viewModel.loadIcon(ItemType.Asset, imageId, ItemIcons.LARGE_PX)
            source == IconSource.ImageColumn && editor.type != ItemType.Asset -> null
            originalId != null -> viewModel.loadIcon(editor.type, originalId, ItemIcons.LARGE_PX)
            else -> null
        }
    }
    val launchPicker = { picker.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) }

    SectionCard("Icon") {
        Row(
            modifier = Modifier.padding(16.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(16.dp),
        ) {
            Thumbnail(preview, 96.dp)
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                when (source) {
                    IconSource.ImageColumn -> {
                        Button(onClick = launchPicker) { Text("Upload image") }
                        OutlinedButton(onClick = { choosingExisting = true }) { Text("Use existing image") }
                        TextButton(onClick = editor::removeImage, enabled = imageId != null || pending != null) { Text("Remove") }
                    }
                    IconSource.OwnData -> {
                        Button(onClick = launchPicker) { Text("Upload image") }
                        TextButton(onClick = editor::removeAllData, enabled = hasData) { Text("Remove") }
                    }
                    IconSource.Headshot -> Button(onClick = launchPicker) { Text("Change picture") }
                    IconSource.StartPlace -> IconNote("A universe shows its start place's icon.")
                    IconSource.None -> IconNote("${editor.type.name}s don't store an icon.")
                }
                if (pending != null || (source == IconSource.OwnData && newestAdded != null)) {
                    IconNote("The new picture is added when you save.")
                }
            }
        }
    }

    if (choosingExisting) {
        ItemPickerDialog(
            lookup = viewModel,
            type = ItemType.Asset,
            onPick = { asset ->
                choosingExisting = false
                editor.useExistingImage(asset.id)
            },
            onDismiss = { choosingExisting = false },
        )
    }
}

private suspend fun decodeLarge(bytes: ByteArray): ImageBitmap? =
    withContext(Dispatchers.Default) { Images.decodeSampled(bytes, ItemIcons.LARGE_PX)?.asImageBitmap() }

@Composable
private fun AssetDataCard(viewModel: ItemEditorViewModel, editor: ItemEditorState) {
    val context = LocalContext.current
    val addLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        uri?.let(viewModel::addDataVersion)
    }
    SectionCard("Data") {
        Column(Modifier.padding(vertical = 8.dp)) {
            if (editor.existingVersions.isEmpty() && editor.addedData.isEmpty()) {
                IconNote("This asset has no data yet.", Modifier.padding(horizontal = 16.dp, vertical = 8.dp))
            }
            editor.addedData.asReversed().forEach { data ->
                PendingDataRow(
                    data = data,
                    size = Formatter.formatShortFileSize(context, data.bytes.size.toLong()),
                    onExport = { viewModel.requestExport(data) },
                    onDiscard = { editor.discardAddedData(data) },
                )
            }
            editor.existingVersions.forEach { version ->
                VersionRow(
                    version = version,
                    removed = version.version in editor.removedVersions,
                    size = version.storedSize?.let { Formatter.formatShortFileSize(context, it) },
                    onExport = { viewModel.requestExport(version.version) },
                    onToggleRemoval = { editor.toggleVersionRemoval(version.version) },
                )
            }
            OutlinedButton(
                onClick = { addLauncher.launch(arrayOf("*/*")) },
                modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
            ) {
                Text("Add version")
            }
        }
    }
}

@Composable
private fun PendingDataRow(data: PendingData, size: String, onExport: () -> Unit, onDiscard: () -> Unit) {
    ListItem(
        supportingContent = { Text("${data.name} · $size · added when you save", maxLines = 1, overflow = TextOverflow.Ellipsis) },
        trailingContent = {
            Row {
                IconButton(onClick = onExport) {
                    Icon(painterResource(R.drawable.download_24px), contentDescription = "Export ${data.name}")
                }
                IconButton(onClick = onDiscard) {
                    Icon(painterResource(R.drawable.close_24px), contentDescription = "Discard ${data.name}")
                }
            }
        },
        colors = ListItemDefaults.colors(containerColor = MaterialTheme.colorScheme.surfaceContainerHigh),
    ) {
        Text("New version")
    }
}

@Composable
private fun VersionRow(
    version: AssetVersion,
    removed: Boolean,
    size: String?,
    onExport: () -> Unit,
    onToggleRemoval: () -> Unit,
) {
    val details = when {
        removed -> "Removed when you save"
        size != null -> "$size stored"
        else -> "No stored data"
    }
    ListItem(
        supportingContent = { Text(details) },
        trailingContent = {
            Row(verticalAlignment = Alignment.CenterVertically) {
                IconButton(onClick = onExport, enabled = !removed && size != null) {
                    Icon(painterResource(R.drawable.download_24px), contentDescription = "Export version ${version.version}")
                }
                if (removed) {
                    TextButton(onClick = onToggleRemoval) { Text("Undo") }
                } else {
                    IconButton(onClick = onToggleRemoval) {
                        Icon(painterResource(R.drawable.delete_24px), contentDescription = "Remove version ${version.version}")
                    }
                }
            }
        },
        colors = ListItemDefaults.colors(containerColor = MaterialTheme.colorScheme.surfaceContainerHigh),
    ) {
        Text(
            text = "Version ${version.version}",
            textDecoration = if (removed) TextDecoration.LineThrough else null,
        )
    }
}

@Composable
private fun IconNote(text: String, modifier: Modifier = Modifier) {
    Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = modifier)
}

@Composable
private fun FieldEditor(viewModel: ItemEditorViewModel, editor: ItemEditorState, field: ItemField) {
    val label = if (field.required) "${field.label} *" else field.label
    val error = editor.errors[field.column]
    val value = editor.values[field.column]

    when (val kind = field.kind) {
        FieldKind.Toggle -> ListItem(
            trailingContent = {
                Switch(checked = value as? Boolean ?: false, onCheckedChange = { editor.set(field, it) })
            },
            colors = ListItemDefaults.colors(containerColor = MaterialTheme.colorScheme.surfaceContainerHigh),
        ) {
            Text(field.label)
        }
        FieldKind.Timestamp -> TimestampField(label, value as? Long, onChange = { editor.set(field, it) })
        is FieldKind.Choice -> ChoiceField(
            label = label,
            options = kind.options,
            selected = value as? Long,
            allowNone = !field.required,
            error = error,
            onChange = { editor.set(field, it) },
        )
        FieldKind.SingleLineText, FieldKind.MultiLineText -> OutlinedTextField(
            value = value as? String ?: "",
            onValueChange = { editor.set(field, it) },
            label = { Text(label) },
            isError = error != null,
            supportingText = error?.let { { Text(it) } },
            singleLine = kind == FieldKind.SingleLineText,
            minLines = if (kind == FieldKind.MultiLineText) 3 else 1,
            modifier = Modifier.fillMaxWidth(),
        )
        FieldKind.Id, FieldKind.WholeNumber -> NumberField(
            label = label,
            value = value as? String ?: "",
            error = error,
            allowDecimal = false,
            onChange = { editor.set(field, it) },
        )
        FieldKind.Decimal -> NumberField(
            label = label,
            value = value as? String ?: "",
            error = error,
            allowDecimal = true,
            onChange = { editor.set(field, it) },
        )
        is FieldKind.Reference -> ReferenceField(
            viewModel = viewModel,
            label = label,
            type = kind.type,
            value = value as? String ?: "",
            error = error,
            onChange = { editor.set(field, it) },
        )
    }
}

@Composable
private fun ChoiceField(
    label: String,
    options: List<ChoiceOption>,
    selected: Long?,
    allowNone: Boolean,
    error: String?,
    onChange: (Long?) -> Unit,
) {
    var expanded by remember { mutableStateOf(false) }
    val selectedLabel = when (selected) {
        null -> "Not set"
        else -> options.firstOrNull { it.value == selected }?.label ?: "Unknown ($selected)"
    }
    ExposedDropdownMenuBox(expanded = expanded, onExpandedChange = { expanded = it }) {
        OutlinedTextField(
            value = selectedLabel,
            onValueChange = {},
            readOnly = true,
            label = { Text(label) },
            isError = error != null,
            supportingText = error?.let { { Text(it) } },
            trailingIcon = { ExposedDropdownMenuDefaults.TrailingIcon(expanded = expanded) },
            modifier = Modifier
                .fillMaxWidth()
                .menuAnchor(ExposedDropdownMenuAnchorType.PrimaryNotEditable),
        )
        ExposedDropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
            if (allowNone) {
                DropdownMenuItem(text = { Text("Not set") }, onClick = { expanded = false; onChange(null) })
            }
            options.forEach { option ->
                DropdownMenuItem(
                    text = { Text(option.label) },
                    onClick = {
                        expanded = false
                        onChange(option.value)
                    },
                )
            }
        }
    }
}

@Composable
private fun NumberField(
    label: String,
    value: String,
    error: String?,
    allowDecimal: Boolean,
    onChange: (String) -> Unit,
    trailingIcon: (@Composable () -> Unit)? = null,
) {
    OutlinedTextField(
        value = value,
        onValueChange = { text -> onChange(text.filter { it.isDigit() || it == '-' || (allowDecimal && it == '.') }) },
        label = { Text(label) },
        isError = error != null,
        supportingText = error?.let { { Text(it) } },
        singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = if (allowDecimal) KeyboardType.Decimal else KeyboardType.Number),
        trailingIcon = trailingIcon,
        modifier = Modifier.fillMaxWidth(),
    )
}

@Composable
private fun ReferenceField(
    viewModel: ItemEditorViewModel,
    label: String,
    type: ItemType,
    value: String,
    error: String?,
    onChange: (String) -> Unit,
) {
    var picking by rememberSaveable { mutableStateOf(false) }
    NumberField(
        label = label,
        value = value,
        error = error,
        allowDecimal = false,
        onChange = onChange,
        trailingIcon = {
            IconButton(onClick = { picking = true }) {
                Icon(painterResource(R.drawable.search_24px), contentDescription = "Choose ${type.name}")
            }
        },
    )
    if (picking) {
        ItemPickerDialog(
            lookup = viewModel,
            type = type,
            onPick = { picked ->
                picking = false
                onChange(picked.id.toString())
            },
            onDismiss = { picking = false },
        )
    }
}

@Composable
private fun TimestampField(label: String, epochSeconds: Long?, onChange: (Long) -> Unit) {
    var picking by rememberSaveable { mutableStateOf(false) }
    OutlinedTextField(
        value = epochSeconds?.let(::formatTimestamp) ?: "Not set",
        onValueChange = {},
        readOnly = true,
        label = { Text(label) },
        trailingIcon = {
            IconButton(onClick = { picking = true }) {
                Icon(painterResource(R.drawable.event_24px), contentDescription = "Pick ${label.lowercase()}")
            }
        },
        modifier = Modifier.fillMaxWidth(),
    )
    if (picking) {
        TimestampPickerDialog(
            initialEpochSeconds = epochSeconds ?: (System.currentTimeMillis() / 1000),
            onPick = { picked ->
                picking = false
                onChange(picked)
            },
            onDismiss = { picking = false },
        )
    }
}

private fun formatTimestamp(epochSeconds: Long): String =
    DATE_TIME_FORMAT.format(Instant.ofEpochSecond(epochSeconds).atZone(ZoneId.systemDefault()))

@Composable
private fun TimestampPickerDialog(initialEpochSeconds: Long, onPick: (Long) -> Unit, onDismiss: () -> Unit) {
    val initial = remember(initialEpochSeconds) {
        Instant.ofEpochSecond(initialEpochSeconds).atZone(ZoneId.systemDefault()).toLocalDateTime()
    }
    val dateState = rememberDatePickerState(
        initialSelectedDateMillis = initial.toLocalDate().atStartOfDay(ZoneOffset.UTC).toInstant().toEpochMilli(),
    )
    val timeState = rememberTimePickerState(initialHour = initial.hour, initialMinute = initial.minute)
    var choosingTime by rememberSaveable { mutableStateOf(false) }

    if (!choosingTime) {
        DatePickerDialog(
            onDismissRequest = onDismiss,
            confirmButton = {
                TextButton(onClick = { choosingTime = true }, enabled = dateState.selectedDateMillis != null) { Text("Next") }
            },
            dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
        ) {
            DatePicker(state = dateState)
        }
    } else {
        AlertDialog(
            onDismissRequest = onDismiss,
            title = { Text("Choose time") },
            text = { TimePicker(state = timeState) },
            confirmButton = {
                TextButton(onClick = {
                    val date = Instant.ofEpochMilli(dateState.selectedDateMillis ?: return@TextButton)
                        .atZone(ZoneOffset.UTC)
                        .toLocalDate()
                    val picked = LocalDateTime.of(date, LocalTime.of(timeState.hour, timeState.minute))
                        .atZone(ZoneId.systemDefault())
                        .toEpochSecond()
                    onPick(picked)
                }) { Text("OK") }
            },
            dismissButton = { TextButton(onClick = { choosingTime = false }) { Text("Back") } },
        )
    }
}
