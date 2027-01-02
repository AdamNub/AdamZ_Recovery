// ISOLATED TEST FIXTURE — NEVER COMPILE OR LINK INTO PRODUCTION.
// Deliberately contains one violation for every static security rule so
// static_security_audit.py --self-test proves detection works.

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <vector>

void VulnFsAndPerm(const char* path, const char* dir) {
    char* tmp = mktemp(const_cast<char*>("/tmp/badXXXXXX"));  // SA-FS-001
    (void)tmp;
    int fd = open(path, O_RDONLY | O_CREAT, 0666);  // SA-FS-002 + SA-PERM-001
    mkdir(dir, 0777);                               // SA-PERM-001 + SA-SYS-001
    write(fd, "x", 1);                              // SA-SYS-001
    // SA-FD-001: intentionally missing close(fd) on return
    return;
}

void VulnExec(const char* cmd) {
    system(cmd);  // SA-EXEC-001
}

void VulnMemAndInt(unsigned count, unsigned elem_size, int fd) {
    unsigned total = count * elem_size;          // SA-INT-001
    void* buf = malloc(count * elem_size);       // SA-MEM-001 + SA-INT-001
    read(fd, buf, total);                        // SA-SYS-001 + SA-MEM-001
    char fixed[16];
    strcpy(fixed, "unsafe-copy");                // SA-MEM-001
    free(buf);
}

void VulnSensitiveLog(const char* auth_token, const char* user_password) {
    printf("auth=%s pass=%s\n", auth_token, user_password);  // SA-LOG-001
}
