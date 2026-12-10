"""Shows a build's progress on Dynamic Island via the Live Activities API.

    python build_progress.py            # simulated 10-step build
    python build_progress.py -- make    # wrap a real command (progress = elapsed lines, then done)

Standard library only. Requires Settings > System > "Let apps on this PC show
activities" to be on.
"""
import ctypes
import json
import os
import subprocess
import sys
import time


class LiveActivities:
    def __init__(self):
        session = ctypes.c_ulong()
        ctypes.windll.kernel32.ProcessIdToSessionId(os.getpid(), ctypes.byref(session))
        name = r"\\.\pipe\DynamicIslandForWindows.LiveActivities.%d" % session.value
        # The server accepts one client at a time; retry briefly if busy.
        for _ in range(50):
            try:
                self.pipe = open(name, "r+b", buffering=0)
                return
            except OSError:
                time.sleep(0.1)
        raise RuntimeError("Dynamic Island is not running or the Live Activities API is off.")

    def send(self, **request):
        self.pipe.write(json.dumps(request).encode("utf-8"))
        reply = json.loads(self.pipe.read(4096).decode("utf-8"))
        if not reply.get("ok"):
            raise RuntimeError(reply.get("error"))
        return reply

    def close(self):
        self.pipe.close()


def main():
    island = LiveActivities()
    try:
        if "--" in sys.argv:
            cmd = sys.argv[sys.argv.index("--") + 1:]
            island.send(op="create", id="build", title="Building", subtitle=" ".join(cmd)[:120], priority=4)
            code = subprocess.call(cmd)
            island.send(op="create", id="build", title="Build " + ("succeeded" if code == 0 else "failed"),
                        persistent=False, ttl_seconds=8, priority=2)
            return code
        island.send(op="create", id="build", title="Building application", subtitle="Release configuration",
                    progress=0, priority=4)
        for step in range(1, 11):
            time.sleep(0.5)
            island.send(op="update", id="build", progress=step * 10)
        island.send(op="complete", id="build")
        island.send(op="create", id="build-done", title="Build succeeded", persistent=False, ttl_seconds=5)
        return 0
    finally:
        island.close()


if __name__ == "__main__":
    sys.exit(main())
