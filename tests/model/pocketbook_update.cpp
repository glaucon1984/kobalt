// The PocketBook port's updater, off the device: which release it picks, how it downloads one,
// what it accepts as a package and what it leaves for the launcher. The launcher's own half is
// tests/pocketbook_launcher.sh.
#include "update/release.h"
#include "update/stage.h"
#include "update/transfer.h"
#include "update/updater.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QtEndian>
#include <functional>
#include <zlib.h>
using namespace kobalt::pocketbook::update;

namespace {
void require(bool condition, const char *what)
{
    if (!condition)
        qFatal("%s", what);
}

void u16(QByteArray &b, quint16 v)
{
    v = qToLittleEndian(v);
    b.append(reinterpret_cast<char *>(&v), 2);
}

void u32(QByteArray &b, quint32 v)
{
    v = qToLittleEndian(v);
    b.append(reinterpret_cast<char *>(&v), 4);
}

struct Member
{
    // `mode`: the Unix file type and permissions an archiver records.
    Member(QByteArray name, QByteArray data, bool deflated = false, quint32 mode = 0100644)
        : name(std::move(name)), data(std::move(data)), deflated(deflated), mode(mode)
    {
    }

    QByteArray name, data;
    bool deflated;
    quint32 mode;
};

QByteArray makeZip(const QVector<Member> &members)
{
    QByteArray bytes, directory;
    for (const auto &member : members) {
        QByteArray packed = member.data;
        if (member.deflated) {
            z_stream stream{};
            require(deflateInit2(&stream, 1, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK,
                    "deflate init");
            packed.resize(int(compressBound(member.data.size())));
            stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(member.data.constData()));
            stream.avail_in = uInt(member.data.size());
            stream.next_out = reinterpret_cast<Bytef *>(packed.data());
            stream.avail_out = uInt(packed.size());
            require(deflate(&stream, Z_FINISH) == Z_STREAM_END, "deflate");
            packed.resize(int(stream.total_out));
            deflateEnd(&stream);
        }
        const quint32 crc =
                quint32(crc32(0, reinterpret_cast<const Bytef *>(member.data.constData()),
                              uInt(member.data.size())));
        const auto offset = quint32(bytes.size());
        u32(bytes, 0x04034b50);
        u16(bytes, 20);
        u16(bytes, 0);
        u16(bytes, member.deflated ? 8 : 0);
        u32(bytes, 0);
        u32(bytes, crc);
        u32(bytes, quint32(packed.size()));
        u32(bytes, quint32(member.data.size()));
        u16(bytes, quint16(member.name.size()));
        u16(bytes, 0);
        bytes += member.name;
        bytes += packed;
        u32(directory, 0x02014b50);
        u16(directory, 0x0314); // made on Unix
        u16(directory, 20);
        u16(directory, 0);
        u16(directory, member.deflated ? 8 : 0);
        u32(directory, 0);
        u32(directory, crc);
        u32(directory, quint32(packed.size()));
        u32(directory, quint32(member.data.size()));
        u16(directory, quint16(member.name.size()));
        u16(directory, 0);
        u16(directory, 0);
        u16(directory, 0);
        u16(directory, 0);
        u32(directory, member.mode << 16);
        u32(directory, offset);
        directory += member.name;
    }
    const auto start = quint32(bytes.size());
    bytes += directory;
    u32(bytes, 0x06054b50);
    u16(bytes, 0);
    u16(bytes, 0);
    u16(bytes, quint16(members.size()));
    u16(bytes, quint16(members.size()));
    u32(bytes, quint32(directory.size()));
    u32(bytes, start);
    u16(bytes, 0);
    return bytes;
}

// The first bytes of a 32-bit little-endian ARM executable, and of one for another machine.
QByteArray executable(int machine = 40)
{
    QByteArray bytes("\x7f"
                     "ELF\x01\x01\x01",
                     7);
    bytes.append(QByteArray(9, '\0'));
    u16(bytes, 2);
    u16(bytes, quint16(machine));
    bytes.append(QByteArray(4096, 'k'));
    return bytes;
}

QByteArray noise(int size)
{
    QByteArray bytes(size, 'n');
    quint32 state = 2463534242u;
    for (auto &byte : bytes) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        byte = char(state);
    }
    return bytes;
}

// A package as the build makes it; `change` edits the list for the cases that must be refused.
QByteArray package(const QString &version,
                   const std::function<void(QVector<Member> &)> &change = {})
{
    QVector<Member> members{
        { "kobalt.app", "#!/bin/sh\nexec kobalt-pb\n", false, 0100755 },
        { "kobalt/kobalt-pb", executable(), true, 0100755 },
        { "kobalt/cacert.pem", "certificates\n", false },
        { "kobalt/version", version.toUtf8() + "\n", false },
        { "kobalt/assets/manifest.json", "{\"version\":\"v1.0\"}", true },
        { "kobalt/assets/fonts/Some Font.ttf", QByteArray(70000, 'f'), true },
        // Does not compress: the package is large enough to arrive in several pieces.
        { "kobalt/assets/hyph/noise.pattern", noise(200000), false },
        { "icons/desktop_app_kobalt.bmp", "icon", false },
        { "install-kobalt.ps1", "installer", false },
    };
    if (change)
        change(members);
    return makeZip(members);
}

QByteArray read(const QString &path)
{
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), qPrintable("cannot read " + path));
    return file.readAll();
}

void write(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
            qPrintable("cannot write " + path));
}

Release releaseOf(const QString &version, const QByteArray &zip)
{
    return { "pocketbook-v" + version, version,
             QCryptographicHash::hash(zip, QCryptographicHash::Sha256), qint64(zip.size()) };
}

QJsonObject releaseEntry(const QString &tag, const QByteArray &zip, bool prerelease = false,
                         bool draft = false, const QString &asset = QStringLiteral("kobalt-pb.zip"))
{
    const QString digest =
            "sha256:"
            + QString::fromLatin1(
                    QCryptographicHash::hash(zip, QCryptographicHash::Sha256).toHex());
    return { { "tag_name", tag },
             { "draft", draft },
             { "prerelease", prerelease },
             { "assets",
               QJsonArray{ QJsonObject{ { "name", "install-kobalt.ps1" }, { "size", 11295 } },
                           QJsonObject{ { "name", asset },
                                        { "state", "uploaded" },
                                        { "size", qint64(zip.size()) },
                                        { "digest", digest } } } } };
}

QByteArray releaseList(const QJsonArray &entries)
{
    return QJsonDocument(entries).toJson();
}

// Versions and tags: three plain numbers, compared as numbers, and only this port's tags.
void checkVersions()
{
    require(parseVersion("0.14.0").text() == "0.14.0" && parseVersion("12.0.345").valid(),
            "plain versions");
    for (const char *bad : { "", "0.14", "0.14.0.1", "v0.14.0", "0.14.0-beta", "00.1.2", "0.14.x",
                             " 0.14.0", "0.14.0\n", "1.2.123456" })
        require(!parseVersion(bad).valid(), bad);
    require(parseTag("pocketbook-v0.14.0").text() == "0.14.0", "port tag");
    for (const char *bad : { "kobo-v1.0-beta.10-plugins.1", "v1.0-beta.11", "pocketbook-0.14.0",
                             "pocketbook-v0.14", "Pocketbook-v0.14.0", "pocketbook-v0.14.0-rc1" })
        require(!parseTag(bad).valid(), bad);
    require(compare(parseVersion("0.9.9"), parseVersion("0.10.0")) < 0
                    && compare(parseVersion("1.0.0"), parseVersion("0.99.99")) > 0
                    && compare(parseVersion("0.14.1"), parseVersion("0.14.0")) > 0
                    && compare(parseVersion("0.14.0"), parseVersion("0.14.0")) == 0,
            "numeric order");
}

// The release list: the newest PocketBook release that is newer than the installed one and
// carries a package with a usable record, whatever else the repository publishes.
void checkSelection()
{
    const QByteArray zip("package bytes");
    const auto installed = parseVersion("0.13.0");
    Release release;
    const auto list = releaseList(
            { releaseEntry("pocketbook-v0.15.0", zip, true),
              releaseEntry("pocketbook-v0.16.0", zip, false, true),
              releaseEntry("kobo-v1.0-beta.11-plugins.1", zip),
              releaseEntry("pocketbook-v0.14.1", zip),
              releaseEntry("pocketbook-v0.14.2", zip, false, false, "kobalt-pb.tar.gz"),
              releaseEntry("pocketbook-v0.14.0", zip), releaseEntry("pocketbook-v0.13.0", zip),
              releaseEntry("pocketbook-v0.12.0", zip) });
    require(selectRelease(list, installed, false, release) == Selection::Found
                    && release.tag == "pocketbook-v0.14.1" && release.version == "0.14.1"
                    && release.size == zip.size()
                    && release.sha256 == QCryptographicHash::hash(zip, QCryptographicHash::Sha256),
            "newest published release with a package");
    require(selectRelease(list, installed, true, release) == Selection::Found
                    && release.version == "0.15.0",
            "pre-releases count on request, drafts never");
    require(selectRelease(list, parseVersion("0.14.1"), false, release) == Selection::Current
                    && !release.valid(),
            "nothing newer than the installed version");
    require(selectRelease(list, parseVersion("0.20.0"), true, release) == Selection::Current,
            "a newer installed version is not downgraded");
    require(selectRelease("{\"message\":\"API rate limit exceeded\"}", installed, false, release)
                            == Selection::Invalid
                    && selectRelease("not json", installed, false, release) == Selection::Invalid
                    && selectRelease(list, Version{}, false, release) == Selection::Invalid,
            "an answer that is not a release list, or no installed version");
    // A package without a size and digest GitHub vouches for is not offered.
    for (const char *field : { "digest", "size" }) {
        for (const QJsonValue &value :
             { QJsonValue(), QJsonValue("md5:00"), QJsonValue("sha256:zz"), QJsonValue(-1),
               QJsonValue(double(maxPackageSize) + 1), QJsonValue(1.5) }) {
            auto entry = releaseEntry("pocketbook-v0.14.0", zip);
            auto assets = entry.value("assets").toArray();
            auto asset = assets.at(1).toObject();
            if (value.isUndefined() || value.isNull())
                asset.remove(field);
            else if (value.isString() == (QLatin1String(field) == QLatin1String("digest")))
                asset.insert(field, value);
            else
                continue;
            assets.replace(1, asset);
            entry.insert("assets", assets);
            require(selectRelease(releaseList({ entry }), installed, false, release)
                            == Selection::Current,
                    "a package without a usable size and digest");
        }
    }
}

// Staging: only a whole PocketBook package of the announced version becomes update/staged, and
// nothing in a package can land on what the user keeps in applications/kobalt.
void checkStaging()
{
    QTemporaryDir device;
    const Layout layout{ device.path() + "/applications/kobalt" };
    QDir().mkpath(layout.root + "/profile/config");
    write(layout.root + "/profile/config/kobalt.sqlite", "reading data");
    const auto stage = [&](const QByteArray &zip, const QString &version, QString &error,
                           const std::function<bool()> &cancelled = {}) {
        const auto path = device.path() + "/package.zip";
        write(path, zip);
        QFile file(path);
        require(file.open(QIODevice::ReadOnly), "open package");
        return stagePackage(file, layout, releaseOf(version, zip), error, {}, cancelled);
    };
    const auto nothingStaged = [&](const char *what) {
        require(!QFileInfo::exists(layout.staged()) && !QFileInfo::exists(layout.incoming())
                        && stagedVersion(layout).isEmpty(),
                what);
    };
    QString error;
    qint64 reported = 0;
    {
        const auto zip = package("0.14.0");
        const auto path = device.path() + "/package.zip";
        write(path, zip);
        QFile file(path);
        require(file.open(QIODevice::ReadOnly), "open package");
        require(stagePackage(file, layout, releaseOf("0.14.0", zip), error,
                             [&](Phase phase, qint64 done, qint64 total) {
                                 require(phase == Phase::Unpack && done <= total,
                                         "unpack progress");
                                 reported = done;
                             })
                        && error.isEmpty(),
                qPrintable("a good package: " + error));
    }
    const QDir staged(layout.staged());
    require(reported > 270000 && stagedVersion(layout) == "0.14.0"
                    && read(staged.filePath("ready")) == "0.14.0\n"
                    && read(staged.filePath("version")) == "0.14.0\n"
                    && read(staged.filePath("kobalt.app")).startsWith("#!/bin/sh")
                    && read(staged.filePath("kobalt-pb")) == executable()
                    && read(staged.filePath("cacert.pem")) == "certificates\n"
                    && read(staged.filePath("assets/fonts/Some Font.ttf")).size() == 70000
                    && !QFileInfo::exists(staged.filePath("icons"))
                    && !QFileInfo::exists(staged.filePath("install-kobalt.ps1"))
                    && !QFileInfo::exists(layout.incoming()),
            "the staged package holds the launcher and Kobalt's files, nothing else");
    require(QFileInfo(staged.filePath("kobalt-pb")).isExecutable()
                    && QFileInfo(staged.filePath("kobalt.app")).isExecutable(),
            "the binary and the launcher can be run where permissions exist");

    // A newer package replaces a staged one that was never installed.
    require(stage(package("0.14.1"), "0.14.1", error) && stagedVersion(layout) == "0.14.1",
            "a newer package replaces the staged one");
    // A package that is refused leaves the staged one alone.
    require(!stage(package("0.14.2", [](QVector<Member> &m) { m.remove(1); }), "0.14.2", error)
                    && stagedVersion(layout) == "0.14.1" && !QFileInfo::exists(layout.incoming()),
            "a refused package keeps what was staged");
    QDir(layout.staged()).removeRecursively();

    const QVector<QPair<const char *, std::function<void(QVector<Member> &)>>> refused{
        { "no launcher", [](QVector<Member> &m) { m.remove(0); } },
        { "no binary", [](QVector<Member> &m) { m.remove(1); } },
        { "no version", [](QVector<Member> &m) { m.remove(3); } },
        { "no asset manifest", [](QVector<Member> &m) { m.remove(4); } },
        { "another version than announced", [](QVector<Member> &m) { m[3].data = "0.14.1\n"; } },
        { "a binary for another machine", [](QVector<Member> &m) { m[1].data = executable(62); } },
        { "a binary that is no program", [](QVector<Member> &m) { m[1].data = "#!/bin/sh\n"; } },
        { "a launcher that is no script", [](QVector<Member> &m) { m[0].data = "MZ"; } },
        { "an asset manifest that is not JSON", [](QVector<Member> &m) { m[4].data = "[]"; } },
        { "the profile",
          [](QVector<Member> &m) {
              m.append(Member{ "kobalt/profile/config/kobalt.sqlite", "x" });
          } },
        { "the profile in other case",
          [](QVector<Member> &m) { m.append(Member{ "kobalt/Profile/x", "x" }); } },
        { "the dictionaries",
          [](QVector<Member> &m) { m.append(Member{ "kobalt/dictionaries/en-en.zip", "x" }); } },
        { "the plugins",
          [](QVector<Member> &m) { m.append(Member{ "kobalt/plugins/xray/main.lua", "x" }); } },
        { "the update folder",
          [](QVector<Member> &m) { m.append(Member{ "kobalt/update/trial", "x" }); } },
        { "the log", [](QVector<Member> &m) { m.append(Member{ "kobalt/kobalt.log", "x" }); } },
        { "a second launcher",
          [](QVector<Member> &m) { m.append(Member{ "kobalt/kobalt.app", "x" }); } },
        { "the ready marker", [](QVector<Member> &m) { m.append(Member{ "kobalt/ready", "x" }); } },
        { "a way out of the folder",
          [](QVector<Member> &m) { m.append(Member{ "kobalt/../escape", "x" }); } },
        { "an absolute name",
          [](QVector<Member> &m) { m.append(Member{ "kobalt//etc/passwd", "x" }); } },
        { "a name FAT cannot hold",
          [](QVector<Member> &m) { m.append(Member{ "kobalt/assets/a:b", "x" }); } },
        { "the same name twice in other case",
          [](QVector<Member> &m) { m.append(Member{ "kobalt/Assets/Manifest.json", "{}" }); } },
        { "a symbolic link",
          [](QVector<Member> &m) {
              m.append(Member{ "kobalt/assets/link", "kobalt-pb", false, 0120777 });
          } },
    };
    for (const auto &entry : refused) {
        require(!stage(package("0.14.0", entry.second), "0.14.0", error) && !error.isEmpty(),
                entry.first);
        nothingStaged(entry.first);
    }
    require(!stage("not a zip archive at all", "0.14.0", error), "something that is no archive");
    nothingStaged("no archive");
    // A damaged member fails its checksum.
    auto damaged = package("0.14.0");
    damaged[damaged.indexOf("certificates")] = 'C';
    require(!stage(damaged, "0.14.0", error), "a member that fails its checksum");
    nothingStaged("checksum");
    // A cancel (the Cancel button, a standby, a USB plug) leaves nothing half unpacked.
    int asked = 0;
    require(!stage(package("0.14.0"), "0.14.0", error, [&] { return ++asked > 2; })
                    && error == "Update cancelled",
            "a cancelled unpack");
    nothingStaged("cancelled");
    // While the launcher's markers say a swap or a rollback did not finish, nothing is staged.
    for (const char *marker : { "applying", "reverting" }) {
        write(layout.updates() + "/" + marker, "");
        require(!stage(package("0.14.0"), "0.14.0", error), marker);
        nothingStaged(marker);
        QFile::remove(layout.updates() + "/" + marker);
    }
    require(read(layout.root + "/profile/config/kobalt.sqlite") == "reading data",
            "the profile is never touched");
}

// What the launcher leaves for the binary, and the binary for the launcher.
void checkLauncherFiles()
{
    QTemporaryDir device;
    const Layout layout{ device.path() };
    require(takeLauncherReport(layout).kind == LauncherReport::Kind::None && !trialPending(layout)
                    && acceptTrial(layout) && skippedVersion(layout).isEmpty(),
            "no update folder at all");
    write(layout.updates() + "/result", "updated 0.14.0\n");
    auto report = takeLauncherReport(layout);
    require(report.kind == LauncherReport::Kind::Updated && report.version == "0.14.0"
                    && takeLauncherReport(layout).kind == LauncherReport::Kind::None,
            "an update is reported once");
    write(layout.updates() + "/result", "rolled-back 0.14.1\r\n");
    report = takeLauncherReport(layout);
    require(report.kind == LauncherReport::Kind::RolledBack && report.version == "0.14.1",
            "a rollback is reported");
    write(layout.updates() + "/result", "rolled-back \n");
    report = takeLauncherReport(layout);
    require(report.kind == LauncherReport::Kind::RolledBack && report.version.isEmpty(),
            "a rollback from a version that had no version file");
    write(layout.updates() + "/result", "went-back 0.14.1\n");
    require(takeLauncherReport(layout).kind == LauncherReport::Kind::WentBack,
            "a rollback that was asked for");
    write(layout.updates() + "/result", "not-installed 0.14.1\n");
    require(takeLauncherReport(layout).kind == LauncherReport::Kind::NotInstalled,
            "a swap that could not finish");
    write(layout.updates() + "/result", "something else\n");
    require(takeLauncherReport(layout).kind == LauncherReport::Kind::None, "an unknown result");
    write(layout.updates() + "/trial", "1\n");
    require(trialPending(layout) && acceptTrial(layout) && !trialPending(layout),
            "the first page ends the trial");
    write(layout.updates() + "/skip", "0.14.1\n");
    require(skippedVersion(layout) == "0.14.1", "the version the launcher rolled back");
    // A folder is a staged package only with its ready marker.
    write(layout.staged() + "/version", "0.14.2\n");
    require(stagedVersion(layout).isEmpty(), "an unfinished staging folder");
    write(layout.staged() + "/ready", "0.14.2\n");
    require(stagedVersion(layout) == "0.14.2", "a staged package");
}

// A release host on the loopback interface: one request per connection, answered by `route`.
struct Request
{
    QByteArray path, range;
};

struct Response
{
    // `announced`: the length the server announces, when it is not the body's: a connection
    // that drops.
    Response(int status, QByteArray body, QList<QByteArray> headers, qint64 announced = -1)
        : status(status), body(std::move(body)), headers(std::move(headers)), announced(announced)
    {
    }

    int status;
    QByteArray body;
    QList<QByteArray> headers;
    qint64 announced;
    // Sends the headers and this much of the body, then nothing: a server gone silent.
    qint64 stallAfter = -1;
};

class Server final : public QTcpServer
{
public:
    std::function<Response(const Request &)> route;
    QList<Request> requests;

    Server()
    {
        require(listen(QHostAddress::LocalHost), "listen");
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto *socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket] { answer(socket); });
            }
        });
    }

    QString origin() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }

    Source source() const
    {
        return { QUrl(origin() + "/releases"), QUrl(origin() + "/download/") };
    }

private:
    void answer(QTcpSocket *socket)
    {
        auto pending = socket->property("request").toByteArray() + socket->readAll();
        socket->setProperty("request", pending);
        const int end = pending.indexOf("\r\n\r\n");
        if (end < 0 || socket->property("answered").toBool())
            return;
        socket->setProperty("answered", true);
        const auto lines = pending.left(end).split('\n');
        Request request;
        request.path = lines.value(0).split(' ').value(1);
        for (const auto &line : lines)
            if (line.toLower().startsWith("range:"))
                request.range = line.mid(6).trimmed();
        for (const char *header : { "user-agent: kobalt-pocketbook-updater" })
            require(pending.toLower().contains(header), "the updater names itself");
        requests.append(request);
        const auto response = route(request);
        QByteArray head = "HTTP/1.1 " + QByteArray::number(response.status) + " Answer\r\n"
                + "Connection: close\r\nContent-Length: "
                + QByteArray::number(response.announced >= 0 ? response.announced
                                                             : qint64(response.body.size()))
                + "\r\n";
        for (const auto &header : response.headers)
            head += header + "\r\n";
        socket->write(head + "\r\n");
        if (response.stallAfter >= 0) {
            socket->write(response.body.left(int(response.stallAfter)));
            socket->flush();
            return;
        }
        socket->write(response.body);
        socket->disconnectFromHost();
    }
};

// A file server for one package: whole, or the rest of it when a range is asked for.
Response servePackage(const Request &request, const QByteArray &zip)
{
    if (request.range.isEmpty())
        return { 200, zip, {} };
    const qint64 from = request.range.mid(6).split('-').value(0).toLongLong();
    if (!request.range.startsWith("bytes=") || from >= zip.size())
        return { 416, {}, {} };
    return { 206,
             zip.mid(int(from)),
             { "Content-Range: bytes " + QByteArray::number(from) + "-"
               + QByteArray::number(zip.size() - 1) + "/" + QByteArray::number(zip.size()) } };
}

// The transfer: HTTPS only (but for the list's own origin, which is these tests' server), the
// announced size and digest or nothing, and a part that is continued instead of fetched again.
void checkTransfer()
{
    QTemporaryDir folder;
    const auto zip = package("0.14.0");
    const auto release = releaseOf("0.14.0", zip);
    const auto asset = QByteArray("/download/pocketbook-v0.14.0/kobalt-pb.zip");
    Server server;
    QTcpServer other;
    require(other.listen(QHostAddress::LocalHost), "listen");
    QString error;
    int file = 0;
    const auto open = [&](QFile &part, const QByteArray &held = {}) {
        part.setFileName(folder.path() + QStringLiteral("/part-%1").arg(++file));
        require(part.open(QIODevice::ReadWrite) && part.write(held) == held.size(), "open part");
    };

    {
        Transfer transfer(server.source());
        QByteArray json;
        server.route = [&](const Request &) { return Response{ 200, "[]", {} }; };
        require(transfer.list(json, error) && json == "[]"
                        && server.requests.last().path == "/releases?per_page=50",
                "the release list");
        server.route = [&](const Request &) { return Response{ 403, "rate limit", {} }; };
        require(!transfer.list(json, error) && error.contains("403"), "a refused release list");
        server.route = [&](const Request &) {
            return Response{ 200, QByteArray(5 * 1024 * 1024, ' '), {} };
        };
        require(!transfer.list(json, error), "a release list beyond its limit");
    }
    {
        // A whole download, behind the redirect GitHub answers an asset's address with.
        Transfer transfer(server.source());
        server.requests.clear();
        server.route = [&](const Request &request) {
            if (request.path == asset)
                return Response{ 302, {}, { "Location: /storage/blob" } };
            require(request.path == "/storage/blob", "redirect target");
            return servePackage(request, zip);
        };
        QFile part;
        open(part);
        qint64 downloaded = 0;
        bool verified = false;
        require(transfer.download(release, part, error,
                                  [&](Phase phase, qint64 done, qint64 total) {
                                      require(total == zip.size() && done <= total, "progress");
                                      if (phase == Phase::Download)
                                          downloaded = done;
                                      verified = verified || phase == Phase::Verify;
                                  })
                        && part.pos() == 0 && part.readAll() == zip && downloaded == zip.size()
                        && verified && server.requests.size() == 2
                        && server.requests.at(0).range.isEmpty(),
                qPrintable("a whole download: " + error));
    }
    {
        // Off to another host without TLS: refused before a byte is asked of it.
        Transfer transfer(server.source());
        server.route = [&](const Request &) {
            return Response{ 302,
                             {},
                             { "Location: http://127.0.0.1:"
                               + QByteArray::number(other.serverPort()) + "/x" } };
        };
        QFile part;
        open(part);
        require(!transfer.download(release, part, error) && error == "Insecure update address"
                        && !other.hasPendingConnections() && part.size() == 0,
                "a redirect to a host without TLS");
    }
    {
        // A connection that drops keeps what arrived; the next try asks for the rest only.
        Transfer transfer(server.source());
        server.requests.clear();
        server.route = [&](const Request &) {
            return Response{ 200, zip.left(1000), {}, qint64(zip.size()) };
        };
        QFile part;
        open(part);
        require(!transfer.download(release, part, error) && transfer.networkFailed()
                        && part.size() == 1000,
                "a dropped connection keeps its part");
        server.route = [&](const Request &request) { return servePackage(request, zip); };
        require(transfer.download(release, part, error) && part.readAll() == zip
                        && server.requests.last().range == "bytes=1000-",
                qPrintable("the rest of a part: " + error));
    }
    {
        // A server that ignores the range sends the whole file: the part is dropped, not doubled.
        Transfer transfer(server.source());
        server.route = [&](const Request &) { return Response{ 200, zip, {} }; };
        QFile part;
        open(part, zip.left(500));
        require(transfer.download(release, part, error) && part.readAll() == zip,
                qPrintable("a server without ranges: " + error));
        // A server that refuses the range is asked for the whole file.
        server.requests.clear();
        server.route = [&](const Request &request) {
            return request.range.isEmpty() ? Response{ 200, zip, {} } : Response{ 416, {}, {} };
        };
        QFile refusedPart;
        open(refusedPart, zip.left(500));
        require(transfer.download(release, refusedPart, error) && refusedPart.readAll() == zip
                        && server.requests.size() == 2,
                qPrintable("a refused range: " + error));
        // A part of something else continues into a file that fails its digest, and is dropped.
        server.route = [&](const Request &request) { return servePackage(request, zip); };
        QFile wrongPart;
        open(wrongPart, QByteArray(500, 'x'));
        require(!transfer.download(release, wrongPart, error) && !transfer.networkFailed()
                        && wrongPart.size() == 0,
                "a file that fails its digest is not kept");
        // A part longer than the package cannot be its start.
        QFile longPart;
        open(longPart, zip + "more");
        require(transfer.download(release, longPart, error) && longPart.readAll() == zip,
                qPrintable("a part that is too long: " + error));
        // A complete part needs no request at all.
        server.requests.clear();
        QFile whole;
        open(whole, zip);
        require(transfer.download(release, whole, error) && server.requests.isEmpty(),
                "a complete part is only verified");
    }
    {
        // More than announced, and other content than announced.
        Transfer transfer(server.source());
        server.route = [&](const Request &) { return Response{ 200, zip + "extra", {} }; };
        QFile part;
        open(part);
        require(!transfer.download(release, part, error) && part.size() <= zip.size(),
                "more bytes than the release announces");
        auto altered = zip;
        altered[altered.size() / 2] = char(altered.at(altered.size() / 2) ^ 1);
        server.route = [&](const Request &) { return Response{ 200, altered, {} }; };
        QFile alteredPart;
        open(alteredPart);
        require(!transfer.download(release, alteredPart, error) && alteredPart.size() == 0
                        && error.contains("does not match"),
                "content that does not match the release's digest");
        auto unverified = release;
        unverified.sha256.clear();
        QFile unverifiedPart;
        open(unverifiedPart);
        require(!transfer.download(unverified, unverifiedPart, error),
                "a release without a digest is not downloaded");
    }
    {
        // A server gone silent ends the transfer; so does a cancel from another thread.
        Transfer transfer(server.source());
        transfer.silenceLimitMs = 100;
        server.route = [&](const Request &) {
            Response response{ 200, zip, {} };
            response.stallAfter = 2000;
            return response;
        };
        QFile part;
        open(part);
        require(!transfer.download(release, part, error) && transfer.networkFailed()
                        && part.size() <= 2000,
                "a silent server");
        Transfer cancelled(server.source());
        QTimer::singleShot(20, &server, [&] { cancelled.cancel(); });
        QFile cancelledPart;
        open(cancelledPart);
        require(!cancelled.download(release, cancelledPart, error) && cancelled.cancelled()
                        && !cancelled.networkFailed() && error == "Update cancelled",
                "a cancelled download");
    }
}

// The whole job as the host runs it, on its worker thread: check, install, and what a second
// check then says.
void checkUpdater()
{
    QTemporaryDir device;
    const Layout layout{ device.path() + "/applications/kobalt" };
    QDir().mkpath(layout.root);
    const auto zip = package("0.14.0");
    Server server;
    server.route = [&](const Request &request) {
        if (request.path.startsWith("/releases"))
            return Response{ 200,
                             releaseList({ releaseEntry("kobo-v1.0-beta.11-plugins.1", zip),
                                           releaseEntry("pocketbook-v0.14.0", zip),
                                           releaseEntry("pocketbook-v0.13.0", zip) }),
                             {} };
        return servePackage(request, zip);
    };
    Updater updater({ layout, parseVersion("0.13.0"), server.source() });
    const auto check = [&] {
        Updater::CheckResult result;
        QEventLoop loop;
        require(updater.check(false,
                              [&](Updater::CheckResult answer) {
                                  result = answer;
                                  loop.quit();
                              })
                        && updater.busy() && !updater.check(false, {}),
                "one job at a time");
        loop.exec();
        require(!updater.busy(), "the answer ends the job");
        return result;
    };
    auto found = check();
    require(found.state == Updater::CheckState::Available && found.release.version == "0.14.0"
                    && !found.rolledBackBefore,
            qPrintable("an available update: " + found.error));

    write(downloadPath(layout, releaseOf("0.12.0", "old")), "a part of another release");
    Updater::InstallResult installed;
    QVector<int> phases;
    {
        QEventLoop loop;
        require(updater.install(
                        found.release,
                        [&](Phase phase, int percent) {
                            require(percent >= 0 && percent <= 100, "percent");
                            if (phases.isEmpty() || phases.last() != int(phase))
                                phases.append(int(phase));
                        },
                        [&](Updater::InstallResult answer) {
                            installed = answer;
                            loop.quit();
                        }),
                "install starts");
        loop.exec();
    }
    require(installed.state == Updater::InstallState::Staged && installed.error.isEmpty()
                    && phases
                            == QVector<int>({ int(Phase::Download), int(Phase::Verify),
                                              int(Phase::Unpack) })
                    && stagedVersion(layout) == "0.14.0"
                    && QDir(layout.downloads()).entryList(QDir::Files).isEmpty(),
            qPrintable("download, verify, unpack; no download left behind: " + installed.error));
    require(check().state == Updater::CheckState::Staged, "the staged update is not offered again");

    // The launcher took 0.14.0 out again: still found, and marked as rolled back before.
    QDir(layout.staged()).removeRecursively();
    write(layout.updates() + "/skip", "0.14.0\n");
    found = check();
    require(found.state == Updater::CheckState::Available && found.rolledBackBefore,
            "a version that was rolled back");

    // A cancel while the server is silent ends the job at once and keeps the part.
    server.route = [&](const Request &) {
        Response response{ 200, zip, {} };
        response.stallAfter = 1500;
        return response;
    };
    {
        QEventLoop loop;
        require(updater.install(
                        found.release,
                        [&](Phase, int) {
                            QTimer::singleShot(0, &updater, [&] { updater.cancel(); });
                        },
                        [&](Updater::InstallResult answer) {
                            installed = answer;
                            loop.quit();
                        }),
                "second install starts");
        loop.exec();
    }
    require(installed.state == Updater::InstallState::Cancelled && stagedVersion(layout).isEmpty()
                    && QFileInfo::exists(downloadPath(layout, found.release))
                    && QFileInfo(downloadPath(layout, found.release)).size() <= 1500,
            "a cancelled job keeps its part and stages nothing");

    // An unreachable release list is a failed check, not "up to date".
    server.close();
    require(check().state == Updater::CheckState::Failed, "no connection");
}

// `--package kobalt-pb.zip 0.14.0`: unpacks a built package as the device would, into a temporary
// folder. The check to run on a release's ZIP before it is published.
int checkPackage(const QString &path, const QString &version)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("Cannot read %s", qPrintable(path));
        return 2;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(&file);
    const Release release{ "pocketbook-v" + version, version, hash.result(), file.size() };
    QTemporaryDir device;
    const Layout layout{ device.path() + "/applications/kobalt" };
    QString error;
    if (!file.seek(0) || !stagePackage(file, layout, release, error)) {
        qWarning("The updater would refuse %s as %s: %s", qPrintable(path), qPrintable(version),
                 qPrintable(error));
        return 1;
    }
    qint64 files = 0, bytes = 0;
    QDirIterator staged(layout.staged(), QDir::Files, QDirIterator::Subdirectories);
    while (staged.hasNext()) {
        staged.next();
        ++files;
        bytes += staged.fileInfo().size();
    }
    qInfo("PASS: the updater accepts %s as %s (sha256 %s): %lld files, %lld bytes staged",
          qPrintable(path), qPrintable(version), release.sha256.toHex().constData(),
          static_cast<long long>(files), static_cast<long long>(bytes));
    return 0;
}
} // namespace

// The updater's release choice, transfer, staging and worker; see the comment on each check.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 4 && QByteArray(argv[1]) == "--package")
        return checkPackage(QString::fromLocal8Bit(argv[2]), QString::fromLocal8Bit(argv[3]));
    checkVersions();
    checkSelection();
    checkStaging();
    checkLauncherFiles();
    checkTransfer();
    checkUpdater();
    qInfo("PASS: versions, release selection, staging, launcher files, transfer and the update job");
    return 0;
}
