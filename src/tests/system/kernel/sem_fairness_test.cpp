/*
 * Copyright 2026, Hokku contributors.
 * Distributed under the terms of the MIT License.
 *
 * Semaphores hand their count to waiting threads in order, as on Haiku: a
 * thread that releases and acquires again in a loop (a looper between
 * messages) can't keep a waiting thread out. Also checks the paths that
 * leave the queue early: timeouts, kill_thread() and delete_sem().
 */

#include <stdio.h>
#include <atomic>
#include <limits>

#include <OS.h>

static int sFailures = 0;

static void
check(bool success, const char* what)
{
	if (!success)
		sFailures++;
	printf("  %s: %s\n", what, success ? "pass" : "FAIL");
}


// Holds the semaphore as a busy looper holds its lock: for a while (a
// message), then releases it and takes it straight back, again and again
static sem_id sLock;
static std::atomic<bool> sStop(false);

static bool
wait_for_count(sem_id sem, int32 expected)
{
	bigtime_t deadline = system_time() + 2000000;
	int32 count;
	do {
		if (get_sem_count(sem, &count) == B_OK && count == expected)
			return true;
		snooze(1000);
	} while (system_time() < deadline);
	return false;
}

static int32
hog_thread(void*)
{
	acquire_sem(sLock);
	while (!sStop) {
		bigtime_t until = system_time() + 200;
		while (system_time() < until)
			;
		release_sem(sLock);
		acquire_sem(sLock);
	}
	release_sem(sLock);
	return 0;
}


static void
fairness_test()
{
	printf("fairness: a waiter gets in while another thread loops on the sem\n");
	sLock = create_sem(1, "fairness");
	sStop.store(false);
	thread_id hog = spawn_thread(hog_thread, "hog", B_NORMAL_PRIORITY, NULL);
	resume_thread(hog);
	snooze(20000);

	int got = 0, timedOut = 0;
	bigtime_t worst = 0;
	for (int i = 0; i < 50; i++) {
		bigtime_t start = system_time();
		if (acquire_sem_etc(sLock, 1, B_RELATIVE_TIMEOUT, 2000000) == B_OK) {
			got++;
			release_sem(sLock);
		} else
			timedOut++;
		bigtime_t waited = system_time() - start;
		if (waited > worst)
			worst = waited;
	}
	printf("  got it %d of 50 times, longest wait %lld us\n", got,
		(long long)worst);
	check(timedOut == 0, "never timed out");

	sStop.store(true);
	status_t result;
	wait_for_thread(hog, &result);
	delete_sem(sLock);
}


static sem_id sOrder;
static int32 sOrderLog[3];
static int32 sOrderCount;

static int32
order_thread(void* data)
{
	if (acquire_sem(sOrder) == B_OK)
		sOrderLog[atomic_add(&sOrderCount, 1)] = (int32)(addr_t)data;
	return 0;
}


static void
order_test()
{
	printf("order: waiters are woken in the order they came\n");
	sOrder = create_sem(0, "order");
	sOrderCount = 0;
	thread_id threads[3];
	for (int i = 0; i < 3; i++) {
		threads[i] = spawn_thread(order_thread, "order", B_NORMAL_PRIORITY,
			(void*)(addr_t)i);
		resume_thread(threads[i]);
		check(wait_for_count(sOrder, -(i + 1)), "waiter queued");
	}
	for (int i = 0; i < 3; i++) {
		release_sem(sOrder);
		bigtime_t deadline = system_time() + 2000000;
		while (atomic_add(&sOrderCount, 0) < i + 1
			&& system_time() < deadline)
			snooze(1000);
	}
	status_t result;
	for (int i = 0; i < 3; i++)
		wait_for_thread(threads[i], &result);
	check(sOrderCount == 3 && sOrderLog[0] == 0 && sOrderLog[1] == 1
		&& sOrderLog[2] == 2, "first come, first served");
	delete_sem(sOrder);
}


static sem_id sBig;

static int32
big_waiter_thread(void*)
{
	// Waits for more than will come, then times out
	return acquire_sem_etc(sBig, 5, B_RELATIVE_TIMEOUT, 500000);
}


static int32
small_waiter_thread(void*)
{
	return acquire_sem_etc(sBig, 1, B_RELATIVE_TIMEOUT, 2000000);
}


static void
timeout_head_test()
{
	printf("timeout: a waiter that times out lets the ones behind it in\n");
	sBig = create_sem(0, "big");
	thread_id big = spawn_thread(big_waiter_thread, "big", B_NORMAL_PRIORITY,
		NULL);
	resume_thread(big);
	check(wait_for_count(sBig, -5), "big waiter queued");
	thread_id small = spawn_thread(small_waiter_thread, "small",
		B_NORMAL_PRIORITY, NULL);
	resume_thread(small);
	check(wait_for_count(sBig, -6), "small waiter queued");

	// Not enough for the first waiter, so the second waits behind it
	release_sem(sBig);
	int32 count;
	get_sem_count(sBig, &count);
	check(count == 1 - 6, "count is what's there less what's waited for");
	check(acquire_sem_etc(sBig, 1, B_RELATIVE_TIMEOUT, 0) == B_WOULD_BLOCK,
		"a new acquirer cannot bypass the queue");

	status_t bigResult, smallResult;
	wait_for_thread(big, &bigResult);
	wait_for_thread(small, &smallResult);
	check(bigResult == B_TIMED_OUT, "the big waiter timed out");
	check(smallResult == B_OK, "the small waiter acquired the count");
	get_sem_count(sBig, &count);
	check(count == 0, "count is back to 0");
	delete_sem(sBig);
}


static sem_id sKill;

static int32
blocked_thread(void*)
{
	acquire_sem(sKill);
	return 0;
}


static void
kill_test()
{
	printf("kill: a killed waiter leaves the queue\n");
	sKill = create_sem(0, "kill");
	thread_id blocked = spawn_thread(blocked_thread, "blocked",
		B_NORMAL_PRIORITY, NULL);
	resume_thread(blocked);
	check(wait_for_count(sKill, -1), "waiter queued");
	kill_thread(blocked);

	int32 count;
	check(get_sem_count(sKill, &count) == B_OK && count == 0,
		"no waiter left behind");
	release_sem(sKill);
	check(acquire_sem_etc(sKill, 1, B_RELATIVE_TIMEOUT, 100000) == B_OK,
		"the count goes to the next thread");
	delete_sem(sKill);
}


static sem_id sDeleted;

static int32
deleted_waiter_thread(void*)
{
	return acquire_sem(sDeleted);
}


static void
delete_test()
{
	printf("delete: waiters return B_BAD_SEM_ID at once\n");
	sDeleted = create_sem(0, "deleted");
	thread_id threads[3];
	for (int i = 0; i < 3; i++) {
		threads[i] = spawn_thread(deleted_waiter_thread, "deleted",
			B_NORMAL_PRIORITY, NULL);
		resume_thread(threads[i]);
	}
	check(wait_for_count(sDeleted, -3), "waiters queued");
	delete_sem(sDeleted);
	bool allBad = true;
	for (int i = 0; i < 3; i++) {
		status_t result;
		wait_for_thread(threads[i], &result);
		allBad &= result == B_BAD_SEM_ID;
	}
	check(allBad, "all got B_BAD_SEM_ID");
}


static void
absolute_timeout_test()
{
	printf("absolute timeout: waits until the system_time() given\n");
	sem_id sem = create_sem(0, "absolute");
	bigtime_t start = system_time();
	status_t result = acquire_sem_etc(sem, 1, B_ABSOLUTE_TIMEOUT,
		start + 50000);
	bigtime_t waited = system_time() - start;
	check(result == B_TIMED_OUT, "timed out");
	check(waited >= 45000, "not before the deadline");
	check(acquire_sem_etc(sem, 1, B_ABSOLUTE_REAL_TIME_TIMEOUT, -1)
		== B_TIMED_OUT, "negative real-time deadline times out");
	int32 count;
	check(get_sem_count(sem, &count) == B_OK && count == 0,
		"semaphore remains usable after a past deadline");
	delete_sem(sem);
}

struct waiter_args {
	sem_id sem;
	int32 count;
	uint32 flags;
	bigtime_t timeout;
};

static int32
count_waiter_thread(void* data)
{
	waiter_args* args = (waiter_args*)data;
	return acquire_sem_etc(args->sem, args->count, args->flags, args->timeout);
}


static void
release_flags_test()
{
	printf("release flags\n");
	sem_id sem = create_sem(0, "flags");
	release_sem_etc(sem, 2, B_RELEASE_IF_WAITING_ONLY);
	int32 count;
	get_sem_count(sem, &count);
	check(count == 0, "B_RELEASE_IF_WAITING_ONLY adds nothing with no waiter");
	release_sem_etc(sem, 0, B_RELEASE_ALL);
	get_sem_count(sem, &count);
	check(count == 0, "B_RELEASE_ALL adds nothing with no waiter");

	waiter_args args = { sem, 5, 0, 0 };
	thread_id waiter = spawn_thread(count_waiter_thread, "flag waiter",
		B_NORMAL_PRIORITY, &args);
	resume_thread(waiter);
	check(wait_for_count(sem, -5), "flag waiter queued");
	check(release_sem_etc(sem, 2, B_RELEASE_IF_WAITING_ONLY) == B_OK,
		"partial release succeeds");
	check(wait_for_count(sem, -3), "partial release is retained");
	check(release_sem_etc(sem, 9, B_RELEASE_IF_WAITING_ONLY) == B_OK,
		"surplus release succeeds");
	status_t result;
	wait_for_thread(waiter, &result);
	check(result == B_OK, "flag waiter acquired its count");
	check(get_sem_count(sem, &count) == B_OK && count == 0,
		"surplus is discarded");

	waiter_args smallArgs = { sem, 1, 0, 0 };
	thread_id bigWaiter = spawn_thread(count_waiter_thread, "big flag waiter",
		B_NORMAL_PRIORITY, &args);
	resume_thread(bigWaiter);
	check(wait_for_count(sem, -5), "big release-all waiter queued");
	thread_id smallWaiter = spawn_thread(count_waiter_thread,
		"small flag waiter", B_NORMAL_PRIORITY, &smallArgs);
	resume_thread(smallWaiter);
	check(wait_for_count(sem, -6), "small release-all waiter queued");
	check(release_sem_etc(sem, 0, B_RELEASE_ALL) == B_OK,
		"release all succeeds");
	status_t bigResult, smallResult;
	wait_for_thread(bigWaiter, &bigResult);
	wait_for_thread(smallWaiter, &smallResult);
	check(bigResult == B_OK && smallResult == B_OK,
		"release all satisfies every waiter");
	check(get_sem_count(sem, &count) == B_OK && count == 0,
		"release all leaves no surplus");
	delete_sem(sem);
}

static void
overflow_test()
{
	printf("count overflow\n");
	const int32 maximum = std::numeric_limits<int32>::max();
	sem_id sem = create_sem(maximum, "overflow");
	int32 count;
	check(release_sem(sem) == B_BAD_VALUE, "overflowing release fails");
	check(get_sem_count(sem, &count) == B_OK && count == maximum,
		"overflowing release preserves count");
	delete_sem(sem);

	sem = create_sem(0, "waiting overflow");
	waiter_args args = { sem, maximum, 0, 0 };
	thread_id waiter = spawn_thread(count_waiter_thread, "large waiter",
		B_NORMAL_PRIORITY, &args);
	resume_thread(waiter);
	check(wait_for_count(sem, -maximum), "large waiter queued");
	check(acquire_sem_etc(sem, 2, B_RELATIVE_TIMEOUT, 100000)
		== B_BAD_VALUE, "unrepresentable waiting count fails");
	check(release_sem_etc(sem, 0, B_RELEASE_ALL) == B_OK,
		"release all handles a large wait");
	status_t result;
	wait_for_thread(waiter, &result);
	check(result == B_OK, "large waiter acquired its count");
	check(get_sem_count(sem, &count) == B_OK && count == 0,
		"large wait leaves a valid count");
	check(release_sem_etc(sem, maximum, 0) == B_OK
		&& get_sem_count(sem, &count) == B_OK && count == maximum,
		"completed grants no longer reserve count");
	delete_sem(sem);
}

static void
long_timeout_test()
{
	sem_id sem = create_sem(0, "long timeout");
	waiter_args args = { sem, 1, B_RELATIVE_TIMEOUT, B_INFINITE_TIMEOUT - 1 };
	thread_id waiter = spawn_thread(count_waiter_thread, "long timeout",
		B_NORMAL_PRIORITY, &args);
	resume_thread(waiter);
	check(wait_for_count(sem, -1), "large finite timeout remains waiting");
	release_sem(sem);
	status_t result;
	wait_for_thread(waiter, &result);
	check(result == B_OK, "large finite timeout can be released");
	delete_sem(sem);
}


int
main()
{
	fairness_test();
	order_test();
	timeout_head_test();
	kill_test();
	delete_test();
	absolute_timeout_test();
	release_flags_test();
	overflow_test();
	long_timeout_test();
	printf("sem_fairness_test: failures=%d\n", sFailures);
	return sFailures == 0 ? 0 : 1;
}
