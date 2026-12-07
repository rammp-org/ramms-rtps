// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsWorldSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "RammsRobotBaseComponent.h"
#include "RammsRtpsBaseTopicsComponent.h"
#include "RammsRtpsNative.h"
#include "RammsRtpsSubsystem.h"

bool URammsRtpsWorldSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId URammsRtpsWorldSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(URammsRtpsWorldSubsystem, STATGROUP_Tickables);
}

void URammsRtpsWorldSubsystem::Tick(float DeltaTime)
{
	UWorld*					   World = GetWorld();
	UGameInstance*			   GameInstance = World ? World->GetGameInstance() : nullptr;
	const URammsRtpsSubsystem* Rtps = GameInstance ? GameInstance->GetSubsystem<URammsRtpsSubsystem>() : nullptr;
	if (!Rtps || !Rtps->ShouldPublishBaseTopics())
	{
		return;
	}

	APlayerController* Controller = World->GetFirstPlayerController();
	APawn*			   Pawn = Controller ? Controller->GetPawn() : nullptr;
	if (Pawn == Robot.Get())
	{
		return;
	}

	// Possession changed: the robot given up stops publishing (only what this subsystem added).
	if (URammsRtpsBaseTopicsComponent* Previous = Added.Get())
	{
		Previous->DestroyComponent();
	}
	Added.Reset();
	Robot = Pawn;

	if (!Pawn || !Pawn->FindComponentByClass<URammsRobotBaseComponent>())
	{
		return; // not a robot
	}
	if (Pawn->FindComponentByClass<URammsRtpsBaseTopicsComponent>())
	{
		return; // placed by hand
	}
	// A unique name: the one added the last time this robot was possessed may still be waiting for the garbage
	// collector under the plain name, and NewObject would rebuild that object in place.
	const FName					   Name = MakeUniqueObjectName(Pawn, URammsRtpsBaseTopicsComponent::StaticClass(), TEXT("RammsRtpsBaseTopics"));
	URammsRtpsBaseTopicsComponent* Component = NewObject<URammsRtpsBaseTopicsComponent>(Pawn, Name, RF_Transient);
	Component->RegisterComponent();
	Added = Component;
	UE_LOG(LogRammsRtps, Log, TEXT("Added the base topics to %s"), *Pawn->GetName());
}

void URammsRtpsWorldSubsystem::Deinitialize()
{
	Added.Reset();
	Robot.Reset();
	Super::Deinitialize();
}
