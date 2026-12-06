// ////////////////////////////////////////////////////////////////////////////////
// noobWarrior
// Plugin: HTTP Server Base
// File: css-editor.js
// Description: The custom CSS editor: live preview, saving without leaving the page, and inserting images.
// Started by: Hattozo
// Started on: 12/5/2026
// ////////////////////////////////////////////////////////////////////////////////
(function () {
    "use strict";

    var form = document.getElementById("css-form");
    var editor = document.getElementById("css-editor");
    var frame = document.getElementById("css-preview");
    var pagePicker = document.getElementById("css-preview-page");
    var status = document.getElementById("css-status");
    var message = document.getElementById("css-message");
    var save = document.getElementById("css-save");
    if (!form || !editor || !frame) return;

    var images = {};
    try { images = JSON.parse(document.getElementById("css-images").dataset.images) || {}; } catch (e) { }
    var saved = editor.value;

    function expand(css) {
        return css.replace(/%%([A-Za-z0-9-]+)%%/g, function (whole, name) {
            return images[name.toLowerCase()] || whole;
        });
    }

    // The preview turns off the saved custom CSS and shows the draft in its place.
    function preview() {
        var doc = frame.contentDocument;
        if (!doc || !doc.head) return;
        var link = doc.getElementById("nw-custom-css");
        if (link) link.disabled = true;
        var style = doc.getElementById("nw-css-draft");
        if (!style) {
            style = doc.createElement("style");
            style.id = "nw-css-draft";
            doc.head.appendChild(style);
        }
        style.textContent = expand(editor.value);
    }

    function updateStatus() {
        var dirty = editor.value !== saved;
        status.textContent = dirty ? "Unsaved changes" : "Saved";
        return dirty;
    }

    var timer;
    editor.addEventListener("input", function () {
        updateStatus();
        clearTimeout(timer);
        timer = setTimeout(preview, 150);
    });
    frame.addEventListener("load", preview);
    pagePicker.addEventListener("change", function () { frame.src = pagePicker.value; });

    editor.addEventListener("keydown", function (e) {
        if (e.key !== "Tab" || e.ctrlKey || e.altKey || e.metaKey) return;
        e.preventDefault();
        var start = editor.selectionStart, end = editor.selectionEnd;
        editor.setRangeText("    ", start, end, "end");
        editor.dispatchEvent(new Event("input"));
    });

    document.querySelectorAll(".cp-css-insert").forEach(function (button) {
        button.addEventListener("click", function () {
            editor.focus();
            editor.setRangeText("url(%%" + button.dataset.name + "%%)", editor.selectionStart, editor.selectionEnd, "end");
            editor.dispatchEvent(new Event("input"));
        });
    });

    form.addEventListener("submit", function (e) {
        e.preventDefault();
        var body = new URLSearchParams(new FormData(form));
        body.set("ajax", "1");
        save.disabled = true;
        message.textContent = "Saving...";
        message.classList.remove("cp-css-error");
        var sent = editor.value;
        fetch(form.action, { method: "POST", body: body })
            .then(function (r) { return r.json(); })
            .then(function (r) {
                message.textContent = r.Message || (r.Ok ? "Saved." : "Something went wrong.");
                message.classList.toggle("cp-css-error", !r.Ok);
                if (r.Ok) saved = sent;
                updateStatus();
            })
            .catch(function () {
                message.textContent = "Couldn't reach the server, so nothing was saved.";
                message.classList.add("cp-css-error");
            })
            .finally(function () { save.disabled = false; });
    });

    window.addEventListener("beforeunload", function (e) {
        if (editor.value !== saved) { e.preventDefault(); e.returnValue = ""; }
    });

    updateStatus();
})();
