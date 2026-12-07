// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsRosLibrary.h"

#include "Misc/DateTime.h"

FRammpTime URammsRtpsRosLibrary::WallClockStamp()
{
	const int64 Ticks = (FDateTime::UtcNow() - FDateTime(1970, 1, 1)).GetTicks(); // 100 ns
	FRammpTime	Stamp;
	Stamp.sec = static_cast<int32>(Ticks / ETimespan::TicksPerSecond);
	Stamp.nanosec = (Ticks % ETimespan::TicksPerSecond) * 100;
	return Stamp;
}

FRammpHeader URammsRtpsRosLibrary::MakeHeader(const FString& FrameId)
{
	FRammpHeader Header;
	Header.stamp = WallClockStamp();
	Header.frame_id = FrameId;
	return Header;
}
