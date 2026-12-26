/*
 * Copyright 2008, Axel Dörfler, axeld@pinc-software.de. All rights reserved.
 * Distributed under the terms of the MIT License.
 */
#ifndef SYSTEM_INFO_H
#define SYSTEM_INFO_H


#include <vector>

#include <OS.h>
#include <String.h>


class SystemInfoHandler;


class SystemInfo {
public:
						SystemInfo(SystemInfoHandler* handler = NULL);
						~SystemInfo();

			uint64		CachedMemory() const { return fCachedMemory; }
			uint64		BlockCacheMemory() const { return fBlockCacheMemory; }
			uint64		UsedMemory() const { return fUsedMemory; }
			uint64		MaxMemory() const { return fMaxMemory; }

			uint32		PageFaults() const { return fPageFaults; }

			uint64		MaxSwapSpace() const { return fMaxSwap; }
			uint64		UsedSwapSpace() const { return fUsedSwap; }

			uint32		UsedSemaphores() const { return fUsedSemaphores; }
			uint32		MaxSemaphores() const { return fMaxSemaphores; }

			uint32		UsedPorts() const { return fUsedPorts; }
			uint32		MaxPorts() const { return fMaxPorts; }

			uint32		UsedThreads() const { return fUsedThreads; }
			uint32		MaxThreads() const { return fMaxThreads; }

			uint32		UsedTeams() const { return fUsedTeams; }
			uint32		MaxTeams() const { return fMaxTeams; }

			bigtime_t	Time() const { return fTime; }
			uint32		CPUCount() const { return fCPUCount; }
			bigtime_t	CPUActiveTime(uint32 cpu) const
							{ return cpu < fCPUActiveTimes.size()
								? fCPUActiveTimes[cpu] : 0; }
			uint64		CPUCurrentFrequency(uint32 cpu) const
							{ return cpu < fCPUFrequencies.size()
								? fCPUFrequencies[cpu] : 0; }

			uint64		NetworkReceived() const { return fBytesReceived; }
			uint64		NetworkSent() const { return fBytesSent; }

			uint32		UsedRunningApps() const { return fRunningApps; }
			uint32		MaxRunningApps() const { return fMaxTeams; }

			uint32		ClipboardSize() const { return fClipboardSize; }
			uint32		ClipboardTextSize() const { return fClipboardTextSize; }

			uint32		MediaNodes() const { return fMediaNodes; }
			uint32		MediaConnections() const { return fMediaConnections; }
			uint32		MediaBuffers() const { return fMediaBuffers; }

			float		Temperature() const { return fTemperature; }
	const	BString&	ThermalZone() const { return fThermalZone; }

private:
			void		_RetrieveCPU();
			void		_RetrieveMemory();
			void		_RetrieveNetwork();
			void		_RetrieveProcesses();

	bigtime_t			fTime;
	uint32				fCPUCount;
	std::vector<bigtime_t> fCPUActiveTimes;
	std::vector<uint64>	fCPUFrequencies;

	uint64				fUsedMemory;
	uint64				fCachedMemory;
	uint64				fBlockCacheMemory;
	uint64				fMaxMemory;

	uint64				fUsedSwap;
	uint64				fMaxSwap;

	uint32				fPageFaults;

	uint32				fUsedThreads;
	uint32				fMaxThreads;
	uint32				fUsedTeams;
	uint32				fMaxTeams;

	uint32				fUsedSemaphores;
	uint32				fMaxSemaphores;
	uint32				fUsedPorts;
	uint32				fMaxPorts;

	uint64				fBytesReceived;
	uint64				fBytesSent;

	uint32				fRunningApps;
	uint32				fClipboardSize;
	uint32				fClipboardTextSize;
	uint32				fMediaNodes;
	uint32				fMediaConnections;
	uint32				fMediaBuffers;
	float				fTemperature;
	BString				fThermalZone;
};

#endif	// SYSTEM_INFO_H
