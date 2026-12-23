/*
 * Copyright 2026, Cosmoe Project.
 * Distributed under the terms of the MIT License.
 */

// Exercise the cancellation interleaving while holding the implementation's
// mutex, so slot reuse happens before the cleanup handler can run.
#include "../../../system/kernel/sem.cpp"

static bool
test_cleanup(bool reuse)
{
	sem_id id = create_sem(0, "cancel cleanup");
	if (id < 0)
		return false;

	sem_waiter waiter = {};
	if (pthread_cond_init(&waiter.condition, NULL) != 0) {
		delete_sem(id);
		return false;
	}
	waiter.count = 1;
	waiter.status = SEM_WAITING;

	pthread_mutex_lock(&sem_table_lock);
	cosmoe_sem& sem = sem_table[id];
	sem.head = sem.tail = &waiter;
	sem.waiter_count = 1;
	sem.waiting_count = 1;
	sem_wait_context context = { id, &waiter, sem.generation };
	sem.count = 1;
	wake_waiters(sem);
	pthread_mutex_unlock(&sem_table_lock);

	bool overflowRejected = reuse || release_sem_etc(id,
		std::numeric_limits<int32>::max(), 0) == B_BAD_VALUE;
	if (reuse) {
		delete_sem(id);
		if (create_sem(0, "replacement") != id) {
			pthread_cond_destroy(&waiter.condition);
			return false;
		}
	}

	pthread_mutex_lock(&sem_table_lock);
	sem_wait_cancelled(&context);

	int32 count;
	bool success = overflowRejected && get_sem_count(id, &count) == B_OK
		&& count == (reuse ? 0 : 1);
	delete_sem(id);
	return success;
}

int
main()
{
	bool same = test_cleanup(false);
	bool reused = test_cleanup(true);
	printf("cancellation returns a live grant: %s\n", same ? "pass" : "FAIL");
	printf("cancellation ignores a reused slot: %s\n", reused ? "pass" : "FAIL");
	return same && reused ? 0 : 1;
}
