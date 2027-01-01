return {
    {
        Title = "docs.getting_started",
        Fallback = "Getting Started",
        Children = {
            {
                Title = "docs.getting_started.preface",
                Fallback = "Preface",
                File = "001-getting-started/001-preface.md"
            },
            {
                Title = "docs.getting_started.introduction",
                Fallback = "Introduction",
                File = "001-getting-started/002-introduction.md"
            }
        }
    },
    {
        Title = "docs.user_guides",
        Fallback = "User Guides",
        Children = {
            {
                Title = "docs.user_guides.launcher",
                Fallback = "Using the launcher",
                File = "002-user-guides/001-launcher.md"
            }
        }
    },
    {
        Title = "docs.server_guides",
        Fallback = "Server Guides",
        Children = {
            {
                Title = "docs.user_guides.ssh",
                Fallback = "Signing in over SSH",
                File = "003-server-guides/001-ssh.md"
            },
            {
                Title = "docs.user_guides.email",
                Fallback = "Setting up email",
                File = "003-server-guides/002-email.md"
            },
            {
                Title = "docs.user_guides.game_servers",
                Fallback = "Running game servers",
                File = "003-server-guides/003-game-servers.md"
            },
            {
                Title = "docs.user_guides.overlay",
                Fallback = "Using the in-game overlay",
                File = "003-server-guides/004-overlay.md"
            },
            {
                Title = "docs.server_guides.dedicated_server",
                Fallback = "Running a dedicated server",
                File = "003-server-guides/005-dedicated-server.md"
            },
            {
                Title = "docs.server_guides.website",
                Fallback = "Running your website",
                File = "003-server-guides/006-website.md"
            },
            {
                Title = "docs.server_guides.hosting_for_friends",
                Fallback = "Hosting for friends",
                File = "003-server-guides/007-hosting-for-friends.md"
            }
        }
    },
    {
        Title = "docs.dev_guides",
        Fallback = "Developer Guides",
        Children = {
            {
                Title = "docs.dev_guides.first_plugin",
                Fallback = "Making your first plugin",
                File = "004-dev-guides/001-first-plugin.md"
            },
            {
                Title = "docs.dev_guides.lhp_introduction",
                Fallback = "Introduction to LHP",
                File = "004-dev-guides/002-lhp-introduction.md"
            }
        }
    }
}
