#include "release.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace kobalt::pocketbook::update {
QString Version::text() const
{
    return valid() ? QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(patch) : QString();
}

Version parseVersion(const QString &text)
{
    static const QRegularExpression pattern(QStringLiteral(
            "\\A(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})\\z"));
    const auto match = pattern.match(text);
    if (!match.hasMatch())
        return {};
    return { match.captured(1).toInt(), match.captured(2).toInt(), match.captured(3).toInt() };
}

Version parseTag(const QString &tag)
{
    const QLatin1String prefix("pocketbook-v");
    return tag.startsWith(prefix) ? parseVersion(tag.mid(prefix.size())) : Version{};
}

int compare(const Version &a, const Version &b)
{
    if (a.major != b.major)
        return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor)
        return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch)
        return a.patch < b.patch ? -1 : 1;
    return 0;
}

Selection selectRelease(const QByteArray &json, const Version &installed, bool prereleases,
                        Release &release)
{
    release = {};
    const auto document = QJsonDocument::fromJson(json);
    if (!document.isArray() || !installed.valid())
        return Selection::Invalid;
    Version best = installed;
    const auto entries = document.array();
    for (const auto &item : entries) {
        const auto entry = item.toObject();
        const auto tag = entry.value("tag_name").toString();
        const auto version = parseTag(tag);
        // A missing flag reads as set: an entry that does not say it is published is left out.
        if (!version.valid() || entry.value("draft").toBool(true)
            || (!prereleases && entry.value("prerelease").toBool(true))
            || compare(version, best) <= 0)
            continue;
        const auto assets = entry.value("assets").toArray();
        for (const auto &file : assets) {
            const auto asset = file.toObject();
            if (asset.value("name").toString() != QLatin1String(packageName)
                || asset.value("state").toString(QStringLiteral("uploaded"))
                        != QLatin1String("uploaded"))
                continue;
            const auto size = asset.value("size").toDouble(-1);
            const auto digest = asset.value("digest").toString();
            const auto hex = digest.mid(7).toLatin1();
            const auto hash = QByteArray::fromHex(hex);
            if (size <= 0 || size > double(maxPackageSize) || size != double(qint64(size))
                || !digest.startsWith(QLatin1String("sha256:")) || hash.size() != 32
                || hash.toHex() != hex)
                continue;
            best = version;
            release = { tag, version.text(), hash, qint64(size) };
            break;
        }
    }
    return release.valid() ? Selection::Found : Selection::Current;
}
} // namespace kobalt::pocketbook::update
