#pragma once

#include <QString>

namespace ztodo::updatehelper {

// Root side of the Linux in-app update: ztodo-update-helper, which the app
// starts through pkexec once the user has typed their password.
//
// The app passes the release tag and the folder it downloaded into. Both
// come from an unprivileged process, so the helper trusts neither: it copies
// SHA256SUMS, SHA256SUMS.minisig and the .deb into a folder only root can
// write, and checks the copies again there against the signing key compiled
// into the helper itself. It also refuses a version that isn't newer than the
// installed one, so an old signed release can't be replayed as a downgrade.
// Only then does it run apt-get on its own copy.

// Exit codes (pkexec itself uses 126 for a dismissed prompt, 127 for not authorised).
enum Exit : int {
    Ok = 0,
    BadUsage = 2,
    NotVerified = 3,
    NotNewer = 4,
    InstallFailed = 5,
};

// Where the .deb installs the helper.
QString installedPath();

// True if `path` looks like the helper the .deb installed: a regular file
// (not a link), executable, owned by root and writable by nobody else, in a
// folder owned by root that only root can write. pkexec runs whatever it is
// given as root, so the app checks this before asking for the password.
bool isTrustedHelper(const QString &path, QString *why = nullptr);

// The most a package may be (and, by far, a SHA256SUMS or signature).
constexpr qint64 kMaxPackageBytes = qint64(512) * 1024 * 1024;

struct Staged {
    int exit = NotVerified; // Ok, NotVerified or NotNewer
    QString debPath;        // with Ok: the verified copy in intoDir
    QString error;          // otherwise: why
    bool ok() const { return exit == Ok; }
};

// Copies the release files for `tag` from fromDir into intoDir and verifies
// the copies (see above). installedVersion: the installed package's version
// (dpkg-query), which `tag` must be newer than. intoDir must be a folder only
// the caller can write.
Staged stageRelease(const QString &fromDir, const QString &tag, const QString &installedVersion,
                    const QString &intoDir);

} // namespace ztodo::updatehelper
