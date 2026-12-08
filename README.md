# Claws Mail 4.4.1 – Windows build with parallel, non-blocking mail fetch

**English** · [Deutsch](README.de.md)

An unofficial, modified Windows build of [Claws Mail](https://www.claws-mail.org/) 4.4.1.
It is meant for people who use Claws Mail on Windows every day and were tired of a
frozen window whenever mail is fetched from many accounts, or of error dialogs
popping up all the time. Many more bugs are fixed as well, see below.

<p align="center">
  <img src="docs/img/build-tab-en.png" alt="Help > About > Build tab" width="640">
</p>

> **No support, no warranty.** This is a private project, shared as a service to
> other Windows users. It was built with AI assistance ("vibecoded" with Claude)
> and is used daily by its author, but it is **not** an official Claws Mail release
> and has had no review by the Claws Mail team. Use it at your own risk, keep
> backups of your mail folders, and do not report problems with this build to
> the Claws Mail project.

## What is different

### New

- **Mail fetch:** POP3 accounts are checked in parallel and in the background,
  4 at a time by default, at most 2 per server. The program stays usable
  meanwhile.
- **Servers that keep failing** are skipped by the automatic check for 30 minutes.
- **Quiet error handling.** Fetch errors no longer open dialogs. Instead, the
  envelope in the tray icon turns light red and blinks. It goes back to normal
  when you open the problem report from the tray menu, open the log window or
  click the icon.
- **No password dialogs** during the automatic check.
- **Native Windows tray icon** with a fixed identity, so Windows 11 remembers
  "always show". It shows a closed envelope when there is no new mail and an
  open envelope with a letter when there is, blinks on new mail and uses a
  native context menu. A click shows or hides the window, like the taskbar. The
  taskbar icon shows the same state.
- **Header pane:**
  - The **date** is shown next to the subject.
  - **"Delivered to:"** is shown next to *To:*. It is the address the receiving
    server actually delivered the mail to (Envelope-To / Delivered-To). The
    *To:* line is written by the sender and can say anything, so this exposes
    Bcc spam like `To: Recipients <someone@example.in>`.
  - **Double-click** a field (From, To, Subject, Date, Delivered to) to select
    the whole field and copy it.
- **Ctrl+C now works everywhere**: in the header pane as well as in the message
  text and in a separate message window.
- **Build tab** under *Help → About*, in English and German, listing all changes.

<p align="center">
  <img src="docs/img/tray-menu-en.png" alt="Tray icon menu" width="360">
</p>

### Bug fixes

- Connecting on Windows blocked the user interface (synchronous DNS and
  connect, no timeout).
- TLS handshake: a busy-wait loop and `pthread_cancel` were replaced, and there
  is now a real timeout.
- Socket leak: failed connections left sockets open, which made Claws hang on
  exit.
- STARTTLS: possible crash on abort, and 100 % CPU while waiting.
- Memory leak in the MH folder scan, plus needless full scans after every
  delivery.
- Cache files are now replaced atomically, and write errors are detected.
- Quitting during a fetch now filters and saves cleanly.
- Plugins from another Claws installation that shares the configuration are
  replaced by this build's own. Plugin paths are case-insensitive.
- Message list: column headers were cut off after horizontal scrolling ("Fro"
  instead of "From").
- Message list: resizing a column in a non-maximized window made it jump to the
  right, because the mouse position was read in screen instead of list
  coordinates.
- Ctrl+C in the message text did nothing after a background fetch had refreshed
  the folder, and in a separate message window it copied from the main window.
- The spell checker did not find its dictionaries (enchant path).
- The mouse stayed captured after moving the window during a fetch.
- `memmem()` was missing on Windows, so 4.4.1 did not build.

### Security

- **Link scheme filter (Windows).** Links from mails, HTML, PDF and invitations
  are only opened for `http(s)`, `ftp(s)`, `sftp`, `webcal(s)` and `mailto`.
  Before this change, any scheme was passed to Windows: `file://\\server\…`
  could leak the Windows login hash, and `search-ms:`, `ms-msdt:` and others
  could start programs. Unicode links now arrive unaltered.
- **POP3:** a negative or empty `LAST` reply from a server caused a memory access
  outside the buffer.

## Settings

The new options live in `clawsrc`, section `[Common]`, and can be changed there
while Claws Mail is closed:

| Key | Default | Meaning |
|---|---|---|
| `inc_max_parallel` | 4 | Accounts fetched at the same time |
| `inc_max_per_host` | 2 | Connections per server at the same time |
| `inc_host_fail_threshold` | 2 | Failures before a server is skipped |
| `inc_host_backoff_mins` | 30 | Minutes a failing server is skipped |
| `inc_error_popup` | 0 | 1 = open the error dialog automatically (upstream behavior) |

- **Language:** Claws follows the Windows display language. To override it, put
  `set LANG=en_US` or `set LANG=de_DE` in a start script before
  `claws-mail.exe`.
- **Header and column names:** to translate them, use *Configuration →
  Preferences → Other → Miscellaneous → Translate header names*.
- **`CLAWS_LOCK_PORT`** (environment variable): runs a separate instance next
  to a running one, for example for testing.

## Download

Ready-to-run builds, when available, are attached to the
[Releases](../../releases). Unpack the ZIP into its own folder and start
`claws-mail.exe`. An existing Claws Mail configuration (`%APPDATA%\Claws-mail`)
is used as is, so **back it up first**.

The program is not code-signed. On first start Windows SmartScreen may show
"Windows protected your PC": click *More info → Run anyway*. Microsoft
Defender may also take a while to scan the new files on the first start.
Compare the ZIP with `SHA256.txt` from the release if you want to be sure it
is unaltered.

## Building it yourself

This repository is a fork of the official Claws Mail Git repository
(git.claws-mail.org). It contains the complete upstream history up to the
4.4.1 release, plus two commits on top, so you can see exactly what was
changed:

1. The Windows build fix (`memmem`).
2. All changes of this build.

Compare with upstream: `git diff 4.4.1 main`.

The build uses MSYS2 (UCRT64):

1. Install [MSYS2](https://www.msys2.org/). Then install the UCRT64 toolchain
   and the GTK3, GnuTLS, enchant, poppler and librsvg packages.
2. Build the dependencies that are not packaged for UCRT64 (libetpan, ytnef):
   `windows/scripts/build-deps.sh`.
3. Run `./autogen.sh` once (needs autoconf, automake, libtool, gettext,
   bison and flex from MSYS2), because a Git checkout has no `configure`.
4. Run `windows/scripts/build.sh par all`, then `windows/scripts/dist.sh par`.

The scripts contain paths from the author's machine (`/c/dev`, RAM disk `D:`).
Adjust them at the top of each script.

If you would rather start from the official tarball, `windows/patches/`
contains the same changes as two patch files (`patch -p1`).

## Upstream and thanks

- **Claws Mail:** <https://www.claws-mail.org/>. The source is in the official
  Git repository at <https://git.claws-mail.org/>. Bugs in Claws Mail itself
  belong in the [Claws Mail Bugzilla](https://www.claws-mail.org/bugzilla/index.cgi).
- Many thanks to the **Claws Mail team** and to Hiroyuki Yamamoto (Sylpheed) for
  more than 20 years of a fast, honest mail client.
- Thanks to the **MSYS2** project, and to the authors of GTK, GLib, GnuTLS,
  libetpan, enchant and all the other libraries this build is made of.
- The changes were developed with **Claude** (Anthropic) as a coding assistant.

## License

Claws Mail is licensed under the **GNU General Public License v3 or later**. The
patches and scripts in this repository are released under the same license.
See [COPYING](COPYING).

This program is distributed in the hope that it will be useful, but **without
any warranty**; without even the implied warranty of merchantability or fitness
for a particular purpose.
