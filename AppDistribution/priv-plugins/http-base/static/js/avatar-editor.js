(function () {
    "use strict";

    var root = document.getElementById("nw-avatar-editor");
    if (!root) return;

    var dataEl = document.getElementById("nw-avatar-data");
    if (!dataEl) return;

    var cfg = {};
    try {
        cfg = JSON.parse(dataEl.textContent || "{}");
    } catch (e) {
        return;
    }

    var state = {
        avatarType: cfg.avatarType || "R6",
        colors: Object.assign({
            head: "#F5CD30",
            torso: "#0D69AC",
            leftArm: "#F5CD30",
            rightArm: "#F5CD30",
            leftLeg: "#A4BD47",
            rightLeg: "#A4BD47"
        }, cfg.colors || {}),
        scales: Object.assign({
            height: 1.0,
            width: 1.0,
            head: 1.0,
            proportion: 0.0,
            bodyType: 0.0
        }, cfg.scales || {}),
        worn: Array.isArray(cfg.worn) ? cfg.worn.slice() : []
    };

    var defaults = JSON.parse(JSON.stringify(cfg.defaults || state));
    if (!Array.isArray(defaults.worn)) defaults.worn = [];
    var limits = cfg.limits || {};
    var itemsById = {};
    (Array.isArray(cfg.items) ? cfg.items : []).forEach(function (it) {
        itemsById[String(it.id)] = it;
    });

    var activePart = "all";
    var statusEl = document.getElementById("av-status");

    function setStatus(text, kind) {
        if (!statusEl) return;
        statusEl.textContent = text || "";
        statusEl.className = "av-status" + (kind ? " av-status-" + kind : "");
    }

    var renderImg = document.getElementById("av-render");
    var renderPlaceholder = document.getElementById("av-render-placeholder");
    var renderStage = renderImg ? renderImg.parentNode : null;
    var renderUrls = ["/emu/v1/render/avatar?view=full&size=420", "/v1/avatar/render?view=full&size=420"];
    var renderTimer = null;
    var renderSeq = 0;
    var renderObjectUrl = null;
    var viewer3d = null;

    function renderPreview2D() {
        if (!renderImg) return;
        var seq = ++renderSeq;
        if (renderStage) renderStage.classList.add("av-rendering");
        var attempt = function () {
            return fetch(renderUrls[0], {
                method: "POST",
                credentials: "same-origin",
                headers: { "Content-Type": "application/json" },
                body: JSON.stringify(state)
            }).then(function (r) {
                if (r.status === 404 && renderUrls.length > 1) {
                    renderUrls.shift();
                    return attempt();
                }
                if (!r.ok) throw new Error("render failed");
                return r.blob();
            });
        };
        attempt().then(function (blob) {
            if (seq !== renderSeq) return;
            if (renderObjectUrl) URL.revokeObjectURL(renderObjectUrl);
            renderObjectUrl = URL.createObjectURL(blob);
            renderImg.src = renderObjectUrl;
            if (!viewer3d || viewer3d.getMode() === "2d") {
                renderImg.hidden = false;
                if (renderPlaceholder) renderPlaceholder.hidden = true;
            }
        }).catch(function () {
            if (seq !== renderSeq) return;
            if (renderImg.hidden && renderPlaceholder && (!viewer3d || viewer3d.getMode() === "2d")) {
                renderPlaceholder.textContent = "Preview unavailable";
            }
        }).then(function () {
            if (seq === renderSeq && renderStage) renderStage.classList.remove("av-rendering");
        });
    }

    if (renderStage && window.NwAvatar3D && window.NwAvatar3D.supported()) {
        viewer3d = window.NwAvatar3D.mount(renderStage, {
            sceneUrls: ["/emu/v1/render/avatar-scene", "/v1/avatar/scene"],
            method: "POST",
            defaultMode: "3d",
            imgEl: renderImg,
            onModeChange: function (m) {
                if (m === "2d") {
                    if (renderPlaceholder && renderImg.hidden) renderPlaceholder.hidden = false;
                    renderPreview2D();
                } else if (renderPlaceholder) {
                    renderPlaceholder.hidden = true;
                }
            }
        });
        if (viewer3d && viewer3d.getMode() === "3d" && renderPlaceholder) {
            renderPlaceholder.hidden = true;
        }
    }

    function renderPreview() {
        if (viewer3d && viewer3d.getMode() === "3d") {
            viewer3d.load(state);
            return;
        }
        renderPreview2D();
    }

    function schedulePreview() {
        if (renderTimer) clearTimeout(renderTimer);
        renderTimer = setTimeout(renderPreview, 200);
    }

    // Every change is saved on its own after a short pause, so a burst of clicks is one save.
    var saveTimer = null;
    var saving = false;
    var saveAgain = false;

    function saveNow() {
        if (saveTimer) {
            clearTimeout(saveTimer);
            saveTimer = null;
        }
        if (saving) {
            saveAgain = true;
            return;
        }
        saving = true;
        setStatus("Saving...", "");
        fetch("/v1/avatar/save", {
            method: "POST",
            credentials: "same-origin",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify(state)
        }).then(function (r) {
            return r.json().catch(function () { return { Ok: false, Message: "Bad server response" }; });
        }).then(function (res) {
            if (res && res.Ok) {
                setStatus("Saved.", "ok");
            } else {
                setStatus((res && res.Message) || "Failed to save avatar.", "err");
            }
        }).catch(function () {
            setStatus("Network error while saving.", "err");
        }).then(function () {
            saving = false;
            if (saveAgain) {
                saveAgain = false;
                saveNow();
            }
        });
    }

    function scheduleSave() {
        if (saveTimer) clearTimeout(saveTimer);
        setStatus("Saving...", "");
        saveTimer = setTimeout(saveNow, 600);
    }

    // Leaving with a save still waiting sends it anyway.
    window.addEventListener("pagehide", function () {
        if (!saveTimer) return;
        clearTimeout(saveTimer);
        saveTimer = null;
        fetch("/v1/avatar/save", {
            method: "POST",
            credentials: "same-origin",
            keepalive: true,
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify(state)
        });
    });

    function markChanged() {
        scheduleSave();
        schedulePreview();
    }

    function normalizeHex(hex) {
        if (!hex) return "#F5CD30";
        var s = String(hex).trim();
        if (s.charAt(0) !== "#") s = "#" + s;
        return s.toUpperCase();
    }

    function updatePreviewColors() {
        ["head", "torso", "leftArm", "rightArm", "leftLeg", "rightLeg"].forEach(function (k) {
            var dot = root.querySelector('.av-part-btn[data-part="' + k + '"] .av-part-dot');
            if (dot) dot.style.backgroundColor = normalizeHex(state.colors[k]);
        });
        updateActiveSwatch();
    }

    function updateActiveSwatch() {
        var targetHex = activePart === "all" ? null : normalizeHex(state.colors[activePart]);
        var btns = root.querySelectorAll(".av-swatch-btn");
        for (var i = 0; i < btns.length; i++) {
            var h = normalizeHex(btns[i].getAttribute("data-hex"));
            btns[i].classList.toggle("active", targetHex !== null && h === targetHex);
        }
    }

    function renderWornList() {
        var box = document.getElementById("av-worn-list");
        if (!box) return;
        box.innerHTML = "";
        if (!state.worn.length) {
            var empty = document.createElement("div");
            empty.className = "av-empty";
            empty.textContent = "Not wearing any items yet.";
            box.appendChild(empty);
        } else {
            state.worn.forEach(function (id) {
                var it = itemsById[String(id)] || { id: id, name: "Asset #" + id, typeName: "Item", iconUrl: "" };
                var row = document.createElement("div");
                row.className = "av-worn-row";

                if (it.iconUrl) {
                    var img = document.createElement("img");
                    img.src = it.iconUrl;
                    img.alt = "";
                    img.onerror = function () { this.remove(); };
                    row.appendChild(img);
                }

                var label = document.createElement("span");
                label.className = "av-worn-name";
                label.textContent = it.name;
                row.appendChild(label);

                var btn = document.createElement("button");
                btn.type = "button";
                btn.className = "av-worn-remove";
                btn.textContent = "Remove";
                btn.addEventListener("click", function () {
                    toggleWear(id);
                });
                row.appendChild(btn);
                box.appendChild(row);
            });
        }

        var cards = root.querySelectorAll(".av-item-card");
        var wornSet = {};
        state.worn.forEach(function (id) { wornSet[String(id)] = true; });
        for (var i = 0; i < cards.length; i++) {
            var cid = cards[i].getAttribute("data-id");
            cards[i].classList.toggle("wearing", !!wornSet[cid]);
        }
    }

    function toggleWear(assetId) {
        assetId = Number(assetId);
        var idx = state.worn.indexOf(assetId);
        if (idx >= 0) {
            state.worn.splice(idx, 1);
            renderWornList();
            markChanged();
            return;
        }
        var it = itemsById[String(assetId)];
        if (it && it.typeId) {
            var maxN = limits[String(it.typeId)];
            if (typeof maxN === "number" && maxN >= 0) {
                if (maxN === 0) {
                    setStatus(it.typeName + " items are disabled on this server.", "err");
                    return;
                }
                var sameType = state.worn.filter(function (wid) {
                    var w = itemsById[String(wid)];
                    return w && w.typeId === it.typeId;
                });
                if (sameType.length >= maxN) {
                    if (maxN === 1) {
                        var oldIdx = state.worn.indexOf(sameType[0]);
                        if (oldIdx >= 0) state.worn.splice(oldIdx, 1);
                    } else {
                        setStatus("You can wear at most " + maxN + " " + it.typeName + " items.", "err");
                        return;
                    }
                }
            }
        }
        state.worn.push(assetId);
        renderWornList();
        markChanged();
    }

    // Tabs
    var tabs = root.querySelectorAll(".av-tab");
    var panes = root.querySelectorAll(".av-tab-pane");
    for (var i = 0; i < tabs.length; i++) {
        tabs[i].addEventListener("click", function () {
            var target = this.getAttribute("data-tab");
            for (var j = 0; j < tabs.length; j++) {
                tabs[j].classList.toggle("active", tabs[j].getAttribute("data-tab") === target);
            }
            for (var k = 0; k < panes.length; k++) {
                panes[k].classList.toggle("active", panes[k].getAttribute("data-pane") === target);
            }
        });
    }

    // Wardrobe filtering + clicking
    var searchInput = document.getElementById("av-item-search");
    var catSelect = document.getElementById("av-item-cat");
    function filterItems() {
        var q = searchInput ? searchInput.value.trim().toLowerCase() : "";
        var cat = catSelect ? catSelect.value : "all";
        var cards = root.querySelectorAll(".av-item-card");
        for (var i = 0; i < cards.length; i++) {
            var card = cards[i];
            var name = (card.getAttribute("data-name") || "").toLowerCase();
            var ccat = card.getAttribute("data-cat") || "";
            var ok = (!q || name.indexOf(q) >= 0) && (cat === "all" || ccat === cat);
            card.style.display = ok ? "" : "none";
        }
    }
    if (searchInput) searchInput.addEventListener("input", filterItems);
    if (catSelect) catSelect.addEventListener("change", filterItems);

    var itemCards = root.querySelectorAll(".av-item-card");
    for (var ic = 0; ic < itemCards.length; ic++) {
        itemCards[ic].addEventListener("click", function () {
            toggleWear(this.getAttribute("data-id"));
        });
    }

    // Body part selector buttons & SVG parts
    function selectPart(part) {
        activePart = part;
        var pbtns = root.querySelectorAll(".av-part-btn");
        for (var i = 0; i < pbtns.length; i++) {
            pbtns[i].classList.toggle("active", pbtns[i].getAttribute("data-part") === part);
        }
        updatePreviewColors();
    }

    var pbtns = root.querySelectorAll(".av-part-btn");
    for (var pb = 0; pb < pbtns.length; pb++) {
        pbtns[pb].addEventListener("click", function () {
            selectPart(this.getAttribute("data-part"));
        });
    }

    // Color swatches
    var swatches = root.querySelectorAll(".av-swatch-btn");
    for (var sw = 0; sw < swatches.length; sw++) {
        swatches[sw].addEventListener("click", function () {
            var hex = normalizeHex(this.getAttribute("data-hex"));
            if (activePart === "all") {
                ["head", "torso", "leftArm", "rightArm", "leftLeg", "rightLeg"].forEach(function (k) {
                    state.colors[k] = hex;
                });
            } else {
                state.colors[activePart] = hex;
            }
            updatePreviewColors();
            markChanged();
        });
    }

    // Rig type
    var rigBtns = root.querySelectorAll(".av-rig-btn");
    function syncRig() {
        for (var i = 0; i < rigBtns.length; i++) {
            rigBtns[i].classList.toggle("active", rigBtns[i].getAttribute("data-rig") === state.avatarType);
        }
    }
    for (var rb = 0; rb < rigBtns.length; rb++) {
        rigBtns[rb].addEventListener("click", function () {
            if (this.disabled) return;
            state.avatarType = this.getAttribute("data-rig");
            syncRig();
            markChanged();
        });
    }

    // Scales
    var scaleInputs = root.querySelectorAll(".av-scale-input");
    function syncScales() {
        for (var i = 0; i < scaleInputs.length; i++) {
            var key = scaleInputs[i].getAttribute("data-scale");
            var v = Number(state.scales[key]);
            if (!isNaN(v)) scaleInputs[i].value = String(v);
            var out = document.getElementById("av-scale-val-" + key);
            if (out) out.textContent = v.toFixed(2);
        }
    }
    for (var si = 0; si < scaleInputs.length; si++) {
        scaleInputs[si].addEventListener("input", function () {
            var key = this.getAttribute("data-scale");
            var v = parseFloat(this.value);
            if (!isNaN(v)) {
                state.scales[key] = v;
                var out = document.getElementById("av-scale-val-" + key);
                if (out) out.textContent = v.toFixed(2);
                markChanged();
            }
        });
    }

    // Reset button
    var resetBtn = document.getElementById("av-reset-btn");
    if (resetBtn) {
        resetBtn.addEventListener("click", function () {
            state = JSON.parse(JSON.stringify(defaults));
            updatePreviewColors();
            renderWornList();
            syncRig();
            syncScales();
            markChanged();
        });
    }

    updatePreviewColors();
    renderWornList();
    syncRig();
    syncScales();
    renderPreview();
})();
