# metricsd against stand-ins for /bin/omcicli, under qemu-user: what one
# scrape reports for each way omcicli can answer `dump srvflow`. The
# stand-in is a host shell script (qemu-user hands execve to the host),
# written for this run and removed after it, so this runs only where no
# real omcicli is installed: inside the toolchain image.
#
# Run by `make omcicli-test`, inside the toolchain image.
import os
import signal
import socket
import subprocess
import sys
import time

PORT = 19101
BIN = sys.argv[1]
NOCLOCK = sys.argv[2] if len(sys.argv) > 2 else None
STUB = "/bin/omcicli"
STUB_DIAG = "/bin/diag"

for f in (STUB, STUB_DIAG):
    if os.path.exists(f):
        print("FAIL  %s exists; run this in the toolchain image (make omcicli-test)" % f)
        sys.exit(1)

vendor = "".join("SERVID %d: Used: %d, (DIR=0, USFID=0, DSFID=0, SERVID=0, UNIMASK=0)\n"
                 % (i, i == 200) for i in range(256))
odi_two = ("SERVID 0: Used: 1, (DIR=1, USFID=0, DSFID=1, SERVID=0, UNIMASK=1)\n"
           "    rule_gen 1  stagMode 0  ctagMode 1  tag_count 1  out_tag (pri 0, vid 7)\n"
           "SERVID 3: Used: 1, (DIR=1, USFID=2, DSFID=3, SERVID=3, UNIMASK=1)\n"
           "    rule_gen 1  stagMode 0  ctagMode 1  tag_count 1  out_tag (pri 0, vid 8)\n"
           "2 services\n")

half = vendor.index("SERVID 128:")
# The vendor dump with a row in use on each side of row 128, where the
# pause below falls: only a run that reads past the pause counts both.
vendor2 = "".join("SERVID %d: Used: %d, (DIR=0, USFID=0, DSFID=0, SERVID=0, UNIMASK=0)\n"
                  % (i, i in (50, 200)) for i in range(256))
# A child that never stops and never falls quiet: a row every 50 ms.
TRICKLE = ("while :; do echo 'SERVID 0: Used: 0, (DIR=0, USFID=0, DSFID=0, SERVID=0, UNIMASK=0)'; "
           "sleep 0.05; done")

# (what, the shell for `dump srvflow`, gpon_omci_up, gpon_omci_services)
# None means the line is absent. A run that has to wait out the 2 s bound
# is also checked to have waited it out (SLOW, at least 1.8 s), not ended
# early.
CASES = [
    ("the vendor dump, 18 KB, with the only row in use at 200",
     "cat <<'X'\n" + vendor + "X\n", "1", "1"),
    ("odi-oss omcid with two services", "cat <<'X'\n" + odi_two + "X\n", "1", "2"),
    ("omcid not started: omcicli's own error",
     "echo '% no command queue at key 0x800 -- is omci_app running? (-2)'; exit 1", "0", None),
    ("an omcicli that prints nothing", "exit 0", None, None),
    ("no answer within the bound", "exec sleep 10", "0", None),
    ("an answer, then the output closed and no exit",
     "cat <<'X'\n" + odi_two + "X\nexec >&- 2>&-\nexec sleep 10", "0", None),
    ("a row, then omcicli says the dump may be incomplete",
     "printf 'SERVID 0: Used: 0, (DIR=0, USFID=0, DSFID=0, SERVID=0, UNIMASK=0)\\n"
     "%% the daemon did not answer; the dump may be incomplete\\n'; exit 1", "0", None),
]

# The same from a build without a clock: the 2 s are then a budget of
# 100 ms waits. A wait that ended quiet killed omcicli, so an answer with a
# pause in it came out as down.
NOCLOCK_CASES = [
    ("no clock: an answer after half a second of quiet",
     "sleep 0.5\ncat <<'X'\n" + odi_two + "X\n", "1", "2"),
    ("no clock: the vendor dump with a pause in the middle",
     "cat <<'X'\n" + vendor2[:half] + "X\nsleep 0.3\ncat <<'X'\n" + vendor2[half:] + "X\n",
     "1", "2"),
    ("no clock: no answer within the bound", "exec sleep 10", "0", None),
]


SLOW = ("no answer within the bound", "an answer, then the output closed and no exit",
        "no clock: no answer within the bound")


def timed_ok(what, took):
    return took < 6 and (what not in SLOW or took >= 1.8)


def scrape():
    c = socket.create_connection(("127.0.0.1", PORT), timeout=30)
    c.sendall(b"GET /metrics HTTP/1.0\r\n\r\n")
    data = b""
    while True:
        chunk = c.recv(65536)
        if not chunk:
            break
        data += chunk
    c.close()
    return data.split(b"\r\n\r\n", 1)[-1].decode()


def start(sigchld_ignored=False, binary=BIN):
    # A launcher that ignores SIGCHLD makes the kernel reap metricsd's
    # children on its own: waitpid() then answers ECHILD for a child that
    # has exited.
    pre = (lambda: signal.signal(signal.SIGCHLD, signal.SIG_IGN)) if sigchld_ignored else None
    p = subprocess.Popen(["qemu-mips-static", binary, str(PORT)], preexec_fn=pre,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(100):
        try:
            socket.create_connection(("127.0.0.1", PORT), timeout=1).close()
            break
        except OSError:
            time.sleep(0.1)
    else:
        print("FAIL  metricsd did not listen")
        p.kill()
        p.wait()
        sys.exit(1)
    time.sleep(1)   # let the readiness probe connection be served first
    return p


def stub(srvflow, other="exit 0"):
    # other: what any command but `dump srvflow` does (`provision`, `mib get`).
    with open(STUB, "w") as f:
        f.write('#!/bin/sh\n[ "$1 $2" = "dump srvflow" ] || { ' + other + '; }\n' + srvflow + "\n")
    os.chmod(STUB, 0o755)


def sample(body, name):
    for line in body.splitlines():
        if line.startswith(name + " "):
            return line.split(" ", 1)[1]
    return None


d = None
fail = 0
try:
    d = start()
    for what, srvflow, up, services in CASES:
        stub(srvflow)
        t0 = time.monotonic()
        body = scrape()
        took = time.monotonic() - t0
        got = (sample(body, "gpon_omci_up"), sample(body, "gpon_omci_services"))
        # The bound is 2 s for omcicli; qemu and the rest of the scrape add
        # some, a wait for the child's exit would add 8 more.
        if got == (up, services) and timed_ok(what, took):
            print("ok    %s: up %s, services %s (%.1f s)" % (what, up, services, took))
        else:
            print("FAIL  %s: got up %s, services %s after %.1f s; want %s, %s"
                  % (what, got[0], got[1], took, up, services))
            fail = 1

    # A child that keeps writing is cut off at the 2 s of the clock. The
    # build without one charges every wake a full 100 ms slice, and a row
    # every 50 ms ends its budget in about 1 s: the check below that it
    # has no clock.
    stub(TRICKLE)
    t0 = time.monotonic()
    body = scrape()
    took = time.monotonic() - t0
    if sample(body, "gpon_omci_up") == "0" and 1.8 <= took < 6:
        print("ok    a child that keeps writing is cut off at the bound (%.1f s)" % took)
    else:
        print("FAIL  a child that keeps writing: up %s after %.1f s; want 0 after 2 s"
              % (sample(body, "gpon_omci_up"), took))
        fail = 1

    # A child that closes its output and then hangs, behind the run_to_buf
    # path (`provision`, which runs once srvflow answered) and the
    # run_script_to_buf path (diag): the read ends at the EOF, and the wait
    # for the exit had no bound, so the scrape never came back. Each is
    # bounded by its own timeout now (2 s, 3 s) and the scrape still serves.
    for what, other, diag in (
            ("run_to_buf: provision closes its output, then hangs",
             "exec >&- 2>&-; exec sleep 10", None),
            ("run_script_to_buf: diag closes its output, then hangs",
             "exit 0", "cat >/dev/null; exec >&- 2>&-; exec sleep 10")):
        stub("cat <<'X'\n" + odi_two + "X\n", other)
        if diag:
            with open(STUB_DIAG, "w") as f:
                f.write("#!/bin/sh\n" + diag + "\n")
            os.chmod(STUB_DIAG, 0o755)
        t0 = time.monotonic()
        body = scrape()
        took = time.monotonic() - t0
        if os.path.exists(STUB_DIAG):
            os.remove(STUB_DIAG)
        if sample(body, "gpon_omci_up") == "1" and 1.8 <= took < 8:
            print("ok    %s (%.1f s)" % (what, took))
        else:
            print("FAIL  %s: up %s after %.1f s; want 1 after 2 to 3 s"
                  % (what, sample(body, "gpon_omci_up"), took))
            fail = 1

    # The same answer from a metricsd whose children the kernel reaps: it
    # has exited, and the answer stands. It was taken for a child that would
    # not exit, waited out to the bound and reported as down.
    d.kill()
    d.wait()
    d = start(sigchld_ignored=True)
    stub("cat <<'X'\n" + odi_two + "X\n")
    t0 = time.monotonic()
    body = scrape()
    took = time.monotonic() - t0
    got = (sample(body, "gpon_omci_up"), sample(body, "gpon_omci_services"))
    if got == ("1", "2") and took < 1.5:
        print("ok    with SIGCHLD ignored by the launcher: up 1, services 2 (%.1f s)" % took)
    else:
        print("FAIL  with SIGCHLD ignored by the launcher: got up %s, services %s after %.1f s; want 1, 2"
              % (got[0], got[1], took))
        fail = 1

    if NOCLOCK:
        d.kill()
        d.wait()
        d = start(binary=NOCLOCK)
        for what, srvflow, up, services in NOCLOCK_CASES:
            stub(srvflow)
            t0 = time.monotonic()
            body = scrape()
            took = time.monotonic() - t0
            got = (sample(body, "gpon_omci_up"), sample(body, "gpon_omci_services"))
            if got == (up, services) and timed_ok(what, took):
                print("ok    %s: up %s, services %s (%.1f s)" % (what, up, services, took))
            else:
                print("FAIL  %s: got up %s, services %s after %.1f s; want %s, %s"
                      % (what, got[0], got[1], took, up, services))
                fail = 1
        stub(TRICKLE)
        t0 = time.monotonic()
        body = scrape()
        took = time.monotonic() - t0
        if sample(body, "gpon_omci_up") == "0" and took < 1.6:
            print("ok    no clock: a child that keeps writing ends the budget early, so this build has none (%.1f s)" % took)
        else:
            print("FAIL  no clock: a child that keeps writing: up %s after %.1f s; want 0 well before 2 s"
                  % (sample(body, "gpon_omci_up"), took))
            fail = 1
finally:
    if d:
        d.kill()
        d.wait()
    for f in (STUB, STUB_DIAG):
        if os.path.exists(f):
            os.remove(f)
sys.exit(fail)
