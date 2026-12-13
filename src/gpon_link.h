/*
 * The GPON link, as metrics: the line counters of the GPON MAC, how long
 * each alarm and each ONU state lasted, and the driver's own PLOAM and
 * interrupt counts. A degraded fibre shows here (FEC corrections climbing,
 * BIP errors, uncorrectable codewords, LOS seconds), and so does a stuck ONU
 * that still says O5: the BWmap allocations addressed to it stop, or run far
 * above normal when the Alloc-ID table holds rows the OLT never assigned.
 *
 * One source, /proc/odi_gpon/ from the odi-oss kernel driver, a directory of
 * four files (status, counters, flows, ploam), already read once per scrape for the
 * T-CONTs (provision.h). No fork, and no read of a
 * hardware counter here: those clear when read, so the driver is their one
 * reader, sampling them every second into 64-bit totals. This side only
 * renders lines it finds; on the stock firmware, which has no /proc/odi_gpon
 * at all, there are none and nothing is emitted. Each file is optional: one
 * that cannot be read costs only the metrics from its lines.
 *
 * The four files are read into one buffer and parsed as one text, since no
 * key appears in two of them. The flows file has its own families
 * (gpon_flow.h); the lines below are the other three. The lines, one fact each (odi-oss
 * docs/TOOLS.md has the full format), by file:
 *
 * counters:
 *     ctr <name> <total>               a hardware counter, since sampling began
 *     ctr_saturated <name> <samples>   samples that read the counter full
 *     ctr_samples <n>
 *     ctr_ds_superframe <n>            the superframe count and the downstream
 *     ctr_fec_now ds <0|1>             FEC bit of the sample the totals are from
 *
 * status:
 *     alarm_events <los|lof|lom> <n>   clear -> set, as read
 *     alarm_ms <los|lof|lom> <ms>
 *     onu_state_ms <O1..O7> <ms>
 *     onu_transitions <from> <to> <n>
 *     fec_now <ds|us> <0|1>
 *     ds_superframe <n>
 *     pon_id odn_class <n> reach_extender <0|1> tol <n> id <hex> ms <ms>, or pon_id none
 *     ranging_time eqd_bits <n> protection_path <n> min_resp_delay <0xN>
 *         multframe <n> inframe <n>, or ranging_time none
 *     rei_count, to1_expiries, to2_expiries, irq_count, irq_spurious, onu_id
 *
 * ploam: `ploam ds_rx <n> us_tx <n>` and `ploam_type <ds|us> <0xNN> <n>`.
 *
 * Every family is a table row below, so the names live in one place. A
 * counter name the table does not know is skipped: a newer kernel can add
 * one without breaking an older exporter. Only digits pass as a value and
 * only [0-9A-Za-z_] as a label value; anything else drops that sample.
 *
 * Pure text in, text out, through the provision.h writer: no syscalls, so
 * test/test_gpon_link.c runs it natively against fixtures.
 */
#ifndef ODI_GPON_LINK_H
#define ODI_GPON_LINK_H

#include "provision.h"
#include "gpon_flow.h"

/* link_row.arg: the second word of the line, or one of these. */
#define LINK_VALUE ((const char *)0)	/* "key <value>" */
#define LINK_ANY   ((const char *)1)	/* "key <label> <value>", label named by .labels */
#define LINK_ANY2  ((const char *)2)	/* "key <label> <label> <value>", .labels "a,b" */

/* link_row.unit: how the value is rendered. */
#define LINK_UNIT_RAW	0	/* as it is */
#define LINK_UNIT_MS	1	/* milliseconds: rendered as seconds */
#define LINK_UNIT_TOL	2	/* a PON-ID TOL: 0.1 dB steps above -30 dBm, rendered as
				 * dBm; 65535 (not reported) drops the sample */

struct link_row {
	const char *key;	/* the first word of the line */
	const char *arg;	/* a word after the key, its value following it */
	const char *labels;	/* label text, or the label name(s) for LINK_ANY* */
	int unit;		/* LINK_UNIT_* */
};

struct link_fam {
	const char *name;
	const char *type;
	const char *help;
	struct link_row rows[5];	/* ended by a row with no key */
};

static const struct link_fam link_fams[] = {
	{ "gpon_ds_bip_error_blocks_total", "counter",
	  "Downstream frames whose BIP-8 check failed (G.984.3 8.1.3.3). The count the REI PLOAM reports to the OLT.",
	  { { "ctr", "ds_bip_err_blocks", "", 0 } } },
	{ "gpon_ds_bip_error_bits_total", "counter",
	  "Downstream bit errors the BIP-8 checks found.",
	  { { "ctr", "ds_bip_err_bits", "", 0 } } },
	{ "gpon_ds_fec_corrected_bits_total", "counter",
	  "Downstream bits the FEC decoder corrected. Grows with a weak line long before errors get through.",
	  { { "ctr", "ds_fec_corrected_bits", "", 0 } } },
	{ "gpon_ds_fec_corrected_bytes_total", "counter",
	  "Downstream bytes the FEC decoder corrected.",
	  { { "ctr", "ds_fec_corrected_bytes", "", 0 } } },
	{ "gpon_ds_fec_codewords_total", "counter",
	  "Downstream FEC codewords that needed a correction, by result: uncorrectable is data lost.",
	  { { "ctr", "ds_fec_corrected_cw", "result=\"corrected\"", 0 },
	    { "ctr", "ds_fec_uncorrectable_cw", "result=\"uncorrectable\"", 0 } } },
	{ "gpon_ds_superframe_losses_total", "counter",
	  "Losses of downstream superframe synchronisation, as the framer counts them.",
	  { { "ctr", "ds_superframe_loss", "", 0 } } },
	{ "gpon_ds_plend_total", "counter",
	  "Downstream PLend fields (G.984.3 8.1.3.5) that needed the CRC: corrected, uncorrectable, or failed.",
	  { { "ctr", "ds_plend_corrected", "result=\"corrected\"", 0 },
	    { "ctr", "ds_plend_uncorrectable", "result=\"uncorrectable\"", 0 },
	    { "ctr", "ds_plend_fail", "result=\"failed\"", 0 } } },
	{ "gpon_ds_bwmap_length_errors_total", "counter",
	  "Downstream PLend fields whose Blen (the BWmap length) was too long.",
	  { { "ctr", "ds_blen_too_long", "", 0 } } },
	{ "gpon_ds_ploam_total", "counter",
	  "Downstream PLOAM messages as the framer received them, by result.",
	  { { "ctr", "ds_ploam_accepted", "result=\"accepted\"", 0 },
	    { "ctr", "ds_ploam_crc_err", "result=\"crc_error\"", 0 },
	    { "ctr", "ds_ploam_overflow", "result=\"overflow\"", 0 } } },
	{ "gpon_ds_bwmap_allocations_total", "counter",
	  "BWmap allocations the framer accepted for this ONU. Stops when the OLT no longer grants the ONU, though it may still say O5; far above its usual rate, the Alloc-ID table matches allocations that are not this ONU's.",
	  { { "ctr", "ds_bwmap_accepted", "", 0 } } },
	{ "gpon_ds_bwmap_errors_total", "counter",
	  "Downstream BWmaps the framer rejected, by kind.",
	  { { "ctr", "ds_bwmap_crc_err", "kind=\"crc\"", 0 },
	    { "ctr", "ds_bwmap_overflow", "kind=\"overflow\"", 0 },
	    { "ctr", "ds_bwmap_invalid_0", "kind=\"invalid_0\"", 0 },
	    { "ctr", "ds_bwmap_invalid_1", "kind=\"invalid_1\"", 0 } } },
	{ "gpon_ds_activation_requests_total", "counter",
	  "Serial-number and ranging requests the framer received, broadcast ones included.",
	  { { "ctr", "ds_sn_requests", "kind=\"serial_number\"", 0 },
	    { "ctr", "ds_ranging_requests", "kind=\"ranging\"", 0 } } },
	{ "gpon_ds_gem_frames_total", "counter",
	  "Downstream GEM frames, idle and not idle.",
	  { { "ctr", "ds_gem_idle", "kind=\"idle\"", 0 },
	    { "ctr", "ds_gem_non_idle", "kind=\"non_idle\"", 0 } } },
	{ "gpon_ds_gem_hec_corrected_total", "counter",
	  "Downstream GEM headers whose HEC corrected an error.",
	  { { "ctr", "ds_gem_hec_corrected", "", 0 } } },
	{ "gpon_ds_gem_delineation_losses_total", "counter",
	  "Losses of downstream GEM frame delineation.",
	  { { "ctr", "ds_gem_los", "", 0 } } },
	{ "gpon_ds_gem_errors_total", "counter",
	  "Downstream GEM frame errors, by kind.",
	  { { "ctr", "ds_gem_len_mismatch", "kind=\"length_mismatch\"", 0 },
	    { "ctr", "ds_gem_port_mismatch", "kind=\"port_mismatch\"", 0 },
	    { "ctr", "ds_gem_over_interleave", "kind=\"over_interleave\"", 0 } } },
	{ "gpon_ds_eth_frames_total", "counter",
	  "Ethernet frames reassembled from downstream GEM, by destination kind.",
	  { { "ctr", "ds_eth_unicast", "kind=\"unicast\"", 0 },
	    { "ctr", "ds_eth_multicast", "kind=\"multicast\"", 0 } } },
	{ "gpon_ds_eth_multicast_frames_total", "counter",
	  "Downstream multicast Ethernet frames the GEM block forwarded, and those it leaked (passed with no group match).",
	  { { "ctr", "ds_eth_multicast_fwd", "action=\"forwarded\"", 0 },
	    { "ctr", "ds_eth_multicast_leak", "action=\"leaked\"", 0 } } },
	{ "gpon_ds_eth_fcs_errors_total", "counter",
	  "Downstream Ethernet frames with a bad FCS.",
	  { { "ctr", "ds_eth_fcs_err", "", 0 } } },
	{ "gpon_ds_omci_frames_total", "counter",
	  "Downstream OMCI messages the GEM block received.",
	  { { "ctr", "ds_omci", "", 0 } } },
	{ "gpon_us_bursts_total", "counter",
	  "Upstream bursts sent.",
	  { { "ctr", "us_bursts", "", 0 } } },
	{ "gpon_us_ploam_total", "counter",
	  "Upstream PLOAM messages sent, all of them.",
	  { { "ctr", "us_ploam", "", 0 } } },
	{ "gpon_us_ploam_by_source_total", "counter",
	  "Upstream PLOAM messages sent, by where they came from: the CPU queues or the framer itself.",
	  { { "ctr", "us_ploam_cpu_normal", "source=\"cpu_normal\"", 0 },
	    { "ctr", "us_ploam_cpu_urgent", "source=\"cpu_urgent\"", 0 },
	    { "ctr", "us_ploam_no_message", "source=\"auto_no_message\"", 0 },
	    { "ctr", "us_ploam_sn", "source=\"auto_serial_number\"", 0 } } },
	{ "gpon_us_dbru_total", "counter",
	  "Upstream DBRu reports sent.",
	  { { "ctr", "us_dbru", "", 0 } } },
	{ "gpon_us_gem_frames_total", "counter",
	  "Upstream GEM frames sent. A 16-bit hardware count: above 65535 frames a second it saturates (gpon_counter_saturated_samples_total).",
	  { { "ctr", "us_gem_frames", "", 0 } } },
	{ "gpon_us_gem_bytes_total", "counter",
	  "Upstream GEM bytes sent, the 5-byte GEM headers included.",
	  { { "ctr", "us_gem_bytes", "", 0 } } },
	{ "gpon_counter_saturated_samples_total", "counter",
	  "Samples that read a hardware counter full: that second lost counts.",
	  { { "ctr_saturated", LINK_ANY, "counter", 0 } } },
	{ "gpon_counter_samples_total", "counter",
	  "Reads of the GPON line counters the driver made since boot, one a second.",
	  { { "ctr_samples", LINK_VALUE, "", 0 } } },
	{ "gpon_counter_sample_ds_superframe", "gauge",
	  "The downstream superframe count at the sample the gpon_ds_* totals are from: the frame count to pair with them, where gpon_ds_superframe is read up to a second apart.",
	  { { "ctr_ds_superframe", LINK_VALUE, "", 0 } } },
	{ "gpon_counter_sample_fec_active", "gauge",
	  "1 when downstream FEC was in use at the sample the gpon_ds_* totals are from.",
	  { { "ctr_fec_now", LINK_ANY, "direction", 0 } } },
	{ "gpon_alarm_events_total", "counter",
	  "GPON alarms raised, as the driver read the live bit: every 100 ms and at every interrupt while the ONU is activated, every second otherwise.",
	  { { "alarm_events", LINK_ANY, "alarm", 0 } } },
	{ "gpon_alarm_seconds_total", "counter",
	  "Time each GPON alarm was seen raised, to the 100 ms line poll while the ONU is activated, to the second otherwise.",
	  { { "alarm_ms", LINK_ANY, "alarm", 1 } } },
	{ "gpon_onu_state_seconds_total", "counter",
	  "Time the ONU spent in each activation state, to the second.",
	  { { "onu_state_ms", LINK_ANY, "state", 1 } } },
	{ "gpon_onu_state_transitions_total", "counter",
	  "ONU activation state changes, by state left and state entered.",
	  { { "onu_transitions", LINK_ANY2, "from,to", 0 } } },
	{ "gpon_fec_active", "gauge",
	  "1 when FEC is in use in that direction (ds: the OLT sends it; us: the ONU sends it).",
	  { { "fec_now", LINK_ANY, "direction", 0 } } },
	{ "gpon_ds_superframe", "gauge",
	  "The downstream superframe count (30 bits, one per 125 us frame); standing still means no downstream frames.",
	  { { "ds_superframe", LINK_VALUE, "", 0 } } },
	{ "gpon_olt_launch_power_dbm", "gauge",
	  "The mean launch power the OLT reports in its PON-ID message (G.984.3 Annex C), a reach extender's when gpon_pon_id_reach_extender is 1. Absent when no PON-ID came since the last loss of signal or it does not report the power. Less gpon_rx_power_dbm, an estimate of the path loss.",
	  { { "pon_id", "tol", "", LINK_UNIT_TOL } } },
	{ "gpon_pon_id_odn_class", "gauge",
	  "The ODN class the OLT announces in its PON-ID message: 0 A, 1 B, 2 B+, 3 C, 4 C+.",
	  { { "pon_id", "odn_class", "", 0 } } },
	{ "gpon_pon_id_reach_extender", "gauge",
	  "1 when the launch power in the PON-ID message is a reach extender's, 0 when it is the OLT's.",
	  { { "pon_id", "reach_extender", "", 0 } } },
	{ "gpon_pon_id_received_uptime_seconds", "gauge",
	  "The uptime at which the last PON-ID message arrived; gpon_uptime_seconds less this is its age. The driver keeps it in 32 bits of milliseconds, so it wraps after 49.7 days of uptime.",
	  { { "pon_id", "ms", "", LINK_UNIT_MS } } },
	{ "gpon_ranging_eqd_bits", "gauge",
	  "The equalization delay of the last Ranging_Time message, in upstream bit times. The OLT sets it at each ranging, so a step can mean a change in the fibre path or at the OLT. Absent until a Ranging_Time message came.",
	  { { "ranging_time", "eqd_bits", "", 0 } } },
	{ "gpon_ploam_messages_total", "counter",
	  "PLOAM messages the driver handled: received from the OLT, sent to it.",
	  { { "ploam", "ds_rx", "direction=\"ds\"", 0 },
	    { "ploam", "us_tx", "direction=\"us\"", 0 } } },
	{ "gpon_ploam_messages_by_type_total", "counter",
	  "PLOAM messages the driver handled, by direction and message id (G.984.3 9.2).",
	  { { "ploam_type", LINK_ANY2, "direction,type", 0 } } },
	{ "gpon_rei_sent_total", "counter",
	  "REI PLOAM messages sent, one each BER interval in O5.",
	  { { "rei_count", LINK_VALUE, "", 0 } } },
	{ "gpon_ploam_timer_expiries_total", "counter",
	  "G.984.3 activation timers that ran out: TO1 (ranging), TO2 (POPUP).",
	  { { "to1_expiries", LINK_VALUE, "timer=\"to1\"", 0 },
	    { "to2_expiries", LINK_VALUE, "timer=\"to2\"", 0 } } },
	{ "gpon_irq_total", "counter",
	  "GPON block interrupts serviced.",
	  { { "irq_count", LINK_VALUE, "", 0 } } },
	{ "gpon_irq_spurious_total", "counter",
	  "GPON block interrupts with nothing pending.",
	  { { "irq_spurious", LINK_VALUE, "", 0 } } },
	{ "gpon_onu_id", "gauge",
	  "The ONU-ID the OLT assigned; absent until it assigns one.",
	  { { "onu_id", LINK_VALUE, "", 0 } } },
};

#define LINK_NFAMS (sizeof(link_fams) / sizeof(link_fams[0]))

/* The words of the line after its first, at most LINK_WORDS. Enough for the
 * longest line read by word: pon_id has ten. */
#define LINK_WORDS 10

struct link_words {
	const char *w[LINK_WORDS];
	unsigned long n[LINK_WORDS];
	int count;
};

static void link_split(const char *l, unsigned long len, struct link_words *ws)
{
	unsigned long i = 0;

	ws->count = 0;
	while (i < len && l[i] != ' ')
		i++;
	while (i < len && ws->count < LINK_WORDS) {
		while (i < len && l[i] == ' ')
			i++;
		if (i >= len)
			break;
		ws->w[ws->count] = l + i;
		while (i < len && l[i] != ' ')
			i++;
		ws->n[ws->count] = (unsigned long)(l + i - ws->w[ws->count]);
		ws->count++;
	}
}

static int link_word_is(const char *w, unsigned long n, const char *s)
{
	unsigned long k = 0;

	while (k < n && s[k] && w[k] == s[k])
		k++;
	return k == n && !s[k];
}

static int link_label_ok(const char *s, unsigned long n)
{
	unsigned long i;

	for (i = 0; i < n; i++)
		if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'z') ||
		      (s[i] >= 'A' && s[i] <= 'Z') || s[i] == '_'))
			return 0;
	return n > 0;
}

/* A value in milliseconds, as seconds with three decimals. */
static void link_put_ms(const struct prov_out *o, const char *v, unsigned long n)
{
	unsigned long k;

	if (n > 3) {
		prov_putn(o, v, n - 3);
		prov_puts(o, ".");
		prov_putn(o, v + n - 3, 3);
		return;
	}
	prov_puts(o, "0.");
	for (k = n; k < 3; k++)
		prov_puts(o, "0");
	prov_putn(o, v, n);
}

/* A TOL of at most five digits, as a number. */
static unsigned long link_tol(const char *v, unsigned long n)
{
	unsigned long t = 0, k;

	for (k = 0; k < n; k++)
		t = t * 10 + (unsigned long)(v[k] - '0');
	return t;
}

/* A TOL as dBm with one decimal: t tenths of a dB above -30 dBm. */
static void link_put_tol(const struct prov_out *o, unsigned long t)
{
	long x = (long)t - 300;
	char b[16];
	int i = 0, k;
	unsigned long a = (unsigned long)(x < 0 ? -x : x);

	b[i++] = (char)('0' + a % 10);
	b[i++] = '.';
	a /= 10;
	do {
		b[i++] = (char)('0' + a % 10);
		a /= 10;
	} while (a);
	if (x < 0)
		b[i++] = '-';
	for (k = i - 1; k >= 0; k--)
		prov_putn(o, b + k, 1);
}

/* The label name number `idx` of "a,b" into o. */
static void link_put_label_name(const struct prov_out *o, const char *names, int idx)
{
	unsigned long s = 0, e;

	while (idx > 0 && names[s]) {
		if (names[s] == ',')
			idx--;
		s++;
	}
	e = s;
	while (names[e] && names[e] != ',')
		e++;
	prov_putn(o, names + s, e - s);
}

/* One sample from the line, if the row matches it. Returns 1 when it did
 * (and, with dry set, only says so). */
/* The values are 64-bit totals from the driver, up to 20 digits: a
 * prov_digits() check (10 digits, for ids and VLANs) dropped any counter
 * past 9999999999, such as the upstream GEM bytes after a few hours. */
static int link_digits(const char *s, unsigned long n)
{
	unsigned long i;

	for (i = 0; i < n; i++)
		if (s[i] < '0' || s[i] > '9')
			return 0;
	return n > 0 && n <= 20;
}

static int link_row_sample(const struct prov_out *o, const char *name,
			   const struct link_row *r, const char *l, unsigned long n,
			   int dry)
{
	struct link_words ws;
	const char *v = 0;
	unsigned long vn = 0;
	int nlabels = 0, i;

	if (!prov_is(l, n, r->key))
		return 0;
	link_split(l, n, &ws);
	if (r->arg == LINK_VALUE) {
		if (ws.count < 1)
			return 0;
		v = ws.w[0];
		vn = ws.n[0];
	} else if (r->arg == LINK_ANY || r->arg == LINK_ANY2) {
		nlabels = r->arg == LINK_ANY ? 1 : 2;
		if (ws.count < nlabels + 1)
			return 0;
		for (i = 0; i < nlabels; i++)
			if (!link_label_ok(ws.w[i], ws.n[i]))
				return 0;
		v = ws.w[nlabels];
		vn = ws.n[nlabels];
	} else {
		for (i = 0; i + 1 < ws.count; i++)
			if (link_word_is(ws.w[i], ws.n[i], r->arg)) {
				v = ws.w[i + 1];
				vn = ws.n[i + 1];
				break;
			}
		if (!v)
			return 0;
	}
	if (!link_digits(v, vn))
		return 0;
	if (r->unit == LINK_UNIT_TOL && (vn > 5 || link_tol(v, vn) >= 65535))
		return 0;
	if (dry)
		return 1;

	prov_puts(o, name);
	if (nlabels) {
		prov_puts(o, "{");
		for (i = 0; i < nlabels; i++) {
			if (i)
				prov_puts(o, ",");
			link_put_label_name(o, r->labels, i);
			prov_puts(o, "=\"");
			prov_putn(o, ws.w[i], ws.n[i]);
			prov_puts(o, "\"");
		}
		prov_puts(o, "}");
	} else if (r->labels[0]) {
		prov_puts(o, "{");
		prov_puts(o, r->labels);
		prov_puts(o, "}");
	}
	prov_puts(o, " ");
	if (r->unit == LINK_UNIT_MS)
		link_put_ms(o, v, vn);
	else if (r->unit == LINK_UNIT_TOL)
		link_put_tol(o, link_tol(v, vn));
	else
		prov_putn(o, v, vn);
	prov_puts(o, "\n");
	return 1;
}

static void link_emit(const struct prov_out *o, const char *proc)
{
	unsigned long f;

	for (f = 0; f < LINK_NFAMS; f++) {
		const struct link_fam *fam = &link_fams[f];
		const struct link_row *r;
		int any = 0;

		for (r = fam->rows; r->key; r++) {
			unsigned long i = 0;

			while (proc[i]) {
				unsigned long n = prov_line_end(proc + i);

				if (link_row_sample(o, fam->name, r, proc + i, n, 1)) {
					if (!any) {
						prov_puts(o, "# HELP ");
						prov_puts(o, fam->name);
						prov_puts(o, " ");
						prov_puts(o, fam->help);
						prov_puts(o, "\n# TYPE ");
						prov_puts(o, fam->name);
						prov_puts(o, " ");
						prov_puts(o, fam->type);
						prov_puts(o, "\n");
					}
					any = 1;
					link_row_sample(o, fam->name, r, proc + i, n, 0);
				}
				i += n;
				if (proc[i])
					i++;
			}
		}
	}
}

/* ------------------------------------------ the files, and the scrape glue */

/* The files of /proc/odi_gpon/, the ring-bearing one last: the ring is read
 * by nothing here, so a short read costs it before anything else. */
#define GPON_PROC_DIR "/proc/odi_gpon"
static const char *const gpon_proc_files[] = { "status", "counters", "flows", "ploam" };

typedef long (*gpon_read_fn)(const char *path, char *buf, unsigned long cap);
typedef long (*gpon_omcicli_fn)(char *buf, unsigned long cap);

/* Every readable file of GPON_PROC_DIR, one after the other, into buf as one
 * text. A file that cannot be read (the stock firmware has none, an older
 * odi-oss kernel has a single /proc/odi_gpon file where the directory is) is
 * skipped without a word: there is no detection of which image this is, the
 * metrics of an absent file are simply not there. Returns the byte count,
 * 0 when nothing could be read. rd is read_file()'s shape: NUL-terminates,
 * reads at most cap - 1. */
static unsigned long gpon_proc_load(gpon_read_fn rd, char *buf, unsigned long cap)
{
	unsigned long off = 0, i;

	buf[0] = 0;
	for (i = 0; i < sizeof(gpon_proc_files) / sizeof(gpon_proc_files[0]); i++) {
		char path[48];
		unsigned long p = 0, k = 0;
		long n;

		while (GPON_PROC_DIR[p]) {
			path[p] = GPON_PROC_DIR[p];
			p++;
		}
		path[p++] = '/';
		while (gpon_proc_files[i][k])
			path[p++] = gpon_proc_files[i][k++];
		path[p] = 0;
		if (off + 1 >= cap)
			break;
		n = rd(path, buf + off, cap - off);
		if (n > 0)
			off += (unsigned long)n;
		buf[off] = 0;
	}
	return off;
}

/* The gpon_provision_* and link families of one scrape: the T-CONTs and the
 * link from /proc/odi_gpon/, then, when the caller says omcid answered
 * (omci_ok), the rest from `omcicli provision` through omcicli, which fills
 * buf and returns its length. Each source stands alone: no /proc files, or
 * no omcicli answer, drops that source's families and nothing else. */
static void gpon_provision_scrape(const struct prov_out *o, gpon_read_fn rd,
				  gpon_omcicli_fn omcicli, int omci_ok,
				  char *buf, unsigned long cap)
{
	long n;

	if (gpon_proc_load(rd, buf, cap) > 0) {
		prov_emit_tconts(o, buf);
		link_emit(o, buf);
		flow_emit(o, buf);
	}
	if (!omci_ok)
		return;
	n = omcicli(buf, cap - 1);
	if (n <= 0)
		return;
	buf[n] = 0;
	prov_emit_omci(o, buf);
}

#endif /* ODI_GPON_LINK_H */
