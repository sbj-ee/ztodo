// Auto-update logic: versions, release JSON, trusted URLs, checksums, minisign.
#include "Minisign.hpp"
#include "Sodium.hpp"
#include "Update.hpp"
#include "UpdateChecker.hpp"
#include "UpdateInstall.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

#include <sodium.h>

#if defined(Q_OS_UNIX)
#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>
#endif

// The library's test hooks are weak defaults; the test binary supplies the
// strong definitions, so release builds carry no setter.
namespace ztodo {
namespace {
QString g_testAssetBase;
QString g_testSigningKey;
} // namespace

QString testReleaseAssetBase()
{
    return g_testAssetBase;
}

void setReleaseAssetBaseForTests(const QString &base)
{
    g_testAssetBase = base;
}

QString testUpdateSigningPublicKey()
{
    return g_testSigningKey;
}

void setUpdateSigningPublicKeyForTests(const QString &base64)
{
    g_testSigningKey = base64;
}
} // namespace ztodo

using namespace ztodo;

namespace {
// A minisign-format key pair and signer, built with libsodium, so the tests
// don't need the minisign tool.
struct TestSigner {
    unsigned char pk[crypto_sign_PUBLICKEYBYTES];
    unsigned char sk[crypto_sign_SECRETKEYBYTES];
    QByteArray keyId = QByteArray("\x01\x02\x03\x04\x05\x06\x07\x08", 8);

    TestSigner() { crypto_sign_keypair(pk, sk); }

    QString publicKey() const
    {
        return QString::fromLatin1(
            (QByteArray("Ed") + keyId + QByteArray(reinterpret_cast<const char *>(pk), sizeof pk)).toBase64());
    }

    QByteArray sign(const QByteArray &msg, const QByteArray &trusted) const
    {
        unsigned char hash[crypto_generichash_BYTES_MAX];
        crypto_generichash(hash, sizeof hash, reinterpret_cast<const unsigned char *>(msg.constData()),
                           std::size_t(msg.size()), nullptr, 0);
        unsigned char sig[crypto_sign_BYTES];
        crypto_sign_detached(sig, nullptr, hash, sizeof hash, sk);
        const QByteArray sigBytes(reinterpret_cast<const char *>(sig), sizeof sig);
        const QByteArray global = sigBytes + trusted;
        unsigned char gsig[crypto_sign_BYTES];
        crypto_sign_detached(gsig, nullptr, reinterpret_cast<const unsigned char *>(global.constData()),
                             std::size_t(global.size()), sk);
        return "untrusted comment: test\n" + (QByteArray("ED") + keyId + sigBytes).toBase64() + "\ntrusted comment: "
            + trusted + "\n" + QByteArray(reinterpret_cast<const char *>(gsig), sizeof gsig).toBase64() + "\n";
    }
};

// Serves fixed bodies over HTTP/1.0 on 127.0.0.1, one request per connection.
class MockReleaseServer : public QObject {
public:
    QHash<QString, QByteArray> files; // path -> body

    bool listen()
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *sock = m_server.nextPendingConnection()) {
                connect(sock, &QTcpSocket::readyRead, sock, [this, sock] {
                    m_requests[sock] += sock->readAll();
                    if (!m_requests[sock].contains("\r\n\r\n")) {
                        return;
                    }
                    const QList<QByteArray> first = m_requests.take(sock).split('\n').first().split(' ');
                    const QString path = first.size() > 1 ? QString::fromLatin1(first.at(1)) : QString();
                    const auto it = files.constFind(path);
                    const QByteArray body = it != files.cend() ? *it : QByteArray("not found");
                    sock->write((it != files.cend() ? "HTTP/1.0 200 OK\r\n" : "HTTP/1.0 404 Not Found\r\n")
                                + QByteArray("Content-Type: application/octet-stream\r\nContent-Length: ")
                                + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    sock->disconnectFromHost();
                });
                connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });
        return m_server.listen(QHostAddress::LocalHost);
    }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()); }

private:
    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_requests;
};

// A signed release v9.0.0 whose package is `package`, served by `server`.
ReleaseInfo serveRelease(MockReleaseServer &server, const TestSigner &signer, const QByteArray &package)
{
    ReleaseInfo r;
    r.tag = QStringLiteral("v9.0.0");
    r.version = SemVer::parse(r.tag);
    // Both platforms' package names, so the test runs on Linux and macOS.
    const QStringList pkgNames{QStringLiteral("ztodo_9.0.0_amd64.deb"), QStringLiteral("ztodo-9.0.0-Darwin.dmg")};
    QByteArray sums;
    for (const QString &n : pkgNames) {
        sums += QCryptographicHash::hash(package, QCryptographicHash::Sha256).toHex() + "  " + n.toUtf8() + "\n";
    }
    QHash<QString, QByteArray> bodies;
    for (const QString &n : pkgNames) {
        bodies.insert(n, package);
    }
    bodies.insert(QStringLiteral("SHA256SUMS"), sums);
    bodies.insert(QStringLiteral("SHA256SUMS.minisig"), signer.sign(sums, expectedSignedComment(r.tag).toUtf8()));
    for (auto it = bodies.cbegin(); it != bodies.cend(); ++it) {
        const QString path = QStringLiteral("/download/") + r.tag + QLatin1Char('/') + it.key();
        server.files.insert(path, it.value());
        r.assets << ReleaseAsset{it.key(), server.base() + path, it.value().size()};
    }
    return r;
}
// A downloaded release for updatehelper::stageRelease(): SHA256SUMS signed
// for `signedTag`, its signature, and ztodo_<version>_amd64.deb.
void writeReleaseFolder(const QString &dir, const TestSigner &signer, const QString &version,
                        const QString &signedTag, const QByteArray &package)
{
    const QString deb = QStringLiteral("ztodo_%1_amd64.deb").arg(version);
    const QByteArray sums =
        QCryptographicHash::hash(package, QCryptographicHash::Sha256).toHex() + "  " + deb.toUtf8() + "\n";
    auto put = [&dir](const QString &name, const QByteArray &bytes) {
        QFile f(QDir(dir).filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(bytes);
    };
    put(QStringLiteral("SHA256SUMS"), sums);
    put(QStringLiteral("SHA256SUMS.minisig"), signer.sign(sums, expectedSignedComment(signedTag).toUtf8()));
    put(deb, package);
}
} // namespace

class TstUpdate : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(ensureSodium()); }

    void semver()
    {
        QVERIFY(isNewerVersion("v0.2.0", "0.1.9"));
        QVERIFY(isNewerVersion("1.0.0", "1.0.0-rc.1"));
        QVERIFY(!isNewerVersion("v0.1.0", "0.1.0"));
        QVERIFY(!isNewerVersion("garbage", "0.1.0"));
        QVERIFY(SemVer::parse("1.0.0-rc.2") < SemVer::parse("1.0.0-rc.10"));
    }

    void releaseJson()
    {
        const QString base = "https://github.com/sbj-ee/ztodo/releases/download/v0.2.0/";
        QJsonArray assets;
        for (const QString &name : {QString("ztodo_0.2.0_amd64.deb"), QString("ztodo-0.2.0-Darwin.dmg"),
                                    QString("SHA256SUMS"), QString("SHA256SUMS.minisig")}) {
            assets.append(QJsonObject{{"name", name}, {"browser_download_url", base + name}, {"size", 10}});
        }
        const QJsonObject rel{{"tag_name", "v0.2.0"},
                              {"name", "ztodo 0.2.0"},
                              {"html_url", "https://github.com/sbj-ee/ztodo/releases/tag/v0.2.0"},
                              {"assets", assets}};
        const QByteArray json = QJsonDocument(rel).toJson();
        const auto r = ReleaseInfo::fromJson(json);
        QVERIFY(r);
        QCOMPARE(r->versionString(), QString("0.2.0"));
        QVERIFY(r->debAsset());
        QVERIFY(r->dmgAsset());
        QVERIFY(r->packageAsset());
        QVERIFY(r->checksumAsset());
        QVERIFY(r->signatureAsset());
        QVERIFY(isTrustedReleasePageUrl(r->htmlUrl));
        for (const ReleaseAsset &a : r->assets) {
            QVERIFY(isTrustedAssetUrl(a.url, r->tag, a.name));
        }
        QVERIFY(!ReleaseInfo::fromJson("{}"));
        QVERIFY(!ReleaseInfo::fromJson("not json"));
    }

    void untrustedUrls()
    {
        QVERIFY(!isTrustedAssetUrl("https://evil.example/sbj-ee/ztodo/releases/download/v1/x.deb", "v1", "x.deb"));
        QVERIFY(!isTrustedAssetUrl("https://github.com/sbj-ee/zterminal/releases/download/v1/x.deb", "v1", "x.deb"));
        QVERIFY(!isTrustedAssetUrl("https://github.com/sbj-ee/ztodo/releases/download/v1/../x.deb", "v1", "../x.deb"));
        QVERIFY(!isTrustedReleasePageUrl("https://github.com/sbj-ee/zterminal/releases/tag/v1"));
        QVERIFY(isTrustedAssetRedirect(QUrl("https://release-assets.githubusercontent.com/x")));
        QVERIFY(!isTrustedAssetRedirect(QUrl("http://release-assets.githubusercontent.com/x")));
    }

    void checksum()
    {
        QTemporaryDir tmp;
        const QString path = tmp.filePath("ztodo_0.2.0_amd64.deb");
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("package bytes");
        f.close();
        const QString sha = sha256OfFile(path);
        const QByteArray sums = (sha + "  ztodo_0.2.0_amd64.deb\n").toLatin1();
        QVERIFY(verifyChecksum(path, sums, "ztodo_0.2.0_amd64.deb").ok());
        QCOMPARE(verifyChecksum(path, sums, "other.deb").status, ChecksumResult::Status::NotListed);
        const QByteArray bad = QByteArray(64, 'a') + "  ztodo_0.2.0_amd64.deb\n";
        QCOMPARE(verifyChecksum(path, bad, "ztodo_0.2.0_amd64.deb").status, ChecksumResult::Status::Mismatch);
    }

    void minisign()
    {
        TestSigner s;
        const auto key = MinisignPublicKey::parse(s.publicKey());
        QVERIFY(key);
        const QByteArray msg = "abc  ztodo_0.2.0_amd64.deb\n";
        const QByteArray trusted = expectedSignedComment("v0.2.0").toUtf8();
        const QByteArray sig = s.sign(msg, trusted);
        const MinisignResult ok = verifyMinisign(msg, sig, *key);
        QVERIFY2(ok.ok, qPrintable(ok.error));
        QCOMPARE(ok.trustedComment, QString("ztodo v0.2.0 SHA256SUMS"));
        // Tampered message, tampered trusted comment, other key: all refused.
        QVERIFY(!verifyMinisign(msg + "x", sig, *key).ok);
        QByteArray altered = sig;
        altered.replace("ztodo v0.2.0", "ztodo v9.9.9");
        QVERIFY(!verifyMinisign(msg, altered, *key).ok);
        TestSigner other;
        QVERIFY(!verifyMinisign(msg, sig, *MinisignPublicKey::parse(other.publicKey())).ok);
    }

    void downloadVerifiesPackage()
    {
        MockReleaseServer server;
        QVERIFY(server.listen());
        TestSigner signer;
        setUpdateSigningPublicKeyForTests(signer.publicKey());
        setReleaseAssetBaseForTests(server.base());
        const QByteArray package(64 * 1024, 'p');
        const ReleaseInfo r = serveRelease(server, signer, package);
        QTemporaryDir dir;
        UpdateDownloader dl;
        QSignalSpy done(&dl, &UpdateDownloader::finished);
        dl.start(r, dir.path());
        QVERIFY(done.wait(10000));
        setReleaseAssetBaseForTests({});
        setUpdateSigningPublicKeyForTests({});
        QVERIFY2(done.at(0).at(0).toBool(), qPrintable(done.at(0).at(2).toString()));
        QFile f(done.at(0).at(1).toString());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), package);
    }

    // A package that can't be written (disk full) must say so, not report a
    // checksum mismatch, which reads as tampering.
    void downloadReportsWriteFailure()
    {
#if !defined(Q_OS_UNIX)
        QSKIP("needs RLIMIT_FSIZE");
#else
        MockReleaseServer server;
        QVERIFY(server.listen());
        TestSigner signer;
        setUpdateSigningPublicKeyForTests(signer.publicKey());
        setReleaseAssetBaseForTests(server.base());
        const ReleaseInfo r = serveRelease(server, signer, QByteArray(256 * 1024, 'p'));
        QTemporaryDir dir;
        UpdateDownloader dl;
        QSignalSpy done(&dl, &UpdateDownloader::finished);
        // Files can grow to 4 KiB: SHA256SUMS and its signature fit, the
        // package doesn't. write() then fails with EFBIG, as on a full disk.
        rlimit old{};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &old), 0);
        const auto oldHandler = std::signal(SIGXFSZ, SIG_IGN);
        rlimit small = old;
        small.rlim_cur = 4096;
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &small), 0);
        dl.start(r, dir.path());
        const bool finished = done.wait(10000);
        setrlimit(RLIMIT_FSIZE, &old);
        std::signal(SIGXFSZ, oldHandler);
        setReleaseAssetBaseForTests({});
        setUpdateSigningPublicKeyForTests({});
        QVERIFY(finished);
        QVERIFY(!done.at(0).at(0).toBool());
        const QString error = done.at(0).at(2).toString();
        QVERIFY2(error.contains(QStringLiteral("disk full")), qPrintable(error));
        QVERIFY2(!error.contains(QStringLiteral("checksum")), qPrintable(error));
        QVERIFY(QDir(dir.path()).entryList({QStringLiteral("ztodo*")}, QDir::Files).isEmpty()); // partial file removed
#endif
    }

    void downloadStopsAtListedSize()
    {
        MockReleaseServer server;
        QVERIFY(server.listen());
        TestSigner signer;
        setUpdateSigningPublicKeyForTests(signer.publicKey());
        setReleaseAssetBaseForTests(server.base());
        ReleaseInfo r = serveRelease(server, signer, QByteArray(64 * 1024, 'p'));
        for (ReleaseAsset &a : r.assets) {
            if (a.name.endsWith(QLatin1String(".deb")) || a.name.endsWith(QLatin1String(".dmg"))) {
                a.size = 1000; // the server sends 64 KiB
            }
        }
        QTemporaryDir dir;
        UpdateDownloader dl;
        QSignalSpy done(&dl, &UpdateDownloader::finished);
        dl.start(r, dir.path());
        const bool finished = done.wait(10000);
        setReleaseAssetBaseForTests({});
        setUpdateSigningPublicKeyForTests({});
        QVERIFY(finished);
        QVERIFY(!done.at(0).at(0).toBool());
        const QString error = done.at(0).at(2).toString();
        QVERIFY2(error.contains(QStringLiteral("larger than the 1000 bytes")), qPrintable(error));
        QCOMPARE(UpdateDownloader::limitFor(ReleaseAsset{"x", "u", 0}), UpdateDownloader::kMaxAssetBytes);
        QCOMPARE(UpdateDownloader::limitFor(ReleaseAsset{"x", "u", qint64(1) << 40}), UpdateDownloader::kMaxAssetBytes);
    }

    // The root helper re-verifies everything from the signature up, on copies
    // in a folder the caller can't touch, and refuses downgrades.
    void helperStagesOnlyVerifiedNewerReleases()
    {
        TestSigner signer;
        setUpdateSigningPublicKeyForTests(signer.publicKey());
        const QByteArray package(32 * 1024, 'd');
        QTemporaryDir from;
        auto stage = [&](const QString &tag, const QString &installed) {
            QTemporaryDir into;
            into.setAutoRemove(true);
            const updatehelper::Staged st = updatehelper::stageRelease(from.path(), tag, installed, into.path());
            QByteArray copy;
            if (st.ok()) {
                QFile f(st.debPath);
                if (f.open(QIODevice::ReadOnly)) {
                    copy = f.readAll();
                }
                if (!st.debPath.startsWith(into.path() + QLatin1Char('/'))) {
                    copy.clear();
                }
            }
            return std::make_pair(st, copy);
        };

        writeReleaseFolder(from.path(), signer, "9.0.0", "v9.0.0", package);
        auto [ok, copy] = stage("v9.0.0", "1.0.4");
        QVERIFY2(ok.ok(), qPrintable(ok.error));
        QCOMPARE(copy, package);

        // Not newer than what is installed, including an old signed release.
        QCOMPARE(stage("v9.0.0", "9.0.0").first.exit, int(updatehelper::NotNewer));
        QCOMPARE(stage("v9.0.0", "10.0.0").first.exit, int(updatehelper::NotNewer));
        QCOMPARE(stage("v9.0.0", "").first.exit, int(updatehelper::NotNewer));

        // Signed for another tag: refused, even though the signature is valid.
        QCOMPARE(stage("v9.0.1", "1.0.4").first.exit, int(updatehelper::NotVerified));
        QCOMPARE(stage("../../etc", "1.0.4").first.exit, int(updatehelper::NotVerified));

        // A package changed after download.
        {
            QFile f(QDir(from.path()).filePath("ztodo_9.0.0_amd64.deb"));
            QVERIFY(f.open(QIODevice::Append));
            f.write("x");
        }
        auto tampered = stage("v9.0.0", "1.0.4").first;
        QCOMPARE(tampered.exit, int(updatehelper::NotVerified));
        QVERIFY2(tampered.error.contains("SHA-256"), qPrintable(tampered.error));

        // Signed by another key.
        TestSigner other;
        writeReleaseFolder(from.path(), other, "9.0.0", "v9.0.0", package);
        QCOMPARE(stage("v9.0.0", "1.0.4").first.exit, int(updatehelper::NotVerified));

#if defined(Q_OS_UNIX)
        // Not a regular file: a link (to the real package, even) or a FIFO.
        writeReleaseFolder(from.path(), signer, "9.0.0", "v9.0.0", package);
        const QString deb = QDir(from.path()).filePath("ztodo_9.0.0_amd64.deb");
        QVERIFY(QFile::rename(deb, deb + ".real"));
        QVERIFY(QFile::link(deb + ".real", deb));
        QCOMPARE(stage("v9.0.0", "1.0.4").first.exit, int(updatehelper::NotVerified));
        QVERIFY(QFile::remove(deb));
        QCOMPARE(::mkfifo(QFile::encodeName(deb).constData(), 0600), 0);
        QCOMPARE(stage("v9.0.0", "1.0.4").first.exit, int(updatehelper::NotVerified)); // and doesn't hang
        QVERIFY(QFile::remove(deb));
        QCOMPARE(stage("v9.0.0", "1.0.4").first.exit, int(updatehelper::NotVerified)); // missing
#endif
        setUpdateSigningPublicKeyForTests({});
    }

    void helperMustBeRootOwned()
    {
        QVERIFY(!updatehelper::isTrustedHelper("/nonexistent/ztodo-update-helper"));
        QTemporaryDir dir;
        const QString mine = QDir(dir.path()).filePath("helper");
        QFile f(mine);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        QFile::setPermissions(mine, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QString why;
        if (QFileInfo(mine).ownerId() != 0) { // tests don't run as root
            QVERIFY(!updatehelper::isTrustedHelper(mine, &why));
            QVERIFY2(why.contains("root"), qPrintable(why));
        }
#if defined(Q_OS_UNIX)
        // A real root-owned executable in a root-owned folder passes.
        if (QFileInfo("/bin/sh").canonicalFilePath() != QString() && QFileInfo(QFileInfo("/bin/sh").canonicalFilePath()).ownerId() == 0) {
            QVERIFY2(updatehelper::isTrustedHelper(QFileInfo("/bin/sh").canonicalFilePath(), &why), qPrintable(why));
        }
        // ... but not through a link to it.
        const QString link = QDir(dir.path()).filePath("link");
        QVERIFY(QFile::link("/bin/sh", link));
        QVERIFY(!updatehelper::isTrustedHelper(link));
#endif
        QCOMPARE(updatehelper::installedPath(), QString("/usr/libexec/ztodo/ztodo-update-helper"));
    }

    void builtInKeyParses()
    {
        // Either no key yet (installs refused) or a valid minisign key.
        const QString k = updateSigningPublicKey();
        QVERIFY(k.isEmpty() || MinisignPublicKey::parse(k));
    }

    void policy()
    {
        UpdateState st;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        QVERIFY(UpdatePolicy::shouldCheckAtStartup(true, st, now));
        QVERIFY(!UpdatePolicy::shouldCheckAtStartup(false, st, now));
        st.lastCheck = now.addSecs(-3600);
        QVERIFY(!UpdatePolicy::shouldCheckAtStartup(true, st, now));
        st.lastCheck = now.addDays(-2);
        QVERIFY(UpdatePolicy::shouldCheckAtStartup(true, st, now));

        ReleaseInfo r;
        r.tag = "v0.3.0";
        r.version = SemVer::parse(r.tag);
        st.skippedVersion = "v0.3.0";
        QVERIFY(!UpdatePolicy::shouldOffer(r, "0.1.0", st, false));
        QVERIFY(UpdatePolicy::shouldOffer(r, "0.1.0", st, true));
        QVERIFY(!UpdatePolicy::shouldOffer(r, "0.3.0", st, true));
    }

    void metadataDownloadsAreCapped()
    {
        QCOMPARE(UpdateDownloader::limitFor(ReleaseAsset{"SHA256SUMS", "u", 0}), UpdateDownloader::kMaxSumsBytes);
        QCOMPARE(UpdateDownloader::limitFor(ReleaseAsset{"SHA256SUMS", "u", qint64(1) << 30}),
                 UpdateDownloader::kMaxSumsBytes);
        QCOMPARE(UpdateDownloader::limitFor(ReleaseAsset{"SHA256SUMS", "u", 100}), qint64(100));
        QCOMPARE(UpdateDownloader::limitFor(ReleaseAsset{"SHA256SUMS.minisig", "u", 0}),
                 UpdateDownloader::kMaxSignatureBytes);
        QCOMPARE(UpdateDownloader::limitFor(ReleaseAsset{"SHA256SUMS.minisig", "u", qint64(1) << 30}),
                 UpdateDownloader::kMaxSignatureBytes);

        // A SHA256SUMS larger than 64 KiB is refused even if the release lists no size.
        MockReleaseServer server;
        QVERIFY(server.listen());
        TestSigner signer;
        setUpdateSigningPublicKeyForTests(signer.publicKey());
        setReleaseAssetBaseForTests(server.base());
        ReleaseInfo r = serveRelease(server, signer, QByteArray(1024, 'p'));
        for (ReleaseAsset &a : r.assets) {
            if (a.name == QLatin1String("SHA256SUMS")) {
                a.size = 0;
                server.files[QStringLiteral("/download/") + r.tag + QStringLiteral("/SHA256SUMS")] =
                    QByteArray(UpdateDownloader::kMaxSumsBytes + 1, 'x');
            }
        }
        QTemporaryDir dir;
        UpdateDownloader dl;
        QSignalSpy done(&dl, &UpdateDownloader::finished);
        dl.start(r, dir.path());
        const bool finished = done.wait(10000);
        setReleaseAssetBaseForTests({});
        setUpdateSigningPublicKeyForTests({});
        QVERIFY(finished);
        QVERIFY(!done.at(0).at(0).toBool());
        const QString error = done.at(0).at(2).toString();
        QVERIFY2(error.contains(QStringLiteral("larger than")), qPrintable(error));
    }
};

QTEST_GUILESS_MAIN(TstUpdate)
#include "tst_update.moc"
