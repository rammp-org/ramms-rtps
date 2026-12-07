// Copyright (c) 2026 RAMMP. MIT License.
//
// Interface profiles and the ROS conversions, without a participant:
// - Ramms.Rtps.Profile.Namespace: "{ns}" in a profile's topics, and the RAMMP types' own topics and type names.
// - Ramms.Rtps.Ros: the conversions agree with each other (a rotated vector, an angular velocity's axis) on random
//   rotations, and with ROS's sense of turning (a right turn is a negative yaw).
//
// Run: Automation RunTests Ramms.Rtps

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

	#include "Math/RandomStream.h"
	#include "RammpMessages.h"
	#include "RammsRtpsComponentUtils.h"
	#include "RammsRtpsInterfaceComponent.h"
	#include "RammsRtpsInterfaceProfile.h"
	#include "RammsRtpsRosLibrary.h"

namespace RammsRtpsProfileTest
{
	bool Near(const FVector& A, const FVector& B, double Tolerance = 1e-6)
	{
		return A.Equals(B, Tolerance);
	}

	/** Same rotation: q and -q are. */
	bool SameRotation(const FQuat& A, const FQuat& B, double Tolerance = 1e-6)
	{
		return A.Equals(B, Tolerance) || A.Equals(-B, Tolerance);
	}
} // namespace RammsRtpsProfileTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsProfileNamespace, "Ramms.Rtps.Profile.Namespace", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsProfileNamespace::RunTest(const FString& Parameters)
{
	// "{ns}" becomes the interface's namespace, and an empty one leaves no doubled slash.
	URammsRtpsInterfaceComponent* Interface = NewObject<URammsRtpsInterfaceComponent>(GetTransientPackage());
	Interface->Namespace = TEXT("chair_2");
	TestEqual(TEXT("{ns} replaced"), RammsRtps::DdsTopic(Interface->ApplyNamespace(TEXT("/{ns}/cmd_vel"))), FString(TEXT("rt/chair_2/cmd_vel")));
	Interface->Namespace = TEXT("");
	TestEqual(TEXT("empty {ns} dropped"), RammsRtps::DdsTopic(Interface->ApplyNamespace(TEXT("/{ns}/cmd_vel"))), FString(TEXT("rt/cmd_vel")));
	// A RAMMP message type brings its topic and DDS type name: an endpoint with neither set uses them.
	const FString Topic = RammsRtps::ResolveTopic(TEXT(""), FRammpOdometry::StaticStruct());
	TestEqual(TEXT("Odometry's default topic"), Topic, FString(TEXT("rt/base/odom")));
	TestEqual(TEXT("and its type name"), RammsRtps::ResolveTypeName(TEXT(""), FRammpOdometry::StaticStruct(), Topic), FString(TEXT("nav_msgs::msg::dds_::Odometry_")));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsRos, "Ramms.Rtps.Ros", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsRos::RunTest(const FString& Parameters)
{
	using namespace RammsRtpsProfileTest;
	using Ros = URammsRtpsRosLibrary;

	TestTrue(TEXT("position: cm to m, y mirrored"), Near(Ros::ToRosPosition(FVector(100.0, 200.0, 300.0)), FVector(1.0, -2.0, 3.0)));
	TestTrue(TEXT("vector: y mirrored, scaled"), Near(Ros::ToRosVector(FVector(10.0, 20.0, 30.0), 0.01), FVector(0.1, -0.2, 0.3)));
	// Unreal's yaw turns x toward y, which is right; ROS's positive yaw turns left.
	TestTrue(TEXT("a right turn is a negative yaw"), SameRotation(Ros::ToRosQuaternion(FRotator(0.0, 90.0, 0.0).Quaternion()), FQuat(FVector::UnitZ(), FMath::DegreesToRadians(-90.0))));
	// Unreal's positive pitch is nose up; ROS's (about y, left) is nose down.
	TestTrue(TEXT("nose up is a negative pitch"), SameRotation(Ros::ToRosQuaternion(FRotator(30.0, 0.0, 0.0).Quaternion()), FQuat(FVector::UnitY(), FMath::DegreesToRadians(-30.0))));

	FRandomStream Random(20261206);
	for (int32 Index = 0; Index < 200; ++Index)
	{
		const FQuat	  Rotation = FRotator(Random.FRandRange(-180.0, 180.0), Random.FRandRange(-180.0, 180.0), Random.FRandRange(-180.0, 180.0)).Quaternion();
		const FVector V(Random.FRandRange(-500.0, 500.0), Random.FRandRange(-500.0, 500.0), Random.FRandRange(-500.0, 500.0));
		// A vector rotated in Unreal, converted, is the converted vector rotated by the converted rotation.
		const FVector ViaUnreal = Ros::ToRosVector(Rotation.RotateVector(V));
		const FVector ViaRos = Ros::ToRosQuaternion(Rotation).RotateVector(Ros::ToRosVector(V));
		if (!Near(ViaUnreal, ViaRos, 1e-6))
		{
			AddError(FString::Printf(TEXT("rotation %s: %s vs %s"), *Rotation.ToString(), *ViaUnreal.ToString(), *ViaRos.ToString()));
			break;
		}
		// An angular velocity is a rotation's axis times its rate: its conversion is the converted rotation's axis.
		FVector Axis;
		double	Angle = 0.0;
		Rotation.ToAxisAndAngle(Axis, Angle);
		FVector RosAxis;
		double	RosAngle = 0.0;
		Ros::ToRosQuaternion(Rotation).ToAxisAndAngle(RosAxis, RosAngle);
		if (!Near(Ros::ToRosAngularVelocity(Axis * Angle), RosAxis * RosAngle, 1e-6))
		{
			AddError(FString::Printf(TEXT("angular velocity about %s"), *Axis.ToString()));
			break;
		}
		// Each conversion has its inverse.
		if (!Near(Ros::FromRosPosition(Ros::ToRosPosition(V)), V, 1e-9) || !SameRotation(Ros::FromRosQuaternion(Ros::ToRosQuaternion(Rotation)), Rotation, 1e-12)
			|| !Near(Ros::FromRosAngularVelocity(Ros::ToRosAngularVelocity(V)), V, 1e-12) || !Near(Ros::FromRosVector(Ros::ToRosVector(V, 0.01), 100.0), V, 1e-9))
		{
			AddError(TEXT("a conversion is not undone by its inverse"));
			break;
		}
	}

	const FRammpTime Stamp = Ros::WallClockStamp();
	TestTrue(TEXT("wall-clock seconds are UTC's"), FMath::Abs(Stamp.sec - FDateTime::UtcNow().ToUnixTimestamp()) <= 2);
	TestTrue(TEXT("nanoseconds under a second"), Stamp.nanosec >= 0 && Stamp.nanosec < 1000000000);
	return !HasAnyErrors();
}

#endif
