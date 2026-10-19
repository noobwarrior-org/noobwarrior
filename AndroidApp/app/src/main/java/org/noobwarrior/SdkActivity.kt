@file:OptIn(ExperimentalMaterial3Api::class)

package org.noobwarrior

import android.content.Intent
import android.os.Bundle
import android.text.format.DateUtils
import android.text.format.Formatter
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExtendedFloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LargeTopAppBar
import androidx.compose.material3.ListItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.nestedscroll.nestedScroll
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import org.noobwarrior.sdk.DatabaseViewModel
import org.noobwarrior.sdk.ProjectEntry
import org.noobwarrior.sdk.ProjectsViewModel
import org.noobwarrior.sdk.RobloxFileViewModel
import org.noobwarrior.sdk.ui.DatabaseIcon
import org.noobwarrior.sdk.ui.EmptyState
import org.noobwarrior.sdk.ui.NameDialog
import org.noobwarrior.sdk.ui.ROBLOX_FILE_MIME_TYPES
import org.noobwarrior.ui.theme.AndroidAppTheme
import java.io.File

class SdkActivity : ComponentActivity() {
    private val viewModel: ProjectsViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            AndroidAppTheme {
                ProjectsScreen(viewModel, onOpenDatabase = ::openDatabase)
            }
        }
    }

    override fun onResume() {
        super.onResume()
        viewModel.refresh()
    }

    private fun openDatabase(file: File) {
        startActivity(Intent(this, DatabaseActivity::class.java).putExtra(DatabaseViewModel.EXTRA_PATH, file.absolutePath))
    }
}

@Composable
private fun ProjectsScreen(viewModel: ProjectsViewModel, onOpenDatabase: (File) -> Unit) {
    val context = LocalContext.current
    val snackbar = remember { SnackbarHostState() }
    val scrollBehavior = TopAppBarDefaults.exitUntilCollapsedScrollBehavior()
    var showNewDialog by rememberSaveable { mutableStateOf(false) }
    val importLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        uri?.let(viewModel::importProject)
    }
    val robloxLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            context.startActivity(RobloxFileViewModel.intentForUri(context, RobloxFileActivity::class.java, uri, "Roblox file"))
        }
    }

    LaunchedEffect(viewModel.message) {
        viewModel.message?.let {
            viewModel.consumeMessage()
            snackbar.showSnackbar(it)
        }
    }
    LaunchedEffect(viewModel.openDatabase) {
        viewModel.openDatabase?.let {
            viewModel.consumeOpenDatabase()
            onOpenDatabase(it)
        }
    }

    Scaffold(
        modifier = Modifier.nestedScroll(scrollBehavior.nestedScrollConnection),
        topBar = {
            LargeTopAppBar(
                title = { Text("noobWarrior SDK") },
                actions = {
                    IconButton(onClick = { robloxLauncher.launch(ROBLOX_FILE_MIME_TYPES) }) {
                        Icon(painterResource(R.drawable.account_tree_24px), contentDescription = "Open Roblox file")
                    }
                    IconButton(onClick = { importLauncher.launch(arrayOf("*/*")) }) {
                        Icon(painterResource(R.drawable.folder_open_24px), contentDescription = "Import database")
                    }
                },
                scrollBehavior = scrollBehavior,
            )
        },
        floatingActionButton = {
            ExtendedFloatingActionButton(
                onClick = { showNewDialog = true },
                icon = { Icon(painterResource(R.drawable.add_24px), contentDescription = null) },
                text = { Text("New database") },
            )
        },
        snackbarHost = { SnackbarHost(snackbar) },
    ) { padding ->
        val projects = viewModel.projects
        if (projects == null) {
            return@Scaffold
        } else if (projects.isEmpty()) {
            EmptyState(
                text = "No databases yet. Create one, or import a .nwdb file.",
                modifier = Modifier.padding(padding),
            )
        } else {
            LazyColumn(contentPadding = padding) {
                items(projects, key = { it.file.absolutePath }) { entry ->
                    ProjectRow(entry, onClick = { onOpenDatabase(entry.file) })
                }
            }
        }
    }

    if (showNewDialog) {
        NameDialog(
            title = "New database",
            confirmLabel = "Create",
            onConfirm = { name ->
                showNewDialog = false
                viewModel.createProject(name)
            },
            onDismiss = { showNewDialog = false },
        )
    }
}

@Composable
private fun ProjectRow(entry: ProjectEntry, onClick: () -> Unit) {
    val context = LocalContext.current
    val size = Formatter.formatShortFileSize(context, entry.file.length())
    val modified = DateUtils.getRelativeTimeSpanString(entry.file.lastModified())
    ListItem(
        supportingContent = {
            Text("${entry.file.name} · $size · modified $modified", maxLines = 1, overflow = TextOverflow.Ellipsis)
        },
        leadingContent = { DatabaseIcon(entry.icon, size = 40.dp) },
        modifier = Modifier.clickable(onClick = onClick),
    ) {
        Text(entry.title)
    }
}
