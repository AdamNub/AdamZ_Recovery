#include <cassert>
#include <chrono>
#include <thread>
#include "adamz/backup/partition_read_operation_gate.h"
int main() {
 using namespace std::chrono_literals;
 adamz::backup::PartitionReadOperationGate gate;
 auto first = gate.TryAcquire();
 assert(first && gate.active_operations() == 1);
 assert(!gate.CloseAndDrain(1ms));
 assert(!gate.TryAcquire() && !gate.Open());
 first.Reset();
 assert(gate.CloseAndDrain(10ms));
 assert(gate.Open());
 auto second = gate.TryAcquire();
 bool drained = false;
 std::thread closer([&] { drained = gate.CloseAndDrain(1s); });
 std::this_thread::sleep_for(10ms);
 assert(!gate.TryAcquire());
 second.Reset(); closer.join();
 assert(drained && gate.Open());
 auto third = gate.TryAcquire();
 assert(third);
 assert(!gate.CloseAndDrain(-1ms));
 third.Reset();
 assert(gate.CloseAndDrain(10ms));
 return 0;
}