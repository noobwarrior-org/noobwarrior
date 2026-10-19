@file:OptIn(ExperimentalMaterial3Api::class)

package org.noobwarrior

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.VerticalDivider
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.noobwarrior.sdk.RobloxFileViewModel
import org.noobwarrior.sdk.RobloxInstance
import org.noobwarrior.sdk.RobloxProperty
import org.noobwarrior.sdk.ui.EmptyState
import org.noobwarrior.sdk.ui.PaneHeader
import org.noobwarrior.sdk.ui.WIDE_LAYOUT_MIN_WIDTH
import org.noobwarrior.ui.theme.AndroidAppTheme

class RobloxFileActivity : ComponentActivity() {
    private val viewModel: RobloxFileViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            AndroidAppTheme {
                RobloxViewerScreen(viewModel, onClose = ::finish)
            }
        }
    }
}

@Composable
private fun RobloxViewerScreen(viewModel: RobloxFileViewModel, onClose: () -> Unit) {
    BoxWithConstraints {
        val wide = maxWidth >= WIDE_LAYOUT_MIN_WIDTH
        val selected = viewModel.selected
        val showingProperties = !wide && selected != null
        BackHandler {
            when {
                viewModel.source != null -> viewModel.source = null
                showingProperties -> viewModel.clearSelection()
                else -> onClose()
            }
        }

        Scaffold(
            topBar = {
                TopAppBar(
                    title = {
                        Text(
                            if (showingProperties) selected.displayName else viewModel.title,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    },
                    navigationIcon = {
                        if (showingProperties) {
                            IconButton(onClick = viewModel::clearSelection) {
                                Icon(painterResource(R.drawable.arrow_back_24px), contentDescription = "Back to Explorer")
                            }
                        } else {
                            IconButton(onClick = onClose) {
                                Icon(painterResource(R.drawable.close_24px), contentDescription = "Close file")
                            }
                        }
                    },
                )
            },
        ) { padding ->
            val modifier = Modifier
                .padding(padding)
                .fillMaxSize()
            val error = viewModel.error
            when {
                viewModel.loading -> Box(modifier, contentAlignment = Alignment.Center) { CircularProgressIndicator() }
                error != null -> EmptyState(error, modifier)
                wide -> Row(modifier) {
                    ExplorerPane(viewModel, Modifier.weight(0.45f))
                    VerticalDivider()
                    PropertiesPane(viewModel, Modifier.weight(0.55f))
                }
                selected != null -> PropertiesPane(viewModel, modifier)
                else -> ExplorerPane(viewModel, modifier)
            }
        }
    }

    viewModel.source?.let { source ->
        AlertDialog(
            onDismissRequest = { viewModel.source = null },
            title = { Text(viewModel.selected?.displayName ?: "Source") },
            text = {
                Text(
                    text = source.ifEmpty { "(empty)" },
                    style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                    modifier = Modifier
                        .heightIn(max = 480.dp)
                        .verticalScroll(rememberScrollState())
                        .horizontalScroll(rememberScrollState()),
                )
            },
            confirmButton = { TextButton(onClick = { viewModel.source = null }) { Text("Close") } },
        )
    }
}

@Composable
private fun ExplorerPane(viewModel: RobloxFileViewModel, modifier: Modifier = Modifier) {
    val rows = viewModel.visibleRows()
    Column(modifier) {
        PaneHeader("Explorer")
        if (rows.isEmpty()) {
            EmptyState("This file has no instances.")
            return@Column
        }
        LazyColumn(Modifier.fillMaxSize()) {
            items(rows, key = { it.first.key }) { (instance, depth) ->
                ExplorerRow(
                    instance = instance,
                    depth = depth,
                    expanded = instance.key in viewModel.expanded,
                    selected = viewModel.selected?.key == instance.key,
                    onToggle = { viewModel.toggle(instance) },
                    onSelect = { viewModel.select(instance) },
                )
            }
        }
    }
}

@Composable
private fun ExplorerRow(
    instance: RobloxInstance,
    depth: Int,
    expanded: Boolean,
    selected: Boolean,
    onToggle: () -> Unit,
    onSelect: () -> Unit,
) {
    val background = if (selected) MaterialTheme.colorScheme.secondaryContainer else Color.Transparent
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier
            .fillMaxWidth()
            .background(background)
            .clickable(onClick = onSelect)
            .padding(start = (8 + depth * 16).dp, end = 16.dp),
    ) {
        if (instance.childCount > 0) {
            IconButton(onClick = onToggle) {
                Icon(
                    painterResource(R.drawable.chevron_right_24px),
                    contentDescription = if (expanded) "Collapse" else "Expand",
                    modifier = Modifier.rotate(if (expanded) 90f else 0f),
                )
            }
        } else {
            Spacer(Modifier.size(48.dp))
        }
        Column(Modifier.padding(vertical = 8.dp)) {
            Text(instance.displayName, style = MaterialTheme.typography.bodyLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(
                text = instance.className,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

@Composable
private fun PropertiesPane(viewModel: RobloxFileViewModel, modifier: Modifier = Modifier) {
    val selected = viewModel.selected
    Column(modifier) {
        PaneHeader("Properties")
        if (selected == null) {
            EmptyState("Select an instance in the Explorer to see its properties.")
            return@Column
        }
        Row(
            modifier = Modifier.padding(horizontal = 16.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(Modifier.weight(1f)) {
                Text(selected.displayName, style = MaterialTheme.typography.titleMedium)
                Text(selected.className, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            if (selected.hasSource) {
                OutlinedButton(onClick = { viewModel.showSource(selected) }) {
                    Icon(painterResource(R.drawable.code_24px), contentDescription = null, modifier = Modifier.size(18.dp))
                    Spacer(Modifier.width(8.dp))
                    Text("View source")
                }
            }
        }
        HorizontalDivider(Modifier.padding(top = 12.dp))
        LazyColumn(Modifier.fillMaxSize()) {
            items(viewModel.properties, key = { it.name }) { property -> PropertyRow(property) }
        }
    }
}

@Composable
private fun PropertyRow(property: RobloxProperty) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 16.dp, vertical = 6.dp),
    ) {
        Text(
            text = property.name,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(0.45f),
        )
        Row(Modifier.weight(0.55f), verticalAlignment = Alignment.CenterVertically) {
            property.swatch?.let { color ->
                Box(
                    Modifier
                        .size(16.dp)
                        .clip(RoundedCornerShape(3.dp))
                        .background(Color(color))
                        .border(1.dp, MaterialTheme.colorScheme.outline, RoundedCornerShape(3.dp)),
                )
                Spacer(Modifier.width(8.dp))
            }
            if (property.bool != null) {
                Checkbox(checked = property.bool, onCheckedChange = null)
            } else {
                Text(property.text, style = MaterialTheme.typography.bodyMedium, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
        }
    }
}
