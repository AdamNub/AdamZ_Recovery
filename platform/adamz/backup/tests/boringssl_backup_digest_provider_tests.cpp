#include <cassert>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "adamz/backup/boringssl_backup_digest_provider.h"

int main() {
    adamz::backup::BoringSslBackupDigestProvider provider;
    auto empty_result = provider.CreateSha256();
    assert(empty_result.ok());
    auto empty = std::move(empty_result.value());
    auto empty_digest = empty->Finish();
    assert(empty_digest.ok());
    assert(empty_digest.value() ==
        "e3b0c44298fc1c149afbf4c8996fb924"
        "27ae41e4649b934ca495991b7852b855");
    assert(!empty->Finish().ok());

    auto abc_result = provider.CreateSha256();
    assert(abc_result.ok());
    auto abc = std::move(abc_result.value());
    const std::vector<std::uint8_t> bytes{'a', 'b', 'c'};
    auto updated = abc->Update(bytes);
    assert(updated.ok() && updated.value());
    auto digest = abc->Finish();
    assert(digest.ok());
    assert(digest.value() ==
        "ba7816bf8f01cfea414140de5dae2223"
        "b00361a396177a9cb410ff61f20015ad");
    assert(!abc->Update(bytes).ok());
    return 0;
}
