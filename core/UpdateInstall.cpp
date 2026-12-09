#include "UpdateInstall.hpp"

#include "Minisign.hpp"
#include "Update.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ztodo::updatehelper {

namespace {

// Reads a regular file of at most maxBytes. Links are refused (O_NOFOLLOW),
// and so is anything that isn't a regular file (checked on the open file, so
// it can't be swapped in between): a FIFO or a device can't make the reader
// hang or read forever. O_NONBLOCK keeps opening a FIFO from blocking.
bool readRegularFile(const QString &path, qint64 maxBytes, QByteArray *out, QString *why)
{
    const QByteArray native = QFile::encodeName(path);
    const int fd = ::open(native.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        *why = QStringLiteral("%1 can't be opened (%2)").arg(path, QString::fromLocal8Bit(std::strerror(errno)));
        return false;
    }
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        ::close(fd);
        *why = QStringLiteral("%1 is not a regular file").arg(path);
        return false;
    }
    if (st.st_size > maxBytes) {
        ::close(fd);
        *why = QStringLiteral("%1 is too large").arg(path);
        return false;
    }
    QByteArray data;
    char buf[64 * 1024];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            ::close(fd);
            *why = QStringLiteral("%1 can't be read (%2)").arg(path, QString::fromLocal8Bit(std::strerror(errno)));
            return false;
        }
        if (n == 0) {
            break;
        }
        if (data.size() + n > maxBytes) { // grew while being read
            ::close(fd);
            *why = QStringLiteral("%1 is too large").arg(path);
            return false;
        }
        data.append(buf, n);
    }
    ::close(fd);
    *out = data;
    return true;
}

bool isPlainTag(const QString &tag)
{
    static const QRegularExpression ok(QStringLiteral("^v?[0-9A-Za-z.~+-]{1,64}$"));
    return ok.match(tag).hasMatch();
}

// Owned by root, and nobody else may write it.
bool rootOnlyWritable(const QFileInfo &fi)
{
    return fi.ownerId() == 0 && !(fi.permissions() & (QFileDevice::WriteGroup | QFileDevice::WriteOther));
}

} // namespace

QString installedPath()
{
    return QStringLiteral("/usr/libexec/ztodo/ztodo-update-helper");
}

bool isTrustedHelper(const QString &path, QString *why)
{
    auto fail = [why](const QString &m) {
        if (why) {
            *why = m;
        }
        return false;
    };
    const QFileInfo fi(path);
    if (!fi.exists()) {
        return fail(QStringLiteral("%1 is missing").arg(path));
    }
    if (fi.isSymLink() || !fi.isFile() || !fi.isExecutable()) {
        return fail(QStringLiteral("%1 is not an executable file").arg(path));
    }
    if (!rootOnlyWritable(fi)) {
        return fail(QStringLiteral("%1 is not owned by root, or others can change it").arg(path));
    }
    const QFileInfo dir(fi.absolutePath());
    if (!rootOnlyWritable(dir)) {
        return fail(QStringLiteral("%1 is not owned by root, or others can change it").arg(fi.absolutePath()));
    }
    return true;
}

Staged stageRelease(const QString &fromDir, const QString &tag, const QString &installedVersion,
                    const QString &intoDir)
{
    Staged r;
    auto fail = [&r](int exit, const QString &why) {
        r.exit = exit;
        r.error = why;
        return r;
    };
    const SemVer version = SemVer::parse(tag);
    if (!isPlainTag(tag) || !version.valid) {
        return fail(NotVerified, QStringLiteral("\"%1\" is not a release tag").arg(tag));
    }
    const SemVer installed = SemVer::parse(installedVersion);
    if (!installed.valid) {
        return fail(NotNewer, QStringLiteral("the installed ztodo version (\"%1\") can't be read").arg(installedVersion));
    }
    if (SemVer::compare(version, installed) <= 0) {
        return fail(NotNewer, QStringLiteral("%1 is not newer than the installed %2").arg(tag, installedVersion));
    }

    QString keyError;
    const auto key = MinisignPublicKey::parse(updateSigningPublicKey(), &keyError);
    if (!key) {
        return fail(NotVerified, QStringLiteral("the built-in signing key is unusable (%1)").arg(keyError));
    }

    const QDir from(fromDir);
    QString why;
    QByteArray sums;
    QByteArray sig;
    if (!readRegularFile(from.filePath(QStringLiteral("SHA256SUMS")), 64 * 1024, &sums, &why)
        || !readRegularFile(from.filePath(QStringLiteral("SHA256SUMS.minisig")), 4 * 1024, &sig, &why)) {
        return fail(NotVerified, why);
    }
    const MinisignResult verified = verifyMinisign(sums, sig, *key);
    if (!verified.ok) {
        return fail(NotVerified, QStringLiteral("SHA256SUMS: %1").arg(verified.error));
    }
    if (verified.trustedComment != expectedSignedComment(tag)) {
        return fail(NotVerified, QStringLiteral("SHA256SUMS is signed for \"%1\", not \"%2\"")
                                     .arg(verified.trustedComment, expectedSignedComment(tag)));
    }

    // ztodo_<version>_amd64.deb, or Debian's spelling of a prerelease (1.0.0~rc1).
    QStringList names{QStringLiteral("ztodo_%1_amd64.deb").arg(version.toString())};
    if (!version.prerelease.isEmpty()) {
        names << QStringLiteral("ztodo_%1_amd64.deb").arg(version.toString().replace(QLatin1Char('-'), QLatin1Char('~')));
    }
    QString name;
    for (const QString &n : std::as_const(names)) {
        if (QFileInfo::exists(from.filePath(n)) || QFileInfo(from.filePath(n)).isSymLink()) {
            name = n;
            break;
        }
    }
    if (name.isEmpty()) {
        return fail(NotVerified, QStringLiteral("%1 is not in %2").arg(names.first(), fromDir));
    }
    const QString expected = checksumFor(sums, name);
    if (expected.isEmpty()) {
        return fail(NotVerified, QStringLiteral("SHA256SUMS does not list %1").arg(name));
    }
    QByteArray deb;
    if (!readRegularFile(from.filePath(name), kMaxPackageBytes, &deb, &why)) {
        return fail(NotVerified, why);
    }
    // Hash the bytes held in memory, then write exactly those: what apt-get
    // reads is what was checked.
    const QString actual = QString::fromLatin1(QCryptographicHash::hash(deb, QCryptographicHash::Sha256).toHex());
    if (actual != expected) {
        return fail(NotVerified, QStringLiteral("%1 does not match its signed SHA-256").arg(name));
    }
    const QString dest = QDir(intoDir).filePath(name);
    QFile out(dest);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly) || out.write(deb) != deb.size() || !out.flush()) {
        return fail(NotVerified, QStringLiteral("couldn't write %1: %2").arg(dest, out.errorString()));
    }
    out.close();
    QFile::setPermissions(dest, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup
                                    | QFileDevice::ReadOther);
    r.exit = Ok;
    r.debPath = dest;
    return r;
}

} // namespace ztodo::updatehelper
