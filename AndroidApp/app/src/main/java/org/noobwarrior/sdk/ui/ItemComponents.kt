package org.noobwarrior.sdk.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ListItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.noobwarrior.sdk.ItemIcons
import org.noobwarrior.sdk.ItemLookup
import org.noobwarrior.sdk.ItemSummary
import org.noobwarrior.sdk.ItemType

@Composable
fun rememberItemIcon(lookup: ItemLookup, type: ItemType, id: Long, sizePx: Int = ItemIcons.LIST_PX): ImageBitmap? {
    val icon by produceState(lookup.cachedIcon(type, id, sizePx), type, id, sizePx) {
        if (value == null) value = lookup.loadIcon(type, id, sizePx)
    }
    return icon
}

@Composable
fun ItemSummaryRow(lookup: ItemLookup, type: ItemType, item: ItemSummary, onClick: () -> Unit) {
    val icon = rememberItemIcon(lookup, type, item.id)
    ListItem(
        leadingContent = { Thumbnail(icon, 40.dp) },
        supportingContent = { Text("Id ${item.id}") },
        modifier = Modifier.clickable(onClick = onClick),
    ) {
        Text(item.name?.takeIf { it.isNotBlank() } ?: "(unnamed)", maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
fun ItemPickerDialog(lookup: ItemLookup, type: ItemType, onPick: (ItemSummary) -> Unit, onDismiss: () -> Unit) {
    var query by rememberSaveable { mutableStateOf("") }
    var results by remember { mutableStateOf<List<ItemSummary>>(emptyList()) }
    LaunchedEffect(type, query) {
        results = runCatching { lookup.searchItems(type, query) }.getOrDefault(emptyList())
    }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Choose ${type.name}") },
        text = {
            Column {
                OutlinedTextField(
                    value = query,
                    onValueChange = { query = it },
                    placeholder = { Text("Search by name or id") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth(),
                )
                if (results.isEmpty()) {
                    Text(
                        text = "No ${type.name} items found.",
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(top = 16.dp),
                    )
                } else {
                    LazyColumn(Modifier.heightIn(max = 360.dp)) {
                        items(results, key = { it.id }) { item ->
                            ItemSummaryRow(lookup, type, item, onClick = { onPick(item) })
                        }
                    }
                }
            }
        },
        confirmButton = {},
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}
