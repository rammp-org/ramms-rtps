// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsBaseTopicsComponent.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Misc/DateTime.h"
#include "RammsIMUSensorComponent.h"
#include "RammsImuMath.h"
#include "RammsRobotBaseComponent.h"
#include "RammsRtpsNative.h"
#include "RammsRtpsSubsystem.h"

#if RAMMS_RTPS_WITH_NATIVE
namespace
{
	// --- Unreal (cm, left-handed, y right) -> REP-103 (m, right-handed, y left) ---------------

	rammp::Vector3 ToRosVector(const FVector& V, double Scale)
	{
		return { V.X * Scale, -V.Y * Scale, V.Z * Scale };
	}

	rammp::Point ToRosPoint(const FVector& Cm)
	{
		return { Cm.X * 0.01, -Cm.Y * 0.01, Cm.Z * 0.01 };
	}

	// Mirroring y keeps a rotation's angle and mirrors its axis as a pseudovector: (-x, y, -z).
	rammp::Quaternion ToRosQuaternion(const FQuat& Q)
	{
		return { -Q.X, Q.Y, -Q.Z, Q.W };
	}

	rammp::Vector3 ToRosAngularVelocity(const FVector& RadPerSecond)
	{
		return { -RadPerSecond.X, RadPerSecond.Y, -RadPerSecond.Z };
	}

	// The wall clock, UTC: what the real MIB stamps with.
	rammp::Time WallStamp()
	{
		const int64 Ticks = (FDateTime::UtcNow() - FDateTime(1970, 1, 1)).GetTicks(); // 100 ns
		return { static_cast<int32_t>(Ticks / ETimespan::TicksPerSecond),
			static_cast<uint32_t>((Ticks % ETimespan::TicksPerSecond) * 100) };
	}
} // namespace
#endif

URammsRtpsBaseTopicsComponent::URammsRtpsBaseTopicsComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	// After physics, so the base body's pose is this frame's.
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void URammsRtpsBaseTopicsComponent::BeginPlay()
{
	Super::BeginPlay();
	bReady = Setup();
	SetComponentTickEnabled(bReady);
}

bool URammsRtpsBaseTopicsComponent::Setup()
{
#if RAMMS_RTPS_WITH_NATIVE
	const UWorld*			 World = GetWorld();
	UGameInstance*			 GameInstance = World ? World->GetGameInstance() : nullptr;
	URammsRtpsSubsystem*	 Rtps = GameInstance ? GameInstance->GetSubsystem<URammsRtpsSubsystem>() : nullptr;
	ramms_rtps::Participant* Participant = Rtps ? Rtps->GetParticipant() : nullptr;
	if (!Participant)
	{
		return false; // RTPS is off: nothing to do
	}
	Subsystem = Rtps;

	AActor* Owner = GetOwner();
	BaseBody = FindBaseBody();
	RobotBase = Owner ? Owner->FindComponentByClass<URammsRobotBaseComponent>() : nullptr;
	if (Owner)
	{
		TInlineComponentArray<URammsIMUSensorComponent*> Imus(Owner);
		for (URammsIMUSensorComponent* Candidate : Imus)
		{
			if (ImuComponentName.IsNone() || Candidate->GetFName() == ImuComponentName)
			{
				Imu = Candidate;
				break;
			}
		}
	}

	// One writer per topic per participant: a component added again (a robot re-possessed) reuses them. A writer
	// the participant refuses gives its claim back, so the next attempt adds it again rather than publishing into
	// nothing.
	// A topic a publisher component already has (or another type) is left alone, with a warning, rather than
	// publishing into a writer of another type.
	auto Writer = [this, Rtps, Participant](const auto& Topic) {
		const FString				Name = UTF8_TO_TCHAR(Topic.name);
		FString						Error;
		const ERammsRtpsWriterClaim Claim = Rtps->ClaimWriter(Name, UTF8_TO_TCHAR(Topic.type), &Error);
		if (Claim == ERammsRtpsWriterClaim::Shared)
		{
			return true;
		}
		if (Claim == ERammsRtpsWriterClaim::Conflict)
		{
			UE_LOG(LogRammsRtps, Warning, TEXT("%s: not publishing %s: %s"), *GetNameSafe(GetOwner()), *Name, *Error);
			return false;
		}
		if (Participant->add_writer(Topic, ramms_rtps::Reliability::Reliable))
		{
			return true;
		}
		Rtps->ReleaseWriter(Name);
		return false;
	};
	// Each topic on its own: one that cannot be written (the pool is full) leaves the others publishing.
	bOdomReady = BaseBody.IsValid() && Writer(rammp::kBaseOdom);
	bTfReady = BaseBody.IsValid() && Writer(rammp::kTf);
	bImuReady = Imu.IsValid() && Writer(rammp::kBaseImu);
	if (BaseBody.IsValid() && (!bOdomReady || !bTfReady))
	{
		UE_LOG(LogRammsRtps, Warning, TEXT("%s: the participant refused a writer for %s (see the log)"), *GetNameSafe(Owner),
			!bOdomReady && !bTfReady ? TEXT("rt/base/odom and rt/tf") : (!bOdomReady ? TEXT("rt/base/odom") : TEXT("rt/tf")));
	}
	if (Imu.IsValid() && !bImuReady)
	{
		UE_LOG(LogRammsRtps, Warning, TEXT("%s: the participant refused a writer for rt/base/imu (see the log)"), *GetNameSafe(Owner));
	}

	UE_LOG(LogRammsRtps, Log, TEXT("%s: publishing%s%s%s from %s at %.0f Hz"), *GetNameSafe(Owner), bOdomReady ? TEXT(" rt/base/odom") : TEXT(""),
		bTfReady ? TEXT(" rt/tf") : TEXT(""), bImuReady ? *FString::Printf(TEXT(" rt/base/imu (%s)"), *Imu->GetName()) : TEXT(" (no rt/base/imu)"),
		BaseBody.IsValid() ? *BaseBody->GetName() : TEXT("(no base body)"), PublishRateHz);
	return bOdomReady || bTfReady || bImuReady;
#else
	return false;
#endif
}

bool URammsRtpsBaseTopicsComponent::IsOwnerPossessed() const
{
	const UWorld*			 World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	return Controller && Controller->GetPawn() == GetOwner();
}

USceneComponent* URammsRtpsBaseTopicsComponent::FindBaseBody() const
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return nullptr;
	}
	if (!BaseBodyName.IsNone())
	{
		TInlineComponentArray<USceneComponent*> Scene(Owner);
		for (USceneComponent* Candidate : Scene)
		{
			if (Candidate && Candidate->GetFName() == BaseBodyName)
			{
				return Candidate;
			}
		}
		UE_LOG(LogRammsRtps, Log, TEXT("%s has no component named %s: base_link is the actor's root"), *Owner->GetName(),
			*BaseBodyName.ToString());
	}
	return Owner->GetRootComponent();
}

double URammsRtpsBaseTopicsComponent::PoseTime() const
{
	if (const URammsRobotBaseComponent* Base = RobotBase.Get())
	{
		const double T = Base->GetTransformTime();
		if (T >= 0.0)
		{
			return T;
		}
	}
	const UWorld* World = GetWorld();
	return World ? World->GetTimeSeconds() : 0.0;
}

void URammsRtpsBaseTopicsComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bReady || !Subsystem.IsValid() || !Subsystem->IsRunning())
	{
		return;
	}
	// One robot publishes the base topics at a time, as one MIB does: a component on a robot given up pauses
	// (one placed by hand stays, and resumes when its robot is possessed again).
	if (bOnlyWhilePossessed && !IsOwnerPossessed())
	{
		// No twist differenced across the pause, and none from before it: the first odometry after it says zero.
		bHavePrevious = false;
		LinearVelocityBody = FVector::ZeroVector;
		AngularVelocityBody = FVector::ZeroVector;
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now < NextPublishTime)
	{
		return;
	}
	NextPublishTime = RammsRtps::NextSlot(NextPublishTime, 1.0 / FMath::Max(1.0f, PublishRateHz), Now);
	PublishOdometry();
	PublishImu();
}

void URammsRtpsBaseTopicsComponent::PublishOdometry()
{
#if RAMMS_RTPS_WITH_NATIVE
	const USceneComponent*	 Body = BaseBody.Get();
	ramms_rtps::Participant* Participant = Subsystem.IsValid() ? Subsystem->GetParticipant() : nullptr;
	if (!Body || !Participant || (!bOdomReady && !bTfReady))
	{
		return;
	}
	const FTransform Pose = Body->GetComponentTransform();
	const double	 Time = PoseTime();
	if (!bHaveOrigin)
	{
		// odom: where the base started, gravity-aligned (its heading only).
		OdomOrigin = FTransform(FRotator(0.0, Pose.Rotator().Yaw, 0.0).Quaternion(), Pose.GetLocation());
		bHaveOrigin = true;
	}
	if (bHavePrevious && Time < PreviousPoseTime)
	{
		// The clock went back (the physics was reset, or it switched from game time to the robot's): start the
		// differencing again rather than freeze it, then jump.
		bHavePrevious = false;
		LinearVelocityBody = FVector::ZeroVector;
		AngularVelocityBody = FVector::ZeroVector;
	}
	if (bHavePrevious && Time > PreviousPoseTime)
	{
		const double  Dt = Time - PreviousPoseTime;
		const FVector LinearWorld = (Pose.GetLocation() - PreviousPose.GetLocation()) / Dt;
		const FVector AngularWorld = RammsImuMath::AngularVelocityBetween(PreviousPose.GetRotation(), Pose.GetRotation(), Dt);
		LinearVelocityBody = Pose.GetRotation().UnrotateVector(LinearWorld);
		AngularVelocityBody = Pose.GetRotation().UnrotateVector(AngularWorld);
	}
	if (!bHavePrevious || Time > PreviousPoseTime)
	{
		PreviousPose = Pose;
		PreviousPoseTime = Time;
		bHavePrevious = true;
	}

	const FTransform  InOdom = Pose.GetRelativeTransform(OdomOrigin);
	const rammp::Time Stamp = WallStamp();

	rammp::Odometry Odom{};
	Odom.header.stamp = Stamp;
	Odom.header.frame_id = rammp::kOdomFrame;
	Odom.child_frame_id = rammp::kBaseFrame;
	Odom.pose.pose.position = ToRosPoint(InOdom.GetLocation());
	Odom.pose.pose.orientation = ToRosQuaternion(InOdom.GetRotation());
	Odom.twist.twist.linear = ToRosVector(LinearVelocityBody, 0.01);
	Odom.twist.twist.angular = ToRosAngularVelocity(AngularVelocityBody);
	const bool bOdom = bOdomReady && Participant->publish(rammp::kBaseOdom, Odom);

	rammp::TFMessage		 Tf{};
	rammp::TransformStamped& OdomToBase = Tf.transforms.emplace_back();
	OdomToBase.header.stamp = Stamp;
	OdomToBase.header.frame_id = rammp::kOdomFrame;
	OdomToBase.child_frame_id = rammp::kBaseFrame;
	const rammp::Point Position = ToRosPoint(InOdom.GetLocation());
	OdomToBase.transform.translation = { Position.x, Position.y, Position.z };
	OdomToBase.transform.rotation = ToRosQuaternion(InOdom.GetRotation());
	const bool bTf = bTfReady && Participant->publish(rammp::kTf, Tf);

	if (bOdom || bTf)
	{
		++OdometrySent;
	}
#endif
}

void URammsRtpsBaseTopicsComponent::PublishImu()
{
#if RAMMS_RTPS_WITH_NATIVE
	const URammsIMUSensorComponent* Sensor = Imu.Get();
	ramms_rtps::Participant*		Participant = Subsystem.IsValid() ? Subsystem->GetParticipant() : nullptr;
	if (!Sensor || !Participant || !bImuReady)
	{
		return;
	}
	const FIMUSensorData Data = Sensor->GetIMUData();
	if (Data.Timestamp == LastImuTimestamp)
	{
		return; // no new measurement since the last publish
	}
	LastImuTimestamp = Data.Timestamp;

	rammp::Imu Msg{};
	Msg.header.stamp = WallStamp();
	Msg.header.frame_id = rammp::kBaseImuFrame;
	Msg.orientation = ToRosQuaternion(Data.Orientation);
	Msg.angular_velocity = ToRosAngularVelocity(Data.AngularVelocity * (UE_DOUBLE_PI / 180.0)); // deg/s -> rad/s
	Msg.linear_acceleration = ToRosVector(Data.LinearAcceleration, 0.01);						// cm/s^2 -> m/s^2
	// Covariances all zero: not known (sensor_msgs/Imu).
	if (Participant->publish(rammp::kBaseImu, Msg))
	{
		++ImuSent;
	}
#endif
}
