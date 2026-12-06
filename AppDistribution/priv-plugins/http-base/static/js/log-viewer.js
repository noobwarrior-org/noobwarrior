// ////////////////////////////////////////////////////////////////////////////////
// noobWarrior
// Plugin: HTTP Server Base
// File: log-viewer.js
// Description: The control panel's log viewer: paging back through a log file and following new lines.
// Started by: Hattozo
// Started on: 12/5/2026
// ////////////////////////////////////////////////////////////////////////////////
(function () {
    "use strict";

    var view = document.getElementById("log-view");
    if (!view) return;

    var file = view.dataset.file;
    var CHUNK = 262144;
    var PROBLEM = /\b(error|errors|fail|failed|failure|fatal|exception|warn|warning|refused|denied|crash(ed)?)\b/i;
    var filter = document.getElementById("log-filter");
    var problems = document.getElementById("log-problems");
    var follow = document.getElementById("log-follow");
    var earlier = document.getElementById("log-earlier");
    var status = document.getElementById("log-status");
    var encoder = new TextEncoder();
    var start = 0, end = 0, size = 0;

    function bytes(text) { return encoder.encode(text).length; }

    function human(n) {
        if (n < 1024) return n + " B";
        if (n < 1048576) return (n / 1024).toFixed(1) + " KB";
        return (n / 1048576).toFixed(1) + " MB";
    }

    function applyFilter(line) {
        var q = filter.value.toLowerCase();
        line.hidden = (q !== "" && line.textContent.toLowerCase().indexOf(q) < 0)
            || (problems.checked && !line.classList.contains("cp-log-problem"));
    }

    function makeLine(text) {
        var line = document.createElement("div");
        line.className = "cp-log-line";
        var m = /^(\S+) (\[[^\]]+\]) ?(.*)$/.exec(text);
        if (m) {
            var time = document.createElement("span");
            time.className = "cp-log-time";
            time.textContent = m[1] + " ";
            var cat = document.createElement("span");
            cat.className = "cp-log-cat";
            cat.textContent = m[2] + " ";
            line.append(time, cat, m[3]);
        } else {
            line.textContent = text;
        }
        if (PROBLEM.test(text)) line.classList.add("cp-log-problem");
        applyFilter(line);
        return line;
    }

    function linesOf(text) {
        var fragment = document.createDocumentFragment();
        text.split("\n").forEach(function (t) {
            if (t !== "") fragment.appendChild(makeLine(t.replace(/\r$/, "")));
        });
        return fragment;
    }

    // Only whole lines are shown, so a line still being written is picked up on the next read.
    function wholeLines(text) {
        var last = text.lastIndexOf("\n");
        return last < 0 ? "" : text.slice(0, last + 1);
    }

    function read(offset, length) {
        return fetch("/v1/logs/read?file=" + encodeURIComponent(file) + "&offset=" + offset + "&length=" + length, { cache: "no-store" })
            .then(function (r) { return r.json(); });
    }

    function updateStatus() {
        status.textContent = "Showing " + human(end - start) + " of " + human(size);
        earlier.hidden = start === 0;
    }

    function nearBottom() {
        return view.scrollHeight - view.scrollTop - view.clientHeight < 40;
    }

    read(-CHUNK, CHUNK).then(function (r) {
        if (r.Error) { status.textContent = r.Error; return; }
        var text = r.Data;
        start = r.Start;
        size = r.Size;
        if (start > 0) {
            var nl = text.indexOf("\n");
            start += bytes(text.slice(0, nl + 1));
            text = text.slice(nl + 1);
        }
        text = wholeLines(text);
        end = start + bytes(text);
        view.appendChild(linesOf(text));
        view.scrollTop = view.scrollHeight;
        updateStatus();
    });

    earlier.addEventListener("click", function () {
        var from = Math.max(0, start - CHUNK);
        earlier.disabled = true;
        read(from, start - from).then(function (r) {
            var text = r.Data;
            var newStart = r.Start;
            if (newStart > 0) {
                var nl = text.indexOf("\n");
                newStart += bytes(text.slice(0, nl + 1));
                text = text.slice(nl + 1);
            }
            var before = view.scrollHeight;
            view.insertBefore(linesOf(text), view.firstChild);
            view.scrollTop += view.scrollHeight - before;
            start = newStart;
            earlier.disabled = false;
            updateStatus();
        });
    });

    filter.addEventListener("input", function () { view.querySelectorAll(".cp-log-line").forEach(applyFilter); });
    problems.addEventListener("change", function () { view.querySelectorAll(".cp-log-line").forEach(applyFilter); });

    if (follow) {
        setInterval(function () {
            if (!follow.checked || document.hidden) return;
            read(end, 1048576).then(function (r) {
                if (r.Error) return;
                size = r.Size;
                var text = wholeLines(r.Data);
                if (text !== "") {
                    var stick = nearBottom();
                    view.appendChild(linesOf(text));
                    end += bytes(text);
                    if (stick) view.scrollTop = view.scrollHeight;
                }
                updateStatus();
            });
        }, 2000);
    }
})();
