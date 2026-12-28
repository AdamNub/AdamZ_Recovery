#include "adamz/network/cloud_transfer_engine.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>

using namespace adamz;
namespace {
void Check(bool v, const char* m) { if (!v) { std::cerr << "FAIL: " << m << '\n'; std::exit(1); } }
class Provider final : public network::ICloudStorageProvider {
public:
    bool fail{false};
    std::uint64_t bytes{4};
    std::string digest_override;
    network::CloudProviderCapabilities Capabilities() const override { return {true,true,true,false}; }
    core::Result<network::TransferChunkResult> TransferChunk(
        const network::TransferRequest& r, std::uint64_t offset, std::uint64_t max) override {
        if (fail) return core::Result<network::TransferChunkResult>::Failure(
            {core::ErrorCode::kIoFailure,"offline","fixture",true,false});
        const auto n = std::min<std::uint64_t>(bytes, max);
        const bool done = offset + n == r.total_bytes;
        return core::Result<network::TransferChunkResult>::Success(
            {n, done, done ? (digest_override.empty() ? r.expected_sha256 : digest_override) : std::string{}});
    }
};
network::TransferRequest Request() {
    return {"drive","acct-ref","session-ref","local-ref","remote-ref",
            network::TransferDirection::kUpload,8,4,
            "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};
}
}
int main() {
    network::CloudTransferEngine engine; Provider provider;
    Check(engine.RegisterProvider("drive",provider).ok(),"register");
    auto queued=engine.Queue(Request()); Check(queued.ok(),"queue");
    auto first=engine.Step(queued.value().transfer_id);
    Check(first.ok() && first.value().transferred_bytes==4 &&
          first.value().state==network::TransferState::kRunning,"bounded chunk");
    Check(engine.Pause(queued.value().transfer_id).ok(),"pause");
    Check(engine.Resume(queued.value().transfer_id).ok(),"resume");
    auto done=engine.Step(queued.value().transfer_id);
    Check(done.ok() && done.value().state==network::TransferState::kCompleted,"complete with digest");
    Check(!engine.Step(queued.value().transfer_id).ok(),"completed cannot step");
    auto bad=Request(); bad.opaque_remote_object_reference="../secret";
    Check(!engine.Queue(bad).ok(),"path-like opaque refs rejected");
    auto failed_request=Request(); failed_request.total_bytes=12;
    auto failed=engine.Queue(failed_request); Check(failed.ok(),"queue retry test");
    provider.fail=true;
    Check(!engine.Step(failed.value().transfer_id).ok(),"provider offline failure");
    provider.fail=false;
    Check(engine.Retry(failed.value().transfer_id).ok(),"retry");
    Check(engine.Cancel(failed.value().transfer_id).ok(),"cancel");
    Check(!engine.Resume(failed.value().transfer_id).ok(),"cancelled cannot resume");
    auto mismatch=Request(); mismatch.expected_sha256=std::string(64,'b');
    auto integrity=engine.Queue(mismatch); Check(integrity.ok(),"queue integrity test");
    provider.bytes=8; provider.digest_override=std::string(64,'a');
    auto integrity_progress=engine.Step(integrity.value().transfer_id);
    Check(integrity_progress.ok() && integrity_progress.value().transferred_bytes==4,
          "integrity transfer remains incomplete until final chunk");
    Check(!engine.Step(integrity.value().transfer_id).ok(),"digest mismatch rejected on final chunk");
    Check(engine.Inspect(integrity.value().transfer_id).value().state==network::TransferState::kFailed,
          "integrity failure terminal");
    std::cout << "All cloud transfer engine tests passed\n";
}
