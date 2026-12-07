// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsBaseBindings.h"

#include "GameFramework/Actor.h"
#include "RammpMessages.h"
#include "RammsIMUSensorComponent.h"
#include "RammsImuMath.h"
#include "RammsRobotBaseComponent.h"
#include "RammsRtpsInterfaceComponent.h"
#include "RammsRtpsNative.h"
#include "RammsRtpsRosLibrary.h"

using Ros = URammsRtpsRosLibrary;

// --- Base body -------------------------------------------------------------------------------------------------------

bool URammsRtpsBaseBodyBinding::Bind_Implementation(AActor* Robot, FString& Why)
{
	if (!Robot)
	{
		Why = TEXT("no robot");
		return false;
	}
	USceneComponent* Found = nullptr;
	if (!BaseBodyName.IsNone())
	{
		TInlineComponentArray<USceneComponent*> Scene(Robot);
		for (USceneComponent* Candidate : Scene)
		{
			if (Candidate && Candidate->GetFName() == BaseBodyName)
			{
				Found = Candidate;
				break;
			}
		}
	}
	Body = Found ? Found : Robot->GetRootComponent();
	RobotBase = Robot->FindComponentByClass<URammsRobotBaseComponent>();
	if (!Body.IsValid())
	{
		Why = TEXT("the robot has no base body");
		return false;
	}
	if (!Found && !BaseBodyName.IsNone())
	{
		UE_LOG(LogRammsRtps, Log, TEXT("%s: %s has no component named %s: base_link is the actor's root (%s)"), *GetClass()->GetName(), *Robot->GetName(),
			*BaseBodyName.ToString(), *Body->GetName());
	}
	return true;
}

bool URammsRtpsBaseBodyBinding::PoseInOdom(FTransform& Out) const
{
	URammsRtpsInterfaceComponent* Interface = GetInterface();
	const USceneComponent*		  Base = Body.Get();
	if (!Interface || !Base)
	{
		return false;
	}
	Out = Base->GetComponentTransform().GetRelativeTransform(Interface->GetOdomOrigin(Base));
	return true;
}

double URammsRtpsBaseBodyBinding::PoseTime() const
{
	if (const URammsRobotBaseComponent* Base = RobotBase.Get())
	{
		const double T = Base->GetTransformTime();
		if (T >= 0.0)
		{
			return T;
		}
	}
	const UWorld* World = Body.IsValid() ? Body->GetWorld() : nullptr;
	return World ? World->GetTimeSeconds() : 0.0;
}

// --- Odometry --------------------------------------------------------------------------------------------------------

bool URammsRtpsOdometryBinding::Bind_Implementation(AActor* Robot, FString& Why)
{
	Restart();
	return ExpectMessageType(FRammpOdometry::StaticStruct(), Why) && Super::Bind_Implementation(Robot, Why);
}

void URammsRtpsOdometryBinding::Resumed_Implementation()
{
	Restart(); // no twist differenced across the pause, and none from before it
}

void URammsRtpsOdometryBinding::Restart()
{
	bHavePrevious = false;
	LinearBody = FVector::ZeroVector;
	AngularBody = FVector::ZeroVector;
}

bool URammsRtpsOdometryBinding::Fill_Implementation(FInstancedStruct& Message)
{
	FRammpOdometry*		   Odom = Message.GetMutablePtr<FRammpOdometry>();
	const USceneComponent* Base = Body.Get();
	FTransform			   InOdom;
	if (!Odom || !Base || !PoseInOdom(InOdom))
	{
		return false;
	}
	const FTransform Pose = Base->GetComponentTransform();
	const double	 Time = PoseTime();
	// A pause (not possessed) restarts the differencing through Resumed; a slow rate or a hitch is differenced across, as
	// the average over the interval. A clock that went back (the physics was reset) restarts it.
	if (bHavePrevious && Time < PreviousTime)
	{
		Restart();
	}
	if (bHavePrevious && Time > PreviousTime)
	{
		const double  Dt = Time - PreviousTime;
		const FVector LinearWorld = (Pose.GetLocation() - PreviousPose.GetLocation()) / Dt;
		const FVector AngularWorld = RammsImuMath::AngularVelocityBetween(PreviousPose.GetRotation(), Pose.GetRotation(), Dt);
		LinearBody = Pose.GetRotation().UnrotateVector(LinearWorld);
		AngularBody = Pose.GetRotation().UnrotateVector(AngularWorld);
	}
	if (!bHavePrevious || Time > PreviousTime)
	{
		PreviousPose = Pose;
		PreviousTime = Time;
		bHavePrevious = true;
	}

	Odom->header = Ros::MakeHeader(OdomFrame);
	Odom->child_frame_id = BaseFrame;
	Odom->pose.pose.position = Ros::ToRosPosition(InOdom.GetLocation());
	Odom->pose.pose.orientation = Ros::ToRosQuaternion(InOdom.GetRotation());
	Odom->twist.twist.linear = Ros::ToRosVector(LinearBody, 0.01);
	Odom->twist.twist.angular = Ros::ToRosAngularVelocity(AngularBody);
	return true;
}

// --- TF --------------------------------------------------------------------------------------------------------------

bool URammsRtpsBaseTfBinding::Bind_Implementation(AActor* Robot, FString& Why)
{
	return ExpectMessageType(FRammpTFMessage::StaticStruct(), Why) && Super::Bind_Implementation(Robot, Why);
}

bool URammsRtpsBaseTfBinding::Fill_Implementation(FInstancedStruct& Message)
{
	FRammpTFMessage* Tf = Message.GetMutablePtr<FRammpTFMessage>();
	FTransform		 InOdom;
	if (!Tf || !PoseInOdom(InOdom))
	{
		return false;
	}
	FRammpTransformStamped& OdomToBase = Tf->transforms.AddDefaulted_GetRef();
	OdomToBase.header = Ros::MakeHeader(OdomFrame);
	OdomToBase.child_frame_id = BaseFrame;
	OdomToBase.transform.translation = Ros::ToRosPosition(InOdom.GetLocation());
	OdomToBase.transform.rotation = Ros::ToRosQuaternion(InOdom.GetRotation());
	return true;
}

// --- IMU -------------------------------------------------------------------------------------------------------------

bool URammsRtpsImuBinding::Bind_Implementation(AActor* Robot, FString& Why)
{
	if (!ExpectMessageType(FRammpImu::StaticStruct(), Why))
	{
		return false;
	}
	Imu.Reset();
	LastTimestamp = -1.0f;
	if (Robot)
	{
		TInlineComponentArray<URammsIMUSensorComponent*> Imus(Robot);
		for (URammsIMUSensorComponent* Candidate : Imus)
		{
			if (ImuComponentName.IsNone() || Candidate->GetFName() == ImuComponentName)
			{
				Imu = Candidate;
				break;
			}
		}
	}
	if (!Imu.IsValid())
	{
		Why = ImuComponentName.IsNone() ? TEXT("the robot has no IMU sensor component") : FString::Printf(TEXT("the robot has no IMU named %s"), *ImuComponentName.ToString());
		return false;
	}
	return true;
}

bool URammsRtpsImuBinding::Fill_Implementation(FInstancedStruct& Message)
{
	FRammpImu*						Msg = Message.GetMutablePtr<FRammpImu>();
	const URammsIMUSensorComponent* Sensor = Imu.Get();
	if (!Msg || !Sensor)
	{
		return false;
	}
	const FIMUSensorData Data = Sensor->GetIMUData();
	if (Data.Timestamp == LastTimestamp)
	{
		return false; // no new measurement since the last sample
	}
	LastTimestamp = Data.Timestamp;
	Msg->header = Ros::MakeHeader(Frame);
	Msg->orientation = Ros::ToRosQuaternion(Data.Orientation);
	Msg->angular_velocity = Ros::ToRosAngularVelocity(Data.AngularVelocity * (UE_DOUBLE_PI / 180.0)); // deg/s -> rad/s
	Msg->linear_acceleration = Ros::ToRosVector(Data.LinearAcceleration, 0.01);						  // cm/s^2 -> m/s^2
	// Covariances all zero: not known (sensor_msgs/Imu).
	return true;
}
