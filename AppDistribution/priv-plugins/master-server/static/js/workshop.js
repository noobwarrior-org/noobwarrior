// Replaces a submission's thumbnail from the edit page using the binary
// set-thumbnail endpoint, then reloads to show the new image.
async function ReplaceThumbnail(submissionId) {
    const input = document.getElementById("ws-edit-thumb");
    const statusEl = document.getElementById("ws-edit-thumb-status");
    const thumb = input && input.files[0];
    if (!thumb) { if (statusEl) statusEl.textContent = "Please choose an image first."; return; }

    if (statusEl) statusEl.textContent = "Uploading thumbnail...";
    try {
        const res = await fetch(
            "/v1/workshop/set-thumbnail?id=" + encodeURIComponent(submissionId) +
                "&mime=" + encodeURIComponent(thumb.type),
            { method: "POST", headers: { "Content-Type": thumb.type }, body: thumb }
        );
        if (!res.ok) throw new Error((await res.text()) || res.statusText);
        if (statusEl) statusEl.textContent = "Thumbnail updated!";
        window.location.reload();
    } catch (err) {
        if (statusEl) statusEl.textContent = "Thumbnail update failed: " + err.message;
    }
}

// Databases have their private data stripped on the server first; scan-upload answers 202 until that's done.
async function WaitForScan(token, onWait) {
    for (;;) {
        const res = await fetch("/v1/workshop/scan-upload", {
            method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ UploadToken: token }),
        });
        if (!res.ok) throw new Error((await res.text()) || res.statusText);
        const body = await res.json();
        if (!body.Pending) return body;
        onWait();
        await new Promise((resolve) => setTimeout(resolve, 1000));
    }
}

function SetupSubmissionUploadSystem() {
    const CHUNK_SIZE = 1024 * 1024;
    const $ = (id) => document.getElementById(id);
    const fileInput = $("ws-file"), drop = $("wsu-drop"), fileCard = $("wsu-file-card");
    const progress = $("wsu-progress"), fill = $("wsu-bar-fill"), statusEl = $("ws-status");
    const form = $("wsu-details"), publish = $("ws-upload-btn"), detected = $("wsu-detected");
    const nameEl = $("ws-name"), typeEl = $("ws-type"), descEl = $("ws-desc");
    const placeEl = $("ws-place-id"), dateEl = $("ws-engine-date"), placesList = $("wsu-places");
    const thumbInput = $("ws-thumb"), thumbBox = $("wsu-thumb"), thumbHint = $("wsu-thumb-hint");
    let token = null, scanned = false, busy = false, run = 0;

    async function post(url, obj) {
        const res = await fetch(url, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(obj) });
        if (!res.ok) throw new Error((await res.text()) || res.statusText);
        return res.json();
    }
    function setStatus(text, error) {
        statusEl.textContent = text;
        statusEl.classList.toggle("wsu-error", !!error);
    }
    function setProgress(pct) { fill.style.width = pct + "%"; }
    function showThumb(src) {
        thumbBox.innerHTML = "";
        if (src) {
            const img = document.createElement("img");
            img.src = src;
            img.alt = "";
            thumbBox.appendChild(img);
        } else {
            thumbBox.innerHTML = "<span>No thumbnail</span>";
        }
    }
    function syncType() { $("wsu-db-fields").hidden = typeEl.value !== "database"; }
    function fillIfEmpty(el, value) {
        if (value === undefined || value === null || value === "" || el.value !== "") return false;
        el.value = value;
        return true;
    }
    function lock(el, value) {
        el.value = value;
        if (el.tagName === "SELECT") el.disabled = true; else el.readOnly = true;
        el.closest(".wsu-field").classList.add("wsu-locked");
    }
    function unlockAll() {
        form.querySelectorAll(".wsu-locked").forEach((field) => {
            field.classList.remove("wsu-locked");
            field.querySelectorAll("input, textarea, select").forEach((el) => { el.readOnly = false; el.disabled = false; });
        });
    }

    function chip(text) {
        const span = document.createElement("span");
        span.textContent = text;
        detected.appendChild(span);
    }

    function reset() {
        run++;
        token = null; scanned = false; busy = false;
        form.reset();
        unlockAll();
        $("wsu-icon-row").hidden = true;
        $("wsu-icon").innerHTML = "";
        placesList.innerHTML = "";
        detected.innerHTML = ""; detected.hidden = true;
        form.hidden = true; progress.hidden = true;
        drop.hidden = false; fileInput.value = "";
        $("wsu-drop-title").textContent = "Choose a file or drop it here";
        thumbHint.textContent = "Optional widescreen image (16:9). Without one, the game's own picture is used.";
        showThumb(null); syncType(); setProgress(0); setStatus("");
        publish.disabled = true;
    }

    async function begin(file) {
        const mine = ++run;
        token = null; scanned = false;
        drop.hidden = true; progress.hidden = false; form.hidden = false;
        $("wsu-file-name").textContent = file.name;
        publish.disabled = true;
        unlockAll();
        if (!nameEl.value) nameEl.placeholder = "Reading the file...";
        const lower = file.name.toLowerCase();
        if (lower.endsWith(".zip") || lower.endsWith(".nwp")) typeEl.value = "plugin";
        syncType();
        try {
            setStatus("Starting...");
            const start = await post("/v1/workshop/start-upload", { Type: "auto", Filename: file.name, Size: file.size });
            if (mine !== run) return;
            token = start.UploadToken;
            for (let offset = 0; offset < file.size; ) {
                const slice = file.slice(offset, offset + CHUNK_SIZE);
                const res = await fetch("/v1/workshop/stream-upload?token=" + encodeURIComponent(token),
                    { method: "POST", headers: { "Content-Type": "application/octet-stream" }, body: slice });
                if (!res.ok) throw new Error((await res.text()) || res.statusText);
                if (mine !== run) return;
                offset += slice.size;
                const pct = file.size ? Math.floor(offset / file.size * 100) : 100;
                setProgress(pct);
                setStatus("Uploading " + pct + "%");
            }
            setStatus("Reading the file...");
            const scan = await WaitForScan(token, () => setStatus("Removing private data..."));
            if (mine !== run) return;
            applyScan(scan);
            scanned = true;
            publish.disabled = false;
            setStatus("Uploaded");
        } catch (err) {
            if (mine !== run) return;
            setStatus("Upload failed: " + err.message, true);
            nameEl.placeholder = "";
        }
    }

    function applyScan(scan) {
        const d = scan.Detected || {};
        nameEl.placeholder = "";
        if (d.Type) lock(typeEl, scan.Type);
        syncType();
        if (d.Name) lock(nameEl, scan.Name); else fillIfEmpty(nameEl, scan.Name);
        if (d.Description) lock(descEl, scan.Description);
        if (scan.Type === "database") {
            if (d.PlaceId) lock(placeEl, scan.PlaceId);
            if (d.EngineDate) lock(dateEl, scan.EngineDate);
            (scan.Places || []).forEach((p) => {
                const opt = document.createElement("option");
                opt.value = p.Id;
                opt.label = p.Name;
                placesList.appendChild(opt);
            });
        }
        detected.innerHTML = "";
        if (scan.Type === "database") {
            chip("Database");
            if (scan.AssetCount) chip(scan.AssetCount.toLocaleString() + " assets");
            if (scan.Places && scan.Places.length) chip(scan.Places.length + (scan.Places.length === 1 ? " place" : " places"));
        } else if (scan.Type === "plugin") {
            chip("Plugin");
            if (scan.Identifier) chip(scan.Identifier);
        } else {
            chip("Unrecognized file: pick its type yourself");
        }
        if (scan.Stripped && scan.Stripped.length) chip("Removed private data: " + scan.Stripped.join(", "));
        if (scan.Version) chip("Version " + scan.Version);
        if (scan.Author) chip("By " + scan.Author);
        if (scan.Warning) chip(scan.Warning);
        detected.hidden = false;
        if (d.Icon && scan.IconDataUrl) {
            const img = document.createElement("img");
            img.src = scan.IconDataUrl;
            img.alt = "";
            $("wsu-icon").replaceChildren(img);
            $("wsu-icon-row").hidden = false;
        }
    }

    fileInput.addEventListener("change", () => { if (fileInput.files[0]) begin(fileInput.files[0]); });
    ["dragenter", "dragover"].forEach((t) => drop.addEventListener(t, (e) => { e.preventDefault(); drop.classList.add("wsu-over"); }));
    ["dragleave", "drop"].forEach((t) => drop.addEventListener(t, () => drop.classList.remove("wsu-over")));
    drop.addEventListener("drop", (e) => {
        e.preventDefault();
        if (e.dataTransfer.files.length) begin(e.dataTransfer.files[0]);
    });
    typeEl.addEventListener("change", syncType);
    thumbInput.addEventListener("change", () => {
        const f = thumbInput.files[0];
        if (f) {
            showThumb(URL.createObjectURL(f));
            thumbHint.textContent = f.name;
        }
    });
    $("wsu-reset").addEventListener("click", reset);

    form.addEventListener("submit", async (e) => {
        e.preventDefault();
        if (!scanned || busy) return;
        if (!nameEl.value.trim()) { nameEl.focus(); return; }
        busy = true;
        publish.disabled = true;
        setStatus("Publishing...");
        try {
            const payload = { UploadToken: token, Name: nameEl.value.trim(), Description: descEl.value, Type: typeEl.value };
            if (typeEl.value === "database") {
                const placeId = parseInt(placeEl.value, 10);
                if (Number.isInteger(placeId) && placeId > 0) payload.PlaceId = placeId;
                if (dateEl.value) payload.EngineDate = dateEl.value;
            }
            const done = await post("/v1/workshop/end-upload", payload);
            const thumb = thumbInput.files[0];
            if (done.SubmissionId && thumb) {
                setStatus("Uploading the thumbnail...");
                const res = await fetch("/v1/workshop/set-thumbnail?id=" + encodeURIComponent(done.SubmissionId) +
                    "&mime=" + encodeURIComponent(thumb.type), { method: "POST", headers: { "Content-Type": thumb.type }, body: thumb });
                if (!res.ok) alert("The submission was published, but the thumbnail failed: " + ((await res.text()) || res.statusText));
            }
            window.location.href = "/workshop?type=details&id=" + done.SubmissionId;
        } catch (err) {
            setStatus(err.message, true);
            busy = false;
            publish.disabled = false;
        }
    });

    reset();
}

// The edit page's "Upload a new version" box: replaces the file, and the fields it decides with it.
function SetupNewVersionUpload(submissionId) {
    const CHUNK_SIZE = 1024 * 1024;
    const input = document.getElementById("wsv-file");
    const drop = document.getElementById("wsv-drop");
    const progress = document.getElementById("wsv-progress");
    const fill = document.getElementById("wsv-bar-fill");
    const statusEl = document.getElementById("wsv-status");

    async function post(url, obj) {
        const res = await fetch(url, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(obj) });
        if (!res.ok) throw new Error((await res.text()) || res.statusText);
        return res.json();
    }
    async function send(file) {
        drop.hidden = true;
        progress.hidden = false;
        statusEl.classList.remove("wsu-error");
        try {
            const start = await post("/v1/workshop/start-upload",
                { SubmissionId: submissionId, Type: "auto", Filename: file.name, Size: file.size });
            for (let offset = 0; offset < file.size; ) {
                const slice = file.slice(offset, offset + CHUNK_SIZE);
                const res = await fetch("/v1/workshop/stream-upload?token=" + encodeURIComponent(start.UploadToken),
                    { method: "POST", headers: { "Content-Type": "application/octet-stream" }, body: slice });
                if (!res.ok) throw new Error((await res.text()) || res.statusText);
                offset += slice.size;
                const pct = file.size ? Math.floor(offset / file.size * 100) : 100;
                fill.style.width = pct + "%";
                statusEl.textContent = "Uploading " + pct + "%";
            }
            statusEl.textContent = "Reading the file...";
            await WaitForScan(start.UploadToken, () => { statusEl.textContent = "Removing private data..."; });
            await post("/v1/workshop/end-upload", { UploadToken: start.UploadToken });
            window.location.href = "/workshop?type=details&id=" + submissionId;
        } catch (err) {
            statusEl.textContent = "Upload failed: " + err.message;
            statusEl.classList.add("wsu-error");
            drop.hidden = false;
        }
    }
    input.addEventListener("change", () => { if (input.files[0]) send(input.files[0]); });
    ["dragenter", "dragover"].forEach((t) => drop.addEventListener(t, (e) => { e.preventDefault(); drop.classList.add("wsu-over"); }));
    ["dragleave", "drop"].forEach((t) => drop.addEventListener(t, () => drop.classList.remove("wsu-over")));
    drop.addEventListener("drop", (e) => { e.preventDefault(); if (e.dataTransfer.files.length) send(e.dataTransfer.files[0]); });
}
