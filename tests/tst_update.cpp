// Auto-update logic: versions, release JSON, trusted URLs, checksums, minisign.
#include "Minisign.hpp"
#include "Sodium.hpp"
#include "Update.hpp"
#include "UpdateChecker.hpp"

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
#endif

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
};

QTEST_GUILESS_MAIN(TstUpdate)
#include "tst_update.moc"
