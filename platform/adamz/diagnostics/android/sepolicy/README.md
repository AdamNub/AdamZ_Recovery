# Android ROM diagnostics SELinux integration template

This is a narrowly scoped starting point, not a universal drop-in policy.
Integrate the `.te` and `file_contexts` into the target ROM's vendor/private
policy and compile against that Android branch.

The init service remains disabled and its rc file is not installed by Soong.
Do not enable it until:
1. The binary receives the declared executable label and init domain transition.
2. The spool directory is system-owned, mode 0700, and receives its dedicated
   label. The identity directory `/data/misc/adamz-diagnostics-identity`
   is a sibling of the spool, system-owned and mode 0700; its install-ID file
   is mode 0600 with the expected owner.
3. The target branch supports the `read_logd` macro and it compiles.
4. Inspect labels for `/data/tombstones`, `/sys/fs/pstore`, and
   `/proc/sys/kernel/random/boot_id`. This template intentionally grants no
   access to these sources. Add only read-only access to exact labels observed
   on the target ROM; do not grant broad proc/sysfs/data access.
5. Review every denial from a clean boot and capture pass. Never turn all
   audit output into allow rules.
6. Run policy compilation, neverallow checks, boot tests and capture tests in
   enforcing mode. Do not use permissive domains or global permissive mode.

The daemon runs in `adamz_rom_diagnostics` under ordinary system UID. It
receives no root, `dac_override`, `sys_admin`, network, shell, or arbitrary
app-data access. POSIX ownership, mode, no-follow and link-count checks remain
independent of SELinux. The identity directory is separate from the spool;
the only parent traversal grant is search on platform `misc_data_file`.
