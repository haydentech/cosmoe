/*
 * Copyright 2004-2026, Bill Hayden
 * Copyright 2008-2011, Ingo Weinhold, ingo_weinhold@gmx.de.
 * Copyright 2002-2010, Axel Dörfler, axeld@pinc-software.de.
 * Distributed under the terms of the MIT License.
 *
 * Copyright 2001, Travis Geiselbrecht. All rights reserved.
 * Distributed under the terms of the NewOS License.
 */


/*

Semaphores for thread-only use, each one a count and a FIFO queue of waiting
threads, all under one mutex. As on Haiku, a release hands the count to the
threads at the head of the queue, and a thread acquires straight away only
when no one is waiting: a thread that releases and acquires again in a loop
(a looper between messages) can't keep a waiting thread out. POSIX semaphores
don't queue their waiters, which let it.

*/

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <limits>

#include <OS.h>

#include <errno.h>
#include <time.h>

// Platform-specific system headers
#ifdef _WIN32
	#include <process.h>  // For getpid()
#else
	#include <unistd.h>   // For getpid() on POSIX
#endif

//#define TRACE_SEM
#ifdef TRACE_SEM
#	define TRACE(x) printf x
#else
#	define TRACE(x) ;
#endif

#define MAX_SEMS 4096

// Still waiting; otherwise the result of the wait
#define SEM_WAITING 1

// A wait_for_objects() caller watching a semaphore, on its stack: a byte is
// written to fd when the semaphore is released or deleted
struct sem_watcher {
	sem_watcher* next;
	int fd;
};

// A thread blocked in acquire_sem_etc(), on its own stack
struct sem_waiter {
	sem_waiter* next;
	sem_waiter* previous;
	pthread_cond_t condition;
	int32 count;
	status_t status;
};

// Internal semaphore structure
struct cosmoe_sem {
	int32 count;			// available now
	char name[B_OS_NAME_LENGTH];
	team_id owner;
	bool in_use;
	sem_waiter* head;		// oldest waiter
	sem_waiter* tail;
	int32 waiter_count;		// threads waiting
	int64 waiting_count;	// the count they wait for, together
	int64 granted_count;	// grants not yet returned from acquire
	uint64 generation;
	sem_watcher* watchers;
};

static struct cosmoe_sem sem_table[MAX_SEMS];
static pthread_mutex_t sem_table_lock = PTHREAD_MUTEX_INITIALIZER;

static status_t construct_sem_timeout(struct timespec* tmout,
								  uint32 flags,
								  bigtime_t raw_timeout);


// The count as Haiku reports it: negative while threads wait
static int32
reported_count(const cosmoe_sem& sem)
{
	return sem.waiter_count > 0 ? (int32)(sem.count - sem.waiting_count)
		: sem.count;
}


// Call with sem_table_lock held
static void
dequeue_waiter(cosmoe_sem& sem, sem_waiter* waiter)
{
	if (waiter->previous != NULL)
		waiter->previous->next = waiter->next;
	else
		sem.head = waiter->next;
	if (waiter->next != NULL)
		waiter->next->previous = waiter->previous;
	else
		sem.tail = waiter->previous;
	waiter->next = waiter->previous = NULL;
	sem.waiter_count--;
	sem.waiting_count -= waiter->count;
}


// Call with sem_table_lock held
static void
notify_watchers(cosmoe_sem& sem)
{
#ifndef _WIN32
	for (sem_watcher* watcher = sem.watchers; watcher != NULL;
			watcher = watcher->next) {
		char byte = 0;
		// Full means it's already awake
		(void)write(watcher->fd, &byte, 1);
	}
#endif
}


// Hands the count to the waiters at the head of the queue, in order, as long
// as it covers what the first one waits for. Call with sem_table_lock held.
static void
wake_waiters(cosmoe_sem& sem)
{
	while (sem.head != NULL && sem.head->count <= sem.count) {
		sem_waiter* waiter = sem.head;
		sem.count -= waiter->count;
		sem.granted_count += waiter->count;
		dequeue_waiter(sem, waiter);
		waiter->status = B_OK;
		pthread_cond_signal(&waiter->condition);
	}
}


sem_id create_sem_etc(int32 count,
					  const char *name,
					  team_id owner)
{
	TRACE(("create_sem_etc: enter\n"));

	if (count < 0)
		return B_BAD_VALUE;

	pthread_mutex_lock(&sem_table_lock);

	// Find a free slot
	sem_id id = -1;
	for (int i = 0; i < MAX_SEMS; i++) {
		if (!sem_table[i].in_use) {
			id = i;
			break;
		}
	}

	if (id == -1) {
		pthread_mutex_unlock(&sem_table_lock);
		TRACE(("create_sem_etc(): no free semaphore slots\n"));
		return B_NO_MORE_SEMS;
	}

	// Set up metadata
	cosmoe_sem& sem = sem_table[id];
	sem.in_use = true;
	sem.count = count;
	sem.owner = owner;
	sem.head = sem.tail = NULL;
	sem.waiter_count = 0;
	sem.waiting_count = 0;
	sem.granted_count = 0;
	sem.generation++;
	sem.watchers = NULL;
	if (name) {
		strncpy(sem.name, name, B_OS_NAME_LENGTH - 1);
		sem.name[B_OS_NAME_LENGTH - 1] = '\0';
	} else {
		strcpy(sem.name, "unnamed sem");
	}

	pthread_mutex_unlock(&sem_table_lock);

	TRACE(("create_sem_etc(): created sem %d\n", id));
	return id;
}


sem_id create_sem(int32 count,
				  const char *name)
{
	return create_sem_etc(count, name, getpid());
}


status_t delete_sem(sem_id id)
{
	return delete_sem_etc(id, 0, false);
}


status_t delete_sem_etc(sem_id id,
						status_t return_code,
						bool interrupted)
{
	TRACE(("delete_sem_etc(%ld): enter\n", id));

	if (id < 0 || id >= MAX_SEMS)
		return B_BAD_SEM_ID;

	pthread_mutex_lock(&sem_table_lock);

	cosmoe_sem& sem = sem_table[id];
	if (!sem.in_use) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_SEM_ID;
	}

	// Waiters return B_BAD_SEM_ID; each wakes on its own condition, so
	// nothing is left for them to touch once they run
	sem.in_use = false;
	while (sem.head != NULL) {
		sem_waiter* waiter = sem.head;
		dequeue_waiter(sem, waiter);
		waiter->status = B_BAD_SEM_ID;
		pthread_cond_signal(&waiter->condition);
	}
	notify_watchers(sem);
	sem.watchers = NULL;

	pthread_mutex_unlock(&sem_table_lock);

	return B_OK;
}


status_t acquire_sem(sem_id id)
{
	return acquire_sem_etc(id, 1, 0, 0);
}


struct sem_wait_context {
	sem_id id;
	sem_waiter* waiter;
	uint64 generation;
};


// Runs when a waiting thread is cancelled (kill_thread()): pthread_cond_wait()
// returns to it with the mutex held. Gives back what it was granted, takes it
// out of the queue and unlocks.
static void
sem_wait_cancelled(void* data)
{
	sem_wait_context* context = (sem_wait_context*)data;
	cosmoe_sem& sem = sem_table[context->id];
	sem_waiter* waiter = context->waiter;
	if (waiter->status == SEM_WAITING) {
		dequeue_waiter(sem, waiter);
		wake_waiters(sem);
	} else if (waiter->status == B_OK && sem.in_use
		&& sem.generation == context->generation) {
		sem.granted_count -= waiter->count;
		sem.count += waiter->count;
		wake_waiters(sem);
		if (sem.count > 0)
			notify_watchers(sem);
	}
	pthread_mutex_unlock(&sem_table_lock);
	pthread_cond_destroy(&waiter->condition);
}


status_t acquire_sem_etc(sem_id id,
						 int32 count,
						 uint32 flags,
						 bigtime_t timeout)
{
	struct timespec tmout;

	TRACE(("acquire_sem_etc(%ld): enter\n", id));

	if (id < 0 || id >= MAX_SEMS)
		return B_BAD_SEM_ID;

	pthread_mutex_lock(&sem_table_lock);

	cosmoe_sem& sem = sem_table[id];
	if (!sem.in_use) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_SEM_ID;
	}

	if (count <= 0
		|| (flags & (B_RELATIVE_TIMEOUT | B_ABSOLUTE_TIMEOUT))
			== (B_RELATIVE_TIMEOUT | B_ABSOLUTE_TIMEOUT)) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_VALUE;
	}

	// Only when no one is waiting, or a thread could pass the queue
	if (sem.head == NULL && sem.count >= count) {
		sem.count -= count;
		pthread_mutex_unlock(&sem_table_lock);
		return B_OK;
	}

	// Check if timeout is requested and not infinite
	bool has_timeout = (flags & (B_RELATIVE_TIMEOUT | B_ABSOLUTE_TIMEOUT))
	                   && (timeout != B_INFINITE_TIMEOUT);

	if (has_timeout && timeout <= 0 && (flags & B_RELATIVE_TIMEOUT)) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_WOULD_BLOCK;
	}
	if (has_timeout && timeout < 0 && (flags & B_ABSOLUTE_TIMEOUT)) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_TIMED_OUT;
	}
	if (has_timeout) {
		status_t status = construct_sem_timeout(&tmout, flags, timeout);
		if (status != B_OK) {
			pthread_mutex_unlock(&sem_table_lock);
			return status;
		}
	}

	if ((int64)sem.count - sem.waiting_count - count
		< std::numeric_limits<int32>::min()) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_VALUE;
	}

	sem_waiter waiter;
	if (pthread_cond_init(&waiter.condition, NULL) != 0) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_NO_MEMORY;
	}
	waiter.count = count;
	waiter.status = SEM_WAITING;
	waiter.next = NULL;
	waiter.previous = sem.tail;
	if (sem.tail != NULL)
		sem.tail->next = &waiter;
	else
		sem.head = &waiter;
	sem.tail = &waiter;
	sem.waiter_count++;
	sem.waiting_count += count;

	sem_wait_context context = { id, &waiter, sem.generation };
	pthread_cleanup_push(sem_wait_cancelled, &context);

	while (waiter.status == SEM_WAITING) {
		int err = has_timeout
			? pthread_cond_timedwait(&waiter.condition, &sem_table_lock, &tmout)
			: pthread_cond_wait(&waiter.condition, &sem_table_lock);
		if (err != 0 && waiter.status == SEM_WAITING) {
			dequeue_waiter(sem, &waiter);
			// It may have been the one holding the others up
			wake_waiters(sem);
			waiter.status = err == ETIMEDOUT ? B_TIMED_OUT : B_ERROR;
		}
	}

	pthread_cleanup_pop(0);

	status_t status = waiter.status;
	if (status == B_OK && sem.in_use && sem.generation == context.generation)
		sem.granted_count -= count;
	pthread_mutex_unlock(&sem_table_lock);
	pthread_cond_destroy(&waiter.condition);

	return status;
}


status_t
release_sem(sem_id id)
{
	return release_sem_etc(id, 1, 0);
}


status_t
release_sem_etc(sem_id id, int32 count, uint32 flags)
{
	TRACE(("release_sem_etc(%ld): enter\n", id));

	if (id < 0 || id >= MAX_SEMS)
		return B_BAD_SEM_ID;

	pthread_mutex_lock(&sem_table_lock);

	cosmoe_sem& sem = sem_table[id];
	if (!sem.in_use) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_SEM_ID;
	}

	int64 releaseCount = count;
	if ((flags & B_RELEASE_ALL) != 0) {
		// Enough for every waiter; nothing when there's none
		releaseCount = sem.waiting_count - sem.count;
		if (releaseCount < 0)
			releaseCount = 0;
	} else if (count <= 0) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_VALUE;
	} else if ((flags & B_RELEASE_IF_WAITING_ONLY) != 0) {
		int64 needed = sem.waiting_count - sem.count;
		if (needed < 0)
			needed = 0;
		if (releaseCount > needed)
			releaseCount = needed;
	}

	// A pending grant may still be returned by cancellation.
	if ((int64)sem.count + sem.granted_count + releaseCount
		> std::numeric_limits<int32>::max()) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_VALUE;
	}

	sem.count += (int32)releaseCount;
	wake_waiters(sem);
	if (sem.count > 0)
		notify_watchers(sem);

	pthread_mutex_unlock(&sem_table_lock);

	return B_OK;
}


status_t
get_sem_count(sem_id id, int32 *_count)
{
	TRACE(("get_sem_count(%ld): enter\n", id));

	if (id < 0 || id >= MAX_SEMS)
		return B_BAD_SEM_ID;

	if (_count == NULL)
		return B_BAD_VALUE;

	pthread_mutex_lock(&sem_table_lock);

	if (!sem_table[id].in_use) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_SEM_ID;
	}

	*_count = reported_count(sem_table[id]);

	pthread_mutex_unlock(&sem_table_lock);

	return B_OK;
}


/*!	Called by the get_sem_info() macro. */
status_t
_get_sem_info(sem_id id, struct sem_info *info, size_t size)
{
	TRACE(("_get_sem_info(%ld): enter\n", id));

	if (id < 0 || id >= MAX_SEMS)
		return B_BAD_SEM_ID;
	
	pthread_mutex_lock(&sem_table_lock);
	
	if (!sem_table[id].in_use) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_SEM_ID;
	}
	
	if (info == NULL || size != sizeof(sem_info)) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_VALUE;
	}

	info->sem = id;
	info->team = sem_table[id].owner;
	strncpy(info->name, sem_table[id].name, B_OS_NAME_LENGTH - 1);
	info->name[B_OS_NAME_LENGTH - 1] = '\0';
	
	info->count = reported_count(sem_table[id]);
	info->latest_holder	= 0;
	
	pthread_mutex_unlock(&sem_table_lock);
	
	return B_OK;
}


/*!	Called by the get_next_sem_info() macro. */
status_t
_get_next_sem_info(team_id teamID, int32 *_cookie, struct sem_info *info,
	size_t size)
{
	int32 slot = *_cookie;
	
	TRACE(("_get_next_sem_info(): enter, cookie=%d\n", slot));
	
	// Validate team_id (must be non-negative, 0 means current team)
	if (teamID < 0)
		return B_BAD_TEAM_ID;
	
	if (slot < 0)
		slot = 0;
	
	pthread_mutex_lock(&sem_table_lock);
	
	// Find the next valid semaphore
	while (slot < MAX_SEMS) {
		if (sem_table[slot].in_use) {
			// Found one, fill in the info directly (can't call _get_sem_info - would deadlock)
			if (info != NULL && size == sizeof(sem_info)) {
				info->sem = slot;
				info->team = sem_table[slot].owner;
				strncpy(info->name, sem_table[slot].name, B_OS_NAME_LENGTH - 1);
				info->name[B_OS_NAME_LENGTH - 1] = '\0';
				
				info->count = reported_count(sem_table[slot]);
				info->latest_holder = 0;
				
				*_cookie = slot + 1;  // Move to next slot for next call
				pthread_mutex_unlock(&sem_table_lock);
				return B_OK;
			}
		}
		slot++;
	}
	
	pthread_mutex_unlock(&sem_table_lock);
	
	return B_BAD_VALUE;  // No more semaphores
}


/* kinda useless in Cosmoe on Wayland, but kept for compatibility */
status_t
set_sem_owner(sem_id id, team_id newTeamID)
{
	TRACE(("set_sem_owner(%ld): enter\n", id));

	if (id < 0 || id >= MAX_SEMS)
		return B_BAD_SEM_ID;
	
	// Validate team_id (must be positive, or B_SYSTEM_TEAM which is 1)
	if (newTeamID < 0)
		return B_BAD_TEAM_ID;
	
	pthread_mutex_lock(&sem_table_lock);
	
	if (!sem_table[id].in_use) {
		pthread_mutex_unlock(&sem_table_lock);
		return B_BAD_SEM_ID;
	}
	
	sem_table[id].owner = newTeamID;
	
	pthread_mutex_unlock(&sem_table_lock);
	
	return B_OK;
}


status_t construct_sem_timeout(struct timespec* ts, uint32 flags,
	bigtime_t timeout)
{
	int64 seconds;
	long nanoseconds;
	if ((flags & B_ABSOLUTE_TIMEOUT) && (flags & B_TIMEOUT_REAL_TIME_BASE)) {
		seconds = timeout / 1000000LL;
		nanoseconds = (timeout % 1000000LL) * 1000L;
	} else {
		if (flags & B_ABSOLUTE_TIMEOUT) {
			bigtime_t now = system_time();
			timeout = timeout <= now ? 0 : timeout - now;
		}
		struct timespec now;
		if (clock_gettime(CLOCK_REALTIME, &now) != 0)
			return B_ERROR;
		seconds = (int64)now.tv_sec + timeout / 1000000LL;
		nanoseconds = now.tv_nsec + (timeout % 1000000LL) * 1000L;
		if (nanoseconds >= 1000000000L) {
			seconds++;
			nanoseconds -= 1000000000L;
		}
	}

	if (seconds > std::numeric_limits<time_t>::max()) {
		ts->tv_sec = std::numeric_limits<time_t>::max();
		ts->tv_nsec = 999999999L;
	} else {
		ts->tv_sec = (time_t)seconds;
		ts->tv_nsec = nanoseconds;
	}
	return B_OK;
}


static int dump_sem_list(void)
{
	int count = 0;

	pthread_mutex_lock(&sem_table_lock);
	
	for (int id = 0; id < MAX_SEMS; id++) 
	{
		if (sem_table[id].in_use)
		{
			printf("id: %d\t\tcount: %d\t\tname: %s\n", id,
				(int)reported_count(sem_table[id]), sem_table[id].name);
			count++;
		}
	}
	
	pthread_mutex_unlock(&sem_table_lock);
	
	return count;
}


static void dump_sem(int id)
{
	if (id < 0 || id >= MAX_SEMS)
	{
		printf("A semaphore with that ID has never existed.\n");
		return;
	}
	
	pthread_mutex_lock(&sem_table_lock);
	
	if (sem_table[id].in_use)
	{
		printf("id: %d\t\tcount: %d\t\tname: %s\n", id,
			(int)reported_count(sem_table[id]), sem_table[id].name);
	}
	else
	{
		printf("There is no active semaphore with that ID.\n");
	}
	
	pthread_mutex_unlock(&sem_table_lock);
}

int dump_sem_info(int argc, char **argv)
{
	if (argc < 2)
		dump_sem_list();
	else
		dump_sem(atoi(argv[1]));

	return 0;
}


#ifndef _WIN32

#include <fcntl.h>
#include <poll.h>

#include <vector>


// Watches the semaphores in infos (fd is written when one changes), or
// stops watching them.
static void
watch_sems(object_wait_info* infos, int count, sem_watcher* watchers, int fd,
	bool watch)
{
	pthread_mutex_lock(&sem_table_lock);
	for (int i = 0; i < count; i++) {
		sem_id id = infos[i].object;
		if (infos[i].type != B_OBJECT_TYPE_SEMAPHORE || id < 0
			|| id >= MAX_SEMS || !sem_table[id].in_use)
			continue;
		cosmoe_sem& sem = sem_table[id];
		if (watch) {
			watchers[i].fd = fd;
			watchers[i].next = sem.watchers;
			sem.watchers = &watchers[i];
			continue;
		}
		// Deleting the semaphore emptied its list (and the slot may be
		// another semaphore now): only unlink what's still there
		for (sem_watcher** link = &sem.watchers; *link != NULL;
				link = &(*link)->next) {
			if (*link == &watchers[i]) {
				*link = watchers[i].next;
				break;
			}
		}
	}
	pthread_mutex_unlock(&sem_table_lock);
}


ssize_t
wait_for_objects(object_wait_info* infos, int numInfos)
{
	return wait_for_objects_etc(infos, numInfos, 0, 0);
}


// Semaphores and file descriptors: one poll() on the descriptors and a pipe
// that releasing or deleting a watched semaphore writes to.
// shortcut: ports and threads are reported B_EVENT_INVALID; add them when
// something waits on one.
ssize_t
wait_for_objects_etc(object_wait_info* infos, int numInfos, uint32 flags,
	bigtime_t timeout)
{
	if (infos == NULL || numInfos <= 0)
		return B_BAD_VALUE;

	int wake[2];
	if (pipe(wake) != 0)
		return B_ERROR;
	fcntl(wake[0], F_SETFL, O_NONBLOCK);
	fcntl(wake[1], F_SETFL, O_NONBLOCK);

	std::vector<uint16> wanted(numInfos);
	std::vector<sem_watcher> watchers(numInfos);
	for (int i = 0; i < numInfos; i++)
		wanted[i] = infos[i].events;
	watch_sems(infos, numInfos, watchers.data(), wake[1], true);

	bool forever = (flags & (B_RELATIVE_TIMEOUT | B_ABSOLUTE_TIMEOUT)) == 0;
	bigtime_t deadline = (flags & B_ABSOLUTE_TIMEOUT) != 0
		? timeout : system_time() + timeout;

	const uint16 kAlways = B_EVENT_INVALID | B_EVENT_ERROR
		| B_EVENT_DISCONNECTED;
	std::vector<pollfd> fds(numInfos + 1);
	ssize_t ready;
	for (;;) {
		ready = 0;
		for (int i = 0; i < numInfos; i++) {
			infos[i].events = 0;
			fds[i].fd = -1;
			fds[i].events = 0;
			fds[i].revents = 0;
			if (infos[i].type == B_OBJECT_TYPE_SEMAPHORE) {
				int32 count;
				if (get_sem_count(infos[i].object, &count) != B_OK)
					infos[i].events = B_EVENT_INVALID;
				else if (count > 0)
					infos[i].events = wanted[i] & B_EVENT_ACQUIRE_SEMAPHORE;
			} else if (infos[i].type == B_OBJECT_TYPE_FD) {
				fds[i].fd = infos[i].object;
				if (wanted[i] & B_EVENT_READ)
					fds[i].events |= POLLIN;
				if (wanted[i] & B_EVENT_WRITE)
					fds[i].events |= POLLOUT;
				if (wanted[i] & B_EVENT_PRIORITY_READ)
					fds[i].events |= POLLPRI;
			} else
				infos[i].events = B_EVENT_INVALID;
			if (infos[i].events != 0)
				ready++;
		}
		fds[numInfos].fd = wake[0];
		fds[numInfos].events = POLLIN;
		fds[numInfos].revents = 0;

		int wait = -1;
		if (ready > 0)
			wait = 0;
		else if (!forever) {
			bigtime_t left = deadline - system_time();
			wait = left > 0 ? (int)((left + 999) / 1000) : 0;
		}
		int polled = poll(fds.data(), fds.size(), wait);
		if (polled < 0) {
			if (errno == EINTR) {
				ready = B_INTERRUPTED;
				break;
			}
			ready = B_ERROR;
			break;
		}
		for (int i = 0; i < numInfos; i++) {
			short revents = fds[i].revents;
			if (fds[i].fd < 0 || revents == 0)
				continue;
			uint16 events = 0;
			if (revents & POLLIN)
				events |= B_EVENT_READ;
			if (revents & POLLOUT)
				events |= B_EVENT_WRITE;
			if (revents & POLLPRI)
				events |= B_EVENT_PRIORITY_READ;
			if (revents & POLLERR)
				events |= B_EVENT_ERROR;
			if (revents & POLLHUP)
				events |= B_EVENT_DISCONNECTED;
			if (revents & POLLNVAL)
				events |= B_EVENT_INVALID;
			infos[i].events = events & (wanted[i] | kAlways);
			if (infos[i].events != 0)
				ready++;
		}
		if (ready > 0)
			break;
		if (!forever && system_time() >= deadline) {
			ready = timeout == 0 ? B_WOULD_BLOCK : B_TIMED_OUT;
			break;
		}
		// A semaphore was released (maybe taken again since): look again
		char drain[64];
		while (read(wake[0], drain, sizeof(drain)) > 0)
			;
	}

	watch_sems(infos, numInfos, watchers.data(), wake[1], false);
	close(wake[0]);
	close(wake[1]);
	return ready;
}

#endif	// !_WIN32
