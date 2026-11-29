#include "stage.h"
#include "publication/zip_directory.h"
#include "publication/zip_resource.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStorageInfo>
#include <QVector>
#include <unistd.h>

namespace kobalt::pocketbook::update {
namespace {
// A name the device's FAT storage can hold, with no way out of its folder.
bool permitted(const QString &path)
{
    const auto parts = path.split(QLatin1Char('/'));
    for (const auto &part : parts) {
        if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String("..")
            || part.endsWith(QLatin1Char('.')) || part.endsWith(QLatin1Char(' ')))
            return false;
        for (const auto c : part)
            if (c.unicode() < 32 || QStringLiteral("\\:*?\"<>|").contains(c))
                return false;
    }
    return true;
}

// What applications/kobalt/ holds that is not the package's: the user's folders and files, and
// the names the launcher uses inside staged/ and previous/. A package never replaces them.
bool reserved(const QString &name)
{
    static const QSet<QString> names{
        QStringLiteral("profile"),      QStringLiteral("dictionaries"),
        QStringLiteral("fonts"),        QStringLiteral("plugins"),
        QStringLiteral("plugin-data"),  QStringLiteral("screensaver"),
        QStringLiteral("wallpapers"),   QStringLiteral("update"),
        QStringLiteral("kobalt.log"),   QStringLiteral("open.cfg"),
        QStringLiteral("bootlogo.bmp"), QStringLiteral("assets-verified.json"),
        QStringLiteral("kobalt.app"),   QStringLiteral("ready"),
        QStringLiteral("items"),
    };
    return names.contains(name.toCaseFolded());
}

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush()
            && fsync(file.handle()) == 0;
}

QByteArray readStart(const QString &path, qint64 length)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(length) : QByteArray();
}

// One line of a launcher file, without its line end.
QString readLine(const QString &path)
{
    return QString::fromUtf8(readStart(path, 256)).section(QLatin1Char('\n'), 0, 0).trimmed();
}

// A 32-bit little-endian ARM executable, as the firmware runs them.
bool armExecutable(const QByteArray &start)
{
    return start.size() >= 20
            && start.startsWith("\x7f"
                                "ELF")
            && start.at(4) == 1 && start.at(5) == 1 && uchar(start.at(18)) == 40
            && start.at(19) == 0;
}

struct Entry
{
    QString name, target;
    quint64 size;
    bool executable;
};
} // namespace

QString downloadPath(const Layout &layout, const Release &release)
{
    return layout.downloads()
            + QStringLiteral("/kobalt-pb-%1-%2.zip.part")
                      .arg(release.version, QString::fromLatin1(release.sha256.toHex().left(16)));
}

void removeDownloads(const Layout &layout, const QString &except)
{
    const QDir folder(layout.downloads());
    const auto files = folder.entryInfoList(QDir::Files | QDir::Hidden);
    for (const auto &file : files)
        if (file.absoluteFilePath() != QFileInfo(except).absoluteFilePath())
            QFile::remove(file.absoluteFilePath());
}

QString stagedVersion(const Layout &layout)
{
    if (!QFileInfo::exists(layout.staged() + QStringLiteral("/ready")))
        return {};
    return parseVersion(readLine(layout.staged() + QStringLiteral("/version"))).text();
}

bool stagePackage(QIODevice &package, const Layout &layout, const Release &release, QString &error,
                  const Progress &progress, const std::function<bool()> &cancelled)
{
    error = QStringLiteral("Could not unpack the update");
    const auto stopped = [&] {
        if (!cancelled || !cancelled())
            return false;
        error = QStringLiteral("Update cancelled");
        return true;
    };
    // The launcher finishes or undoes a swap before it starts the binary; a marker that is
    // still there means it could do neither, and nothing may be staged over that.
    if (QFileInfo::exists(layout.updates() + QStringLiteral("/applying"))
        || QFileInfo::exists(layout.updates() + QStringLiteral("/reverting"))) {
        error = QStringLiteral("An earlier update is still being installed");
        return false;
    }
    QDir incoming(layout.incoming());
    if ((incoming.exists() && !incoming.removeRecursively()) || !QDir().mkpath(layout.incoming()))
        return false;

    struct Cleanup
    {
        QDir &folder;
        bool keep;

        ~Cleanup()
        {
            if (!keep)
                folder.removeRecursively();
        }
    } cleanup{ incoming, false };

    zip::Directory directory;
    if (!zip::readDirectory(package, directory)) {
        error = QStringLiteral("The update is not a ZIP archive");
        return false;
    }
    const QString folder = QStringLiteral("kobalt/"), launcher = QStringLiteral("kobalt.app");
    QVector<Entry> selected;
    QSet<QString> seen;
    quint64 total = 0;
    const auto &entries = directory.entries;
    int offset = 0;
    for (int i = 0; i < directory.count; ++i) {
        if (entries.size() - offset < 46 || zip::field<quint32>(entries, offset) != 0x02014b50)
            return false;
        const auto length = zip::field<quint16>(entries, offset + 28);
        const auto next = offset + 46 + length + zip::field<quint16>(entries, offset + 30)
                + zip::field<quint16>(entries, offset + 32);
        zip::Member member{};
        if (next > entries.size() || !zip::member(entries, offset, member))
            return false;
        const auto raw = entries.mid(offset + 46, length);
        const auto mode = zip::field<quint32>(entries, offset + 38) >> 16;
        offset = next;
        const auto name = QString::fromUtf8(raw);
        // The icons and the USB installer in the package are not the updater's to place.
        if (name.endsWith(QLatin1Char('/')) || (name != launcher && !name.startsWith(folder)))
            continue;
        const auto target = name == launcher ? name : name.mid(folder.size());
        if (name.toUtf8() != raw || !permitted(target) || seen.contains(target.toCaseFolded())
            || ((mode & 0170000) && (mode & 0170000) != 0100000)
            || (name != launcher && reserved(target.section(QLatin1Char('/'), 0, 0)))
            || member.size > 512u * 1024 * 1024)
            return false;
        seen.insert(target.toCaseFolded());
        total += member.size;
        selected.append(Entry{ name, target, member.size,
                               (mode & 0111) != 0 || target == launcher
                                       || target == QLatin1String("kobalt-pb") });
    }
    if (offset != entries.size() || total > 1024u * 1024 * 1024)
        return false;
    for (const auto *required : { "kobalt.app", "kobalt-pb", "version", "assets/manifest.json" }) {
        if (!seen.contains(QString::fromLatin1(required))) {
            error = QStringLiteral("The update package is incomplete");
            return false;
        }
    }
    const QStorageInfo storage(layout.updates());
    if (storage.isValid() && storage.bytesAvailable() >= 0
        && quint64(storage.bytesAvailable()) < total + 16u * 1024 * 1024) {
        error = QStringLiteral("Not enough free space for the update");
        return false;
    }

    ZipResourceIndex index;
    qint64 written = 0;
    if (progress)
        progress(Phase::Unpack, 0, qint64(total));
    for (const auto &entry : selected) {
        const auto output = incoming.filePath(entry.target);
        ZipResource stream;
        if (!stream.open(package, entry.name, index, 512LL * 1024 * 1024)
            || !incoming.mkpath(QFileInfo(output).path()))
            return false;
        QFile file(output);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        while (!stream.finished() && stream.valid()) {
            if (stopped())
                return false;
            const auto bytes = stream.next();
            if (file.write(bytes) != bytes.size())
                return false;
            written += bytes.size();
            if (progress)
                progress(Phase::Unpack, written, qint64(total));
        }
        if (!stream.valid() || quint64(file.size()) != entry.size || !file.flush()
            || fsync(file.handle()) != 0)
            return false;
        file.close();
        if (entry.executable)
            file.setPermissions(file.permissions() | QFile::ExeOwner | QFile::ExeGroup
                                | QFile::ExeOther);
    }
    if (stopped())
        return false;

    // What the launcher is about to start has to be a program this device can run, with the
    // launcher and the asset bundle the binary checks at every start, of the announced version.
    error = QStringLiteral("The update package is not a PocketBook build of the announced version");
    if (!armExecutable(readStart(incoming.filePath(QStringLiteral("kobalt-pb")), 20))
        || !readStart(incoming.filePath(launcher), 9).startsWith("#!/bin/sh")
        || readLine(incoming.filePath(QStringLiteral("version"))) != release.version
        || !parseVersion(release.version).valid()
        || !QJsonDocument::fromJson(
                    readStart(incoming.filePath(QStringLiteral("assets/manifest.json")),
                              4 * 1024 * 1024))
                    .isObject())
        return false;
    error = QStringLiteral("Could not unpack the update");
    // Written last: the launcher takes a folder for a package only with this file in it.
    if (!writeFile(incoming.filePath(QStringLiteral("ready")), release.version.toUtf8() + '\n'))
        return false;
    // The firmware's USB export was seen to drop what the page cache still held.
    ::sync();
    QDir staged(layout.staged());
    if ((staged.exists() && !staged.removeRecursively())
        || !QDir(layout.updates()).rename(QStringLiteral("incoming"), QStringLiteral("staged")))
        return false;
    cleanup.keep = true;
    ::sync();
    error.clear();
    return true;
}

LauncherReport takeLauncherReport(const Layout &layout)
{
    const auto path = layout.updates() + QStringLiteral("/result");
    if (!QFileInfo::exists(path))
        return {};
    const auto words = readLine(path).split(QLatin1Char(' '));
    QFile::remove(path);
    LauncherReport report;
    report.version = parseVersion(words.value(1)).text();
    if (words.value(0) == QLatin1String("updated"))
        report.kind = LauncherReport::Kind::Updated;
    else if (words.value(0) == QLatin1String("rolled-back"))
        report.kind = LauncherReport::Kind::RolledBack;
    else if (words.value(0) == QLatin1String("not-installed"))
        report.kind = LauncherReport::Kind::NotInstalled;
    else if (words.value(0) == QLatin1String("went-back"))
        report.kind = LauncherReport::Kind::WentBack;
    return report;
}

bool trialPending(const Layout &layout)
{
    return QFileInfo::exists(layout.updates() + QStringLiteral("/trial"));
}

bool acceptTrial(const Layout &layout)
{
    const auto path = layout.updates() + QStringLiteral("/trial");
    if (!QFileInfo::exists(path))
        return true;
    const bool removed = QFile::remove(path);
    ::sync();
    return removed;
}

QString skippedVersion(const Layout &layout)
{
    return parseVersion(readLine(layout.updates() + QStringLiteral("/skip"))).text();
}
} // namespace kobalt::pocketbook::update
