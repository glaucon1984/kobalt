#pragma once
#include <QByteArray>
#include <QString>

// Updates of the PocketBook port from inside the reader (doc/pocketbook-notes.md, "Updates from
// inside the reader"). This folder is plain Qt, without inkview, so that the native tests build
// it: release.* picks a release, transfer.* downloads it, stage.* unpacks it for the launcher
// (device/kobalt.app), which swaps it in at the next start.
namespace kobalt::pocketbook::update {
// The port's own version, "0.14.0": platforms/pocketbook/VERSION, compiled into the binary and
// written into the package as kobalt/version. A release of it is tagged "pocketbook-v0.14.0".
struct Version
{
    int major = -1, minor = 0, patch = 0;

    bool valid() const { return major >= 0; }

    QString text() const;
};

// Three plain numbers, nothing else: "0.14.0". Returns an invalid version otherwise.
Version parseVersion(const QString &text);
// "pocketbook-v0.14.0". The fork's Kobo releases ("kobo-...") and anything else are invalid.
Version parseTag(const QString &tag);
// Negative, zero or positive, as a < b, a == b or a > b.
int compare(const Version &a, const Version &b);

// The package the updater takes from a release. The tar.gz beside it is for the USB installers.
inline constexpr auto packageName = "kobalt-pb.zip";
inline constexpr qint64 maxPackageSize = 256LL * 1024 * 1024;

struct Release
{
    QString tag, version;
    // The package's size and SHA-256, from GitHub's record of the asset.
    QByteArray sha256;
    qint64 size = 0;

    bool valid() const { return !tag.isEmpty(); }
};

enum class Selection {
    // Not a release list.
    Invalid,
    // Nothing newer than the installed version.
    Current,
    Found,
};

// The newest PocketBook release in a page of GitHub's release list (newest first) that is newer
// than `installed` and carries the package with its size and digest. Drafts never count;
// releases marked pre-release on GitHub count only with `prereleases`.
Selection selectRelease(const QByteArray &json, const Version &installed, bool prereleases,
                        Release &release);
} // namespace kobalt::pocketbook::update
