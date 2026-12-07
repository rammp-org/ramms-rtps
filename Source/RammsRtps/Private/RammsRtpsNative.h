// Copyright (c) 2026 RAMMP. MIT License.
//
// The one place the module includes the native facade (ramms_rtps/participant.hpp) and
// rammp-rtps' messages. RAMMS_RTPS_WITH_NATIVE is 0 when ThirdParty/build.ps1 has not been
// run: the code that needs the facade is fenced with it.

#pragma once

#include "CoreMinimal.h"

#if RAMMS_RTPS_WITH_NATIVE
	// rammp-rtps has an enumerator named ERROR, which windows.h defines as a macro.
	#pragma push_macro("ERROR")
	#undef ERROR
	#include "messages.hpp"
	#include "ramms_rtps/cdr_stream.hpp"
	#include "ramms_rtps/participant.hpp"
	#pragma pop_macro("ERROR")
#endif

DECLARE_LOG_CATEGORY_EXTERN(LogRammsRtps, Log, All);

namespace RammsRtps
{
	/**
	 * A periodic publisher's next deadline, once it publishes at Now (Deadline <= Now): the first slot of its grid
	 * (Deadline + k * Period) after Now. A slow frame or a pause skips the slots it missed rather than bursting to
	 * catch up, and the rate stays the grid's. Period <= 0: every frame (Now).
	 */
	inline double NextSlot(double Deadline, double Period, double Now)
	{
		if (Period <= 0.0)
		{
			return Now;
		}
		double Next = Deadline + Period;
		if (Next <= Now)
		{
			Next = Deadline + (FMath::FloorToDouble((Now - Deadline) / Period) + 1.0) * Period;
			if (Next <= Now) // rounding
			{
				Next += Period;
			}
		}
		return Next;
	}
} // namespace RammsRtps
