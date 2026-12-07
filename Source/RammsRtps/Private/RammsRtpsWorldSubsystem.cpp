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
	// Empty: the built-in base. Set but not loaded (a missing asset, or one not cooked): no interface rather than the
	// built-in one, which would publish topics nobody asked for.
	const TSoftObjectPtr<URammsRtpsInterfaceProfile>& Wanted = GetDefault<URammsRtpsSettings>()->RobotProfile;
	URammsRtpsInterfaceProfile*						  Profile = Wanted.IsNull() ? nullptr : Wanted.LoadSynchronous();
	if (!Wanted.IsNull() && !Profile)
	{
		UE_LOG(LogRammsRtps, Error, TEXT("The Robot Profile %s did not load: %s gets no RTPS interface (Project Settings > Plugins > RAMMS RTPS)"),
			*Wanted.ToString(), *Pawn->GetName());
		return;
	}
	// A unique name: the one added the last time this robot was possessed may still be waiting for the garbage
	// collector under the plain name, and NewObject would rebuild that object in place.
	const FName					  Name = MakeUniqueObjectName(Pawn, URammsRtpsInterfaceComponent::StaticClass(), TEXT("RammsRtpsInterface"));
	URammsRtpsInterfaceComponent* Component = NewObject<URammsRtpsInterfaceComponent>(Pawn, Name, RF_Transient);
	Component->Profile = Profile;
	Component->RegisterComponent();
	Added = Component;
	UE_LOG(LogRammsRtps, Log, TEXT("Gave %s its RTPS interface"), *Pawn->GetName());
}

FTransform URammsRtpsWorldSubsystem::GetOdomOrigin(const USceneComponent* Body)
{
	if (const FTransform* Origin = OdomOrigins.Find(Body))
	{
		return *Origin;
	}
	const FTransform Pose = Body ? Body->GetComponentTransform() : FTransform::Identity;
	const FTransform Origin(FRotator(0.0, Pose.Rotator().Yaw, 0.0).Quaternion(), Pose.GetLocation());
	OdomOrigins.Add(Body, Origin);
	return Origin;
}

void URammsRtpsWorldSubsystem::Deinitialize()
{
	Added.Reset();
	Robot.Reset();
	OdomOrigins.Reset();
	Super::Deinitialize();
}
