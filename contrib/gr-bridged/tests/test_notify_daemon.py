#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""grd-sim under a fake systemd notify socket: READY=1 only after warm-up, WATCHDOG=1 at
half WATCHDOG_USEC while healthy, pings stop once the engine FAULTs (so systemd's watchdog
restarts it), STOPPING=1 on SIGTERM. Also checks `grctl metrics` and the socket mode."""
import os, socket, stat, subprocess, sys, tempfile, time

b = sys.argv[1] if len(sys.argv) > 1 else "build"
d = tempfile.mkdtemp()
ns = os.path.join(d, "notify")
r = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
r.bind(ns)
r.settimeout(0.05)
env = dict(os.environ, NOTIFY_SOCKET=ns, WATCHDOG_USEC="200000")
env.pop("WATCHDOG_PID", None)
sock = os.path.join(d, "c.sock")
p = subprocess.Popen([f"{b}/grd-sim", f"--socket={sock}", f"--lock={d}/l", "--poll-ms=2", "--watch-ms=50",
                      "--grace-ms=20", "--sim-latency-us=1000", "--sim-drop-nth=5"], env=env,
                     stderr=subprocess.DEVNULL)
msgs = []
def collect(sec):
    end = time.time() + sec
    while time.time() < end:
        try:
            msgs.append((time.time(), r.recv(256).decode()))
        except socket.timeout:
            pass
collect(1.0)
assert msgs and msgs[0][1].startswith("READY=1"), msgs[:2]
pings = [t for t, m in msgs if m == "WATCHDOG=1"]
assert len(pings) >= 6, f"healthy daemon pinged {len(pings)} times in 1 s (want ~10)"
assert stat.S_IMODE(os.stat(sock).st_mode) == 0o660
m = subprocess.run([f"{b}/grctl", "-s", sock, "metrics"], capture_output=True, text=True).stdout
assert 'gr_bridged_state{estate="run"} 1' in m and 'gr_bridged_jobs_total{result="completed"} 3' in m, m
# job 5 overall (2nd client job) never lands -> TIMEOUT -> FAULT -> pings stop
subprocess.run([f"{b}/grctl", "-s", sock, "submit", "2"], capture_output=True, check=True)
time.sleep(0.5)
h = subprocess.run([f"{b}/grctl", "-s", sock, "health"], capture_output=True, text=True)
assert h.returncode == 1 and "ok=0 estate=fault" in h.stdout, h.stdout
msgs.clear()
collect(1.0)
assert not [1 for _, x in msgs if x == "WATCHDOG=1"], "pinged while in FAULT"
p.terminate()
assert p.wait(5) == 4, "FAULT exit status"
collect(0.3)
assert any(x == "STOPPING=1" for _, x in msgs), msgs
print(f"test_notify_daemon: PASS (healthy pings/s={len(pings)}, fault pings=0)")
