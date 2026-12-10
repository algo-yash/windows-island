// LiveActivityServer.h — local named-pipe endpoint for the Live Activities API.
//
// Pipe: \\.\pipe\DynamicIslandForWindows.LiveActivities.<SessionId>
//  - only the current Windows user (and SYSTEM) may connect (explicit DACL);
//  - remote clients are rejected (PIPE_REJECT_REMOTE_CLIENTS);
//  - message mode, one JSON request per message, one JSON response back;
//  - one client at a time (others get ERROR_PIPE_BUSY: WaitNamedPipe and retry);
//  - at most 20 requests per second per connection.
// Off by default (LiveActivities.Enabled). No network listener exists.
#pragma once

#include <functional>
#include <string>

#include "ActivityManager.h"

namespace LiveActivityServer {

std::wstring PipeName();  // for the current session

// `onChange` runs on the server thread whenever the visible state may change
// (and once a second while timed activities exist, so expiry is redrawn).
bool Start(Activities::ActivityManager* engine, std::function<void()> onChange);
void Stop();  // joins the server thread
bool IsRunning();

}  // namespace LiveActivityServer
