# Changelog

## Unreleased

- `prometheus/alerts.yml`: four new rules. `OdiServiceCrashLoop` (a daemon
  degraded, or restarted 6 or more times in an hour), `OdiSocTemperatureHigh`
  (the SoC die above 90 C), `OdiUpstreamDrops` (frames from the router dropped
  at port 0, what a slow upload looks like) and `OdiBipErrors` (downstream bit
  errors with FEC off). docs/ALERTS.md has what two healthy sticks measured
  over 7 days for the last three, and the queries to take the same numbers.
- `grafana/gpon-stats.json`: panels for the SoC die temperature, CPU use and
  service restarts.

## v1.14.0 (2026-12-29)

- `prometheus/alerts.yml`: `OdiOnuDroppedRepeatedly`, the ONU went from O5 back
  to O2 at least 3 times in an hour. An odi-oss kernel with
  AndreZiviani/odi-oss#709 leaves an O5 the OLT stopped granting after 30 s, so
  `OdiOnuNoUpstreamGrants`, which wants 5 minutes of it, fires late there or
  not at all.

- ci: the release notes are the CHANGELOG section of the tag again. The headings
  carry the date, which the release job did not expect, so it published its
  generic text instead.

- ci: the release job uses softprops/action-gh-release 3.1.0 (was 3.0.6,
  #55).

## v1.13.1 (2026-12-25)

- Fix: `gpon_host_autoneg{state="running"}` was 1 with
  `HOST_SERDES=2500basex`, where the auto-negotiation is off. It came from the
  state file of `host-autoneg.sh`, which describes Fiber 1G only; it is now
  the bit the kernel holds (`odi_switch.host_autoneg`), and the file decides
  only when that cannot be read.
- ci: the release job uses softprops/action-gh-release 3.0.6 (was 3.0.5,
  #51).

## v1.13.0 (2026-12-12)

- ci: the release job uses softprops/action-gh-release 3.0.5 (was 3.0.4,
  #47).
- Docs: AGENTS.md, DESIGN.md, METRICS.md and the comment on the bounded wait
  in `src/syscall.h` describe the bounds as they are after the fix below (one
  deadline over each whole run, a late child reaped at a later scrape) instead
  of the silence bound the consistency pass had documented, and
  `make reap-test` is in the target lists of AGENTS.md and BUILDING.md.
- Fix: a child that `kill_and_reap()` gave up on after about a second (still
  alive after the SIGKILL, stuck in a driver) was left a zombie when it did
  exit, because metricsd does not ignore SIGCHLD and nothing waited for it;
  each such scrape could leave another. Those pids are now kept (16 at most,
  in a free slot, so a pid still stuck is not overwritten by later ones that
  were reaped) and waited for with a non-blocking `waitpid` at the start of
  every scrape,
  for those pids only, so no other child can lose its status to the sweep.
  The comments that said the kernel reaps them, and that `run_to_buf` waits
  for the exit without a bound, are corrected, as are three more: the one on
  `drain_bounded()` that said a child blocked on a full pipe gets its SIGPIPE
  (metricsd ignores SIGPIPE and the child inherits that), the one in
  `run_to_feed()` with a broken sentence about ECHILD, and the bounds comment
  in `src/metrics_body.h` that said both bounds go through `drain_bounded()`
  (the `omcicli dump srvflow` one goes through `run_to_feed()`). `test/test_omcicli.py` also
  refuses to run where `/bin/diag` exists, as it already did for
  `/bin/omcicli`, so it cannot delete a real one. New `make reap-test` checks
  the sweep: an exited pid is reaped, a running one and an unlisted one are
  left alone.
- Fix: every child metricsd runs (diag, omcicli, md5sum) is now bounded for
  its whole life, not only while it is silent. The wait for the exit after the
  child closed its output had no bound, so a child that closed stdout and then
  hung held the single-threaded server, and the scrape, forever; a child that
  kept writing was never cut off either. Reads and the wait for the exit now
  share one deadline (2 s for omcicli and md5sum, 3 s for diag), past which
  the child is killed and the answer is reported as no answer, as before. The
  reap after the kill is bounded too. `make omcicli-test` has a case for each
  of the two helpers, with a child that closes its output and sleeps.

- Comment in `src/metricsd.c` on `argv[0]` still explained the `path` label of
  `gpon_exporter_build_info` by an `/etc/config` override, which the other
  texts of this pass already dropped (odi-oss has none).

- Docs: DESIGN.md and AGENTS.md said every value is passed through as the text
  `diag` printed. The two octet counters are parsed to 64-bit integers,
  `gpon_memory_bytes` multiplies kB, and the link, SoC temperature and CPU
  values move a decimal point: integer work, no float. The layout lists said
  `src/start.S` is `_start` and a syscall stub (it holds the stack protector
  runtime too) and `src/syscall.h` does file reads and fork/exec (it also does
  directory reads, `stat`, clocks and timeouts).

- Docs: two more statements of docs/METRICS.md came apart from odi-oss. The
  GPON link totals do not start "one second after the boot `gponact`": the
  first sample, which only clears the block, is taken in the `gponact` itself
  (odi-oss `docs/KERNEL.md`, "The GPON link counters"). `gpon_load*` is pinned
  at 2.00 on the stock firmware only; odi-oss idles near 0 (the comment of
  `src/cpu_stat.h` says so too).

- Comments that said what the code does not do. The header of the bounds in
  `src/metrics_body.h` said every child goes through `drain_bounded()` and has
  the same bound, `src/syscall.h` said diag's output is "a few hundred bytes", and the md5sum comment said the whole
  config partition is hashed (it is three files). The build-identity comment
  explained `path` by an `rc35` override odi-oss does not have, the 15-minute
  reset of port 0's counters was the stock firmware's, and the oversize counter
  was "the same bucket under another name" (it counts what the bucket counts).
  "~90 metric families" of diag were series, `src/meminfo.h` said 64 MB where
  odi-oss says 32 MB, and `src/metricsd.c` said a scrape takes a few seconds
  and that the listener is forty lines. A comment that opened `link_row_sample()`
  sat above `link_digits()`, one in `put()` was not a sentence, the 6.9 KB of
  diag output was measured before the three transceiver commands, and three
  citations of odi-oss files did not say whose `docs/SETTINGS.md` or
  `src/omci/respond` they meant.

- Docs: an ISP name and the maintainer's domain are out of the repository: the
  example instance in `grafana/slack.tmpl` is `sfp-isp1.example.com:9100`, and
  the hardware trial of 2026-09-28 (AGENTS.md, two source comments and the
  v1.1.2 entry below) is on ISP1, as odi-oss calls that line.

- Docs: the build and test texts claimed more than the targets and the
  workflow do. `make release` was "exactly what CI runs" (CI also runs
  `make test` and `make rules`, and BUILDING.md and AGENTS.md listed only
  `httpd`, `verify`, `isa` and `sums` as what a push runs), `make all` was said
  to be what CI runs on every push, and nothing said that
  `make silent-client-test` and `make omcicli-test` are not run by CI.
  AGENTS.md lists every Make target, the layout lists name `metrics.txt`,
  `grafana/slack.tmpl`, `test/fixtures/` and `.github/dependabot.yml`, and the
  Makefile comments name every host-tested header and every case of
  `make omcicli-test`. BUILDING.md said tagging is the
  whole release process, with "generated release notes", where the notes are the
  tag's CHANGELOG section after the checklist of AGENTS.md. The Makefile said
  `rc35` prefers `/etc/config/metricsd`, which odi-oss does not do. `/tmp` on
  the stick is RAM, ramfs on the stock firmware, not "tmpfs"
  (`scripts/deploy.sh`, AGENTS.md); `omcicli get tables` wedges only the stock
  OMCI daemon, and the stock `diag` spins on an open stdin where odi-oss `diag`
  waits (odi-oss `docs/HACKING.md`). The README said "binaries" for the one
  binary a release carries and called `make` "build, verify and audit".

- Docs: the alert texts and four dashboard descriptions said what odi-oss does
  not do. `OdiGponAlarm` (alerts.yml, its test, ALERTS.md) said odi-oss reports
  `los`, `lof` and `lom` only; it also reports `sf` and `sd` on a kernel that
  tracks them (AndreZiviani/odi-oss#130). `OdiSafeModeBoot` and
  `OdiSafeModeUnacknowledged` said a safe-mode boot always opens the default
  password and comes only from power cycles, and that the safe mode can clear
  `HOST_AUTONEG` alone: the password is open only after a power cycle, watchdog
  resets and an unmounted config partition cause it too, and `HOST_SERDES` can
  be cleared as well (odi-oss `docs/SETTINGS.md`, "Recovery: the safe mode"). In
  the dashboard, Port Hardware Receive Errors said 64-bit counters (only the
  octet counters are; these are 32-bit), GPON Alarms by type said a 5 m window
  where it uses the rate interval, and the oversize kind went in v1.1.1. The
  header of alerts.yml said every expression joins on job and instance; only
  the `up` ones do.

- Docs: DESIGN.md has a section, "What one request does": the argument and
  the port, the 5 s wait for the request, the one discarded read, the fixed
  answer without a length, the 10 s write and 30 s response limits, the close,
  the order of the scrape with the source and the fork of each part, what is
  kept between scrapes, and the bounds of the children. AGENTS.md no longer
  says odi-oss bakes the exporter in "alongside the stock vendor firmware"
  (odi-oss is open firmware built from source), and the licence note of
  DESIGN.md names the stock images only. Also corrected there: `/tmp` on the
  stock firmware is ramfs through `/var/tmp`, an Anime4000 base has its own
  `rc35`, the frame-size histogram came in v1.1.1, and the oversize counter was
  another register row counting the same frames (odi-oss `odi_switch_mib.c`),
  not the same row. The layout lists gain `metrics.txt`, `grafana/slack.tmpl`,
  `test/fixtures/` and `.github/dependabot.yml`, and say what `src/transceiver.h`
  does now.

- Docs: the metric reference said things the code or odi-oss do not.
  `gpon_alarm` also carries `sf` and `sd` on an odi-oss kernel that tracks them
  (AndreZiviani/odi-oss#130), not `los`, `lof` and `lom` only.
  `gpon_last_reset_reason` can be `wdt_cpu_rx` (the table and the HELP did not
  list it). `gpon_safe_mode` (table and HELP) said the default password is in
  force, where odi-oss opens it only when a power cycle led into the boot. The
  respawn list lacked `igmpd`, and `ntpd` and `igmpd` run only when enabled.
  `gpon_exporter_build_info{path}` is `/bin/metricsd` for the image's copy; the
  `/etc/config/metricsd` override it was explained by is not in odi-oss. The
  15-minute reset of port 0's counters is the stock firmware's `omci_app`: odi-oss
  omcid reads them and keeps the difference. `kind="oversize"` was removed in
  v1.1.1, since v1.1.0 was never published. The table headed "From `/proc`" has
  a `/sys` row and now says so. `metrics.txt` says it is an old hand-edited
  sample, not the current output.

- Comments and one help string said what the code does not do. The header
  of `src/metrics_body.h` named a `metrics.c` CGI transport that does not
  exist, and its table comment said every metric name lives in `diag_secs`
  (only the diag ones do). `src/metricsd.c` named a `-march=mips2` ceiling
  where the build uses `mips1`. `src/syscall.h` kept a comment that said
  `run_to_buf()` writes to a temp file, above the comment that says it uses a
  pipe, and the `sig_ignore()` comment sat above `close_inherited()`.
  `src/gpon_link.h` said a line has "at most four" words where the limit is
  `LINK_WORDS`, 10. The HELP of `gpon_omci_up` named the C macro
  `OMCICLI_TIMEOUT_MS` and pointed at `gpon_omci_services` as "below"; it now
  says 2 s.

- Docs: README, DESIGN, METRICS, BUILDING and AGENTS now say what the code
  does. The binary is about 70 KB, not 8 KB (70,632 bytes in the v1.12.0 release), and a
  scrape is one `diag` fork plus `omcicli` forks, not "~280 ms of diag". The
  build uses `-march=mips1`, not a `mips2` ceiling. `gpon_exporter_build_info`
  is in the METRICS.md reference (an `argv[0]` with a quote, backslash, newline or
  carriage return is reported as `unknown`), "three health gauges" is the exporter's own
  metrics, and METRICS.md no longer says `omcicli` is not used (it reads the
  service table, the provisioning and the OLT-G). DESIGN says that any path
  answers with a full scrape, from every address and without authentication,
  and that the generic counter parser is not called by a scrape now. The
  layout lists in AGENTS.md and DESIGN.md include every source header, test and
  script, and BUILDING.md lists every `make` target. A Makefile comment named
  a `make pull` target that does not exist, and `stick/exporter-up.sh` said to
  start from `/etc/inittab` where DESIGN.md installs it from `rc35`.

## v1.12.0 (2026-11-30)

- Security: SECURITY.md sends reports to odi-oss private vulnerability
  reporting and covers the latest metricsd release and the one pinned by the
  latest odi-oss release. The release workflow pins every action to a commit
  SHA, and Dependabot proposes action updates weekly
  (AndreZiviani/odi-oss#482).
- Build: metricsd is built with the hardening odi-oss gives its own tools:
  `-fstack-protector-strong` with a guard seeded per process from the
  kernel's random bytes (`AT_RANDOM`), stack clash probes, zero-initialised
  locals, wrapping signed overflow, `-Wvla`, and a stack marked
  non-executable in the ELF (the RLX5281 has no execute-inhibit bit, so
  that marking is not enforced). A return through an overwritten guard now
  ends metricsd with SIGABRT (or a plain exit if SIGABRT is blocked) and a
  line on stderr and, where `/dev/kmsg` opens, in the kernel log, instead
  of returning into overwritten data. `scripts/check-hardening.sh` checks
  every build before the strip, and a binary that fails it is deleted. The
  binary grows by 3.3 KB (66,872 to 70,248 bytes with the pinned toolchain) and uses no instruction
  mnemonic it did not use before (odi-oss#482).

- `gpon_memory_bytes{kind="available"}` is `MemAvailable` from
  `/proc/meminfo`, the value the odi-oss watchdog resets the stick on when
  it stays under 2 MB. OdiMemoryLow fires on it under 4 MiB; only on a
  kernel without that line (the stock firmware, which exports no
  `available`) or with an older exporter does it fall back to free plus
  buffers plus cached. Its summary says "memory low" and the value, since
  on that branch the value is an estimate, not what is available. That sum
  counts files in tmpfs as cached, so on odi-oss, where `/var` and `/tmp`
  are tmpfs, it stays well above `MemAvailable` as they fill. The Memory
  panel draws the new series. The parse moved to `src/meminfo.h`, tested on
  the host with and without the `MemAvailable` line (`test/test_meminfo.c`)
  (odi-oss#482).

## v1.11.1 (2026-11-20)

- Build: `make httpd` rebuilds `build/metricsd` after an edit to any
  header in `src/`, and after one is added or removed. Seven headers were
  missing from the Makefile's list, so once the tree was dirty an edit to
  one of them left the binary from before it in place. `make verify`,
  `make deploy` and the other targets that take `BIN` use the binary as
  it is.

- `gpon_omci_up` is 0 when omcicli prints only its own error, not 1. Any
  text from an omcicli that ended in time counted as an answer, so `% no
  command queue at key 0x800` (omcid not started) and `% send failed` (a
  queue nobody reads, full after about 8 minutes of scrapes) both gave
  `gpon_omci_up 1` and `gpon_omci_services 0`: OdiOmciDown never fired or
  cleared by itself, and OdiOmciNoServices sent the operator to check the
  serial number. An answer now has a `SERVID` row with its `Used` value
  (the vendor omci_app) or the count line odi-oss omcid ends with (`0
  services`), whose number is then the count; the reading is
  `src/srvflow.h`, tested by `test/test_srvflow.c`. A text in which
  omcicli says the dump may be incomplete (no answer to its barrier, the
  daemon stopped mid-stream, a reply with an unexpected sequence number)
  is no answer either, rows before that line or not: a count from them
  could miss the row in use. The vendor omcicli says nothing when its dump
  is cut short; METRICS.md says so. The provisioning and OLT-G reads are
  skipped after such an error, as after a timeout. The OdiOmciDown
  description lists what to check instead of saying which of them it is.

- `gpon_omci_services` counts a service in any row of the vendor dump.
  metricsd kept the first 8 KB of `omcicli dump srvflow`, fewer than half
  of the 256 rows the vendor omci_app prints, so a service in a later row
  was not counted and OdiOmciNoServices could fire on a provisioned ONU.
  The dump is now counted as it is read, to its end. With a working clock,
  one 2 s deadline bounds the waits of the whole omcicli run, its exit
  included: an omcicli that closed its output and did not exit held the
  scrape until it did, and is now killed and counted as no answer. A child
  the kernel reaped on its own, under a launcher that ignores SIGCHLD,
  counts as exited. Without a working clock the deadline is a budget of
  100 ms waits, so it still ends, and a wait that ends quiet goes on to
  the next; with a clock such a wait was the rest of the deadline and ends
  the run. `make omcicli-test` runs metricsd against stand-ins for
  `/bin/omcicli`, once more with SIGCHLD ignored, and from a build without
  a clock (`build/metricsd-noclock`, never shipped) against an answer with
  pauses in it. It checks that a silent child holds the scrape for at
  least 1.8 s, and tells the build without a clock by how soon it cuts off
  a child that keeps writing.

- A scrape whose request is longer than 511 bytes, or arrives in two
  segments, no longer ends in "connection reset by peer". metricsd read the
  request once and closed with the rest unread, so Linux sent an RST
  instead of a FIN and dropped what was still queued for the client:
  Prometheus counted a failed scrape, curl exited with 56. Extra headers
  (basic auth, a proxy, a browser with the confd session cookie) were
  enough. metricsd now closes in stages after the response: it sends its
  FIN with `shutdown()`, then reads and drops what the client still sends
  until the client closes or stays silent for 500 ms, for at most 2 s in
  all: a request that has arrived by then is read whole, however long
  (without a working clock, the 2 s are a budget of waits). `make
  silent-client-test` sends requests of 634, 16,034 and 72,034 bytes,
  reads the answer late, and checks that it ends in its last sample.

- `gpon_port_{receive,transmit}_octets_total` take every fall of the
  register for a reset. A fall from a reading of at least 2^31 and below
  2^32 was taken for a 32-bit wrap and counted 2^32 minus that reading too
  much, up to 2^31 bytes: readings of 1000, 3000000000 and 1000 were
  exported as 4294968296, not 3000001000. From a reading more than 2^32
  above the new one the wrap term underflowed, so 6000000000 to 1000 went
  backwards to 4294968296. The stock firmware and every odi-oss release
  print these registers 64 bits wide (`ODI_SW_MIB_WIDE` in odi-oss
  `odi_switch_mib.c` since v1.0.0), and port 0 is cleared at every PM
  boundary, so a reset is what a fall is. METRICS.md, DESIGN.md and the
  source no longer describe a 32-bit wrap, nor say a 64-bit register is
  passed through unchanged: it is until its first reset. Against a driver
  that reports only the low 32 bits of these registers, as an odi-oss
  build before v1.0.0 did on one stick, a wrap between two scrapes that
  shows as a fall now counts as a reset and the total misses 2^32 minus
  the last reading; one that ends above the last reading is not seen at
  all and misses 2^32. The docs say so.

## v1.11.0 (2026-11-16)

- A client that connects and sends nothing no longer holds every scrape
  behind it. The listener is serial, and `serve()` blocked in `read()` until
  that client hung up. It now waits 5 s for the request and closes the
  connection unanswered after that. A client that stops reading the
  response is cut off after one write blocks for 10 s, and one that reads
  only a trickle once the response is not done 30 s after the request. The
  rest of that scrape is skipped, diag and omcicli included. A client that
  hangs up before its request gets no answer. `make silent-client-test` runs
  the accept loop under qemu-user with a silent client in front of a scrape.
- metricsd waits 100 ms after a failed `accept()` before trying again. A
  lasting error (out of file descriptors or memory) leaves the connection
  queued, so `accept()` failed again at once and the loop spun without a
  pause.

## v1.10.0 (2026-11-11)

- `gpon_olt_info{vendor,version,equipment_id}`, 1: what the OLT wrote about
  itself in the OMCI OLT-G entity (class 131), from `omcicli mib get 131`,
  in the vendor dump format (`OltVendorId: 0x48575443`, `Version: 10`); the
  vendor id is decoded from hex up to the first zero byte (`HWTC`), a value
  that is not printable ASCII is given as hex, an empty one is an empty
  label. A change shows an OLT replaced or updated. Absent when the entity
  is, when omcid does not answer, or when the answer is cut off or has lines that
  look injected. The extra `omcicli` run happens once per registration (the
  value is dropped when the ONU state transitions in `/proc/odi_gpon/status`
  change, and read again after an hour), and a failed read is not repeated
  for a minute. `src/olt_info.h`, tested natively. Refs #32.
- The image manifest behind `gpon_image_info` is parsed within the bytes
  read from `/etc/odi-build`. A manifest longer than the 511 bytes read used
  to leave the parser one byte past its buffer on the cut last line; that
  line is now dropped, and a last line without a newline in a shorter file
  is kept. The parser moved to `src/image_info.h` with a host test
  (`test/test_image_info.c`, also run under AddressSanitizer by hand).
- `OdiResetLoop` counts only the rises of `gpon_boot_count` (`changes()` minus
  `resets()`). A power cycle drops the count to 1, which made one power cut from
  a count of 4 or more fire the alert; it is now not counted. `docs/ALERTS.md`
  no longer says the boot after a power cycle is counted, and `alerts_test.yml`
  covers a power cut, a power cut plus two reboots, and a power cut plus three.
- A `Port:` index of 4 to 9 in the switch counter dump is no longer accepted as
  an array index: `port_index()` refuses anything at or above `MIB_MAX_PORTS`,
  so the octet counters fall back to the raw value instead of writing out of
  bounds.
- `gpon_ranging_eqd_bits`, the equalization delay of the last Ranging_Time
  message, from the `ranging_time` line of `/proc/odi_gpon/status`. The OLT
  sets it at each ranging, so its history shows a change in the fibre path or
  at the OLT port. Absent on `ranging_time none`. Refs #32.
- `gpon_pon_id_received_uptime_seconds`, when the last PON-ID message came,
  from the `ms` field of the `pon_id` line (milliseconds since boot, as the
  driver prints them). `gpon_uptime_seconds` less this is its age. The PON
  identifier on that line is still not exported. Refs #32.
- `gpon_counter_sample_ds_superframe` and
  `gpon_counter_sample_fec_active{direction="ds"}`, from the
  `ctr_ds_superframe` and `ctr_fec_now` lines of `/proc/odi_gpon/counters`
  (odi-oss#320): the superframe count and the downstream FEC bit of the
  sample the counter totals are from, so that a share of the downstream
  frames is computed from one sample. `gpon_ds_superframe` and
  `gpon_fec_active` from `status` are unchanged. Refs #32.
- `gpon_cpu_seconds_total{mode}`, CPU time by mode from the first line of
  `/proc/stat`: one small read, no fork. `gpon_load*` is pinned at 2.00 on
  this firmware and says nothing about CPU use. `src/cpu_stat.h`, tested
  natively. Refs #33.
- The counters fixture follows the odi-oss v1.16.0-beta.4 golden, which also
  has `ctr ds_fec_total_cw`; no metric reads it yet, and the test shows it is
  skipped like any counter the table does not know.
- The restart state of the daemons odi-oss respawns, from
  `/var/run/respawn/<name>` (written by its `respawn.sh`), one series per
  daemon with `service="<name>"`: `gpon_service_restarts_total` (counter,
  restarts since boot), `gpon_service_backoff` and `gpon_service_degraded`
  (1 while the daemon is inside its restart backoff or in the crash-loop
  state, counted until its latest start has lived `stable_s` seconds, then 0
  by themselves) and `gpon_service_backoff_seconds` (the wait before the
  latest start). One directory listing and one bounded read per file, no
  fork; names outside `[0-9A-Za-z_]` and malformed values are skipped, and
  the stock firmware and older odi-oss images emit nothing. `src/respawn_state.h`,
  tested natively, with a `getdents64` helper in `src/syscall.h`.
  Refs AndreZiviani/odi-oss#271.

## v1.9.0 (2026-11-10)

- The PON-ID message some OLTs send (G.984.3 Annex C), from the `pon_id`
  line of `/proc/odi_gpon/status` (odi-oss with PON-ID decoding):
  `gpon_olt_launch_power_dbm`, the launch power the OLT reports (absent
  when it does not report one), `gpon_pon_id_odn_class` and
  `gpon_pon_id_reach_extender`. Less `gpon_rx_power_dbm`, the launch power
  estimates the path loss. All three are absent until a PON-ID arrives,
  and on an OLT that sends none. Refs odi-oss#321.

## v1.8.0 (2026-10-28)

- The SoC die temperature limits and alarms, when the odi-oss kernel exports
  them next to `temp1_input`: `gpon_soc_temperature_max_celsius` and
  `gpon_soc_temperature_crit_celsius` (from `temp1_max` and `temp1_crit`) and
  `gpon_soc_temperature_alarm{level="max"|"crit"}` (0 or 1, from
  `temp1_max_alarm` and `temp1_crit_alarm`). Each appears only when its file
  exists and parses; an older image without them emits none of them and
  `gpon_soc_temperature_celsius` is unchanged. One bounded read per file, no
  fork. The limits are odi-oss defaults on an unverified scale, as the HELP
  text says. `src/soc_temp.h`, tested natively. Needs the odi-oss hwmon alarm
  change for the new metrics to appear.

## v1.7.0 (2026-10-21)

- The SoC die temperature: `gpon_soc_temperature_celsius`, read from the
  hwmon device `rtl9602c_soc` that the odi-oss kernel registers (the hwmonN
  index is looked up by name, `hwmon0` to `hwmon7`, one read each; no fork).
  Nothing is emitted when there is no such device (the stock firmware, an
  odi-oss image without the sensor) or its value is not a plain integer. The
  value is the kernel's reading and is not calibrated (scale and offset are
  inferred): good to a few degrees, a trend more than a measurement, and not
  the optics module's temperature, which stays `gpon_temperature_celsius`.
  `src/soc_temp.h`, tested natively (`test/test_soc_temp.c`). Needs the odi-oss
  kernel change that adds the sensor; odi-oss pins this exporter only after it
  is released.
  On a stick running that kernel the scrape reads gpon_soc_temperature_celsius
  61.
## v1.6.0 (2026-10-17)

- The Grafana dashboard title no longer names a stick make ("ODI XPON SoC and
  GPON signal metrics"). No OLT or ONT make is named in this repository.
  Refs odi-oss#114

- The module's own limits and calibration: `gpon_transceiver_limit{measure,
  level,side}` (its alarm and warning limits, in the unit of the reading, to
  draw next to the readings) and `gpon_transceiver_monitoring_info` (A0h byte
  92: diagnostics, internal or external calibration, average or OMA power),
  from the odi-oss diag commands `pon get transceiver limits` and
  `monitoring-type`; nothing when the diag does not have them. Alert
  `OdiTransceiverCalibration`: the conversions of the readings assume internal
  calibration. `gpon_diag_sections_expected` is now 11.

- The module's own alarm flags: `gpon_transceiver_alarm{kind,condition}` (the
  ten SFF-8472 alarm and ten warning flags, against the limits stored in the
  module), `gpon_transceiver_rx_los` and `gpon_transceiver_up` (0 when the I2C
  read of the module failed, which is also why the five optical readings are
  then absent), from `diag pon get transceiver alarm-status`. Nothing is
  emitted when the diag does not know the command. Alerts
  `OdiTransceiverAlarm`, `OdiTransceiverWarning` and `OdiTransceiverUnreadable`,
  with promtool tests. `src/transceiver.h`, tested natively
  (`test/test_transceiver.c`). `gpon_diag_sections_expected` is now 9.

- Text that claimed more than is known, corrected. "A served ONU gets about
  2,000 BWmap allocations a second" (alert, dashboard, docs) is the rate of two
  OLTs; a third grants about 500, so it is now described as the OLT's choice
  and the alert (0 while O5, for 5 minutes) is unchanged. The downstream GEM
  idle and non-idle counts are 32-bit and count the whole downstream (the
  dashboard said 16-bit). `sf` and `sd` are raised by the ONU (they were
  called OLT-side), and only the stock firmware reports them. The optics
  alerts are said to be class B+ defaults, not the limits of the module. The
  bit error rate panel gains a BIP-8 line and says it reads 0 with downstream
  FEC off. Two ISP-specific stick names left the docs.

- Dashboard: the pre-FEC bit error rate estimate is shown with one decimal
  (was ten decimals).

- Dashboard `grafana/gpon-stats.json`: panels for the v1.5.0 metrics. A
  "Host port & safe mode" row on the Overview tab (host link up, safe-mode
  boot, safe-mode record unacknowledged, host port auto-negotiation running
  against the stored setting, and fallback / trial / boot watch as state
  timelines), and per-GEM-port panels at the end of the "GPON link detail"
  tab (bytes/s and frames/s per port, downstream and upstream, upstream GEM
  against Ethernet frames, and the flow count faults). On an image without
  these metrics the panels read n.a. or stay blank, never a healthy 0.
  `docs/ALERTS.md` links `OdiSafeModeBoot`, `OdiSafeModeUnacknowledged` and
  `OdiHostLinkFallback` to their panels (721, 722, 713).

## v1.5.0 (2026-10-15)

- Host port and safe-mode metrics, from the files an odi-oss image with
  `HOST_AUTONEG` and the safe mode keeps (`/var/run/host-autoneg`,
  `/var/run/safe-mode`, `/etc/config/safe-mode`, the `odi_switch.host_link`
  parameter): `gpon_host_autoneg{state="running|setting"}` (1 negotiating,
  0 forced 1000BASE-X), `gpon_host_link_up`, `gpon_host_autoneg_fallback`,
  `gpon_host_autoneg_trial`, `gpon_host_autoneg_watch`, `gpon_safe_mode`
  and `gpon_safe_mode_unacknowledged`. Nothing is emitted without the state
  file (an older image, the stock firmware). Alerts: `OdiSafeModeBoot`
  (critical: the PON is off and the default password in force for that
  boot), `OdiSafeModeUnacknowledged` and `OdiHostLinkFallback`, with
  promtool tests. `src/host_link.h`, tested natively
  (`test/test_host_link.c`).
  The alert texts describe the safe-mode trigger as power cycles cut before
  the stick had been up a minute (about 60 to 110 s after power-on, as
  measured on hardware), not power-ups shorter than a minute.

- `gpon_gem_frames_total{direction,gem_port}`, `gpon_gem_bytes_total` and
  `gpon_gem_eth_frames_total{direction,gem_port,kind="rx|fwd|tx"}`: what each
  GEM port has carried, downstream and upstream, from the new odi-oss
  `/proc/odi_gpon/flows` (the driver samples the clear-on-read per-flow
  registers and keeps 64-bit totals; this side only renders them), and
  `gpon_gem_flow_count_faults_total{kind}` for counts the driver could not
  read in time or read full. A silent GEM port on a multi-service line shows
  where the aggregate counters cannot. The file is optional like the
  others: the stock firmware and an older odi-oss kernel have none, and then
  nothing is emitted and the rest is unchanged. Totals are read as up to 20
  digits (a byte total passes 10 within hours). Test:
  `test/test_gpon_flow.c`, and a scrape with and without the file in
  `test/test_gpon_link.c`. Refs #92.

- BREAKING: the GPON metrics read odi-oss `/proc/odi_gpon/status`,
  `counters` and `ploam` (odi-oss split the old `/proc/odi_gpon` file into
  that directory, same line formats), so this metricsd needs an odi-oss
  kernel with the split, and an odi-oss kernel with the split needs this
  metricsd. A pair that does not match loses the `gpon_provision_tcont*`
  and GPON link metrics, nothing else. Each file is optional: on the stock
  firmware, which has no `/proc/odi_gpon`, nothing changes (no detection;
  a missing file only skips the metrics from it, and every `diag` and
  `omcicli` metric is emitted as before). Test: a scrape with none of the
  files present (`test/test_gpon_link.c`). Refs #92 (groundwork).

## v1.4.1 (2026-10-14)

- GPON link metrics: a total of 11 digits or more (10000000000 and up) was
  dropped from the scrape, so `gpon_us_gem_bytes_total` vanished after a few
  hours of traffic and the idle GEM frame total soon after boot. Values of
  up to 20 digits, the 64-bit range the driver keeps, are now emitted.

## v1.4.0 (2026-10-13)

- `gpon_port_{receive,transmit}_octets_total`: a counter reset is no longer
  read as a 32-bit wrap. The 64-bit extension treated every reading that went
  backwards as one wraparound, so port 0, which `omci_app` clears every 15
  minutes (487034420 then 27505987 was observed), gained a phantom 2^32 -
  last + raw, about 3.8 GB, at each boundary: a spike of roughly 100 Mbit/s in
  `rate()` on the host-side throughput panel of every stock-firmware stick, in
  a counter that looked monotonic and clean. A reading that falls from below
  2^31 cannot have wrapped, so it is now a reset and adds only what it holds.
  A reset from 2^31 or more still looks like a wrap (at most 2^31 + the new
  reading is added, half the old error). `test/test_wrap.c` has the observed
  pair, a reset to zero, the 2^31 edge and a wrap followed by a reset.

- `grafana/slack.tmpl`: a link appears only when its URL is a full http(s)
  URL; a test notification has no rule, and Grafana fills its rule URL with a
  bare `?orgId=1`, which Slack showed as a literal `<|Rule>`.

- `grafana/slack.tmpl`: a Slack notification template for Grafana alerting.
  One line per alert with a severity marker, the stick (or host or job) and
  the summary, the description, and short Rule / Silence / Dashboard links,
  instead of the default dump of every label and annotation; a rule that
  could not be evaluated shows as a warning, never as resolved. Validated
  with Grafana's own template engine. docs/ALERTS.md, "Grafana Cloud and
  Slack", also covers the error state to set after an import (the import
  leaves OK, which resolves a firing alert on any query error) and the
  panel each rule should link for notification images.

- `OdiGponAlarm`: the description no longer says the exporter has no BIP or
  FEC counters; it points at `gpon_ds_fec_codewords_total` and
  `gpon_ds_bip_error_blocks_total` (odi-oss v1.3.0 or later).

- `grafana/gpon-stats.json`: the dashboard now has two tabs. "Overview"
  holds the previous rows plus a compact "GPON link" row, after Optics, for
  the v1.3.0 line counters: stats for upstream grants/s, uncorrectable FEC
  blocks and LOS events over the range, one "Line errors/s" panel (FEC
  corrected and uncorrectable codewords, BIP error blocks), upstream
  grants/s over time, and a "Link events" bar panel (LOS/LOF/LOM and ONU
  state transitions). "GPON link detail" holds the rest: FEC in use,
  ONU-ID, counter sampler health, FEC codewords and the estimated pre-FEC
  bit error rate, BIP errors, BWmap allocations and errors, alarm events
  and seconds, state transitions, PLOAM, REI and timers, downstream GEM
  frames and errors, OMCI frames, upstream bursts, GEM frames and bytes.
- `prometheus/alerts.yml`: `OdiOnuNoUpstreamGrants` (O5 but the OLT grants
  no upstream time, critical) and `OdiFecUncorrectable` (uncorrectable FEC
  codewords, warning), with promtool tests; docs/ALERTS.md no longer says
  the exporter has no BIP or FEC counters.

## v1.3.0 (2026-10-12)

- The GPON link, from odi-oss `/proc/odi_gpon` (src/gpon_link.h): the line
  counters of the GPON MAC as the kernel driver accumulates them (BIP
  errors, FEC corrected bits, bytes and codewords and the uncorrectable
  ones, PLend and BWmap errors, PLOAMd, BWmap allocations for this ONU, GEM
  idle and non-idle frames and GEM errors, downstream Ethernet and OMCI
  frames, upstream bursts, PLOAMu, DBRu, GEM frames and bytes), how often
  and how long LOS, LOF and LOM were raised, time in each ONU state and the
  state transitions, FEC in use per direction, the superframe count, and
  the driver's PLOAM, REI, TO1/TO2 and interrupt counts. Counters are
  `*_total`. A weak fibre shows as FEC corrections and BIP errors climbing,
  and an ONU that says O5 while the OLT no longer grants it as
  `gpon_ds_bwmap_allocations_total` standing still. The counters clear in
  hardware when read, so the exporter never reads them: the driver is
  their one reader. Needs an odi-oss kernel with the counters; on any other
  the families are absent. docs/METRICS.md, "The GPON link".

- Dashboard: the Load averages note says odi-oss idles near 0 (2.00 was the
  stock firmware), and Port Hardware Receive Errors explains that port-3
  undersize is one count per OMCI reply.
- `grafana/gpon-stats.json`: the maintainer's Grafana dashboard (optics, ONU
  state, alarms, port throughput/drops/errors, pause frames, frame sizes,
  OMCI services, memory, uptime, image info), as a Grafana 12
  `dashboard.grafana.app/v2` resource with an `instance` variable. Linked
  from the README.
- README: the "See docs/..." sentence had the provisioning paragraph merged
  into its middle; put back in order.
- docs: repair text merged into the wrong place by union-resolved rebases.
  AGENTS.md listed `src/metrics_body.h` twice in the layout and its `make
  test` paragraph broke off mid-line and left out three of the tested
  headers; docs/METRICS.md ran the OMCI paragraph into the config paragraph
  with no blank line and had the boot-slot section between the health-gauge
  table and the text that explains it; the layout in docs/DESIGN.md read "but
  gpon_provision_*"; the Makefile comment above `test` was cut mid-sentence.

## v1.2.1

- AGENTS.md has a release checklist: every change since the last tag has an
  entry, no merge debris, `Unreleased` moved into the tag section, and the
  published notes checked.
- `OdiPortReceiveErrors` no longer counts `kind="undersize"` on port 3 (the
  CPU port). Every upstream OMCI reply crosses it as a 52-byte frame (the
  48-byte baseline message plus the FCS, unpadded so the OLT receives
  exactly 48 bytes), which the switch counts as undersize and forwards; the
  stock firmware does the same. On a line whose OLT polls, the alert fired
  permanently (about 160 per 15 min on ISP2). CRC, fragment and jabber errors
  on port 3 still count. docs/METRICS.md, "Known caveats", has the evidence;
  `prometheus/alerts_test.yml` covers both cases.

## v1.2.0

- Added `gpon_boot_count` (boots of the image since the last power cycle) and
  `gpon_last_reset_reason{reason,client}` (always 1: why the previous boot
  ended -- `wdt_client` with the client, `wdt_mem`, `wdt_userland`, `reboot`,
  `halt`, `poweroff`, `panic`, `oops`, `power` or `unknown`), from odi-oss's
  `/proc/odi_ramlog_prev`, so an alert can fire on a watchdog reset. One
  bounded read on the first scrape that finds the file, kept for the boot;
  absent on a kernel without it. The parse is in `src/resetinfo.h`, tested on
  the host by `test/test_resetinfo.c` (`make test`).
- Added `gpon_config_info{file,hash}` (always 1) and
  `gpon_config_mtime_seconds{file}` for the three config-store files under
  `/var/config` (`lastgood.xml`, `lastgood_hs.xml`, `odi.conf`), so an alert
  can fire when the provisioning identity (GPON serial, PLOAM password, LOID,
  VLAN) is lost or changes. `hash` is the first 12 hex digits of the file md5;
  no value is ever exported. One `stat64` per file per scrape; `/bin/md5sum`
  is forked only when a file inode, size, mtime or ctime changed, bounded by
  `MD5SUM_TIMEOUT_MS` (2 s). The parse and the staleness test are in
  `src/confighash.h`, tested on the host by `test/test_confighash.c`
  (`make test`); `struct stat64` comes from the toolchain `<asm/stat.h>`
  rather than a hand-copied o32 layout. See docs/METRICS.md for the alert
  expressions.
- New boot-slot metrics from odi-oss `/var/run/odi-slot` (written by its
  `slot-state.sh` at boot; one small tmpfs file, no fork, no parsing of the
  U-Boot environment here): `gpon_boot_slot{slot}`,
  `gpon_committed_slot{copy="primary|fallback",slot}` and
  `gpon_uncommitted` (1 on a trial boot nobody committed). A value the file
  leaves empty omits that series, and no file omits all three. Rendering is
  host-tested (`test/test_slot_state.c`, in `make test`). docs/METRICS.md.
- New alert `OdiUncommittedImage` (warning): `gpon_uncommitted == 1` for 30
  minutes, with a promtool test. docs/ALERTS.md.

- Added Prometheus alerting rules, `prometheus/alerts.yml`, documented in
  docs/ALERTS.md: exporter down or absent, diag and OMCI health, ONU not in
  O5, GPON alarms, O5 with no OMCI services and services dropping, port
  receive errors, rx and tx power against the G.984.2 class B+ limits, rx
  power and laser bias current against the stick own 7-day mean (the
  ageing-laser warning), module temperature and supply voltage, watchdog
  resets and reset loops, low memory, and config-store changes and loss.
  The reset rules need `gpon_last_reset_reason`/`gpon_boot_count` and the
  config rules `gpon_config_info`/`gpon_config_mtime_seconds`; without those
  metrics they never fire. `make rules` runs `promtool check rules` and the
  unit tests in `prometheus/alerts_test.yml` in a digest-pinned
  `prom/prometheus` image; CI runs it on every push and PR.
- Added `gpon_provision_*`: what the OLT provisioned, so an ISP plan change
  (speed tier, VLAN, T-CONT) is visible in Grafana. `gpon_provision_tconts`
  and `gpon_provision_tcont_info{alloc_id}` from `/proc/odi_gpon` (the
  Alloc-IDs the OLT assigned by PLOAM; no fork); from `omcicli provision`,
  one more fork under the same 2 s bound as `dump srvflow`, and skipped when
  that one timed out: `gpon_provision_gem_ports`,
  `gpon_provision_gem_port_info{gem_port,direction}`,
  `gpon_provision_vlan_info{vlan,source}`,
  `gpon_provision_traffic_descriptors`,
  `gpon_provision_traffic_descriptor_{cir,pir}_bytes_per_second{descriptor}`,
  `gpon_provision_mib_entities` and `gpon_provision_mib_data_sync`. Needs an
  odi-oss image with `omcli provision` and the `alloc_ids` line; anything
  older, or the vendor `omci_app`, leaves the families absent. The parsing
  lives in `src/provision.h`, pure text in and out, and `make test` now runs
  it against fixtures and goldens (`test/test_provision.c`).

## v1.1.2

- **Every child metricsd forks is now bounded.** Hardware trial (rc3, ISP1,
  2026-09-28): a stuck omcid (see odi-oss CHANGELOG, the respawn/`vq_ensure()`
  bug) left `run_to_buf()`'s blind `read()` on the `omcicli` child parked
  forever, so the whole exporter -- single-threaded -- stopped accepting new
  connections even though it was otherwise healthy. `run_to_buf()` and
  `run_script_to_buf()` (`src/syscall.h`) now poll the child's pipe with a
  timeout (`OMCICLI_TIMEOUT_MS` 2 s, `DIAG_TIMEOUT_MS` 3 s,
  `src/metrics_body.h`) and SIGKILL + reap the child instead of waiting on it
  past that bound.
- Added `gpon_omci_up`: 0 when `omcicli dump srvflow` timed out against a
  stuck omcid, so the failure shows up as a metric rather than as silence
  (`gpon_omci_services` was previously just omitted). `gpon_diag_up` already
  covered the same case for `/bin/diag` and needed no new metric, only the
  bound.
- CI: a `v*` tag release now uses the matching `## <tag>` section of this
  file as its release body, falling back to the previous auto-generated
  notes when a tag has no section.
- CI: a pull request that changes anything besides docs (`docs/`,
  `README.md`) or CI (`.github/`) must also update this file, unless labeled
  `no-changelog`.
- AGENTS.md: documented the rule above.

## v1.1.1

(v1.1.0 was tagged and pushed but its CI run failed on `make test` writing
into a root-owned `build/` on the Linux runner; fixed and re-tagged as
v1.1.1 rather than force-pushing over the existing v1.1.0 tag. No v1.1.0
release was published.)

**Metric rename — dashboards and alerts using `kind="oversize"` need
updating.**

- Removed `gpon_port_receive_errors_total{kind="oversize"}`. It was never an
  error: `etherStatsRxOversizePkts`/`etherStatsTxOversizePkts` are register
  aliases for the `1519_max` frame-size bucket (verified by two independent
  live counters matching exactly: 38605 == 38605 rx, 52482 == 52482 tx), i.e.
  ordinary VLAN-tagged full-size (1522 B) frames being forwarded normally.
- Added `gpon_port_frames_total{port,direction="rx|tx",size="64|65_127|128_255|256_511|512_1023|1024_1518|1519_max"}`,
  the full frame-size histogram in both directions (replaces the row above).
- `gpon_port_receive_errors_total`'s remaining kinds (`crc_align`, `fragment`,
  `jabber`, `undersize`) are unchanged.
- `gpon_port_receive_octets_total` / `gpon_port_transmit_octets_total` are now
  extended to a monotonic 64-bit total in-process (`src/wrap.h`), guarding
  against a stick whose kernel driver still reports `ifInOctets`/`ifOutOctets`
  as plain 32-bit registers that wrap at 4.29 GB. See docs/DESIGN.md and
  docs/METRICS.md for the design and its one known limitation (more than one
  wrap inside a single scrape interval).
- docs/METRICS.md: documented which metric is throughput, added a PromQL
  Mbit/s example, and called out that `gpon_network_*` only ever sees the
  stick's own management traffic (forwarding happens in switch hardware).
- Added `make test` (host-native, no Docker/qemu-user): a unit test for the
  wraparound extension and a fixture check on the mib_* tables, wired into
  `make all` and CI.

## v1.0.3 and earlier

See git tags `v1.0.0`..`v1.0.3` and their GitHub Releases; this file starts
tracking changes from v1.1.0 on.
