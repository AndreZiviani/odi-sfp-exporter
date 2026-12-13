# Design

Internals, design rationale, and operational detail that does not belong in
the top-level README. See [BUILDING.md](BUILDING.md) for the toolchain and
build targets, and [METRICS.md](METRICS.md) for the metric reference.

## Why it is built this way

Three constraints shape the whole design. Each was established by measurement,
not assumption, and each rules out the obvious approach.

**Go does not run on this hardware.** The RLX5281 core implements SPECIAL2 only
partially: `madd` works, but `mul` and `clz` raise SIGILL. Go's MIPS backend
emits both — 479 `mul` and 65 `clz` in a hello world. TinyGo emits them too and
`-llvm-features=+mips2` does not change its codegen. gccgo produces identical
output at every `-march` because the instructions come from prebuilt libgo and
glibc. The general rule: **the runtime library sets the ISA floor, not the
compiler flag.** The build uses `-march=mips1` (Makefile): MIPS-II is itself
only partly implemented on this core (see "Porting" below), so it is no safer
a ceiling.

**The stock web server cannot run CGI**, so the exporter carries its own
listener. boa 0.93.15 contains the entire CGI/1.1 environment —
`GATEWAY_INTERFACE`, `REQUEST_METHOD`, `SCRIPT_NAME` — and still returns 404 for
anything typed `application/x-httpd-cgi`. Remove that `AddType` and the same
file is served as a static download, so it is present, readable and executable;
the CGI path simply is not wired up. Those strings serve boa's internal
`/boaform/` handlers.

**There is no libc worth linking.** The stick has uClibc 0.9.30.3 from 2009 on
Linux 2.6.30.9. Anything linked against a modern libc would also have to respect
the ISA ceiling. Going freestanding — raw syscalls, no libc at all — removes the
question entirely, and costs a small amount of code.

The result is about 70 KB (70,632 bytes in the v1.12.0 release, hardening included). A
scrape forks `diag` once for every optics, state and port metric, and
`omcicli` for the OMCI service table and what the OLT provisioned; the
`/proc` metrics cost no fork. See "One fork per scrape" in
[METRICS.md](METRICS.md) for the timings.

## Layout

```
src/metricsd.c        the exporter: socket, accept loop, HTTP response
src/metrics_body.h    the scrape: the diag table, the omcicli calls, the /proc/net/dev, load and
                      uptime metrics and their names, and the order; the headers below render the rest
src/resetinfo.h       gpon_boot_count and gpon_last_reset_reason from /proc/odi_ramlog_prev; pure, host-tested
src/meminfo.h         gpon_memory_bytes from /proc/meminfo; pure, host-tested
src/slot_state.h      the boot-slot metrics from odi-oss /var/run/odi-slot; pure, host-tested
src/soc_temp.h        the SoC die temperature from the hwmon device rtl9602c_soc; pure, host-tested
src/host_link.h       the host-port auto-negotiation and safe-mode metrics from odi-oss state files; pure
src/respawn_state.h   gpon_service_* from odi-oss /var/run/respawn/<name>; pure, host-tested
src/cpu_stat.h        gpon_cpu_seconds_total from the first line of /proc/stat; pure, host-tested
src/provision.h       gpon_provision_*: what the OLT provisioned, pure text in and out
src/gpon_link.h       the GPON link counters, alarm and state times from /proc/odi_gpon/; pure
src/gpon_flow.h       the per-GEM-port families from /proc/odi_gpon/flows; pure, host-tested
src/image_info.h      gpon_image_info from /etc/odi-build; pure, host-tested
src/olt_info.h        gpon_olt_info from omcicli mib get 131 (OLT-G); pure, host-tested
src/srvflow.h         gpon_omci_services from omcicli dump srvflow, and whether it was an answer; pure, host-tested
src/transceiver.h     the module alarm flags, limits and monitoring type, and gpon_transceiver_up, from three diag pon get transceiver commands; pure, host-tested
src/wrap.h            octet-counter running total across resets; no MIPS-specific code
src/confighash.h      config-store files, stat comparison, md5sum parse; no MIPS-specific code
src/syscall.h         o32 syscall layer, file and directory reads, stat, clocks, fork/exec with timeouts, decimals
src/start.S           _start, a 6-argument syscall stub for setsockopt, and the stack protector runtime (ssp_seed, __stack_chk_fail)
test/test_transceiver.c host-native test for src/transceiver.h (`make test`)
test/test_wrap.c      host-native unit test for src/wrap.h (`make test`)
test/test_resetinfo.c host-native unit test for src/resetinfo.h (`make test`)
test/test_meminfo.c   host-native unit test for src/meminfo.h (`make test`)
test/test_confighash.c  host-native unit test for src/confighash.h (`make test`)
test/test_slot_state.c host-native unit test for src/slot_state.h (`make test`)
test/test_soc_temp.c  host-native unit test for src/soc_temp.h (`make test`)
test/test_host_link.c host-native unit test for src/host_link.h (`make test`)
test/test_respawn_state.c host-native test for src/respawn_state.h against test/fixtures/respawn, with a golden (`make test`)
test/test_cpu_stat.c  host-native unit test for src/cpu_stat.h (`make test`)
test/test_image_info.c host-native unit test for src/image_info.h (`make test`)
test/test_olt_info.c  host-native test for src/olt_info.h against test/fixtures/olt-g-*, with goldens (`make test`)
test/test_srvflow.c   host-native test for src/srvflow.h: both answer shapes, fed in pieces, and omcicli's own errors (`make test`)
test/test_metrics.sh  fixture check on the mib_* tables in metrics_body.h
test/test_silent_client.py  the accept loop under qemu-user: a silent client, long requests read late (`make silent-client-test`)
test/test_omcicli.py  metricsd under qemu-user against stand-ins for /bin/omcicli (`make omcicli-test`)
test/test_provision.c host-native test for src/provision.h against test/fixtures, with goldens
test/test_gpon_link.c host-native test for src/gpon_link.h against test/fixtures, with a golden; also the scrape with no /proc files
test/test_gpon_flow.c host-native test for src/gpon_flow.h against test/fixtures, with a golden
scripts/check-hardening.sh  checks the hardening flags took effect, before the strip
scripts/verify.sh     asserts ELF32 / big endian / MIPS / static / no INTERP
scripts/toolchain-image.sh  prints (and pulls) the pinned toolchain image
scripts/deploy.sh     push a file to the stick over netcat
stick/exporter-up.sh  on-device start/stop
toolchain.env         the toolchain image (odi-toolchain freestanding), pinned by digest
docs/BUILDING.md      the toolchain image: pulling, building it locally, release targets
docs/DESIGN.md        why it is built this way, implementation notes, install, porting
docs/METRICS.md       full metric reference and caveats
docs/ALERTS.md        the alerting rules: what each alert means, thresholds, dependencies
prometheus/alerts.yml       Prometheus alerting rules on these metrics
prometheus/alerts_test.yml  promtool unit tests for them (`make rules`)
grafana/gpon-stats.json     Grafana dashboard (v2 resource) for these metrics
grafana/slack.tmpl          Grafana notification template for a Slack contact point (docs/ALERTS.md)
metrics.txt           an old hand-edited sample scrape, not the current output (see its header)
test/fixtures/        the /proc and omcicli texts the host tests run against, and their goldens
Makefile               every target; re-enters itself with IN_CONTAINER=1
.github/workflows/release.yml   build + gate on every push, publish on v* tags
.github/dependabot.yml          weekly proposals for updates of the pinned actions
```

## Implementation notes

A few decisions that are not obvious from the code.

**`diag` output is captured through a pipe, not a temp file.** The file version
needed a writable directory, and on a flashed image nothing created it, so every
optical metric silently vanished while the `/proc` ones kept working. Note
`pipe2` rather than `pipe`: on MIPS the raw `pipe(2)` returns the second
descriptor in `$v1` instead of through the pointer. The parent drains before
`waitpid` — the other order deadlocks once a child outgrows the pipe buffer.

**Values are emitted as the literal text `diag` printed**, never parsed to a
number and back. That avoids float formatting — which would pull in a libc, and
soft-float behind it — and cannot introduce a rounding difference between what
the device reports and what is scraped. `/proc/uptime` gets the same treatment.
What is not passed through as text is integer work, never a float: the two
octet counters (below), `gpon_memory_bytes` (kB times 1024), and the
millisecond, millidegree and 1/100 s values of the link, SoC temperature and
CPU metrics, which move a decimal point.

**The counter parser is generic**: any line whose text after the colon is
nothing but digits becomes a series. That rejects banners, separators and the
`RTK.0> command:` prompt without special-casing any of them. It is
`metric_counters()` in `src/metrics_body.h`, which no scrape calls now (the
read-and-clear counters it was written for are not exported; see
[METRICS.md](METRICS.md), "Deliberately not exported").

**`/proc/net/dev` is emitted metric-major**, one pass over the buffer per
metric. The natural interface-major loop scatters each metric family across the
output, which the exposition format forbids.

**Three flag groups are load-bearing** and fail quietly if wrong:
`-EB` (big-endian; `mips-`, never `mipsel-`), `-G0 -fno-pic -mno-abicalls`
(a hand-written `_start` never sets up `$gp`, so any gp-relative or GOT
reference faults), and `-msoft-float` (RLX cores have no FPU).

**Octet counters keep a running total in-process, across register resets.**
`gpon_port_{receive,transmit}_octets_total` come from
`ifInOctets`/`ifOutOctets`, which odi-oss's kernel driver composes from two
consecutive 32-bit registers (`odi_switch_mib.c`, `ODI_SW_MIB_WIDE`), as it
has since its first release; the stock firmware prints them wide too. They do
not wrap, but they are reset: on the stock firmware port 0's at every PM
boundary (the vendor `omci_app`; odi-oss omcid reads them and keeps the
difference instead), and any port by `diag mib reset counter` or a driver
reload. The exporter tracks the last raw
reading and a running total per port (`src/wrap.h`, `extend_octets()`): a
reading that grew adds the difference, and a reading that fell is a reset and
adds what the register holds now. This rides on the diag invocation the
scrape is already paying for, no new fork and no new failure domain, and
passes the raw reading through unchanged until the register's first reset.
From then on the total counts on from where the register fell (6000000000
then 1000 is 6000001000), where the raw value would be the 1000: a counter
either way, so `rate()` over that reset reads the same. Not over a restart of
the exporter: it starts again from the raw reading, which drops the offset it
had added, and Prometheus sees a reset where the register had none.

Up to v1.11.0 a fall from the upper half of 32 bits was taken for a 32-bit
wrap, for an exporter paired with a kernel that reported these as 32-bit
registers, as odi-oss builds before v1.0.0 did (a live read on one stick
showed it). No odi-oss release does, and the guess counted 2^32 minus the
reading it fell from too much, up to 2^31 bytes, at a reset: 1000,
3000000000 and 1000 exported 4294968296, not 3000001000. Against such a
pre-release kernel the exporter now undercounts instead: a 32-bit wrap
that shows as a fall is a reset to it, and the total misses 2^32 minus the
last reading; one that ends above the last reading (100, then 200) is not
seen at all and misses 2^32.

No other MIB counter gets this treatment. Every other family (packets,
drops, errors, pause frames, the frame-size histogram added in v1.1.1) is a
single, genuinely 32-bit register per `odi_switch_mib.c`; wrapping one of
those needs a sustained rate many orders of magnitude higher than a GPON
ONU's ports forward.

**`gpon_port_frames_total` replaces `oversize` as an error kind.**
`etherStatsRxOversizePkts`/`etherStatsTxOversizePkts` counted exactly what the
`1519_max` frame-size bucket counted (two live counters matched in both
directions; `odi_switch_mib.c` reads them from different rows, 15 and 12 of
the receive block and 3 and 20 of the transmit block) — not a distinct error
count. Exporting it as
`gpon_port_receive_errors_total{kind="oversize"}` put ordinary tagged
full-size traffic on error dashboards. v1.1.1 (the first release with the change;
v1.1.0 was tagged but never published) exports the whole
`etherStats*Pkts*Octets` histogram (both directions, all seven RFC 1757
buckets each register names unambiguously) as its own counter family
instead, and drops `oversize` from the errors kind list.

**MIPS diverges from the generic ABI in three families of constants**, all
silent when wrong: `SOCK_STREAM` is 2 and `SOCK_DGRAM` is 1 (swapped),
`SOL_SOCKET` is 65535, and `O_CREAT` is 0x100. The CPU is big-endian, so host
order already is network order — there is no `htons` anywhere.

## What one request does

`metricsd [port]` has one optional argument: a number from 1 to 65535, else
9100 (a missing, empty, non-numeric, zero or larger one included). Nothing is
configured by file or by environment, and there is no other flag. It binds
every address of the stick (`INADDR_ANY`, backlog 8) and serves one client at a
time, in order. A failing `socket`, `bind` or `listen` prints one line to stdout and
exits 1; a failing `accept` is waited out for 100 ms and the loop goes on.
SIGPIPE is ignored, so a client that hangs up mid-response costs that scrape
and not the process.

Each connection (`src/metricsd.c`):

| step | what happens, and its bound |
|---|---|
| request wait | 5 s (`REQUEST_WAIT_MS`) for the client to start sending; one that sends nothing, or hangs up, is closed unanswered |
| request | one `read()` of up to 511 bytes, then discarded: method, path and headers are never looked at, so every request gets the same answer |
| response | `HTTP/1.0 200 OK`, `Content-Type: text/plain; version=0.0.4; charset=utf-8`, `Connection: close`, no `Content-Length`, then the scrape as many small `write()`s. One write may block for 10 s (`SEND_WAIT_S`, the socket send timeout), and the whole response has 30 s from the read (`SEND_DEADLINE_S`) when the kernel has a monotonic clock |
| close | `shutdown(SHUT_WR)`, then what the client still sends is read and dropped until it closes, after 0.5 s of silence (`LINGER_MS`) or 2 s in all (`LINGER_MAX_MS`) |

After a write fails or runs into the 30 s, nothing more is written, the `diag`
and `omcicli` forks still to come are skipped and the connection is closed at
once: a client that stopped reading does not hold the stick for a scrape nobody
reads. (The `md5sum` fork of the config check comes earlier and is not skipped.)

The scrape (`emit_metrics()` in `src/metrics_body.h`) writes, in this order,
and everything that is not a fork is a read of a few hundred bytes to a few
KB, bounded by its buffer:

| metrics | source | fork |
|---|---|---|
| `gpon_exporter_up`, `gpon_exporter_build_info` | the binary: `BUILD_ID`, `argv[0]` | no |
| `gpon_image_info` | `/etc/odi-build` | no |
| boot and committed slot | `/var/run/odi-slot` | no |
| host port and safe mode | `/var/run/host-autoneg`, `/var/run/safe-mode`, `/etc/config/safe-mode`, `/sys/module/odi_switch/parameters/host_link` | no |
| `gpon_service_*` | one `getdents64` of `/var/run/respawn` and one read per file | no |
| uptime, boot count and last reset, load, CPU | `/proc/uptime`, `/proc/odi_ramlog_prev` (the first 255 bytes, until one read succeeds), `/proc/loadavg`, `/proc/stat` | no |
| `gpon_soc_temperature_*` | `/sys/class/hwmon/hwmon0` to `hwmon7`, `name` then `temp1_*` | no |
| memory, network | `/proc/meminfo`, `/proc/net/dev` | no |
| `gpon_config_*` | `stat` of `/var/config/lastgood.xml`, `lastgood_hs.xml`, `odi.conf` | `md5sum` when a stat differs from the one the cached hash was taken under |
| optics, ONU state, alarms, switch ports, `gpon_diag_*` | `/bin/diag`, the 11 commands of `diag_secs` on its stdin and `exit` | one |
| `gpon_omci_up`, `gpon_omci_services` | `/bin/omcicli dump srvflow` | one |
| `gpon_provision_*`, the GPON link and the per-GEM-port families | `/proc/odi_gpon/status`, `counters`, `flows`, `ploam` into one 16 KB buffer; then `/bin/omcicli provision`, only when the `dump srvflow` above answered | one, in that case |
| `gpon_olt_info` | `/proc/odi_gpon/status` and `/proc/uptime`; then `/bin/omcicli mib get 131` when the cache says so (METRICS.md, "The OLT") | at most one |

What survives from one scrape to the next, for the life of the process: the
running totals of the two octet counters (`wrap.h`), the boot count and reset
reason once read, the config-file hashes and their stat stamps, and the OLT-G
answer. Everything else is read again on every request. Nothing is written to
disk: the exporter creates no file.

Every child (`run_to_buf()`, `run_script_to_buf()` and `run_to_feed()` in
`src/syscall.h`) gets stdout and stderr on one pipe, an empty environment and
descriptors 3 to 63 closed. The bounds are `DIAG_TIMEOUT_MS` 3 s,
`OMCICLI_TIMEOUT_MS` 2 s and `MD5SUM_TIMEOUT_MS` 2 s (`src/metrics_body.h`),
and they do not all mean the same:

- `omcicli dump srvflow` has one deadline over its whole run, the reads and the
  wait for its exit.
- `diag`, `omcicli provision`, `omcicli mib get 131` and `md5sum` are bounded
  between two reads of their output: a child that goes quiet for that long is
  killed. A child that keeps writing at shorter intervals is not cut off, and
  one that closes its output and goes on running is waited for with no bound.

Past a bound the child is killed (SIGKILL) and reaped, and what it printed is
dropped. That reads as `gpon_diag_up 0` for `diag`, `gpon_omci_up 0` for
`dump srvflow`, and as the families, or the hash, left out for the others.

## Install

The stick cannot open connections to you, so it listens and your machine
connects.

```sh
make deploy BIN=build/metricsd       IP=192.168.1.1
make deploy BIN=stick/exporter-up.sh IP=192.168.1.1
```

Each prints a `nc -l -p ...` line to run on the stick first, waits for you, then
pushes. Then on the stick:

```sh
sh /tmp/exporter-up.sh 9100
```

and scrape `http://<stick>:9100/metrics`. Any path answers; `/metrics` is
convention. The listener binds every address of the stick and has no
authentication, and **every request, on any path, runs a whole scrape** (see
"What one request does": a fork of `diag` and one or two of `omcicli`, more now
and then). It serves one client at a time, and a client that sends nothing is
closed after 5 s. Keep the port to the network that scrapes it. `sh /tmp/exporter-up.sh stop` stops it — the script only ever kills
a pid it recorded itself, since `killall boa`-style cleanup would take down the
stick's management interface.

Everything lands in RAM, in `/tmp` and `/var/exp`: the rootfs is read-only
squashfs, `/tmp` is a link to `/var/tmp`, and `/var` is ramfs on the stock
firmware (a capped tmpfs on odi-oss). So nothing survives a reboot, which is
what you want while iterating, and a bad binary cannot brick the stick.

### Permanent install

To survive reboots, `metricsd` has to go into the firmware image.
[Anime4000/RTL960x](https://github.com/Anime4000/RTL960x) provides the tooling —
`Tools/emulator/qemu-test.sh`, which unpacks a stock image, drops you into an
emulated shell inside it, and repacks on exit.

Needs `tar`, `squashfs-tools`, `qemu-user-static`, `binwalk`, and root:

```sh
./qemu-test.sh FIRMWARE.tar           # unpack, chroot in, repack on exit
./qemu-test.sh FIRMWARE.tar -d        # unpack only, no repack
./qemu-test.sh FIRMWARE.tar 0         # stamp the build date as the sw version
```

It moves `rootfs` aside, `unsquashfs`es it to `squashfs-root/`, copies
`qemu-mips-static` into the tree and chroots into it, so you get the firmware's
own busybox shell on your workstation.

Place additions in a `custom/` directory beside the script — it mirrors
`squashfs-root/` and is copied over it on exit:

```
custom/
├── bin/metricsd
└── etc/init.d/rc35
```

`rcS` loops `rc0` through `rc63` and runs whichever exist, and the highest
script in the vendor image is `rc34` — so **`rc35` runs last and no stock file
needs patching**. That is a property of the image in front of you: an
Anime4000 base ships its own `rc35`, and a `custom/etc/init.d/rc35` replaces
it, so look at the base first. Guard the line on a flag file under `/etc/config`, which is a
symlink to `/var/config`, the partition that survives reflashing:

```sh
[ -f /etc/config/exporter ] && [ -x /bin/metricsd ] && /bin/metricsd 9100 &
```

Then `touch /etc/config/exporter && reboot` turns it on, and `rm` turns it off,
without rebuilding an image.

**Keep the `&`, and do not let anything in that script block.** `/etc/inittab`
runs `rcS` as `::sysinit:`, and busybox init waits for sysinit to finish before
starting any `respawn:` entry — which is where both telnet (`::respawn:/bin/inetd`)
and the serial login live. A script that hangs there costs you every way back
into the device, and by `rc34` the watchdog is armed, so it becomes a reboot
loop rather than a hang you can interrupt. `rcS` invokes each script as
`sh <file>`, a subshell, so a non-zero exit is harmless — but a stall is not.

Rolling back is cheap: these sticks keep **two firmware partitions** and an
update always writes to the inactive one, so the running firmware is never
overwritten. `nv getenv sw_commit`, then `nv setenv sw_commit`/`sw_active` to
the other value and reboot.

**Licensing, if you are redistributing anything.** The RTL960x repository is
[The Unlicense](https://github.com/Anime4000/RTL960x/blob/main/LICENSE), so the
scripts, documentation and web GUI assets are public domain and free to use.
That does **not** extend to the firmware images or modified rootfs trees in the
same repository: those are derived from proprietary ODI/Realtek firmware, and a
repository licence cannot relicense someone else's binaries. The bundled
`mksquashfs` is GPL squashfs-tools. So: use the tooling freely, build your own
image from a stock one you already have, and do not redistribute images.

### Prometheus

```yaml
scrape_configs:
  - job_name: gpon
    scrape_interval: 30s
    static_configs:
      - targets: ['192.168.1.1:9100']
```

## Porting to another stick

Two things differ between devices, and both fail quietly.

**The instruction set.** `isa-allowlist` (in the toolchain image, from
odi-toolchain) grades a binary against a list
of mnemonics confirmed present on the RLX5281 *by executing them*, and reports
everything else as UNVERIFIED. That list is not transferable: another RTL960x
core may implement more or fewer. Do not assume an ISA level — on this one,
SPECIAL2 and MIPS-II are each implemented in pieces (`madd` and `bltzl` run;
`mul`, `clz`, `teq`, `beql` and `bnel` trap), so neither name means anything as
a unit.

The way to extend the list is to execute one instruction per invocation, so a
SIGILL ends only that test rather than the whole run, and to grow the list only
from what actually ran. A census that lists the instructions you *suspect* are
missing will pass a binary that dies on the one you did not think of.

**The diag command names.** They differ between firmware revisions, and the CLI
grammar uses hyphens where the internal symbol names use underscores
(`alarm-status`, not `alarm_status`):

```sh
strings /bin/diag | grep cparser_cmd_
```

That lists the command tree. Every `diag` command this exporter runs is in the
`diag_secs` table of `src/metrics_body.h`, in one place. The `omcicli` commands
(`dump srvflow`, `provision`, `mib get 131`) and `md5sum` are in the functions
of the same file that run them.

## Licence

GPL-2.0-or-later — see [LICENSE](../LICENSE).

One piece is not original: the inline-asm formulation of `syscall3` in
`src/syscall.h` — loading `$v0` inside the asm block, and the clobber list —
follows [musl](https://musl.libc.org/)'s MIPS `syscall_arch.h`. musl is MIT
licensed, which is compatible with this project's GPL-2.0-or-later; it is
called out here and in the source rather than absorbed silently. Nothing else
derives from another project, and nothing derives from vendor firmware or from
any GPL source.

This covers the exporter only. The **stock firmware images** it can be
installed into are proprietary ODI/Realtek binaries that no licence here
reaches — build your own from a stock image you already have, rather than
redistributing one. The [odi-oss](https://github.com/AndreZiviani/odi-oss)
image is not one of them: it is open firmware built from source, not a repack
of the stock one.

## Acknowledgements

[Anime4000/RTL960x](https://github.com/Anime4000/RTL960x) for the netcat
transfer method and firmware modding documentation, and
[tripleoxygen/realtek-libohwtc](https://github.com/tripleoxygen/realtek-libohwtc)
for demonstrating that a stock toolchain can build working code for these
devices.
