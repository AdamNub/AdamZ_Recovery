#include <cassert>

#include "adamz/storage/mount_monitor.h"

int main() {
    using namespace adamz::storage;
    MountStateMonitor monitor;
    MountSnapshot mounted{
        "mount-data", {"local.files", "opaque-data"}, "ext4",
        MountState::kMountedReadOnly, StorageHealth::kHealthy,
        1000, 400, 100, ""};

    assert(monitor.Update(mounted).ok());
    auto current = monitor.Get("mount-data");
    assert(current.ok());
    assert(current.value().state == MountState::kMountedReadOnly);
    assert(monitor.List().size() == 1);

    auto stale = mounted;
    stale.observed_at_unix_seconds = 99;
    assert(!monitor.Update(stale).ok());

    auto reassigned = mounted;
    reassigned.location.opaque_location_id = "different-location";
    reassigned.observed_at_unix_seconds = 101;
    assert(!monitor.Update(reassigned).ok());

    auto impossible_capacity = mounted;
    impossible_capacity.mount_id = "bad-capacity";
    impossible_capacity.available_bytes = 1001;
    assert(!monitor.Update(impossible_capacity).ok());

    auto writable_without_capacity = mounted;
    writable_without_capacity.mount_id = "bad-writable";
    writable_without_capacity.state = MountState::kMountedReadWrite;
    writable_without_capacity.total_bytes = 0;
    writable_without_capacity.available_bytes = 0;
    assert(!monitor.Update(writable_without_capacity).ok());

    auto unmounted = mounted;
    unmounted.state = MountState::kUnmounted;
    unmounted.total_bytes = 0;
    unmounted.available_bytes = 0;
    unmounted.observed_at_unix_seconds = 101;
    assert(monitor.Update(unmounted).ok());
    assert(monitor.Get("mount-data").value().state == MountState::kUnmounted);

    assert(monitor.Remove("mount-data"));
    assert(!monitor.Get("mount-data").ok());
    return 0;
}
