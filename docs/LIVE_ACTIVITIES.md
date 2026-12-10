# Live Activities API

Lets other programs on your PC show their own activity on the island — a build, an export, a download, a countdown — with progress, and update or remove it later.

**Off by default.** Turn it on in *Settings → System → Integrations*.

## Transport

- Named pipe `\\.\pipe\DynamicIslandForWindows.LiveActivities.<SessionId>` (your Windows session id: `(Get-Process -Id $PID).SessionId` in PowerShell, `ProcessIdToSessionId` in code).
- Only **your Windows user account** (and SYSTEM) can open it; remote clients are rejected. There is no network listener.
- Message mode: write one UTF-8 JSON object (≤ 8 KB) as one message, read one JSON reply.
- One client at a time; if you get `ERROR_PIPE_BUSY`, wait (`WaitNamedPipe`) and retry. Idle connections are closed after 60 s.
- At most 20 requests per second per connection; at most 16 external activities at once.

## Requests

```json
{"op":"create","id":"build-001","title":"Building application","subtitle":"Release configuration","progress":67,"priority":2,"persistent":true}
{"op":"update","id":"build-001","progress":80}
{"op":"complete","id":"build-001"}
{"op":"cancel","id":"build-001"}
{"op":"ping"}
```

| Field | Type | Rules |
| --- | --- | --- |
| `op` | string | `create` (also replaces), `update`, `complete`, `cancel`, `ping` |
| `id` | string | 1–64 of `A–Z a–z 0–9 . _ -`; your own namespace (cannot touch built-in activities) |
| `title` | string | required for `create`; ≤ 80 characters, no control characters |
| `subtitle` | string | ≤ 120 characters |
| `progress` | number | 0–100; omit for none (draws a progress ring) |
| `priority` | integer | 0–6, default 4 (see below) |
| `persistent` | bool | default `true`. `false` = a transient alert shown for `ttl_seconds` (default 8) |
| `ttl_seconds` | number | 0–3600; also expires a persistent activity |
| `type` | string | optional hint (e.g. `"progress"`), accepted for forward compatibility |

Unknown fields are rejected, to catch typos. `update` keeps fields you don't send.

Replies: `{"ok":true}` or `{"ok":false,"error":"…"}`.

## Priority

| Level | Meaning | Shown relative to built-in activities |
| --- | --- | --- |
| 0 | Critical | above everything |
| 1 | Urgent interaction | with Quick Lookup / alerts |
| 2 | User-controlled timer-like | with the focus timer |
| 3 | Ongoing activity | with media |
| 4 | Background progress (default) | with downloads |
| 5 | Notification-like | with notifications |
| 6 | Low | below media |

Exact numbers: P0→1, P1→15, P2→128, P3→138, P4→118, P5→98, P6→150 on the engine scale where built-ins use 10–140 (see `Activities.Priority.*` in `settings.ini.example`). The island shows the most important external activity in one slot; others wait their turn.

## Samples

- PowerShell: [`samples/live-activities/send-activity.ps1`](../samples/live-activities/send-activity.ps1)
- Python (stdlib only): [`samples/live-activities/build_progress.py`](../samples/live-activities/build_progress.py) — simulated build, or `python build_progress.py -- <command>` to wrap a real one.
- C#: `System.IO.Pipes.NamedPipeClientStream` with `ReadMode = PipeTransmissionMode.Message` (same as the PowerShell sample).

## Limits today

- Rendering is a compact pill (title · subtitle · percent, progress ring). Activity-specific expanded cards are planned (Milestone 2).
- Activities are not persisted across restarts of the island.
