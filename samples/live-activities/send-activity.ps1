# send-activity.ps1 - sends one Live Activities request to Dynamic Island and prints the reply.
#
#   .\send-activity.ps1 '{"op":"create","id":"build-001","title":"Building","progress":10}'
#   .\send-activity.ps1 '{"op":"update","id":"build-001","progress":60}'
#   .\send-activity.ps1 '{"op":"complete","id":"build-001"}'
#
# Requires Settings > System > "Let apps on this PC show activities" to be on.
param([Parameter(Mandatory = $true)][string]$Json, [int]$TimeoutMs = 2000)

$session = (Get-Process -Id $PID).SessionId
$pipe = New-Object System.IO.Pipes.NamedPipeClientStream(".", "DynamicIslandForWindows.LiveActivities.$session",
    [System.IO.Pipes.PipeDirection]::InOut)
try {
    $pipe.Connect($TimeoutMs)  # throws TimeoutException if the island is not running or the API is off
    $pipe.ReadMode = [System.IO.Pipes.PipeTransmissionMode]::Message
    $bytes = [Text.Encoding]::UTF8.GetBytes($Json)
    $pipe.Write($bytes, 0, $bytes.Length)
    $pipe.Flush()
    $buffer = New-Object byte[] 4096
    $n = $pipe.Read($buffer, 0, $buffer.Length)
    [Text.Encoding]::UTF8.GetString($buffer, 0, $n)
} finally {
    $pipe.Dispose()
}
