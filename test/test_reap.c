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

	return failures ? 1 : 0;
}
