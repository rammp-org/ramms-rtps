// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsInterfaceProfile.h"

#include "RammsRtpsInterfaceComponent.h"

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
