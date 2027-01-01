# ztodo

<img src="assets/icons/ztodo-256.png" alt="ztodo icon" width="128" height="128" align="right">

A [Todoist](https://todoist.com)-style to-do app for **Linux (amd64)** and
**macOS Apple Silicon**, built with C++20 and Qt 6 Widgets. Your tasks live in a
folder on **Box**, so every Mac and Linux machine you use sees the same list,
with no account or server besides Box.

**1.1.3** — Inbox, Today, Upcoming, projects, labels, priorities, subtasks,
recurring tasks, natural-language quick add, search, undo, due-time reminders, productivity stats, light and dark themes, and
signed in-app updates. The version is shown in the window title (`ztodo 1.1.3 — Today`). Release history: [CHANGELOG.md](CHANGELOG.md).

Current release: **1.1.3**

## Features

- **Quick add** in plain words, Todoist style. Type and press Enter:
  `Call mom tomorrow 5pm p1 #Family @phone`,
  `Standup every weekday 9:30am #Work`, `Pay rent every 1st p2 @bills`.
  A preview under the box shows what was recognized before you press Enter.
  - Dates: `today`, `tomorrow`, `fri`, `next mon`, `next week`, `in 3 days`,
    `nov 20`, `12/24`, `2027-01-05`, `eom`
  - Times: `5pm`, `9:30am`, `at 17:00`, `noon`
  - Repeat: `every day`, `every weekday`, `every mon and thu`, `every 2 weeks`,
    `every 15th`, `monthly`. `every!` counts from when you complete the task
    instead of from its due date.
  - End after: `every day for 7 times`, `every day 7 times`, `every day x7`,
    `every week for 4 weeks`, `weekdays for 5 days`. The task list shows which
    occurrence it is on (`↻ 2/7`), and completing the last one completes the task.
  - `p1` … `p4` priority, `#Project` (created if new; `_` for spaces), `@label`
- **Views:** Inbox, Today (overdue first), Upcoming (grouped by day), Completed,
  each project and label, and search (Ctrl+F) over titles and notes.
- **Tasks** have notes, a due date and optional time, a repeat rule, priority
  (colored circle), project, labels and subtasks. Completing a recurring task
  moves it to its next date. A repeating task can end after a number of
  occurrences (Edit Task → End after); completing its last occurrence completes it.
- **Keyboard:** Q or Ctrl+N quick add · Space complete · Enter edit ·
  Del delete · Alt+↑/↓ reorder · Ctrl+Z undo · Ctrl+1…4 views · Ctrl+Shift+P productivity · F5 sync.
- **Productivity** (View → Productivity, Ctrl+Shift+P): tasks completed today,
  this week and in the last 30 days, your day streak and longest streak, a
  14-day chart, completions by project, and how many tasks are open and overdue.
  Every completion of a recurring task counts. It is worked out on your machine
  from the synced folder, so every device shows the same history.
- **Undo** for everything: complete, delete, edit, move, projects.
- **Signed auto-update:** checks GitHub once a day (optional). On Linux it
  installs the new `.deb` through `pkexec` and a small helper that checks the
  package again as administrator before running `apt-get`; on macOS it replaces `ztodo.app`
  in place. Nothing is installed unless the release's `SHA256SUMS` carries a
  valid minisign signature from the key built into the app.
- **Reminders:** a desktop notification when a task with a time is due (optionally
  5–60 minutes before; Preferences). All-day tasks are not reminded. Each device
  reminds for itself, and reminders missed while ztodo was closed are skipped
  (ztodo has to be running). It uses a system notification; if the desktop has
  no system tray, the reminder shows in the window's status bar instead.
- **Light and dark themes** follow the system by default. If your desktop does not
  tell Qt its theme, or you just want the other one, pick **Light** or **Dark**
  under Preferences → Appearance (applies at once).
- **Font and size** under Preferences: keep the system typeface or pick one, and
  choose Small, Medium or Large. Medium is the platform default size; Small is
  2 points smaller (not below 8 pt) and Large is 2 points larger. Applies at once.

## How syncing works

ztodo never talks to Box itself. It reads and writes a normal folder, and Box
syncs that folder:

| Platform | Box client | Default data folder |
|---|---|---|
| macOS | [Box Drive](https://www.box.com/drive) | `~/Library/CloudStorage/Box-Box/ztodo` |
| Linux | [rclone](https://rclone.org/box/) `bisync` (or `mount`) | `~/Box/ztodo` |

On first start ztodo finds your Box folder and suggests `…/ztodo` inside it.
Pick the same Box folder on every device.

**Conflict-free by design.** Each device appends its changes to its own file,
`devices/<device-id>.jsonl`, and never writes anyone else's. Every device reads
all of the files and merges them field by field (the latest change to each
field wins). So two machines editing while offline never produce a Box
conflict, and edits to different fields of the same task are both kept.
Details: [docs/STORAGE.md](docs/STORAGE.md).

### Linux: syncing ~/Box with rclone

Box has no Linux client, so use rclone:

```sh
rclone config                                  # add a remote named "box" (type: box)
mkdir -p ~/Box
rclone bisync box: ~/Box --resync              # first run only
```

Then run `rclone bisync box: ~/Box` on a timer, for example with a systemd user
timer (`~/.config/systemd/user/boxsync.service` + `boxsync.timer`). If ztodo
finds `boxsync.service`, it suggests this **sync command** in Preferences:

```
systemctl --user start --no-block boxsync.service
```

ztodo runs it at startup, on **File → Sync Now** (F5), and 5 seconds after each
change, so other devices get your changes in seconds rather than at the next
timer tick. Changes from other devices show up within 15 seconds of reaching
the folder.

On macOS, Box Drive syncs by itself: leave the sync command empty.

## Install

Download from the [latest release](https://github.com/sbj-ee/ztodo/releases/latest):

- **Linux (Debian/Ubuntu, amd64):** `sudo apt install ./ztodo_<version>_amd64.deb`
- **macOS (Apple Silicon, 14+):** open `ztodo-<version>-Darwin.dmg` and drag
  `ztodo.app` to Applications and open it. Starting with 1.1.3, both the
  DMG and `ztodo.app` are signed with an Apple Developer ID certificate and
  notarized by Apple, so macOS opens the app normally. Intel Macs are not supported.

  Older releases (1.1.2 and earlier) are ad-hoc signed and not notarized. If
  macOS blocks one of those on first launch:
  - **macOS 15 (Sequoia) and later:** open ztodo once and dismiss the warning,
    then go to **System Settings → Privacy & Security**, scroll to the message
    about ztodo, click **Open Anyway** and confirm. Right-click → Open no
    longer skips this check on macOS 15.
  - **macOS 14 (Sonoma):** right-click `ztodo.app`, choose **Open**, then
    **Open** again.
  - Or, from a terminal on any version:
    `xattr -dr com.apple.quarantine /Applications/ztodo.app`

To check a download by hand:

```sh
minisign -Vm SHA256SUMS -P RWQfb7N3uguWMhJ7jsE/Z0hZ7pDWHQ9OEeWSBTlN/R5bxQ8HWSMxp/l9
sha256sum -c SHA256SUMS --ignore-missing
```

After that, **Help → Check for Updates** (or the daily check) keeps it current.

## Build

Linux (Ubuntu 24.04):

```sh
sudo apt install qt6-base-dev cmake ninja-build g++ libsodium-dev pkg-config
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/app/ztodo
cd build && cpack -G DEB           # ztodo_<version>_amd64.deb
```

macOS (Apple Silicon):

```sh
brew install qt cmake ninja libsodium pkg-config
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build
open build/app/ztodo.app
cd build && cpack -G DragNDrop     # ztodo-<version>-Darwin.dmg
```

## Files

| What | Where |
|---|---|
| Tasks (shared) | `<data folder>/devices/*.jsonl`, `<data folder>/ztodo.json` |
| Settings (this device) | `~/.config/ztodo/ztodo.ini` (macOS: `~/Library/Preferences/ztodo/ztodo.ini`) |
| Device id | `~/.config/ztodo/device-id`, tied to this machine by `device-machine`; a copy on another machine gets a new id. |
| Update state | `~/.config/ztodo/update-state.ini` |

## Releasing

Bump `project(ztodo VERSION …)` in `CMakeLists.txt`, add a `CHANGELOG.md`
entry, then tag `vX.Y.Z`. See [docs/RELEASING.md](docs/RELEASING.md).

### Apple Developer ID signing (maintainers)

Add the six secrets below as **repository secrets** in `sbj-ee/ztodo`, under
**Settings → Secrets and variables → Actions → Repository secrets**. Do not add
them to the GitHub `release` environment; that environment remains unchanged for
minisign. If any Apple secret is missing, the release workflow fails before
building the macOS package and names the missing secrets. Nothing is published.
A signing, notarization, stapling, or Gatekeeper check failure also fails the
release. Pull request and branch CI builds only use ad-hoc signing and do not
need these secrets.

| Secret | Format |
| --- | --- |
| `MACOS_CERT_P12_BASE64` | Base64 of a Developer ID Application certificate and its private key, exported as a `.p12` file |
| `MACOS_CERT_PASSWORD` | The password chosen when exporting that `.p12` file |
| `APPLE_TEAM_ID` | The 10-character Apple Developer Team ID |
| `ASC_KEY_ID` | The App Store Connect API key ID |
| `ASC_ISSUER_ID` | The App Store Connect issuer ID (a UUID) |
| `ASC_KEY_P8_BASE64` | Base64 of the downloaded `AuthKey_XXXX.p8` file |

To create them:

1. In the Apple Developer account, create a **Developer ID Application**
   certificate if you do not already have one, and install it in the login
   keychain.
2. In Keychain Access, open **login**, select **My Certificates**, expand the
   Developer ID Application certificate so its private key is included, and
   export it as a `.p12` file with a password. That password is
   `MACOS_CERT_PASSWORD`.
3. Encode the `.p12` file and copy the result:

   ```sh
   base64 -i cert.p12 | pbcopy
   ```

   Save it as `MACOS_CERT_P12_BASE64`.
4. The Team ID is shown under Membership details in the Apple Developer
   account. Save it as `APPLE_TEAM_ID`.
5. In App Store Connect, open **Users and Access > Integrations > App Store
   Connect API**, and create a key with the **Developer** role. Download the
   `AuthKey_XXXX.p8` file. Apple lets you download it only once. The key ID is
   `ASC_KEY_ID`, and the issuer ID on that page is `ASC_ISSUER_ID`.
6. Encode the `.p8` file and save it as `ASC_KEY_P8_BASE64`:

   ```sh
   base64 -i AuthKey_XXXX.p8 | pbcopy
   ```

The workflow imports the certificate into a temporary keychain, signs the
bundled libraries, Qt plugins, frameworks, and the app inside-out with the
hardened runtime, signs the DMG, submits the app and the DMG to Apple's notary
service, staples the tickets, and checks the result with `stapler` and
`spctl` before publishing. It then deletes the temporary keychain and the
decoded key files. The minisign signature on `SHA256SUMS` is unchanged, and
the checksums are computed after stapling, so they match the published DMG.

The app is signed with the hardened runtime and no additional entitlements.

## License

MIT. See [LICENSE](LICENSE).
