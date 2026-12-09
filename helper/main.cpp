// ztodo-update-helper <tag> <download folder>
//
// Run as root through pkexec by ztodo's updater (app/UpdateManager.cpp).
// Copies the release files out of the folder ztodo downloaded them to,
// verifies the copies against the signing key compiled in here, checks the
// version is newer than the installed package, and installs the copy with
// apt-get. Nothing it is given is trusted: core/UpdateInstall.hpp.
#include "UpdateInstall.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>

#include <cstdio>
#include <unistd.h>

using namespace ztodo;

namespace {

int fail(int code, const QString &why)
{
    std::fprintf(stderr, "ztodo-update-helper: %s\n", qPrintable(why));
    return code;
}

// The installed ztodo package's version, or empty.
QString installedVersion()
{
    QProcess q;
    q.start(QStringLiteral("/usr/bin/dpkg-query"),
            {QStringLiteral("--showformat=${Version}"), QStringLiteral("--show"), QStringLiteral("ztodo")});
    if (!q.waitForFinished(30000) || q.exitStatus() != QProcess::NormalExit || q.exitCode() != 0) {
        return {};
    }
    return QString::fromLatin1(q.readAllStandardOutput()).trimmed();
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.size() != 3) {
        return fail(updatehelper::BadUsage, QStringLiteral("usage: ztodo-update-helper <tag> <download folder>"));
    }
    if (::geteuid() != 0) {
        return fail(updatehelper::BadUsage, QStringLiteral("must run as root (through pkexec)"));
    }
    const QString tag = args.at(1);
    const QString from = args.at(2);

    // A fixed parent, not $TMPDIR: the environment is the caller's. mkdtemp
    // makes it owned by root, so the user can't change what is put in it.
    QTemporaryDir into(QStringLiteral("/tmp/ztodo-update-XXXXXX"));
    if (!into.isValid()) {
        return fail(updatehelper::NotVerified, QStringLiteral("couldn't create a private folder: %1").arg(into.errorString()));
    }
    // Readable (apt-get's unprivileged _apt user reads local packages), not writable.
    QFile::setPermissions(into.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                           | QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther
                                           | QFileDevice::ExeOther);

    const QString installed = installedVersion();
    if (installed.isEmpty()) {
        return fail(updatehelper::NotNewer, QStringLiteral("the ztodo package isn't installed, so there is nothing to update"));
    }
    const updatehelper::Staged staged = updatehelper::stageRelease(from, tag, installed, into.path());
    if (!staged.ok()) {
        return fail(staged.exit, staged.error);
    }
    std::printf("Verified %s, signed for %s.\n", qPrintable(staged.debPath), qPrintable(tag));
    std::fflush(stdout);

    QProcess apt;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("DEBIAN_FRONTEND"), QStringLiteral("noninteractive"));
    apt.setProcessEnvironment(env);
    apt.setProcessChannelMode(QProcess::ForwardedChannels);
    apt.start(QStringLiteral("/usr/bin/apt-get"), {QStringLiteral("install"), QStringLiteral("-y"), staged.debPath});
    if (!apt.waitForFinished(-1) || apt.exitStatus() != QProcess::NormalExit) {
        return fail(updatehelper::InstallFailed, QStringLiteral("apt-get did not finish"));
    }
    if (apt.exitCode() != 0) {
        return fail(updatehelper::InstallFailed, QStringLiteral("apt-get exited with %1").arg(apt.exitCode()));
    }
    return updatehelper::Ok;
}
