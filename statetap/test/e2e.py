"""statetap on a desktop against the Pi's real SspLink: a fake host loads the wrapper (built for the Mac)
around a fake module; the grid macros' link captures its state and sends one back.
Run: python3 test/e2e.py /tmp/stap   (after building fake.so, inner/fake.so and host there)"""
import base64
import os
import socket
import subprocess
import sys
import time

DIR = sys.argv[1] if len(sys.argv) > 1 else "/tmp/stap"
sys.path.insert(0, os.path.expanduser("~/projects/eurorack/dualsense-eurorack-midi/src"))
from macros import ssp_link as L  # noqa: E402

fails = 0


def check(c, what):
    global fails
    print(("PASS " if c else "FAIL ") + what)
    fails += 0 if c else 1


s = socket.socket()
s.bind(("127.0.0.1", 0))
port = s.getsockname()[1]
s.close()
logs = []
link = L.SspLink(log=logs.append, use_midi=False, port=port)
env = dict(os.environ, STATETAP_DIR=DIR + "/inner/", STATETAP_PI=f"127.0.0.1:{port}")
host = subprocess.Popen([DIR + "/host", DIR + "/fake.so"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                        text=True, env=env)


def cmd(c):
    host.stdin.write(c + "\n")
    host.stdin.flush()


def frames(n):
    cmd(f"frames {n}")
    end = time.time() + n * 0.012 + 0.3
    while time.time() < end:
        link.poll()
        time.sleep(0.01)
    link.poll()


def tap():
    return [k for k in link.plugins if k[0] == "tap.fake"]


end = time.time() + 0.8                              # no frames at all: a module whose screen isn't showing
while time.time() < end:
    link.poll()
    time.sleep(0.01)
keys = tap()
check(len(keys) == 1, "the wrapped module is heard without any frames (screen not showing)")
key = keys[0] if keys else ("tap.fake", 0)
blob = link.blob(*key)
check(blob is not None and base64.b64decode(blob) == b"fresh", "its state arrives: 'fresh'")

cmd("turn")
cmd("turn")
end = time.time() + 0.8
while time.time() < end:
    link.poll()
    time.sleep(0.01)
check(base64.b64decode(link.blob(*key) or "") == b"freshbb", "two encoder turns: state sent again")
snap = [e for e in link.snapshot() if e["plugin"] == "tap.fake"]

cmd("turn")
frames(40)
check(base64.b64decode(link.blob(*key) or "") == b"freshbbb", "a third turn")

# the wrapper only answers to an address it heard from: a query makes it learn ours, like the Pi's replies
link.plugins[key]["net_seen"] = time.monotonic()
how = link.put_blob(key[0], key[1], snap[0]["blob"])
check(how == "network", "recall sent")
frames(30)
cmd("state")
frames(5)
check(base64.b64decode(link.blob(*key) or "") == b"freshbb", "recall applied and reported back")

big = os.urandom(5000)
link.put_blob(key[0], key[1], base64.b64encode(big).decode())
frames(30)
check(base64.b64decode(link.blob(*key) or "") == big, "a 5000-byte state goes both ways in chunks")

cmd("save")
cmd("turn")
cmd("load")
cmd("loadraw")
cmd("quit")
out = host.communicate(timeout=5)[0]
print(out.strip().replace("\n", " | "))
check("desc fake uid 42" in out, "the SSP sees the real module's descriptor")
check("head STAP" in out, "presets get the wrapper header")
check("state freshbb" in out, "the module's state after recall, seen by the host")
check("bye" in out, "clean shutdown")
log = open("/tmp/statetap-fake.log").read() if os.path.exists("/tmp/statetap-fake.log") else ""
check("unwrapped preset" in log and "host setState: id" in log, "old presets and wrapped presets both load")
print(f"\n{'ALL PASSED' if not fails else f'{fails} FAILED'}")
sys.exit(1 if fails else 0)
