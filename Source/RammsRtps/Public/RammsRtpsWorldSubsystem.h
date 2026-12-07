// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RammsRtpsWorldSubsystem.generated.h"

class APawn;
class URammsRtpsInterfaceComponent;

/**
 * Gives the possessed robot its RTPS interface: while RTPS runs (URammsRtpsSubsystem) and
 * URammsRtpsSettings::bPublishBaseTopics, the first local player's pawn, when it is a robot (it has a
 * URammsRobotBaseComponent), gets a URammsRtpsInterfaceComponent running the project's Robot Profile (the built-in
 * RAMMP base unless set) unless it already has one. A pawn given up (the robot picker) loses the one added here, and
 * one placed by hand pauses (URammsRtpsInterfaceComponent::bOnlyWhilePossessed), so one robot plays the robot at a
 * time, as one MIB does.
 */
UCLASS()
class RAMMSRTPS_API URammsRtpsWorldSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool	DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual TStatId GetStatId() const override;
	virtual void	Tick(float DeltaTime) override;
	virtual void	Deinitialize() override;

	/** The odom frame's origin for a robot's base body: where it was the first time an interface asked in this world
	 *  (its heading only, gravity-aligned). Kept here, not on the interface, so a robot possessed again (a new
	 *  interface) carries on from the same odom frame, as the real robot's odometry does. */
	FTransform GetOdomOrigin(const USceneComponent* Body);

private:
	TWeakObjectPtr<APawn>									Robot;
	TWeakObjectPtr<URammsRtpsInterfaceComponent>			Added;
	TMap<TWeakObjectPtr<const USceneComponent>, FTransform> OdomOrigins;
};
