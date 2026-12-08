# Setting up email
noobWarrior can send email, so players can confirm their email address and reset a forgotten password. It sends through an SMTP server you already have an account with: your email provider's, or a sending service such as Mailgun, Postmark or Amazon SES.

# What you need
From your email provider or sending service, find:

- the SMTP server's name, like `smtp.example.com`, and its port
- whether it uses STARTTLS (usually port 587) or TLS (usually port 465)
- the username and password to sign in with
- an address to send from. Many providers only accept an address that belongs to the account you sign in with.

Some providers don't accept your normal password here and ask you to make an app password for it instead.

# Turning it on
In the control panel, open **Email** under System Administration and fill in the server, port, encryption, username, password and from address. Set **Site address** to where players visit your site, like `https://play.example.com`. Links in emails start with it, and players can't reset their password until it's set. Tick **Send email** and save.

The password is kept in your computer's keychain, not in `registry.luau`. If there's no keychain to use, the page tells you it went in `registry.luau` instead.

Then send yourself a test email from the same page. Its result shows under **Recent emails**, with the server's reason if it failed. A `535` usually means the username or password is wrong, and "STARTTLS not supported" means the server wants a different encryption setting or port.

# What players see
Once email works:

- In **Settings**, players can add an email address. They get a link to confirm it.
- The login page has a **Forgot your password?** link. It emails a link for choosing a new password to the account's confirmed address. Accounts without a confirmed address can't reset their password this way, so ask your players to add one.
