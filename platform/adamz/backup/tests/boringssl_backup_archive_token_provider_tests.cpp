#include <cassert>
#include <set>
#include <string>

#include "adamz/backup/boringssl_backup_archive_token_provider.h"

int main() {
    adamz::backup::BoringSslBackupArchiveTokenProvider provider;
    std::set<std::string> tokens;
    for (int i = 0; i < 128; ++i) {
        auto token = provider.GenerateToken();
        assert(token.ok());
        assert(token.value().size() == 32);
        for (unsigned char c : token.value()) {
            assert((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
        }
        tokens.insert(token.value());
    }
    assert(tokens.size() == 128);
    return 0;
}
