// noobWarrior - HTTP Server Base
// home-editor.js: customizable 3-column homepage layout editor with drag-and-drop
// rearranging, full-width toggling, and bottom-edge height resizing.
(function () {
    "use strict";

    var homeRoot = document.getElementById("nw-home-root");
    var editorWrap = document.getElementById("nw-home-editor-wrap");
    var editor = document.getElementById("nw-home-editor");
    var openBtn = document.getElementById("nw-open-home-editor");
    if (!homeRoot || !editorWrap || !editor || !openBtn) return;

    var panelListEl = document.getElementById("nw-he-panel-list");
    var addGridEl = document.getElementById("nw-he-add-grid");
    var saveBtn = document.getElementById("nw-he-panels-save");
    var resetBtn = document.getElementById("nw-he-panels-reset");
    var msgEl = document.getElementById("nw-he-panels-msg");
    var closeBtn = document.getElementById("nw-close-home-editor");

    var catalog = [];
    var panels = [];
    try {
        var rawCat = JSON.parse(editor.dataset.catalog || "[]");
        if (Array.isArray(rawCat)) catalog = rawCat;
    } catch (e) { }
    try {
        var rawPanels = JSON.parse(editor.dataset.panels || "[]");
        if (Array.isArray(rawPanels)) panels = rawPanels;
    } catch (e) { }

    panels.forEach(function (p, i) {
        p._key = i;
        if (p.Column !== "left" && p.Column !== "center" && p.Column !== "right") p.Column = "center";
        if (p.Span !== "full") p.Span = "col";
        p.Height = parseInt(p.Height, 10) || 0;
    });
    var nextKey = panels.length;

    var catalogByKind = {};
    catalog.forEach(function (c) { catalogByKind[c.Kind] = c; });

    function setMsg(text, kind) {
        if (!msgEl) return;
        msgEl.textContent = text || "";
        msgEl.classList.remove("nw-pe-err", "nw-pe-ok");
        if (kind === "err") msgEl.classList.add("nw-pe-err");
        if (kind === "ok") msgEl.classList.add("nw-pe-ok");
    }

    function findByKey(key) {
        for (var i = 0; i < panels.length; i++) {
            if (panels[i]._key === key) return { panel: panels[i], index: i };
        }
        return null;
    }

    function applyHeightToDom(key, height) {
        var el = homeRoot.querySelector('.nw-hpanel[data-panel-index="' + key + '"]');
        if (!el) return;
        if (height > 0) {
            el.style.height = height + "px";
            el.classList.add("nw-hpanel-sized");
        } else {
            el.style.height = "";
            el.classList.remove("nw-hpanel-sized");
        }
        var btn = el.querySelector(".nw-edit-auto-h");
        if (btn) btn.textContent = height > 0 ? (height + "px") : "Auto height";
    }

    function syncDomFromPanels() {
        var map = {};
        homeRoot.querySelectorAll(".nw-hpanel[data-panel-index]").forEach(function (el) {
            map[parseInt(el.dataset.panelIndex, 10)] = el;
        });

        var cols = homeRoot.querySelector(".nw-home-cols");
        var leftCol = homeRoot.querySelector(".nw-home-col-left");
        var centerCol = homeRoot.querySelector(".nw-home-col-center");
        var rightCol = homeRoot.querySelector(".nw-home-col-right");
        var fullTop = homeRoot.querySelector('.nw-home-full[data-drop-col="full-top"]');
        var fullBottom = homeRoot.querySelector('.nw-home-full[data-drop-col="full-bottom"]');

        if (!cols) {
            cols = document.createElement("div");
            cols.className = "nw-home-cols";
            homeRoot.appendChild(cols);
        }
        function ensureCol(existing, cls, key) {
            if (existing) return existing;
            var d = document.createElement("div");
            d.className = "nw-home-col " + cls;
            d.dataset.dropCol = key;
            cols.appendChild(d);
            return d;
        }
        leftCol = ensureCol(leftCol, "nw-home-col-left", "left");
        centerCol = ensureCol(centerCol, "nw-home-col-center", "center");
        rightCol = ensureCol(rightCol, "nw-home-col-right", "right");

        var sawCol = false;
        var counts = { left: 0, center: 0, right: 0 };
        panels.forEach(function (p) {
            var el = map[p._key];
            if (!el) return;
            var hidden = p.Visible === 0 || p.Visible === false;
            el.hidden = hidden;
            if (hidden) return;

            var spanBtn = el.querySelector(".nw-edit-span");
            if (spanBtn) spanBtn.textContent = p.Span === "full" ? "1 col" : "Full width";
            el.dataset.panelCol = p.Column;
            el.dataset.panelSpan = p.Span;

            if (p.Span === "full") {
                if (!sawCol) {
                    if (!fullTop) {
                        fullTop = document.createElement("div");
                        fullTop.className = "nw-home-full";
                        fullTop.dataset.dropCol = "full-top";
                        homeRoot.insertBefore(fullTop, cols);
                    }
                    fullTop.appendChild(el);
                } else {
                    if (!fullBottom) {
                        fullBottom = document.createElement("div");
                        fullBottom.className = "nw-home-full";
                        fullBottom.dataset.dropCol = "full-bottom";
                        homeRoot.appendChild(fullBottom);
                    }
                    fullBottom.appendChild(el);
                }
            } else {
                sawCol = true;
                if (p.Column === "left") { leftCol.appendChild(el); counts.left++; }
                else if (p.Column === "right") { rightCol.appendChild(el); counts.right++; }
                else { centerCol.appendChild(el); counts.center++; }
            }
        });

        var isEditing = homeRoot.classList.contains("nw-editing");
        leftCol.hidden = !isEditing && counts.left === 0;
        centerCol.hidden = !isEditing && counts.center === 0;
        rightCol.hidden = !isEditing && counts.right === 0;

        cols.classList.remove("nw-home-cols-2-lc", "nw-home-cols-2-cr", "nw-home-cols-2-lr", "nw-home-cols-1");
        if (!isEditing) {
            var hasL = counts.left > 0;
            var hasC = counts.center > 0;
            var hasR = counts.right > 0;
            var n = (hasL ? 1 : 0) + (hasC ? 1 : 0) + (hasR ? 1 : 0);
            if (n <= 1) cols.classList.add("nw-home-cols-1");
            else if (n === 2) {
                if (hasL && hasC) cols.classList.add("nw-home-cols-2-lc");
                else if (hasC && hasR) cols.classList.add("nw-home-cols-2-cr");
                else cols.classList.add("nw-home-cols-2-lr");
            }
        }
    }

    function setEditorOpen(open) {
        editorWrap.hidden = !open;
        openBtn.setAttribute("aria-expanded", open ? "true" : "false");
        openBtn.textContent = open ? "Done" : "Customize";
        homeRoot.classList.toggle("nw-editing", open);
        homeRoot.querySelectorAll(".nw-hpanel[data-panel-index]").forEach(function (el) {
            el.draggable = !!open;
        });
        syncDomFromPanels();
    }

    openBtn.addEventListener("click", function () { setEditorOpen(editorWrap.hidden); });
    if (closeBtn) closeBtn.addEventListener("click", function () { setEditorOpen(false); });

    // Direct drag-and-drop and height resize
    var draggingKey = null;

    function clearHints() {
        homeRoot.querySelectorAll(".nw-drop-before, .nw-drop-after, .nw-drop-empty").forEach(function (el) {
            el.classList.remove("nw-drop-before", "nw-drop-after", "nw-drop-empty");
        });
    }

    homeRoot.addEventListener("dragstart", function (e) {
        if (!homeRoot.classList.contains("nw-editing")) { e.preventDefault(); return; }
        var el = e.target.closest ? e.target.closest(".nw-hpanel[data-panel-index]") : null;
        if (!el) return;
        draggingKey = parseInt(el.dataset.panelIndex, 10);
        el.classList.add("nw-dragging");
        if (e.dataTransfer) {
            e.dataTransfer.effectAllowed = "move";
            e.dataTransfer.setData("text/plain", String(draggingKey));
        }
    });

    homeRoot.addEventListener("dragend", function () {
        draggingKey = null;
        homeRoot.querySelectorAll(".nw-dragging").forEach(function (el) { el.classList.remove("nw-dragging"); });
        clearHints();
    });

    homeRoot.addEventListener("dragover", function (e) {
        if (draggingKey === null) return;
        var targetPanel = e.target.closest ? e.target.closest(".nw-hpanel[data-panel-index]") : null;
        var targetCol = e.target.closest ? e.target.closest("[data-drop-col]") : null;
        if (!targetPanel && !targetCol) return;
        e.preventDefault();
        clearHints();
        if (targetPanel && parseInt(targetPanel.dataset.panelIndex, 10) !== draggingKey) {
            var rect = targetPanel.getBoundingClientRect();
            targetPanel.classList.add(e.clientY > rect.top + rect.height / 2 ? "nw-drop-after" : "nw-drop-before");
        } else if (targetCol && !targetPanel) {
            targetCol.classList.add("nw-drop-empty");
        }
    });

    homeRoot.addEventListener("drop", function (e) {
        if (draggingKey === null) return;
        e.preventDefault();
        var src = findByKey(draggingKey);
        var targetPanel = e.target.closest ? e.target.closest(".nw-hpanel[data-panel-index]") : null;
        var targetCol = e.target.closest ? e.target.closest("[data-drop-col]") : null;
        clearHints();
        if (!src) return;

        var moved = panels.splice(src.index, 1)[0];
        if (targetPanel && parseInt(targetPanel.dataset.panelIndex, 10) !== draggingKey) {
            var dest = findByKey(parseInt(targetPanel.dataset.panelIndex, 10));
            if (dest) {
                var rect = targetPanel.getBoundingClientRect();
                var after = e.clientY > rect.top + rect.height / 2;
                moved.Column = dest.panel.Column;
                moved.Span = dest.panel.Span;
                panels.splice(after ? dest.index + 1 : dest.index, 0, moved);
            } else {
                panels.push(moved);
            }
        } else if (targetCol) {
            var dc = targetCol.dataset.dropCol;
            if (dc === "left" || dc === "center" || dc === "right") {
                moved.Column = dc;
                moved.Span = "col";
                panels.push(moved);
            } else if (dc === "full-top") {
                moved.Span = "full";
                panels.unshift(moved);
            } else {
                moved.Span = "full";
                panels.push(moved);
            }
        } else {
            panels.splice(src.index, 0, moved);
        }

        syncDomFromPanels();
        renderEditor();
        setMsg("Layout changed. Click Save layout to keep it.");
    });

    homeRoot.addEventListener("click", function (e) {
        if (!homeRoot.classList.contains("nw-editing")) return;
        var el = e.target.closest ? e.target.closest(".nw-hpanel[data-panel-index]") : null;
        if (!el) return;
        var key = parseInt(el.dataset.panelIndex, 10);
        var entry = findByKey(key);
        if (!entry) return;

        if (e.target.closest(".nw-edit-span")) {
            entry.panel.Span = entry.panel.Span === "full" ? "col" : "full";
            syncDomFromPanels();
            renderEditor();
            setMsg("Width changed. Click Save layout to keep it.");
        } else if (e.target.closest(".nw-edit-auto-h")) {
            entry.panel.Height = 0;
            applyHeightToDom(key, 0);
            renderEditor();
            setMsg("Height reset to auto. Click Save layout to keep it.");
        }
    });

    homeRoot.addEventListener("mousedown", function (e) {
        var handle = e.target.closest ? e.target.closest(".nw-hpanel-resize-handle") : null;
        if (!handle || !homeRoot.classList.contains("nw-editing")) return;
        var el = handle.closest(".nw-hpanel[data-panel-index]");
        if (!el) return;
        var key = parseInt(el.dataset.panelIndex, 10);
        var entry = findByKey(key);
        if (!entry) return;

        e.preventDefault();
        e.stopPropagation();
        var startY = e.clientY;
        var startH = Math.round(el.getBoundingClientRect().height);

        function onMove(ev) {
            var nextH = Math.max(100, Math.min(1000, startH + (ev.clientY - startY)));
            entry.panel.Height = nextH;
            applyHeightToDom(key, nextH);
        }
        function onUp() {
            window.removeEventListener("mousemove", onMove);
            window.removeEventListener("mouseup", onUp);
            renderEditor();
            setMsg("Resized panel. Click Save layout to keep it.");
        }
        window.addEventListener("mousemove", onMove);
        window.addEventListener("mouseup", onUp);
    });

    homeRoot.addEventListener("dblclick", function (e) {
        var handle = e.target.closest ? e.target.closest(".nw-hpanel-resize-handle") : null;
        if (!handle || !homeRoot.classList.contains("nw-editing")) return;
        var el = handle.closest(".nw-hpanel[data-panel-index]");
        if (!el) return;
        var key = parseInt(el.dataset.panelIndex, 10);
        var entry = findByKey(key);
        if (!entry) return;
        entry.panel.Height = 0;
        applyHeightToDom(key, 0);
        renderEditor();
        setMsg("Height reset to auto. Click Save layout to keep it.");
    });

    function renderEditor() {
        if (!panelListEl || !addGridEl) return;
        panelListEl.textContent = "";

        panels.forEach(function (panel, idx) {
            var meta = catalogByKind[panel.Kind] || { DefaultTitle: panel.Kind, Multi: false };
            var row = document.createElement("div");
            row.className = "nw-pe-panel-row";

            var top = document.createElement("div");
            top.className = "nw-pe-panel-top";

            var kindTag = document.createElement("span");
            kindTag.className = "nw-pe-panel-kind";
            kindTag.textContent = meta.DefaultTitle;
            top.appendChild(kindTag);

            var titleInput = document.createElement("input");
            titleInput.type = "text";
            titleInput.className = "nw-pe-panel-title";
            titleInput.maxLength = 60;
            titleInput.value = panel.Title || meta.DefaultTitle;
            titleInput.placeholder = meta.DefaultTitle;
            titleInput.setAttribute("aria-label", "Panel title");
            titleInput.addEventListener("input", function () { panel.Title = titleInput.value; });
            top.appendChild(titleInput);

            var colSel = document.createElement("select");
            colSel.className = "nw-pe-panel-col";
            colSel.setAttribute("aria-label", "Placement");
            [
                { v: "left", l: "Left column" },
                { v: "center", l: "Center column" },
                { v: "right", l: "Right column" },
                { v: "full", l: "Full width" }
            ].forEach(function (opt) {
                var o = document.createElement("option");
                o.value = opt.v;
                o.textContent = opt.l;
                if ((panel.Span === "full" && opt.v === "full") || (panel.Span !== "full" && panel.Column === opt.v)) {
                    o.selected = true;
                }
                colSel.appendChild(o);
            });
            colSel.addEventListener("change", function () {
                if (colSel.value === "full") {
                    panel.Span = "full";
                } else {
                    panel.Span = "col";
                    panel.Column = colSel.value;
                }
                syncDomFromPanels();
            });
            top.appendChild(colSel);

            var heightInput = document.createElement("input");
            heightInput.type = "number";
            heightInput.className = "nw-pe-panel-height";
            heightInput.min = 0;
            heightInput.max = 1000;
            heightInput.step = 10;
            heightInput.value = panel.Height > 0 ? panel.Height : "";
            heightInput.placeholder = "Auto px";
            heightInput.title = "Height in pixels (blank or 0 for auto)";
            heightInput.setAttribute("aria-label", "Height in pixels");
            heightInput.addEventListener("change", function () {
                var v = parseInt(heightInput.value, 10) || 0;
                if (v > 0 && v < 100) v = 100;
                if (v > 1000) v = 1000;
                panel.Height = v;
                heightInput.value = v > 0 ? v : "";
                applyHeightToDom(panel._key, v);
            });
            top.appendChild(heightInput);

            var visLabel = document.createElement("label");
            visLabel.className = "cp-check";
            var visCb = document.createElement("input");
            visCb.type = "checkbox";
            visCb.checked = panel.Visible !== 0 && panel.Visible !== false;
            visCb.addEventListener("change", function () {
                panel.Visible = visCb.checked ? 1 : 0;
                syncDomFromPanels();
            });
            visLabel.appendChild(visCb);
            visLabel.appendChild(document.createTextNode("Show"));
            top.appendChild(visLabel);

            var btns = document.createElement("span");
            btns.className = "nw-pe-panel-btns";

            var upBtn = document.createElement("button");
            upBtn.type = "button";
            upBtn.textContent = "Up";
            upBtn.disabled = idx === 0;
            upBtn.addEventListener("click", function () {
                if (idx === 0) return;
                var tmp = panels[idx - 1];
                panels[idx - 1] = panels[idx];
                panels[idx] = tmp;
                syncDomFromPanels();
                renderEditor();
            });
            btns.appendChild(upBtn);

            var downBtn = document.createElement("button");
            downBtn.type = "button";
            downBtn.textContent = "Down";
            downBtn.disabled = idx === panels.length - 1;
            downBtn.addEventListener("click", function () {
                if (idx >= panels.length - 1) return;
                var tmp = panels[idx + 1];
                panels[idx + 1] = panels[idx];
                panels[idx] = tmp;
                syncDomFromPanels();
                renderEditor();
            });
            btns.appendChild(downBtn);

            var remBtn = document.createElement("button");
            remBtn.type = "button";
            remBtn.textContent = "Remove";
            remBtn.addEventListener("click", function () {
                panels.splice(idx, 1);
                syncDomFromPanels();
                renderEditor();
            });
            btns.appendChild(remBtn);

            top.appendChild(btns);
            row.appendChild(top);

            if (panel.Kind === "text") {
                var ta = document.createElement("textarea");
                ta.className = "nw-pe-panel-content";
                ta.maxLength = 4000;
                ta.placeholder = "Write notes or links for this panel...";
                ta.value = panel.Content || "";
                ta.addEventListener("input", function () { panel.Content = ta.value; });
                row.appendChild(ta);
            }

            panelListEl.appendChild(row);
        });

        var used = {};
        var textCount = 0;
        panels.forEach(function (p) {
            used[p.Kind] = true;
            if (p.Kind === "text") textCount++;
        });

        addGridEl.textContent = "";
        catalog.forEach(function (c) {
            var alreadyAdded = !c.Multi && used[c.Kind];
            var maxed = (c.Kind === "text" && textCount >= 8) || panels.length >= 20;
            var card = document.createElement("div");
            card.className = "nw-pe-add-card";

            var info = document.createElement("div");
            info.className = "nw-pe-add-info";
            var title = document.createElement("span");
            title.className = "nw-pe-add-title";
            title.textContent = c.DefaultTitle;
            var desc = document.createElement("span");
            desc.textContent = c.Description;
            info.appendChild(title);
            info.appendChild(desc);
            card.appendChild(info);

            var addBtn = document.createElement("button");
            addBtn.type = "button";
            addBtn.textContent = alreadyAdded ? "Added" : "Add";
            addBtn.disabled = alreadyAdded || maxed;
            addBtn.addEventListener("click", function () {
                panels.push({
                    _key: nextKey++,
                    Kind: c.Kind,
                    Title: c.DefaultTitle,
                    Content: "",
                    Column: c.DefaultColumn || "right",
                    Span: "col",
                    Height: 0,
                    Visible: 1
                });
                renderEditor();
            });
            card.appendChild(addBtn);
            addGridEl.appendChild(card);
        });
    }

    renderEditor();

    if (saveBtn) {
        saveBtn.addEventListener("click", function () {
            saveBtn.disabled = true;
            setMsg("Saving layout...");
            var clean = panels.map(function (p) {
                return {
                    Kind: p.Kind,
                    Title: p.Title,
                    Content: p.Content,
                    Column: p.Column,
                    Span: p.Span,
                    Height: p.Height || 0,
                    Visible: p.Visible
                };
            });
            fetch("/v1/home/panels", {
                method: "POST",
                credentials: "same-origin",
                headers: { "Content-Type": "application/json" },
                body: JSON.stringify({ Panels: clean })
            })
                .then(function (r) { return r.json(); })
                .then(function (r) {
                    setMsg(r.Message || (r.Ok ? "Saved." : "Could not save layout."), r.Ok ? "ok" : "err");
                    if (r.Ok) location.reload();
                })
                .catch(function () {
                    setMsg("Could not reach the server.", "err");
                })
                .finally(function () {
                    saveBtn.disabled = false;
                });
        });
    }

    if (resetBtn) {
        resetBtn.addEventListener("click", function () {
            if (!confirm("Restore the default homepage layout?")) return;
            resetBtn.disabled = true;
            setMsg("Restoring default layout...");
            fetch("/v1/home/panels", {
                method: "POST",
                credentials: "same-origin",
                headers: { "Content-Type": "application/json" },
                body: JSON.stringify({ Reset: true })
            })
                .then(function (r) { return r.json(); })
                .then(function (r) {
                    setMsg(r.Message || "Restored.", r.Ok ? "ok" : "err");
                    if (r.Ok) location.reload();
                })
                .catch(function () {
                    setMsg("Could not reach the server.", "err");
                })
                .finally(function () {
                    resetBtn.disabled = false;
                });
        });
    }
})();
