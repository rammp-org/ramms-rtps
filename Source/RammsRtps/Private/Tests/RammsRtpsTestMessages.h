// Copyright (c) 2026 RAMMP. MIT License.
//
// Unreal mirrors of rammp-rtps messages, for the CDR conformance tests (RammsRtpsCdrTests.cpp): each has its
// message's members in order, so FRammsRtpsCdr must encode it to the bytes espp's cdr::serialize writes for the
// rammp-rtps struct. They mix the ways a field gets its wire type:
// - natural C++ types (float, int16, uint8);
// - Blueprint types with a field override (a double sent as float32, an int64 as uint32: SetFieldWire, registered by
//   the test);
// - the wrapper structs (FRammsRtpsUInt32);
// - FVector / FQuat for geometry_msgs' Vector3, Point and Quaternion.
// Test-only: not BlueprintType. And a listener for the subsystem lifecycle test (RammsRtpsSubsystemTests.cpp).

#pragma once

#include "CoreMinimal.h"
#include "RammsRtpsSubsystem.h"
#include "RammsRtpsTypes.h"
#include "UObject/Object.h"
#include "RammsRtpsTestMessages.generated.h"

UENUM()
enum class ERammsRtpsTestAxis : uint8
{
	A0,
	A1,
	A2,
	A3,
	A4,
	A5,
	A6,
	A7,
};

USTRUCT()
struct FRammsRtpsTestTime
{
	GENERATED_BODY()
	UPROPERTY()
	int32 Sec = 0;
	UPROPERTY()
	FRammsRtpsUInt32 NanoSec;
};

USTRUCT()
struct FRammsRtpsTestHeader
{
	GENERATED_BODY()
	UPROPERTY()
	FRammsRtpsTestTime Stamp;
	UPROPERTY()
	FString FrameId;
};

USTRUCT()
struct FRammsRtpsTestPose
{
	GENERATED_BODY()
	UPROPERTY()
	FVector Position = FVector::ZeroVector;
	UPROPERTY()
	FQuat Orientation = FQuat::Identity;
};

USTRUCT()
struct FRammsRtpsTestPoseWithCovariance
{
	GENERATED_BODY()
	UPROPERTY()
	FRammsRtpsTestPose Pose;
	UPROPERTY()
	double Covariance[36] = {};
};

USTRUCT()
struct FRammsRtpsTestTwist
{
	GENERATED_BODY()
	UPROPERTY()
	FVector Linear = FVector::ZeroVector;
	UPROPERTY()
	FVector Angular = FVector::ZeroVector;
};

USTRUCT()
struct FRammsRtpsTestTwistWithCovariance
{
	GENERATED_BODY()
	UPROPERTY()
	FRammsRtpsTestTwist Twist;
	UPROPERTY()
	double Covariance[36] = {};
};

/** nav_msgs/Odometry. */
USTRUCT()
struct FRammsRtpsTestOdometry
{
	GENERATED_BODY()
	UPROPERTY()
	FRammsRtpsTestHeader Header;
	UPROPERTY()
	FString ChildFrameId;
	UPROPERTY()
	FRammsRtpsTestPoseWithCovariance Pose;
	UPROPERTY()
	FRammsRtpsTestTwistWithCovariance Twist;
};

USTRUCT()
struct FRammsRtpsTestTransform
{
	GENERATED_BODY()
	UPROPERTY()
	FVector Translation = FVector::ZeroVector;
	UPROPERTY()
	FQuat Rotation = FQuat::Identity;
};

USTRUCT()
struct FRammsRtpsTestTransformStamped
{
	GENERATED_BODY()
	UPROPERTY()
	FRammsRtpsTestHeader Header;
	UPROPERTY()
	FString ChildFrameId;
	UPROPERTY()
	FRammsRtpsTestTransform Transform;
};

/** tf2_msgs/TFMessage: a sequence of structs. */
USTRUCT()
struct FRammsRtpsTestTFMessage
{
	GENERATED_BODY()
	UPROPERTY()
	TArray<FRammsRtpsTestTransformStamped> Transforms;
};

/** sensor_msgs/Imu. */
USTRUCT()
struct FRammsRtpsTestImu
{
	GENERATED_BODY()
	UPROPERTY()
	FRammsRtpsTestHeader Header;
	UPROPERTY()
	FQuat Orientation = FQuat::Identity;
	UPROPERTY()
	double OrientationCovariance[9] = {};
	UPROPERTY()
	FVector AngularVelocity = FVector::ZeroVector;
	UPROPERTY()
	double AngularVelocityCovariance[9] = {};
	UPROPERTY()
	FVector LinearAcceleration = FVector::ZeroVector;
	UPROPERTY()
	double LinearAccelerationCovariance[9] = {};
};

/** sensor_msgs/Imu with Blueprint-style covariances: TArray<double> registered as fixed-length arrays (9). */
USTRUCT()
struct FRammsRtpsTestImuArrays
{
	GENERATED_BODY()
	UPROPERTY()
	FRammsRtpsTestHeader Header;
	UPROPERTY()
	FQuat Orientation = FQuat::Identity;
	UPROPERTY()
	TArray<double> OrientationCovariance;
	UPROPERTY()
	FVector AngularVelocity = FVector::ZeroVector;
	UPROPERTY()
	TArray<double> AngularVelocityCovariance;
	UPROPERTY()
	FVector LinearAcceleration = FVector::ZeroVector;
	UPROPERTY()
	TArray<double> LinearAccelerationCovariance;
};

/** sensor_msgs/JointState: sequences of strings and of doubles. */
USTRUCT()
struct FRammsRtpsTestJointState
{
	GENERATED_BODY()
	UPROPERTY()
	FRammsRtpsTestHeader Header;
	UPROPERTY()
	TArray<FString> Name;
	UPROPERTY()
	TArray<double> Position;
	UPROPERTY()
	TArray<double> Velocity;
	UPROPERTY()
	TArray<double> Effort;
};

/** rammp MotorState, in Blueprint types: the uint16/uint32/float members are int32/int64/double with field overrides. */
USTRUCT()
struct FRammsRtpsTestMotorState
{
	GENERATED_BODY()
	UPROPERTY()
	uint8 ApiVersion = 0;
	UPROPERTY()
	ERammsRtpsTestAxis AxisId = ERammsRtpsTestAxis::A0;
	UPROPERTY()
	uint8 Seq = 0;
	UPROPERTY()
	uint8 LastCmdSeq = 0;
	UPROPERTY()
	uint8 State = 0;
	UPROPERTY()
	uint8 Mode = 0;
	UPROPERTY()
	uint8 FaultCode = 0;
	UPROPERTY()
	uint8 ClearFaultAck = 0;
	UPROPERTY()
	uint8 VbusMeasured = 0;
	UPROPERTY()
	uint8 TuningAck = 0;
	UPROPERTY()
	int32 CmdAgeMs = 0;
	UPROPERTY()
	int32 DrvStatus = 0;
	UPROPERTY()
	int64 UptimeMs = 0;
	UPROPERTY()
	int64 FwVersion = 0;
	UPROPERTY()
	double Position = 0.0;
	UPROPERTY()
	double Velocity = 0.0;
	UPROPERTY()
	double TorqueEst = 0.0;
	UPROPERTY()
	double Iq = 0.0;
	UPROPERTY()
	double Id = 0.0;
	UPROPERTY()
	double Vbus = 0.0;
	UPROPERTY()
	double IbusEst = 0.0;
	UPROPERTY()
	double TorqueLimitEff = 0.0;
	UPROPERTY()
	double VelLimitEff = 0.0;
	UPROPERTY()
	double AccelLimitEff = 0.0;
	UPROPERTY()
	double Temps[4] = {};
	UPROPERTY()
	double SpeedKp = 0.0;
	UPROPERTY()
	double SpeedKi = 0.0;
	UPROPERTY()
	double HallPllHz = 0.0;
};

USTRUCT()
struct FRammsRtpsTestSeatState
{
	GENERATED_BODY()
	UPROPERTY()
	float FrontBackTilt = 0.0f;
	UPROPERTY()
	float LateralTilt = 0.0f;
	UPROPERTY()
	float Elevation = 0.0f;
	UPROPERTY()
	float Translation = 0.0f;
};

/** rammp MibStatus, in natural C++ types (float, int16, int64), with a nested struct and strings. */
USTRUCT()
struct FRammsRtpsTestMibStatus
{
	GENERATED_BODY()
	UPROPERTY()
	uint8 SystemState = 0;
	UPROPERTY()
	uint8 ActiveProfile = 0;
	UPROPERTY()
	FRammsRtpsTestSeatState CurrentSeatState;
	UPROPERTY()
	FString ErrorMessage;
	UPROPERTY()
	int64 EpochS = 0;
	UPROPERTY()
	float Speed = 0.0f;
	UPROPERTY()
	int16 UtcOffsetMin = 0;
	UPROPERTY()
	uint8 Seq = 0;
	UPROPERTY()
	FString StatusText;
	UPROPERTY()
	FString ErrorFooter;
};

USTRUCT()
struct FRammsRtpsTestDiagItem
{
	GENERATED_BODY()
	UPROPERTY()
	TArray<int32> Values;
};

/** rammp Diagnostics: a sequence of structs holding sequences of int32. */
USTRUCT()
struct FRammsRtpsTestDiagnostics
{
	GENERATED_BODY()
	UPROPERTY()
	uint8 Seq = 0;
	UPROPERTY()
	TArray<FRammsRtpsTestDiagItem> Items;
};

USTRUCT()
struct FRammsRtpsTestMotorSummary
{
	GENERATED_BODY()
	UPROPERTY()
	uint8 AxisId = 0;
	UPROPERTY()
	uint8 Online = 0;
	UPROPERTY()
	uint8 State = 0;
	UPROPERTY()
	uint8 FaultCode = 0;
	UPROPERTY()
	float Position = 0.0f;
	UPROPERTY()
	float Velocity = 0.0f;
	UPROPERTY()
	FString Label;
};

/** rammp Motors: a sequence of structs with strings. */
USTRUCT()
struct FRammsRtpsTestMotors
{
	GENERATED_BODY()
	UPROPERTY()
	uint8 Seq = 0;
	UPROPERTY()
	TArray<FRammsRtpsTestMotorSummary> Motors;
};

/** A sequence of strings alone: the PLAIN_CDR2 (final struct) decode test. */
USTRUCT()
struct FRammsRtpsTestNames
{
	GENERATED_BODY()
	UPROPERTY()
	TArray<FString> Names;
};

/** Every other mapping, for a round trip (no rammp type has them): bools, int8, unsigned C++ types, names, texts,
 *  arrays of bools, bytes and vectors, a C array of strings, a base struct's members. */
USTRUCT()
struct FRammsRtpsTestBase
{
	GENERATED_BODY()
	UPROPERTY()
	int32 BaseValue = 0;
};

USTRUCT()
struct FRammsRtpsTestEverything : public FRammsRtpsTestBase
{
	GENERATED_BODY()
	UPROPERTY()
	bool bFlag = false;
	UPROPERTY()
	int8 Small = 0;
	UPROPERTY()
	uint16 Medium = 0;
	UPROPERTY()
	uint32 Large = 0;
	UPROPERTY()
	uint64 Huge = 0;
	UPROPERTY()
	FName Name;
	UPROPERTY()
	FText Text;
	UPROPERTY()
	TArray<bool> Flags;
	UPROPERTY()
	TArray<uint8> Bytes;
	UPROPERTY()
	TArray<FVector> Points;
	UPROPERTY()
	FString Words[3];
	UPROPERTY()
	ERammsRtpsTestAxis Axis = ERammsRtpsTestAxis::A0;
	UPROPERTY()
	FRammsRtpsInt16 Wrapped16;
	UPROPERTY()
	FRammsRtpsFloat32 Wrapped32;
};

/** No members: IDL has no such struct, so the codec refuses it. */
USTRUCT()
struct FRammsRtpsTestEmpty
{
	GENERATED_BODY()
};

/** A sequence of empty structs: in XCDR1 a count with nothing after it. */
USTRUCT()
struct FRammsRtpsTestEmpties
{
	GENERATED_BODY()
	UPROPERTY()
	TArray<FRammsRtpsTestEmpty> Items;
};

/** Floating fields sent as integers (their wire types set in the test). */
USTRUCT()
struct FRammsRtpsTestFloatAsInt
{
	GENERATED_BODY()
	UPROPERTY()
	double AsU64 = 0.0;
	UPROPERTY()
	double AsI32 = 0.0;
};

/** An integer field sent as a double (its wire type set in the test). */
USTRUCT()
struct FRammsRtpsTestIntAsDouble
{
	GENERATED_BODY()
	UPROPERTY()
	int64 Value = 0;
};

/** A sequence of structs of 8 bytes at least each (Time: int32 + uint32). */
USTRUCT()
struct FRammsRtpsTestTimes
{
	GENERATED_BODY()
	UPROPERTY()
	TArray<FRammsRtpsTestTime> Items;
};

/** Counts a subsystem's On Started and On Stopping, and can stop or start it from them (the lifecycle test). */
UCLASS()
class URammsRtpsTestListener : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<URammsRtpsSubsystem> Rtps;

	int32						 Started = 0;
	int32						 Stopping = 0;
	bool						 bEndpointsOnStarted = false;
	bool						 bEndpointsOnStopping = false;
	bool						 bStopOnStarted = false;
	bool						 bStartOnStopping = false;
	bool						 bStopOnStopping = false;
	bool						 bStartReturned = true;
	FRammsRtpsParticipantOptions StartOptions;

	UFUNCTION()
	void OnStarted()
	{
		++Started;
		bEndpointsOnStarted = Rtps && Rtps->GetEndpoints() != nullptr;
		if (bStopOnStarted && Rtps)
		{
			bStopOnStarted = false;
			Rtps->Stop();
		}
	}

	UFUNCTION()
	void OnStopping()
	{
		++Stopping;
		bEndpointsOnStopping = Rtps && Rtps->GetEndpoints() != nullptr;
		if (bStartOnStopping && Rtps)
		{
			bStartOnStopping = false;
			bStartReturned = Rtps->Start(StartOptions);
		}
		if (bStopOnStopping && Rtps)
		{
			bStopOnStopping = false;
			Rtps->Stop();
		}
	}
};
