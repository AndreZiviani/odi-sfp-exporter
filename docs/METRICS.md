# Metrics reference

Full metric list, sourcing, and the caveats that matter when alerting on any
of these. See [DESIGN.md](DESIGN.md) for why the exporter is built the way it
is.

## Metrics

From `/bin/diag`, **all in a single fork per scrape**:

| metric | source |
|---|---|
| `gpon_rx_power_dbm` | `diag pon get transceiver rx-power` |
| `gpon_tx_power_dbm` | `diag pon get transceiver tx-power` |
| `gpon_bias_current_ma` | `diag pon get transceiver bias-current` |
| `gpon_temperature_celsius` | `diag pon get transceiver temperature` |
| `gpon_voltage_volts` | `diag pon get transceiver voltage` |
| `gpon_onu_state` | `diag gpon get onu-state` — the N in O(N); 5 is operational |
| `gpon_alarm{alarm="..."}` | `diag gpon get alarm-status` — `los`, `lof`, `lom` and, on an odi-oss kernel that tracks the signal fail and signal degrade bits (AndreZiviani/odi-oss#130), `sf` and `sd`; the stock firmware prints all seven, `tx_too_long` and `tx_mismatch` among them; 1 means asserted |
| `gpon_transceiver_alarm{kind="alarm\|warning",condition="..."}` | `diag pon get transceiver alarm-status` — the module's own flags, see below |
| `gpon_transceiver_rx_los` | same — the module's optical LOS bit (A2h byte 110 bit 1) |
| `gpon_transceiver_up` | same — 1 when the module answered on I2C, 0 when the read failed |
| `gpon_transceiver_limit{measure,level,side}` | `diag pon get transceiver limits` — the module's own limits, see below |
| `gpon_transceiver_monitoring_info{diagnostics,calibration,rx_power_type}` | `diag pon get transceiver monitoring-type` — always 1, see below |
| `gpon_port_{receive,transmit}_octets_total{port="..."}` | `diag mib dump counter port all` — **the throughput metric**, see below |
| `gpon_port_{receive,transmit}_packets_total{port,kind="unicast\|multicast\|broadcast"}` | same |
| `gpon_port_{receive,transmit}_drops_total{port}` | same |
| `gpon_port_receive_errors_total{port,kind="crc_align\|fragment\|jabber\|undersize"}` | same |
| `gpon_port_pause_frames_total{port,direction="receive\|transmit"}` | same |
| `gpon_port_frames_total{port,direction="rx\|tx",size="64\|65_127\|128_255\|256_511\|512_1023\|1024_1518\|1519_max"}` | same — frame-size histogram |

**The module's own flags.** `gpon_transceiver_alarm` is one series per
SFF-8472 flag (A2h bytes 112-113 for `kind="alarm"`, 116-117 for
`kind="warning"`): `condition` is `temperature_high`, `temperature_low`,
`voltage_high`, `voltage_low`, `bias_current_high`, `bias_current_low`,
`tx_power_high`, `tx_power_low`, `rx_power_high` or `rx_power_low`; 1 means
the module itself says so. The limits are the module's own (A2h bytes 0-39),
not the class B+ defaults of the optics alerts: one module read -28.9 dBm as
its Rx-low warning and -30 dBm as its alarm. A line the stick still works
on below the class B+ default is therefore far from the module's own alarm,
and one the module flags can still carry traffic. `gpon_transceiver_up 0`
means the I2C read of the module failed: the five readings above are
absent in that case, which is the only place that says why. Nothing is
emitted when the diag does not know the command (the stock firmware, an
older odi-oss), so absent means "cannot say", not "fine". `src/transceiver.h`,
tested natively (`test/test_transceiver.c`).

`gpon_transceiver_limit{measure,level,side}` is the module's own limit for a
reading (`measure` is `temperature`, `voltage`, `bias_current`, `tx_power` or
`rx_power`; `level` `alarm` or `warning`; `side` `high` or `low`), in the unit
of that reading, from A2h bytes 0-39: draw it next to `gpon_rx_power_dbm`. A
limit the module stores as 0 and that reads `-inf` in dBm is skipped.
`gpon_transceiver_monitoring_info{diagnostics,calibration,rx_power_type}` is
A0h byte 92: the conversions of the five readings assume `calibration="internal"`,
and `OdiTransceiverCalibration` says when a module claims otherwise. Both need
an odi-oss diag with `pon get transceiver limits` and `monitoring-type`.

**`port="2"` is the PON side and `port="0"` the host SerDes side.** These are
the only counters that show whether the stick is actually *forwarding*, so they
are the ones to alert on. Established by correlating deltas over one window on
each of two lines independently, rather than assumed from the port numbers: on
one line, `p2` received 13220591 octets while `p0` transmitted 13203165, and
`p0` received 12626164 while `p2` transmitted 12653844; on the other, 9204264 /
9184671 and 880819 / 898523. The mirror is the switch forwarding between the
two.

These are the same counters the vendor web UI shows (boa's `ponGetStatus`,
which prints them with `%llu`). Reading is **non-destructive** —
`diag mib get count-mode` reports `normal free run`, resetting is a separate
explicit `diag mib reset counter ...` — so a scrape takes nothing away from the
web UI or from a manual `diag`. Both properties are why these can be exported
as real `counter`s.

### Throughput and the octet counters' width

`gpon_port_receive_octets_total` / `gpon_port_transmit_octets_total` are **the
throughput metric** — `port="2"` is the fibre/PON side, `port="0"` the host
side. Mbit/s over a 5-minute window:

```promql
rate(gpon_port_receive_octets_total{port="2"}[5m]) * 8 / 1e6
```

`ifInOctets`/`ifOutOctets` are 64-bit: two consecutive 32-bit registers in
odi-oss's own kernel driver (`odi_switch_mib.c`, `ODI_SW_MIB_WIDE`), since its
first release, and the stock firmware prints them wide too. One read of
`ifInOctets` came back 5057428519, past 2^32. They do not wrap, but they are
reset (below), so the exporter tracks the last raw reading per port and keeps
a running total that counts on from where the register fell (`src/wrap.h`;
see docs/DESIGN.md). The total is the raw reading until the register's first
reset (on the stock firmware, port 0's at the first PM boundary, every 15 minutes) and only grows
from then on, so it is no longer the raw value. Every fall is a reset,
whatever it fell from: none is taken for a 32-bit wrap. Every other MIB
counter here (packets, drops, errors, pause frames, the frame-size histogram)
is a single 32-bit register with no such total, because wrapping one of those
needs a sustained rate many orders of magnitude higher than this hardware
forwards.

**On the stock firmware, port 0's counters are reset every 15 minutes; port 2's
are not.** Nothing in this exporter does it — the vendor `omci_app` does, at
each OMCI performance-monitoring interval boundary. Caught by sampling
`ifOutOctets` against ME24's `IntEndTime` once a minute, on the stock firmware
(before odi-oss existed); both flip in the same 60 s window:

```
T=11727.56  p0out=487034420  IntEndTime=12
T=11787.66  p0out= 27505987  IntEndTime=13
```

ME24 `EthPmHistoryData` has an instance and monitors the **UNI**, which is port
0. ME321/322 — the PON-side Ethernet frame PM MEs — have no instances on
either line tested, which is exactly why port 2 is spared: over 30 consecutive
reads across 5 minutes, and every read taken since, it only ever grew.

odi-oss's omcid does not work that way as far as its sources show: it reads
the port 0 counters once a second while a PM entity exists and keeps the
difference (odi-oss `docs/TOOLS.md`, "Performance monitoring history data"),
and nothing in odi-oss `src/omci/respond` clears a switch counter. That is read from
the code, not measured on a stick. A fall of an octet counter can still come
from `diag mib reset counter` or a driver reload, which is what the running
total below is for.

This does not change the metric type. `counter` is right precisely because
Prometheus detects a counter reset and handles it; the cost is one interval's
`rate()` every 15 minutes, on the host-side port, on the stock firmware. The exporter's running total
(above) adds only what the register holds after the reset, so it does not
jump at each boundary. Up to v1.11.0 any fall from a reading of 2^31 or more
was taken for a 32-bit wrap. From below 2^32 it counted 2^32 minus that
reading too much, up to 2^31 bytes: readings of 1000, 3000000000 and 1000
exported 4294968296, not 3000001000. From more than 2^32 above the new reading
the total went backwards. Against a driver that reports only the low 32 bits
of these registers, as an odi-oss build before v1.0.0 did on one stick, a wrap
between two scrapes that shows as a fall is now a reset, and the total misses
2^32 minus the last reading at each one; a wrap that ends above the last
reading (100, then 200) is not seen at all and misses 2^32.
**Port 2 — the PON side, the
one that answers "is it forwarding" — is unaffected.** Reading remains
non-destructive either way; the resets come from PM collection, not from
scraping.

The device prints 46 counters per port. Only those with an unambiguous unit are
exported; most of the rest are half-duplex collision counters that mean
nothing on a SerDes or a PON. Run the command by hand to see them all.

From `/proc` and `/sys`, which cost no fork at all:

| metric | source |
|---|---|
| `gpon_uptime_seconds` | `/proc/uptime` |
| `gpon_boot_count` | `/proc/odi_ramlog_prev` — boots of this image since the last power cycle, this one included |
| `gpon_last_reset_reason{reason="...",client="..."}` | `/proc/odi_ramlog_prev` — always 1; why the previous boot ended, see below |
| `gpon_load{1,5,15}` | `/proc/loadavg` |
| `gpon_cpu_seconds_total{mode="user\|nice\|system\|idle\|iowait\|irq\|softirq\|steal"}` | the first line of `/proc/stat`: CPU time since boot by mode (counter). The kernel prints ticks of 1/100 s (`USER_HZ`, fixed at 100 on MIPS), rendered as seconds; a kernel that prints fewer columns gets fewer modes. `rate()` of a mode is the share of the time spent in it, so `1 - rate(gpon_cpu_seconds_total{mode="idle"}[5m])` is how busy the CPU is, which `gpon_load*` cannot say (below) |
| `gpon_soc_temperature_celsius` | `/sys/class/hwmon/hwmonN/temp1_input`, the hwmon device named `rtl9602c_soc` (odi-oss kernels that have it; nothing on the stock firmware or an older image) — the SoC die temperature, see below |
| `gpon_soc_temperature_max_celsius`, `gpon_soc_temperature_crit_celsius` | `temp1_max` and `temp1_crit` in the same hwmon directory (odi-oss defaults 95 and 110 C, on the same unverified scale); absent on an image without them |
| `gpon_soc_temperature_alarm{level="max\|crit"}` | `temp1_max_alarm` and `temp1_crit_alarm` in the same directory, 0 or 1; each series only when its file exists and parses |
| `gpon_memory_bytes{kind="total\|free\|available\|buffers\|cached"}` | `/proc/meminfo`; `available` is `MemAvailable`, the value the odi-oss watchdog resets on (under 2 MB), and is absent on a kernel without that line (the stock firmware) |
| `gpon_network_{receive,transmit}_{bytes,packets,errs,drop}_total{device="..."}` | `/proc/net/dev` |

**The SoC die temperature is not calibrated.** `gpon_soc_temperature_celsius`
is the odi-oss kernel's reading of the SoC thermal sensor, passed on as
printed (millidegrees, shown in degrees with three decimals). The sensor's
scale and offset are inferred, not calibrated: on one stick it read 62 C
while the optics module read 46 C, and the stock firmware reads 63 to 65 C in
the same state. Read it as a die temperature good to a few degrees, a trend
(warm-up, a cage that runs hot) more than a measurement, and do not alert on a
tight absolute threshold. It is a different quantity from
`gpon_temperature_celsius`, which is the optics module's own. The exporter
looks for the device by name among `hwmon0` to `hwmon7`, one read each, and
emits nothing when none is called `rtl9602c_soc`.

From the config partition, `/var/config` (jffs2, shared by both firmware
slots, never written by a reflash), one `stat` per file per scrape and a fork
of `/bin/md5sum` only when a file changed:

| metric | source |
|---|---|
| `gpon_config_info{file,hash}` | always 1; `hash` is the first 12 hex digits of `md5sum /var/config/<file>` |
| `gpon_config_mtime_seconds{file}` | `stat` of the same file: its mtime, by the stick clock when it was written |

`file` is one of `lastgood.xml` (the service settings: VLAN, LOID, PLOAM
password), `lastgood_hs.xml` (the hardware identity: GPON serial, MAC) and
`odi.conf` (the odi-oss only keys, for example `SYSLOG_SERVER` and `NTP_SERVER`;
absent until one is set). These are the provisioning identity: losing or silently
changing one is an outage, and they survive everything except an explicit
write or an erase of the partition. **Only a hash is exported**, never a
value: the files hold the PLOAM and LOID passwords. Check a label by hand on
the stick with `md5sum /var/config/lastgood.xml | cut -c1-12`.

Alert on the **hash**, not the mtime. A config change shows up as a new
`gpon_config_info` series for the same `file`, so two series for one file
inside a window is a change:

```promql
count by (instance, file) (last_over_time(gpon_config_info[30m])) > 1
```

and a missing file as its mtime series going away while the exporter still
answers (`gpon_config_mtime_seconds` comes from `stat` alone, so a failed
`md5sum` does not look like a missing file):

```promql
gpon_exporter_up unless on (instance) gpon_config_mtime_seconds{file="lastgood_hs.xml"}
```

The mtime is by the stick clock, which starts at 1970 on every boot until NTP
sets it (`NTP_SERVER`, odi-oss) -- so a write before NTP synced carries a
1970 date. It says when, the hash says whether.

The hash is cached against each file's inode, size, mtime and ctime, so
`md5sum` runs once per boot and again only after a write. jffs2 keeps whole
seconds; a write that kept all four the same would be missed until the next
one that does not. `md5sum` is killed after `MD5SUM_TIMEOUT_MS` (2 s) without output; on a
timeout or failure the hash is left out, the mtime is still exported, and the
next scrape tries again.

From omcid, the odi-oss OMCI daemon, through `/bin/omcicli` (one short fork
each; `OMCICLI_TIMEOUT_MS`, 2 s, is the whole run of each call), and from `/proc/odi_gpon/status`:

| metric | source |
|---|---|
| `gpon_omci_up` | 1 when `omcicli dump srvflow` answered in time with a service table; 0 is an omcid that did not answer: none in time, omcicli printed only its own error (no command queue, send failed on a full one), or it said the dump may be incomplete or a reply came with an unexpected sequence number, rows before that line or not. An omcicli that hangs after its answer is 0 as well. `gpon_omci_services` and what `omcicli provision` gives are then absent, and `gpon_olt_info` is not read again; the T-CONTs from `/proc` still come, and an OLT-G read earlier while its cache is valid (until the ONU state moves, an hour at most). Absent when omcicli printed nothing at all, as on an image without it |
| `gpon_omci_services` | `omcicli dump srvflow` -- bridge connections installed; 0 at O5 is synced but not provisioned. The vendor omcicli says nothing when its dump is cut short, so from it a cut dump can read as fewer services, an undercount nothing here can see; odi-oss omcicli says so, and `gpon_omci_up` is then 0 |
| `gpon_provision_tconts` | `/proc/odi_gpon/status`, `alloc_ids` -- T-CONTs the OLT assigned by PLOAM (Assign_Alloc-ID) |
| `gpon_provision_tcont_info{alloc_id}` | same, 1 per Alloc-ID |
| `gpon_provision_gem_ports` | `omcicli provision` -- GEM port network CTPs the OLT created |
| `gpon_provision_gem_port_info{gem_port,direction="upstream\|downstream\|bidirectional"}` | same, 1 per GEM port |
| `gpon_provision_vlan_info{vlan,source="vlan_filter\|ext_vlan_filter\|ext_vlan_treatment"}` | same -- each VID the OLT provisioned, once per place: the VLAN tagging filter (ME 84), or the extended VLAN tagging table (ME 171), where it is matched or set |
| `gpon_provision_traffic_descriptors` | same -- traffic descriptors (ME 280) the OLT created |
| `gpon_provision_traffic_descriptor_{cir,pir}_bytes_per_second{descriptor}` | same -- each descriptor's committed and peak rate, bytes/s (G.988) |
| `gpon_provision_mib_entities` | same -- entities the OLT created or wrote |
| `gpon_provision_mib_data_sync` | same -- the MIB data sync counter, 0 after a MIB reset |
| `gpon_olt_info{vendor,version,equipment_id}` | `omcicli mib get 131` -- the OLT-G entity, see "The OLT" below |

The `gpon_provision_*` families say what the ISP provisioned, so a plan change
is a label or a value that changed on a graph, not a guess: a new speed tier is
a new `_pir_bytes_per_second`, a moved service VLAN a new `vlan` label, another
T-CONT a new `alloc_id`. Cardinality is the provisioning itself -- a handful
of each per stick, stable until the ISP changes the service:

```promql
changes(gpon_provision_mib_data_sync[1d]) > 0          # the OLT wrote something
count by (vlan) (gpon_provision_vlan_info)             # which VLANs, over time
```

Each source is optional. A stick on a stock kernel has no `alloc_ids` line,
one on the vendor `omci_app` has no `provision` command, and a stuck omcid
(`gpon_omci_up 0`) is not asked a second time; each case leaves those
families absent, never zero. The parsing is `src/provision.h`, tested
natively against fixtures and goldens (`test/test_provision.c`).

### The OLT

`gpon_olt_info{vendor,version,equipment_id}` is 1, with what the OLT wrote
about itself in the OMCI OLT-G entity (class 131), from `omcicli mib get 131`.
`omcicli` prints it in the vendor's dump format (`OltVendorId: 0x48575443`,
`EquipId: `, `Version: 10`, then `ToDInfo:`): the vendor id is the hex of four
ASCII bytes, decoded up to the first zero byte (`HWTC`); the equipment ID and
version are text, trimmed. An empty or all-zero one is an empty label, and one
that is not printable ASCII or has a quote or backslash in it is given as
lowercase hex instead of being dropped. The three lines must follow one
another in that order, with `ToDInfo:` after them; a newline inside a value
breaks that and the family is absent. It is also absent when the entity is
(`0 rows`: the OLT has not provisioned yet, or the stock firmware has no such
`omcicli`), when omcid has not answered, or when the answer is cut off. The
other tool's form (`omcli mib`, padded names and hex values) is not read.

```promql
count by (instance) (last_over_time(gpon_olt_info[7d])) > 1   # more than one OLT identity in a week
count by (vendor) (gpon_olt_info)        # sticks per OLT vendor
```

Cardinality is one series per stick, a new one only when the OLT changes
(the old one goes stale; the value is always 1, so `changes()` of it says
nothing, and the query above counts the label sets seen in the window); the
vendor strings are the OLT's own, so the label values are not a fixed set.
Cost: one more `omcicli` fork, but not on every scrape. The answer is kept
until the sum of the `onu_transitions` counts in `/proc/odi_gpon/status`
moves, because the OLT can only change across a re-registration; at that
moment the old value is dropped, so the family is absent until a read
succeeds, never the old OLT. It is also read again after an hour, in case
those counts restarted at the same sum (odi-oss zeroes them when the driver
is initialised, which is at boot). A read that fails, or finds no entity, is
not repeated for a minute unless the counts move again, so an image without
OLT-G costs at most one `omcicli` run (killed after 2 s) a minute, whatever the
scrape interval; on an image without the status file the answer is kept for
a minute only. Between reads a scrape costs two small file reads. The
parsing is `src/olt_info.h`, tested natively (`test/test_olt_info.c`).

### The GPON link

From the same read of odi-oss `/proc/odi_gpon/` (its files `status`,
`counters`, `flows` and `ploam`), no fork: the line counters of
the GPON MAC, how long each alarm and ONU state lasted, and the driver's own
PLOAM and interrupt counts. The hardware counters clear when they are read,
so this exporter never reads them: the odi-oss driver is their one reader,
sampling them once a second into 64-bit totals, and these are its totals
(odi-oss `docs/TOOLS.md`, "/proc/odi_gpon/", has the lines). A degraded fibre
shows here first, and so does an ONU that says O5 but is no longer served.

| metric | `/proc/odi_gpon/` (`counters` for `ctr*`, `ploam` for `ploam*`, `status` for the rest) |
|---|---|
| `gpon_ds_bip_error_blocks_total`, `gpon_ds_bip_error_bits_total` | `ctr ds_bip_err_blocks`, `ds_bip_err_bits`: downstream BIP-8 errors (the blocks are what the REI reports to the OLT) |
| `gpon_ds_fec_corrected_bits_total`, `gpon_ds_fec_corrected_bytes_total` | `ctr ds_fec_corrected_bits`, `_bytes` |
| `gpon_ds_fec_codewords_total{result="corrected\|uncorrectable"}` | `ctr ds_fec_corrected_cw`, `ds_fec_uncorrectable_cw`: uncorrectable is data lost |
| `gpon_ds_superframe_losses_total` | `ctr ds_superframe_loss` |
| `gpon_ds_plend_total{result="corrected\|uncorrectable\|failed"}`, `gpon_ds_bwmap_length_errors_total` | `ctr ds_plend_*`, `ds_blen_too_long` (G.984.3 8.1.3.5) |
| `gpon_ds_ploam_total{result="accepted\|crc_error\|overflow"}` | `ctr ds_ploam_*`: PLOAMd as the framer received them |
| `gpon_ds_bwmap_allocations_total` | `ctr ds_bwmap_accepted`: allocations accepted for this ONU's Alloc-IDs |
| `gpon_ds_bwmap_errors_total{kind="crc\|overflow\|invalid_0\|invalid_1"}` | `ctr ds_bwmap_*` |
| `gpon_ds_activation_requests_total{kind="serial_number\|ranging"}` | `ctr ds_sn_requests`, `ds_ranging_requests`, broadcast ones included |
| `gpon_ds_gem_frames_total{kind="idle\|non_idle"}`, `gpon_ds_gem_hec_corrected_total`, `gpon_ds_gem_delineation_losses_total`, `gpon_ds_gem_errors_total{kind="length_mismatch\|port_mismatch\|over_interleave"}` | `ctr ds_gem_*` |
| `gpon_ds_eth_frames_total{kind="unicast\|multicast"}`, `gpon_ds_eth_multicast_frames_total{action="forwarded\|leaked"}`, `gpon_ds_eth_fcs_errors_total`, `gpon_ds_omci_frames_total` | `ctr ds_eth_*`, `ds_omci`: what the GEM block reassembled |
| `gpon_us_bursts_total`, `gpon_us_dbru_total`, `gpon_us_gem_frames_total`, `gpon_us_gem_bytes_total` | `ctr us_*`: what went upstream (bytes include the 5-byte GEM headers) |
| `gpon_us_ploam_total`, `gpon_us_ploam_by_source_total{source="cpu_normal\|cpu_urgent\|auto_no_message\|auto_serial_number"}` | `ctr us_ploam*` |
| `gpon_counter_saturated_samples_total{counter}`, `gpon_counter_samples_total` | `ctr_saturated`, `ctr_samples` |
| `gpon_counter_sample_ds_superframe`, `gpon_counter_sample_fec_active{direction="ds"}` | `ctr_ds_superframe`, `ctr_fec_now` in `counters`: the superframe count and the downstream FEC bit of the sample the totals above are from, so that one scrape pairs them. To put a total in relation to the frames that passed (the idle share of `gpon_ds_gem_frames_total`, say), use this count and not `gpon_ds_superframe`, which is read from `status` and can be a second further on (gauges; absent before the first sample and on an odi-oss kernel without the two lines) |
| `gpon_alarm_events_total{alarm="los\|lof\|lom"}`, `gpon_alarm_seconds_total{alarm}` | `alarm_events`, `alarm_ms` |
| `gpon_onu_state_seconds_total{state="O1".."O7"}`, `gpon_onu_state_transitions_total{from,to}` | `onu_state_ms`, `onu_transitions` |
| `gpon_fec_active{direction="ds\|us"}`, `gpon_ds_superframe` | `fec_now`, `ds_superframe` (gauges) |
| `gpon_olt_launch_power_dbm`, `gpon_pon_id_odn_class`, `gpon_pon_id_reach_extender` | `pon_id`: the last PON-ID message (G.984.3 Annex C) since the last loss of signal, from an OLT that sends one. The launch power is TOL, 0.1 dB steps above -30 dBm, and is absent when the OLT does not report it (65535); `gpon_olt_launch_power_dbm - gpon_rx_power_dbm` estimates the path loss. Class 0 A, 1 B, 2 B+, 3 C, 4 C+ (gauges; odi-oss with PON-ID decoding) |
| `gpon_pon_id_received_uptime_seconds` | `pon_id ... ms`: when the last PON-ID message came, as uptime (the driver prints milliseconds since boot). `gpon_uptime_seconds - gpon_pon_id_received_uptime_seconds` is its age: small and steady while the OLT keeps sending it, growing when the launch power above has stood since one message. The driver keeps the time in 32 bits, so it wraps after 49.7 days of uptime. The PON identifier on the same line is not exported (gauge) |
| `gpon_ranging_eqd_bits` | `ranging_time eqd_bits`: the equalization delay of the last Ranging_Time message, in upstream bit times (0.8 ns each at 1.244 Gbit/s). The OLT sets it at each ranging, so a step in its history can mean a change in the fibre path or at the OLT port; next to the path loss it helps tell the two apart. Absent until a Ranging_Time message came (`ranging_time none`); only this number is read, none of the serial number fields of the lines around it (gauge) |
| `gpon_ploam_messages_total{direction}`, `gpon_ploam_messages_by_type_total{direction,type}`, `gpon_rei_sent_total`, `gpon_ploam_timer_expiries_total{timer="to1\|to2"}`, `gpon_irq_total`, `gpon_irq_spurious_total`, `gpon_onu_id` | `ploam`, `ploam_type`, `rei_count`, `to1_expiries`, `to2_expiries`, `irq_count`, `irq_spurious`, `onu_id` |

The live LOS, LOF and LOM bits are `gpon_alarm` from `diag` above, not
repeated here.

#### Per GEM port

From `/proc/odi_gpon/flows`: what each GEM flow OMCI created has carried,
which the aggregate counters above cannot say. On a line with a second
service (IPTV, VoIP on a GEM port of its own) a port that goes quiet shows
here. The same one-reader rule holds: the per-flow registers clear when
read, so the driver samples them, in the same second as the link counters
and only for the flows that exist, and these are its 64-bit totals since the
flow was created (a flow created again starts at zero, which `rate()` reads
as a counter reset).

| metric | `/proc/odi_gpon/flows` line and name |
|---|---|
| `gpon_gem_frames_total{direction="ds\|us",gem_port}` | `ds` and `us` lines, `gem_frames`: GEM frames received downstream, sent upstream |
| `gpon_gem_bytes_total{direction,gem_port}` | `bytes` (upstream: a 64-bit count) |
| `gpon_gem_eth_frames_total{direction,gem_port,kind="rx\|fwd\|tx"}` | `ds` `eth_rx` (kind `rx`: Ethernet frames received from the GEM layer) and `eth_fwd` (`fwd`: forwarded to the switch), `us` `eth_frames` (`tx`: sent upstream) |
| `gpon_gem_flow_count_faults_total{kind="ack_timeout\|saturated"}` | `flow_ack_timeouts`, `flow_saturated`: counts the driver could not read in time, or read full |

The series are labelled by direction and GEM port, not by the driver's flow
index. The OMCI channel is a downstream flow (`gem_port="4095"`). Two flows
of one direction on the same port would be one series; the first line in
the file is kept. On one stick the downstream GEM frames, Ethernet frames
received and Ethernet frames forwarded of a flow were equal, and the
upstream GEM frames ran about 6.6 times the Ethernet frames.

```promql
rate(gpon_gem_bytes_total{direction="ds"}[5m]) * 8                  # bit/s per GEM port, downstream
rate(gpon_gem_frames_total{direction="us",gem_port="1566"}[5m]) == 0  # this port sends nothing
rate(gpon_gem_eth_frames_total{direction="ds",kind="rx"}[5m])
  - rate(gpon_gem_eth_frames_total{direction="ds",kind="fwd"}[5m])    # frames received but not forwarded
```

```promql
rate(gpon_ds_fec_codewords_total{result="uncorrectable"}[5m]) > 0   # errors get through FEC
rate(gpon_ds_bip_error_blocks_total[5m]) > 0                        # the line takes errors
rate(gpon_ds_fec_corrected_bits_total[1h])                          # how hard FEC works: a weak line
gpon_onu_state == 5 and on(instance) rate(gpon_ds_bwmap_allocations_total[5m]) == 0
                                                                     # O5, but the OLT grants it nothing
increase(gpon_alarm_seconds_total{alarm="los"}[1d])                  # seconds without light today
increase(gpon_onu_state_transitions_total{from="O5"}[1d])            # times the ONU left O5
```

What to know before alerting on them:

- **The totals count from the boot `gponact`**: its first sample only clears
  what the block held and is taken in the `gponact` itself, so nothing the
  framer counts is lost to it (odi-oss `docs/KERNEL.md`, "The GPON link
  counters"). They restart at 0 on every boot, which `rate()` treats as a
  counter reset.
- **Alarms are read every 100 ms** (and at every interrupt) while the ONU
  is activated, every second otherwise; a loss shorter than that can be
  missed. ONU state times are to the second; transitions are all counted.
- **The downstream GEM idle and non-idle counts are 32-bit** and count the
  whole downstream, not only this ONU's frames: on one line `ds_gem_idle`
  ran at about 63 million a second, which is 2.48832 Gbit/s of 5-byte idle
  frames (an inference from that line and the arithmetic, not a read of the
  stock firmware). `idle x 5 x 8 / 2.48832e9` is then the idle share of the
  downstream capacity.
- **BWmap allocations a second are the OLT's choice**: about 2,000 a second
  on two OLTs and about 500 on a third. Alert on 0 while O5, not on a number.
- **Every other count that shares a register is 16-bit** (the upstream bursts,
  PLOAM, DBRu and GEM frames, and the downstream pairs; 8-bit for the PLend
  `uncorrectable` and the Blen counts) and stops at all ones within a
  sample. Above 65535 upstream GEM frames a second `gpon_us_gem_frames_total`
  undercounts; `gpon_counter_saturated_samples_total` says when.
  `gpon_us_gem_bytes_total` is 32-bit and does not fill at line rate.
- **Reading one of these registers by hand** (`diag register get`, `memprobe`)
  takes its count away from the totals. That includes the per-flow
  registers, and the stock firmware `gpon show counter flow`.
- Not established beyond the name the hardware gives them: the two
  `invalid` BWmap kinds, `leaked` multicast, the difference between
  `uncorrectable` and `failed` PLend (G.984.3 Table 8-a drops a frame when
  both copies fail), and `over_interleave`.

Absent on a stock kernel and on an odi-oss kernel from before the counters,
never zero. Each of the four files is optional: the stock firmware has no
`/proc/odi_gpon` at all, and a file that cannot be read drops only the
metrics from its lines, silently; nothing detects which image this is, and
every `diag` and `omcicli` metric is emitted as before. An odi-oss kernel
that still has `/proc/odi_gpon` as one file (before the split) reads the
same as the stock one here. The parsing is `src/gpon_link.h`, tested natively
against a `/proc/odi_gpon/` whose counters file is odi-oss's own test golden
(`test/test_gpon_link.c`, which also runs the provision part of a scrape with
none of the files present). The per-port metrics are `src/gpon_flow.h`, tested
against odi-oss's own `flows` golden (`test/test_gpon_flow.c`); a kernel
without the file, the stock firmware included, has none of them, and the
rest is unchanged.

From odi-oss `/var/run/odi-slot`, which its `slot-state.sh` writes at every
boot from the U-Boot environment and `/proc/cmdline` (format: odi-oss
`docs/TOOLS.md`, "Slot state"), so the exporter never reads the environment
itself -- one small tmpfs file, no fork:

| metric | meaning |
|---|---|
| `gpon_boot_slot{slot="0\|1"}` | always 1; `slot` is the firmware slot the running kernel was booted from |
| `gpon_committed_slot{copy="primary\|fallback",slot="0\|1"}` | always 1; `slot` is what `sw_commit` names in that copy of the U-Boot environment (`primary` is the copy U-Boot boots from) |
| `gpon_uncommitted` | 1 when either copy names another slot than the running one -- a trial boot, and the next reset boots the other slot; 0 when both name it |

A value the file leaves empty (the running slot or the environment could not
be read, or there is no valid fallback copy) omits that series; no file at
all (an older image, the stock firmware) omits all three. The file is written
at boot and again when `slot-state.sh` is run by hand, which is what to do
after `nv commit` so `gpon_uncommitted` drops without a reboot.
`OdiUncommittedImage` (docs/ALERTS.md) fires on it.

The host-port auto-negotiation (`HOST_AUTONEG`) and the safe mode, from the
files odi-oss keeps for them (odi-oss `docs/TOOLS.md`, "host-autoneg.sh" and
"safe-mode.sh"; odi-oss `docs/SETTINGS.md` says what each state means): the state
of this boot `/var/run/host-autoneg`, the safe-mode flag `/var/run/safe-mode`
and its record `/etc/config/safe-mode`, and the live link and auto-negotiation
bit from `host_link` and `host_autoneg` in
`/sys/module/odi_switch/parameters/`. Small files, no fork:

| metric | meaning |
|---|---|
| `gpon_host_autoneg{state="running"}` | 1 when the auto-negotiation of the host port is on, 0 when it is off: forced 1000BASE-X full duplex, or `HOST_SERDES=2500basex`. With `HOST_SERDES=hisgmii` the bit is on, but that mode has the 1000BASE-X block powered down, so nothing is negotiated |
| `gpon_host_autoneg{state="setting"}` | the stored `HOST_AUTONEG`: 1 on (or unset), 0 off |
| `gpon_host_link_up` | 1 while the host port has a link |
| `gpon_host_autoneg_fallback` | 1 when `HOST_AUTONEG` is off but this boot found no link forced and runs auto-negotiation (the boot fallback) |
| `gpon_host_autoneg_trial` | 1 while a keep-or-revert trial of the mode runs (it reverts by itself unless confirmed) |
| `gpon_host_autoneg_watch` | 1 while the boot watch is still deciding the mode (up to 10 minutes after a boot with the key off) |
| `gpon_safe_mode` | 1 on a safe-mode boot: the PON off, the host port on auto-negotiation, and the default password only when a power cycle led into it (the saved login otherwise), for that boot only |
| `gpon_safe_mode_unacknowledged` | 1 while the record of a safe-mode boot waits to be acknowledged |

The state file is what says the image has these features: without it (an
older image, the stock firmware) none of them is emitted, `gpon_safe_mode`
included, so a missing series never reads as "checked, not in safe mode". A
value the file does not define omits its series, except `state="running"`:
that is the bit the kernel holds, whichever setting put it there, and the
file, which describes Fiber 1G alone, decides only when it cannot be read.
`gpon_host_link_up` needs the kernel parameter. A safe-mode boot keeps the PON off, so on that boot
every GPON series reads as a stick with no line: `gpon_safe_mode` is the
reason. `OdiSafeModeBoot`, `OdiSafeModeUnacknowledged` and
`OdiHostLinkFallback` (docs/ALERTS.md) fire on them. The rendering is
`src/host_link.h`, tested natively (`test/test_host_link.c`).

The restart state of the respawned daemons, from the files odi-oss keeps in
`/var/run/respawn/<name>` (one per daemon that runs: confd, dropbear,
klogd, metricsd, omcid, syslogd, and ntpd and igmpd when enabled; written by
`respawn.sh` at every start, format in odi-oss
`docs/SETTINGS.md`, "Restart budget"). One directory listing and one small
tmpfs read per file per scrape, no fork. Every series carries
`service="<name>"`:

| metric | source key | meaning |
|---|---|---|
| `gpon_service_restarts_total` (counter) | `starts` | restarts of the daemon since boot: `starts` counts the first start of the boot, so this is `starts - 1`; it begins again from 0 at a reboot |
| `gpon_service_backoff` | `state`, `last_start_s`, `stable_s` | 1 while the daemon is inside its backoff: the latest start followed a short run (`state` is `backoff` or `degraded`) and has not yet lived `stable_s` seconds |
| `gpon_service_degraded` | the same | 1 while the daemon is in the `degraded` state (five or more short runs in a row) and its latest start has not yet lived `stable_s` seconds: the crash loop |
| `gpon_service_backoff_seconds` | `delay_s` | the wait `respawn.sh` put before the latest start, while the daemon is inside its backoff; 0 once it has run `stable_s` seconds |

`respawn.sh` writes the state at a start only, so a file that says `backoff`
or `degraded` keeps saying it for as long as the daemon then runs. The three
backoff series apply the rule its header gives readers: the daemon is healthy
again once `uptime - last_start_s >= stable_s`, using `/proc/uptime`, so they
fall back to 0 by themselves while `gpon_service_restarts_total` keeps the
count. They are omitted for a daemon whose file lacks a valid `state`,
`last_start_s` or `stable_s`, or when the uptime cannot be read;
`gpon_service_restarts_total` needs only a valid `starts`. A malformed line
is skipped. A file name with a character outside `[0-9A-Za-z_]` (the
dot-prefixed temporary file of the rename included) is skipped whole, and at
most 32 daemons are reported. No directory (the stock firmware, an older
image) emits none of the four. Nothing here says a daemon is down: a daemon
that died and is still inside its wait shows as the previous start, so the
series describe the restart budget, not liveness.

    increase(gpon_service_restarts_total[1h]) > 3     # restarting repeatedly
    max_over_time(gpon_service_degraded[5m]) == 1     # in a crash loop

The maximum, because a degraded daemon reads 0 once its latest start is
`stable_s` old, also while a longer wait before the next start is still running.

The parse and rendering are `src/respawn_state.h`, tested natively against
fixtures in the format `respawn.sh` writes (`test/test_respawn_state.c`,
`test/fixtures/respawn/`).

Plus the exporter's own metrics:

| metric | meaning |
|---|---|
| `gpon_exporter_up` | always 1 — distinguishes "scraped and found nothing" from "did not scrape" |
| `gpon_exporter_build_info{version,path}` | always 1; `version` is `git describe` at build time, `path` is `argv[0]`: `/bin/metricsd` for the image's own copy (odi-oss starts it from `/etc/scripts/svc-metricsd.sh`), anything else for a copy started by hand from another place. An `argv[0]` with a quote, backslash, newline or carriage return in it is reported as `unknown` |
| `gpon_image_info` | which firmware image this stick was built from, and the component builds inside it |
| `gpon_diag_up` | 1 when `/bin/diag` ran and at least one section parsed |
| `gpon_diag_sections_parsed` / `_expected` | how much of the diag scrape was understood |

`gpon_exporter_up` covers only the `/proc` half, so it stays 1 while every
diag-derived metric is missing. The other two close that: `gpon_diag_up 0` is a
diag that did not run, and `parsed < expected` is a scrape that ran and was
**truncated** — which is the quiet one, because the tail sections are lost and
what remains looks like a healthy scrape with no forwarding data.

    gpon_diag_up == 0                                  # diag is broken
    gpon_diag_sections_parsed < gpon_diag_sections_expected   # partial scrape

**A metric that cannot be read is omitted entirely, never emitted as zero.** An
absent series is honest; `0` reads as a genuine measurement of zero dBm.

### Why the stick last reset

odi-oss's kernel records why each boot ends, at the moment it knows, in DRAM
that survives a reset, and prints it on the next boot as `reason=` in the
second line of `/proc/odi_ramlog_prev`. The exporter turns that line into one
series:

| `reason` | meaning |
|---|---|
| `wdt_client` | the kernel watchdog reset the board because a registered client missed its ping deadline; `client` names it (e.g. `client="omcid"`) |
| `wdt_mem` | the watchdog reset it because `MemAvailable` stayed below the floor |
| `wdt_cpu_rx` | the watchdog reset it because the switch kept offering frames to the CPU port and the NIC took none for 30 s |
| `wdt_userland` | the watchdog reset it because userland never confirmed the boot |
| `reboot`, `halt`, `poweroff` | the `reboot` syscall path (a halt or power-off ends in a watchdog reset about 42 s later) |
| `panic`, `oops` | a kernel panic, or an oops that did not panic |
| `power` | DRAM lost its contents: a power cycle or a cold boot |
| `unknown` | the DRAM survived but nothing recorded a reason: a hang the hardware watchdog caught, an emergency restart, or a previous boot of an image too old to record one |

`client` is present only for `wdt_client`. Both series are absent on a stock
kernel (no `/proc/odi_ramlog_prev`), and `gpon_last_reset_reason` alone on an
odi-oss kernel from before the reason existed (the line has no `reason=`).
Values are fixed for the life of a boot, so the file is read once, on the
first scrape that finds it, and not again: the kernel renders the whole saved
ramlog, about 8 KB, on every read. The read is bounded to its first 255
bytes.

A watchdog reset since the last scrape, for an alert:

```promql
gpon_last_reset_reason{reason=~"wdt_.*"} and on(instance) changes(gpon_boot_count[15m]) > 0
```

`gpon_boot_count` restarts at 1 after a power cycle, so
`resets(gpon_boot_count[1d])` counts those, and `changes()` any boot at all.

## One fork per scrape, not one per metric

`/bin/diag` costs ~32 ms per invocation on this CPU, and almost all of it is its
own startup — it links `librtk`, `libmib` and `libomci_api`, and relocating
those dwarfs the work. Measured over 20 iterations each:

| | per call |
|---|---|
| `diag pon get transceiver rx-power` | 32.5 ms |
| `diag gpon get alarm-status` | 32.0 ms |
| `diag mib dump counter port all` (5.9 KB, 92 counters) | 35.5 ms |
| `/bin/true` — bare fork+exec baseline | 4.0 ms |

So cost scales with the number of *processes*, not the number of metrics. diag
also reads commands from stdin and echoes each after its `RTK.0> ` prompt, so
the whole scrape goes into one invocation and the output splits back into
per-command sections. Measured end to end over HTTP on the device:

| | per scrape |
|---|---|
| one fork, 8 commands, 29 families | **86.5 ms** |
| eight forks, 21 families | 291.5 ms |

An additional metric now costs its own work — 1-3 ms — instead of another
process startup.

Two consequences worth knowing. **This is one failure domain**: a diag that
hangs or crashes now costs every diag-derived metric rather than one. That is
what `gpon_diag_up` and the section counts are for — the `/proc` metrics are
unaffected and `gpon_exporter_up` is hardcoded to 1, so without them the only
signal is ~90 series going absent, which looks identical to a stick that has not
been scraped yet or to a relabelling mistake. And **it depends on the `RTK.0> ` prompt
string** to split sections; if that ever changes, metrics go absent rather than
wrong. The command list and the strings matched against it are built from one
table in `src/metrics_body.h` so they cannot drift apart.

## Known caveats

- **`kind="oversize"` was removed from `gpon_port_receive_errors_total` in
  v1.1.1 (the first release with the change; v1.1.0 was tagged but never
  published); it never belonged there.** `etherStatsRxOversizePkts` /
  `etherStatsTxOversizePkts` turned out to be exactly the `1519_max`
  size bucket — two independent live counters matched exactly
  (38605 == 38605 rx, 52482 == 52482 tx) — which is ordinary VLAN-tagged
  full-size (1522 B) traffic being forwarded normally, not an error. It is
  now under `gpon_port_frames_total{size="1519_max"}`. **A dashboard or
  alert built on `gpon_port_receive_errors_total{kind="oversize"}` needs
  updating** to use the new metric/label.
- **`gpon_port_receive_errors_total{port="3",kind="undersize"}` counts the
  upstream OMCI replies, one each, and is not a fault.** Port 3 is the CPU.
  An OMCI reply is a 48-byte baseline message with no Ethernet header, sent
  unpadded because the GEM frame the OLT receives is exactly what the CPU
  hands the switch minus the FCS: 48 + 4 = 52 bytes on the internal link,
  under 64 with a good FCS, which is what RMON calls undersize. The switch
  forwards it. The stock firmware sends the same 48 bytes and its kernel
  counts the same thing (about 500 per boot on ISP1, the provisioning
  replies). Measured on firmware v1.2.0: the counter rises at the OMCI reply
  rate (0.18/s on ISP2, whose OLT polls; 0 on ISP1 after provisioning, whose
  OLT does not), and those frames are in no other counter -- the port-3
  frame-size histogram equals `receive_packets` plus `pause_frames`
  exactly, and the 64-octet bucket equals `pause_frames` exactly, so no
  other frame from the CPU is short. `OdiPortReceiveErrors` leaves port 3
  undersize out; CRC, fragment and jabber errors on port 3 still count.
- **On the stock firmware `gpon_load*` is pinned and carries no signal.** Linux
  counts uninterruptible tasks in the load average, and that firmware keeps two
  kernel threads (`watchdog`, `led_swBlink`) permanently in D state. Load
  therefore sits at exactly 2.00 forever. odi-oss does not: its load idles near
  0 (the Load averages panel of the dashboard says so). Do not alert on it
  either way; `gpon_cpu_seconds_total` is the measure of CPU use.
- **`/proc/net/dev` counters are 32-bit** and wrap at 4.29 GB, because
  `struct net_device_stats` uses `unsigned long` on this platform. Prometheus
  cannot distinguish a wrap from a counter reset, so `rate()` undercounts on a
  busy link. At 100 Mbps sustained a wrap happens roughly every six minutes.
- **`gpon_memory_bytes` would overflow above 4 GB.** These devices have tens of
  megabytes, so this is theoretical.
- **`pon0` reports zeros** on every field, and `eth0`/`br0` only ever show the
  stick's **own management traffic** — forwarding happens in switch hardware and
  never reaches the CPU. Over one 25 s window `eth0` moved 2390/11134 bytes
  while the switch ports moved ~13 MB each way. So `/proc/net/dev` cannot tell
  you whether the link is carrying service; use `gpon_port_*` for that.

## Deliberately not exported

`diag gpon show counter global ds-eth` returns Ethernet frame counters, and they
are **read-and-clear**: four consecutive reads gave 55827, 13537, 53607, 8873.
Two problems, the second worse — they are not monotonic, so `counter` is the
wrong type; and reading is destructive, so a scrape silently consumes the delta
from anything else reading those registers, including the vendor web UI.

Making them usable means accumulating deltas into a running total, which is
only sound with a sole reader. The exporter cannot be one on the stock
firmware; the odi-oss kernel driver is, and its totals are exported above
("The GPON link"). The parser
is still in `src/metrics_body.h`, unused — and now unnecessary: the
`diag mib dump counter` block above carries the same traffic volume in both
directions, free-running, 64-bit and non-destructive. That is what the web UI
was reading all along.

`omcicli` is not used for the optics either. Its ANI-G optical values duplicate
`diag` at 0.002 dB granularity instead of six decimals, and the FEC performance
monitoring entity that would have justified it (ME 312) has no instances unless
the OLT creates it. It is used for the service table, what the OLT provisioned
and the OLT-G entity (the omcid table above).
