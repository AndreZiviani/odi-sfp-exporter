/*
 * reap_abandoned() (src/syscall.h) under qemu-user: it waits for the pids
 * kill_and_reap() gave up on, and for no others. A child stuck in a driver
 * cannot be made to outlive the SIGKILL here, so the table is seeded by hand
 * with the pids a given-up child would have left in it.
 *
 *   A  exited, in the table: the sweep reaps it (a later waitpid says ECHILD)
 *   B  still running, in the table: the sweep leaves it, and its status is
 *      still there to be collected once it exits
 *   C  exited, not in the table: the sweep does not touch it, which a
 *      waitpid(-1) would have
 *   D  abandon_pid() takes a free slot: a pid still stuck stays in the table
 *      however many others are abandoned and reaped after it, and with all
 *      16 slots in use a new pid still gets in
 *
 * Run by `make reap-test`, inside the toolchain image; exit 0 on pass.
 */
#include "../src/syscall.h"

static int failures;

static void check(int ok, const char *what)
{
	put(ok ? "ok    " : "FAIL  ");
	put(what);
	put("\n");
	if (!ok)
		failures++;
}

/* A child that exits after ms (0: at once). */
static long child(int ms)
{
	long pid = syscall3(__NR_fork, 0, 0, 0);

	if (pid == 0) {
		if (ms)
			syscall3(__NR_poll, 0, 0, ms);
		syscall3(__NR_exit, 0, 0, 0);
	}
	return pid;
}

static long wnohang(long pid)
{
	long status = 0;

	return syscall3(__NR_waitpid, pid, (long)&status, WNOHANG);
}

int main(void)
{
	long a = child(0), b = child(800), c = child(0);

	abandoned_pids[0] = a;
	abandoned_pids[1] = b;
	syscall3(__NR_poll, 0, 0, 300);	/* A and C are zombies now */

	reap_abandoned();
	check(abandoned_pids[0] == 0, "an exited pid is dropped from the table");
	check(abandoned_pids[1] == b, "a running pid stays in the table");
	check(wnohang(a) == -ECHILD, "the exited pid was reaped by the sweep");
	check(wnohang(b) == 0, "the running child is still ours to wait for");
	check(wnohang(c) == c, "a child outside the table keeps its status");

	syscall3(__NR_poll, 0, 0, 800);	/* B exits */
	reap_abandoned();
	check(abandoned_pids[1] == 0, "the pid is dropped once it has exited");
	check(wnohang(b) == -ECHILD, "and was reaped by the sweep");

	/* D: x stays stuck in slot 0 while 20 more pids come and go. */
	{
		long x = child(2500);
		long ex[ABANDONED_MAX], extra;
		unsigned long i, used = 0;
		int kept = 1;

		for (i = 0; i < ABANDONED_MAX; i++)
			abandoned_pids[i] = 0;
		abandon_pid(x);
		for (i = 0; i < 20; i++) {
			long p = child(0);

			abandon_pid(p);
			syscall3(__NR_poll, 0, 0, 30);
			reap_abandoned();
			kept = kept && abandoned_pids[0] == x;
		}
		check(kept, "a pid still stuck stays in the table while 20 others come and go");

		/* The table full of running children, then one more. */
		for (i = 0; i < ABANDONED_MAX; i++)
			abandoned_pids[i] = 0;
		for (i = 0; i < ABANDONED_MAX; i++) {
			ex[i] = child(1500);
			abandon_pid(ex[i]);
		}
		extra = child(1500);
		abandon_pid(extra);
		for (i = 0; i < ABANDONED_MAX; i++)
			used += abandoned_pids[i] != 0;
		check(used == ABANDONED_MAX, "a full table stays at 16 pids");
		for (i = 0, kept = 0; i < ABANDONED_MAX; i++)
			kept = kept || abandoned_pids[i] == extra;
		check(kept, "and the new pid is in it");

		/* All of them exit; the sweep empties the table. */
		syscall3(__NR_poll, 0, 0, 2800);
		reap_abandoned();
		for (i = 0, used = 0; i < ABANDONED_MAX; i++)
			used += abandoned_pids[i] != 0;
		check(used == 0, "every pid that exited is gone from the table");
	}

	return failures ? 1 : 0;
}
