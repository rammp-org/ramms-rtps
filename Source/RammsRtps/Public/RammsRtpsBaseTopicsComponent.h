// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "RammsRtpsBaseTopicsComponent.generated.h"

class URammsIMUSensorComponent;
class URammsRobotBaseComponent;
class URammsRtpsSubsystem;

/**
 * Publishes a robot base's ROS-facing topics as the real robot's MIB does (rammp-rtps): the
 * odometry on rt/base/odom (nav_msgs/Odometry), the odom -> base_link transform on rt/tf, and
 * the IMU on rt/base/imu (sensor_msgs/Imu, frame base_imu_link).
 *
 * - Frames and units follow REP-103/105: metres, radians, x forward, y left, z up. Unreal's
 *   y points right, so positions and accelerations are mirrored in y, and rotations and angular
 *   velocities (pseudovectors) in x and z.
 * - Odometry is the base body's true motion (no wheel slip or drift model yet): the pose in an
 *   odom frame laid at the base's start (its position and heading, gravity-aligned), the twist
 *   in base_link, differenced between publishes on the robot's own clock.
 * - Stamps are the wall clock (UTC), as the real MIB's are (SNTP).
 *
 * URammsRtpsWorldSubsystem adds one to the possessed robot while Project Settings' Publish Base Topics is on. One
 * can also be placed by hand: that one publishes whatever that setting says (placing it is the choice), while RTPS
 * runs.
 */
UCLASS(ClassGroup = (Ramms), meta = (BlueprintSpawnableComponent))
class RAMMSRTPS_API URammsRtpsBaseTopicsComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	URammsRtpsBaseTopicsComponent();

	/** How often the topics go out (the real MIB: 50 Hz). Bounded by the frame rate: they go out from
	 *  the game thread's tick. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (ClampMin = "1.0", ClampMax = "1000.0"))
	float PublishRateHz = 50.0f;

	/** The body that is base_link: the robot's scene component of this name (RAMMP Gen1's MuJoCo chassis),
	 *  or the actor's root when it has none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	FName BaseBodyName = TEXT("chassis");

	/** The IMU on rt/base/imu: the robot's URammsIMUSensorComponent of this name, or its first one when None.
	 *  No IMU: no rt/base/imu. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	FName ImuComponentName = NAME_None;

	/** Publish only while this robot is the first local player's pawn, so one robot publishes the base topics at a
	 *  time, as one MIB does. A component placed by hand on another robot pauses, and resumes when that robot is
	 *  possessed. Off: always publish (several robots then need their own topic names). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	bool bOnlyWhilePossessed = true;

	/** Samples sent so far (odometry and TF go out together). */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	int32 OdometrySent = 0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	int32 ImuSent = 0;

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	bool			 Setup();
	void			 PublishOdometry();
	void			 PublishImu();
	USceneComponent* FindBaseBody() const;
	bool			 IsOwnerPossessed() const;
	/** The time the base body's pose is from: the robot's physics clock when it has one, else game time. */
	double PoseTime() const;

	TWeakObjectPtr<URammsRtpsSubsystem>		 Subsystem;
	TWeakObjectPtr<USceneComponent>			 BaseBody;
	TWeakObjectPtr<URammsIMUSensorComponent> Imu;
	TWeakObjectPtr<URammsRobotBaseComponent> RobotBase;
	bool									 bReady = false;
	// Per topic: a writer the participant refused leaves the other topics publishing.
	bool bOdomReady = false;
	bool bTfReady = false;
	bool bImuReady = false;

	bool	   bHaveOrigin = false;
	FTransform OdomOrigin = FTransform::Identity;
	bool	   bHavePrevious = false;
	FTransform PreviousPose = FTransform::Identity;
	double	   PreviousPoseTime = 0.0;
	FVector	   LinearVelocityBody = FVector::ZeroVector;  // cm/s, Unreal axes
	FVector	   AngularVelocityBody = FVector::ZeroVector; // rad/s, Unreal axes

	float  LastImuTimestamp = -1.0f;
	double NextPublishTime = 0.0;
};
