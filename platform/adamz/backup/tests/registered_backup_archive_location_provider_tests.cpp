#include "adamz/backup/registered_backup_archive_location_provider.h"
#include "adamz/storage/registered_storage_directory_provider.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

using namespace adamz::backup;
using namespace adamz::storage;

namespace {
void Check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << std::endl;
        std::abort();
    }
}
}  // namespace

int main() {
    char first_template[] = "/tmp/adamz-archive-locations-a-XXXXXX";
    char second_template[] = "/tmp/adamz-archive-locations-b-XXXXXX";
    char* first_root = mkdtemp(first_template);
    char* second_root = mkdtemp(second_template);
    if (!first_root || !second_root) return 1;

    const int first_fd = open(first_root, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    const int second_fd = open(second_root, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (first_fd < 0 || second_fd < 0) return 2;

    const StorageLocation location{"portable.provider", "volume:opaque/one"};
    RegisteredStorageDirectoryProvider directories;
    RegisteredBackupArchiveLocationProvider archives(directories);

    Check(!archives.MakeDestinationReference(location, 0).ok(),
          "zero mount generation cannot create a destination reference");
    Check(directories.Register(location, first_fd, 1).ok(),
          "trusted first mount descriptor registers");
    auto destination = archives.MakeDestinationReference(location, 1);
    Check(destination.ok(), "opaque destination reference is created");
    auto opened_root = archives.OpenDestinationDirectory(destination.value());
    Check(opened_root.ok() && opened_root.value() >= 0,
          "destination reference resolves to an owned directory descriptor");
    close(opened_root.value());

    Check(mkdirat(first_fd, "FileBackup-test_01", 0700) == 0,
          "create test archive directory");
    auto backup = archives.MakeBackupReference(destination.value(), "FileBackup-test_01");
    Check(backup.ok(), "backup reference is issued for an existing archive directory");
    auto backup_destination = archives.DestinationReferenceForBackup(backup.value());
    Check(backup_destination.ok() && backup_destination.value() == destination.value(),
          "backup reference resolves to its exact generation-bound destination");
    auto opened_backup = archives.OpenBackupDirectory(backup.value());
    Check(opened_backup.ok() && opened_backup.value() >= 0,
          "backup reference opens only its child directory");
    close(opened_backup.value());

    Check(!archives.OpenDestinationDirectory(backup.value()).ok(),
          "backup references cannot be used as destination references");
    Check(!archives.OpenBackupDirectory(destination.value()).ok(),
          "destination references cannot be used as backup references");
    Check(!archives.MakeBackupReference(destination.value(), "../escape").ok(),
          "archive directory traversal is rejected");
    Check(!archives.OpenBackupDirectory(
              "adb-backup-v1/706f727461626c652e70726f7669646572/"
              "766f6c756d653a6f70617175652f6f6e65/1/../escape").ok(),
          "encoded backup path traversal is rejected");

    Check(symlinkat("FileBackup-test_01", first_fd, "FileBackup-link") == 0,
          "create symlink archive fixture");
    Check(!archives.OpenBackupDirectory(
              "adb-backup-v1/706f727461626c652e70726f7669646572/"
              "766f6c756d653a6f70617175652f6f6e65/1/FileBackup-link").ok(),
          "archive directory symlinks are never followed");

    // Maximum legal provider/location identifiers create references longer
    // than the old 512-byte limit; both destination and backup paths must work.
    const StorageLocation maximum_location{
        std::string(128, 'p'), std::string(256, 'v')};
    Check(mkdirat(first_fd, "FileBackup-max", 0700) == 0,
          "create maximum-reference archive directory");
    Check(directories.Register(maximum_location, first_fd, 1).ok(),
          "maximum-size opaque location registers");
    auto maximum_destination = archives.MakeDestinationReference(maximum_location, 1);
    Check(maximum_destination.ok() && maximum_destination.value().size() > 512 &&
          maximum_destination.value().size() <= 1024,
          "maximum-size destination reference is created within the platform bound");
    auto maximum_destination_open =
        archives.OpenDestinationDirectory(maximum_destination.value());
    Check(maximum_destination_open.ok(),
          "maximum-size destination reference is accepted and resolved");
    if (maximum_destination_open.ok()) close(maximum_destination_open.value());
    auto maximum_backup = archives.MakeBackupReference(
        maximum_destination.value(), "FileBackup-max");
    Check(maximum_backup.ok() && maximum_backup.value().size() > 512 &&
          maximum_backup.value().size() <= 1024,
          "maximum-size backup reference is created within the platform bound");
    auto maximum_backup_open = archives.OpenBackupDirectory(maximum_backup.value());
    Check(maximum_backup_open.ok(),
          "maximum-size backup reference is accepted and resolved");
    if (maximum_backup_open.ok()) close(maximum_backup_open.value());
    Check(directories.Unregister(maximum_location),
          "maximum-size location unregisters");
    Check(unlinkat(first_fd, "FileBackup-max", AT_REMOVEDIR) == 0,
          "remove maximum-reference archive directory");

    Check(directories.Unregister(location), "first mount unregisters");
    Check(directories.Register(location, second_fd, 2).ok(),
          "new mount registers with strictly newer generation");
    Check(!archives.OpenDestinationDirectory(destination.value()).ok(),
          "destination references are invalid after mount generation changes");
    Check(!archives.OpenBackupDirectory(backup.value()).ok(),
          "backup references are invalid after mount generation changes");
    Check(!archives.MakeBackupReference(destination.value(), "FileBackup-test_01").ok(),
          "stale destination references cannot mint new backup references");

    auto second_destination = archives.MakeDestinationReference(location, 2);
    Check(second_destination.ok(),
          "new generation receives a fresh destination reference");
    auto second_open = archives.OpenDestinationDirectory(second_destination.value());
    Check(second_open.ok(), "new destination reference opens");
    close(second_open.value());

    Check(directories.Unregister(location), "second mount unregisters");
    Check(unlinkat(first_fd, "FileBackup-link", 0) == 0,
          "remove symlink fixture");
    Check(unlinkat(first_fd, "FileBackup-test_01", AT_REMOVEDIR) == 0,
          "remove archive fixture");
    close(first_fd);
    close(second_fd);
    Check(rmdir(first_root) == 0, "first temporary directory removed");
    Check(rmdir(second_root) == 0, "second temporary directory removed");
    return 0;
}
