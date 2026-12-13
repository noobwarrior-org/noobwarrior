// The chat bar in the bottom right of both websites. It loads /v1/chat/state, listens on the
// /v1/chat/socket WebSocket for new messages and sends everything else to /v1/chat/action.
(function () {
    const root = document.getElementById("nw-chat");
    if (!root) return;

    const store = window.localStorage;
    let state = null;
    let socket = null;
    let retryDelay = 1000;
    let view = { name: "list", tab: "chats" };
    let open = store.getItem("nwChatOpen") === "1";
    const loaded = {};
    const drafts = {};

    function el(tag, attrs, ...children) {
        const node = document.createElement(tag);
        for (const [key, value] of Object.entries(attrs || {})) {
            if (key === "class") node.className = value;
            else if (key.startsWith("on")) node.addEventListener(key.slice(2), value);
            else if (value !== undefined && value !== null && value !== false) node.setAttribute(key, value);
        }
        for (const child of children.flat()) {
            if (child === null || child === undefined || child === false) continue;
            node.append(child instanceof Node ? child : document.createTextNode(String(child)));
        }
        return node;
    }

    function api(action, body) {
        return fetch("/v1/chat/action", {
            method: "POST",
            credentials: "same-origin",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify(Object.assign({ Action: action }, body || {})),
        }).then(async (res) => {
            const data = await res.json().catch(() => ({}));
            if (!res.ok) throw new Error(data.Error || "That didn't work.");
            return data;
        });
    }

    function when(ts) {
        const d = new Date(ts * 1000);
        const today = new Date();
        return d.toDateString() === today.toDateString()
            ? d.toLocaleTimeString([], { hour: "numeric", minute: "2-digit" })
            : d.toLocaleDateString([], { month: "short", day: "numeric" });
    }

    const avatarTemplate = root.dataset.avatar || "";

    function avatarUrl(person) {
        if (person.AvatarUrl) return person.AvatarUrl;
        if (person.Remote || !avatarTemplate) return null;
        return avatarTemplate.replace("{name}", encodeURIComponent(person.Name || "")).replace("{id}", encodeURIComponent(person.UserId || ""));
    }

    function avatar(person, extraClass) {
        person = person || {};
        const initial = (person.DisplayName || person.Name || "?").trim().charAt(0).toUpperCase() || "?";
        const wrap = el("span", { class: "nwc-av" + (extraClass ? " " + extraClass : "") }, el("span", {}, initial));
        const url = avatarUrl(person);
        if (url) {
            const img = el("img", { src: url, alt: "", loading: "lazy" });
            img.addEventListener("error", () => img.remove());
            wrap.append(img);
        }
        return wrap;
    }

    const arr = (x) => (Array.isArray(x) ? x : []);

    function faces(people, fallbackName) {
        const list = arr(people).slice(0, 4);
        if (list.length === 0) return avatar({ Name: fallbackName });
        if (list.length === 1) return avatar(list[0]);
        return el("span", { class: "nwc-faces nwc-faces-" + list.length }, list.map((p) => avatar(p, "nwc-av-small")));
    }

    function conversation(id) {
        return state.Conversations.find((c) => c.Id === id) || state.Rooms.find((c) => c.Id === id);
    }

    function totalUnread() {
        return state ? state.Conversations.reduce((n, c) => n + (c.Unread || 0), 0) : 0;
    }

    async function refresh() {
        const res = await fetch("/v1/chat/state", { credentials: "same-origin" });
        const data = await res.json().catch(() => null);
        if (!data || !data.Enabled) {
            root.hidden = true;
            return false;
        }
        for (const k of ["Conversations", "Rooms", "Friends"]) data[k] = arr(data[k]);
        state = data;
        root.hidden = false;
        render();
        return true;
    }

    function connect() {
        const scheme = location.protocol === "https:" ? "wss:" : "ws:";
        socket = new WebSocket(scheme + "//" + location.host + "/v1/chat/socket");
        socket.onopen = () => { retryDelay = 1000; };
        socket.onmessage = (event) => {
            let data;
            try { data = JSON.parse(event.data); } catch { return; }
            onEvent(data);
        };
        socket.onclose = () => {
            socket = null;
            setTimeout(async () => { if (await refresh()) connect(); }, retryDelay);
            retryDelay = Math.min(retryDelay * 2, 30000);
        };
    }

    function onEvent(event) {
        if (event.Type === "message") {
            const m = event.Message;
            const list = loaded[m.ConversationId];
            if (list && !list.some((x) => x.Id === m.Id)) list.push(m);
            const c = conversation(m.ConversationId);
            const viewing = open && view.name === "conversation" && view.id === m.ConversationId && !document.hidden;
            if (c) {
                c.LastMessage = { Body: m.Body, Sender: m.Sender.DisplayName, Created: m.Created };
                c.LastMessageAt = m.Created;
                if (!viewing && m.Sender.UserId !== state.Me.UserId) c.Unread = (c.Unread || 0) + 1;
                state.Conversations.sort((a, b) => b.LastMessageAt - a.LastMessageAt);
            } else {
                refresh();
            }
            if (viewing) api("read", { ConversationId: m.ConversationId, MessageId: m.Id }).catch(() => {});
            render();
        } else if (event.Type === "deleted") {
            const list = loaded[event.ConversationId];
            if (list) {
                const m = list.find((x) => x.Id === event.MessageId);
                if (m) { m.Deleted = true; m.Body = ""; }
            }
            render();
        } else {
            refresh();
        }
    }

    async function openConversation(id) {
        view = { name: "conversation", id };
        const res = await fetch("/v1/chat/messages?c=" + id, { credentials: "same-origin" });
        const data = await res.json().catch(() => ({}));
        if (!res.ok) { showError(data.Error); return; }
        loaded[id] = arr(data.Messages);
        const c = conversation(id);
        if (c) c.Unread = 0; else refresh();
        const last = loaded[id][loaded[id].length - 1];
        if (last) api("read", { ConversationId: id, MessageId: last.Id }).catch(() => {});
        render(true);
    }

    async function loadOlder(id, box) {
        const list = loaded[id];
        if (!list || !list.length || list.noMore) return;
        const res = await fetch("/v1/chat/messages?c=" + id + "&before=" + list[0].Id, { credentials: "same-origin" });
        const data = await res.json().catch(() => ({}));
        const older = arr(data.Messages);
        if (!res.ok || !older.length) { list.noMore = true; return; }
        const before = box.scrollHeight;
        loaded[id] = older.concat(list);
        render();
        const next = root.querySelector(".nwc-messages");
        if (next) next.scrollTop = next.scrollHeight - before;
    }

    let errorText = "";
    function showError(text) {
        errorText = text || "";
        render();
    }

    function toggle() {
        open = !open;
        store.setItem("nwChatOpen", open ? "1" : "0");
        render(true);
    }

    function header(title, back, extra) {
        return el("div", { class: "nwc-head" },
            back ? el("button", { class: "nwc-icon", title: "Back", onclick: back }, "←") : null,
            el("h3", {}, title),
            extra || null,
            el("button", { class: "nwc-icon", title: "Minimize", onclick: toggle }, "–"));
    }

    function renderList() {
        const tabs = el("div", { class: "nwc-tabs" },
            [["chats", "Chats"], ["friends", "Friends"], ["rooms", "Rooms"]].map(([key, label]) =>
            el("button", { class: view.tab === key ? "active" : "", onclick: () => { view = { name: "list", tab: key }; errorText = ""; render(); } }, label)));
        const list = el("div", { class: "nwc-list" });

        const pinTag = (c) => c.Pinned ? el("span", { class: "nwc-pin", title: "Staff pinned this for everyone" }, "Pinned for everyone")
            : (c.MyPinned ? el("span", { class: "nwc-pin", title: "Only you see this pinned" }, "Pinned") : null);
        const roomRow = (r) => el("button", { class: "nwc-row", onclick: () => (r.Joined ? Promise.resolve() : api("room-join", { ConversationId: r.Id })).then(() => refresh()).then(() => openConversation(r.Id)).catch((e) => showError(e.message)) },
            faces(r.Faces, r.Title),
            el("span", { class: "nwc-row-main" },
                el("span", { class: "nwc-row-title" }, r.Title, pinTag(r)),
                el("span", { class: "nwc-row-sub" }, r.LastMessage && r.Joined ? r.LastMessage.Sender + ": " + r.LastMessage.Body : (r.Description || (r.Joined ? "Joined" : "Join")))),
            r.Unread ? el("span", { class: "nwc-badge" }, r.Unread) : null);

        if (view.tab === "chats") {
            const pinned = state.Rooms.filter((r) => r.Pinned);
            const pinnedIds = new Set(pinned.map((r) => r.Id));
            for (const r of pinned) {
                const joined = state.Conversations.find((c) => c.Id === r.Id);
                list.append(roomRow(joined ? Object.assign({}, r, joined, { Pinned: true }) : r));
            }
            if (!state.Conversations.length && !pinned.length)
                list.append(el("div", { class: "nwc-empty" }, "No chats yet. Message a friend from the Friends tab."));
            const ordered = state.Conversations.filter((c) => c.MyPinned).concat(state.Conversations.filter((c) => !c.MyPinned));
            for (const c of ordered) {
                if (pinnedIds.has(c.Id)) continue;
                list.append(el("button", { class: "nwc-row", onclick: () => openConversation(c.Id) },
                    faces(c.Faces, c.Title),
                    el("span", { class: "nwc-row-main" },
                        el("span", { class: "nwc-row-title" }, c.Title, pinTag(c)),
                        el("span", { class: "nwc-row-sub" }, c.LastMessage ? c.LastMessage.Sender + ": " + c.LastMessage.Body : (c.Kind === "room" ? "Room" : "No messages yet"))),
                    c.Unread ? el("span", { class: "nwc-badge" }, c.Unread) : null));
            }
        } else if (view.tab === "friends") {
            list.append(el("div", { class: "nwc-actions" },
                el("button", { class: "nwc-icon", onclick: () => { view = { name: "new-group" }; render(); } }, "New group chat")));
            if (!state.Friends.length)
                list.append(el("div", { class: "nwc-empty" }, "Add friends to chat with them."));
            for (const f of state.Friends) {
                list.append(el("button", { class: "nwc-row", onclick: () => api("direct", { With: f.Identity }).then((r) => refresh().then(() => openConversation(r.ConversationId))).catch((e) => showError(e.message)) },
                    avatar(f),
                    el("span", { class: "nwc-row-main" },
                        el("span", { class: "nwc-row-title" }, f.DisplayName),
                        el("span", { class: "nwc-row-sub" }, f.Remote ? f.Identity : "@" + f.Name))));
            }
        } else {
            if (state.CanCreateRooms)
                list.append(el("div", { class: "nwc-actions" },
                    el("button", { class: "nwc-icon", onclick: () => { view = { name: "new-room" }; render(); } }, "New room")));
            if (!state.Rooms.length)
                list.append(el("div", { class: "nwc-empty" }, "There are no rooms yet."));
            for (const r of state.Rooms) list.append(roomRow(r));
        }
        return [header("Chat"), tabs, errorText ? el("div", { class: "nwc-error" }, errorText) : null, list];
    }

    function renderConversation(scrollToEnd) {
        const c = conversation(view.id) || { Title: "Chat", Kind: "direct" };
        const messages = loaded[view.id] || [];
        const box = el("div", { class: "nwc-messages", onscroll: (e) => { if (e.target.scrollTop < 20) loadOlder(view.id, e.target); } });
        if (!messages.length) box.append(el("div", { class: "nwc-empty" }, "Say hello."));
        let previous = null;
        for (const m of messages) {
            const mine = m.Sender.UserId === state.Me.UserId;
            const continued = previous && previous.Sender.Identity === m.Sender.Identity && m.Created - previous.Created < 300;
            previous = m;
            const actions = el("span", { class: "nwc-msg-actions" });
            if (mine && !m.Deleted)
                actions.append(el("button", { onclick: () => api("delete", { MessageId: m.Id }).catch((e) => showError(e.message)) }, "Delete"));
            else if (!m.Deleted)
                actions.append(el("button", { onclick: () => { location.href = "/report?type=chat&id=" + m.Id + "&back=" + encodeURIComponent(location.pathname + location.search); } }, "Report"));
            const face = m.Sender.Url ? el("a", { href: m.Sender.Url, class: "nwc-msg-av", "aria-hidden": "true", tabindex: "-1" }, avatar(m.Sender))
                : el("span", { class: "nwc-msg-av" }, avatar(m.Sender));
            box.append(el("div", { class: "nwc-msg" + (mine ? " mine" : "") + (continued ? " continued" : "") },
                continued ? el("span", { class: "nwc-msg-av", title: new Date(m.Created * 1000).toLocaleString() }) : face,
                el("div", { class: "nwc-msg-content" },
                    continued ? null : el("div", { class: "nwc-msg-head" },
                        m.Sender.Url ? el("a", { href: m.Sender.Url }, m.Sender.DisplayName) : el("strong", {}, m.Sender.DisplayName),
                        el("span", { title: new Date(m.Created * 1000).toLocaleString() }, when(m.Created))),
                    el("div", { class: "nwc-msg-line" },
                        el("div", { class: "nwc-msg-body" }, m.Deleted ? el("em", {}, "Message deleted") : m.Body),
                        actions))));
        }

        const input = el("textarea", { rows: "1", maxlength: String(state.MaxBody), placeholder: c.Closed ? "This room is closed." : "Message", disabled: c.Closed ? "disabled" : null });
        const id = view.id;
        input.value = drafts[id] || "";
        input.addEventListener("input", () => { drafts[id] = input.value; });
        const send = () => {
            const body = input.value.trim();
            if (!body) return;
            input.disabled = true;
            api("send", { ConversationId: view.id, Body: body })
                .then((r) => {
                    input.value = "";
                    drafts[id] = "";
                    const list = loaded[view.id] || (loaded[view.id] = []);
                    if (!list.some((x) => x.Id === r.Message.Id)) list.push(r.Message);
                    errorText = "";
                    render(true);
                })
                .catch((e) => showError(e.message))
                .finally(() => { input.disabled = false; const next = root.querySelector(".nwc-compose textarea"); if (next) next.focus(); });
        };
        input.addEventListener("keydown", (e) => {
            if (e.key === "Enter" && !e.shiftKey) { e.preventDefault(); send(); }
        });

        const extra = [];
        if (c.CanEdit)
            extra.push(el("button", { class: "nwc-icon", title: "Edit this chat", onclick: () => { view = { name: "edit", id: c.Id }; errorText = ""; render(); } }, "Edit"));
        if (c.Joined !== false)
            extra.push(el("button", { class: "nwc-icon", title: c.MyPinned ? "Unpin" : "Pin to the top of your Chats", onclick: () =>
                api(c.MyPinned ? "unpin" : "pin", { ConversationId: view.id }).then(() => refresh()).catch((e) => showError(e.message)) },
                c.MyPinned ? "Unpin" : "Pin"));
        if (c.Kind === "group" || (c.Kind === "room" && c.Joined))
            extra.push(el("button", { class: "nwc-icon", title: "Leave", onclick: () => {
                if (confirm("Leave " + c.Title + "?"))
                    api("leave", { ConversationId: view.id }).then(() => { view = { name: "list", tab: c.Kind === "room" ? "rooms" : "chats" }; return refresh(); }).catch((e) => showError(e.message));
            } }, "Leave"));

        const parts = [
            header(c.Title, () => { view = { name: "list", tab: c.Kind === "room" ? "rooms" : "chats" }; errorText = ""; render(); }, extra),
            el("div", { class: "nwc-warning", role: "note" }, state.Warning),
            box,
            errorText ? el("div", { class: "nwc-error" }, errorText) : null,
            el("div", { class: "nwc-compose" }, input, el("button", { onclick: send, disabled: c.Closed ? "disabled" : null }, "Send")),
        ];
        if (state.MutedUntil)
            parts.splice(2, 0, el("div", { class: "nwc-error" }, "You're muted from chat until " + new Date(state.MutedUntil * 1000).toLocaleString() + "."));
        requestAnimationFrame(() => {
            if (scrollToEnd) box.scrollTop = box.scrollHeight;
        });
        return parts;
    }

    function renderNewGroup() {
        const title = el("input", { type: "text", placeholder: "Name (optional)", maxlength: "100" });
        const checks = state.Friends.map((f) => {
            const box = el("input", { type: "checkbox", value: f.Identity });
            return { box, row: el("label", { class: "nwc-check" }, box, f.DisplayName) };
        });
        const create = () => {
            const members = checks.filter((c) => c.box.checked).map((c) => c.box.value);
            api("group", { Title: title.value, Members: members })
                .then((r) => refresh().then(() => openConversation(r.ConversationId)))
                .catch((e) => showError(e.message));
        };
        return [header("New group chat", () => { view = { name: "list", tab: "friends" }; render(); }),
            errorText ? el("div", { class: "nwc-error" }, errorText) : null,
            el("div", { class: "nwc-list" }, el("div", { class: "nwc-form" }, title, checks.map((c) => c.row),
                el("button", { onclick: create }, "Create")))];
    }

    function renderEdit() {
        const c = conversation(view.id);
        if (!c) { view = { name: "list", tab: "chats" }; return renderList(); }
        const back = () => { errorText = ""; openConversation(c.Id); };
        const title = el("input", { type: "text", placeholder: c.Kind === "room" ? "Room name" : "Name (optional)", maxlength: "100" });
        title.value = c.Title || "";
        const description = c.Kind === "room" ? el("input", { type: "text", placeholder: "What it's for (optional)", maxlength: "500" }) : null;
        if (description) description.value = c.Description || "";
        const save = () => api("edit", { ConversationId: c.Id, Title: title.value, Description: description ? description.value : "" })
            .then(() => refresh()).then(back).catch((e) => showError(e.message));
        const members = [];
        if (c.Kind === "group" && !c.Remote) {
            members.push(el("div", { class: "nwc-subhead" }, "Members"));
            for (const m of c.Members || []) {
                members.push(el("div", { class: "nwc-member" },
                    avatar(m, "nwc-av-small"),
                    el("span", { class: "nwc-member-name" }, m.DisplayName, m.Role === "owner" ? el("small", {}, " made this chat") : null),
                    el("button", { class: "nwc-icon", onclick: () => {
                        if (confirm("Remove " + m.DisplayName + " from " + c.Title + "?"))
                            api("remove-member", { ConversationId: c.Id, Identity: m.Identity }).then(() => refresh()).then(() => render()).catch((e) => showError(e.message));
                    } }, "Remove")));
            }
        }
        let everyone = null;
        if (c.Kind === "room" && state.CanPinRooms) {
            const room = state.Rooms.find((r) => r.Id === c.Id) || c;
            everyone = el("div", { class: "nwc-form" },
                el("div", { class: "nwc-subhead nwc-flush" }, "Pin for everyone"),
                el("small", { class: "nwc-note" }, room.Pinned
                    ? "This room is at the top of everyone's Chats and Rooms."
                    : "Puts this room at the top of everyone's Chats and Rooms, even for people who haven't joined it."),
                el("button", { onclick: () => api(room.Pinned ? "room-unpin" : "room-pin", { ConversationId: c.Id }).then(() => refresh()).catch((e) => showError(e.message)) },
                    room.Pinned ? "Unpin for everyone" : "Pin this for everyone"));
        }
        return [header("Edit " + (c.Kind === "room" ? "room" : "group chat"), back),
            errorText ? el("div", { class: "nwc-error" }, errorText) : null,
            el("div", { class: "nwc-list" }, el("div", { class: "nwc-form" }, title, description, el("button", { onclick: save }, "Save")), everyone, members)];
    }

    function renderNewRoom() {
        const title = el("input", { type: "text", placeholder: "Room name", maxlength: "100" });
        const description = el("input", { type: "text", placeholder: "What it's for (optional)", maxlength: "500" });
        const create = () => api("room-create", { Title: title.value, Description: description.value })
            .then((r) => refresh().then(() => openConversation(r.ConversationId)))
            .catch((e) => showError(e.message));
        return [header("New room", () => { view = { name: "list", tab: "rooms" }; render(); }),
            errorText ? el("div", { class: "nwc-error" }, errorText) : null,
            el("div", { class: "nwc-form" }, title, description, el("button", { onclick: create }, "Create"))];
    }

    function render(scrollToEnd) {
        if (!state) return;
        const focused = document.activeElement && root.contains(document.activeElement) && document.activeElement.tagName === "TEXTAREA";
        const unread = totalUnread();
        document.title = document.title.replace(/^\(\d+\) /, "");
        if (unread) document.title = "(" + unread + ") " + document.title;
        if (!open) {
            root.replaceChildren(el("button", { class: "nwc-tab", onclick: toggle }, "Chat", unread ? el("span", { class: "nwc-badge" }, unread) : null));
            return;
        }
        let parts;
        if (view.name === "conversation") parts = renderConversation(scrollToEnd);
        else if (view.name === "new-group") parts = renderNewGroup();
        else if (view.name === "new-room") parts = renderNewRoom();
        else if (view.name === "edit") parts = renderEdit();
        else parts = renderList();
        const box = root.querySelector(".nwc-messages");
        const pinned = box && box.scrollHeight - box.scrollTop - box.clientHeight < 40;
        root.replaceChildren(el("div", { class: "nwc-panel" }, parts));
        const next = root.querySelector(".nwc-messages");
        if (next && pinned && !scrollToEnd) requestAnimationFrame(() => { next.scrollTop = next.scrollHeight; });
        if (focused) {
            const input = root.querySelector(".nwc-compose textarea");
            if (input) input.focus();
        }
    }

    refresh().then((ok) => { if (ok) connect(); });
})();
