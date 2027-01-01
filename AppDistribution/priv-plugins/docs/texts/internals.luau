local function page(key, fallback, file)
    return { Title = "docs.internals." .. key, Fallback = fallback, File = file }
end

return {
    page("overview", "Overview", "overview.md"),
    page("building", "Building and testing", "building.md"),
    {
        Title = "docs.internals.subsystems",
        Fallback = "Subsystems",
        Children = {
            page("engines", "Engines", "engines.md"),
            page("headless_servers", "Headless game servers", "headless-servers.md"),
            page("android_runtime", "Android runtime", "android-runtime.md"),
            page("server_emulator", "Server emulator", "server-emulator.md"),
            page("script_compilation", "Script replication", "script-compilation.md"),
            page("voice_chat", "Voice chat", "voice-chat.md"),
            page("chat", "Chat", "chat.md"),
            page("authentication", "Authentication", "authentication.md"),
            page("emudb", "EmuDb", "emudb.md"),
            page("plugins", "Plugins", "plugins.md"),
            page("lhp", "LHP", "lhp.md"),
            page("files_and_urls", "Files and URLs", "files-and-urls.md"),
            page("registry", "Registry", "registry.md"),
            page("shell", "Shell", "shell.md"),
            page("file_browser", "File browser", "file-browser.md"),
            page("task_scheduler", "Task scheduler", "task-scheduler.md"),
            page("email", "Email", "email.md"),
            page("avatars", "Avatars", "avatars.md"),
            page("rendering", "Rendering", "rendering.md"),
            page("registration", "Registration and invites", "registration.md"),
            page("joining", "Joining from the website", "joining.md"),
            page("peer_tunnels", "Peer tunnels and NAT traversal", "peer-tunnels.md"),
            page("federation", "Master server federation", "federation.md"),
            page("workshop_volunteers", "Workshop and volunteer hosting", "workshop-and-volunteers.md"),
            page("roblox_files", "Roblox files", "roblox-files.md")
        }
    }
}
