// Copyright (c) 2026 RAMMP. MIT License.

#include "Modules/ModuleManager.h"
#include "RammsRtpsCdr.h"
#include "RammsRtpsNative.h"
#include "RammsRtpsTypes.h"
#include "RammpMessages.h"

DEFINE_LOG_CATEGORY(LogRammsRtps);

class FRammsRtpsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// The Blueprint wire-width wrappers: each is its primitive on the wire.
		FRammsRtpsCdr::SetLeafStruct(FRammsRtpsUInt32::StaticStruct(), ERammsRtpsWire::U32);
		FRammsRtpsCdr::SetLeafStruct(FRammsRtpsUInt16::StaticStruct(), ERammsRtpsWire::U16);
		FRammsRtpsCdr::SetLeafStruct(FRammsRtpsInt16::StaticStruct(), ERammsRtpsWire::I16);
		FRammsRtpsCdr::SetLeafStruct(FRammsRtpsInt8::StaticStruct(), ERammsRtpsWire::I8);
		FRammsRtpsCdr::SetLeafStruct(FRammsRtpsUInt64::StaticStruct(), ERammsRtpsWire::U64);
		FRammsRtpsCdr::SetLeafStruct(FRammsRtpsFloat32::StaticStruct(), ERammsRtpsWire::F32);

		// The RAMMP robots' messages and services (generated: Scripts/generate_messages.py).
		RammsRtpsRegisterRammpMessages();
	}
};

IMPLEMENT_MODULE(FRammsRtpsModule, RammsRtps)
