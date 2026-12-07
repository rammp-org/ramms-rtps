// Copyright (c) 2026 RAMMP. MIT License.
//
// Interface profiles and the ROS conversions, without a participant:
// - Ramms.Rtps.Profile.BuiltIn: the built-in RAMMP base profile resolves to the real MIB's topics and types; the
//   namespace rule; bindings refuse the wrong message type; the odometry and TF bindings, run on a robot, give its
//   pose in the odom frame in REP-103.
// - Ramms.Rtps.Ros: the conversions agree with each other (a rotated vector, an angular velocity's axis) on random
//   rotations, and with ROS's sense of turning (a right turn is a negative yaw).
//
// Run: Automation RunTests Ramms.Rtps

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

	#include "Components/SceneComponent.h"
	#include "GameFramework/Actor.h"
	#include "Math/RandomStream.h"
	#include "Misc/DateTime.h"
	#include "RammpMessages.h"
	#include "RammsRtpsBaseBindings.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsProfileBuiltIn, "Ramms.Rtps.Profile.BuiltIn", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsProfileBuiltIn::RunTest(const FString& Parameters)
{
	using namespace RammsRtpsProfileTest;

	// The built-in base: the real MIB's three topics, at its 50 Hz.
	const URammsRtpsInterfaceProfile* Profile = URammsRtpsInterfaceProfile::GetBuiltInBaseProfile();
	if (!TestNotNull(TEXT("the built-in base profile"), Profile) || !TestEqual(TEXT("three endpoints"), Profile->Endpoints.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("it is the same object each time"), Profile == URammsRtpsInterfaceProfile::GetBuiltInBaseProfile());
	struct FExpected
	{
		UScriptStruct* Type;
		const TCHAR*   Topic;
		const TCHAR*   TypeName;
		UClass*		   Binding;
	};
	const FExpected Expected[] = {
		{ FRammpOdometry::StaticStruct(), TEXT("rt/base/odom"), TEXT("nav_msgs::msg::dds_::Odometry_"), URammsRtpsOdometryBinding::StaticClass() },
		{ FRammpTFMessage::StaticStruct(), TEXT("rt/tf"), TEXT("tf2_msgs::msg::dds_::TFMessage_"), URammsRtpsBaseTfBinding::StaticClass() },
		{ FRammpImu::StaticStruct(), TEXT("rt/base/imu"), TEXT("sensor_msgs::msg::dds_::Imu_"), URammsRtpsImuBinding::StaticClass() },
	};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FRammsRtpsProfileEndpoint& Endpoint = Profile->Endpoints[Index];
		const FExpected&				 Want = Expected[Index];
		const FString					 What = Want.Topic;
		TestTrue(What + TEXT(": enabled publisher"), Endpoint.bEnabled && Endpoint.Kind == ERammsRtpsEndpointKind::Publish);
		TestEqual(What + TEXT(": 50 Hz"), Endpoint.RateHz, 50.0f);
		TestTrue(What + TEXT(": message type"), Endpoint.MessageType == Want.Type);
		TestTrue(What + TEXT(": binding"), Endpoint.Binding && Endpoint.Binding->GetClass() == Want.Binding);
		TestTrue(What + TEXT(": reliable"), Endpoint.Reliability == ERammsRtpsReliability::Reliable);
		// Resolved as the interface component resolves it: an empty topic and type name are the struct's own.
		const FString Topic = RammsRtps::ResolveTopic(Endpoint.Topic, Endpoint.MessageType);
		TestEqual(What + TEXT(": topic"), Topic, FString(Want.Topic));
		TestEqual(What + TEXT(": type name"), RammsRtps::ResolveTypeName(Endpoint.TypeName, Endpoint.MessageType, Topic), FString(Want.TypeName));
	}

	// The namespace: "{ns}" becomes the interface's, and an empty one leaves no doubled slash.
	URammsRtpsInterfaceComponent* Loose = NewObject<URammsRtpsInterfaceComponent>(GetTransientPackage());
	Loose->Namespace = TEXT("chair_2");
	TestEqual(TEXT("{ns} replaced"), RammsRtps::DdsTopic(Loose->ApplyNamespace(TEXT("/{ns}/cmd_vel"))), FString(TEXT("rt/chair_2/cmd_vel")));
	Loose->Namespace = TEXT("");
	TestEqual(TEXT("empty {ns} dropped"), RammsRtps::DdsTopic(Loose->ApplyNamespace(TEXT("/{ns}/cmd_vel"))), FString(TEXT("rt/cmd_vel")));

	// A binding refuses another message type, and a robot it cannot use, with a reason.
	FString			   Why;
	URammsRtpsBinding* WrongType = DuplicateObject<URammsRtpsBinding>(Profile->Endpoints[0].Binding, Loose);
	WrongType->MessageType = FRammpImu::StaticStruct();
	TestFalse(TEXT("odometry refuses an Imu message"), WrongType->Bind(nullptr, Why));
	TestTrue(FString::Printf(TEXT("and says why (%s)"), *Why), Why.Contains(TEXT("Odometry")));
	URammsRtpsBinding* NoRobot = DuplicateObject<URammsRtpsBinding>(Profile->Endpoints[0].Binding, Loose);
	NoRobot->MessageType = FRammpOdometry::StaticStruct();
	Why.Reset();
	TestFalse(TEXT("odometry refuses no robot"), NoRobot->Bind(nullptr, Why));
	TestFalse(TEXT("and says why"), Why.IsEmpty());

	// The odometry and TF bindings on a robot: its "chassis" is base_link, odom is where it started (heading only). The
	// bindings read only component transforms, so the robot needs no world (making one would flush the editor's async
	// loading into this test's log).
	{
		AActor*			 Robot = NewObject<AActor>(GetTransientPackage(), NAME_None, RF_Transient);
		USceneComponent* Chassis = NewObject<USceneComponent>(Robot, TEXT("chassis"));
		Robot->SetRootComponent(Chassis);
		const FVector  Start(1000.0, 2000.0, 30.0);
		const FRotator StartHeading(0.0, 30.0, 0.0);
		Robot->SetActorLocationAndRotation(Start, StartHeading);

		URammsRtpsInterfaceComponent* Interface = NewObject<URammsRtpsInterfaceComponent>(Robot, TEXT("RammsRtpsInterface"));
		auto						  Copy = [&](int32 Index) {
			 URammsRtpsBinding* Binding = DuplicateObject<URammsRtpsBinding>(Profile->Endpoints[Index].Binding, Interface);
			 Binding->MessageType = Profile->Endpoints[Index].MessageType;
			 return Binding;
		};
		URammsRtpsBinding* Odometry = Copy(0);
		URammsRtpsBinding* Tf = Copy(1);
		URammsRtpsBinding* Imu = Copy(2);
		Why.Reset();
		TestTrue(FString::Printf(TEXT("odometry binds to the robot (%s)"), *Why), Odometry->Bind(Robot, Why));
		TestTrue(FString::Printf(TEXT("TF binds to the robot (%s)"), *Why), Tf->Bind(Robot, Why));
		Why.Reset();
		TestFalse(TEXT("the IMU does not: the robot has none"), Imu->Bind(Robot, Why));
		TestTrue(FString::Printf(TEXT("and says so (%s)"), *Why), Why.Contains(TEXT("IMU")));

		FInstancedStruct Message;
		Message.InitializeAs(FRammpOdometry::StaticStruct());
		if (TestTrue(TEXT("odometry fills at the start"), Odometry->Fill(Message)))
		{
			const FRammpOdometry& Odom = Message.Get<FRammpOdometry>();
			TestTrue(TEXT("at the odom origin"), Near(Odom.pose.pose.position, FVector::ZeroVector));
			TestEqual(TEXT("frame_id"), Odom.header.frame_id, FString(TEXT("odom")));
			TestEqual(TEXT("child_frame_id"), Odom.child_frame_id, FString(TEXT("base_link")));
			TestTrue(TEXT("stamped with the wall clock"), FMath::Abs(Odom.header.stamp.sec - FDateTime::UtcNow().ToUnixTimestamp()) <= 2);
		}

		// 100 cm ahead and 50 cm to the right of where it started, turned 90 degrees right: in ROS's odom frame (x ahead,
		// y left, metres) that is (1, -0.5, 0), heading -90 degrees.
		Robot->SetActorLocationAndRotation(Start + StartHeading.RotateVector(FVector(100.0, 50.0, 0.0)), StartHeading + FRotator(0.0, 90.0, 0.0));
		const FQuat RightTurn(FVector::UnitZ(), FMath::DegreesToRadians(-90.0)); // in ROS's right-handed frame
		Message.InitializeAs(FRammpOdometry::StaticStruct());
		if (TestTrue(TEXT("odometry fills after the move"), Odometry->Fill(Message)))
		{
			const FRammpOdometry& Odom = Message.Get<FRammpOdometry>();
			const FVector		  Position = Odom.pose.pose.position;
			const FQuat			  Orientation = Odom.pose.pose.orientation;
			TestTrue(FString::Printf(TEXT("position (1, -0.5, 0) m: %s"), *Position.ToString()), Near(Position, FVector(1.0, -0.5, 0.0)));
			TestTrue(FString::Printf(TEXT("heading -90 degrees: %s"), *Orientation.ToString()), SameRotation(Orientation, RightTurn));
		}
		Message.InitializeAs(FRammpTFMessage::StaticStruct());
		if (TestTrue(TEXT("TF fills"), Tf->Fill(Message)) && TestEqual(TEXT("one transform"), Message.Get<FRammpTFMessage>().transforms.Num(), 1))
		{
			const FRammpTransformStamped& T = Message.Get<FRammpTFMessage>().transforms[0];
			TestEqual(TEXT("odom ->"), T.header.frame_id, FString(TEXT("odom")));
			TestEqual(TEXT("-> base_link"), T.child_frame_id, FString(TEXT("base_link")));
			TestTrue(TEXT("the same translation as odometry"), Near(T.transform.translation, FVector(1.0, -0.5, 0.0)));
			TestTrue(TEXT("the same rotation"), SameRotation(T.transform.rotation, RightTurn));
		}
	}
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
