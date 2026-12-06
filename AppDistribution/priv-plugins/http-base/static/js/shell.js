// ////////////////////////////////////////////////////////////////////////////////
// noobWarrior
// Plugin: HTTP Server Base
// File: js/shell.js
// Description: The control panel's Shell. Swaps the password for a one-time ticket, then connects a
//              terminal to the shell's WebSocket: keys go up as text, and output comes back as bytes
//              for the terminal to draw.
// Started by: Hattozo
// Started on: 12/6/2026
// ////////////////////////////////////////////////////////////////////////////////
(function () {
    var form = document.getElementById("shell-login");
    var card = document.getElementById("shell-card");
    var box = document.getElementById("shell-term");
    var status = document.getElementById("shell-status");
    if (!form || !box || typeof Terminal === "undefined") return;

    var term = null;
    var fit = null;

    function setStatus(text, isError) {
        status.textContent = text || "";
        status.classList.toggle("cp-error", !!isError);
    }

    function makeTerminal() {
        term = new Terminal({
            cursorBlink: true,
            convertEol: false,
            fontSize: 14,
            fontFamily: '"Cascadia Mono", Consolas, "DejaVu Sans Mono", Menlo, monospace',
            scrollback: 5000,
            theme: { background: "#16181d", foreground: "#d8dee9", cursor: "#d8dee9" }
        });
        fit = new FitAddon.FitAddon();
        term.loadAddon(fit);
        term.open(box);
        window.addEventListener("resize", function () { fit.fit(); });
    }

    function connect(ticket) {
        form.hidden = true;
        card.hidden = false;
        if (term === null) makeTerminal();
        else term.reset();
        fit.fit();
        term.focus();

        var scheme = location.protocol === "https:" ? "wss:" : "ws:";
        var socket = new WebSocket(scheme + "//" + location.host + "/v1/shell/socket?ticket=" + encodeURIComponent(ticket));
        socket.binaryType = "arraybuffer";
        var opened = false;
        var typing = term.onData(function (data) {
            if (socket.readyState === WebSocket.OPEN) socket.send(data);
        });

        socket.onopen = function () {
            opened = true;
            setStatus("Connected.");
        };
        socket.onmessage = function (event) {
            term.write(typeof event.data === "string" ? event.data : new Uint8Array(event.data));
        };
        socket.onclose = function () {
            typing.dispose();
            term.write("\r\n\x1b[90m[The shell has closed.]\x1b[0m\r\n");
            setStatus(opened ? "The shell has closed. Confirm your password to open a new one." : "Couldn't connect to the shell.", !opened);
            form.hidden = false;
            form.elements.password.focus();
        };
    }

    form.addEventListener("submit", function (event) {
        event.preventDefault();
        var body = new URLSearchParams();
        body.set("password", form.elements.password.value);
        form.elements.password.value = "";
        setStatus("Checking your password...");
        fetch("/v1/shell/ticket", { method: "POST", body: body, credentials: "same-origin" })
            .then(function (response) { return response.json().catch(function () { return {}; }); })
            .then(function (data) {
                if (!data.Ticket) {
                    setStatus(data.Error || "Couldn't open the shell.", true);
                    return;
                }
                setStatus("");
                connect(data.Ticket);
            })
            .catch(function () { setStatus("Couldn't reach the server.", true); });
    });
})();
