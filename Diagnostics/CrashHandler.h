// CrashHandler.h — last-chance crash logging and optional local minidumps.
//
// On an unhandled exception (or CRT abort / invalid parameter / pure call /
// std::terminate) it logs the exception code, faulting module and offset, and
// — when Diagnostics.CrashDumps is on (default) — writes a small minidump
// (thread stacks and module list only, no heap) to the Logs folder, keeping
// the newest 5. Dumps never leave the PC unless the user exports them.
#pragma once

#include <string>

namespace CrashHandler {

void Install(const std::wstring& dumpDir, bool writeDumps);
void SetWriteDumps(bool writeDumps);
// Count of crash-*.dmp files newer than `sinceFileTime` (100 ns units), for a
// "the app closed unexpectedly" note at the next start.
int CountDumpsSince(unsigned long long sinceFileTime);

}  // namespace CrashHandler
