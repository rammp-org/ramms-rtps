// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "RammpMessages.h"
#include "RammsRtpsRosLibrary.generated.h"

/**
 * Unreal <-> ROS (REP-103) for bindings and Blueprints that fill or read RTPS messages.
 *
 * Unreal: centimetres, left-handed, x forward, y right, z up. REP-103: metres, right-handed, x forward, y left, z up.
 * Mirroring y: a position or a linear vector is (x, -y, z) (and / 100 for lengths); a rotation keeps its angle with its
 * axis mirrored as a pseudovector, so a quaternion is (-x, y, -z, w) and an angular velocity (-x, y, -z).
 */
UCLASS()
class RAMMSRTPS_API URammsRtpsRosLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** An Unreal position (cm) as a ROS point (m). */
	UFUNCTION(BlueprintPure, Category = "RTPS|ROS")
	static FVector ToRosPosition(const FVector& UnrealCm) { return FVector(UnrealCm.X, -UnrealCm.Y, UnrealCm.Z) * 0.01; }

	/** A ROS point (m) as an Unreal position (cm). */
	UFUNCTION(BlueprintPure, Category = "RTPS|ROS")
	static FVector FromRosPosition(const FVector& RosM) { return FVector(RosM.X, -RosM.Y, RosM.Z) * 100.0; }

	/** An Unreal linear vector in ROS axes, times Scale (0.01 for cm/s -> m/s; 1 for m/s^2 already in SI). */
	UFUNCTION(BlueprintPure, Category = "RTPS|ROS")
	static FVector ToRosVector(const FVector& Unreal, double Scale = 1.0) { return FVector(Unreal.X, -Unreal.Y, Unreal.Z) * Scale; }

	/** A ROS linear vector in Unreal axes, times Scale (100 for m/s -> cm/s). */
	UFUNCTION(BlueprintPure, Category = "RTPS|ROS")
	static FVector FromRosVector(const FVector& Ros, double Scale = 1.0) { return FVector(Ros.X, -Ros.Y, Ros.Z) * Scale; }

	/** An Unreal rotation as a ROS quaternion. */
	UFUNCTION(BlueprintPure, Category = "RTPS|ROS")
	static FQuat ToRosQuaternion(const FQuat& Unreal) { return FQuat(-Unreal.X, Unreal.Y, -Unreal.Z, Unreal.W); }

	/** A ROS quaternion as an Unreal rotation. */
	UFUNCTION(BlueprintPure, Category = "RTPS|ROS")
	static FQuat FromRosQuaternion(const FQuat& Ros) { return FQuat(-Ros.X, Ros.Y, -Ros.Z, Ros.W); }

	/** An Unreal angular velocity (rad/s, a pseudovector) in ROS axes. */
	UFUNCTION(BlueprintPure, Category = "RTPS|ROS")
	static FVector ToRosAngularVelocity(const FVector& Unreal) { return FVector(-Unreal.X, Unreal.Y, -Unreal.Z); }

	/** A ROS angular velocity in Unreal axes. */
	UFUNCTION(BlueprintPure, Category = "RTPS|ROS")
	static FVector FromRosAngularVelocity(const FVector& Ros) { return FVector(-Ros.X, Ros.Y, -Ros.Z); }

	/** Now on the wall clock (UTC), as the real robots stamp (SNTP). */
	UFUNCTION(BlueprintPure, Category = "RTPS|ROS")
	static FRammpTime WallClockStamp();

	/** A header stamped now (wall clock) in FrameId. */
	UFUNCTION(BlueprintPure, Category = "RTPS|ROS")
	static FRammpHeader MakeHeader(const FString& FrameId);
};
