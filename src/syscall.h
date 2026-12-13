/*
 * Minimal o32 MIPS syscall layer, shared by the freestanding binaries here.
 *
 * o32 convention: number in $v0, args in $a0-$a3, `syscall`, result in $v0 with
 * $a3 non-zero on error. Numbers are offset by 4000.
 */

#ifndef ODI_SYSCALL_H
#define ODI_SYSCALL_H

#define __NR_exit  4001
#define __NR_read  4003
#define __NR_write 4004
#define __NR_open  4005
#define __NR_close 4006

#define __NR_fork       4002
#define __NR_waitpid    4007
#define __NR_execve     4011
#define __NR_dup2       4063
/* pipe2, not pipe. On MIPS the raw pipe(2) returns the second descriptor in
 * $v1 rather than writing both through the pointer, and this syscall layer
 * only ever returns $v0. pipe2 uses the ordinary pointer form on every
 * architecture. It needs Linux 2.6.27; the stick runs 2.6.30.9, and the number
 * below is from Realtek's own asm/unistd.h for this kernel (4000 + 328). */
#define __NR_pipe2      4328
#define __NR_rt_sigaction 4194
#define __NR_kill       4037
#define __NR_poll       4188

#define SIGKILL 9

/* struct pollfd and POLLIN are the same shape/value on every Linux arch --
 * poll(2) has no MIPS-specific divergence, unlike the socket/IPC calls
 * elsewhere in this file. */
struct pollfd {
	int fd;
	short events;
	short revents;
};
#define POLLIN 0x0001

#define SIGPIPE 13
#define SIG_IGN 1
#define __NR_socket     4183
#define __NR_bind       4169
#define __NR_listen     4174
#define __NR_accept     4168
#define __NR_setsockopt 4181
#define __NR_shutdown   4182    /* 4000 + 182 in <asm/unistd_o32.h> */
#define SHUT_WR         1

/*
 * stat64, for the config-store metrics. The struct comes from the target own
 * kernel header rather than being written out here: MIPS o32 pads st_dev and
 * st_rdev to four words each and keeps st_ino 64-bit, so a layout copied from
 * x86 or ARM reads st_mtime from the wrong offset and gets a plausible number.
 * <asm/stat.h> ships with the mips-linux-gnu cross toolchain and is plain
 * UAPI, no libc. 4000 + 213 is __NR_stat64 in its <asm/unistd_o32.h>, and has
 * been since 2.6, so the stock kernel and ours agree.
 */
#include <asm/stat.h>
#define __NR_stat64 4213

/* MIPS O_* are not the generic values either: O_CREAT is 0x100, not 0x40.
 * Verified against <fcntl.h> for mips-linux-gnu. */
#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT  0x100
#define O_TRUNC  0x200

/*
 * MIPS does not use the generic socket ABI values. All three of these differ
 * from x86/ARM and are silent if wrong: SOCK_STREAM and SOCK_DGRAM are swapped,
 * and SOL_SOCKET is the BSD 0xffff rather than 1. Verified against
 * <bits/socket_type.h> and <asm/socket.h> for mips-linux-gnu.
 */
#define AF_INET       2
#define SOCK_STREAM   2       /* generic ABI says 1 */
#define SOL_SOCKET    65535   /* generic ABI says 1 */
#define SO_REUSEADDR  4
#define SO_SNDTIMEO   0x1005  /* generic ABI says 21 */

/* Defined in start.S — only setsockopt needs more than three arguments. */
extern long __syscall6(long n, long a, long b, long c, long d, long e, long f);

/*
 * Lifted from musl's MIPS syscall_arch.h (MIT licensed, as is this file):
 * loading $v0 inside the asm — rather than trusting a register-asm variable to
 * survive until the syscall — and this exact clobber list are both
 * load-bearing.
 */
#define SYSCALL_CLOBBERS \
	"$1", "$3", "$8", "$9", "$10", "$11", "$12", "$13", \
	"$14", "$15", "$24", "$25", "hi", "lo", "memory"

static long syscall3(long n, long a, long b, long c)
{
	register long r4 __asm__("$4") = a;
	register long r5 __asm__("$5") = b;
	register long r6 __asm__("$6") = c;
	register long r7 __asm__("$7");
	register long r2 __asm__("$2");

	__asm__ __volatile__ (
		"addu $2, $0, %2 ; syscall"
		: "=&r"(r2), "=r"(r7)
		: "ir"(n), "r"(r4), "r"(r5), "r"(r6)
		: SYSCALL_CLOBBERS);

	return (r7 && r2 > 0) ? -r2 : r2;
}

/*
 * Ignore a signal.
 *
 * rt_sigaction rather than signal(2): __NR_signal (4048) is accepted by this
 * kernel and does nothing — verified by sending SIGPIPE to a process that had
 * supposedly ignored it and watching it die anyway.
 *
 * MIPS lays struct sigaction out differently from every other architecture:
 * sa_flags comes FIRST, then sa_handler, then the mask. Getting that backwards
 * installs the handler as the flags word and silently does nothing.
 *
 *     struct sigaction { unsigned int sa_flags; void *sa_handler; sigset_t sa_mask; };
 *
 * sigsetsize is _NSIG/8 = 16 on this target.
 */
/*
 * Close every descriptor above stderr in a freshly forked child.
 *
 * A child otherwise inherits whatever the parent had open. In the sibling confd
 * daemon that meant a forked helper held the accepted client socket, so a
 * request hung until the client timed out — and worse, a long-lived grandchild
 * kept the LISTENING socket alive after the server died, so its replacement
 * could not bind. Here the diag children exit in milliseconds so it has never
 * bitten, which is exactly why it is worth closing before it does.
 *
 * 3..63 rather than a real enumeration: there is no closefrom() and no /proc
 * walk worth doing inside a fork, and nothing here opens that many.
 */
__attribute__((unused)) static void close_inherited(void)
{
	long fd;

	for (fd = 3; fd < 64; fd++)
		syscall3(__NR_close, fd, 0, 0);
}

__attribute__((unused)) static long sig_ignore(long signum)
{
	long act[6];
	unsigned long i;

	for (i = 0; i < 6; i++)
		act[i] = 0;
	act[0] = 0;            /* sa_flags   */
	act[1] = SIG_IGN;      /* sa_handler */

	return __syscall6(__NR_rt_sigaction, signum, (long)act, 0, 16, 0, 0);
}

__attribute__((unused)) static unsigned long str_len(const char *s)
{
	unsigned long n = 0;
	while (s[n])
		n++;
	return n;
}

/*
 * Seconds on the monotonic clock, or -1 if the kernel offers neither call.
 * clock_gettime64 (4000 + 403) fills a struct __kernel_timespec, two 64-bit
 * fields; on this big-endian CPU the low word of tv_sec is ts[1]. The old
 * clock_gettime (4000 + 263) is the fallback for a kernel built without it.
 * Monotonic, so a clock step from NTP cannot stretch or cut a deadline.
 */
#define __NR_clock_gettime   4263
#define __NR_clock_gettime64 4403
#define CLOCK_MONOTONIC      1

__attribute__((unused)) static long mono_s(void)
{
	long ts[4];

	if (syscall3(__NR_clock_gettime64, CLOCK_MONOTONIC, (long)ts, 0) == 0)
		return ts[1];
	if (syscall3(__NR_clock_gettime, CLOCK_MONOTONIC, (long)ts, 0) == 0)
		return ts[0];
	return -1;
}

/*
 * Milliseconds on the same clock, into *out, for a deadline inside one
 * scrape; 0 when the kernel offers neither call. The count wraps after 49
 * days of uptime, so a deadline is only ever a difference, now - start,
 * which stays right across the wrap.
 */
__attribute__((unused)) static int mono_ms(unsigned long *out)
{
#ifdef METRICSD_TEST_NO_CLOCK
	/* The test build of a kernel that offers neither call
	 * (build/metricsd-noclock, make omcicli-test). */
	(void)out;
	return 0;
#else
	long ts[4];

	if (syscall3(__NR_clock_gettime64, CLOCK_MONOTONIC, (long)ts, 0) == 0) {
		*out = (unsigned long)ts[1] * 1000UL + (unsigned long)ts[3] / 1000000UL;
		return 1;
	}
	if (syscall3(__NR_clock_gettime, CLOCK_MONOTONIC, (long)ts, 0) == 0) {
		*out = (unsigned long)ts[0] * 1000UL + (unsigned long)ts[1] / 1000000UL;
		return 1;
	}
	return 0;
#endif
}

/*
 * What is left of a deadline total_ms from t0, for a wait of at most
 * want_ms; 0 once it has passed. Measured with a clock. Without one,
 * *budget is charged with every wait handed out, in full whether it was
 * used or not: a bound that holds, if a stricter one than the clock's.
 */
__attribute__((unused))
static long deadline_wait(int clock, unsigned long t0, long total_ms,
			  long *budget, long want_ms)
{
	unsigned long now;
	long left;

	if (clock && mono_ms(&now)) {
		left = total_ms - (long)(now - t0);
		if (left > want_ms)
			left = want_ms;
	} else {
		left = *budget < want_ms ? *budget : want_ms;
		*budget -= left;
	}
	return left > 0 ? left : 0;
}

/* The descriptor whose last write failed, or -1. Every later write to it
 * fails at once: a scrape is hundreds of writes, and a client that stopped
 * reading would otherwise cost the send timeout on each of them. metricsd
 * clears it for every new connection. */
static int write_failed_fd = -1;

/* A descriptor that must be written by a deadline, in mono_s() seconds, or
 * -1. A client that reads a little now and then gets a partial write each
 * time and so never runs into the send timeout; the deadline bounds the
 * whole response. Past it, the write fails as above. */
static int  write_deadline_fd = -1;
static long write_deadline_s;

static long write_all(int fd, const char *buf, unsigned long len)
{
	unsigned long done = 0;

	if (fd == write_failed_fd)
		return -1;
	while (done < len) {
		long n;

		if (fd == write_deadline_fd) {
			long now = mono_s();

			if (now >= 0 && now >= write_deadline_s) {
				write_failed_fd = fd;
				return -1;
			}
		}
		n = syscall3(__NR_write, fd, (long)(buf + done), len - done);
		if (n <= 0) {
			write_failed_fd = fd;
			return n;
		}
		done += (unsigned long)n;
	}
	return (long)done;
}

__attribute__((unused)) static void put_fd(int fd, const char *s)
{
	write_all(fd, s, str_len(s));
}

/* Unbuffered by construction — every put() is its own write syscall, which is
 * output already on the wire survives a SIGILL, which is what made mapping
 * this CPU possible in the first place. */
static void put(const char *s)
{
	write_all(1, s, str_len(s));
}

/*
 * Read a whole small file. Returns bytes read, or negative on error. Used for
 * /proc entries, which are generated on read and always small.
 */
__attribute__((unused)) static long read_file(const char *path, char *buf, unsigned long cap)
{
	long fd = syscall3(__NR_open, (long)path, O_RDONLY, 0);
	unsigned long got = 0;

	if (fd < 0)
		return fd;

	while (got + 1 < cap) {
		long n = syscall3(__NR_read, fd, (long)(buf + got), cap - got - 1);

		if (n < 0) {
			syscall3(__NR_close, fd, 0, 0);
			return n;
		}
		if (n == 0)
			break;
		got += (unsigned long)n;
	}

	syscall3(__NR_close, fd, 0, 0);
	buf[got] = 0;
	return (long)got;
}

/*
 * One getdents64 call on a directory: the raw linux_dirent64 records in buf
 * (u64 d_ino, s64 d_off, u16 d_reclen, u8 d_type, then the NUL-terminated
 * d_name at offset 19; the layout is the same on every architecture), or a
 * negative errno. 4000 + 219 is __NR_getdents64 in the o32 table, in the
 * kernel since 2.6.0. A single call bounds the read: a directory that does
 * not fit buf is truncated at a record boundary, never blocked on.
 */
#define __NR_getdents64 4219
#define DIRENT64_NAME_OFF 19
#define DIRENT64_RECLEN_OFF 16
__attribute__((unused)) static long read_dir(const char *path, char *buf, unsigned long cap)
{
	long fd = syscall3(__NR_open, (long)path, O_RDONLY, 0);
	long n;

	if (fd < 0)
		return fd;
	n = syscall3(__NR_getdents64, fd, (long)buf, cap);
	syscall3(__NR_close, fd, 0, 0);
	return n;
}

/* 0 on success, negative errno otherwise (a missing file is -ENOENT). */
__attribute__((unused)) static long stat_path(const char *path, struct stat64 *st)
{
	return syscall3(__NR_stat64, (long)path, (long)st, 0);
}

/* Decimal formatting by hand: printf would drag in a libc we do not link, and
 * the float formats would drag in soft-float support with it. */
__attribute__((unused)) static void put_u32_fd(int fd, unsigned long v)
{
	char tmp[11];
	int i = 0;

	if (v == 0) {
		put_fd(fd, "0");
		return;
	}
	while (v && i < (int)sizeof(tmp)) {
		tmp[i++] = (char)('0' + (v % 10));
		v /= 10;
	}
	while (i--)
		write_all(fd, &tmp[i], 1);
}

#define WNOHANG 1
#define ECHILD  10

/*
 * Bounded wait for one child: poll a pipe fd with a timeout instead of a
 * blind read(), and if nothing arrives in time, SIGKILL the child and reap
 * it rather than leaving the parent parked in read()/waitpid() forever.
 *
 * Found on hardware (rc3, claro, 2026-09-28): omcid can stop answering the
 * 0x800 queue (see odi-oss CHANGELOG, the vq_ensure() respawn bug), and
 * metricsd's omcicli child then never exits -- run_to_buf()'s read() never
 * returns, so the single-threaded HTTP server never gets back to accept()
 * and the whole exporter looks dead, even though the daemon it depends on is
 * merely stuck. Every child metricsd runs now goes through this bound.
 * poll(2) is not one of the MIPS-divergent syscalls (unlike socket/IPC
 * above), so no ABI trap here -- only the ordinary o32 register/-errno
 * convention already used throughout this file.
 */
/*
 * The children kill_and_reap() gave up on: still alive after the SIGKILL, in
 * uninterruptible sleep in a driver. metricsd does not ignore SIGCHLD, so the
 * kernel does not reap them when they do exit; they stay zombies until
 * something waits for them. reap_abandoned() does, for these pids only, at the
 * start of every scrape. A waitpid(-1) would also do today, since no pid
 * outlives the call that forked it, but it would take the status of any child
 * a later caller kept across scrapes; waiting for the pids named here cannot.
 * A pid takes a free slot; only with all 16 in use is one dropped, the next
 * in turn (a leaked zombie, and only with 16 children stuck at once).
 */
#define ABANDONED_MAX 16
static long abandoned_pids[ABANDONED_MAX];
static unsigned long abandoned_next;

/* Remember a child that is still alive after the SIGKILL. A free slot first:
 * a slot index that only counts up would overwrite a child that is still
 * stuck once 16 others had been abandoned and reaped since, with the table
 * nearly empty. */
__attribute__((unused)) static void abandon_pid(long pid)
{
	unsigned long i;

	for (i = 0; i < ABANDONED_MAX; i++) {
		if (!abandoned_pids[i]) {
			abandoned_pids[i] = pid;
			return;
		}
	}
	abandoned_pids[abandoned_next++ % ABANDONED_MAX] = pid;
}

__attribute__((unused)) static void reap_abandoned(void)
{
	unsigned long i;

	for (i = 0; i < ABANDONED_MAX; i++) {
		long status = 0, r;

		if (!abandoned_pids[i])
			continue;
		r = syscall3(__NR_waitpid, abandoned_pids[i], (long)&status,
			     WNOHANG);
		/* 0: still alive. A pid, or ECHILD (reaped by someone else):
		 * nothing left to wait for. */
		if (r == abandoned_pids[i] || r == -ECHILD)
			abandoned_pids[i] = 0;
	}
}

static void kill_and_reap(long pid)
{
	long status = 0;
	int i;

	syscall3(__NR_kill, pid, SIGKILL, 0);
	/* Bounded too: a child in uninterruptible sleep (a wedged driver)
	 * does not die at once, and a blocking waitpid() would park the
	 * exporter behind it all the same. About a second, then it is
	 * remembered in abandoned_pids and waited for by reap_abandoned() at
	 * the next scrape. */
	for (i = 0; i < 50; i++) {
		long r = syscall3(__NR_waitpid, pid, (long)&status, WNOHANG);

		if (r == pid || r == -ECHILD)
			return;
		syscall3(__NR_poll, 0, 0, 20);
	}
	abandon_pid(pid);
}

/* Without a clock, the waits a deadline hands out: a deadline counted in
 * charged waits needs them short, or one read would take the whole of it. */
#define FEED_SLICE_MS 100
/* What one wake reads of output that is already there, before the deadline
 * is looked at again. */
#define FEED_ROUND_MAX 65536

/* Drain a pipe into buf and reap the child, both inside ONE deadline of
 * timeout_ms from the call: every read is gated by poll(), and so is the
 * exit once the child has closed its output. A child that goes silent, one
 * that keeps writing past the deadline, and one that closes its output and
 * then hangs are all SIGKILLed and reaped, and *timed_out says so: the
 * caller cannot tell a timeout from a short answer from the byte count
 * alone, and silence and "the daemon said no" must not look alike to a
 * metric reader. Takes the descriptor: it is closed here, before the wait
 * for the exit, so a child still blocked in write() on a full buffer finds
 * the pipe closed (a failed write, or SIGPIPE where it is not ignored; metricsd
 * ignores it and the ignore is inherited through exec) instead of waiting out
 * the deadline.
 *
 * Without a clock the deadline is a budget of waits of FEED_SLICE_MS, each
 * charged in full (deadline_wait): still finite, if stricter for a child
 * that writes in many pauses. */
static long drain_bounded(int fd, long pid, char *buf, unsigned long cap,
			  int timeout_ms, int *timed_out)
{
	unsigned long got = 0, t0 = 0;
	long budget = timeout_ms, wait, status = 0;
	int clock = mono_ms(&t0);

	*timed_out = 0;
	while (got + 1 < cap) {
		struct pollfd pfd;
		long pr, n;

		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		wait = deadline_wait(clock, t0, timeout_ms, &budget,
				     clock ? timeout_ms : FEED_SLICE_MS);
		pr = wait ? syscall3(__NR_poll, (long)&pfd, 1, wait) : 0;
		/* With a clock, a wait that ended quiet was the rest of the
		 * deadline. poll failing is treated the same way rather than
		 * spun on. */
		if (!wait || pr < 0 || (!pr && clock)) {
			*timed_out = 1;
			break;
		}
		if (!pr)
			continue;	/* one slice of the budget, not all of it */
		n = syscall3(__NR_read, fd, (long)(buf + got), cap - got - 1);
		if (n <= 0)
			break;		/* EOF: the child is done writing */
		got += (unsigned long)n;
	}
	buf[got] = 0;
	syscall3(__NR_close, fd, 0, 0);
	if (*timed_out) {
		kill_and_reap(pid);
		return (long)got;
	}

	/* Its exit follows at once, unless the child closed its output (or
	 * the buffer filled) and went on: looked for every 20 ms in what is
	 * left of the deadline, then killed like a silent child. ECHILD is a
	 * child that is not ours to wait for any more (the kernel reaped it, as
	 * it does when SIGCHLD was inherited as ignored): it has exited, and
	 * its pid is no longer ours to signal. */
	for (;;) {
		long r = syscall3(__NR_waitpid, pid, (long)&status, WNOHANG);

		if (r == pid || r == -ECHILD)
			return (long)got;
		wait = deadline_wait(clock, t0, timeout_ms, &budget, 20);
		if (!wait)
			break;
		syscall3(__NR_poll, 0, 0, wait);
	}
	*timed_out = 1;
	kill_and_reap(pid);
	return (long)got;
}

/*
 * Run a program with stdout redirected to a file, and wait for it. Used to
 * drive /bin/diag, whose values are not exposed through /proc.
 *
 * A file rather than a pipe on purpose: MIPS `pipe` returns its two descriptors
 * in $v0 and $v1, which the three-argument inline syscall cannot express. pipe2
 * would avoid that, but a temp file in /var costs nothing here and keeps the
 * child setup to open/dup2/execve.
 */
__attribute__((unused))
/*
 * Run a command and capture its output, bounded by timeout_ms.
 *
 * A pipe, not a temporary file. The file version needed a writable directory,
 * and the one it used (/var/exp) was created by the dev-time helper script but
 * by nothing in the firmware image — so on a flashed stick every diag-derived
 * metric silently vanished while the /proc ones kept working. A pipe removes
 * the dependency: nothing to create, nothing left behind, and no fixed path
 * for two instances to collide on.
 */
static long run_to_buf(const char *path, char *const argv[],
		       char *buf, unsigned long cap, int timeout_ms)
{
	int fds[2];
	long pid;
	long got;
	int timed_out;

	if (syscall3(__NR_pipe2, (long)fds, 0, 0) < 0)
		return -1;

	pid = syscall3(__NR_fork, 0, 0, 0);
	if (pid < 0) {
		syscall3(__NR_close, fds[0], 0, 0);
		syscall3(__NR_close, fds[1], 0, 0);
		return -1;
	}

	if (pid == 0) {
		syscall3(__NR_close, fds[0], 0, 0);
		syscall3(__NR_dup2, fds[1], 1, 0);	/* stdout */
		syscall3(__NR_dup2, fds[1], 2, 0);	/* stderr, same place */
		if (fds[1] > 2)
			syscall3(__NR_close, fds[1], 0, 0);
		close_inherited();
		syscall3(__NR_execve, (long)path, (long)argv, 0);
		syscall3(__NR_exit, 127, 0, 0);	/* exec failed */
	}

	/* The parent's copy of the write end must go, or the read below never
	 * sees EOF: the pipe stays open as long as any descriptor to it does. */
	syscall3(__NR_close, fds[1], 0, 0);

	/* Drain BEFORE waiting. The other order deadlocks the moment a child
	 * outgrows the pipe buffer: it blocks in write() while we block in
	 * waitpid(). diag's output is a few hundred bytes against 64 KB, so it
	 * would not bite today — which is exactly how it would survive to bite
	 * someone later. */
	got = drain_bounded(fds[0], pid, buf, cap, timeout_ms, &timed_out);
	return timed_out ? -2 : got;	/* -2: distinguishable from "ran, said nothing" */
}

/*
 * Run a command and hand its output to feed() as it comes, for an answer
 * that is read line by line and not worth a buffer of its own: the vendor
 * `omcicli dump srvflow` prints 256 rows, about 18 KB, and the one row in
 * use can be the last.
 *
 * One deadline, timeout_ms from the start, bounds the whole run: every read,
 * and the exit once the child has closed its output, as run_to_buf bounds
 * them. Past it the child is killed and the answer is -2, as from
 * run_to_buf. Otherwise the bytes read, 0 for a child that
 * printed nothing (an exec that failed among them), or -1 when nothing
 * could be started. Without a clock the deadline is a budget of waits of
 * FEED_SLICE_MS, each charged in full, and each wake reads what is already
 * there: still finite, if shorter for a child that writes in many pauses.
 * A wait that ends quiet goes on to the next one while budget is left.
 */
__attribute__((unused))
static long run_to_feed(const char *path, char *const argv[], int timeout_ms,
			void (*feed)(void *ctx, const char *p, unsigned long n),
			void *ctx)
{
	char chunk[512];
	int fds[2];
	long pid, status = 0, got = 0, budget = timeout_ms, wait, ready;
	unsigned long t0 = 0;
	int clock = mono_ms(&t0), eof = 0;

	if (syscall3(__NR_pipe2, (long)fds, 0, 0) < 0)
		return -1;
	pid = syscall3(__NR_fork, 0, 0, 0);
	if (pid < 0) {
		syscall3(__NR_close, fds[0], 0, 0);
		syscall3(__NR_close, fds[1], 0, 0);
		return -1;
	}
	if (pid == 0) {
		syscall3(__NR_close, fds[0], 0, 0);
		syscall3(__NR_dup2, fds[1], 1, 0);	/* stdout */
		syscall3(__NR_dup2, fds[1], 2, 0);	/* stderr, same place */
		if (fds[1] > 2)
			syscall3(__NR_close, fds[1], 0, 0);
		close_inherited();
		syscall3(__NR_execve, (long)path, (long)argv, 0);
		syscall3(__NR_exit, 127, 0, 0);	/* exec failed */
	}
	syscall3(__NR_close, fds[1], 0, 0);

	while (!eof) {
		struct pollfd pfd;
		unsigned long round = 0;

		pfd.fd = fds[0];
		pfd.events = POLLIN;
		pfd.revents = 0;
		wait = deadline_wait(clock, t0, timeout_ms, &budget,
				     clock ? timeout_ms : FEED_SLICE_MS);
		ready = wait ? syscall3(__NR_poll, (long)&pfd, 1, wait) : 0;
		/* With a clock, a wait that ended quiet was the rest of the
		 * deadline, and the run ends here: the next turn would ask the
		 * clock again, and a clock that failed then would hand out the
		 * whole budget a second time. */
		if (!wait || ready < 0 || (!ready && clock)) {
			syscall3(__NR_close, fds[0], 0, 0);
			kill_and_reap(pid);
			return -2;
		}
		/* Without a clock that wait was one slice of the budget, not
		 * the end of it: the next turn takes the next one. */
		if (!ready)
			continue;
		/* This read, and whatever else is there already. */
		do {
			long n = syscall3(__NR_read, fds[0], (long)chunk, sizeof(chunk));

			if (n <= 0) {
				eof = 1;	/* the child is done writing */
				break;
			}
			feed(ctx, chunk, (unsigned long)n);
			got += n;
			round += (unsigned long)n;
			pfd.revents = 0;
		} while (round < FEED_ROUND_MAX &&
			 syscall3(__NR_poll, (long)&pfd, 1, 0) > 0);
	}
	syscall3(__NR_close, fds[0], 0, 0);

	/* Its exit follows at once, unless the child closed its output and
	 * went on waiting: looked for every 20 ms in what is left of the
	 * deadline, then killed like a silent child. ECHILD is a child that is
	 * not ours to wait for any more (the kernel reaped it, as it does when
	 * SIGCHLD was inherited as ignored): it has exited, and its pid is no
	 * longer ours to signal. */
	for (;;) {
		long r = syscall3(__NR_waitpid, pid, (long)&status, WNOHANG);

		if (r == pid || r == -ECHILD)
			return got;
		wait = deadline_wait(clock, t0, timeout_ms, &budget, 20);
		if (!wait)
			break;
		syscall3(__NR_poll, 0, 0, wait);
	}
	kill_and_reap(pid);
	return -2;
}

/*
 * Run one program and feed it a script on stdin, collecting stdout+stderr.
 *
 * This exists because /bin/diag costs ~32 ms per invocation on this CPU almost
 * entirely in its own startup — it links librtk, libmib and libomci_api, and
 * relocating those dwarfs the work. Measured over 20 iterations: 32.5 ms for a
 * single transceiver read, 35.5 ms for `mib dump counter port all`, which emits
 * 5.9 KB and 92 counters. Against 4.0 ms for a bare fork+exec of /bin/true.
 *
 * diag also reads commands from stdin and echoes each one back after its
 * "RTK.0> " prompt, so a whole scrape fits in one invocation: 47.5 ms for eight
 * commands in one fork, against 259.5 ms for the same eight separately. That is
 * 5.5x, and it makes an extra metric cost its own work (1-3 ms) instead of
 * another process startup.
 */
__attribute__((unused))
static long run_script_to_buf(const char *path, char *const argv[],
			      const char *script, char *buf, unsigned long cap,
			      int timeout_ms)
{
	int in[2], out[2];
	long pid;
	long got;
	int timed_out;
	unsigned long wrote = 0, slen = 0;

	while (script[slen])
		slen++;

	if (syscall3(__NR_pipe2, (long)in, 0, 0) < 0)
		return -1;
	if (syscall3(__NR_pipe2, (long)out, 0, 0) < 0) {
		syscall3(__NR_close, in[0], 0, 0);
		syscall3(__NR_close, in[1], 0, 0);
		return -1;
	}

	pid = syscall3(__NR_fork, 0, 0, 0);
	if (pid < 0) {
		syscall3(__NR_close, in[0], 0, 0);
		syscall3(__NR_close, in[1], 0, 0);
		syscall3(__NR_close, out[0], 0, 0);
		syscall3(__NR_close, out[1], 0, 0);
		return -1;
	}

	if (pid == 0) {
		syscall3(__NR_close, in[1], 0, 0);
		syscall3(__NR_close, out[0], 0, 0);
		syscall3(__NR_dup2, in[0], 0, 0);	/* stdin  */
		syscall3(__NR_dup2, out[1], 1, 0);	/* stdout */
		syscall3(__NR_dup2, out[1], 2, 0);	/* stderr, same place */
		if (in[0] > 2)
			syscall3(__NR_close, in[0], 0, 0);
		if (out[1] > 2)
			syscall3(__NR_close, out[1], 0, 0);
		close_inherited();
		syscall3(__NR_execve, (long)path, (long)argv, 0);
		syscall3(__NR_exit, 127, 0, 0);		/* exec failed */
	}

	syscall3(__NR_close, in[0], 0, 0);
	syscall3(__NR_close, out[1], 0, 0);

	/* Write the whole script, THEN close stdin, before reading a byte. Safe
	 * only because the script is a few hundred bytes against a 64 KB pipe
	 * buffer, so it cannot block waiting for a reader. The child does not
	 * start printing until it has read a command anyway, but the ordering is
	 * what makes that irrelevant: get the input in, signal EOF, then drain.
	 * Without the close, diag waits for more commands and never exits. */
	while (wrote < slen) {
		long n = syscall3(__NR_write, in[1], (long)(script + wrote),
				  slen - wrote);

		if (n <= 0)
			break;
		wrote += (unsigned long)n;
	}
	syscall3(__NR_close, in[1], 0, 0);

	/* Drain before waiting, for the same reason run_to_buf does: the other
	 * order deadlocks as soon as the child outgrows the pipe buffer. Here
	 * that is a live risk rather than a theoretical one — the mib counter
	 * dump alone is 5.9 KB. Bounded the same way: a diag that hangs (killed
	 * driver, wedged ioctl) must not take the whole exporter down with it. */
	got = drain_bounded(out[0], pid, buf, cap, timeout_ms, &timed_out);
	return timed_out ? -2 : got;
}

#endif /* ODI_SYSCALL_H */
