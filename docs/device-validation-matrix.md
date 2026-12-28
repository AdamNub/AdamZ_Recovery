# Device Validation Matrix

## 1. Purpose

A device is supported only for the features that have been tested on that device and recorded against a specific source manifest and recovery build.

## 2. Validation stages

| Stage | Validation | Passing evidence |
|---|---|---|
| 1. Identity | Model, codename, board identity | Consistent identity record |
| 2. Boot | Recovery image starts and remains stable | Boot log and repeatable startup |
| 3. Display/input | Display, touch, physical keys | Functional interaction test |
| 4. Storage discovery | Enumerate partitions and filesystems | Captured read-only inventory |
| 5. Mounting | Mount/unmount supported filesystems | Successful controlled tests |
| 6. USB/ADB | Host detection and file transfer | Transfer and disconnect/reconnect evidence |
| 7. Slots | Read slot state and validate behavior | Device-specific test record |
| 8. Encryption | Detect and decrypt supported data | Verified test with documented scheme |
| 9. Backup/restore | Backup and restore controlled test data | Integrity comparison |
| 10. Installation | Install a known-good test package | Verified result and logs |
| 11. Reboot | Supported reboot destinations | Confirmed destination and logs |
| 12. Failure handling | Invalid profile, missing device, interrupted operations | Safe failure evidence |

Not every device supports every stage. Unsupported features must be marked as such, not counted as passing.

## 3. Destructive test policy

Never validate destructive operations against a user's only copy of important data or an unverified partition. Use controlled test devices, disposable test data, verified images, and a documented recovery path. Partition-table changes and boot-critical writes require separate review.

## 4. Required test record

Each test record should include:
- Device model, codename, hardware revision if relevant.
- Profile ID and revision.
- Adamz manifest commit and project revisions.
- Recovery image checksum.
- Test stage and capability tested.
- Test result, logs, known limitations, and date.
- Maintainer or tester identity.

Do not include passwords, encryption keys, private tokens, or personal user data in test logs.

## 5. Support decision

A support label must describe the tested scope. A boot-only test supports a bootable claim, not a claim of complete backup, restore, encryption, or flashing support.
