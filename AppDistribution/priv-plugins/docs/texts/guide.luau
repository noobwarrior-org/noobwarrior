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
                Title = "docs.user_guides.ssh",
                Fallback = "Signing in over SSH",
                File = "002-user-guides/001-ssh.md"
            },
            {
                Title = "docs.user_guides.email",
                Fallback = "Setting up email",
                File = "002-user-guides/002-email.md"
            },
            {
                Title = "docs.user_guides.game_servers",
                Fallback = "Running game servers",
                File = "002-user-guides/003-game-servers.md"
            },
            {
                Title = "docs.user_guides.overlay",
                Fallback = "Using the in-game overlay",
                File = "002-user-guides/004-overlay.md"
            }
        }
    }
}
