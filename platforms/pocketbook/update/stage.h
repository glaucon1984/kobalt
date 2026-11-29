#pragma once
#include "release.h"
#include "transfer.h"
#include <QString>
#include <functional>

class QIODevice;

namespace kobalt::pocketbook::update {
// Where an update lives on the device, under applications/kobalt/update/. The binary writes
// download/, incoming/ and staged/; everything else belongs to the launcher (device/kobalt.app),
// which reads staged/ at the next start. The two sides agree on these names only:
//   staged/          a complete package: ready (written last), version, kobalt.app (the new
//                    launcher) and the entries that replace those of applications/kobalt/
//                    (kobalt-pb, cacert.pem, assets/, version)
//   previous/        what the launcher replaced, with a copy of the profile's files
//   trial            the swapped-in version has not shown a page yet; the launcher counts the
//                    starts in it and puts previous/ back at the third
//   result           one line from the launcher for the next start of the binary:
//                    "updated <version>", "rolled-back <version>" (it did not show a page),
//                    "not-installed <version>" (the swap could not finish) or
//                    "went-back <version>" (update/rollback was put there by hand)
//   skip             the version the launcher rolled back, so that it is not offered unasked
struct Layout
{
    // applications/kobalt
    QString root;

    QString updates() const { return root + QStringLiteral("/update"); }

    QString staged() const { return updates() + QStringLiteral("/staged"); }

    QString incoming() const { return updates() + QStringLiteral("/incoming"); }

    QString downloads() const { return updates() + QStringLiteral("/download"); }
};

// The partly or wholly downloaded package of this release. Named after the release's digest, so
// that a part is only ever continued with the same file.
QString downloadPath(const Layout &layout, const Release &release);
// Downloads of other releases, and a package that has been unpacked, are of no use any more.
void removeDownloads(const Layout &layout, const QString &except = {});

// Unpacks a downloaded and verified package into incoming/, checks what it holds and publishes
// it as staged/ with one rename. Only the launcher and what belongs in applications/kobalt/ are
// taken; the folders a user keeps there (profile, dictionaries, fonts, plugins…) can never be in
// a package. Runs on the update worker.
bool stagePackage(QIODevice &package, const Layout &layout, const Release &release, QString &error,
                  const Progress &progress = {}, const std::function<bool()> &cancelled = {});
// The version staged and waiting for the next start, empty when there is none.
QString stagedVersion(const Layout &layout);

struct LauncherReport
{
    enum class Kind { None, Updated, RolledBack, NotInstalled, WentBack } kind = Kind::None;
    // The version the launcher swapped in, or the one it took out again or could not put in.
    QString version;
};

// Reads the launcher's result line and removes it, so that it is reported once.
LauncherReport takeLauncherReport(const Layout &layout);
// The swapped-in version shows its first page: the launcher stops counting starts.
bool trialPending(const Layout &layout);
bool acceptTrial(const Layout &layout);
// The version the launcher rolled back, empty when there is none.
QString skippedVersion(const Layout &layout);
} // namespace kobalt::pocketbook::update
