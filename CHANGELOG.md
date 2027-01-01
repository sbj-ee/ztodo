# Changelog

All notable changes to ztodo. The version is the single
`project(ztodo VERSION x.y.z)` in `CMakeLists.txt`; every change bumps it
([semantic versioning](https://semver.org/)) and adds an entry here. Releases
are tagged `vX.Y.Z`, built and published by `.github/workflows/release.yml`,
and signed with minisign (see [docs/RELEASING.md](docs/RELEASING.md)).

## 1.1.3 — 2026-12-31

### Changed
- macOS release DMGs and the app inside them are signed with an Apple Developer ID certificate and notarized by Apple. The release fails if any required Apple signing secret is missing; minisign signing and the in-app updater are unchanged. There are no app feature changes.

## 1.1.2 — 2026-12-28

### Fixed
- Clearing the search box returns each window to the view that window was showing before the search.
- Changing a subtask's project in the Edit Task dialog detaches it from a parent in another project, as moving it with Move To does. Its own subtasks still move with it.
- Switching the data folder starts the clock from the new folder's changes, not from the previous folder's latest timestamp.
- Tasks that tie on priority, time and manual order are listed in the same order on every device (ties are broken by id).
- Reopening a finished count-limited task by raising its occurrence limit clears its completion time, as reopening it normally does.
- If a new task can't be saved, the project and labels that quick add had just created for it are removed again.
- Pressing Sync Now (F5) again restarts the reloads that follow it instead of scheduling more.

### Security
- The updater downloads at most 64 KiB of `SHA256SUMS` and 4 KiB of `SHA256SUMS.minisig`, the limits the installer already applies, and reads no more than that back into memory.
- The test-only overrides for the update download host and signing key are no longer built into release builds.

### Changed
- Deleting a project asks for confirmation with its open and completed tasks counted separately, for example "its 2 open tasks and 1 completed task".
- docs/STORAGE.md notes that the log is also compacted every 6 hours while ztodo runs, and the comment on `Op::kind` lists `completion`.

## 1.1.0 — 2026-12-25

### Added
- **Repeating tasks can end after a set number of occurrences**, for example a daily "morning checks" for a week of on-call. In quick add, put the limit right after the repeat rule: `every day for 7 times`, `every day 7 times`, `every day for 7 occurrences`, `every day x7` (`x 7`, `×7`), or a matching unit such as `every day for 7 days`, `every week for 4 weeks`, `every month for 3 months` and `weekdays for 5 days`. The preview shows it next to the rule (`↻ every day · 7 times`).
- The Edit Task dialog has an **End after** box under Repeat: *Unlimited*, or how many occurrences in all. A limit typed in the Repeat field moves into that box. The box says which occurrence the task is on (`on occurrence 2/7`).
- The task list shows the occurrence an open count-limited task is on next to the repeat mark (`↻ 2/7`).
- Completing occurrences before the last moves the task to its next date as before. Completing the last one marks the task completed instead. Undo puts back the date and the count, and undoing the last one reopens the task on its last occurrence. Reopening a finished count-limited task also puts it back on its last occurrence. Productivity counts every occurrence, the last one included.
- Editing the limit: lowering it to the occurrences already done (or fewer) completes the task when saved; raising it above them on a finished task lets it go on. Clearing the limit, or the repeat rule, makes the task unlimited again.
- Stored as two optional task fields, `recurLimit` and `recurDone`, written only for tasks with a limit, so existing logs and older versions are unaffected (see docs/STORAGE.md).

## 1.0.5 — 2026-12-09

### Security
- **The Linux updater now verifies the package again as administrator.** Before, ztodo checked the package's signature and SHA-256 as you, then handed its path to `pkexec apt install`. Another program running as you could swap the file in the moment between the check and the install, and your password would then install that file as root. Now `pkexec` runs a small helper shipped in the `.deb` (`/usr/libexec/ztodo/ztodo-update-helper`). It copies the files into a folder only root can write, checks the copies from the signature up against its own built-in key, refuses any version that isn't newer than the one installed (so an old signed release can't be replayed as a downgrade), and only then runs `apt-get` on its copy. ztodo only hands the password prompt to a helper owned by root that nobody else can change.
- **Downloads are capped** at the size the release lists for each file (and 512 MiB), so a misbehaving server can't fill the disk.

### Changed
- Installs use `apt-get`, whose behaviour and exit codes are stable for scripts, instead of `apt`.
- This device's log is compacted every 6 hours while ztodo runs, not only at startup, so a ztodo left open for weeks keeps its log small.
- Edits that touch a task and its subtasks, or several siblings (delete, move to another project, reorder), live in one tested module (`core/TaskOps`) instead of the main window.
- The comment on `newId()` gave its randomness as 128 bits; it is 76.

### Added
- Tests for the task operations, the helper's verification (tampered package, wrong key, another tag's signature, downgrade, links and FIFOs), the helper ownership check, the download size cap and periodic compaction. CI checks that the `.deb` ships the helper root-owned in a 0755 folder.

## 1.0.4 — 2026-12-09

### Fixed
- **Deleting a task that was its own parent hung ztodo.** A task whose parent is itself (possible in a log synced from another device, through corruption or a bad write) is shown at the top level, but deleting it walked its subtasks forever while building the undo step. Deleting now uses the same loop-safe walk as the store (`Store::subtree()`), and so does moving a task's subtasks to another project.
- **Tasks in a parent loop vanished from the Inbox and projects.** Two tasks that were each other's parent had no top-level task above them, so the nested views skipped both. They are now shown at the top level.
- **Moving a task past tasks with equal order could fail.** Tasks with the same order value (added on two devices at once) are shown by id, and the old 0.001 nudge could leave the task where it was or move it past a third one. When values tie, the siblings now get distinct values in the new order.
- **Disk full during an update download was reported as a checksum mismatch**, which reads like tampering. Write errors are now caught and reported as such, and the partial file is removed.
- Moving a task, and editing a task whose subtasks follow it to another project, now refresh the window once instead of once per changed task.

### Added
- Store, view and UI tests for parent loops, tied orders and batched edits; downloader tests against a local mock release server, including a failed write.

## 1.0.3 — 2026-12-01

### Fixed
- **A device's tasks could stay missing until a restart.** If another device's log couldn't be opened once (for example a Box Drive placeholder that failed to download), ztodo still recorded its size and time, so it skipped that file until it changed again. A device that had stopped writing stayed invisible. Now an unreadable log is tried again on every reload.
- **Two Macs could end up sharing one log.** The device id lives in the config folder, which Migration Assistant or a restored backup copies to a new machine. Both machines then appended to the same log and some of their edits went unseen. The id is now tied to the machine it was made on (a hash of the machine's unique id in `device-machine`), and a copy on another machine gets a new id. An id from before this version is adopted by the first machine that runs 1.0.3 with it.
- **Undoing a date change lost a monthly task's day.** Undoing an edit or "Change Date" on a task that repeats on the 31st (shown on the 28th in February) put the date back but reset its day to the 28th, so it stayed there. Undo now restores the anchor day with the date.

### Added
- Store tests for an unreadable log, the machine-bound device id, and undo of a date change on a month-end task.

## 1.0.2 — 2026-11-25

### Fixed
- **Dialogs were hard to see over the main window.** Every dialog (Help → Check for Updates, Preferences, Edit Task, confirmations) had exactly the window's background colour, so on desktops that draw no strong frame or shadow it blended into the window behind it. Dialogs now have a surface of their own: a lighter grey in dark mode, a slightly darker grey in light mode, with buttons kept distinct from it. It follows theme changes, including while a dialog is open. The native macOS style is left as it is.

### Added
- A UI test that a dialog's background differs clearly from the main window's in both themes and after a switch.

## 1.0.1 — 2026-11-25

### Fixed
- **Monthly tasks drifted to the 28th.** A task repeating `every month` from the 31st moved to Feb 28 and then stayed on the 28th for good (Mar 28, Apr 28, …); the 29th and 30th drifted the same way, as did a yearly task on Feb 29. Each task now remembers the day it repeats on (a new `anchor` field in the log, written with every date change), so it goes Jan 31 → Feb 28 → Mar 31 → Apr 30 → May 31, and Feb 29 returns in leap years. Setting a date by hand makes that day the new one. Tasks already on the 28th after drifting stay there until you set their date once. Devices still on 1.0.0 ignore the new field and keep the old behaviour; a date they change is never pulled to another day.

### Added
- Recurrence and Store tests for month-end and leap-day dates, and fuzz checks with an anchor day.

## 1.0.0 — 2026-11-25

The first stable release. The data folder format is unchanged (`ztodo.json` version 1), so 0.x devices on the same folder keep working alongside it.

### Fixed
- **A task could disappear from every list after a sync.** If one device deleted a project while another, offline, added or moved a task into it, the merged task pointed at a project that no longer existed: it showed in no project and not in the Inbox (only in Today, Upcoming or search, if at all), with a blank project name. Such a task now reads as an Inbox task on every device. Nothing is rewritten, so undoing the project's deletion puts the task back in it.
- Reopening a completed task that has a repeat rule was offered as "Undo Complete" instead of "Undo Reopen". The window now uses the same test as completing does: only an open task with a repeat rule ztodo understands moves to its next date.

### Added
- A Store test for the deleted-project case above.

## 0.5.0 — 2026-11-19

### Added
- **Productivity stats** (View → Productivity, Ctrl+Shift+P): completed today, this week and in the last 30 days, the current and longest day streak, a 14-day chart, completions by project, the best day, and open/overdue counts. The window updates live, including changes synced from other devices. It is all worked out locally from the data folder.
- Every completion is now recorded as a `completion` entry in the device log (docs/STORAGE.md), so each completion of a recurring task counts, not just the latest. Reopening or undoing a completion removes its entry. Devices still on 0.4.x skip these lines and are otherwise unaffected. History from before this version comes from each task's completion time, so a recurring task contributes only its most recent earlier completion.
- `tests/tst_stats`, plus Store and UI tests for completion entries.

## 0.4.2 — 2026-11-19

### Fixed
- **A single far-future timestamp in a synced log could stop all later edits from saving, on every device.** Every device moved its clock up to the highest timestamp it read. A line with the largest possible timestamp (from corruption, or anyone with write access to the Box folder) made the next write's timestamp overflow, and readers then rejected every write from that point on. Timestamps above 2^53 are now skipped, and a device's clock only follows timestamps up to a year ahead of its wall clock. Merging is unchanged. Found by the new log fuzzer.
- Two projects with the same name and position (for example `#Work` quick-added on two devices while offline), or two labels whose names differ only in case, could be listed in a different order on each device. Quick add then filed `#Work` tasks under a different project on each device. Ties now break on the id, so every device picks the same one. Found by the new merge test.

### Added
- `tests/tst_merge`: randomized checks that merging gives the same result whatever order, duplication or split of the logs, and that compaction never changes it, against a plain last-writer-wins model.
- `fuzz/`: libFuzzer harnesses for the device-log reader (including a compaction check), the quick-add, date and recurrence parsers, and the updater's release JSON, `SHA256SUMS`, minisign signature and version parsing. Their seed corpus runs as tests in every build; a new CI job fuzzes each for 2 minutes.

## 0.4.1 — 2026-11-19

### Fixed
- README: the macOS first-launch steps. Right-click → Open no longer gets past Gatekeeper on macOS 15 (Sequoia) and later; the README now gives the System Settings → Privacy & Security → **Open Anyway** steps, the macOS 14 steps, and an `xattr` one-liner.
- SPEC.md said version 0.3.0. `scripts/check-version.sh` now also checks the SPEC.md version line, so it can't fall behind again.

### Added
- `-DZTODO_SANITIZE=ON` builds with AddressSanitizer and UndefinedBehaviorSanitizer. A new CI job runs the whole test suite that way on Linux, with leak checking.

## 0.4.0 — 2026-11-19

### Added
- **Font setting** (Preferences → Font and Size): choose a typeface, or keep the system default, and pick Small, Medium or Large. Medium is the platform default size (the look before this setting existed); Small is 2 points smaller (not below 8 pt) and Large is 2 points larger. It applies immediately, no restart.

## 0.3.1 — 2026-11-18

### Fixed
- The Edit Task dialog showed a literal '&' in the Due and Repeat labels. Those labels now have buddy widgets, so the mnemonic is underlined instead of drawn as text.

## 0.3.0 — 2026-11-18

### Added
- **Appearance setting** (Preferences → Appearance): follow the system, or force Light or Dark. It applies immediately, no restart. Useful on Linux desktops that don't report a dark theme to Qt.

### Fixed
- The sidebar and task list now re-colour when the theme changes while ztodo is running (including when the desktop itself switches), instead of keeping the colours they were created with.
- Due-date colours (overdue, today, tomorrow, this week) are lighter on a dark background, so the date under a selected task stays readable.

## 0.2.0 — 2026-11-18

### Added
- **Reminders:** a desktop notification when a task with a due time is due, optionally 5–60 minutes early (Preferences → Remind me). Fires once per due moment, skips reminders more than 10 minutes late (no burst at startup), and fires again when a task is rescheduled or a recurring task moves on.

### Changed
- Much faster with large lists: the task, project and label lists and the subtask index are cached until the data changes, instead of being rebuilt on every call (the main window called them in loops).
- Deleting a task with subtasks, a project, and Undo now each refresh the window once instead of once per item.
- Log files are read incrementally: only lines appended since the last scan are parsed. A rewritten (compacted) log is detected and read in full, so nothing is missed.
- Internal: the undo history is now `core/UndoStack` (no widgets, unit-tested), and the sidebar/project/label code moved from `MainWindow.cpp` to `MainWindowNav.cpp`.

## 0.1.3 — 2026-11-12

### Fixed
- The sidebar (Inbox, Today, Upcoming, Completed, projects, labels) was empty when ztodo opened and only appeared after the first change. It is now filled when the window opens.

### Changed
- Higher-contrast sidebar: a background distinct from the task pane with a divider line, darker (light theme) or brighter (dark theme) section headers, counts and "Add project" (7:1 or better against the sidebar, up from about 3.4:1), a stronger selection highlight and a bold name for the selected view.

## 0.1.2 — 2026-11-12

### Added
- The window title shows the running version and the current view: `ztodo 0.1.2 — Today`.

## 0.1.1 — 2026-11-12

### Fixed
- The menu bar was missing on Linux desktops running a global-menu service (for example a GNOME app-menu extension): Qt handed the menus to that service and hid the in-window bar, so Preferences couldn't be reached. The menu bar now always stays in the window on Linux (macOS keeps its native menu bar).

### Added
- A **Settings** menu: Preferences… (Ctrl+,), Change Data Folder…, Sync Command…, a "Check for Updates at Startup" toggle, Open Data Folder, and Open Settings File Location. Preferences used to be under File.

## 0.1.0 — 2026-11-12

First version.

### Added
- Todoist-style views: Inbox, Today (overdue first), Upcoming (by day), Completed, projects, labels and search.
- Quick add in natural language: dates, times, repeat rules, `p1`–`p4`, `#project`, `@label`, with a live preview.
- Tasks with notes, due date and time, repeat rules (`every!` repeats from completion), priority, project, labels and subtasks; manual ordering in the Inbox and projects.
- Undo for every change.
- Storage in a Box-synced folder: one append-only log per device, merged last-writer-wins per field, so syncing never produces conflicts. Optional sync command (e.g. an rclone bisync unit) after changes.
- Signed auto-update from GitHub releases: `pkexec apt install` on Linux, in-place `ztodo.app` replacement on macOS.
- Green Zorro "Z" app icon matching zterminal.
