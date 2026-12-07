// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsInterfaceProfile.h"

#include "RammpMessages.h"
#include "RammsRtpsBaseBindings.h"
#include "RammsRtpsInterfaceComponent.h"
#include "UObject/Package.h"

bool URammsRtpsBinding::Bind_Implementation(AActor* Robot, FString& Why)
{
	return true;
}

bool URammsRtpsBinding::Fill_Implementation(FInstancedStruct& Message)
{
	return false;
}

void URammsRtpsBinding::Consume_Implementation(const FInstancedStruct& Message) {}

bool URammsRtpsBinding::Answer_Implementation(const FInstancedStruct& Request, FInstancedStruct& Response)
{
	return false;
}

void URammsRtpsBinding::Resumed_Implementation() {}

void URammsRtpsBinding::Paused_Implementation() {}

void URammsRtpsBinding::Unbind_Implementation() {}

URammsRtpsInterfaceComponent* URammsRtpsBinding::GetInterface() const
{
	return Cast<URammsRtpsInterfaceComponent>(GetOuter());
}

bool URammsRtpsBinding::ExpectMessageType(const UScriptStruct* Expected, FString& Why) const
{
	if (MessageType && Expected && MessageType->IsChildOf(Expected))
	{
		return true;
	}
	Why = FString::Printf(TEXT("%s fills a %s, not a %s"), *GetClass()->GetName(), Expected ? *Expected->GetName() : TEXT("?"), MessageType ? *MessageType->GetName() : TEXT("(no message type)"));
	return false;
}

URammsRtpsInterfaceProfile* URammsRtpsInterfaceProfile::GetBuiltInBaseProfile()
{
	// Rooted for the process (a static strong pointer would be released after the object system has shut down).
	static TWeakObjectPtr<URammsRtpsInterfaceProfile> Profile;
	if (!Profile.IsValid())
	{
		URammsRtpsInterfaceProfile* Made = NewObject<URammsRtpsInterfaceProfile>(GetTransientPackage(), TEXT("RammsRtpsBuiltInBaseProfile"), RF_Transient);
		auto						Add = [Made](UScriptStruct* Type, TSubclassOf<URammsRtpsBinding> Binding) {
			   FRammsRtpsProfileEndpoint& Endpoint = Made->Endpoints.AddDefaulted_GetRef();
			   Endpoint.Kind = ERammsRtpsEndpointKind::Publish;
			   Endpoint.MessageType = Type; // the topic: the type's default (rt/base/odom, rt/tf, rt/base/imu)
			   Endpoint.RateHz = 50.0f;		// the real MIB's
			   Endpoint.Binding = NewObject<URammsRtpsBinding>(Made, Binding);
		};
		Add(FRammpOdometry::StaticStruct(), URammsRtpsOdometryBinding::StaticClass());
		Add(FRammpTFMessage::StaticStruct(), URammsRtpsBaseTfBinding::StaticClass());
		Add(FRammpImu::StaticStruct(), URammsRtpsImuBinding::StaticClass());
		Made->AddToRoot();
		Profile = Made;
	}
	return Profile.Get();
}
