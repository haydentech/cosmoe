/*
 * Copyright 2008-2010, Axel Dörfler, axeld@pinc-software.de.
 * Distributed under the terms of the MIT License.
 */


#include "SystemInfo.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "SystemInfoHandler.h"

#ifdef __FreeBSD__
#	include <ifaddrs.h>
#	include <net/if.h>
#	include <sys/sysctl.h>
#	include <sys/user.h>
#endif


static bool
ReadWholeFile(const char* path, BString& contents)
{
	contents = "";

	FILE* file = fopen(path, "re");
	if (file == NULL)
		return false;

	char buffer[4096];
	size_t bytesRead;
	while ((bytesRead = fread(buffer, 1, sizeof(buffer), file)) > 0)
		contents.Append(buffer, (int32)bytesRead);

	fclose(file);
	return true;
}


#ifdef __linux__
static bool
ParseCPUStatLine(const char* fields, bigtime_t& activeTime)
{
	unsigned long long user, nice, system, idle, iowait, irq, softirq, steal;
	int parsed = sscanf(fields, "%llu %llu %llu %llu %llu %llu %llu %llu",
		&user, &nice, &system, &idle, &iowait, &irq, &softirq, &steal);
	if (parsed < 4)
		return false;
	if (parsed < 5) iowait = 0;
	if (parsed < 6) irq = 0;
	if (parsed < 7) softirq = 0;
	if (parsed < 8) steal = 0;

	long ticksPerSecond = sysconf(_SC_CLK_TCK);
	if (ticksPerSecond <= 0)
		ticksPerSecond = 100;

	unsigned long long active = user + nice + system + irq + softirq + steal;
	activeTime = (bigtime_t)(active * 1000000ULL / (unsigned long long)ticksPerSecond);
	return true;
}


static bool
ParseMemInfoLine(const char* line, const char* key, uint64& value)
{
	size_t length = strlen(key);
	if (strncmp(line, key, length) != 0 || line[length] != ':')
		return false;

	const char* number = line + length + 1;
	while (*number == ' ' || *number == '\t')
		number++;

	// All values in /proc/meminfo are in kB.
	value = strtoull(number, NULL, 10) * 1024ULL;
	return true;
}
#endif	// __linux__


#ifdef __FreeBSD__
static bool
SysctlUInt64(const char* name, uint64& value)
{
	uint64 value64 = 0;
	size_t size = sizeof(value64);
	if (sysctlbyname(name, &value64, &size, NULL, 0) == 0) {
		value = value64;
		return true;
	}

	uint32 value32 = 0;
	size = sizeof(value32);
	if (sysctlbyname(name, &value32, &size, NULL, 0) == 0) {
		value = value32;
		return true;
	}

	return false;
}
#endif	// __FreeBSD__


SystemInfo::SystemInfo(SystemInfoHandler* handler)
	:
	fTime(system_time()),
	fCPUCount(1),
	fUsedMemory(0),
	fCachedMemory(0),
	fBlockCacheMemory(0),
	fMaxMemory(0),
	fUsedSwap(0),
	fMaxSwap(0),
	fPageFaults(0),
	fUsedThreads(0),
	fMaxThreads(0),
	fUsedTeams(0),
	fMaxTeams(0),
	fUsedSemaphores(0),
	fMaxSemaphores(0),
	fUsedPorts(0),
	fMaxPorts(0),
	fBytesReceived(0),
	fBytesSent(0),
	fRunningApps(0),
	fClipboardSize(0),
	fClipboardTextSize(0),
	fMediaNodes(0),
	fMediaConnections(0),
	fMediaBuffers(0),
	fTemperature(std::nanf(""))
{
#if defined(__linux__) || defined(__FreeBSD__)
	_RetrieveCPU();
	_RetrieveMemory();
	_RetrieveNetwork();
	_RetrieveProcesses();
#endif

	if (handler != NULL) {
		fRunningApps = handler->RunningApps();
		fClipboardSize = handler->ClipboardSize();
		fClipboardTextSize = handler->ClipboardTextSize();
		fMediaNodes = handler->MediaNodes();
		fMediaConnections = handler->MediaConnections();
		fMediaBuffers = handler->MediaBuffers();
		fTemperature = handler->Temperature();
		fThermalZone = handler->ThermalZone();
	}
}


SystemInfo::~SystemInfo()
{
}


void
SystemInfo::_RetrieveCPU()
{
#ifdef __linux__
	fCPUActiveTimes.clear();
	fCPUFrequencies.clear();

	BString contents;
	if (ReadWholeFile("/proc/stat", contents)) {
		char* text = strdup(contents.String());
		if (text != NULL) {
			char* savePointer = NULL;
			for (char* line = strtok_r(text, "\n", &savePointer);
					line != NULL; line = strtok_r(NULL, "\n", &savePointer)) {
				if (strncmp(line, "cpu", 3) != 0)
					continue;

				if (isdigit((unsigned char)line[3])) {
					char* end;
					unsigned long index = strtoul(line + 3, &end, 10);
					bigtime_t active;
					if (index < 1024
						&& ParseCPUStatLine(end, active)) {
						if (fCPUActiveTimes.size() <= index)
							fCPUActiveTimes.resize(index + 1, 0);
						fCPUActiveTimes[index] = active;
					}
				} else if (fCPUActiveTimes.empty()) {
					// No per-CPU lines; fall back to the aggregate line.
					bigtime_t active;
					if (ParseCPUStatLine(line + 3, active))
						fCPUActiveTimes.resize(1, active);
				}
			}
			free(text);
		}
	}

	if (fCPUActiveTimes.empty()) {
		fCPUCount = 1;
		fCPUActiveTimes.resize(1, 0);
		fCPUFrequencies.resize(1, 0);
	} else {
		fCPUCount = (uint32)fCPUActiveTimes.size();
		fCPUFrequencies.resize(fCPUCount, 0);
	}

	// Try the per-CPU cpufreq sysfs entries first.
	for (uint32 cpu = 0; cpu < fCPUCount; cpu++) {
		const char* names[] = {
			"/sys/devices/system/cpu/cpu%u/cpufreq/scaling_cur_freq",
			"/sys/devices/system/cpu/cpu%u/cpufreq/cpuinfo_cur_freq"
		};
		for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
			BString path;
			path.SetToFormat(names[i], cpu);
			BString value;
			if (ReadWholeFile(path.String(), value)) {
				uint64 khz = strtoull(value.String(), NULL, 10);
				if (khz > 0) {
					fCPUFrequencies[cpu] = khz * 1000ULL;
					break;
				}
			}
		}
	}

	// Fall back to /proc/cpuinfo for CPUs without a cpufreq entry.
	bool needFallback = false;
	for (uint32 cpu = 0; cpu < fCPUCount; cpu++) {
		if (fCPUFrequencies[cpu] == 0) {
			needFallback = true;
			break;
		}
	}
	if (needFallback && ReadWholeFile("/proc/cpuinfo", contents)) {
		uint32 cpu = 0;
		char* text = strdup(contents.String());
		if (text != NULL) {
			char* savePointer = NULL;
			for (char* line = strtok_r(text, "\n", &savePointer);
					line != NULL && cpu < fCPUCount;
					line = strtok_r(NULL, "\n", &savePointer)) {
				if (strncmp(line, "cpu MHz", 7) != 0)
					continue;

				const char* colon = strchr(line, ':');
				if (colon == NULL)
					continue;
				double megahertz = strtod(colon + 1, NULL);
				if (fCPUFrequencies[cpu] == 0 && megahertz > 0)
					fCPUFrequencies[cpu] = (uint64)(megahertz * 1000000.0);
				cpu++;
			}
			free(text);
		}
	}
#elif defined(__FreeBSD__)
	int cpuCount = 1;
	size_t size = sizeof(cpuCount);
	if (sysctlbyname("hw.ncpu", &cpuCount, &size, NULL, 0) != 0
		|| cpuCount < 1)
		cpuCount = 1;
	fCPUCount = (uint32)cpuCount;
	fCPUActiveTimes.assign(fCPUCount, 0);
	fCPUFrequencies.assign(fCPUCount, 0);

	long ticksPerSecond = 100;
	int clockRate = 100;
	size = sizeof(clockRate);
	if (sysctlbyname("kern.hz", &clockRate, &size, NULL, 0) == 0
		&& clockRate > 0)
		ticksPerSecond = clockRate;

	size_t timesSize = 0;
	if (sysctlbyname("kern.cp_times", NULL, &timesSize, NULL, 0) == 0
		&& timesSize > 0) {
		std::vector<long> times(timesSize / sizeof(long));
		if (sysctlbyname("kern.cp_times", times.data(), &timesSize, NULL, 0)
				== 0) {
			uint32 count = (uint32)(times.size() / 5);
			if (count > fCPUCount)
				count = fCPUCount;
			for (uint32 cpu = 0; cpu < count; cpu++) {
				// CP_USER, CP_NICE, CP_SYS, CP_INTR, CP_IDLE
				unsigned long long active = times[cpu * 5]
					+ times[cpu * 5 + 1] + times[cpu * 5 + 2]
					+ times[cpu * 5 + 3];
				fCPUActiveTimes[cpu] = (bigtime_t)(active * 1000000ULL
					/ (unsigned long long)ticksPerSecond);
			}
		}
	}

	int defaultFrequency = 0;
	size = sizeof(defaultFrequency);
	sysctlbyname("hw.clockrate", &defaultFrequency, &size, NULL, 0);
	for (uint32 cpu = 0; cpu < fCPUCount; cpu++) {
		int megahertz = 0;
		size = sizeof(megahertz);
		char name[64];
		snprintf(name, sizeof(name), "dev.cpu.%u.freq", cpu);
		if (sysctlbyname(name, &megahertz, &size, NULL, 0) != 0
			|| megahertz <= 0)
			megahertz = defaultFrequency;
		if (megahertz > 0)
			fCPUFrequencies[cpu] = (uint64)megahertz * 1000000ULL;
	}
#endif
}


void
SystemInfo::_RetrieveMemory()
{
#ifdef __linux__
	uint64 memTotal = 0, memFree = 0, memAvailable = 0, buffers = 0;
	uint64 cached = 0, sReclaimable = 0, swapTotal = 0, swapFree = 0;
	bool hasMemAvailable = false;

	BString contents;
	if (ReadWholeFile("/proc/meminfo", contents)) {
		char* text = strdup(contents.String());
		if (text != NULL) {
			char* savePointer = NULL;
			for (char* line = strtok_r(text, "\n", &savePointer);
					line != NULL; line = strtok_r(NULL, "\n", &savePointer)) {
				uint64 value;
				if (ParseMemInfoLine(line, "MemTotal", value))
					memTotal = value;
				else if (ParseMemInfoLine(line, "MemFree", value))
					memFree = value;
				else if (ParseMemInfoLine(line, "MemAvailable", value)) {
					memAvailable = value;
					hasMemAvailable = true;
				} else if (ParseMemInfoLine(line, "Buffers", value))
					buffers = value;
				else if (ParseMemInfoLine(line, "Cached", value))
					cached = value;
				else if (ParseMemInfoLine(line, "SReclaimable", value))
					sReclaimable = value;
				else if (ParseMemInfoLine(line, "SwapTotal", value))
					swapTotal = value;
				else if (ParseMemInfoLine(line, "SwapFree", value))
					swapFree = value;
			}
			free(text);
		}
	}

	fMaxMemory = memTotal;
	fCachedMemory = cached + sReclaimable;
	fBlockCacheMemory = buffers;

	if (hasMemAvailable)
		fUsedMemory = memTotal > memAvailable ? memTotal - memAvailable : 0;
	else {
		uint64 reclaimable = memFree + buffers + cached + sReclaimable;
		fUsedMemory = memTotal > reclaimable ? memTotal - reclaimable : 0;
	}

	fMaxSwap = swapTotal;
	fUsedSwap = swapTotal > swapFree ? swapTotal - swapFree : 0;
#elif defined(__FreeBSD__)
	long pageSize = sysconf(_SC_PAGESIZE);
	if (pageSize <= 0)
		pageSize = 4096;

	uint64 pageCount = 0, freeCount = 0, cacheCount = 0;
	uint64 inactiveCount = 0, laundryCount = 0;
	uint64 activeCount = 0, wireCount = 0;
	SysctlUInt64("vm.stats.vm.v_page_count", pageCount);
	SysctlUInt64("vm.stats.vm.v_free_count", freeCount);
	SysctlUInt64("vm.stats.vm.v_cache_count", cacheCount);
	SysctlUInt64("vm.stats.vm.v_inactive_count", inactiveCount);
	SysctlUInt64("vm.stats.vm.v_laundry_count", laundryCount);
	SysctlUInt64("vm.stats.vm.v_active_count", activeCount);
	SysctlUInt64("vm.stats.vm.v_wire_count", wireCount);

	fMaxMemory = pageCount * (uint64)pageSize;
	fBlockCacheMemory = cacheCount * (uint64)pageSize;
	fCachedMemory = (inactiveCount + laundryCount) * (uint64)pageSize;
	fUsedMemory = (activeCount + wireCount) * (uint64)pageSize;

	uint64 swapTotal = 0;
	if (SysctlUInt64("vm.swap_total", swapTotal))
		fMaxSwap = swapTotal;
	fUsedSwap = 0;
#endif
}


void
SystemInfo::_RetrieveNetwork()
{
#ifdef __linux__
	BString contents;
	if (!ReadWholeFile("/proc/net/dev", contents))
		return;

	char* text = strdup(contents.String());
	if (text == NULL)
		return;

	char* savePointer = NULL;
	for (char* line = strtok_r(text, "\n", &savePointer);
			line != NULL; line = strtok_r(NULL, "\n", &savePointer)) {
		char interfaceName[32];
		unsigned long long received, sent;
		if (sscanf(line,
				" %31[^:]: %llu %*u %*u %*u %*u %*u %*u %*u %llu",
				interfaceName, &received, &sent) != 3)
			continue;
		if (strcmp(interfaceName, "lo") == 0)
			continue;

		fBytesReceived += received;
		fBytesSent += sent;
	}
	free(text);
#elif defined(__FreeBSD__)
	struct ifaddrs* addresses;
	if (getifaddrs(&addresses) != 0)
		return;

	for (struct ifaddrs* address = addresses; address != NULL;
			address = address->ifa_next) {
		if (address->ifa_addr == NULL || address->ifa_data == NULL
			|| address->ifa_addr->sa_family != AF_LINK)
			continue;
		if (strcmp(address->ifa_name, "lo0") == 0)
			continue;

		struct if_data* data = (struct if_data*)address->ifa_data;
		fBytesReceived += data->ifi_ibytes;
		fBytesSent += data->ifi_obytes;
	}

	freeifaddrs(addresses);
#endif
}


void
SystemInfo::_RetrieveProcesses()
{
#ifdef __linux__
	BString contents;
	if (ReadWholeFile("/proc/vmstat", contents)) {
		char* text = strdup(contents.String());
		if (text != NULL) {
			char* savePointer = NULL;
			for (char* line = strtok_r(text, "\n", &savePointer);
					line != NULL; line = strtok_r(NULL, "\n", &savePointer)) {
				if (strncmp(line, "pgfault ", 8) == 0) {
					fPageFaults = (uint32)strtoull(line + 8, NULL, 10);
					break;
				}
			}
			free(text);
		}
	}

	// Total number of threads is reported by /proc/loadavg as running/total.
	if (ReadWholeFile("/proc/loadavg", contents)) {
		unsigned int totalThreads = 0;
		if (sscanf(contents.String(), "%*f %*f %*f %*u/%u",
				&totalThreads) == 1)
			fUsedThreads = totalThreads;
	}

	unsigned long maxThreads = 0;
	if (ReadWholeFile("/proc/sys/kernel/threads-max", contents))
		maxThreads = strtoul(contents.String(), NULL, 10);
	fMaxThreads = maxThreads > 0 ? (uint32)maxThreads : 32768;

	unsigned long pidMax = 0;
	if (ReadWholeFile("/proc/sys/kernel/pid_max", contents))
		pidMax = strtoul(contents.String(), NULL, 10);
	fMaxTeams = pidMax > 0 ? (uint32)pidMax : 32768;
	fMaxPorts = 0;
	fMaxSemaphores = 0;

	DIR* directory = opendir("/proc");
	if (directory != NULL) {
		struct dirent* entry;
		while ((entry = readdir(directory)) != NULL) {
			const char* name = entry->d_name;
			if (name[0] < '0' || name[0] > '9')
				continue;

			bool numeric = true;
			for (const char* c = name; *c != '\0'; c++) {
				if (*c < '0' || *c > '9') {
					numeric = false;
					break;
				}
			}
			if (numeric)
				fUsedTeams++;
		}
		closedir(directory);
	}
#elif defined(__FreeBSD__)
	int managementInfo[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
	size_t size = 0;
	if (sysctl(managementInfo, 4, NULL, &size, NULL, 0) == 0 && size > 0) {
		std::vector<struct kinfo_proc> processes(
			size / sizeof(struct kinfo_proc));
		if (sysctl(managementInfo, 4, processes.data(), &size, NULL, 0) == 0) {
			fUsedTeams = (uint32)(size / sizeof(struct kinfo_proc));
			for (size_t i = 0; i < processes.size(); i++)
				fUsedThreads += processes[i].ki_numthreads;
		}
	}

	uint64 value;
	if (SysctlUInt64("kern.maxproc", value) && value > 0)
		fMaxTeams = (uint32)value;
	else
		fMaxTeams = 32768;
	if (SysctlUInt64("kern.maxthreads", value) && value > 0)
		fMaxThreads = (uint32)value;
	else
		fMaxThreads = 32768;
	fMaxPorts = 0;
	fMaxSemaphores = 0;
#endif
}
