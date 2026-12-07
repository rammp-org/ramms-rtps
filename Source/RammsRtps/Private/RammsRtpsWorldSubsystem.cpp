// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsWorldSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "RammsRobotBaseComponent.h"
#include "RammsRtpsInterfaceComponent.h"
#include "RammsRtpsSettings.h"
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

	// Possession changed: the robot given up stops (only what this subsystem added goes; one placed by hand pauses).
	if (URammsRtpsInterfaceComponent* Previous = Added.Get())
	{
		Previous->DestroyComponent();
	}
	Added.Reset();
	Robot = Pawn;

	if (!Pawn || !Pawn->FindComponentByClass<URammsRobotBaseComponent>())
	{
		return; // not a robot
	}
	if (Pawn->FindComponentByClass<URammsRtpsInterfaceComponent>())
	{
		return; // placed by hand
	}
	URammsRtpsInterfaceComponent* Component = NewObject<URammsRtpsInterfaceComponent>(Pawn, TEXT("RammsRtpsInterface"), RF_Transient);
	Component->Profile = GetDefault<URammsRtpsSettings>()->RobotProfile.LoadSynchronous(); // empty: the built-in base
	Component->RegisterComponent();
	Added = Component;
	UE_LOG(LogRammsRtps, Log, TEXT("Gave %s its RTPS interface"), *Pawn->GetName());
}

void URammsRtpsWorldSubsystem::Deinitialize()
{
	Added.Reset();
	Robot.Reset();
	Super::Deinitialize();
}
