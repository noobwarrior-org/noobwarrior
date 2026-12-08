// ////////////////////////////////////////////////////////////////////////////////
// noobWarrior
// Plugin: HTTP Server Base
// File: js/files.js
// Description: The control panel's file explorer, laid out and driven like Windows' File Explorer:
//              a folder tree, an address bar, back and forward, details and large icons views,
//              sorting, selection, right-click menus, drag and drop, uploads and a preview pane.
//              Everything it changes goes through /v1/files/*.
// Started by: Hattozo
// Started on: 12/6/2026
// ////////////////////////////////////////////////////////////////////////////////
(function () {
    "use strict";

    var app = document.getElementById("fx");
    if (!app) return;

    // ---------------------------------------------------------------- helpers

    function q(selector, from) { return (from || app).querySelector(selector); }

    function el(tag, className, html) {
        var node = document.createElement(tag);
        if (className) node.className = className;
        if (html != null) node.innerHTML = html;
        return node;
    }

    function escapeHtml(text) {
        return String(text).replace(/[&<>"']/g, function (c) {
            return { "&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;", "'": "&#39;" }[c];
        });
    }

    function load(key, fallback) {
        try {
            var raw = localStorage.getItem(key);
            return raw == null ? fallback : JSON.parse(raw);
        } catch (e) { return fallback; }
    }

    function save(key, value) {
        try { localStorage.setItem(key, JSON.stringify(value)); } catch (e) { /* private mode */ }
    }

    function join(folder, name) { return folder ? folder + "/" + name : name; }
    function parentOf(path) { var i = path.lastIndexOf("/"); return i < 0 ? "" : path.slice(0, i); }
    function baseName(path) { var i = path.lastIndexOf("/"); return i < 0 ? path : path.slice(i + 1); }
    function extOf(name) { var i = name.lastIndexOf("."); return i > 0 ? name.slice(i + 1).toLowerCase() : ""; }

    function normalizePath(path) {
        return String(path || "").replace(/\\/g, "/").split("/").filter(function (s) { return s && s !== "."; }).join("/");
    }

    function humanSize(bytes) {
        if (bytes < 1024) return bytes + " bytes";
        var units = ["KB", "MB", "GB", "TB"];
        var value = bytes / 1024, i = 0;
        while (value >= 1024 && i < units.length - 1) { value /= 1024; i++; }
        return (value >= 100 ? Math.round(value) : value.toFixed(value >= 10 ? 1 : 2)) + " " + units[i];
    }

    function sizeWithBytes(bytes) {
        return bytes < 1024 ? humanSize(bytes) : humanSize(bytes) + " (" + bytes.toLocaleString() + " bytes)";
    }

    // The Size column rounds up to whole kilobytes, like Explorer's.
    function columnSize(bytes) {
        return Math.ceil(bytes / 1024).toLocaleString() + " KB";
    }

    function formatDate(unix) {
        if (!unix) return "";
        return new Date(unix * 1000).toLocaleString(undefined, {
            year: "numeric", month: "numeric", day: "numeric", hour: "numeric", minute: "2-digit"
        });
    }

    function api(url, options) {
        return fetch(url, Object.assign({ credentials: "same-origin" }, options || {})).then(function (response) {
            return response.json().catch(function () { return {}; }).then(function (data) {
                if (!response.ok) throw new Error(data.Error || ("The server answered " + response.status + "."));
                return data;
            });
        });
    }

    // An empty Lua table comes out of json.stringify as {}, so an empty folder isn't an array.
    function entriesOf(data) {
        return data && Array.isArray(data.Entries) ? data.Entries : [];
    }

    function action(body) {
        return api("/v1/files/action", {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify(body)
        });
    }

    function fileUrl(root, path, inline) {
        return "/v1/files/download?root=" + encodeURIComponent(root) + "&path=" + encodeURIComponent(path) + (inline ? "&inline=1" : "");
    }

    // ---------------------------------------------------------------- file types and icons

    var KINDS = {
        image: { color: "#2f9e6e", exts: ["png", "jpg", "jpeg", "gif", "webp", "bmp", "ico", "svg", "tga", "dds"] },
        code: { color: "#3f74c9", exts: ["lua", "luau", "lhp", "js", "mjs", "ts", "css", "html", "htm", "json", "xml", "cpp", "c", "h", "hpp", "py", "sh", "bat", "cmd", "ps1", "toml", "yaml", "yml", "ini", "cfg", "conf"] },
        text: { color: "#7b8794", exts: ["txt", "md", "csv", "rtf"] },
        log: { color: "#9a7b3b", exts: ["log"] },
        archive: { color: "#b07a3a", exts: ["zip", "7z", "rar", "tar", "gz", "xz", "bz2", "nwp", "sqlar"] },
        database: { color: "#7c5cc4", exts: ["nwdb", "db", "sqlite", "sqlite3"] },
        audio: { color: "#d05c8a", exts: ["mp3", "ogg", "wav", "flac", "m4a", "opus"] },
        video: { color: "#d0583f", exts: ["mp4", "webm", "mkv", "mov", "avi"] },
        app: { color: "#3d6fb6", exts: ["exe", "msi", "apk", "app"] },
        lib: { color: "#5d6b7a", exts: ["dll", "so", "dylib", "pdb"] },
        roblox: { color: "#2f8f9e", exts: ["rbxl", "rbxlx", "rbxm", "rbxmx", "mesh"] },
        font: { color: "#a0526d", exts: ["ttf", "otf", "woff", "woff2"] },
        cert: { color: "#a08a2a", exts: ["pem", "crt", "key", "cer", "pfx"] }
    };
    var KIND_OF = {};
    Object.keys(KINDS).forEach(function (kind) {
        KINDS[kind].exts.forEach(function (ext) { KIND_OF[ext] = kind; });
    });

    var TYPE_NAMES = {
        nwdb: "noobWarrior database", nwp: "noobWarrior plugin", rbxl: "Roblox place", rbxlx: "Roblox place (XML)",
        rbxm: "Roblox model", rbxmx: "Roblox model (XML)", lua: "Lua source file", luau: "Luau source file",
        lhp: "LHP page", txt: "Text document", md: "Markdown document", log: "Log file", json: "JSON file",
        xml: "XML document", html: "HTML document", htm: "HTML document", css: "Cascading Style Sheet",
        js: "JavaScript file", png: "PNG image", jpg: "JPEG image", jpeg: "JPEG image", gif: "GIF image",
        webp: "WebP image", bmp: "Bitmap image", ico: "Icon", svg: "SVG image", zip: "Compressed (zipped) folder",
        exe: "Application", dll: "Application extension", pem: "Certificate", key: "Private key", crt: "Certificate",
        ttf: "TrueType font", otf: "OpenType font", mp3: "MP3 audio", ogg: "Ogg audio", wav: "WAV audio",
        mp4: "MP4 video", webm: "WebM video", ini: "Configuration settings", csv: "CSV file", sqlar: "SQLite archive",
        db: "Database file", sqlite: "SQLite database", pdb: "Program debug database", sh: "Shell script",
        bat: "Windows batch file", ps1: "PowerShell script"
    };

    function kindOf(entry) { return entry.Folder ? "folder" : (KIND_OF[extOf(entry.Name)] || "file"); }

    function typeName(entry) {
        if (entry.Folder) return "File folder";
        var ext = extOf(entry.Name);
        return TYPE_NAMES[ext] || (ext ? ext.toUpperCase() + " File" : "File");
    }

    var FOLDER_SVG = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M2.5 6.5A1.5 1.5 0 0 1 4 5h5.2l2 2H20a1.5 1.5 0 0 1 1.5 1.5V18a1.5 1.5 0 0 1-1.5 1.5H4A1.5 1.5 0 0 1 2.5 18z" fill="#d9a43a"/><path d="M2.5 9.6h19V18a1.5 1.5 0 0 1-1.5 1.5H4A1.5 1.5 0 0 1 2.5 18z" fill="#f3c55c"/></svg>';

    function fileSvg(entry) {
        var kind = kindOf(entry);
        if (kind === "folder") return FOLDER_SVG;
        var color = (KINDS[kind] || { color: "#8a94a0" }).color;
        var page = '<path d="M6.5 2.5h7.7L19 7.3V20a1.5 1.5 0 0 1-1.5 1.5h-11A1.5 1.5 0 0 1 5 20V4a1.5 1.5 0 0 1 1.5-1.5z" fill="#fbfcfd" stroke="#98a2ad" stroke-width=".8"/>' +
            '<path d="M14 2.6v4.9h4.9" fill="#e4e8ec" stroke="#98a2ad" stroke-width=".8" stroke-linejoin="round"/>';
        var glyph;
        if (kind === "image") {
            glyph = '<rect x="7" y="9.5" width="10" height="8" rx=".8" fill="' + color + '"/><path d="M7.5 17l3-3.3 2 2 1.5-1.4L16.6 17z" fill="#fff" opacity=".9"/><circle cx="14.2" cy="11.8" r="1" fill="#fff"/>';
        } else if (kind === "text" || kind === "file") {
            glyph = '<path d="M7.5 10.5h9M7.5 13h9M7.5 15.5h6" stroke="' + color + '" stroke-width="1.1" stroke-linecap="round"/>';
        } else {
            var label = extOf(entry.Name).toUpperCase().slice(0, 4);
            glyph = '<rect x="3" y="12.5" width="13.5" height="6.2" rx="1" fill="' + color + '"/>' +
                '<text x="9.75" y="17" font-size="' + (label.length > 3 ? 3.5 : 4.2) + '" font-family="Segoe UI,Arial,sans-serif" font-weight="700" fill="#fff" text-anchor="middle">' + escapeHtml(label) + '</text>';
        }
        return '<svg viewBox="0 0 24 24" aria-hidden="true">' + page + glyph + '</svg>';
    }

    var ROOT_SVG = {
        data: '<svg viewBox="0 0 24 24" aria-hidden="true"><rect x="2.5" y="6" width="19" height="12" rx="2" fill="#5b6b7d"/><rect x="2.5" y="6" width="19" height="7" rx="2" fill="#7f90a3"/><circle cx="18" cy="15.3" r="1" fill="#7be08a"/><path d="M5 15.3h7" stroke="#c9d3de" stroke-width="1.2" stroke-linecap="round"/></svg>',
        install: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 8l9-4 9 4v9l-9 4-9-4z" fill="#a37a44"/><path d="M3 8l9 4 9-4M12 12v9" stroke="#7a5a30" stroke-width="1" fill="none"/><path d="M3 8l9-4 9 4-9 4z" fill="#c99a5b"/><rect x="14.5" y="13.5" width="6" height="5" rx="1" fill="#e7ecf1" stroke="#5b6b7d"/><path d="M15.8 13.5v-1.2a1.7 1.7 0 0 1 3.4 0v1.2" stroke="#5b6b7d" fill="none"/></svg>'
    };
    var ROOT_LABEL = { data: "noobWarrior data", install: "Install folder" };

    function ui(d, extra) {
        return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">' +
            '<path d="' + d + '"/>' + (extra || "") + '</svg>';
    }
    var ICON = {
        back: ui("M19 12H5M11 6l-6 6 6 6"),
        forward: ui("M5 12h14M13 6l6 6-6 6"),
        up: ui("M12 19V5M6 11l6-6 6 6"),
        refresh: ui("M20 12a8 8 0 1 1-2.4-5.7M20 4v5h-5"),
        newFolder: ui("M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2zM12 10v6M9 13h6"),
        upload: ui("M12 16V4M7 9l5-5 5 5M4 20h16"),
        download: ui("M12 4v12M7 11l5 5 5-5M4 20h16"),
        cut: ui("M8.6 15.4L19 5M15.4 15.4L5 5", '<circle cx="7" cy="17.5" r="2.6"/><circle cx="17" cy="17.5" r="2.6"/>'),
        copy: ui("M9 9h10v11H9zM5 15V4h10"),
        paste: ui("M9 4h6v3H9zM7 5.5H5.5v15h13v-15H17M9 12h6M9 16h4"),
        rename: ui("M4 20h4L19 9l-4-4L4 16zM13.5 6.5l4 4"),
        trash: ui("M4 7h16M10 11v6M14 11v6M6 7l1 13h10l1-13M9 7V4h6v3"),
        properties: ui("M12 11v6M12 7.5v.01", '<circle cx="12" cy="12" r="9"/>'),
        open: ui("M14 4h6v6M20 4l-9 9M18 14v5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1h5"),
        sort: ui("M7 4v16M3.5 16.5L7 20l3.5-3.5M17 20V4M13.5 7.5L17 4l3.5 3.5"),
        view: ui("M4 4h7v7H4zM13 4h7v7h-7zM4 13h7v7H4zM13 13h7v7h-7z"),
        details: ui("M8 6h12M8 12h12M8 18h12M4 6h.01M4 12h.01M4 18h.01"),
        preview: ui("M3 5h18v14H3zM14 5v14"),
        maximize: ui("M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5"),
        restore: ui("M9 4v5H4M15 4v5h5M9 20v-5H4M15 20v-5h5"),
        selectAll: ui("M4 4h16v16H4zM8 12l3 3 5-6"),
        link: ui("M10 14a4 4 0 0 0 5.7 0l3-3a4 4 0 0 0-5.7-5.7l-1 1M14 10a4 4 0 0 0-5.7 0l-3 3a4 4 0 0 0 5.7 5.7l1-1"),
        save: ui("M5 4h11l3 3v13H5zM8 4v5h7V4M8 20v-6h8v6"),
        wrap: ui("M4 6h16M4 12h13a3 3 0 0 1 0 6h-4M15 16l-2 2 2 2M4 18h5"),
        edit: ui("M14 4H6a1 1 0 0 0-1 1v14a1 1 0 0 0 1 1h12a1 1 0 0 0 1-1v-6M17.5 3.5l3 3L13 14h-3v-3z"),
        textFile: ui("M14 3H6a1 1 0 0 0-1 1v16a1 1 0 0 0 1 1h12a1 1 0 0 0 1-1V8zM14 3v5h5M8.5 13h7M8.5 17h5"),
        chevron: ui("M9 6l6 6-6 6"),
        chevronDown: ui("M6 9l6 6 6-6")
    };

    // ---------------------------------------------------------------- state

    var state = {
        root: app.dataset.root === "install" ? "install" : "data",
        path: normalizePath(app.dataset.path),
        entries: [],
        view: [],
        error: null,
        selected: new Set(),
        anchor: -1,
        focus: -1,
        sort: load("fx.sort", { key: "name", dir: 1 }),
        mode: load("fx.mode", "details"),
        previewOpen: load("fx.preview", false),
        back: [],
        forward: [],
        search: null,
        clipboard: null,
        loadToken: 0
    };
    try { state.clipboard = JSON.parse(sessionStorage.getItem("fx.clipboard")); } catch (e) { state.clipboard = null; }

    var dom = {
        crumbs: q(".fx-crumbs"),
        address: q(".fx-address"),
        addressInput: q(".fx-address-input"),
        search: q(".fx-search-input"),
        commands: q(".fx-commands"),
        tree: q(".fx-tree"),
        list: q(".fx-list"),
        preview: q(".fx-preview"),
        previewSplit: q('.fx-splitter[data-split="preview"]'),
        statusCount: q(".fx-status-count"),
        statusSelection: q(".fx-status-selection"),
        statusExtra: q(".fx-status-extra"),
        uploads: q(".fx-uploads")
    };

    var widths = load("fx.widths", {});
    Object.keys(widths).forEach(function (name) { app.style.setProperty("--fx-" + name, widths[name] + "px"); });

    function isReadOnly() { return state.root === "install"; }
    function selectedEntries() { return state.view.filter(function (e) { return state.selected.has(e.Path); }); }
    function setClipboard(value) {
        state.clipboard = value;
        try { sessionStorage.setItem("fx.clipboard", JSON.stringify(value)); } catch (e) { /* ignore */ }
    }

    // ---------------------------------------------------------------- dialogs and menus

    var openMenu = null;

    function closeMenu() {
        if (openMenu) { openMenu.remove(); openMenu = null; }
    }

    function showMenu(x, y, items) {
        closeMenu();
        var menu = el("div", "fx-menu");
        menu.setAttribute("role", "menu");
        items.forEach(function (item) {
            if (item === "-") { menu.appendChild(el("div", "fx-menu-sep")); return; }
            if (!item) return;
            var button = el("button", "fx-menu-item",
                (item.check !== undefined ? '<span class="fx-check">' + (item.check ? "&#10003;" : "") + "</span>" : (item.icon || '<span class="fx-check"></span>')) +
                "<span>" + escapeHtml(item.label) + "</span>" +
                (item.key ? '<span class="fx-menu-key">' + escapeHtml(item.key) + "</span>" : ""));
            button.type = "button";
            button.disabled = !!item.disabled;
            button.setAttribute("role", "menuitem");
            button.addEventListener("click", function () { closeMenu(); item.run(); });
            menu.appendChild(button);
        });
        document.body.appendChild(menu);
        var rect = menu.getBoundingClientRect();
        menu.style.left = Math.max(4, Math.min(x, window.innerWidth - rect.width - 4)) + "px";
        menu.style.top = Math.max(4, Math.min(y, window.innerHeight - rect.height - 4)) + "px";
        openMenu = menu;
        var first = menu.querySelector(".fx-menu-item:not(:disabled)");
        if (first) first.focus();
        menu.addEventListener("keydown", function (event) {
            var buttons = Array.prototype.slice.call(menu.querySelectorAll(".fx-menu-item:not(:disabled)"));
            var at = buttons.indexOf(document.activeElement);
            if (event.key === "ArrowDown") { buttons[(at + 1) % buttons.length].focus(); event.preventDefault(); }
            else if (event.key === "ArrowUp") { buttons[(at - 1 + buttons.length) % buttons.length].focus(); event.preventDefault(); }
            else if (event.key === "Escape") { closeMenu(); dom.list.focus(); event.preventDefault(); }
            event.stopPropagation();
        });
    }

    document.addEventListener("mousedown", function (event) {
        if (openMenu && !openMenu.contains(event.target)) closeMenu();
    }, true);
    window.addEventListener("blur", closeMenu);
    window.addEventListener("resize", closeMenu);

    // Resolves with the value of the button picked, or null when closed. options.checkbox adds a
    // tick box, whose state comes back as result.checked.
    function dialog(options) {
        return new Promise(function (resolve) {
            closeMenu();
            var backdrop = el("div", "fx-dialog-backdrop");
            var box = el("div", "fx-dialog" + (options.wide ? " fx-wide" : ""));
            box.setAttribute("role", "dialog");
            box.setAttribute("aria-modal", "true");
            box.appendChild(el("h3", null, (options.icon || "") + "<span>" + escapeHtml(options.title) + "</span>"));
            var body = el("div", "fx-dialog-body");
            if (typeof options.body === "string") body.innerHTML = options.body;
            else if (options.body) body.appendChild(options.body);
            box.appendChild(body);
            var buttons = el("div", "fx-dialog-buttons");
            var checkbox = null;
            if (options.checkbox) {
                var label = el("label", "cp-check", '<input type="checkbox"> ' + escapeHtml(options.checkbox));
                checkbox = label.querySelector("input");
                buttons.appendChild(label);
            }
            var primary = null;
            (options.buttons || [{ label: "OK", value: true, primary: true }]).forEach(function (spec) {
                var button = el("button", spec.danger ? "fx-danger" : "", escapeHtml(spec.label));
                button.type = "button";
                button.addEventListener("click", function () { finish(spec.value); });
                if (spec.primary) primary = button;
                buttons.appendChild(button);
            });
            box.appendChild(buttons);
            backdrop.appendChild(box);
            document.body.appendChild(backdrop);
            (primary || buttons.querySelector("button")).focus();

            function finish(value) {
                backdrop.remove();
                document.removeEventListener("keydown", onKey, true);
                resolve(options.checkbox ? { value: value, checked: checkbox.checked } : value);
                if (!app.contains(document.activeElement)) dom.list.focus();
            }
            function onKey(event) {
                if (event.key === "Escape") { event.preventDefault(); event.stopPropagation(); finish(null); }
            }
            document.addEventListener("keydown", onKey, true);
            backdrop.addEventListener("mousedown", function (event) { if (event.target === backdrop) finish(null); });
        });
    }

    function showError(error) {
        return dialog({ title: "That didn't work", body: "<p>" + escapeHtml(error && error.message ? error.message : error) + "</p>" });
    }

    var flashText = "", flashUntil = 0;

    // A short message in the corner of the status bar, like "Copied 3 items".
    function flash(text) {
        flashText = text;
        flashUntil = Date.now() + 3500;
        renderStatus();
        setTimeout(renderStatus, 3600);
    }

    // ---------------------------------------------------------------- loading and navigation

    function updateUrl() {
        var url = new URL(location.href);
        url.searchParams.set("category", "filesystem");
        url.searchParams.set("root", state.root);
        if (state.path) url.searchParams.set("path", state.path); else url.searchParams.delete("path");
        history.replaceState(null, "", url.pathname + url.search);
    }

    function reload(keepSelection) {
        var token = ++state.loadToken;
        var keep = keepSelection ? new Set(state.selected) : new Set();
        var request = state.search
            ? api("/v1/files/search?root=" + encodeURIComponent(state.root) + "&path=" + encodeURIComponent(state.path) + "&q=" + encodeURIComponent(state.search.query))
            : api("/v1/files/list?root=" + encodeURIComponent(state.root) + "&path=" + encodeURIComponent(state.path));
        dom.statusCount.textContent = state.search ? "Searching..." : "Loading...";
        return request.then(function (data) {
            if (token !== state.loadToken) return;
            state.entries = entriesOf(data);
            state.error = null;
            if (state.search) state.search.capped = !!data.Capped;
        }, function (error) {
            if (token !== state.loadToken) return;
            state.entries = [];
            state.error = error.message;
        }).then(function () {
            if (token !== state.loadToken) return;
            state.selected = new Set(state.entries.filter(function (e) { return keep.has(e.Path); }).map(function (e) { return e.Path; }));
            renderAll();
        });
    }

    function navigate(root, path, options) {
        options = options || {};
        path = normalizePath(path);
        var same = root === state.root && path === state.path && !state.search;
        if (!same && options.push !== false) {
            state.back.push({ root: state.root, path: state.path });
            state.forward = [];
        }
        state.root = root;
        state.path = path;
        state.search = null;
        dom.search.value = "";
        updateSearchPlaceholder();
        updateUrl();
        tree.reveal(root, path);
        return reload(false).then(function () {
            if (options.select) selectPaths([options.select], true);
        });
    }

    function goBack() {
        if (state.search) { exitSearch(); return; }
        var to = state.back.pop();
        if (!to) return;
        var from = state.path;
        state.forward.push({ root: state.root, path: state.path });
        // Coming back out of a folder selects it, like Explorer.
        navigate(to.root, to.path, { push: false, select: to.root === state.root && parentOf(from) === to.path && from ? from : null });
    }

    function goForward() {
        var to = state.forward.pop();
        if (!to) return;
        state.back.push({ root: state.root, path: state.path });
        navigate(to.root, to.path, { push: false });
    }

    function goUp() {
        if (state.search) { exitSearch(); return; }
        if (!state.path) return;
        navigate(state.root, parentOf(state.path), { select: state.path });
    }

    // ---------------------------------------------------------------- search

    var searchTimer = null;

    function updateSearchPlaceholder() {
        dom.search.placeholder = "Search " + (state.path ? baseName(state.path) : ROOT_LABEL[state.root]);
    }

    function runSearch(text) {
        text = text.trim();
        if (!text) { exitSearch(); return; }
        if (!state.search) {
            state.back.push({ root: state.root, path: state.path });
            state.forward = [];
        }
        state.search = { query: text };
        renderCrumbs();
        reload(false);
    }

    function exitSearch() {
        if (!state.search) return;
        state.search = null;
        dom.search.value = "";
        state.back.pop();
        renderCrumbs();
        reload(false);
    }

    dom.search.addEventListener("input", function () {
        clearTimeout(searchTimer);
        searchTimer = setTimeout(function () { runSearch(dom.search.value); }, 450);
    });
    dom.search.addEventListener("keydown", function (event) {
        if (event.key === "Enter") { clearTimeout(searchTimer); runSearch(dom.search.value); event.preventDefault(); }
        else if (event.key === "Escape") { clearTimeout(searchTimer); exitSearch(); dom.list.focus(); event.preventDefault(); }
        event.stopPropagation();
    });

    // ---------------------------------------------------------------- address bar

    function displayAddress() {
        return state.root + ":/" + state.path;
    }

    function parseAddress(text) {
        text = text.trim();
        var match = /^(data|install):(.*)$/i.exec(text);
        if (match) return { root: match[1].toLowerCase(), path: normalizePath(match[2]) };
        return { root: state.root, path: normalizePath(text) };
    }

    function subfolderMenu(root, folder, anchor) {
        api("/v1/files/list?root=" + encodeURIComponent(root) + "&path=" + encodeURIComponent(folder)).then(function (data) {
            var folders = entriesOf(data).filter(function (e) { return e.Folder; })
                .sort(function (a, b) { return a.Name.localeCompare(b.Name, undefined, { numeric: true, sensitivity: "base" }); });
            var rect = anchor.getBoundingClientRect();
            showMenu(rect.left, rect.bottom + 2, folders.length ? folders.map(function (e) {
                return { label: e.Name, icon: FOLDER_SVG, run: function () { navigate(root, e.Path); } };
            }) : [{ label: "No folders inside", disabled: true, run: function () {} }]);
        }, showError);
    }

    function renderCrumbs() {
        dom.crumbs.innerHTML = "";
        var parts = [{ label: ROOT_LABEL[state.root], path: "", icon: ROOT_SVG[state.root] }];
        var segments = state.path ? state.path.split("/") : [];
        segments.forEach(function (segment, i) {
            parts.push({ label: segment, path: segments.slice(0, i + 1).join("/") });
        });

        var buttons = [];
        parts.forEach(function (part, i) {
            var crumb = el("button", "fx-crumb", (part.icon || "") + "<span>" + escapeHtml(part.label) + "</span>");
            crumb.type = "button";
            crumb.title = part.label;
            crumb.addEventListener("click", function (event) { event.stopPropagation(); navigate(state.root, part.path); });
            crumb.addEventListener("dragover", function (event) { dropOver(event, crumb, state.root, part.path); });
            crumb.addEventListener("dragleave", function () { crumb.classList.remove("fx-drop"); });
            crumb.addEventListener("drop", function (event) { dropOn(event, crumb, state.root, part.path); });
            var chevron = el("button", "fx-crumb-chevron", ICON.chevron);
            chevron.type = "button";
            chevron.title = "Folders in " + part.label;
            chevron.style.width = "18px";
            chevron.addEventListener("click", function (event) { event.stopPropagation(); subfolderMenu(state.root, part.path, chevron); });
            dom.crumbs.appendChild(crumb);
            if (i < parts.length - 1 || !state.search) dom.crumbs.appendChild(chevron);
            buttons.push([crumb, chevron]);
        });
        if (state.search) {
            var label = el("span", "fx-crumb", '<span>Search results for "' + escapeHtml(state.search.query) + '"</span>');
            dom.crumbs.appendChild(label);
        }
        var filler = el("div", "fx-crumbs-filler");
        dom.address.querySelectorAll(".fx-crumbs-filler").forEach(function (f) { f.remove(); });
        dom.address.insertBefore(filler, dom.addressInput);

        // Too long to fit: fold the leading folders into a menu, like Explorer's "<<".
        var hidden = [];
        for (var i = 0; i < buttons.length - 1 && dom.crumbs.scrollWidth > dom.crumbs.clientWidth + 1; i++) {
            buttons[i][0].hidden = true;
            buttons[i][1].hidden = true;
            hidden.push(parts[i]);
        }
        if (hidden.length) {
            var more = el("button", "fx-crumb fx-crumb-overflow", "&laquo;");
            more.type = "button";
            more.title = "More folders";
            more.addEventListener("click", function (event) {
                event.stopPropagation();
                var rect = more.getBoundingClientRect();
                showMenu(rect.left, rect.bottom + 2, hidden.slice().reverse().map(function (part) {
                    return { label: part.label, icon: part.icon || FOLDER_SVG, run: function () { navigate(state.root, part.path); } };
                }));
            });
            dom.crumbs.insertBefore(more, dom.crumbs.firstChild);
        }
    }

    function editAddress() {
        dom.crumbs.hidden = true;
        dom.addressInput.hidden = false;
        dom.addressInput.value = displayAddress();
        dom.addressInput.focus();
        dom.addressInput.select();
    }

    function stopEditingAddress() {
        dom.addressInput.hidden = true;
        dom.crumbs.hidden = false;
    }

    dom.address.addEventListener("click", function (event) {
        if (event.target === dom.address || event.target.classList.contains("fx-crumbs-filler") || event.target === dom.crumbs) editAddress();
    });
    dom.addressInput.addEventListener("keydown", function (event) {
        if (event.key === "Enter") {
            var to = parseAddress(dom.addressInput.value);
            stopEditingAddress();
            navigate(to.root, to.path);
            dom.list.focus();
            event.preventDefault();
        } else if (event.key === "Escape") {
            stopEditingAddress();
            dom.list.focus();
            event.preventDefault();
        }
        event.stopPropagation();
    });
    dom.addressInput.addEventListener("blur", stopEditingAddress);

    // ---------------------------------------------------------------- folder tree

    var tree = (function () {
        var nodes = {};

        function key(root, path) { return root + ":" + path; }

        function makeNode(root, path, name, hasChildren, depth, icon) {
            var wrap = el("div");
            var row = el("div", "fx-tree-row");
            row.style.paddingLeft = (6 + depth * 14) + "px";
            row.setAttribute("role", "treeitem");
            var twisty = el("span", "fx-twisty", hasChildren ? ICON.chevron : "");
            row.appendChild(twisty);
            row.insertAdjacentHTML("beforeend", icon || FOLDER_SVG);
            row.appendChild(el("span", "fx-tree-label", escapeHtml(name)));
            row.title = name;
            var children = el("div");
            children.hidden = true;
            wrap.appendChild(row);
            wrap.appendChild(children);
            var node = { root: root, path: path, row: row, twisty: twisty, children: children, depth: depth, loaded: false, open: false, hasChildren: hasChildren };
            nodes[key(root, path)] = node;

            twisty.addEventListener("click", function (event) { event.stopPropagation(); toggle(node); });
            row.addEventListener("click", function () { navigate(root, path); });
            row.addEventListener("dblclick", function () { toggle(node); });
            row.addEventListener("contextmenu", function (event) {
                event.preventDefault();
                folderContextMenu(event.clientX, event.clientY, root, path, name);
            });
            row.addEventListener("dragover", function (event) { dropOver(event, row, root, path); });
            row.addEventListener("dragleave", function () { row.classList.remove("fx-drop"); });
            row.addEventListener("drop", function (event) { dropOn(event, row, root, path); });
            return { wrap: wrap, node: node };
        }

        function fill(node) {
            return api("/v1/files/list?root=" + encodeURIComponent(node.root) + "&path=" + encodeURIComponent(node.path)).then(function (data) {
                var open = {};
                Object.keys(nodes).forEach(function (k) { if (nodes[k].open) open[k] = true; });
                node.children.innerHTML = "";
                var folders = entriesOf(data).filter(function (e) { return e.Folder; })
                    .sort(function (a, b) { return a.Name.localeCompare(b.Name, undefined, { numeric: true, sensitivity: "base" }); });
                folders.forEach(function (folder) {
                    var made = makeNode(node.root, folder.Path, folder.Name, folder.HasSubfolders, node.depth + 1);
                    node.children.appendChild(made.wrap);
                    if (open[key(node.root, folder.Path)]) toggle(made.node, true);
                });
                node.loaded = true;
                node.hasChildren = folders.length > 0;
                node.twisty.innerHTML = node.hasChildren ? ICON.chevron : "";
                markCurrent();
            });
        }

        function toggle(node, forceOpen) {
            var open = forceOpen === true ? true : !node.open;
            node.open = open;
            node.twisty.classList.toggle("fx-open", open);
            node.children.hidden = !open;
            if (open && !node.loaded) return fill(node).catch(function () {});
            return Promise.resolve();
        }

        function markCurrent() {
            Object.keys(nodes).forEach(function (k) {
                nodes[k].row.classList.toggle("fx-current", k === key(state.root, state.path));
            });
        }

        function reveal(root, path) {
            var segments = path ? path.split("/") : [];
            var chain = Promise.resolve();
            for (var i = 0; i < segments.length; i++) {
                (function (upTo) {
                    chain = chain.then(function () {
                        var node = nodes[key(root, upTo)];
                        if (node && (!node.open || !node.loaded)) return toggle(node, true);
                    });
                })(segments.slice(0, i).join("/"));
            }
            return chain.then(function () {
                markCurrent();
                var current = nodes[key(root, path)];
                if (current) current.row.scrollIntoView({ block: "nearest" });
            });
        }

        // Lists a folder's subfolders again after something in it changed.
        function refresh(root, path) {
            var node = nodes[key(root, path)];
            if (node && node.loaded) return fill(node).catch(function () {});
            return Promise.resolve();
        }

        function build() {
            dom.tree.innerHTML = "";
            dom.tree.appendChild(el("div", "fx-tree-heading", "Folders"));
            ["data", "install"].forEach(function (root) {
                var made = makeNode(root, "", ROOT_LABEL[root], true, 0, ROOT_SVG[root]);
                dom.tree.appendChild(made.wrap);
                if (root === state.root) toggle(made.node, true);
            });
        }

        return { build: build, reveal: reveal, refresh: refresh, markCurrent: markCurrent };
    })();

    // ---------------------------------------------------------------- sorting and the list

    function sortEntries(entries) {
        var key = state.sort.key, dir = state.sort.dir;
        var collator = new Intl.Collator(undefined, { numeric: true, sensitivity: "base" });
        return entries.slice().sort(function (a, b) {
            if (a.Folder !== b.Folder) return a.Folder ? -1 : 1;
            var result = 0;
            if (key === "date") result = a.Modified - b.Modified;
            else if (key === "type") result = collator.compare(typeName(a), typeName(b));
            else if (key === "size") result = a.Size - b.Size;
            else if (key === "folder") result = collator.compare(parentOf(a.Path), parentOf(b.Path));
            if (result === 0) result = collator.compare(a.Name, b.Name);
            return result * dir;
        });
    }

    function columns() {
        var cols = [{ id: "name", label: "Name" }];
        if (state.search) cols.push({ id: "folder", label: "Folder" });
        cols.push({ id: "date", label: "Date modified" }, { id: "type", label: "Type" }, { id: "size", label: "Size", right: true });
        return cols;
    }

    function cellHtml(col, entry) {
        switch (col.id) {
        case "name": return fileSvg(entry) + "<span>" + escapeHtml(entry.Name) + "</span>";
        case "folder": return escapeHtml(parentOf(entry.Path) || ROOT_LABEL[state.root]);
        case "date": return escapeHtml(formatDate(entry.Modified));
        case "type": return escapeHtml(typeName(entry));
        case "size": return entry.Folder ? "" : escapeHtml(columnSize(entry.Size));
        }
        return "";
    }

    function isCut(entry) {
        return state.clipboard && state.clipboard.op === "cut" && state.clipboard.root === state.root &&
            state.clipboard.paths.indexOf(entry.Path) >= 0;
    }

    function canThumbnail(entry) {
        return !entry.Folder && ["png", "jpg", "jpeg", "gif", "webp", "bmp", "ico"].indexOf(extOf(entry.Name)) >= 0 &&
            entry.Size < 20 * 1024 * 1024;
    }

    function renderList() {
        var list = dom.list;
        var scroll = list.scrollTop;
        list.innerHTML = "";
        state.view = sortEntries(state.entries);

        if (state.error) {
            list.appendChild(el("div", "fx-empty fx-error", escapeHtml(state.error)));
            return;
        }

        var container;
        if (state.mode === "icons") {
            container = el("div", "fx-tiles");
            state.view.forEach(function (entry, i) {
                var tile = el("div", "fx-tile");
                tile.dataset.index = i;
                tile.setAttribute("role", "option");
                tile.draggable = true;
                tile.title = entry.Name + "\n" + typeName(entry) + (entry.Folder ? "" : "\nSize: " + humanSize(entry.Size)) + "\nDate modified: " + formatDate(entry.Modified);
                var art = el("div", "fx-tile-art");
                if (canThumbnail(entry)) {
                    var img = el("img");
                    img.loading = "lazy";
                    img.alt = "";
                    img.src = fileUrl(state.root, entry.Path, true);
                    img.onerror = function () { art.innerHTML = fileSvg(entry); };
                    art.appendChild(img);
                } else {
                    art.innerHTML = fileSvg(entry);
                }
                tile.appendChild(art);
                tile.appendChild(el("div", "fx-tile-name", escapeHtml(entry.Name)));
                container.appendChild(tile);
            });
        } else {
            var cols = columns();
            app.style.setProperty("--fx-columns", cols.map(function (c) { return "var(--fx-col-" + c.id + ")"; }).join(" ") + " minmax(0, 1fr)");
            container = el("div", "fx-details");
            var header = el("div", "fx-header");
            cols.forEach(function (col) {
                var head = el("div", "fx-col-head" + (col.right ? " fx-right" : ""),
                    "<span>" + col.label + "</span>" +
                    (state.sort.key === col.id ? '<span class="fx-sort-arrow">' + (state.sort.dir > 0 ? "&#9650;" : "&#9660;") + "</span>" : ""));
                head.addEventListener("click", function (event) {
                    if (event.target.classList.contains("fx-col-resize")) return;
                    setSort(col.id, state.sort.key === col.id ? -state.sort.dir : 1);
                });
                var grip = el("div", "fx-col-resize");
                grip.addEventListener("mousedown", function (event) { startColumnResize(event, col.id, head); });
                head.appendChild(grip);
                header.appendChild(head);
            });
            header.appendChild(el("div"));
            container.appendChild(header);
            state.view.forEach(function (entry, i) {
                var row = el("div", "fx-row");
                row.dataset.index = i;
                row.setAttribute("role", "option");
                row.draggable = true;
                cols.forEach(function (col) {
                    row.appendChild(el("div", "fx-cell fx-" + col.id + (col.right ? " fx-right" : ""), cellHtml(col, entry)));
                });
                row.appendChild(el("div"));
                container.appendChild(row);
            });
        }
        list.appendChild(container);

        if (!state.view.length) {
            list.appendChild(el("div", "fx-empty", state.search ? "No items match your search." : "This folder is empty."));
        }
        list.scrollTop = scroll;
        state.anchor = Math.min(state.anchor, state.view.length - 1);
        state.focus = Math.min(state.focus, state.view.length - 1);
        paintSelection();
    }

    function itemElements() {
        return dom.list.querySelectorAll(".fx-row, .fx-tile");
    }

    function itemElement(index) {
        return dom.list.querySelector('[data-index="' + index + '"]');
    }

    function paintSelection() {
        itemElements().forEach(function (item) {
            var entry = state.view[+item.dataset.index];
            var selected = state.selected.has(entry.Path);
            item.classList.toggle("fx-selected", selected);
            item.setAttribute("aria-selected", selected ? "true" : "false");
            item.classList.toggle("fx-focused", +item.dataset.index === state.focus && document.activeElement === dom.list);
            item.classList.toggle("fx-cut", !!isCut(entry));
        });
        renderStatus();
        renderCommands();
        renderPreview();
    }

    function setSort(key, dir) {
        state.sort = { key: key, dir: dir };
        save("fx.sort", state.sort);
        renderList();
    }

    function setMode(mode) {
        state.mode = mode;
        save("fx.mode", mode);
        renderList();
    }

    function startColumnResize(event, id, head) {
        event.preventDefault();
        event.stopPropagation();
        var startX = event.clientX;
        var startWidth = head.getBoundingClientRect().width;
        function move(e) {
            var width = Math.max(60, Math.round(startWidth + e.clientX - startX));
            app.style.setProperty("--fx-col-" + id, width + "px");
            widths["col-" + id] = width;
        }
        function up() {
            document.removeEventListener("mousemove", move);
            document.removeEventListener("mouseup", up);
            save("fx.widths", widths);
        }
        document.addEventListener("mousemove", move);
        document.addEventListener("mouseup", up);
    }

    // Dragging a splitter resizes the tree or the preview pane.
    app.querySelectorAll(".fx-splitter").forEach(function (splitter) {
        splitter.addEventListener("mousedown", function (event) {
            event.preventDefault();
            var which = splitter.dataset.split;
            var pane = which === "tree" ? dom.tree : dom.preview;
            var startX = event.clientX;
            var startWidth = pane.getBoundingClientRect().width;
            function move(e) {
                var delta = which === "tree" ? e.clientX - startX : startX - e.clientX;
                var width = Math.max(140, Math.min(600, Math.round(startWidth + delta)));
                app.style.setProperty("--fx-" + which + "-width", width + "px");
                widths[which + "-width"] = width;
            }
            function up() {
                document.removeEventListener("mousemove", move);
                document.removeEventListener("mouseup", up);
                save("fx.widths", widths);
            }
            document.addEventListener("mousemove", move);
            document.addEventListener("mouseup", up);
        });
    });

    // ---------------------------------------------------------------- selection

    function selectOnly(index) {
        state.selected = new Set(index >= 0 && state.view[index] ? [state.view[index].Path] : []);
        state.anchor = index;
        state.focus = index;
    }

    function selectRange(from, to, add) {
        if (!add) state.selected = new Set();
        var lo = Math.min(from, to), hi = Math.max(from, to);
        for (var i = lo; i <= hi; i++) if (state.view[i]) state.selected.add(state.view[i].Path);
        state.focus = to;
    }

    function selectPaths(paths, focusFirst) {
        state.selected = new Set(paths);
        var index = -1;
        state.view.forEach(function (e, i) { if (index < 0 && state.selected.has(e.Path)) index = i; });
        if (focusFirst) { state.anchor = index; state.focus = index; }
        paintSelection();
        var item = itemElement(index);
        if (item) item.scrollIntoView({ block: "nearest" });
    }

    function moveFocus(index, event) {
        if (!state.view.length) return;
        index = Math.max(0, Math.min(state.view.length - 1, index));
        if (event.shiftKey) {
            if (state.anchor < 0) state.anchor = Math.max(0, state.focus);
            selectRange(state.anchor, index, event.ctrlKey);
        } else if (event.ctrlKey) {
            state.focus = index;
        } else {
            selectOnly(index);
        }
        paintSelection();
        var item = itemElement(index);
        if (item) item.scrollIntoView({ block: "nearest" });
    }

    function columnsPerRow() {
        if (state.mode !== "icons") return 1;
        var tiles = dom.list.querySelectorAll(".fx-tile");
        if (!tiles.length) return 1;
        var top = tiles[0].offsetTop, count = 0;
        for (var i = 0; i < tiles.length && tiles[i].offsetTop === top; i++) count++;
        return Math.max(1, count);
    }

    // Clicks, double clicks and the box you can drag out to select several at once.
    dom.list.addEventListener("mousedown", function (event) {
        if (event.button === 3 || event.button === 4) { event.preventDefault(); return; }
        var item = event.target.closest(".fx-row, .fx-tile");
        if (event.target.closest(".fx-header") || event.target.classList.contains("fx-rename")) return;
        dom.list.focus({ preventScroll: true });
        if (item) {
            var index = +item.dataset.index;
            var path = state.view[index].Path;
            if (event.button === 2 && state.selected.has(path)) return;
            if (event.shiftKey && state.anchor >= 0) {
                selectRange(state.anchor, index, event.ctrlKey || event.metaKey);
            } else if (event.ctrlKey || event.metaKey) {
                if (state.selected.has(path)) state.selected.delete(path); else state.selected.add(path);
                state.anchor = index;
                state.focus = index;
            } else if (!state.selected.has(path) || event.button === 2) {
                selectOnly(index);
            } else {
                // Already selected: wait for mouseup, so dragging a group keeps the group.
                item.dataset.pendingSelect = "1";
                state.focus = index;
            }
            paintSelection();
            return;
        }
        if (event.button !== 0) {
            if (event.button === 2 && !event.ctrlKey) { state.selected = new Set(); paintSelection(); }
            return;
        }
        startMarquee(event);
    });

    dom.list.addEventListener("mouseup", function (event) {
        var item = event.target.closest(".fx-row, .fx-tile");
        if (item && item.dataset.pendingSelect) {
            delete item.dataset.pendingSelect;
            selectOnly(+item.dataset.index);
            paintSelection();
        }
    });

    function startMarquee(event) {
        var list = dom.list;
        var listRect = list.getBoundingClientRect();
        var startX = event.clientX - listRect.left + list.scrollLeft;
        var startY = event.clientY - listRect.top + list.scrollTop;
        var additive = event.ctrlKey || event.metaKey;
        var before = new Set(additive ? state.selected : []);
        var box = null;
        if (!additive) { state.selected = new Set(); paintSelection(); }

        function move(e) {
            var rect = list.getBoundingClientRect();
            var x = e.clientX - rect.left + list.scrollLeft;
            var y = e.clientY - rect.top + list.scrollTop;
            if (!box && Math.abs(x - startX) + Math.abs(y - startY) < 4) return;
            if (!box) { box = el("div", "fx-marquee"); list.appendChild(box); }
            var left = Math.min(x, startX), top = Math.min(y, startY);
            var width = Math.abs(x - startX), height = Math.abs(y - startY);
            box.style.left = left + "px";
            box.style.top = top + "px";
            box.style.width = width + "px";
            box.style.height = height + "px";
            var picked = new Set(before);
            itemElements().forEach(function (item) {
                var r = item.getBoundingClientRect();
                var ix = r.left - rect.left + list.scrollLeft, iy = r.top - rect.top + list.scrollTop;
                var hit = ix < left + width && ix + (state.mode === "icons" ? r.width : 260) > left && iy < top + height && iy + r.height > top;
                if (hit) picked.add(state.view[+item.dataset.index].Path);
            });
            state.selected = picked;
            paintSelection();
            if (e.clientY > rect.bottom - 10) list.scrollTop += 12;
            else if (e.clientY < rect.top + 10) list.scrollTop -= 12;
        }
        function up() {
            document.removeEventListener("mousemove", move);
            document.removeEventListener("mouseup", up);
            if (box) box.remove();
        }
        document.addEventListener("mousemove", move);
        document.addEventListener("mouseup", up);
    }

    dom.list.addEventListener("dblclick", function (event) {
        var item = event.target.closest(".fx-row, .fx-tile");
        if (item && !event.target.classList.contains("fx-rename")) openEntry(state.view[+item.dataset.index]);
    });

    dom.list.addEventListener("contextmenu", function (event) {
        event.preventDefault();
        var item = event.target.closest(".fx-row, .fx-tile");
        if (item) itemContextMenu(event.clientX, event.clientY);
        else backgroundContextMenu(event.clientX, event.clientY);
    });

    dom.list.addEventListener("focus", paintSelection);
    dom.list.addEventListener("blur", function () {
        itemElements().forEach(function (item) { item.classList.remove("fx-focused"); });
    });

    // Mouse back and forward buttons.
    app.addEventListener("mouseup", function (event) {
        if (event.button === 3) { event.preventDefault(); goBack(); }
        else if (event.button === 4) { event.preventDefault(); goForward(); }
    });

    // ---------------------------------------------------------------- opening and previews

    function isTextLike(entry) {
        var kind = kindOf(entry);
        return !entry.Folder && (kind === "code" || kind === "text" || kind === "log" || kind === "file" ||
            ["svg", "pem", "crt", "csv"].indexOf(extOf(entry.Name)) >= 0) && entry.Size <= 2 * 1024 * 1024;
    }

    function openEntry(entry) {
        if (!entry) return;
        if (entry.Folder) { navigate(state.root, entry.Path); return; }
        if (canThumbnail(entry)) {
            var img = el("img");
            img.src = fileUrl(state.root, entry.Path, true);
            img.alt = entry.Name;
            dialog({ title: entry.Name, icon: fileSvg(entry), body: img, wide: true, buttons: [
                { label: "Download", value: "download" }, { label: "Close", value: null, primary: true }
            ] }).then(function (choice) { if (choice === "download") download([entry]); });
            return;
        }
        if (isTextLike(entry) || (kindOf(entry) === "file" && entry.Size <= EDITOR_MAX_BYTES)) {
            openEditor(entry);
            return;
        }
        download([entry]);
    }

    // ---------------------------------------------------------------- text editor

    var EDITOR_MAX_BYTES = 5 * 1024 * 1024;
    var editor = null;

    // The file's text, or null when it isn't text: a zero byte, or bytes that aren't UTF-8. Line
    // endings and a byte order mark are noted so saving can put them back exactly as they were.
    function decodeText(buffer) {
        var bytes = new Uint8Array(buffer);
        if (bytes.indexOf(0) >= 0) return null;
        var bom = bytes.length >= 3 && bytes[0] === 0xEF && bytes[1] === 0xBB && bytes[2] === 0xBF;
        var text;
        try {
            text = new TextDecoder("utf-8", { fatal: true, ignoreBOM: true }).decode(bom ? bytes.subarray(3) : bytes);
        } catch (e) {
            return null;
        }
        var crlf = (text.match(/\r\n/g) || []).length;
        var lf = (text.match(/\n/g) || []).length - crlf;
        var tabs = (text.match(/^\t/gm) || []).length;
        var spaces = (text.match(/^ {2,}/gm) || []).length;
        return {
            text: text.replace(/\r\n/g, "\n"),
            bom: bom,
            eol: crlf > lf ? "\r\n" : "\n",
            indent: tabs > spaces ? "\t" : "    "
        };
    }

    function openEditor(entry) {
        if (editor) { editor.textarea.focus(); return; }
        var root = state.root;
        if (entry.Size > EDITOR_MAX_BYTES) {
            showError("This file is over 5 MB, which is too big to edit here. Download it instead.");
            return;
        }
        fetch(fileUrl(root, entry.Path), { credentials: "same-origin" }).then(function (response) {
            if (!response.ok) throw new Error("Couldn't open the file.");
            return response.arrayBuffer();
        }).then(function (buffer) {
            var decoded = decodeText(buffer);
            if (decoded) { buildEditor(entry, root, decoded); return; }
            return dialog({
                title: "This isn't a text file",
                icon: fileSvg(entry),
                body: "<p><strong>" + escapeHtml(entry.Name) + "</strong> holds binary data, so editing it as text would break it.</p>",
                buttons: [{ label: "Download", value: "download" }, { label: "Close", value: null, primary: true }]
            }).then(function (choice) { if (choice === "download") download([entry]); });
        }).catch(showError);
    }

    function buildEditor(entry, root, decoded) {
        var readOnly = root === "install";
        var wrapOn = load("fx.editor.wrap", false);
        var modified = entry.Modified;
        var saving = false;

        var backdrop = el("div", "fx-editor-backdrop");
        var win = el("div", "fx-editor");
        win.setAttribute("role", "dialog");
        win.setAttribute("aria-label", "Editing " + entry.Name);
        win.innerHTML =
            '<div class="fx-editor-title">' + fileSvg(entry) +
                '<span class="fx-editor-name">' + escapeHtml(entry.Name) + '</span><span class="fx-editor-dirty" title="Not saved" hidden>&#9679;</span>' +
                '<span class="fx-editor-path">' + escapeHtml(ROOT_LABEL[root] + (parentOf(entry.Path) ? " / " + parentOf(entry.Path).split("/").join(" / ") : "")) + '</span>' +
                '<span class="fx-grow"></span>' +
                '<button type="button" class="fx-tool" data-editor="maximize" title="Maximize">' + ICON.maximize + '</button>' +
                '<button type="button" class="fx-tool" data-editor="close" title="Close (Esc)" aria-label="Close">' + ui("M6 6l12 12M18 6L6 18") + '</button>' +
            '</div>' +
            '<div class="fx-editor-tools">' +
                '<button type="button" class="fx-tool" data-editor="save" title="Save (Ctrl+S)">' + ICON.save + '<span class="fx-label">Save</span></button>' +
                '<span class="fx-sep"></span>' +
                '<button type="button" class="fx-tool" data-editor="wrap" title="Word wrap">' + ICON.wrap + '<span class="fx-label">Word wrap</span></button>' +
                '<label class="fx-editor-eol">Line endings <select aria-label="Line endings"><option value="crlf">Windows (CRLF)</option><option value="lf">Unix (LF)</option></select></label>' +
                '<span class="fx-grow"></span>' +
                (readOnly ? '<span class="fx-badge">Read-only</span>' : "") +
            '</div>' +
            '<div class="fx-editor-notice" hidden></div>' +
            '<div class="fx-editor-body"><div class="fx-editor-gutter" aria-hidden="true"></div><textarea spellcheck="false" autocapitalize="off" autocomplete="off"></textarea></div>' +
            '<div class="fx-editor-status"><span class="fx-editor-pos">Ln 1, Col 1</span><span class="fx-editor-count"></span><span>UTF-8' + (decoded.bom ? " with BOM" : "") + '</span><span class="fx-editor-eol-status"></span></div>';
        backdrop.appendChild(win);
        document.body.appendChild(backdrop);

        var textarea = win.querySelector("textarea");
        var gutter = win.querySelector(".fx-editor-gutter");
        var dirtyMark = win.querySelector(".fx-editor-dirty");
        var saveButton = win.querySelector('[data-editor="save"]');
        var wrapButton = win.querySelector('[data-editor="wrap"]');
        var eolSelect = win.querySelector(".fx-editor-eol select");
        var notice = win.querySelector(".fx-editor-notice");
        var position = win.querySelector(".fx-editor-pos");
        var count = win.querySelector(".fx-editor-count");
        var eolStatus = win.querySelector(".fx-editor-eol-status");

        var saved = { text: decoded.text, eol: decoded.eol };
        var eol = decoded.eol;
        textarea.value = decoded.text;
        textarea.readOnly = readOnly;
        eolSelect.value = eol === "\r\n" ? "crlf" : "lf";
        eolSelect.disabled = readOnly;
        saveButton.hidden = readOnly;

        if (root === "data" && entry.Path === "registry.luau") {
            notice.hidden = false;
            notice.textContent = "noobWarrior writes this file again when it closes, so changes made here while it's running are lost. Close noobWarrior and edit it by hand, or change settings in the app instead.";
        } else if (readOnly) {
            notice.hidden = false;
            notice.textContent = "This file is in the install folder, which can't be changed. Copy it into the data folder to edit it.";
        }

        var lineCount = 0;
        function renderGutter() {
            var lines = textarea.value.split("\n").length;
            if (lines === lineCount) return;
            lineCount = lines;
            var numbers = new Array(lines);
            for (var i = 0; i < lines; i++) numbers[i] = i + 1;
            gutter.textContent = numbers.join("\n");
        }

        function isDirty() { return textarea.value !== saved.text || eol !== saved.eol; }

        function update() {
            var dirty = isDirty();
            dirtyMark.hidden = !dirty;
            saveButton.disabled = !dirty || saving;
            renderGutter();
            gutter.scrollTop = textarea.scrollTop;
            var before = textarea.value.slice(0, textarea.selectionStart);
            var line = before.split("\n").length;
            var column = before.length - before.lastIndexOf("\n");
            var selected = textarea.selectionEnd - textarea.selectionStart;
            position.textContent = "Ln " + line + ", Col " + column + (selected ? " (" + selected + " selected)" : "");
            count.textContent = textarea.value.length.toLocaleString() + " characters";
            eolStatus.textContent = eol === "\r\n" ? "CRLF" : "LF";
        }

        function applyWrap() {
            textarea.wrap = wrapOn ? "soft" : "off";
            textarea.classList.toggle("fx-wrap", wrapOn);
            // Wrapped lines take up more than one row, so line numbers would no longer line up.
            gutter.hidden = wrapOn;
            wrapButton.classList.toggle("fx-on", wrapOn);
        }

        // Typing through execCommand keeps the browser's undo history working.
        function insert(text) {
            if (!document.execCommand("insertText", false, text)) textarea.setRangeText(text, textarea.selectionStart, textarea.selectionEnd, "end");
        }

        function indentLines(outdent) {
            var value = textarea.value;
            var start = value.lastIndexOf("\n", textarea.selectionStart - 1) + 1;
            var endAt = textarea.selectionEnd;
            if (endAt > start && value[endAt - 1] === "\n") endAt--;
            var end = value.indexOf("\n", endAt);
            if (end < 0) end = value.length;
            var lines = value.slice(start, end).split("\n");
            var changed = lines.map(function (line) {
                if (!outdent) return decoded.indent + line;
                if (line.indexOf("\t") === 0) return line.slice(1);
                return line.replace(/^ {1,4}/, "");
            }).join("\n");
            textarea.setSelectionRange(start, end);
            insert(changed);
            textarea.setSelectionRange(start, start + changed.length);
        }

        textarea.addEventListener("keydown", function (event) {
            var ctrl = event.ctrlKey || event.metaKey;
            if (ctrl && (event.key === "s" || event.key === "S")) { event.preventDefault(); saveFile(); }
            else if (event.key === "Escape") { event.preventDefault(); close(); }
            else if (readOnly) return;
            else if (event.key === "Tab") {
                event.preventDefault();
                var multiLine = textarea.value.slice(textarea.selectionStart, textarea.selectionEnd).indexOf("\n") >= 0;
                if (event.shiftKey || multiLine) indentLines(event.shiftKey);
                else insert(decoded.indent);
            } else if (event.key === "Enter" && !ctrl && !event.altKey) {
                // A new line starts as indented as the one before it.
                event.preventDefault();
                var value = textarea.value;
                var lineStart = value.lastIndexOf("\n", textarea.selectionStart - 1) + 1;
                insert("\n" + /^[ \t]*/.exec(value.slice(lineStart, textarea.selectionStart))[0]);
            }
            event.stopPropagation();
        });
        ["input", "keyup", "click", "select", "mouseup"].forEach(function (name) { textarea.addEventListener(name, update); });
        textarea.addEventListener("scroll", function () { gutter.scrollTop = textarea.scrollTop; });

        eolSelect.addEventListener("change", function () {
            eol = eolSelect.value === "crlf" ? "\r\n" : "\n";
            update();
        });
        wrapButton.addEventListener("click", function () {
            wrapOn = !wrapOn;
            save("fx.editor.wrap", wrapOn);
            applyWrap();
            textarea.focus();
        });
        win.querySelector('[data-editor="maximize"]').addEventListener("click", function () {
            var max = win.classList.toggle("fx-editor-max");
            this.innerHTML = max ? ICON.restore : ICON.maximize;
            this.title = max ? "Restore" : "Maximize";
            textarea.focus();
        });
        win.querySelector('[data-editor="close"]').addEventListener("click", close);
        saveButton.addEventListener("click", saveFile);
        backdrop.addEventListener("mousedown", function (event) { if (event.target === backdrop) textarea.focus(); });

        function onLeave(event) {
            if (isDirty()) { event.preventDefault(); event.returnValue = ""; }
        }
        window.addEventListener("beforeunload", onLeave);

        function write(force) {
            var text = textarea.value;
            var body = (decoded.bom ? String.fromCharCode(0xFEFF) : "") + (eol === "\r\n" ? text.replace(/\n/g, "\r\n") : text);
            var url = "/v1/files/upload?root=" + encodeURIComponent(root) + "&path=" + encodeURIComponent(parentOf(entry.Path)) +
                "&name=" + encodeURIComponent(entry.Name) + "&overwrite=1" + (force ? "" : "&expect=" + encodeURIComponent(modified));
            return fetch(url, {
                method: "POST",
                credentials: "same-origin",
                body: new Blob([body], { type: "text/plain;charset=utf-8" })
            }).then(function (response) {
                return response.json().catch(function () { return {}; }).then(function (data) {
                    if (response.ok) return { ok: true, data: data, text: text };
                    if (data.Code === "Changed") return { changed: true };
                    throw new Error(data.Error || ("The server answered " + response.status + "."));
                });
            });
        }

        function saveFile() {
            if (readOnly || saving || !isDirty()) return Promise.resolve(true);
            saving = true;
            update();
            return write(false).then(function (result) {
                if (!result.changed) return result;
                return dialog({
                    title: "The file changed",
                    icon: fileSvg(entry),
                    body: "<p><strong>" + escapeHtml(entry.Name) + "</strong> was changed after you opened it, by noobWarrior or someone else. Saving now replaces those changes with yours.</p>",
                    buttons: [{ label: "Save anyway", value: true, danger: true }, { label: "Cancel", value: false, primary: true }]
                }).then(function (force) { return force ? write(true) : null; });
            }).then(function (result) {
                saving = false;
                if (!result) { update(); return false; }
                modified = result.data.Modified;
                saved = { text: result.text, eol: eol };
                update();
                flash("Saved " + entry.Name);
                if (root === state.root && parentOf(entry.Path) === state.path && !state.search) reload(true);
                return true;
            }, function (error) {
                saving = false;
                update();
                return showError(error).then(function () { return false; });
            }).finally(function () { textarea.focus(); });
        }

        function close() {
            var ask = isDirty() && !readOnly
                ? dialog({
                    title: "Save changes?",
                    icon: fileSvg(entry),
                    body: "<p>Do you want to save your changes to <strong>" + escapeHtml(entry.Name) + "</strong>?</p>",
                    buttons: [{ label: "Save", value: "save", primary: true }, { label: "Don't save", value: "discard" }, { label: "Cancel", value: null }]
                })
                : Promise.resolve("discard");
            ask.then(function (choice) {
                if (choice === "save") return saveFile().then(function (ok) { return ok ? "discard" : null; });
                return choice;
            }).then(function (choice) {
                if (choice !== "discard") { textarea.focus(); return; }
                window.removeEventListener("beforeunload", onLeave);
                backdrop.remove();
                editor = null;
                dom.list.focus();
            });
        }

        editor = { textarea: textarea };
        applyWrap();
        update();
        textarea.setSelectionRange(0, 0);
        textarea.focus();
        textarea.scrollTop = 0;
    }

    function newTextFile() {
        if (isReadOnly() || state.search) return;
        var name = freeName("New text document", ".txt");
        api("/v1/files/upload?root=" + encodeURIComponent(state.root) + "&path=" + encodeURIComponent(state.path) +
            "&name=" + encodeURIComponent(name), { method: "POST", body: "" }).then(function () {
            return reload(false);
        }).then(function () {
            var path = join(state.path, name);
            selectPaths([path], true);
            startRename(path);
        }, showError);
    }

    var previewToken = 0;

    function renderPreview() {
        dom.preview.hidden = !state.previewOpen;
        dom.previewSplit.hidden = !state.previewOpen;
        if (!state.previewOpen) return;
        var token = ++previewToken;
        var picked = selectedEntries();
        dom.preview.innerHTML = "";

        function props(rows) {
            var list = el("dl", "fx-props");
            rows.forEach(function (row) {
                if (row[1] === "" || row[1] == null) return;
                list.appendChild(el("dt", null, escapeHtml(row[0])));
                list.appendChild(el("dd", null, escapeHtml(row[1])));
            });
            return list;
        }

        if (picked.length === 0) {
            dom.preview.appendChild(el("div", "fx-preview-art", state.path ? FOLDER_SVG : ROOT_SVG[state.root]));
            dom.preview.appendChild(el("h4", null, escapeHtml(state.path ? baseName(state.path) : ROOT_LABEL[state.root])));
            dom.preview.appendChild(props([["Items", state.entries.length.toLocaleString()]]));
            dom.preview.appendChild(el("p", "cp-sub", "Select a file to preview it."));
            return;
        }
        if (picked.length > 1) {
            var total = picked.reduce(function (sum, e) { return sum + (e.Folder ? 0 : e.Size); }, 0);
            dom.preview.appendChild(el("div", "fx-preview-art", FOLDER_SVG));
            dom.preview.appendChild(el("h4", null, picked.length + " items selected"));
            dom.preview.appendChild(props([["Size of files", humanSize(total)]]));
            return;
        }

        var entry = picked[0];
        var art = el("div", "fx-preview-art", fileSvg(entry));
        if (canThumbnail(entry)) {
            var img = el("img");
            img.alt = "";
            img.src = fileUrl(state.root, entry.Path, true);
            art.innerHTML = "";
            art.appendChild(img);
        }
        dom.preview.appendChild(art);
        dom.preview.appendChild(el("h4", null, escapeHtml(entry.Name)));
        dom.preview.appendChild(props([
            ["Type", typeName(entry)],
            ["Size", entry.Folder ? "" : humanSize(entry.Size)],
            ["Modified", formatDate(entry.Modified)],
            ["Folder", state.search ? (parentOf(entry.Path) || ROOT_LABEL[state.root]) : ""]
        ]));
        if (isTextLike(entry) && entry.Size <= 512 * 1024) {
            fetch(fileUrl(state.root, entry.Path), { credentials: "same-origin" }).then(function (r) { return r.ok ? r.text() : ""; }).then(function (text) {
                if (token !== previewToken || !text) return;
                var pre = el("pre");
                pre.textContent = text.length > 20000 ? text.slice(0, 20000) + "\n..." : text;
                dom.preview.appendChild(pre);
            });
        } else if (entry.Folder) {
            api("/v1/files/list?root=" + encodeURIComponent(state.root) + "&path=" + encodeURIComponent(entry.Path)).then(function (data) {
                if (token !== previewToken) return;
                dom.preview.appendChild(props([["Items", entriesOf(data).length.toLocaleString()]]));
            }, function () {});
        }
    }

    // ---------------------------------------------------------------- commands

    function freeName(base, ext) {
        var taken = new Set(state.entries.map(function (e) { return e.Name.toLowerCase(); }));
        var name = base + ext;
        for (var i = 2; taken.has(name.toLowerCase()); i++) name = base + " (" + i + ")" + ext;
        return name;
    }

    function newFolder() {
        if (isReadOnly() || state.search) return;
        var name = freeName("New folder", "");
        action({ Op: "mkdir", Root: state.root, Folder: state.path, Name: name }).then(function () {
            tree.refresh(state.root, state.path);
            return reload(false);
        }).then(function () {
            var path = join(state.path, name);
            selectPaths([path], true);
            startRename(path);
        }, showError);
    }

    function startRename(path) {
        if (isReadOnly()) return;
        var index = -1;
        state.view.forEach(function (e, i) { if (e.Path === path) index = i; });
        var item = itemElement(index);
        if (!item) return;
        var entry = state.view[index];
        var holder = state.mode === "icons" ? item.querySelector(".fx-tile-name") : item.querySelector(".fx-name span");
        var input = el("input", "fx-rename");
        input.type = "text";
        input.value = entry.Name;
        input.spellcheck = false;
        holder.replaceWith(input);
        item.draggable = false;
        input.focus();
        var dot = entry.Folder ? -1 : entry.Name.lastIndexOf(".");
        input.setSelectionRange(0, dot > 0 ? dot : entry.Name.length);
        var finished = false;

        function finish(commit) {
            if (finished) return;
            finished = true;
            var name = input.value.trim();
            if (!commit || !name || name === entry.Name) { renderList(); dom.list.focus(); return; }
            action({ Op: "rename", Root: state.root, Path: entry.Path, Name: name }).then(function () {
                if (entry.Folder) tree.refresh(state.root, parentOf(entry.Path));
                return reload(false).then(function () { selectPaths([join(parentOf(entry.Path), name)], true); dom.list.focus(); });
            }, function (error) {
                renderList();
                showError(error).then(function () { startRename(entry.Path); });
            });
        }
        input.addEventListener("keydown", function (event) {
            if (event.key === "Enter") { event.preventDefault(); finish(true); }
            else if (event.key === "Escape") { event.preventDefault(); finish(false); }
            event.stopPropagation();
        });
        input.addEventListener("blur", function () { finish(true); });
        input.addEventListener("mousedown", function (event) { event.stopPropagation(); });
        input.addEventListener("dblclick", function (event) { event.stopPropagation(); });
    }

    function deleteSelected() {
        var picked = selectedEntries();
        if (!picked.length || isReadOnly()) return;
        var what = picked.length === 1 ? '"' + picked[0].Name + '"' : "these " + picked.length + " items";
        dialog({
            title: "Delete " + (picked.length === 1 ? (picked[0].Folder ? "folder" : "file") : "items"),
            icon: picked.length === 1 ? fileSvg(picked[0]) : ICON.trash,
            body: "<p>Are you sure you want to permanently delete " + escapeHtml(what) + "?</p><p class=\"cp-sub\">There's no Recycle Bin here, so this can't be undone." +
                (picked.some(function (e) { return e.Folder; }) ? " Folders are deleted with everything in them." : "") + "</p>",
            buttons: [{ label: "Delete", value: true, danger: true, primary: true }, { label: "Cancel", value: null }]
        }).then(function (yes) {
            if (!yes) return;
            action({ Op: "delete", Root: state.root, Paths: picked.map(function (e) { return e.Path; }) }).then(function () {
                if (picked.some(function (e) { return e.Folder; })) tree.refresh(state.root, state.path);
                flash("Deleted " + (picked.length === 1 ? picked[0].Name : picked.length + " items"));
                return reload(false);
            }, showError);
        });
    }

    function toClipboard(op) {
        var picked = selectedEntries();
        if (!picked.length) return;
        if (op === "cut" && isReadOnly()) return;
        setClipboard({ op: op, root: state.root, paths: picked.map(function (e) { return e.Path; }) });
        flash((op === "cut" ? "Cut " : "Copied ") + (picked.length === 1 ? picked[0].Name : picked.length + " items"));
        paintSelection();
    }

    function paste(folder) {
        var clip = state.clipboard;
        if (!clip || isReadOnly()) return;
        folder = folder == null ? state.path : folder;
        var request = clip.op === "cut" && clip.root === state.root
            ? action({ Op: "move", Root: clip.root, Paths: clip.paths, Folder: folder })
            : action({ Op: "copy", Root: clip.root, Paths: clip.paths, ToRoot: state.root, Folder: folder });
        request.then(function () {
            if (clip.op === "cut") setClipboard(null);
            tree.refresh(state.root, folder);
            if (clip.op === "cut") tree.refresh(clip.root, parentOf(clip.paths[0]));
            flash("Pasted " + (clip.paths.length === 1 ? baseName(clip.paths[0]) : clip.paths.length + " items"));
            return reload(true);
        }, showError);
    }

    function download(entries) {
        if (!entries.length) return;
        var url = entries.length === 1
            ? fileUrl(state.root, entries[0].Path)
            : "/v1/files/download?root=" + encodeURIComponent(state.root) + "&paths=" + encodeURIComponent(JSON.stringify(entries.map(function (e) { return e.Path; })));
        var link = el("a");
        link.href = url;
        link.download = "";
        document.body.appendChild(link);
        link.click();
        link.remove();
        if (entries.length > 1 || entries[0].Folder) flash("Zipping " + (entries.length === 1 ? entries[0].Name : entries.length + " items") + "...");
    }

    function properties(entries) {
        var targets = entries.length ? entries : [{ Path: state.path, Name: state.path ? baseName(state.path) : ROOT_LABEL[state.root], Folder: true, Root: !state.path }];
        Promise.all(targets.map(function (entry) {
            return api("/v1/files/properties?root=" + encodeURIComponent(state.root) + "&path=" + encodeURIComponent(entry.Path));
        })).then(function (results) {
            var list = el("dl", "fx-props");
            function row(label, value) {
                if (value === "" || value == null) return;
                list.appendChild(el("dt", null, escapeHtml(label)));
                list.appendChild(el("dd", null, escapeHtml(value)));
            }
            var bytes = results.reduce(function (sum, r) { return sum + (r.TotalBytes || 0); }, 0);
            var files = results.reduce(function (sum, r) { return sum + (r.Files || 0); }, 0);
            var folders = results.reduce(function (sum, r) { return sum + (r.Folders || 0); }, 0);
            var partial = results.some(function (r) { return r.Partial; });
            var single = results.length === 1 ? results[0] : null;
            var title;
            if (single) {
                var entry = { Name: single.Name || targets[0].Name, Folder: single.Folder };
                title = entry.Name || ROOT_LABEL[state.root];
                row("Type", typeName(entry));
                row("Location", ROOT_LABEL[state.root] + (parentOf(targets[0].Path) ? " / " + parentOf(targets[0].Path).split("/").join(" / ") : ""));
                row("Size", sizeWithBytes(bytes) + (partial ? ", or more" : ""));
                if (single.Folder) row("Contains", files.toLocaleString() + " files, " + folders.toLocaleString() + " folders" + (partial ? " (stopped counting)" : ""));
                row("Modified", formatDate(single.Modified));
            } else {
                title = results.length + " items";
                row("Size", sizeWithBytes(bytes) + (partial ? ", or more" : ""));
                row("Contains", files.toLocaleString() + " files, " + folders.toLocaleString() + " folders");
            }
            return dialog({
                title: title,
                icon: single ? (targets[0].Root ? ROOT_SVG[state.root] : fileSvg({ Name: single.Name || "", Folder: single.Folder })) : FOLDER_SVG,
                body: list
            });
        }, showError);
    }

    function copyPath(entries) {
        var text = (entries.length ? entries : [{ Path: state.path }]).map(function (e) { return state.root + ":/" + e.Path; }).join("\n");
        if (navigator.clipboard) navigator.clipboard.writeText(text).then(function () { flash("Copied the path"); }, function () {});
    }

    var uploadInput = el("input");
    uploadInput.type = "file";
    uploadInput.multiple = true;
    uploadInput.hidden = true;
    app.appendChild(uploadInput);
    uploadInput.addEventListener("change", function () {
        var files = Array.prototype.slice.call(uploadInput.files).map(function (file) { return { file: file, folder: state.path }; });
        uploadInput.value = "";
        uploadFiles(state.root, files);
    });

    function togglePreview() {
        state.previewOpen = !state.previewOpen;
        save("fx.preview", state.previewOpen);
        renderPreview();
        renderCommands();
    }

    function toggleMaximize() {
        app.classList.toggle("fx-maximized");
        renderCommands();
        renderCrumbs();
        dom.list.focus();
    }

    var COMMANDS = {
        back: { run: goBack, enabled: function () { return state.back.length > 0 || !!state.search; } },
        forward: { run: goForward, enabled: function () { return state.forward.length > 0; } },
        up: { run: goUp, enabled: function () { return !!state.path || !!state.search; } },
        refresh: { run: function () { reload(true); tree.refresh(state.root, state.path); } },
        newFolder: { run: newFolder, enabled: function () { return !isReadOnly() && !state.search; } },
        "new": { run: function () {}, enabled: function () { return !isReadOnly() && !state.search; } },
        edit: { run: function () { var p = selectedEntries(); if (p.length === 1 && !p[0].Folder) openEditor(p[0]); },
                enabled: function () { var p = selectedEntries(); return p.length === 1 && !p[0].Folder; } },
        upload: { run: function () { uploadInput.click(); }, enabled: function () { return !isReadOnly() && !state.search; } },
        cut: { run: function () { toClipboard("cut"); }, enabled: function () { return !isReadOnly() && state.selected.size > 0; } },
        copy: { run: function () { toClipboard("copy"); }, enabled: function () { return state.selected.size > 0; } },
        paste: { run: function () { paste(); }, enabled: function () { return !isReadOnly() && !!state.clipboard && !state.search; } },
        rename: { run: function () { var p = selectedEntries(); if (p.length === 1) startRename(p[0].Path); }, enabled: function () { return !isReadOnly() && state.selected.size === 1; } },
        delete: { run: deleteSelected, enabled: function () { return !isReadOnly() && state.selected.size > 0; } },
        download: { run: function () { download(selectedEntries()); }, enabled: function () { return state.selected.size > 0; } },
        properties: { run: function () { properties(selectedEntries()); } },
        preview: { run: togglePreview },
        maximize: { run: toggleMaximize }
    };

    function runCommand(name) {
        var command = COMMANDS[name];
        if (command && (!command.enabled || command.enabled())) command.run();
    }

    function renderCommands() {
        var bar = dom.commands;
        if (!bar.childElementCount) {
            var layout = [
                ["new", "New", ICON.newFolder, true], ["upload", "Upload", ICON.upload, true], "|",
                ["cut", "Cut (Ctrl+X)", ICON.cut], ["copy", "Copy (Ctrl+C)", ICON.copy], ["paste", "Paste (Ctrl+V)", ICON.paste],
                ["rename", "Rename (F2)", ICON.rename], ["delete", "Delete (Del)", ICON.trash], "|",
                ["download", "Download", ICON.download, true], ["properties", "Properties (Alt+Enter)", ICON.properties], "grow",
                "readonly", ["sort", "Sort", ICON.sort, true], ["view", "View", ICON.view, true], "|",
                ["preview", "Preview pane (Alt+P)", ICON.preview], ["maximize", "Maximize", ICON.maximize]
            ];
            layout.forEach(function (item) {
                if (item === "|") { bar.appendChild(el("span", "fx-sep")); return; }
                if (item === "grow") { bar.appendChild(el("span", "fx-grow")); return; }
                if (item === "readonly") { var badge = el("span", "fx-badge", "Read-only"); badge.dataset.readonly = "1"; bar.appendChild(badge); return; }
                var button = el("button", "fx-tool", item[2] + (item[3] ? '<span class="fx-label">' + item[1].replace(/ \(.*\)$/, "") + "</span>" : "") +
                    (item[0] === "sort" || item[0] === "view" || item[0] === "new" ? ICON.chevronDown.replace("<svg", '<svg style="width:12px;height:12px"') : ""));
                button.type = "button";
                button.dataset.cmd = item[0];
                button.title = item[1];
                button.setAttribute("aria-label", item[1].replace(/ \(.*\)$/, ""));
                bar.appendChild(button);
            });
            app.querySelectorAll(".fx-nav-buttons .fx-tool").forEach(function (button) {
                button.innerHTML = ICON[button.dataset.cmd];
            });
        }
        app.querySelectorAll("[data-cmd]").forEach(function (button) {
            var command = COMMANDS[button.dataset.cmd];
            if (command && command.enabled) button.disabled = !command.enabled();
        });
        var previewButton = bar.querySelector('[data-cmd="preview"]');
        if (previewButton) previewButton.classList.toggle("fx-on", state.previewOpen);
        var maximizeButton = bar.querySelector('[data-cmd="maximize"]');
        if (maximizeButton) {
            var maximized = app.classList.contains("fx-maximized");
            maximizeButton.innerHTML = maximized ? ICON.restore : ICON.maximize;
            maximizeButton.title = maximized ? "Restore (Esc)" : "Maximize";
        }
        var badge = bar.querySelector("[data-readonly]");
        if (badge) badge.hidden = !isReadOnly();
    }

    app.addEventListener("click", function (event) {
        var button = event.target.closest("[data-cmd]");
        if (!button || button.disabled) return;
        var name = button.dataset.cmd;
        if (name === "new") {
            var newRect = button.getBoundingClientRect();
            showMenu(newRect.left, newRect.bottom + 2, [
                { label: "Folder", icon: ICON.newFolder, key: "Ctrl+Shift+N", run: newFolder },
                { label: "Text document", icon: ICON.textFile, run: newTextFile }
            ]);
            return;
        }
        if (name === "sort") {
            var rect = button.getBoundingClientRect();
            var keys = [["name", "Name"], ["date", "Date modified"], ["type", "Type"], ["size", "Size"]];
            if (state.search) keys.splice(1, 0, ["folder", "Folder"]);
            showMenu(rect.left, rect.bottom + 2, keys.map(function (k) {
                return { label: k[1], check: state.sort.key === k[0], run: function () { setSort(k[0], state.sort.dir); } };
            }).concat(["-",
                { label: "Ascending", check: state.sort.dir > 0, run: function () { setSort(state.sort.key, 1); } },
                { label: "Descending", check: state.sort.dir < 0, run: function () { setSort(state.sort.key, -1); } }
            ]));
            return;
        }
        if (name === "view") {
            var r = button.getBoundingClientRect();
            showMenu(r.left, r.bottom + 2, [
                { label: "Large icons", check: state.mode === "icons", run: function () { setMode("icons"); } },
                { label: "Details", check: state.mode === "details", run: function () { setMode("details"); } },
                "-",
                { label: "Preview pane", check: state.previewOpen, run: togglePreview }
            ]);
            return;
        }
        runCommand(name);
    });

    // ---------------------------------------------------------------- right-click menus

    function itemContextMenu(x, y) {
        var picked = selectedEntries();
        var one = picked.length === 1 ? picked[0] : null;
        showMenu(x, y, [
            { label: "Open", icon: ICON.open, disabled: !one, run: function () { openEntry(one); } },
            one && !one.Folder ? { label: isReadOnly() ? "View as text" : "Edit", icon: ICON.edit, run: function () { openEditor(one); } } : null,
            state.search && one ? { label: "Open file location", icon: FOLDER_SVG, run: function () { navigate(state.root, parentOf(one.Path), { select: one.Path }); } } : null,
            { label: picked.length > 1 || (one && one.Folder) ? "Download as zip" : "Download", icon: ICON.download, run: function () { download(picked); } },
            "-",
            { label: "Cut", icon: ICON.cut, key: "Ctrl+X", disabled: !COMMANDS.cut.enabled(), run: function () { toClipboard("cut"); } },
            { label: "Copy", icon: ICON.copy, key: "Ctrl+C", run: function () { toClipboard("copy"); } },
            one && one.Folder ? { label: "Paste into folder", icon: ICON.paste, disabled: !state.clipboard || isReadOnly(), run: function () { paste(one.Path); } } : null,
            { label: "Copy path", icon: ICON.link, run: function () { copyPath(picked); } },
            "-",
            { label: "Rename", icon: ICON.rename, key: "F2", disabled: !COMMANDS.rename.enabled(), run: COMMANDS.rename.run },
            { label: "Delete", icon: ICON.trash, key: "Del", disabled: !COMMANDS.delete.enabled(), run: deleteSelected },
            "-",
            { label: "Properties", icon: ICON.properties, key: "Alt+Enter", run: function () { properties(picked); } }
        ]);
    }

    function backgroundContextMenu(x, y) {
        showMenu(x, y, [
            { label: "Large icons", check: state.mode === "icons", run: function () { setMode("icons"); } },
            { label: "Details", check: state.mode === "details", run: function () { setMode("details"); } },
            "-",
            { label: "Sort by name", check: state.sort.key === "name", run: function () { setSort("name", state.sort.dir); } },
            { label: "Sort by date modified", check: state.sort.key === "date", run: function () { setSort("date", state.sort.dir); } },
            { label: "Sort by type", check: state.sort.key === "type", run: function () { setSort("type", state.sort.dir); } },
            { label: "Sort by size", check: state.sort.key === "size", run: function () { setSort("size", state.sort.dir); } },
            "-",
            { label: "Refresh", icon: ICON.refresh, key: "F5", run: COMMANDS.refresh.run },
            { label: "Paste", icon: ICON.paste, key: "Ctrl+V", disabled: !COMMANDS.paste.enabled(), run: function () { paste(); } },
            "-",
            { label: "New folder", icon: ICON.newFolder, key: "Ctrl+Shift+N", disabled: !COMMANDS.newFolder.enabled(), run: newFolder },
            { label: "New text document", icon: ICON.textFile, disabled: !COMMANDS.newFolder.enabled(), run: newTextFile },
            { label: "Upload files", icon: ICON.upload, disabled: !COMMANDS.upload.enabled(), run: COMMANDS.upload.run },
            { label: "Select all", icon: ICON.selectAll, key: "Ctrl+A", disabled: !state.view.length, run: selectAll },
            "-",
            { label: "Copy path", icon: ICON.link, run: function () { copyPath([]); } },
            { label: "Properties", icon: ICON.properties, run: function () { properties([]); } }
        ]);
    }

    function folderContextMenu(x, y, root, path, name) {
        showMenu(x, y, [
            { label: "Open", icon: ICON.open, run: function () { navigate(root, path); } },
            { label: "Download as zip", icon: ICON.download, disabled: !path, run: function () {
                var link = el("a");
                link.href = fileUrl(root, path);
                link.download = "";
                document.body.appendChild(link);
                link.click();
                link.remove();
            } },
            { label: "Paste into folder", icon: ICON.paste, disabled: !state.clipboard || root === "install", run: function () {
                navigate(root, path).then(function () { paste(path); });
            } },
            { label: "Copy path", icon: ICON.link, run: function () {
                if (navigator.clipboard) navigator.clipboard.writeText(root + ":/" + path).then(function () { flash("Copied the path"); }, function () {});
            } },
            "-",
            { label: "Properties", icon: ICON.properties, run: function () {
                navigate(root, path).then(function () { properties([]); });
            } }
        ]);
    }

    function selectAll() {
        state.selected = new Set(state.view.map(function (e) { return e.Path; }));
        paintSelection();
    }

    // ---------------------------------------------------------------- keyboard

    var typeAhead = "", typeAheadTimer = null;

    app.addEventListener("keydown", function (event) {
        var target = event.target;
        if (target.tagName === "INPUT" || target.tagName === "TEXTAREA") return;
        if (document.querySelector(".fx-dialog-backdrop")) return;
        var ctrl = event.ctrlKey || event.metaKey;
        var handled = true;
        var perRow = columnsPerRow();

        if (event.altKey && event.key === "ArrowLeft") goBack();
        else if (event.altKey && event.key === "ArrowRight") goForward();
        else if (event.altKey && event.key === "ArrowUp") goUp();
        else if (event.altKey && event.key === "Enter") properties(selectedEntries());
        else if (event.altKey && (event.key === "p" || event.key === "P")) togglePreview();
        else if ((event.altKey && (event.key === "d" || event.key === "D")) || (ctrl && (event.key === "l" || event.key === "L"))) editAddress();
        else if (ctrl && (event.key === "f" || event.key === "F") || event.key === "F3") { dom.search.focus(); dom.search.select(); }
        else if (ctrl && event.shiftKey && (event.key === "n" || event.key === "N")) newFolder();
        else if (ctrl && (event.key === "a" || event.key === "A")) selectAll();
        else if (ctrl && (event.key === "c" || event.key === "C")) toClipboard("copy");
        else if (ctrl && (event.key === "x" || event.key === "X")) runCommand("cut");
        else if (ctrl && (event.key === "v" || event.key === "V")) runCommand("paste");
        else if (event.key === "F2") runCommand("rename");
        else if (event.key === "F5") runCommand("refresh");
        else if (event.key === "Delete") runCommand("delete");
        else if (event.key === "Backspace") goBack();
        else if (event.key === "Enter") { var picked = selectedEntries(); if (picked.length) openEntry(picked[0]); }
        else if (event.key === "Escape") {
            if (app.classList.contains("fx-maximized")) toggleMaximize();
            else if (state.clipboard && state.clipboard.op === "cut") { setClipboard(null); paintSelection(); }
            else { state.selected = new Set(); paintSelection(); }
        }
        else if (event.key === "ArrowDown") moveFocus(state.focus < 0 ? 0 : state.focus + perRow, event);
        else if (event.key === "ArrowUp") moveFocus(state.focus < 0 ? 0 : state.focus - perRow, event);
        else if (event.key === "ArrowRight" && state.mode === "icons") moveFocus(state.focus + 1, event);
        else if (event.key === "ArrowLeft" && state.mode === "icons") moveFocus(state.focus - 1, event);
        else if (event.key === "Home") moveFocus(0, event);
        else if (event.key === "End") moveFocus(state.view.length - 1, event);
        else if (event.key === "PageDown") moveFocus(state.focus + perRow * 10, event);
        else if (event.key === "PageUp") moveFocus(state.focus - perRow * 10, event);
        else if (event.key === " " && ctrl && state.focus >= 0) {
            var path = state.view[state.focus].Path;
            if (state.selected.has(path)) state.selected.delete(path); else state.selected.add(path);
            paintSelection();
        }
        else if (event.key.length === 1 && !ctrl && !event.altKey) {
            // Typing a name jumps to it, like Explorer.
            clearTimeout(typeAheadTimer);
            typeAhead += event.key.toLowerCase();
            typeAheadTimer = setTimeout(function () { typeAhead = ""; }, 900);
            var start = typeAhead.length === 1 ? state.focus + 1 : Math.max(0, state.focus);
            for (var n = 0; n < state.view.length; n++) {
                var i = (start + n) % state.view.length;
                if (state.view[i].Name.toLowerCase().indexOf(typeAhead) === 0) { moveFocus(i, { shiftKey: false, ctrlKey: false }); break; }
            }
        }
        else handled = false;
        if (handled) event.preventDefault();
    });

    // ---------------------------------------------------------------- drag and drop

    var DRAG_TYPE = "application/x-noobwarrior-files";
    var dragging = null;

    dom.list.addEventListener("dragstart", function (event) {
        var item = event.target.closest(".fx-row, .fx-tile");
        if (!item) return;
        var entry = state.view[+item.dataset.index];
        if (!state.selected.has(entry.Path)) { selectOnly(+item.dataset.index); paintSelection(); }
        delete item.dataset.pendingSelect;
        dragging = { root: state.root, paths: selectedEntries().map(function (e) { return e.Path; }) };
        event.dataTransfer.setData(DRAG_TYPE, JSON.stringify(dragging));
        event.dataTransfer.setData("text/plain", dragging.paths.map(function (p) { return state.root + ":/" + p; }).join("\n"));
        event.dataTransfer.effectAllowed = isReadOnly() ? "copy" : "copyMove";
    });
    dom.list.addEventListener("dragend", function () { dragging = null; });

    function hasFiles(event) {
        return Array.prototype.indexOf.call(event.dataTransfer.types, "Files") >= 0;
    }

    function dropOver(event, target, root, folder) {
        var ours = dragging && Array.prototype.indexOf.call(event.dataTransfer.types, DRAG_TYPE) >= 0;
        if (!ours && !hasFiles(event)) return;
        if (root === "install") return;
        if (ours && dragging.paths.some(function (p) { return p === folder || folder.indexOf(p + "/") === 0; })) return;
        event.preventDefault();
        event.stopPropagation();
        event.dataTransfer.dropEffect = !ours || event.ctrlKey || dragging.root !== root ? "copy" : "move";
        target.classList.add("fx-drop");
    }

    function dropOn(event, target, root, folder) {
        target.classList.remove("fx-drop");
        if (root === "install") return;
        event.preventDefault();
        event.stopPropagation();
        var raw = event.dataTransfer.getData(DRAG_TYPE);
        if (raw) {
            var data = JSON.parse(raw);
            if (data.paths.every(function (p) { return parentOf(p) === folder; }) && data.root === root) return;
            var copy = event.ctrlKey || data.root !== root;
            var request = copy
                ? action({ Op: "copy", Root: data.root, Paths: data.paths, ToRoot: root, Folder: folder })
                : action({ Op: "move", Root: root, Paths: data.paths, Folder: folder });
            request.then(function () {
                tree.refresh(root, folder);
                if (!copy) tree.refresh(root, parentOf(data.paths[0]));
                flash((copy ? "Copied " : "Moved ") + (data.paths.length === 1 ? baseName(data.paths[0]) : data.paths.length + " items"));
                return reload(true);
            }, showError);
            return;
        }
        if (hasFiles(event)) collectDropped(event.dataTransfer, folder).then(function (files) { uploadFiles(root, files); });
    }

    // Dropping on a folder row targets that folder; anywhere else in the list targets this one.
    dom.list.addEventListener("dragover", function (event) {
        var item = event.target.closest(".fx-row, .fx-tile");
        dom.list.querySelectorAll(".fx-drop").forEach(function (n) { if (n !== item) n.classList.remove("fx-drop"); });
        if (state.search) return;
        if (item && state.view[+item.dataset.index].Folder) {
            dropOver(event, item, state.root, state.view[+item.dataset.index].Path);
            dom.list.classList.remove("fx-drop-target");
            return;
        }
        var before = dom.list.classList.contains("fx-drop-target");
        dropOver(event, dom.list, state.root, state.path);
        if (dom.list.classList.contains("fx-drop")) {
            dom.list.classList.remove("fx-drop");
            if (!(dragging && dragging.root === state.root && dragging.paths.every(function (p) { return parentOf(p) === state.path; })))
                dom.list.classList.add("fx-drop-target");
        } else if (before) {
            dom.list.classList.remove("fx-drop-target");
        }
    });
    dom.list.addEventListener("dragleave", function (event) {
        if (!dom.list.contains(event.relatedTarget)) {
            dom.list.classList.remove("fx-drop-target");
            dom.list.querySelectorAll(".fx-drop").forEach(function (n) { n.classList.remove("fx-drop"); });
        }
    });
    dom.list.addEventListener("drop", function (event) {
        dom.list.classList.remove("fx-drop-target");
        if (state.search) return;
        var item = event.target.closest(".fx-row, .fx-tile");
        if (item && state.view[+item.dataset.index].Folder) dropOn(event, item, state.root, state.view[+item.dataset.index].Path);
        else dropOn(event, dom.list, state.root, state.path);
    });

    // Files dropped from the desktop, including whole folders where the browser allows it.
    function collectDropped(transfer, folder) {
        var items = transfer.items ? Array.prototype.slice.call(transfer.items) : [];
        var entries = items.map(function (item) { return item.webkitGetAsEntry ? item.webkitGetAsEntry() : null; });
        if (!entries.length || entries.some(function (e) { return !e; })) {
            return Promise.resolve(Array.prototype.slice.call(transfer.files).map(function (file) { return { file: file, folder: folder }; }));
        }
        var out = [];
        function walk(entry, into) {
            if (entry.isFile) {
                return new Promise(function (resolve) {
                    entry.file(function (file) { out.push({ file: file, folder: into }); resolve(); }, resolve);
                });
            }
            var sub = join(into, entry.name);
            out.push({ makeFolder: entry.name, folder: into });
            var reader = entry.createReader();
            return new Promise(function (resolve) {
                var all = [];
                (function readMore() {
                    reader.readEntries(function (batch) {
                        if (!batch.length) {
                            all.reduce(function (p, child) { return p.then(function () { return walk(child, sub); }); }, Promise.resolve()).then(resolve);
                            return;
                        }
                        all = all.concat(Array.prototype.slice.call(batch));
                        readMore();
                    }, resolve);
                })();
            });
        }
        return entries.reduce(function (p, entry) { return p.then(function () { return walk(entry, folder); }); }, Promise.resolve())
            .then(function () { return out; });
    }

    // ---------------------------------------------------------------- uploads

    function uploadOne(root, folder, file, overwrite, onProgress) {
        return new Promise(function (resolve, reject) {
            var xhr = new XMLHttpRequest();
            xhr.open("POST", "/v1/files/upload?root=" + encodeURIComponent(root) + "&path=" + encodeURIComponent(folder) +
                "&name=" + encodeURIComponent(file.name) + (overwrite ? "&overwrite=1" : ""));
            xhr.withCredentials = true;
            xhr.upload.onprogress = function (event) { if (event.lengthComputable) onProgress(event.loaded / event.total); };
            xhr.onload = function () {
                var data = {};
                try { data = JSON.parse(xhr.responseText); } catch (e) { /* ignore */ }
                if (xhr.status >= 200 && xhr.status < 300) resolve();
                else reject(new Error(data.Error || ("The server answered " + xhr.status + ".")));
            };
            xhr.onerror = function () { reject(new Error("The upload was cut off.")); };
            xhr.send(file);
        });
    }

    function existingNames(root, folder) {
        if (root === state.root && folder === state.path && !state.search)
            return Promise.resolve(new Set(state.entries.map(function (e) { return e.Name.toLowerCase(); })));
        return api("/v1/files/list?root=" + encodeURIComponent(root) + "&path=" + encodeURIComponent(folder)).then(function (data) {
            return new Set(entriesOf(data).map(function (e) { return e.Name.toLowerCase(); }));
        }, function () { return new Set(); });
    }

    function uploadFiles(root, jobs) {
        if (!jobs.length) return;
        var panel = dom.uploads;
        panel.hidden = false;
        panel.innerHTML = "<strong>Uploading " + jobs.filter(function (j) { return j.file; }).length + " file(s)</strong>";
        var replaceAll = null;
        var known = {};

        function names(folder) {
            if (!known[folder]) known[folder] = existingNames(root, folder);
            return known[folder];
        }

        var chain = Promise.resolve();
        jobs.forEach(function (job) {
            chain = chain.then(function () {
                if (job.makeFolder) {
                    return action({ Op: "mkdir", Root: root, Folder: job.folder, Name: job.makeFolder }).catch(function () {});
                }
                var line = el("div", "fx-upload", '<div class="fx-upload-name"><span>' + escapeHtml(job.file.name) + '</span><span class="fx-upload-state"></span></div><progress max="1" value="0"></progress>');
                panel.appendChild(line);
                var bar = line.querySelector("progress");
                var status = line.querySelector(".fx-upload-state");
                return names(job.folder).then(function (taken) {
                    if (!taken.has(job.file.name.toLowerCase())) return false;
                    if (replaceAll !== null) return replaceAll ? true : null;
                    return dialog({
                        title: "Replace or skip?",
                        icon: fileSvg({ Name: job.file.name }),
                        body: "<p>There's already a file named <strong>" + escapeHtml(job.file.name) + "</strong> in " +
                            escapeHtml(job.folder ? baseName(job.folder) : ROOT_LABEL[root]) + ".</p>",
                        checkbox: "Do this for the other files too",
                        buttons: [{ label: "Replace", value: true, primary: true }, { label: "Skip", value: false }]
                    }).then(function (answer) {
                        if (answer.checked && answer.value !== null) replaceAll = answer.value;
                        return answer.value ? true : null;
                    });
                }).then(function (overwrite) {
                    if (overwrite === null) { status.textContent = "Skipped"; bar.value = 1; return; }
                    return uploadOne(root, job.folder, job.file, overwrite, function (fraction) {
                        bar.value = fraction;
                        status.textContent = Math.round(fraction * 100) + "%";
                    }).then(function () {
                        bar.value = 1;
                        status.textContent = "Done";
                    }, function (error) {
                        status.textContent = "Failed";
                        status.title = error.message;
                        status.classList.add("fx-error");
                    });
                });
            });
        });
        chain.then(function () {
            tree.refresh(root, state.path);
            reload(true);
            setTimeout(function () { panel.hidden = true; }, 2500);
        });
    }

    // ---------------------------------------------------------------- status bar

    function renderStatus() {
        var count = state.view.length;
        dom.statusCount.textContent = count.toLocaleString() + (count === 1 ? " item" : " items") +
            (state.search && state.search.capped ? " (showing the first 500)" : "");
        var picked = selectedEntries();
        if (picked.length) {
            var bytes = picked.reduce(function (sum, e) { return sum + (e.Folder ? 0 : e.Size); }, 0);
            dom.statusSelection.textContent = picked.length.toLocaleString() + (picked.length === 1 ? " item" : " items") + " selected" +
                (picked.some(function (e) { return !e.Folder; }) ? String.fromCharCode(0x2003) + humanSize(bytes) : "");
        } else {
            dom.statusSelection.textContent = "";
        }
        dom.statusExtra.textContent = Date.now() < flashUntil ? flashText : (isReadOnly() ? "Read-only" : "");
    }

    function renderAll() {
        renderCrumbs();
        renderList();
        tree.markCurrent();
    }

    // ---------------------------------------------------------------- start

    window.addEventListener("resize", function () { renderCrumbs(); });
    tree.build();
    renderCommands();
    updateSearchPlaceholder();
    tree.reveal(state.root, state.path);
    reload(false).then(function () { dom.list.focus({ preventScroll: true }); });
})();
