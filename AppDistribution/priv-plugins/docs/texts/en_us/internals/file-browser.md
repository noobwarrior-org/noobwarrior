# File browser
The control panel's File System section is a file explorer for noobWarrior's own folders, laid out like Windows' File Explorer. It's in `http-base`, so the emulator's site and the master server's both have it, and it needs `emu.permissions.control_panel.execute`.

# Roots
Everything happens inside one of two roots:

- `data` is the user data folder: databases, plugins, logs, `registry.luau` and so on. It can be changed.
- `install` is the install folder. It can only be read, though files can be copied out of it into `data`.

A path is a root plus a `/`-separated path inside it, like `data:/databases/master.nwdb`. That's also what the address bar shows and accepts.

# Staying inside the root
`FileBrowser::Resolve()` (`FileSystem/FileBrowser.h`) turns a path into a real one, and every operation goes through it. It refuses `..`, and any segment with `\` or `:` in it, which on Windows would start a drive letter or an alternate data stream. It then makes the result canonical and checks it's still inside the root, which catches a link pointing somewhere else.

Links need care beyond that. libc++ reports a Windows junction as an ordinary folder, so `std::filesystem::remove_all` goes straight through one and deletes whatever it points at, even outside the root, and recursive iteration and copying follow it the same way. `FileBrowser` checks for reparse points itself and stops at them: deleting removes the link and not its target, copying and zipping leave links out, and searching and measuring don't go into them. The `FileBrowser.LinksPointingOutsideAreRefused` test puts a junction to an outside folder in a folder and deletes that folder, then checks a file in the outside folder survived.

# Endpoints
The page is `src/cp_files.lhp`, and `static/js/files.js` does the rest by calling these. Each needs `control_panel.execute`. Anything that changes files is a POST. The site's login cookie is `SameSite=Lax`, so another site can't make the browser send one with the cookie.

| Endpoint | What it does |
| --- | --- |
| `GET /v1/files/list?root=&path=` | A folder's entries. |
| `GET /v1/files/search?root=&path=&q=` | Names containing `q`, in or under the folder, up to 500. |
| `GET /v1/files/properties?root=&path=` | One entry, plus its total size and how many files and folders it holds. |
| `POST /v1/files/action` | A JSON body whose `Op` is `mkdir`, `rename`, `delete`, `copy` or `move`. |
| `POST /v1/files/upload?root=&path=&name=&overwrite=&expect=` | The body is the file itself, so the page can send each file on its own and show its progress. The editor sends `expect`, the modified time the file had when it opened, and gets `409` with `Code = "Changed"` if it's different now. A save returns the new `Modified`. |
| `GET /v1/files/download?root=&path=` or `&paths=` | One file as it is, or a folder or several items as a zip. `inline=1` shows a plain image in the page. |

The Luau side is the `core` file functions, such as [ListFiles](/api/luau/libraries/core/ListFiles), and downloads use `send_file` (see [LHP](/internals/lhp)). `send_file` streams the file with libevent's `evbuffer_add_file`, so a large database never passes through Luau. Uploads do, since `evhttp` holds a request's whole body in memory.

# Serving files safely
Files come from the site's own origin, so a file that a browser treated as a page could run script as the signed-in admin. Every download is sent as `application/octet-stream` with `X-Content-Type-Options: nosniff` and `Content-Security-Policy: sandbox`, and as an attachment. Only PNG, JPEG, GIF, WebP, BMP and ICO images are shown inline, for thumbnails and previews. SVG isn't on that list, because it can carry script. Text previews are fetched by the page and shown as text.

# The page
`files.js` keeps everything in one `state` object: the root and path, the entries, the selection, the sort, the view, back and forward, the search and the clipboard. A change to any of them repaints what depends on it. It saves the sort, the view, column and pane widths, and whether the preview pane is open in `localStorage`. The cut-and-copy clipboard is in `sessionStorage`, so it survives moving between folders and reloading.

Most of what Explorer does works the same way, including:

- Selection with Ctrl and Shift, by dragging a box, with the arrow keys, or by typing the start of a name.
- Renaming in place with F2, which selects the name without its extension.
- Ctrl+X, C and V, drag and drop between folders (Ctrl copies), and Back with Alt+Left or the mouse's back button.
- Dropping files or folders from the desktop to upload them.

There's no Recycle Bin, so deleting asks first and can't be undone.

# Editing text
Double-clicking a text file, or picking Edit in its menu, opens it in an editor window. Files in the install folder open read-only. Unknown file types open too, as long as they're under 5 MB and hold text.

Saving has to leave everything but your edit alone, so the editor reads the file as bytes rather than as text. Bytes that aren't UTF-8, or a zero byte anywhere, mean the file isn't text, and it isn't opened. It notes whether the file starts with a byte order mark and whether its lines mostly end in CRLF or LF, and puts both back on save. A textarea always uses LF, so the line endings are converted back when saving. You can switch them in the toolbar.

Each save sends the modified time the file had when it was opened, or when it was last saved. If the file changed in between, the server refuses the save and the editor asks before replacing those changes. Times are in whole seconds, so a change made in the same second as the last save isn't caught.

Enter keeps the line's indent, and Tab indents in whatever the file mostly uses, a tab or four spaces. With several lines selected, Tab and Shift+Tab indent or outdent them all. Typing goes through `document.execCommand("insertText")`, which keeps the browser's undo history. There's no syntax highlighting. `registry.luau` gets a notice, because noobWarrior writes it again when it closes and overwrites anything edited while it runs.
