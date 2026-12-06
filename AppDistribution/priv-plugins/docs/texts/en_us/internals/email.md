# Email
`EmailSender` (`Email/EmailSender.h`) sends email through the SMTP server in the `email.*` registry keys. Core makes it before plugins run, so an autorun script can send email straight away. Plugins reach it through [SendEmail](/api/luau/libraries/core/SendEmail) and the other `core` email functions, and the control panel's Email section sets it up.

# Sending
`Send()` reads the settings, builds the whole message and puts it on a queue, all on the event loop. A worker thread then sends it with libcurl, because an SMTP conversation can take seconds and the event loop can't wait. The result comes back with `Core::RunOnEventLoop()`, where it updates the list of recent emails and calls the sender's callback. At most 50 emails wait at once, and the last 20 are kept for the control panel until noobWarrior closes.

`email.smtp.security` picks how the connection is protected:

| Value | What curl does |
| --- | --- |
| `starttls` | Connects with `smtp://` and requires `STARTTLS` before signing in (`CURLUSESSL_ALL`). |
| `tls` | Connects with `smtps://`, TLS from the start. |
| `none` | Sends everything in the clear. Only sensible for a server on the same machine. |

Certificates are checked against the operating system's store, like noobWarrior's other HTTPS requests.

cpr turns on `HTTP_ONLY` in the CMake cache by default, which builds curl without SMTP, so the error is "Protocol smtp disabled". `Core/CMakeLists.txt` sets `HTTP_ONLY` and `CPR_ENABLE_CURL_HTTP_ONLY` off to stop that.

# Messages
`BuildMessage()` writes the message as it goes over the wire, with CRLF line endings. Bodies are UTF-8 in base64, with an HTML part alongside the plain text one when there is one. A subject or from name with characters outside ASCII is written as RFC 2047 encoded words, split so no header line passes 78 characters. Line breaks in a subject become spaces, so a subject can't add a header of its own, and `IsValidAddress()` refuses addresses with spaces, control characters or `<>(),;:"[]\`.

# The password
The SMTP password is kept in the system keychain under `org.noobwarrior` / `smtp`, and no Luau function reads it back. When the keychain can't store it, for example on a Linux server with no secret service, it goes in `email.smtp.password` instead, and the control panel says so. The keychain entry belongs to the operating system's user account, so two copies of noobWarrior run by the same user share one password.

# Account emails
The account pages in `http-base` send two kinds of email, using the helpers in `src/account_common.lhp`.

When a player saves an email address in Settings, it's stored with `User.EmailVerified` at 0 and a link to `/verify-email` is sent to it. Opening the link within 24 hours sets `EmailVerified` to 1.

`/forgot-password` takes a username or email address and sends a link to `/reset-password` to each matching account with a confirmed address. Its answer is the same whether an account matched or not. Opening the link shows the form, and the token is only used up when the form is sent, so a mail scanner that opens links can't spend it. Links work for an hour, and resetting a password signs the account out everywhere.

Tokens are stored in `EmailToken` as their SHA-256, so a copy of the database can't be used to confirm an address or reset a password. Making a new token for an account removes its older one for the same purpose.

Links start with `email.link_url`. The request's `Host` header isn't used for them, because whoever asks for a reset controls it. Password resets are off until `email.link_url` is set. An account can get a confirmation link once a minute and a reset link once every two minutes, and each address can ask for resets five times in 15 minutes.
