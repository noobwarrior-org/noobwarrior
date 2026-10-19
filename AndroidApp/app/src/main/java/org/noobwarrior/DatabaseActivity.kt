@file:OptIn(ExperimentalMaterial3Api::class)

package org.noobwarrior

import android.app.Activity
import android.os.Bundle
import android.text.format.DateUtils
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
import androidx.annotation.DrawableRes
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DatePicker
import androidx.compose.material3.DatePickerDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExposedDropdownMenu
import androidx.compose.material3.ExposedDropdownMenuAnchorType
import androidx.compose.material3.ExposedDropdownMenuBox
import androidx.compose.material3.ExposedDropdownMenuDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItem
import androidx.compose.material3.ListItemDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationDrawerItem
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.PermanentDrawerSheet
import androidx.compose.material3.PermanentNavigationDrawer
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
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
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.noobwarrior.sdk.ChoiceOption
import org.noobwarrior.sdk.DatabaseMeta
import org.noobwarrior.sdk.DatabaseSection
import org.noobwarrior.sdk.DatabaseViewModel
import org.noobwarrior.sdk.ItemEditorViewModel
import org.noobwarrior.sdk.ui.ItemPickerDialog
import org.noobwarrior.sdk.ui.rememberItemIcon
import org.noobwarrior.sdk.DocumentEditorState
import org.noobwarrior.sdk.FieldKind
import org.noobwarrior.sdk.FileSort
import org.noobwarrior.sdk.FsNode
import org.noobwarrior.sdk.FsNodeType
import org.noobwarrior.sdk.IconSource
import org.noobwarrior.sdk.Images
import org.noobwarrior.sdk.ItemEditorState
import org.noobwarrior.sdk.ItemField
import org.noobwarrior.sdk.ItemIndex
import org.noobwarrior.sdk.ItemSummary
import org.noobwarrior.sdk.ItemType
import org.noobwarrior.sdk.MetaKey
import org.noobwarrior.sdk.RobloxFile
import org.noobwarrior.sdk.RobloxFileViewModel
import org.noobwarrior.sdk.SqlResult
import org.noobwarrior.sdk.TimelineMarker
import org.noobwarrior.sdk.ui.DatabaseIcon
import org.noobwarrior.sdk.ui.DiscardDialog
import org.noobwarrior.sdk.ui.EmptyState
import org.noobwarrior.sdk.ui.NameDialog
import org.noobwarrior.sdk.ui.ROBLOX_FILE_MIME_TYPES
import org.noobwarrior.sdk.ui.SectionCard
import org.noobwarrior.sdk.ui.Thumbnail
import org.noobwarrior.sdk.ui.WIDE_LAYOUT_MIN_WIDTH
import org.noobwarrior.ui.theme.AndroidAppTheme
import java.time.Instant
import java.time.LocalDateTime
import java.time.LocalTime
import java.time.YearMonth
import java.time.ZoneId
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.time.format.FormatStyle
import kotlin.math.roundToInt

class DatabaseActivity : ComponentActivity() {
    private val viewModel: DatabaseViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            AndroidAppTheme {
                DatabaseUi(viewModel, onFinish = ::finish)
            }
        }
    }
}

enum class DatabaseDestination(val section: DatabaseSection, val label: String, @param:DrawableRes val icon: Int) {
    Overview(DatabaseSection.Overview, "Overview", R.drawable.info_24px),
    Items(DatabaseSection.Items, "Items", R.drawable.list_24px),
    Files(DatabaseSection.Files, "Files", R.drawable.folder_24px),
}

private const val MAX_SQL_ROWS_SHOWN = 200
private const val SCROLLBAR_HIDE_DELAY_MS = 1500L
private val DATE_FORMAT: DateTimeFormatter = DateTimeFormatter.ofLocalizedDate(FormatStyle.MEDIUM)
private val DATE_TIME_FORMAT: DateTimeFormatter = DateTimeFormatter.ofLocalizedDateTime(FormatStyle.MEDIUM, FormatStyle.SHORT)
private val MONTH_FORMAT: DateTimeFormatter = DateTimeFormatter.ofPattern("MMMM yyyy")

@Composable
private fun DatabaseUi(viewModel: DatabaseViewModel, onFinish: () -> Unit) {
    val context = LocalContext.current
    val snackbar = remember { SnackbarHostState() }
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
    LaunchedEffect(viewModel.finished) {
        if (viewModel.finished) onFinish()
    }
    val editorLauncher = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
        if (result.resultCode == Activity.RESULT_OK) viewModel.onItemEdited()
    }
    val onEditItem: (ItemType, Long?) -> Unit = { type, id ->
        editorLauncher.launch(
            ItemEditorViewModel.intentFor(context, ItemEditorActivity::class.java, viewModel.file.absolutePath, type, id),
        )
    }
    LaunchedEffect(viewModel.editRequest) {
        viewModel.editRequest?.let { request ->
            viewModel.consumeEditRequest()
            onEditItem(request.type, request.id)
        }
    }

    val openError = viewModel.openError
    val document = viewModel.document
    when {
        openError != null -> OpenFailedScreen(openError, onFinish)
        !viewModel.isReady -> Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) { CircularProgressIndicator() }
        document != null -> DocumentScreen(viewModel, document, snackbar)
        viewModel.showSql -> SqlScreen(viewModel, snackbar)
        else -> DatabaseScreen(viewModel, snackbar, onEditItem)
    }
}

@Composable
private fun OpenFailedScreen(error: String, onClose: () -> Unit) {
    Scaffold(
        topBar = {
            TopAppBar(
                title = { Text("Could not open database") },
                navigationIcon = {
                    IconButton(onClick = onClose) {
                        Icon(painterResource(R.drawable.close_24px), contentDescription = "Close")
                    }
                },
            )
        },
    ) { padding -> EmptyState(error, Modifier.padding(padding)) }
}

@Composable
private fun DatabaseScreen(viewModel: DatabaseViewModel, snackbar: SnackbarHostState, onEditItem: (ItemType, Long?) -> Unit) {
    val context = LocalContext.current
    val destination = DatabaseDestination.entries.first { it.section == viewModel.section }
    var confirmClose by rememberSaveable { mutableStateOf(false) }
    var toolsOpen by remember { mutableStateOf(false) }
    val robloxLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            context.startActivity(RobloxFileViewModel.intentForUri(context, RobloxFileActivity::class.java, uri, "Roblox file"))
        }
    }
    val requestClose: () -> Unit = {
        if (viewModel.isDirty) confirmClose = true else viewModel.close(saveFirst = false)
    }
    BackHandler {
        if (destination != DatabaseDestination.Files || !viewModel.navigateUp()) requestClose()
    }

    val title = (viewModel.meta?.title?.takeIf { it.isNotBlank() } ?: viewModel.file.nameWithoutExtension) +
        if (viewModel.isDirty) "*" else ""

    BoxWithConstraints {
        val wide = maxWidth >= WIDE_LAYOUT_MIN_WIDTH
        val content: @Composable () -> Unit = {
            Scaffold(
                topBar = {
                    TopAppBar(
                        title = { Text(title, maxLines = 1, overflow = TextOverflow.Ellipsis) },
                        navigationIcon = {
                            IconButton(onClick = requestClose) {
                                Icon(painterResource(R.drawable.close_24px), contentDescription = "Close database")
                            }
                        },
                        actions = {
                            IconButton(onClick = viewModel::saveProject, enabled = viewModel.isDirty) {
                                Icon(painterResource(R.drawable.save_24px), contentDescription = "Save")
                            }
                            Box {
                                IconButton(onClick = { toolsOpen = true }) {
                                    Icon(painterResource(R.drawable.more_vert_24px), contentDescription = "Tools")
                                }
                                DropdownMenu(expanded = toolsOpen, onDismissRequest = { toolsOpen = false }) {
                                    Text(
                                        text = "Tools",
                                        style = MaterialTheme.typography.labelMedium,
                                        color = MaterialTheme.colorScheme.primary,
                                        modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
                                    )
                                    DropdownMenuItem(
                                        text = { Text("Execute SQL") },
                                        leadingIcon = { Icon(painterResource(R.drawable.code_24px), contentDescription = null) },
                                        onClick = {
                                            toolsOpen = false
                                            viewModel.showSql = true
                                        },
                                    )
                                    DropdownMenuItem(
                                        text = { Text("Open Roblox file") },
                                        leadingIcon = { Icon(painterResource(R.drawable.account_tree_24px), contentDescription = null) },
                                        onClick = {
                                            toolsOpen = false
                                            robloxLauncher.launch(ROBLOX_FILE_MIME_TYPES)
                                        },
                                    )
                                }
                            }
                        },
                    )
                },
                bottomBar = {
                    if (!wide) {
                        NavigationBar {
                            DatabaseDestination.entries.forEach { entry ->
                                NavigationBarItem(
                                    selected = destination == entry,
                                    onClick = { viewModel.section = entry.section },
                                    icon = { Icon(painterResource(entry.icon), contentDescription = null) },
                                    label = { Text(entry.label) },
                                )
                            }
                        }
                    }
                },
                floatingActionButton = {
                    when (destination) {
                        DatabaseDestination.Items -> FloatingActionButton(onClick = { onEditItem(viewModel.selectedType, null) }) {
                            Icon(painterResource(R.drawable.add_24px), contentDescription = "New ${viewModel.selectedType.name}")
                        }
                        DatabaseDestination.Files -> FilesFab(viewModel)
                        DatabaseDestination.Overview -> Unit
                    }
                },
                snackbarHost = { SnackbarHost(snackbar) },
            ) { padding ->
                val modifier = Modifier.padding(padding)
                when (destination) {
                    DatabaseDestination.Overview -> OverviewScreen(
                        viewModel,
                        onOpenType = { type ->
                            viewModel.selectType(type)
                            viewModel.section = DatabaseSection.Items
                        },
                        modifier = modifier,
                    )
                    DatabaseDestination.Items -> ItemsScreen(viewModel, onEditItem, modifier)
                    DatabaseDestination.Files -> FilesScreen(viewModel, modifier)
                }
            }
        }

        if (wide) {
            PermanentNavigationDrawer(
                drawerContent = {
                    PermanentDrawerSheet(
                        modifier = Modifier.width(260.dp),
                        drawerContainerColor = MaterialTheme.colorScheme.surfaceContainerLow,
                    ) {
                        Spacer(Modifier.height(24.dp))
                        Text(
                            text = "noobWarrior SDK",
                            style = MaterialTheme.typography.titleLarge,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(horizontal = 28.dp, vertical = 16.dp),
                        )
                        DatabaseDestination.entries.forEach { entry ->
                            NavigationDrawerItem(
                                icon = { Icon(painterResource(entry.icon), contentDescription = null) },
                                label = { Text(entry.label) },
                                selected = destination == entry,
                                onClick = { viewModel.section = entry.section },
                                modifier = Modifier.padding(horizontal = 12.dp, vertical = 4.dp),
                            )
                        }
                    }
                },
                content = content,
            )
        } else {
            content()
        }
    }

    if (confirmClose) {
        AlertDialog(
            onDismissRequest = { confirmClose = false },
            title = { Text("Save changes?") },
            text = { Text("\"${viewModel.file.nameWithoutExtension}\" has unsaved changes.") },
            confirmButton = {
                TextButton(onClick = {
                    confirmClose = false
                    viewModel.close(saveFirst = true)
                }) { Text("Save") }
            },
            dismissButton = {
                Row {
                    TextButton(onClick = {
                        confirmClose = false
                        viewModel.close(saveFirst = false)
                    }) { Text("Discard") }
                    TextButton(onClick = { confirmClose = false }) { Text("Cancel") }
                }
            },
        )
    }
}

@Composable
private fun OverviewScreen(viewModel: DatabaseViewModel, onOpenType: (ItemType) -> Unit, modifier: Modifier = Modifier) {
    val meta = viewModel.meta ?: return
    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        DatabaseIconCard(viewModel)
        DatabaseDetailsCard(meta, onApply = viewModel::updateMeta)
        SectionCard("Contents") {
            ItemType.entries.forEach { type ->
                ListItem(
                    trailingContent = { Text((viewModel.counts[type] ?: 0).toString()) },
                    colors = ListItemDefaults.colors(containerColor = MaterialTheme.colorScheme.surfaceContainerHigh),
                    modifier = Modifier.clickable { onOpenType(type) },
                ) {
                    Text(type.name)
                }
            }
        }
    }
}

@Composable
private fun DatabaseIconCard(viewModel: DatabaseViewModel) {
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri ->
        uri?.let(viewModel::setIconFromImage)
    }
    SectionCard("Icon") {
        Row(
            modifier = Modifier.padding(16.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(16.dp),
        ) {
            DatabaseIcon(viewModel.icon, size = 96.dp)
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(onClick = { picker.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) }) {
                    Text("Change icon")
                }
                OutlinedButton(onClick = viewModel::resetIcon) { Text("Use default") }
            }
        }
    }
}

@Composable
private fun DatabaseDetailsCard(meta: DatabaseMeta, onApply: (Map<MetaKey, String>) -> Unit) {
    val saved = mapOf(
        MetaKey.Title to meta.title,
        MetaKey.Description to meta.description,
        MetaKey.Version to meta.version,
        MetaKey.Author to meta.author,
    )
    var edits by remember(meta) { mutableStateOf(saved) }
    val changes = edits.filter { (key, value) -> saved[key] != value }

    SectionCard("Details") {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            MetaKey.entries.forEach { key ->
                OutlinedTextField(
                    value = edits.getValue(key),
                    onValueChange = { edits = edits + (key to it) },
                    label = { Text(key.name) },
                    singleLine = key != MetaKey.Description,
                    minLines = if (key == MetaKey.Description) 3 else 1,
                    modifier = Modifier.fillMaxWidth(),
                )
            }
            Text(
                text = if (meta.isMutable) "Runtime writes are allowed" else "Runtime writes are blocked (Mutable is off)",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            Button(onClick = { onApply(changes) }, enabled = changes.isNotEmpty(), modifier = Modifier.align(Alignment.End)) {
                Text("Apply")
            }
        }
    }
}

@Composable
private fun ItemsScreen(viewModel: DatabaseViewModel, onEditItem: (ItemType, Long?) -> Unit, modifier: Modifier = Modifier) {
    val listState = rememberLazyListState()
    val index = viewModel.index
    val type = viewModel.selectedType
    LaunchedEffect(index) { listState.scrollToItem(0) }
    LaunchedEffect(listState, index) {
        snapshotFlow {
            val visible = listState.layoutInfo.visibleItemsInfo
            (visible.firstOrNull()?.index ?: 0) to (visible.lastOrNull()?.index ?: 0)
        }
            .distinctUntilChanged()
            .collect { (first, last) -> viewModel.ensureItemsLoaded(first, last) }
    }

    Column(modifier.fillMaxSize()) {
        LazyRow(
            contentPadding = PaddingValues(horizontal = 16.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            items(ItemType.entries) { entry ->
                FilterChip(
                    selected = type == entry,
                    onClick = { viewModel.selectType(entry) },
                    label = { Text(entry.name) },
                )
            }
        }
        OutlinedTextField(
            value = viewModel.search,
            onValueChange = viewModel::updateSearch,
            placeholder = { Text("Search by name or id") },
            leadingIcon = { Icon(painterResource(R.drawable.search_24px), contentDescription = null) },
            singleLine = true,
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 8.dp),
        )
        if (index.size == 0) {
            EmptyState(text = "No ${type.name} items found.")
            return@Column
        }
        Box(Modifier.fillMaxSize()) {
            LazyColumn(state = listState, modifier = Modifier.fillMaxSize()) {
                items(count = index.size, key = { index.idAt(it) }, contentType = { 0 }) { position ->
                    ItemIndexRow(viewModel, type, index, position, onEditItem)
                }
            }
            TimelineScrollbar(
                state = listState,
                itemCount = index.size,
                markers = viewModel.timeline,
                modifier = Modifier.align(Alignment.TopEnd),
            )
        }
    }
}

@Composable
private fun ItemIndexRow(viewModel: DatabaseViewModel, type: ItemType, index: ItemIndex, position: Int, onEditItem: (ItemType, Long?) -> Unit) {
    val id = index.idAt(position)
    val names = viewModel.namePage(position / DatabaseViewModel.PAGE_SIZE).value
    val supporting = remember(index, position) {
        listOfNotNull("Id $id", index.timestampAt(position)?.let(::formatDate)).joinToString(" · ")
    }
    val icon = rememberItemIcon(viewModel, type, id)
    ListItem(
        leadingContent = { Thumbnail(icon, 40.dp) },
        supportingContent = { Text(supporting) },
        modifier = Modifier.clickable { onEditItem(type, id) },
    ) {
        if (names == null) {
            Box(
                Modifier
                    .fillMaxWidth(0.5f)
                    .height(16.dp)
                    .clip(RoundedCornerShape(4.dp))
                    .background(MaterialTheme.colorScheme.surfaceContainerHighest),
            )
        } else {
            Text(names[id]?.takeIf { it.isNotBlank() } ?: "(unnamed)", maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

private fun formatDate(epochSeconds: Long): String =
    DATE_FORMAT.format(Instant.ofEpochSecond(epochSeconds).atZone(ZoneId.systemDefault()))

private fun monthLabel(month: YearMonth?): String = month?.format(MONTH_FORMAT) ?: "No date"

private fun markerAt(markers: List<TimelineMarker>, index: Int): TimelineMarker? =
    markers.lastOrNull { it.startIndex <= index }

@Composable
private fun TimelineScrollbar(
    state: LazyListState,
    itemCount: Int,
    markers: List<TimelineMarker>,
    modifier: Modifier = Modifier,
) {
    if (itemCount <= 1) return
    val scope = rememberCoroutineScope()
    val density = LocalDensity.current
    var dragging by remember { mutableStateOf(false) }
    var dragFraction by remember { mutableFloatStateOf(0f) }
    var shown by remember { mutableStateOf(false) }
    val scrollFraction = { (state.firstVisibleItemIndex.toFloat() / (itemCount - 1)).coerceIn(0f, 1f) }
    val currentFraction = { if (dragging) dragFraction else scrollFraction() }
    val active = dragging || state.isScrollInProgress
    LaunchedEffect(active) {
        if (active) shown = true
        else {
            delay(SCROLLBAR_HIDE_DELAY_MS)
            shown = false
        }
    }
    val alpha = animateFloatAsState(if (shown) 1f else 0f, label = "timelineAlpha")
    val thumbHeight = 48.dp

    BoxWithConstraints(modifier.fillMaxHeight()) {
        val trackPx = with(density) { (maxHeight - thumbHeight).toPx() }.coerceAtLeast(1f)

        if (dragging) {
            val labelGapPx = with(density) { 28.dp.toPx() }
            val yearOffsetPx = with(density) { 40.dp.roundToPx() }
            val years = remember(markers) {
                markers.filter { it.month != null }.groupBy { it.month!!.year }.map { (year, entries) -> year to entries.first().startIndex }
            }
            var lastLabelPx = Float.NEGATIVE_INFINITY
            years.forEach { (year, startIndex) ->
                val yPx = startIndex.toFloat() / (itemCount - 1) * trackPx
                if (yPx - lastLabelPx >= labelGapPx) {
                    lastLabelPx = yPx
                    Text(
                        text = year.toString(),
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier
                            .align(Alignment.TopEnd)
                            .offset { IntOffset(-yearOffsetPx, yPx.roundToInt()) }
                            .background(MaterialTheme.colorScheme.surfaceContainerHigh, RoundedCornerShape(8.dp))
                            .padding(horizontal = 6.dp, vertical = 2.dp),
                    )
                }
            }
            val bubbleOffsetPx = with(density) { 96.dp.roundToPx() }
            Surface(
                color = MaterialTheme.colorScheme.primaryContainer,
                contentColor = MaterialTheme.colorScheme.onPrimaryContainer,
                shape = RoundedCornerShape(16.dp),
                shadowElevation = 3.dp,
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .offset { IntOffset(-bubbleOffsetPx, (dragFraction * trackPx).roundToInt()) },
            ) {
                Text(
                    text = monthLabel(markerAt(markers, (dragFraction * (itemCount - 1)).roundToInt())?.month),
                    style = MaterialTheme.typography.titleSmall,
                    modifier = Modifier.padding(horizontal = 16.dp, vertical = 12.dp),
                )
            }
        }

        Box(
            modifier = Modifier
                .align(Alignment.TopEnd)
                .offset { IntOffset(0, (currentFraction() * trackPx).roundToInt()) }
                .graphicsLayer { this.alpha = alpha.value }
                .size(width = 32.dp, height = thumbHeight)
                .then(
                    if (shown) Modifier.pointerInput(itemCount, trackPx) {
                        detectVerticalDragGestures(
                            onDragStart = {
                                dragFraction = scrollFraction()
                                dragging = true
                            },
                            onDragEnd = { dragging = false },
                            onDragCancel = { dragging = false },
                        ) { change, dragAmount ->
                            change.consume()
                            dragFraction = (dragFraction + dragAmount / trackPx).coerceIn(0f, 1f)
                            val target = (dragFraction * (itemCount - 1)).roundToInt()
                            scope.launch { state.scrollToItem(target) }
                        }
                    } else Modifier
                ),
            contentAlignment = Alignment.CenterEnd,
        ) {
            Box(
                Modifier
                    .size(width = 20.dp, height = thumbHeight)
                    .background(
                        MaterialTheme.colorScheme.primaryContainer,
                        RoundedCornerShape(topStart = 24.dp, bottomStart = 24.dp),
                    ),
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    painterResource(R.drawable.expand_more_24px),
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.onPrimaryContainer,
                    modifier = Modifier.size(16.dp),
                )
            }
        }
    }
}

@Composable
private fun FilesFab(viewModel: DatabaseViewModel) {
    var menuOpen by remember { mutableStateOf(false) }
    var dialog by remember { mutableStateOf<String?>(null) }
    var choosingShortcutType by remember { mutableStateOf(false) }
    var shortcutType by remember { mutableStateOf<ItemType?>(null) }
    val importLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        uri?.let(viewModel::importFile)
    }

    Box {
        FloatingActionButton(onClick = { menuOpen = true }) {
            Icon(painterResource(R.drawable.add_24px), contentDescription = "New")
        }
        DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }) {
            DropdownMenuItem(
                text = { Text("New folder") },
                leadingIcon = { Icon(painterResource(R.drawable.create_new_folder_24px), contentDescription = null) },
                onClick = { menuOpen = false; dialog = "folder" },
            )
            DropdownMenuItem(
                text = { Text("New text document") },
                leadingIcon = { Icon(painterResource(R.drawable.description_24px), contentDescription = null) },
                onClick = { menuOpen = false; dialog = "document" },
            )
            DropdownMenuItem(
                text = { Text("New shortcut to item") },
                leadingIcon = { Icon(painterResource(R.drawable.link_24px), contentDescription = null) },
                onClick = { menuOpen = false; choosingShortcutType = true },
            )
            DropdownMenuItem(
                text = { Text("Import file") },
                leadingIcon = { Icon(painterResource(R.drawable.upload_file_24px), contentDescription = null) },
                onClick = { menuOpen = false; importLauncher.launch(arrayOf("*/*")) },
            )
        }
    }

    when (dialog) {
        "folder" -> NameDialog(
            title = "New folder",
            confirmLabel = "Create",
            onConfirm = { viewModel.createFolder(it); dialog = null },
            onDismiss = { dialog = null },
        )
        "document" -> NameDialog(
            title = "New text document",
            confirmLabel = "Create",
            initialName = "Untitled.txt",
            onConfirm = { viewModel.createTextDocument(it); dialog = null },
            onDismiss = { dialog = null },
        )
    }

    if (choosingShortcutType) {
        AlertDialog(
            onDismissRequest = { choosingShortcutType = false },
            title = { Text("Shortcut to which kind of item?") },
            text = {
                LazyColumn(Modifier.heightIn(max = 360.dp)) {
                    items(ItemType.entries) { type ->
                        ListItem(modifier = Modifier.clickable {
                            choosingShortcutType = false
                            shortcutType = type
                        }) { Text(type.name) }
                    }
                }
            },
            confirmButton = {},
            dismissButton = { TextButton(onClick = { choosingShortcutType = false }) { Text("Cancel") } },
        )
    }

    shortcutType?.let { type ->
        ItemPickerDialog(
            lookup = viewModel,
            type = type,
            onPick = { item ->
                shortcutType = null
                viewModel.createShortcut(type, item)
            },
            onDismiss = { shortcutType = null },
        )
    }
}

private class FileActions(
    val open: (FsNode) -> Unit,
    val rename: (FsNode) -> Unit,
    val copy: (FsNode) -> Unit,
    val move: (FsNode) -> Unit,
    val export: (FsNode) -> Unit,
    val delete: (FsNode) -> Unit,
)

@Composable
private fun FilesScreen(viewModel: DatabaseViewModel, modifier: Modifier = Modifier) {
    var renaming by remember { mutableStateOf<FsNode?>(null) }
    var moving by remember { mutableStateOf<FsNode?>(null) }
    var deleting by remember { mutableStateOf<FsNode?>(null) }
    var exporting by remember { mutableStateOf<FsNode?>(null) }
    var sortOpen by remember { mutableStateOf(false) }
    val exportLauncher = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("*/*")) { uri ->
        val node = exporting
        exporting = null
        if (uri != null && node != null) viewModel.exportFile(node, uri)
    }
    val actions = FileActions(
        open = viewModel::openNode,
        rename = { renaming = it },
        copy = viewModel::copyNode,
        move = { moving = it },
        export = {
            exporting = it
            exportLauncher.launch(it.name)
        },
        delete = { deleting = it },
    )

    Column(modifier.fillMaxSize()) {
        Breadcrumbs(viewModel.folderPath, onNavigate = viewModel::navigateToDepth)
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box {
                TextButton(onClick = { sortOpen = true }) {
                    Icon(painterResource(R.drawable.sort_24px), contentDescription = null, modifier = Modifier.size(18.dp))
                    Spacer(Modifier.width(8.dp))
                    Text(viewModel.fileSort.label)
                }
                DropdownMenu(expanded = sortOpen, onDismissRequest = { sortOpen = false }) {
                    FileSort.entries.forEach { sort ->
                        DropdownMenuItem(
                            text = { Text(sort.label) },
                            onClick = {
                                sortOpen = false
                                viewModel.setSort(sort)
                            },
                        )
                    }
                }
            }
            Spacer(Modifier.weight(1f))
            IconButton(onClick = { viewModel.fileGrid = !viewModel.fileGrid }) {
                Icon(
                    painterResource(if (viewModel.fileGrid) R.drawable.view_list_24px else R.drawable.grid_view_24px),
                    contentDescription = if (viewModel.fileGrid) "Show as list" else "Show as grid",
                )
            }
        }

        if (viewModel.folderItems.isEmpty()) {
            EmptyState(text = "This folder is empty.")
        } else if (viewModel.fileGrid) {
            LazyVerticalGrid(
                columns = GridCells.Adaptive(minSize = 128.dp),
                contentPadding = PaddingValues(12.dp),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                items(viewModel.folderItems, key = { it.id }) { node -> FileGridCell(node, actions) }
            }
        } else {
            LazyColumn {
                items(viewModel.folderItems, key = { it.id }) { node -> FileListRow(node, actions) }
            }
        }
    }

    renaming?.let { node ->
        NameDialog(
            title = "Rename",
            confirmLabel = "Rename",
            initialName = node.name,
            onConfirm = { viewModel.renameNode(node, it); renaming = null },
            onDismiss = { renaming = null },
        )
    }
    moving?.let { node ->
        MoveDialog(
            viewModel = viewModel,
            node = node,
            onMove = { destination -> viewModel.moveNode(node, destination); moving = null },
            onDismiss = { moving = null },
        )
    }
    deleting?.let { node ->
        AlertDialog(
            onDismissRequest = { deleting = null },
            title = { Text("Delete ${node.name}?") },
            text = {
                Text(if (node.type == FsNodeType.Folder) "The folder and everything inside it will be deleted." else "This can't be undone after you save.")
            },
            confirmButton = {
                TextButton(onClick = { viewModel.deleteNode(node); deleting = null }) {
                    Text("Delete", color = MaterialTheme.colorScheme.error)
                }
            },
            dismissButton = { TextButton(onClick = { deleting = null }) { Text("Cancel") } },
        )
    }
}

@Composable
private fun Breadcrumbs(path: List<FsNode>, onNavigate: (Int) -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .horizontalScroll(rememberScrollState())
            .padding(horizontal = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        TextButton(onClick = { onNavigate(0) }) {
            Icon(painterResource(R.drawable.home_24px), contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(6.dp))
            Text("Files")
        }
        path.forEachIndexed { index, folder ->
            Icon(painterResource(R.drawable.chevron_right_24px), contentDescription = null, modifier = Modifier.size(18.dp))
            TextButton(onClick = { onNavigate(index + 1) }) { Text(folder.name, maxLines = 1) }
        }
    }
}

@DrawableRes
private fun iconFor(node: FsNode): Int = when (node.type) {
    FsNodeType.Folder -> R.drawable.folder_24px
    FsNodeType.Shortcut -> R.drawable.link_24px
    FsNodeType.Document -> if (node.extension in RobloxFile.EXTENSIONS) R.drawable.account_tree_24px else R.drawable.description_24px
}

@Composable
private fun describeNode(node: FsNode): String {
    val context = LocalContext.current
    val modified = DateUtils.getRelativeTimeSpanString(node.modifiedAt * 1000)
    return when (node.type) {
        FsNodeType.Folder -> "Folder · $modified"
        FsNodeType.Shortcut -> "Shortcut to ${node.shortcutType?.name ?: "item"} ${node.shortcutItemId ?: ""}".trim()
        FsNodeType.Document -> "${Formatter.formatShortFileSize(context, node.size)} · $modified"
    }
}

@Composable
private fun FileMenu(node: FsNode, actions: FileActions) {
    var open by remember { mutableStateOf(false) }
    Box {
        IconButton(onClick = { open = true }) {
            Icon(painterResource(R.drawable.more_vert_24px), contentDescription = "More options for ${node.name}")
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            @Composable
            fun item(label: String, @DrawableRes icon: Int, action: (FsNode) -> Unit) {
                DropdownMenuItem(
                    text = { Text(label) },
                    leadingIcon = { Icon(painterResource(icon), contentDescription = null) },
                    onClick = {
                        open = false
                        action(node)
                    },
                )
            }
            item("Open", R.drawable.folder_open_24px, actions.open)
            item("Rename", R.drawable.edit_24px, actions.rename)
            item("Make a copy", R.drawable.content_copy_24px, actions.copy)
            item("Move to…", R.drawable.drive_file_move_24px, actions.move)
            if (node.type == FsNodeType.Document) item("Export", R.drawable.download_24px, actions.export)
            item("Delete", R.drawable.delete_24px, actions.delete)
        }
    }
}

@Composable
private fun FileListRow(node: FsNode, actions: FileActions) {
    ListItem(
        leadingContent = { Icon(painterResource(iconFor(node)), contentDescription = null) },
        supportingContent = { Text(describeNode(node), maxLines = 1, overflow = TextOverflow.Ellipsis) },
        trailingContent = { FileMenu(node, actions) },
        modifier = Modifier.clickable { actions.open(node) },
    ) {
        Text(node.name, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun FileGridCell(node: FsNode, actions: FileActions) {
    Card(
        colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainerHigh),
        modifier = Modifier.clickable { actions.open(node) },
    ) {
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(88.dp)
                .background(MaterialTheme.colorScheme.surfaceContainerHighest),
            contentAlignment = Alignment.Center,
        ) {
            Icon(painterResource(iconFor(node)), contentDescription = null, modifier = Modifier.size(40.dp))
        }
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.padding(start = 12.dp)) {
            Text(
                node.name,
                style = MaterialTheme.typography.bodyMedium,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f),
            )
            FileMenu(node, actions)
        }
    }
}

@Composable
private fun MoveDialog(viewModel: DatabaseViewModel, node: FsNode, onMove: (Long?) -> Unit, onDismiss: () -> Unit) {
    var path by remember { mutableStateOf<List<FsNode>>(emptyList()) }
    var folders by remember { mutableStateOf<List<FsNode>>(emptyList()) }
    val currentId = path.lastOrNull()?.id
    LaunchedEffect(currentId) {
        folders = viewModel.foldersIn(currentId).filter { it.id != node.id }
    }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Move ${node.name}") },
        text = {
            Column {
                Text(
                    text = (listOf("Files") + path.map { it.name }).joinToString(" › "),
                    style = MaterialTheme.typography.labelLarge,
                    color = MaterialTheme.colorScheme.primary,
                )
                if (path.isNotEmpty()) {
                    TextButton(onClick = { path = path.dropLast(1) }) { Text("Up one level") }
                }
                if (folders.isEmpty()) {
                    Text("No folders here.", color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(vertical = 16.dp))
                } else {
                    LazyColumn(Modifier.heightIn(max = 320.dp)) {
                        items(folders, key = { it.id }) { folder ->
                            ListItem(
                                leadingContent = { Icon(painterResource(R.drawable.folder_24px), contentDescription = null) },
                                modifier = Modifier.clickable { path = path + folder },
                            ) { Text(folder.name) }
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = { onMove(currentId) }, enabled = currentId != node.parentId) { Text("Move here") }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}

@Composable
private fun DocumentScreen(viewModel: DatabaseViewModel, document: DocumentEditorState, snackbar: SnackbarHostState) {
    var confirmDiscard by rememberSaveable { mutableStateOf(false) }
    val requestBack = { if (document.hasChanges) confirmDiscard = true else viewModel.closeDocument() }
    BackHandler(onBack = requestBack)

    Scaffold(
        topBar = {
            TopAppBar(
                title = { Text(document.node.name + if (document.hasChanges) "*" else "", maxLines = 1, overflow = TextOverflow.Ellipsis) },
                navigationIcon = {
                    IconButton(onClick = requestBack) {
                        Icon(painterResource(R.drawable.arrow_back_24px), contentDescription = "Back")
                    }
                },
                actions = {
                    IconButton(onClick = viewModel::saveDocument, enabled = document.hasChanges) {
                        Icon(painterResource(R.drawable.save_24px), contentDescription = "Save document")
                    }
                },
            )
        },
        snackbarHost = { SnackbarHost(snackbar) },
    ) { padding ->
        OutlinedTextField(
            value = document.text,
            onValueChange = { document.text = it },
            textStyle = MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Monospace),
            modifier = Modifier
                .padding(padding)
                .padding(16.dp)
                .fillMaxSize(),
        )
    }

    if (confirmDiscard) {
        DiscardDialog(
            onDiscard = { confirmDiscard = false; viewModel.closeDocument() },
            onKeepEditing = { confirmDiscard = false },
            text = "Your changes to ${document.node.name} have not been saved.",
        )
    }
}

@Composable
private fun SqlScreen(viewModel: DatabaseViewModel, snackbar: SnackbarHostState) {
    BackHandler { viewModel.showSql = false }
    Scaffold(
        topBar = {
            TopAppBar(
                title = { Text("Execute SQL") },
                navigationIcon = {
                    IconButton(onClick = { viewModel.showSql = false }) {
                        Icon(painterResource(R.drawable.arrow_back_24px), contentDescription = "Back")
                    }
                },
            )
        },
        snackbarHost = { SnackbarHost(snackbar) },
    ) { padding ->
        Column(
            modifier = Modifier
                .padding(padding)
                .fillMaxSize()
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            OutlinedTextField(
                value = viewModel.sqlText,
                onValueChange = { viewModel.sqlText = it },
                label = { Text("SQL statement") },
                textStyle = MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Monospace),
                minLines = 4,
                modifier = Modifier.fillMaxWidth(),
            )
            Button(onClick = viewModel::runSql, enabled = viewModel.sqlText.isNotBlank(), modifier = Modifier.align(Alignment.End)) {
                Text("Run")
            }
            when (val result = viewModel.sqlResult) {
                null -> Unit
                is SqlResult.Error -> Text(result.message, color = MaterialTheme.colorScheme.error)
                is SqlResult.Rows -> {
                    val shown = result.rows.take(MAX_SQL_ROWS_SHOWN)
                    Text(
                        text = if (shown.size < result.rows.size) "${result.rows.size} rows (showing ${shown.size})" else "${result.rows.size} rows",
                        style = MaterialTheme.typography.labelLarge,
                    )
                    LazyColumn(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        items(shown) { row ->
                            Card(Modifier.fillMaxWidth()) {
                                Column(Modifier.padding(12.dp)) {
                                    row.forEach { (column, value) ->
                                        Text(
                                            text = "$column: ${describeValue(value)}",
                                            style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                                        )
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

private fun describeValue(value: Any?): String = when (value) {
    null -> "NULL"
    is ByteArray -> "<${value.size} bytes>"
    else -> value.toString()
}

