// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RammsRtpsWorldSubsystem.generated.h"

class APawn;
class URammsRtpsBaseTopicsComponent;

/**
 * Gives the possessed robot its base topics: while RTPS runs (URammsRtpsSubsystem) and
 * URammsRtpsSettings::bPublishBaseTopics, the first local player's pawn, when it is a robot (it has
 * a URammsRobotBaseComponent), gets a URammsRtpsBaseTopicsComponent unless it already has one. A
 * pawn given up (the robot picker) loses the one added here, and one placed by hand pauses
 * (URammsRtpsBaseTopicsComponent::bOnlyWhilePossessed), so one robot publishes the base topics at a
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

private:
	TWeakObjectPtr<APawn>						  Robot;
	TWeakObjectPtr<URammsRtpsBaseTopicsComponent> Added;
};
