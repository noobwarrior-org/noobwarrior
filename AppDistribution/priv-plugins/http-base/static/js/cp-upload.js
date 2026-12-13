// noobWarrior - HTTP Server Base
// cp-upload.js: the control panel's database and plugin upload boxes. The file goes up as the raw
// request body, with a progress bar, and the server answers with where to go next.
(function () {
    function setup(form) {
        if (form.dataset.cpUploadInit) return;
        form.dataset.cpUploadInit = "1";
        var input = form.querySelector("input[type=file]");
        var drop = form.querySelector(".cp-upload-drop");
        var label = form.querySelector(".cp-upload-file");
        var button = form.querySelector("button[type=submit]");
        var bar = form.querySelector(".cp-upload-bar");
        var fill = form.querySelector(".cp-upload-bar span");
        var status = form.querySelector(".cp-upload-status");
        var emptyText = label.textContent;

        function show() {
            var file = input.files[0];
            label.textContent = file ? file.name + " (" + Math.max(1, Math.round(file.size / 1024)).toLocaleString() + " KB)" : emptyText;
            drop.classList.toggle("cp-upload-chosen", !!file);
            button.disabled = !file;
        }
        input.addEventListener("change", show);
        ["dragenter", "dragover"].forEach(function (type) {
            drop.addEventListener(type, function (e) { e.preventDefault(); drop.classList.add("cp-upload-over"); });
        });
        ["dragleave", "drop"].forEach(function (type) {
            drop.addEventListener(type, function () { drop.classList.remove("cp-upload-over"); });
        });
        drop.addEventListener("drop", function (e) {
            e.preventDefault();
            if (e.dataTransfer.files.length) {
                input.files = e.dataTransfer.files;
                show();
            }
        });
        show();

        form.addEventListener("submit", function (e) {
            e.preventDefault();
            var file = input.files[0];
            if (!file) return;
            var params = new URLSearchParams({ name: file.name });
            form.querySelectorAll("input[type=checkbox][data-param]").forEach(function (box) {
                if (box.checked) params.set(box.dataset.param, "1");
            });
            var xhr = new XMLHttpRequest();
            xhr.open("POST", form.dataset.cpUpload + "?" + params.toString());
            xhr.setRequestHeader("Content-Type", "application/octet-stream");
            xhr.upload.addEventListener("progress", function (ev) {
                if (!ev.lengthComputable) return;
                var pct = Math.floor(ev.loaded / ev.total * 100);
                fill.style.width = pct + "%";
                status.textContent = pct < 100 ? "Uploading... " + pct + "%" : "Checking the file...";
            });
            xhr.addEventListener("load", function () {
                var body = {};
                try { body = JSON.parse(xhr.responseText); } catch (err) { body = { Error: xhr.responseText || xhr.statusText }; }
                if (xhr.status === 200 && body.Redirect) {
                    window.location.href = body.Redirect;
                    return;
                }
                status.textContent = body.Error || "The upload failed.";
                status.classList.add("cp-upload-error");
                button.disabled = false;
                bar.hidden = true;
            });
            xhr.addEventListener("error", function () {
                status.textContent = "The connection was lost during the upload.";
                status.classList.add("cp-upload-error");
                button.disabled = false;
                bar.hidden = true;
            });
            button.disabled = true;
            bar.hidden = false;
            fill.style.width = "0%";
            status.classList.remove("cp-upload-error");
            status.textContent = "Uploading...";
            xhr.send(file);
        });
    }
    document.querySelectorAll("form[data-cp-upload]").forEach(setup);
})();
