// noobWarrior - HTTP Server Base
// profile-editor.js: light-DOM controller for the Shadow DOM profile page.
// Handles declarative shadow DOM fallback, visitor plain-style toggle, the
// owner's Panels / Custom CSS / Bio editor, and live drag-and-drop + resize
// of cards inside the shadow root while editing.
(function () {
    "use strict";

    var host = document.getElementById("profile-host");
    if (!host) return;

    if (!host.shadowRoot) {
        var tpl = host.querySelector("template[shadowrootmode]");
        if (tpl) {
            var root = host.attachShadow({ mode: "open" });
            root.appendChild(tpl.content.cloneNode(true));
            tpl.remove();
        }
    }

    var shadow = host.shadowRoot;
    var profileRoot = shadow ? shadow.querySelector(".nw-profile") : null;
    var customStyleEl = shadow ? shadow.getElementById("nw-profile-custom-css") : null;
    var savedCss = customStyleEl ? customStyleEl.textContent : "";

    // Visitor toggle for custom profile CSS.
    var toggleCssBtn = document.getElementById("nw-toggle-profile-css");
    if (toggleCssBtn && customStyleEl) {
        var cssDisabled = host.dataset.cssMuted === "1";
        function syncToggleLabel() {
            toggleCssBtn.textContent = cssDisabled ? "Show custom style" : "Plain view";
            toggleCssBtn.setAttribute("aria-pressed", cssDisabled ? "true" : "false");
        }
        syncToggleLabel();
        toggleCssBtn.addEventListener("click", function () {
            cssDisabled = !cssDisabled;
            customStyleEl.disabled = cssDisabled;
            if (cssDisabled) {
                customStyleEl.textContent = "";
            } else {
                var cssInput = document.getElementById("nw-pe-css");
                customStyleEl.textContent = cssInput ? cssInput.value : savedCss;
            }
            syncToggleLabel();
        });
    }

    var editorWrap = document.getElementById("nw-profile-editor-wrap");
    var editor = document.getElementById("nw-profile-editor");
    var openBtn = document.getElementById("nw-open-profile-editor");
    if (!editorWrap || !editor || !openBtn) return;

    function setEditorOpen(open) {
        editorWrap.hidden = !open;
        openBtn.setAttribute("aria-expanded", open ? "true" : "false");
        openBtn.textContent = open ? "Close editor" : "Customize profile";
        if (profileRoot) {
            profileRoot.classList.toggle("nw-editing", open);
        }
        syncDraggable(open);
    }

    openBtn.addEventListener("click", function () {
        setEditorOpen(editorWrap.hidden);
    });

    var closeBtn = document.getElementById("nw-close-profile-editor");
    if (closeBtn) {
        closeBtn.addEventListener("click", function () { setEditorOpen(false); });
    }

    // Tabs
    var tabs = editor.querySelectorAll(".nw-pe-tab");
    var panes = editor.querySelectorAll(".nw-pe-pane");
    function activateTab(name) {
        tabs.forEach(function (t) {
            t.setAttribute("aria-selected", t.dataset.tab === name ? "true" : "false");
        });
        panes.forEach(function (p) {
            p.hidden = p.dataset.pane !== name;
        });
    }
    tabs.forEach(function (t) {
        t.addEventListener("click", function () { activateTab(t.dataset.tab); });
    });

    function setMsg(el, text, kind) {
        if (!el) return;
        el.textContent = text || "";
        el.classList.remove("nw-pe-err", "nw-pe-ok");
        if (kind === "err") el.classList.add("nw-pe-err");
        if (kind === "ok") el.classList.add("nw-pe-ok");
    }

    // --- Bio tab ---
    var bioForm = document.getElementById("nw-pe-bio-form");
    var bioInput = document.getElementById("nw-pe-bio");
    var bioMsg = document.getElementById("nw-pe-bio-msg");
    if (bioForm && bioInput) {
        bioForm.addEventListener("submit", function (e) {
            e.preventDefault();
            var body = new URLSearchParams(new FormData(bioForm));
            body.set("ajax", "1");
            setMsg(bioMsg, "Saving...");
            fetch(bioForm.action, { method: "POST", credentials: "same-origin", body: body })
                .then(function (r) { return r.json(); })
                .then(function (r) {
                    setMsg(bioMsg, r.Message || (r.Ok ? "Saved." : "Could not save bio."), r.Ok ? "ok" : "err");
                    if (r.Ok && shadow) {
                        var text = r.Bio || "";
                        var fillLines = function (el, str) {
                            el.textContent = "";
                            str.split("\n").forEach(function (line, idx) {
                                if (idx > 0) el.appendChild(document.createElement("br"));
                                el.appendChild(document.createTextNode(line));
                            });
                        };
                        var aboutBody = shadow.querySelector('[data-panel-kind="about"] .nw-panel-body');
                        if (aboutBody) {
                            aboutBody.textContent = "";
                            var p = document.createElement("p");
                            if (text.length > 0) {
                                p.className = "nw-bio-text";
                                fillLines(p, text);
                            } else {
                                p.className = "nw-empty";
                                p.textContent = "This user hasn't set a bio yet.";
                            }
                            aboutBody.appendChild(p);
                        } else {
                            var center = shadow.querySelector(".nw-identity-center");
                            if (center) {
                                var inline = center.querySelector(".nw-identity-bio");
                                if (text.length > 0) {
                                    if (!inline) {
                                        inline = document.createElement("p");
                                        inline.className = "nw-identity-bio";
                                        center.appendChild(inline);
                                    }
                                    fillLines(inline, text);
                                } else if (inline) {
                                    inline.remove();
                                }
                            }
                        }
                    }
                })
                .catch(function () {
                    setMsg(bioMsg, "Could not reach the server.", "err");
                });
        });
    }

    // --- Panels state + direct drag & resize ---
    var panelListEl = document.getElementById("nw-pe-panel-list");
    var addGridEl = document.getElementById("nw-pe-add-grid");
    var savePanelsBtn = document.getElementById("nw-pe-panels-save");
    var resetPanelsBtn = document.getElementById("nw-pe-panels-reset");
    var panelsMsg = document.getElementById("nw-pe-panels-msg");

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

    // Stable client key so live shadow DOM nodes stay paired with panel entries across reorders.
    panels.forEach(function (p, i) {
        p._key = i;
        if (p.Column === "side") p.Column = "left";
        if (p.Column === "main") p.Column = "right";
        if (p.Span !== "full") p.Span = "col";
        p.Height = parseInt(p.Height, 10) || 0;
    });
    var nextKey = panels.length;

    var catalogByKind = {};
    catalog.forEach(function (c) { catalogByKind[c.Kind] = c; });

    function findPanelByKey(key) {
        for (var i = 0; i < panels.length; i++) {
            if (panels[i]._key === key) return { panel: panels[i], index: i };
        }
        return null;
    }

    function applyPanelHeightToDom(key, height) {
        if (!shadow) return;
        var el = shadow.querySelector('.nw-panel[data-panel-index="' + key + '"]');
        if (!el) return;
        if (height > 0) {
            el.style.height = height + "px";
            el.classList.add("nw-panel-sized");
        } else {
            el.style.height = "";
            el.classList.remove("nw-panel-sized");
        }
        var btn = el.querySelector(".nw-edit-auto-h");
        if (btn) btn.textContent = height > 0 ? (height + "px") : "Auto height";
    }

    function syncShadowOrderFromPanels() {
        if (!profileRoot) return;
        var map = {};
        profileRoot.querySelectorAll(".nw-panel[data-panel-index]").forEach(function (el) {
            map[parseInt(el.dataset.panelIndex, 10)] = el;
        });

        var cols = profileRoot.querySelector(".nw-profile-columns");
        var leftCol = profileRoot.querySelector(".nw-profile-col-left");
        var rightCol = profileRoot.querySelector(".nw-profile-col-right");
        var fullTop = profileRoot.querySelector('.nw-profile-full[data-drop-col="full-top"]');
        var fullBottom = profileRoot.querySelector('.nw-profile-full[data-drop-col="full-bottom"]');

        if (!cols) {
            cols = document.createElement("div");
            cols.className = "nw-profile-columns";
            profileRoot.appendChild(cols);
        }
        if (!leftCol) {
            leftCol = document.createElement("div");
            leftCol.className = "nw-profile-col nw-profile-col-left";
            leftCol.dataset.dropCol = "left";
            cols.appendChild(leftCol);
        }
        if (!rightCol) {
            rightCol = document.createElement("div");
            rightCol.className = "nw-profile-col nw-profile-col-right";
            rightCol.dataset.dropCol = "right";
            cols.appendChild(rightCol);
        }

        var sawCol = false;
        var leftCount = 0;
        var rightCount = 0;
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
                        fullTop.className = "nw-profile-full";
                        fullTop.dataset.dropCol = "full-top";
                        profileRoot.insertBefore(fullTop, cols);
                    }
                    fullTop.appendChild(el);
                } else {
                    if (!fullBottom) {
                        fullBottom = document.createElement("div");
                        fullBottom.className = "nw-profile-full";
                        fullBottom.dataset.dropCol = "full-bottom";
                        profileRoot.appendChild(fullBottom);
                    }
                    fullBottom.appendChild(el);
                }
            } else {
                sawCol = true;
                if (p.Column === "left") {
                    leftCol.appendChild(el);
                    leftCount++;
                } else {
                    rightCol.appendChild(el);
                    rightCount++;
                }
            }
        });

        var isEditing = profileRoot.classList.contains("nw-editing");
        cols.classList.toggle("nw-profile-columns-single", !isEditing && (leftCount === 0 || rightCount === 0));
    }

    function syncDraggable(enabled) {
        if (!profileRoot) return;
        profileRoot.querySelectorAll(".nw-panel[data-panel-index]").forEach(function (el) {
            el.draggable = !!enabled;
        });
        syncShadowOrderFromPanels();
    }

    // Wire direct drag-and-drop and bottom-edge height resizing inside the Shadow DOM.
    if (profileRoot) {
        var draggingKey = null;

        function clearDropHints() {
            profileRoot.querySelectorAll(".nw-drop-before, .nw-drop-after, .nw-drop-empty").forEach(function (el) {
                el.classList.remove("nw-drop-before", "nw-drop-after", "nw-drop-empty");
            });
        }

        profileRoot.addEventListener("dragstart", function (e) {
            if (!profileRoot.classList.contains("nw-editing")) { e.preventDefault(); return; }
            var panelEl = e.target.closest ? e.target.closest(".nw-panel[data-panel-index]") : null;
            if (!panelEl) return;
            draggingKey = parseInt(panelEl.dataset.panelIndex, 10);
            panelEl.classList.add("nw-dragging");
            if (e.dataTransfer) {
                e.dataTransfer.effectAllowed = "move";
                e.dataTransfer.setData("text/plain", String(draggingKey));
            }
        });

        profileRoot.addEventListener("dragend", function () {
            draggingKey = null;
            profileRoot.querySelectorAll(".nw-dragging").forEach(function (el) { el.classList.remove("nw-dragging"); });
            clearDropHints();
        });

        profileRoot.addEventListener("dragover", function (e) {
            if (draggingKey === null) return;
            var targetPanel = e.target.closest ? e.target.closest(".nw-panel[data-panel-index]") : null;
            var targetCol = e.target.closest ? e.target.closest("[data-drop-col]") : null;
            if (!targetPanel && !targetCol) return;
            e.preventDefault();
            clearDropHints();
            if (targetPanel && parseInt(targetPanel.dataset.panelIndex, 10) !== draggingKey) {
                var rect = targetPanel.getBoundingClientRect();
                var after = e.clientY > rect.top + rect.height / 2;
                targetPanel.classList.add(after ? "nw-drop-after" : "nw-drop-before");
            } else if (targetCol && !targetPanel) {
                targetCol.classList.add("nw-drop-empty");
            }
        });

        profileRoot.addEventListener("drop", function (e) {
            if (draggingKey === null) return;
            e.preventDefault();
            var src = findPanelByKey(draggingKey);
            var targetPanel = e.target.closest ? e.target.closest(".nw-panel[data-panel-index]") : null;
            var targetCol = e.target.closest ? e.target.closest("[data-drop-col]") : null;
            clearDropHints();
            if (!src) return;

            var moved = panels.splice(src.index, 1)[0];
            if (targetPanel && parseInt(targetPanel.dataset.panelIndex, 10) !== draggingKey) {
                var destKey = parseInt(targetPanel.dataset.panelIndex, 10);
                var dest = findPanelByKey(destKey);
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
                if (dc === "left" || dc === "right") {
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

            syncShadowOrderFromPanels();
            renderPanelsEditor();
            setMsg(panelsMsg, "Layout changed. Click Save panels to keep it.");
        });

        // Click controls on the per-card edit bar (Full width toggle & Auto height reset)
        profileRoot.addEventListener("click", function (e) {
            if (!profileRoot.classList.contains("nw-editing")) return;
            var panelEl = e.target.closest ? e.target.closest(".nw-panel[data-panel-index]") : null;
            if (!panelEl) return;
            var key = parseInt(panelEl.dataset.panelIndex, 10);
            var entry = findPanelByKey(key);
            if (!entry) return;

            if (e.target.closest(".nw-edit-span")) {
                entry.panel.Span = entry.panel.Span === "full" ? "col" : "full";
                syncShadowOrderFromPanels();
                renderPanelsEditor();
                setMsg(panelsMsg, "Width changed. Click Save panels to keep it.");
            } else if (e.target.closest(".nw-edit-auto-h")) {
                entry.panel.Height = 0;
                applyPanelHeightToDom(key, 0);
                renderPanelsEditor();
                setMsg(panelsMsg, "Height reset to auto. Click Save panels to keep it.");
            }
        });

        // Bottom-edge drag resize for panel height
        profileRoot.addEventListener("mousedown", function (e) {
            var handle = e.target.closest ? e.target.closest(".nw-panel-resize-handle") : null;
            if (!handle || !profileRoot.classList.contains("nw-editing")) return;
            var panelEl = handle.closest(".nw-panel[data-panel-index]");
            if (!panelEl) return;
            var key = parseInt(panelEl.dataset.panelIndex, 10);
            var entry = findPanelByKey(key);
            if (!entry) return;

            e.preventDefault();
            e.stopPropagation();
            var startY = e.clientY;
            var startH = Math.round(panelEl.getBoundingClientRect().height);

            function onMove(ev) {
                var nextH = Math.max(100, Math.min(1000, startH + (ev.clientY - startY)));
                entry.panel.Height = nextH;
                applyPanelHeightToDom(key, nextH);
            }
            function onUp() {
                window.removeEventListener("mousemove", onMove);
                window.removeEventListener("mouseup", onUp);
                renderPanelsEditor();
                setMsg(panelsMsg, "Resized card. Click Save panels to keep it.");
            }
            window.addEventListener("mousemove", onMove);
            window.addEventListener("mouseup", onUp);
        });

        profileRoot.addEventListener("dblclick", function (e) {
            var handle = e.target.closest ? e.target.closest(".nw-panel-resize-handle") : null;
            if (!handle || !profileRoot.classList.contains("nw-editing")) return;
            var panelEl = handle.closest(".nw-panel[data-panel-index]");
            if (!panelEl) return;
            var key = parseInt(panelEl.dataset.panelIndex, 10);
            var entry = findPanelByKey(key);
            if (!entry) return;
            entry.panel.Height = 0;
            applyPanelHeightToDom(key, 0);
            renderPanelsEditor();
            setMsg(panelsMsg, "Height reset to auto. Click Save panels to keep it.");
        });
    }

    function renderPanelsEditor() {
        if (!panelListEl || !addGridEl) return;
        panelListEl.textContent = "";

        panels.forEach(function (panel, idx) {
            var meta = catalogByKind[panel.Kind] || { DefaultTitle: panel.Kind, Multi: false, Required: false };
            var row = document.createElement("div");
            row.className = "nw-pe-panel-row";

            var top = document.createElement("div");
            top.className = "nw-pe-panel-top";

            var kindTag = document.createElement("span");
            kindTag.className = "nw-pe-panel-kind";
            kindTag.textContent = meta.DefaultTitle;
            top.appendChild(kindTag);

            if (!meta.Required) {
                var titleInput = document.createElement("input");
                titleInput.type = "text";
                titleInput.className = "nw-pe-panel-title";
                titleInput.maxLength = 60;
                titleInput.value = panel.Title || meta.DefaultTitle;
                titleInput.placeholder = meta.DefaultTitle;
                titleInput.setAttribute("aria-label", "Panel title");
                titleInput.addEventListener("input", function () {
                    panel.Title = titleInput.value;
                });
                top.appendChild(titleInput);
            }

            var colSel = document.createElement("select");
            colSel.className = "nw-pe-panel-col";
            colSel.setAttribute("aria-label", "Placement");
            [
                { v: "left", l: "Left column" },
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
                syncShadowOrderFromPanels();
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
                applyPanelHeightToDom(panel._key, v);
            });
            top.appendChild(heightInput);

            if (!meta.Required) {
                var visLabel = document.createElement("label");
                visLabel.className = "cp-check";
                var visCb = document.createElement("input");
                visCb.type = "checkbox";
                visCb.checked = panel.Visible !== 0 && panel.Visible !== false;
                visCb.addEventListener("change", function () {
                    panel.Visible = visCb.checked ? 1 : 0;
                    syncShadowOrderFromPanels();
                });
                visLabel.appendChild(visCb);
                visLabel.appendChild(document.createTextNode("Show"));
                top.appendChild(visLabel);
            }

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
                syncShadowOrderFromPanels();
                renderPanelsEditor();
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
                syncShadowOrderFromPanels();
                renderPanelsEditor();
            });
            btns.appendChild(downBtn);

            if (!meta.Required) {
                var remBtn = document.createElement("button");
                remBtn.type = "button";
                remBtn.textContent = "Remove";
                remBtn.addEventListener("click", function () {
                    panels.splice(idx, 1);
                    syncShadowOrderFromPanels();
                    renderPanelsEditor();
                });
                btns.appendChild(remBtn);
            }

            top.appendChild(btns);
            row.appendChild(top);

            if (panel.Kind === "text") {
                var ta = document.createElement("textarea");
                ta.className = "nw-pe-panel-content";
                ta.maxLength = 4000;
                ta.placeholder = "Write the text for this panel...";
                ta.value = panel.Content || "";
                ta.addEventListener("input", function () {
                    panel.Content = ta.value;
                });
                row.appendChild(ta);
            }

            panelListEl.appendChild(row);
        });

        // Add-panel catalog
        var used = {};
        var textCount = 0;
        panels.forEach(function (p) {
            used[p.Kind] = true;
            if (p.Kind === "text") textCount++;
        });

        addGridEl.textContent = "";
        catalog.forEach(function (c) {
            if (c.Required) return;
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
                renderPanelsEditor();
            });
            card.appendChild(addBtn);
            addGridEl.appendChild(card);
        });
    }

    renderPanelsEditor();

    if (savePanelsBtn) {
        savePanelsBtn.addEventListener("click", function () {
            savePanelsBtn.disabled = true;
            setMsg(panelsMsg, "Saving panels...");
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
            fetch("/v1/profile/panels", {
                method: "POST",
                credentials: "same-origin",
                headers: { "Content-Type": "application/json" },
                body: JSON.stringify({ Panels: clean })
            })
                .then(function (r) { return r.json(); })
                .then(function (r) {
                    setMsg(panelsMsg, r.Message || (r.Ok ? "Saved." : "Could not save panels."), r.Ok ? "ok" : "err");
                    if (r.Ok) {
                        location.reload();
                    }
                })
                .catch(function () {
                    setMsg(panelsMsg, "Could not reach the server.", "err");
                })
                .finally(function () {
                    savePanelsBtn.disabled = false;
                });
        });
    }

    if (resetPanelsBtn) {
        resetPanelsBtn.addEventListener("click", function () {
            if (!confirm("Restore the default profile panels?")) return;
            resetPanelsBtn.disabled = true;
            setMsg(panelsMsg, "Restoring defaults...");
            fetch("/v1/profile/panels", {
                method: "POST",
                credentials: "same-origin",
                headers: { "Content-Type": "application/json" },
                body: JSON.stringify({ Reset: true })
            })
                .then(function (r) { return r.json(); })
                .then(function (r) {
                    setMsg(panelsMsg, r.Message || "Restored.", r.Ok ? "ok" : "err");
                    if (r.Ok) location.reload();
                })
                .catch(function () {
                    setMsg(panelsMsg, "Could not reach the server.", "err");
                })
                .finally(function () {
                    resetPanelsBtn.disabled = false;
                });
        });
    }

    // --- Custom CSS tab ---
    var cssForm = document.getElementById("nw-pe-css-form");
    var cssInput = document.getElementById("nw-pe-css");
    var cssStatus = document.getElementById("nw-pe-css-status");
    var cssMsg = document.getElementById("nw-pe-css-msg");
    var cssSaveBtn = document.getElementById("nw-pe-css-save");
    var cssClearBtn = document.getElementById("nw-pe-css-clear");

    if (cssForm && cssInput) {
        var lastSavedCss = cssInput.value;

        function updateCssDirty() {
            var dirty = cssInput.value !== lastSavedCss;
            if (cssStatus) cssStatus.textContent = dirty ? "Unsaved changes" : "Saved";
            return dirty;
        }

        function applyPreview() {
            if (!customStyleEl) return;
            customStyleEl.disabled = false;
            customStyleEl.textContent = cssInput.value;
        }

        var cssTimer;
        cssInput.addEventListener("input", function () {
            updateCssDirty();
            clearTimeout(cssTimer);
            cssTimer = setTimeout(applyPreview, 150);
        });

        cssInput.addEventListener("keydown", function (e) {
            if (e.key !== "Tab" || e.ctrlKey || e.altKey || e.metaKey) return;
            e.preventDefault();
            var start = cssInput.selectionStart;
            var end = cssInput.selectionEnd;
            cssInput.setRangeText("    ", start, end, "end");
            cssInput.dispatchEvent(new Event("input"));
        });

        if (cssClearBtn) {
            cssClearBtn.addEventListener("click", function () {
                cssInput.value = "";
                applyPreview();
                updateCssDirty();
                setMsg(cssMsg, "Cleared in preview. Click Save CSS to save.");
            });
        }

        cssForm.addEventListener("submit", function (e) {
            e.preventDefault();
            var body = new URLSearchParams(new FormData(cssForm));
            body.set("ajax", "1");
            if (cssSaveBtn) cssSaveBtn.disabled = true;
            setMsg(cssMsg, "Saving...");
            var sent = cssInput.value;
            fetch(cssForm.action, { method: "POST", credentials: "same-origin", body: body })
                .then(function (r) { return r.json(); })
                .then(function (r) {
                    setMsg(cssMsg, r.Message || (r.Ok ? "Saved." : "Something went wrong."), r.Ok ? "ok" : "err");
                    if (r.Ok) {
                        lastSavedCss = sent;
                        savedCss = sent;
                        applyPreview();
                    }
                    updateCssDirty();
                })
                .catch(function () {
                    setMsg(cssMsg, "Could not reach the server.", "err");
                })
                .finally(function () {
                    if (cssSaveBtn) cssSaveBtn.disabled = false;
                });
        });

        window.addEventListener("beforeunload", function (e) {
            if (cssInput.value !== lastSavedCss) {
                e.preventDefault();
                e.returnValue = "";
            }
        });

        updateCssDirty();
    }

    if (editor.dataset.openInit === "1") {
        setEditorOpen(true);
    }
})();
