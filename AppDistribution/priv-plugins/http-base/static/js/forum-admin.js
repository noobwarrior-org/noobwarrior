// ////////////////////////////////////////////////////////////////////////////////
// noobWarrior
// Plugin: HTTP Server Base
// File: forum-admin.js
// Description:
// Started by: Hattozo
// Started on: 6/25/2026
// ////////////////////////////////////////////////////////////////////////////////
(function () {
    "use strict";

    function toast(message, isError) {
        var host = document.getElementById("cp-toasts");
        if (!host) return;
        var el = document.createElement("div");
        el.className = isError ? "cp-toast cp-error" : "cp-toast";
        el.textContent = message;
        host.appendChild(el);
        setTimeout(function () { el.remove(); }, 2500);
    }

    function swapForumAdmin(html) {
        var page = new DOMParser().parseFromString(html, "text/html");
        var fresh = page.getElementById("forum-admin");
        var current = document.getElementById("forum-admin");
        if (fresh && current) current.replaceWith(fresh);
    }

    document.addEventListener("submit", function (e) {
        var form = e.target;
        if (!form.classList.contains("cp-ajax")) return;
        e.preventDefault();

        if (form.dataset.confirm && !confirm(form.dataset.confirm)) return;

        var button = e.submitter || form.querySelector("button[type=submit]");
        if (button) button.disabled = true;

        fetch(form.action, {
            method: "POST",
            body: new URLSearchParams(new FormData(form))
        }).then(function (response) {
            // Success redirects back to the control panel, so the body is the refreshed page.
            return response.text().then(function (body) {
                if (response.ok) {
                    swapForumAdmin(body);
                    toast(form.dataset.okMsg || "Saved");
                } else {
                    toast(body.trim() || "Something went wrong.", true);
                    if (button) button.disabled = false;
                }
            });
        }).catch(function () {
            toast("Network error.", true);
            if (button) button.disabled = false;
        });
    });
})();
