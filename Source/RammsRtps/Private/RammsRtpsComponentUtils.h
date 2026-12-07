// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "RammsRtpsCdr.h"
#include "RammsRtpsEndpoints.h"
#include "RammsRtpsSubsystem.h"

namespace RammsRtps
{
	inline URammsRtpsSubsystem* SubsystemOf(const UObject* Object)
	{
		const UWorld*  World = Object ? Object->GetWorld() : nullptr;
		UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		return GameInstance ? GameInstance->GetSubsystem<URammsRtpsSubsystem>() : nullptr;
	}

	inline FRammsRtpsEndpoints* EndpointsOf(const UObject* Object)
	{
		const URammsRtpsSubsystem* Subsystem = SubsystemOf(Object);
		return Subsystem ? Subsystem->GetEndpoints() : nullptr;
	}

	/** A ROS 2 topic name ("/chatter") as DDS spells it ("rt/chatter"); any other name as given. */
	inline FString DdsTopic(const FString& Topic)
	{
		const FString Trimmed = Topic.TrimStartAndEnd();
		return Trimmed.StartsWith(TEXT("/")) ? TEXT("rt") + Trimmed : Trimmed;
	}

	/** The explicit type name, else the struct's registered one on ResolvedTopic (a DDS topic name). */
	inline FString ResolveTypeName(const FString& TypeName, const UScriptStruct* Struct, const FString& ResolvedTopic)
	{
		const FString Explicit = TypeName.TrimStartAndEnd();
		return Explicit.IsEmpty() ? FRammsRtpsMessageTypes::GetTypeName(Struct, ResolvedTopic) : Explicit;
	}

	/** The explicit topic, else the struct's registered default. */
	inline FString ResolveTopic(const FString& Topic, const UScriptStruct* Struct)
	{
		const FString Explicit = Topic.TrimStartAndEnd();
		return DdsTopic(Explicit.IsEmpty() ? FRammsRtpsMessageTypes::GetDefaultTopic(Struct) : Explicit);
	}

	inline FRammsRtpsQos Qos(ERammsRtpsReliability Reliability, ERammsRtpsBand Band)
	{
		FRammsRtpsQos Out;
		Out.Reliability = Reliability;
		Out.Band = Band;
		return Out;
	}
} // namespace RammsRtps
