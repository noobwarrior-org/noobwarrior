// ////////////////////////////////////////////////////////////////////////////////
// noobWarrior
// Plugin: HTTP Server Base
// File: js/tasks.js
// description: The control panel's Task Scheduler, laid out like Windows' Task Scheduler: a list of
//              tasks with their status and next run, a details pane with each task's settings and
//              run history, and a dialog for making and changing tasks. Talks to /v1/tasks/*.
// Started by: Hattozo
// Started on: 12/6/2026
// ////////////////////////////////////////////////////////////////////////////////
(function () {
    "use strict";

    var app = document.getElementById("ts");
    if (!app) return;

    var toolbar = app.querySelector(".ts-toolbar");
    var listBox = app.querySelector(".ts-list");
    var details = app.querySelector(".ts-details");

    var state = { tasks: [], selected: null, detail: null, tab: "general", serverOffset: 0, busy: false };
    var DAY_NAMES = ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"];

    // ---------------------------------------------------------------- helpers

    function el(tag, className, html) {
        var node = document.createElement(tag);
        if (className) node.className = className;
        if (html != null) node.innerHTML = html;
        return node;
    }

    function esc(text) {
        return String(text == null ? "" : text).replace(/[&<>"']/g, function (c) {
            return { "&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;", "'": "&#39;" }[c];
        });
    }

    function svg(d) {
        return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="' + d + '"/></svg>';
    }

    var ICON = {
        create: svg("M12 5v14M5 12h14"),
        run: svg("M7 4l13 8-13 8z"),
        enable: svg("M5 12l5 5L20 7"),
        disable: svg("M6 6l12 12M18 6L6 18"),
        edit: svg("M4 20h4L19 9l-4-4L4 16zM13.5 6.5l4 4"),
        trash: svg("M4 7h16M10 11v6M14 11v6M6 7l1 13h10l1-13M9 7V4h6v3"),
        refresh: svg("M20 12a8 8 0 1 1-2.4-5.7M20 4v5h-5"),
        clock: svg("M12 7v5l3 2M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z"),
        gear: svg("M12 9a3 3 0 1 0 0 6 3 3 0 0 0 0-6zM19.4 15a1.7 1.7 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.7 1.7 0 0 0-1.8-.3 1.7 1.7 0 0 0-1 1.5V21a2 2 0 0 1-4 0v-.1a1.7 1.7 0 0 0-1.1-1.5 1.7 1.7 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.7 1.7 0 0 0 .3-1.8 1.7 1.7 0 0 0-1.5-1H3a2 2 0 0 1 0-4h.1a1.7 1.7 0 0 0 1.5-1.1 1.7 1.7 0 0 0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.7 1.7 0 0 0 1.8.3H9a1.7 1.7 0 0 0 1-1.5V3a2 2 0 0 1 4 0v.1a1.7 1.7 0 0 0 1 1.5 1.7 1.7 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.7 1.7 0 0 0-.3 1.8V9a1.7 1.7 0 0 0 1.5 1H21a2 2 0 0 1 0 4h-.1a1.7 1.7 0 0 0-1.5 1z")
    };

    function api(url, body) {
        var options = { credentials: "same-origin" };
        if (body !== undefined) {
            options.method = "POST";
            options.headers = { "Content-Type": "application/json" };
            options.body = JSON.stringify(body);
        }
        return fetch(url, options).then(function (response) {
            return response.json().catch(function () { return {}; }).then(function (data) {
                if (!response.ok) throw new Error(data.Error || ("The server answered " + response.status + "."));
                return data;
            });
        });
    }

    // An empty Lua table comes out of json.stringify as {}, not [].
    function list(value) {
        return Array.isArray(value) ? value : [];
    }

    function serverNow() {
        return Math.floor(Date.now() / 1000) + state.serverOffset;
    }

    function formatTime(unix) {
        if (!unix) return "";
        var date = new Date(unix * 1000);
        var today = new Date();
        var tomorrow = new Date(); tomorrow.setDate(today.getDate() + 1);
        var yesterday = new Date(); yesterday.setDate(today.getDate() - 1);
        var time = date.toLocaleTimeString(undefined, { hour: "numeric", minute: "2-digit" });
        if (date.toDateString() === today.toDateString()) return "Today " + time;
        if (date.toDateString() === tomorrow.toDateString()) return "Tomorrow " + time;
        if (date.toDateString() === yesterday.toDateString()) return "Yesterday " + time;
        return date.toLocaleDateString(undefined, { month: "short", day: "numeric", year: date.getFullYear() === today.getFullYear() ? undefined : "numeric" }) + " " + time;
    }

    function relative(unix) {
        if (!unix) return "";
        var seconds = unix - serverNow();
        var future = seconds > 0;
        seconds = Math.abs(seconds);
        var text;
        if (seconds < 60) text = "less than a minute";
        else if (seconds < 3600) text = Math.round(seconds / 60) + " min";
        else if (seconds < 86400) text = Math.round(seconds / 3600) + " hr";
        else text = Math.round(seconds / 86400) + (Math.round(seconds / 86400) === 1 ? " day" : " days");
        return future ? "in " + text : text + " ago";
    }

    function duration(ms) {
        if (ms < 1000) return ms + " ms";
        if (ms < 60000) return (ms / 1000).toFixed(1) + " s";
        return Math.floor(ms / 60000) + " min " + Math.round((ms % 60000) / 1000) + " s";
    }

    var REASONS = { schedule: "On schedule", missed: "Catching up on a missed run", startup: "At startup", manual: "Run by hand" };
    var OPTION_LABELS = {
        logs: ["Keep log files for", "days"],
        backup: ["Keep the newest", "backups"]
    };

    function statusOf(task) {
        if (task.running) return { cls: "ts-running", text: "Running" };
        if (!task.enabled) return { cls: "ts-disabled", text: "Disabled" };
        return { cls: "ts-ready", text: "Ready" };
    }

    function actionText(task) {
        if (task.is_builtin) return "Built into noobWarrior";
        return task.action === "luau" ? "Runs Luau" : "Runs shell commands";
    }

    function selectedTask() {
        for (var i = 0; i < state.tasks.length; i++)
            if (state.tasks[i].id === state.selected) return state.tasks[i];
        return null;
    }

    // ---------------------------------------------------------------- dialogs

    function dialog(options) {
        return new Promise(function (resolve) {
            var backdrop = el("div", "ts-backdrop");
            var box = el("div", "ts-dialog" + (options.wide ? " ts-wide" : ""));
            box.setAttribute("role", "dialog");
            box.setAttribute("aria-modal", "true");
            box.appendChild(el("h3", null, esc(options.title)));
            var body = el("div", "ts-dialog-body");
            if (typeof options.body === "string") body.innerHTML = options.body; else if (options.body) body.appendChild(options.body);
            box.appendChild(body);
            var buttons = el("div", "ts-dialog-buttons");
            var primary = null;
            (options.buttons || [{ label: "OK", value: true, primary: true }]).forEach(function (spec) {
                var button = el("button", spec.danger ? "ts-danger" : "", esc(spec.label));
                button.type = "button";
                button.addEventListener("click", function () {
                    if (spec.check) {
                        Promise.resolve(spec.check()).then(function (ok) { if (ok !== false) finish(spec.value); });
                        return;
                    }
                    finish(spec.value);
                });
                if (spec.primary) primary = button;
                buttons.appendChild(button);
            });
            box.appendChild(buttons);
            backdrop.appendChild(box);
            document.body.appendChild(backdrop);
            var focus = box.querySelector("[autofocus]") || primary || buttons.querySelector("button");
            if (focus) focus.focus();

            function finish(value) {
                backdrop.remove();
                document.removeEventListener("keydown", onKey, true);
                resolve(value);
            }
            function onKey(event) {
                if (event.key === "Escape") { event.preventDefault(); event.stopPropagation(); finish(null); }
            }
            document.addEventListener("keydown", onKey, true);
        });
    }

    function showError(error) {
        return dialog({ title: "That didn't work", body: "<p>" + esc(error && error.message ? error.message : error) + "</p>" });
    }

    // ---------------------------------------------------------------- loading

    function load() {
        return api("/v1/tasks/list").then(function (data) {
            state.tasks = list(data.Tasks);
            if (data.Now) state.serverOffset = data.Now - Math.floor(Date.now() / 1000);
            if (state.selected && !selectedTask()) state.selected = null;
            renderToolbar();
            renderList();
            return loadDetail();
        }, function (error) {
            listBox.innerHTML = '<div class="ts-empty">' + esc(error.message) + "</div>";
        });
    }

    function loadDetail() {
        if (!state.selected) { state.detail = null; renderDetails(); return Promise.resolve(); }
        var id = state.selected;
        return api("/v1/tasks/get?id=" + encodeURIComponent(id)).then(function (task) {
            if (id !== state.selected) return;
            state.detail = task;
            renderDetails();
        }, function () {});
    }

    // ---------------------------------------------------------------- toolbar

    function renderToolbar() {
        var task = selectedTask();
        var buttons = [
            ["create", "Create task", ICON.create, false],
            "|",
            ["run", "Run", ICON.run, !task || task.running],
            ["toggle", task && task.enabled ? "Disable" : "Enable", task && task.enabled ? ICON.disable : ICON.enable, !task],
            ["edit", "Properties", ICON.edit, !task],
            ["delete", "Delete", ICON.trash, !task || task.is_builtin || task.running],
            "|",
            ["refresh", "Refresh", ICON.refresh, false]
        ];
        toolbar.innerHTML = "";
        buttons.forEach(function (item) {
            if (item === "|") { toolbar.appendChild(el("span", "ts-sep")); return; }
            var button = el("button", "ts-tool", item[2] + "<span>" + esc(item[1]) + "</span>");
            button.type = "button";
            button.dataset.cmd = item[0];
            button.disabled = item[3];
            if (item[0] === "delete" && task && task.is_builtin) button.title = "Built-in tasks can be turned off, but not deleted.";
            toolbar.appendChild(button);
        });
        toolbar.appendChild(el("span", "ts-grow"));
        toolbar.appendChild(el("span", "ts-updated", "Updated " + new Date().toLocaleTimeString(undefined, { hour: "numeric", minute: "2-digit", second: "2-digit" })));
    }

    toolbar.addEventListener("click", function (event) {
        var button = event.target.closest("[data-cmd]");
        if (!button || button.disabled) return;
        var task = selectedTask();
        switch (button.dataset.cmd) {
        case "create": editTask(null); break;
        case "run": runTask(task); break;
        case "toggle": toggleTask(task); break;
        case "edit": editTask(task); break;
        case "delete": deleteTask(task); break;
        case "refresh": load(); break;
        }
    });

    // ---------------------------------------------------------------- the list

    function renderList() {
        if (!state.tasks.length) {
            listBox.innerHTML = '<div class="ts-empty">There are no tasks.</div>';
            return;
        }
        var table = el("table", "ts-table");
        table.innerHTML = "<thead><tr><th>Name</th><th>Status</th><th>Schedule</th><th>Next run</th><th>Last run</th><th>Last result</th></tr></thead>";
        var body = el("tbody");
        var tasks = state.tasks.slice().sort(function (a, b) {
            if (a.is_builtin !== b.is_builtin) return a.is_builtin ? 1 : -1;
            return a.name.localeCompare(b.name, undefined, { sensitivity: "base", numeric: true });
        });
        tasks.forEach(function (task) {
            var row = el("tr");
            row.dataset.id = task.id;
            row.tabIndex = 0;
            if (task.id === state.selected) row.className = "ts-selected";
            var status = statusOf(task);
            var result = task.last_ok === true ? '<span class="ts-result-ok">Succeeded</span>'
                : task.last_ok === false ? '<span class="ts-result-bad">Failed</span>' : "Hasn't run yet";
            row.innerHTML =
                '<td class="ts-name"><div class="ts-name-line"' + (task.is_builtin ? ' title="Built-in task"' : "") + ">" + (task.is_builtin ? ICON.gear : ICON.clock) +
                "<span>" + esc(task.name) + "</span></div></td>" +
                '<td><span class="ts-status ' + status.cls + '"><span class="ts-dot"></span>' + status.text + "</span></td>" +
                "<td>" + esc(task.trigger_text) + "</td>" +
                '<td title="' + esc(formatTime(task.next_run)) + '">' + (task.enabled && task.next_run ? esc(formatTime(task.next_run)) + ' <span class="ts-sub">(' + esc(relative(task.next_run)) + ")</span>" : "") + "</td>" +
                '<td title="' + esc(formatTime(task.last_run)) + '">' + (task.last_run ? esc(relative(task.last_run)) : "Never") + "</td>" +
                "<td>" + result + "</td>";
            body.appendChild(row);
        });
        table.appendChild(body);
        listBox.innerHTML = "";
        listBox.appendChild(table);
    }

    function select(id) {
        if (state.selected === id) return;
        state.selected = id;
        listBox.querySelectorAll("tbody tr").forEach(function (row) { row.classList.toggle("ts-selected", row.dataset.id === id); });
        renderToolbar();
        state.detail = null;
        renderDetails();
        loadDetail();
    }

    listBox.addEventListener("click", function (event) {
        var row = event.target.closest("tbody tr");
        if (row) select(row.dataset.id);
    });
    listBox.addEventListener("dblclick", function (event) {
        var row = event.target.closest("tbody tr");
        if (row) editTask(selectedTask());
    });
    listBox.addEventListener("keydown", function (event) {
        var rows = Array.prototype.slice.call(listBox.querySelectorAll("tbody tr"));
        var at = rows.findIndex(function (r) { return r.dataset.id === state.selected; });
        if (event.key === "ArrowDown" || event.key === "ArrowUp") {
            var next = rows[Math.max(0, Math.min(rows.length - 1, at + (event.key === "ArrowDown" ? 1 : -1)))];
            if (next) { select(next.dataset.id); next.focus(); }
            event.preventDefault();
        } else if (event.key === "Enter" && selectedTask()) {
            editTask(selectedTask());
        } else if (event.key === "Delete" && selectedTask() && !selectedTask().is_builtin) {
            deleteTask(selectedTask());
        }
    });

    // ---------------------------------------------------------------- details

    function renderDetails() {
        var task = state.detail;
        details.hidden = !state.selected;
        if (!state.selected) return;
        details.innerHTML = "";
        var tabs = el("div", "ts-tabs");
        [["general", "General"], ["history", "History"]].forEach(function (t) {
            var tab = el("button", "ts-tab" + (state.tab === t[0] ? " ts-on" : ""), t[1] + (t[0] === "history" && task ? " (" + list(task.runs).length + ")" : ""));
            tab.type = "button";
            tab.addEventListener("click", function () { state.tab = t[0]; renderDetails(); });
            tabs.appendChild(tab);
        });
        details.appendChild(tabs);
        var pane = el("div", "ts-pane");
        details.appendChild(pane);
        if (!task) { pane.textContent = "Loading..."; return; }

        if (state.tab === "general") {
            var props = el("dl", "ts-props");
            function row(label, value, html) {
                if (value === "" || value == null) return;
                props.appendChild(el("dt", null, esc(label)));
                props.appendChild(el("dd", null, html ? value : esc(value)));
            }
            row("Name", task.name);
            row("Description", task.description);
            row("Schedule", task.trigger_text + (task.enabled ? "" : " (turned off)"));
            row("Next run", task.enabled && task.next_run ? formatTime(task.next_run) + " (" + relative(task.next_run) + ")" : "");
            row("Does", actionText(task));
            if (!task.is_builtin) row("Runs as", task.owner_name ? task.owner_name + ", with their rank" : (task.owner_id ? "An account that no longer exists" : "The host, with no limits"));
            if (task.is_builtin && OPTION_LABELS[task.builtin]) row("Keeps", OPTION_LABELS[task.builtin][0].replace(/^Keep (the )?/, "") + " " + task.option + " " + OPTION_LABELS[task.builtin][1]);
            if (task.created) row("Created", formatTime(task.created));
            pane.appendChild(props);
            if (task.script) {
                var code = el("pre", "ts-code");
                code.style.marginTop = "0.9em";
                code.textContent = task.script;
                pane.appendChild(code);
            }
            return;
        }

        var runs = list(task.runs);
        if (!runs.length) { pane.innerHTML = '<p class="ts-sub">It hasn\'t run yet.</p>'; return; }
        var listEl = el("ul", "ts-runs");
        runs.forEach(function (run, i) {
            var item = el("li");
            var block = el("details");
            if (i === 0) block.open = true;
            block.innerHTML = "<summary>" + (run.ok ? '<span class="ts-result-ok">Succeeded</span>' : '<span class="ts-result-bad">Failed</span>') +
                "<span>" + esc(formatTime(run.started)) + "</span>" +
                '<span class="ts-sub">' + esc(REASONS[run.reason] || run.reason) + "</span>" +
                '<span class="ts-sub">took ' + esc(duration(run.duration_ms || 0)) + "</span></summary>";
            var output = el("pre", "ts-output");
            output.textContent = run.output ? stripAnsi(run.output) : "(It didn't print anything.)";
            block.appendChild(output);
            item.appendChild(block);
            listEl.appendChild(item);
        });
        pane.appendChild(listEl);
    }

    // Console output carries terminal colour codes, which a page can't show.
    function stripAnsi(text) {
        return String(text).replace(/\x1b\[[0-9;]*m/g, "");
    }

    // ---------------------------------------------------------------- actions

    function runTask(task) {
        if (!task) return;
        task.running = true;
        renderList();
        renderToolbar();
        api("/v1/tasks/run", { Id: task.id }).then(function (run) {
            var output = el("pre", "ts-output");
            output.textContent = run.output ? stripAnsi(run.output) : "(It didn't print anything.)";
            var body = el("div");
            body.appendChild(el("p", run.ok ? "ts-result-ok" : "ts-result-bad", run.ok ? "It finished in " + esc(duration(run.duration_ms || 0)) + "." : "It failed after " + esc(duration(run.duration_ms || 0)) + "."));
            body.appendChild(output);
            state.tab = "history";
            return load().then(function () { return dialog({ title: task.name, body: body, wide: true }); });
        }, function (error) { return load().then(function () { return showError(error); }); });
    }

    function payloadFor(task) {
        return {
            id: task.id, name: task.name, description: task.description, enabled: task.enabled,
            trigger: task.trigger, action: task.action, script: task.script, option: task.option
        };
    }

    function toggleTask(task) {
        if (!task) return;
        api("/v1/tasks/get?id=" + encodeURIComponent(task.id)).then(function (full) {
            var payload = payloadFor(full);
            payload.enabled = !full.enabled;
            return api("/v1/tasks/save", payload);
        }).then(load, showError);
    }

    function deleteTask(task) {
        if (!task || task.is_builtin) return;
        dialog({
            title: "Delete task",
            body: "<p>Delete <strong>" + esc(task.name) + "</strong>? Its history goes with it.</p>",
            buttons: [{ label: "Delete", value: true, danger: true, primary: true }, { label: "Cancel", value: null }]
        }).then(function (yes) {
            if (!yes) return;
            api("/v1/tasks/delete", { Id: task.id }).then(function () {
                state.selected = null;
                return load();
            }, showError);
        });
    }

    // The Create Task / Properties dialog.
    function editTask(existing) {
        var load_ = existing ? api("/v1/tasks/get?id=" + encodeURIComponent(existing.id)) : Promise.resolve(null);
        load_.then(function (task) {
            var builtin = task && task.is_builtin;
            var trigger = task ? task.trigger : { kind: "daily", hour: 3, minute: 0, days: [0, 1, 2, 3, 4, 5, 6] };
            var days = new Set(list(trigger.days).length || trigger.kind !== "daily" ? list(trigger.days) : []);
            if (trigger.kind !== "daily" && !days.size) [0, 1, 2, 3, 4, 5, 6].forEach(function (d) { days.add(d); });

            var minutes = trigger.minutes || 60;
            var unit = minutes % 1440 === 0 ? 1440 : minutes % 60 === 0 ? 60 : 1;

            var form = el("div");
            form.innerHTML =
                '<p class="ts-error" role="alert"></p>' +
                (builtin ? '<p class="ts-hint" style="margin:0 0 1em">' + esc(task.description) + "</p>" :
                '<div class="ts-field"><label for="ts-name">Name</label><input id="ts-name" type="text" maxlength="100" autofocus></div>' +
                '<div class="ts-field"><label for="ts-description">Description</label><input id="ts-description" type="text" maxlength="500" placeholder="Optional"></div>') +
                '<div class="ts-field"><label class="cp-check"><input id="ts-enabled" type="checkbox"> Enabled</label></div>' +
                '<div class="ts-field"><span class="ts-label">When</span>' +
                    '<select id="ts-kind" aria-label="When it runs">' +
                        '<option value="daily">On a schedule</option><option value="interval">Over and over</option>' +
                        '<option value="startup">When noobWarrior starts</option><option value="manual">Only when run by hand</option>' +
                    "</select>" +
                    '<div id="ts-daily" style="margin-top:0.6em"><div class="ts-row">At <input id="ts-time" type="time" required>' +
                        '<button type="button" class="ts-linkish" data-days="all">Every day</button><button type="button" class="ts-linkish" data-days="weekdays">Weekdays</button><button type="button" class="ts-linkish" data-days="weekends">Weekends</button></div>' +
                        '<div class="ts-days"></div><p class="ts-hint">Times are the server\'s local time. A run missed while noobWarrior was closed happens shortly after it starts again.</p></div>' +
                    '<div id="ts-interval" style="margin-top:0.6em"><div class="ts-row">Every <input id="ts-every" type="number" min="1" step="1">' +
                        '<select id="ts-unit"><option value="1">minutes</option><option value="60">hours</option><option value="1440">days</option></select></div></div>' +
                "</div>" +
                (builtin ? (OPTION_LABELS[task.builtin] ? '<div class="ts-field"><span class="ts-label">Keep</span><div class="ts-row">' + esc(OPTION_LABELS[task.builtin][0]) +
                    ' <input id="ts-option" type="number" min="1" max="3650" step="1"> ' + esc(OPTION_LABELS[task.builtin][1]) + "</div></div>" : "") :
                '<div class="ts-field"><span class="ts-label">Action</span><select id="ts-action" aria-label="What it runs">' +
                    '<option value="command">Run shell commands</option><option value="luau">Run Luau</option></select>' +
                    '<textarea id="ts-script" spellcheck="false" style="margin-top:0.5em"></textarea>' +
                    '<p class="ts-hint" id="ts-script-hint"></p></div>');

            var $ = function (id) { return form.querySelector("#" + id); };
            if (!builtin) {
                $("ts-name").value = task ? task.name : "";
                $("ts-description").value = task ? (task.description || "") : "";
                $("ts-action").value = task ? task.action : "command";
                $("ts-script").value = task ? (task.script || "") : "";
            } else if ($("ts-option")) {
                $("ts-option").value = task.option || 1;
            }
            $("ts-enabled").checked = task ? !!task.enabled : true;
            $("ts-kind").value = trigger.kind;
            $("ts-time").value = String(trigger.hour == null ? 3 : trigger.hour).padStart(2, "0") + ":" + String(trigger.minute || 0).padStart(2, "0");
            $("ts-every").value = Math.round(minutes / unit);
            $("ts-unit").value = String(unit);

            var dayBox = form.querySelector(".ts-days");
            DAY_NAMES.forEach(function (name, d) {
                var button = el("button", "ts-day" + (days.has(d) ? " ts-on" : ""), name);
                button.type = "button";
                button.addEventListener("click", function () {
                    if (days.has(d)) days.delete(d); else days.add(d);
                    button.classList.toggle("ts-on", days.has(d));
                });
                dayBox.appendChild(button);
            });
            form.querySelectorAll("[data-days]").forEach(function (link) {
                link.addEventListener("click", function () {
                    var pick = { all: [0, 1, 2, 3, 4, 5, 6], weekdays: [1, 2, 3, 4, 5], weekends: [0, 6] }[link.dataset.days];
                    days = new Set(pick);
                    dayBox.querySelectorAll(".ts-day").forEach(function (b, d) { b.classList.toggle("ts-on", days.has(d)); });
                });
            });

            function syncKind() {
                $("ts-daily").hidden = $("ts-kind").value !== "daily";
                $("ts-interval").hidden = $("ts-kind").value !== "interval";
            }
            function syncAction() {
                if (builtin) return;
                var luau = $("ts-action").value === "luau";
                $("ts-script").placeholder = luau ? 'print("Players online:", #emu:GetRunningGameServers())' : "help\n# Lines starting with # are skipped";
                $("ts-script-hint").textContent = luau
                    ? "The whole script runs at once, with the same libraries as the shell's Luau prompt. It's stopped after shell.lua_time_limit seconds, and needs the control_panel.execute rank."
                    : "One shell command per line, run in order as you. Lines starting with # are skipped. If any command fails, the run counts as failed.";
            }
            $("ts-kind").addEventListener("change", syncKind);
            if (!builtin) $("ts-action").addEventListener("change", syncAction);
            syncKind();
            syncAction();
            $("ts-script") && $("ts-script").addEventListener("keydown", function (event) {
                if (event.key === "Tab" && !event.shiftKey) {
                    event.preventDefault();
                    document.execCommand("insertText", false, "    ");
                }
            });

            function collect() {
                var kind = $("ts-kind").value;
                var time = ($("ts-time").value || "03:00").split(":");
                var out = {
                    id: task ? task.id : undefined,
                    enabled: $("ts-enabled").checked,
                    trigger: {
                        kind: kind,
                        minutes: Math.max(1, Math.round(Number($("ts-every").value) || 1)) * Number($("ts-unit").value),
                        hour: Number(time[0]) || 0,
                        minute: Number(time[1]) || 0,
                        days: Array.from(days).sort()
                    }
                };
                if (builtin) {
                    out.action = "builtin";
                    out.name = task.name;
                    out.option = $("ts-option") ? Math.max(1, Math.round(Number($("ts-option").value) || 1)) : task.option;
                } else {
                    out.name = $("ts-name").value.trim();
                    out.description = $("ts-description").value.trim();
                    out.action = $("ts-action").value;
                    out.script = $("ts-script").value;
                }
                return out;
            }

            var error = form.querySelector(".ts-error");
            return dialog({
                title: task ? task.name + " Properties" : "Create Task",
                body: form,
                wide: true,
                buttons: [
                    { label: "Save", value: true, primary: true, check: function () {
                        var payload = collect();
                        if (payload.trigger.kind === "daily" && !payload.trigger.days.length) { error.textContent = "Pick at least one day."; return false; }
                        return api("/v1/tasks/save", payload).then(function (saved) {
                            state.selected = saved.Id;
                            return true;
                        }, function (err) {
                            error.textContent = err.message;
                            return false;
                        });
                    } },
                    { label: "Cancel", value: null }
                ]
            });
        }).then(function (saved) { if (saved) load(); }, showError);
    }

    // ---------------------------------------------------------------- start

    load();
    // Keep the times and statuses current while the page is open.
    setInterval(function () {
        if (document.visibilityState !== "visible" || document.querySelector(".ts-backdrop")) return;
        load();
    }, 10000);
})();
