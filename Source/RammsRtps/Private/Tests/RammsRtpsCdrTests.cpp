// Copyright (c) 2026 RAMMP. MIT License.
//
// FRammsRtpsCdr against espp's cdr: each rammp-rtps message is filled with the same pseudo-random values as its
// Unreal mirror (RammsRtpsTestMessages.h), and the two encodings must be byte for byte the same, in XCDR1 and XCDR2.
// Then the native bytes must decode into the mirror and encode back to themselves, and the mirror's bytes must
// decode as the rammp-rtps type.
//
// Run: Automation RunTests Ramms.Rtps.Cdr

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && RAMMS_RTPS_WITH_NATIVE

	#include "Math/RandomStream.h"
	#include "RammpMessages.h"
	#include "RammsRtpsCdr.h"
	#include "StructUtils/InstancedStruct.h"
	#include "RammsRtpsNative.h"
	#include "Tests/RammsRtpsTestMessages.h"

	#include <limits>

namespace RammsRtpsCdrTest
{
	// Values exactly representable as float32 where the wire type is float32, so a double mirror sent as float32
	// carries the same bits as the native float.
	float F(FRandomStream& R)
	{
		return static_cast<float>(R.FRandRange(-1000.0, 1000.0));
	}

	double D(FRandomStream& R)
	{
		return R.FRandRange(-1.0e6, 1.0e6) + R.FRand() * 1.0e-6;
	}

	std::string S(FRandomStream& R, int32 MaxLen = 12)
	{
		const int32 Len = R.RandRange(0, MaxLen);
		std::string Out;
		for (int32 I = 0; I < Len; ++I)
		{
			Out.push_back(static_cast<char>('a' + R.RandRange(0, 25)));
		}
		return Out;
	}

	FString U(const std::string& Value)
	{
		return FString(UTF8_TO_TCHAR(Value.c_str()));
	}

	// --- Fill a rammp-rtps message and its mirror with the same values ------------------------------------------

	void Fill(FRandomStream& R, rammp::Header& N, FRammsRtpsTestHeader& M)
	{
		N.stamp.sec = R.RandRange(0, TNumericLimits<int32>::Max());
		N.stamp.nanosec = static_cast<uint32_t>(R.RandRange(0, 999999999));
		N.frame_id = S(R);
		M.Stamp.Sec = N.stamp.sec;
		M.Stamp.NanoSec.Value = N.stamp.nanosec;
		M.FrameId = U(N.frame_id);
	}

	void Fill(FRandomStream& R, rammp::Vector3& N, FVector& M)
	{
		N = { D(R), D(R), D(R) };
		M = FVector(N.x, N.y, N.z);
	}

	void Fill(FRandomStream& R, rammp::Point& N, FVector& M)
	{
		N = { D(R), D(R), D(R) };
		M = FVector(N.x, N.y, N.z);
	}

	void Fill(FRandomStream& R, rammp::Quaternion& N, FQuat& M)
	{
		N = { D(R), D(R), D(R), D(R) };
		M = FQuat(N.x, N.y, N.z, N.w);
	}

	template <std::size_t Count>
	void Fill(FRandomStream& R, std::array<double, Count>& N, double (&M)[Count])
	{
		for (std::size_t I = 0; I < Count; ++I)
		{
			N[I] = D(R);
			M[I] = N[I];
		}
	}

	void Fill(FRandomStream& R, rammp::Odometry& N, FRammsRtpsTestOdometry& M)
	{
		Fill(R, N.header, M.Header);
		N.child_frame_id = S(R);
		M.ChildFrameId = U(N.child_frame_id);
		Fill(R, N.pose.pose.position, M.Pose.Pose.Position);
		Fill(R, N.pose.pose.orientation, M.Pose.Pose.Orientation);
		Fill(R, N.pose.covariance, M.Pose.Covariance);
		Fill(R, N.twist.twist.linear, M.Twist.Twist.Linear);
		Fill(R, N.twist.twist.angular, M.Twist.Twist.Angular);
		Fill(R, N.twist.covariance, M.Twist.Covariance);
	}

	void Fill(FRandomStream& R, rammp::TFMessage& N, FRammsRtpsTestTFMessage& M)
	{
		const int32 Count = R.RandRange(0, 4);
		N.transforms.resize(Count);
		M.Transforms.SetNum(Count);
		for (int32 I = 0; I < Count; ++I)
		{
			Fill(R, N.transforms[I].header, M.Transforms[I].Header);
			N.transforms[I].child_frame_id = S(R);
			M.Transforms[I].ChildFrameId = U(N.transforms[I].child_frame_id);
			Fill(R, N.transforms[I].transform.translation, M.Transforms[I].Transform.Translation);
			Fill(R, N.transforms[I].transform.rotation, M.Transforms[I].Transform.Rotation);
		}
	}

	void Fill(FRandomStream& R, rammp::Imu& N, FRammsRtpsTestImu& M)
	{
		Fill(R, N.header, M.Header);
		Fill(R, N.orientation, M.Orientation);
		Fill(R, N.orientation_covariance, M.OrientationCovariance);
		Fill(R, N.angular_velocity, M.AngularVelocity);
		Fill(R, N.angular_velocity_covariance, M.AngularVelocityCovariance);
		Fill(R, N.linear_acceleration, M.LinearAcceleration);
		Fill(R, N.linear_acceleration_covariance, M.LinearAccelerationCovariance);
	}

	/** A fixed-length array into a TArray: sometimes short, so the encoder's padding is exercised (the native side
	 *  holds zeros there, the defaults it pads with). */
	template <std::size_t Count>
	void Fill(FRandomStream& R, std::array<double, Count>& N, TArray<double>& M)
	{
		const int32 Given = R.RandRange(0, 2) == 0 ? R.RandRange(0, static_cast<int32>(Count)) : static_cast<int32>(Count);
		M.Reset();
		for (std::size_t I = 0; I < Count; ++I)
		{
			N[I] = static_cast<int32>(I) < Given ? D(R) : 0.0;
			if (static_cast<int32>(I) < Given)
			{
				M.Add(N[I]);
			}
		}
	}

	void Fill(FRandomStream& R, rammp::Imu& N, FRammsRtpsTestImuArrays& M)
	{
		Fill(R, N.header, M.Header);
		Fill(R, N.orientation, M.Orientation);
		Fill(R, N.orientation_covariance, M.OrientationCovariance);
		Fill(R, N.angular_velocity, M.AngularVelocity);
		Fill(R, N.angular_velocity_covariance, M.AngularVelocityCovariance);
		Fill(R, N.linear_acceleration, M.LinearAcceleration);
		Fill(R, N.linear_acceleration_covariance, M.LinearAccelerationCovariance);
	}

	void RegisterImuArrayLengths()
	{
		const UScriptStruct* S = FRammsRtpsTestImuArrays::StaticStruct();
		FRammsRtpsCdr::SetFieldFixedLength(S, GET_MEMBER_NAME_CHECKED(FRammsRtpsTestImuArrays, OrientationCovariance), 9);
		FRammsRtpsCdr::SetFieldFixedLength(S, GET_MEMBER_NAME_CHECKED(FRammsRtpsTestImuArrays, AngularVelocityCovariance), 9);
		FRammsRtpsCdr::SetFieldFixedLength(S, GET_MEMBER_NAME_CHECKED(FRammsRtpsTestImuArrays, LinearAccelerationCovariance), 9);
	}

	void Fill(FRandomStream& R, rammp::JointState& N, FRammsRtpsTestJointState& M)
	{
		Fill(R, N.header, M.Header);
		const int32 Count = R.RandRange(0, 6);
		for (int32 I = 0; I < Count; ++I)
		{
			N.name.push_back(S(R));
			M.Name.Add(U(N.name.back()));
			N.position.push_back(D(R));
			M.Position.Add(N.position.back());
			N.velocity.push_back(D(R));
			M.Velocity.Add(N.velocity.back());
		}
		// A shorter effort sequence: the lengths are independent.
		for (int32 I = 0; I < Count / 2; ++I)
		{
			N.effort.push_back(D(R));
			M.Effort.Add(N.effort.back());
		}
	}

	void Fill(FRandomStream& R, rammp::MotorState& N, FRammsRtpsTestMotorState& M)
	{
		auto Byte = [&R]() { return static_cast<uint8_t>(R.RandRange(0, 255)); };
		N.api_version = Byte();
		M.ApiVersion = N.api_version;
		N.axis_id = static_cast<rammp::AxisId>(R.RandRange(0, 7));
		M.AxisId = static_cast<ERammsRtpsTestAxis>(static_cast<uint8>(N.axis_id));
		N.seq = Byte();
		M.Seq = N.seq;
		N.last_cmd_seq = Byte();
		M.LastCmdSeq = N.last_cmd_seq;
		N.state = static_cast<rammp::BoardState>(Byte());
		M.State = static_cast<uint8>(N.state);
		N.mode = static_cast<rammp::ControlMode>(Byte());
		M.Mode = static_cast<uint8>(N.mode);
		N.fault_code = static_cast<rammp::FaultCode>(Byte());
		M.FaultCode = static_cast<uint8>(N.fault_code);
		N.clear_fault_ack = Byte();
		M.ClearFaultAck = N.clear_fault_ack;
		N.vbus_measured = Byte();
		M.VbusMeasured = N.vbus_measured;
		N.tuning_ack = Byte();
		M.TuningAck = N.tuning_ack;
		N.cmd_age_ms = static_cast<uint16_t>(R.RandRange(0, 65535));
		M.CmdAgeMs = N.cmd_age_ms;
		N.drv_status = static_cast<uint16_t>(R.RandRange(0, 65535));
		M.DrvStatus = N.drv_status;
		N.uptime_ms = 0xF0000000u + static_cast<uint32_t>(R.RandRange(0, 1000)); // above int32's range
		M.UptimeMs = N.uptime_ms;
		N.fw_version = static_cast<uint32_t>(R.RandRange(0, TNumericLimits<int32>::Max()));
		M.FwVersion = N.fw_version;
		float*	Native[] = { &N.position, &N.velocity, &N.torque_est, &N.iq, &N.id, &N.vbus, &N.ibus_est, &N.torque_limit_eff, &N.vel_limit_eff, &N.accel_limit_eff };
		double* Mirror[] = { &M.Position, &M.Velocity, &M.TorqueEst, &M.Iq, &M.Id, &M.Vbus, &M.IbusEst, &M.TorqueLimitEff, &M.VelLimitEff, &M.AccelLimitEff };
		for (int32 I = 0; I < UE_ARRAY_COUNT(Native); ++I)
		{
			*Native[I] = F(R);
			*Mirror[I] = *Native[I];
		}
		for (int32 I = 0; I < 4; ++I)
		{
			N.temps[I] = F(R);
			M.Temps[I] = N.temps[I];
		}
		N.speed_kp = F(R);
		M.SpeedKp = N.speed_kp;
		N.speed_ki = F(R);
		M.SpeedKi = N.speed_ki;
		N.hall_pll_hz = F(R);
		M.HallPllHz = N.hall_pll_hz;
	}

	void Fill(FRandomStream& R, rammp::MibStatus& N, FRammsRtpsTestMibStatus& M)
	{
		N.system_state = static_cast<rammp::MibSystemState>(R.RandRange(0, 255));
		M.SystemState = static_cast<uint8>(N.system_state);
		N.active_profile = static_cast<rammp::DriveProfile>(R.RandRange(0, 255));
		M.ActiveProfile = static_cast<uint8>(N.active_profile);
		N.current_seat_state.front_back_tilt = F(R);
		N.current_seat_state.lateral_tilt = F(R);
		N.current_seat_state.elevation = F(R);
		N.current_seat_state.translation = F(R);
		M.CurrentSeatState.FrontBackTilt = N.current_seat_state.front_back_tilt;
		M.CurrentSeatState.LateralTilt = N.current_seat_state.lateral_tilt;
		M.CurrentSeatState.Elevation = N.current_seat_state.elevation;
		M.CurrentSeatState.Translation = N.current_seat_state.translation;
		N.error_message = S(R, 30);
		M.ErrorMessage = U(N.error_message);
		N.epoch_s = static_cast<int64_t>(R.RandRange(0, TNumericLimits<int32>::Max())) * 3 - 5;
		M.EpochS = N.epoch_s;
		N.speed = F(R);
		M.Speed = N.speed;
		N.utc_offset_min = static_cast<int16_t>(R.RandRange(-720, 840));
		M.UtcOffsetMin = N.utc_offset_min;
		N.seq = static_cast<uint8_t>(R.RandRange(0, 255));
		M.Seq = N.seq;
		N.status_text = S(R);
		M.StatusText = U(N.status_text);
		N.error_footer = S(R);
		M.ErrorFooter = U(N.error_footer);
	}

	void Fill(FRandomStream& R, rammp::Diagnostics& N, FRammsRtpsTestDiagnostics& M)
	{
		N.seq = static_cast<uint8_t>(R.RandRange(0, 255));
		M.Seq = N.seq;
		const int32 Items = R.RandRange(0, 4);
		N.items.resize(Items);
		M.Items.SetNum(Items);
		for (int32 I = 0; I < Items; ++I)
		{
			const int32 Values = R.RandRange(0, 5);
			for (int32 J = 0; J < Values; ++J)
			{
				N.items[I].values.push_back(R.RandRange(TNumericLimits<int32>::Lowest(), TNumericLimits<int32>::Max()));
				M.Items[I].Values.Add(N.items[I].values.back());
			}
		}
	}

	void Fill(FRandomStream& R, rammp::Motors& N, FRammsRtpsTestMotors& M)
	{
		N.seq = static_cast<uint8_t>(R.RandRange(0, 255));
		M.Seq = N.seq;
		const int32 Count = R.RandRange(0, 5);
		N.motors.resize(Count);
		M.Motors.SetNum(Count);
		for (int32 I = 0; I < Count; ++I)
		{
			auto& A = N.motors[I];
			auto& B = M.Motors[I];
			A.axis_id = static_cast<uint8_t>(R.RandRange(0, 255));
			B.AxisId = A.axis_id;
			A.online = static_cast<uint8_t>(R.RandRange(0, 1));
			B.Online = A.online;
			A.state = static_cast<rammp::BoardState>(R.RandRange(0, 255));
			B.State = static_cast<uint8>(A.state);
			A.fault_code = static_cast<rammp::FaultCode>(R.RandRange(0, 255));
			B.FaultCode = static_cast<uint8>(A.fault_code);
			A.position = F(R);
			B.Position = A.position;
			A.velocity = F(R);
			B.Velocity = A.velocity;
			A.label = S(R);
			B.Label = U(A.label);
		}
	}

	/** The MotorState mirror's Blueprint-typed members, forced to the native widths. */
	void RegisterMotorStateWires()
	{
		const UScriptStruct* S = FRammsRtpsTestMotorState::StaticStruct();
		FRammsRtpsCdr::SetFieldWire(S, GET_MEMBER_NAME_CHECKED(FRammsRtpsTestMotorState, CmdAgeMs), ERammsRtpsWire::U16);
		FRammsRtpsCdr::SetFieldWire(S, GET_MEMBER_NAME_CHECKED(FRammsRtpsTestMotorState, DrvStatus), ERammsRtpsWire::U16);
		FRammsRtpsCdr::SetFieldWire(S, GET_MEMBER_NAME_CHECKED(FRammsRtpsTestMotorState, UptimeMs), ERammsRtpsWire::U32);
		FRammsRtpsCdr::SetFieldWire(S, GET_MEMBER_NAME_CHECKED(FRammsRtpsTestMotorState, FwVersion), ERammsRtpsWire::U32);
		for (TFieldIterator<FDoubleProperty> It(S); It; ++It)
		{
			FRammsRtpsCdr::SetFieldWire(S, It->GetFName(), ERammsRtpsWire::F32);
		}
	}

	FString Hex(TConstArrayView<uint8> Bytes, int32 From, int32 Count)
	{
		FString Out;
		for (int32 I = From; I < FMath::Min(Bytes.Num(), From + Count); ++I)
		{
			Out += FString::Printf(TEXT("%02x "), Bytes[I]);
		}
		return Out;
	}

	/** The first differing byte, or -1. */
	int32 FirstDifference(TConstArrayView<uint8> A, TConstArrayView<uint8> B)
	{
		const int32 N = FMath::Min(A.Num(), B.Num());
		for (int32 I = 0; I < N; ++I)
		{
			if (A[I] != B[I])
			{
				return I;
			}
		}
		return A.Num() == B.Num() ? -1 : N;
	}

	/** One message type, Iterations random samples, both versions. */
	template <class Native, class Mirror>
	void Check(FAutomationTestBase& Test, const TCHAR* Name, int32 Seed, int32 Iterations = 25)
	{
		FRandomStream R(Seed);
		for (int32 Iter = 0; Iter < Iterations; ++Iter)
		{
			Native N{};
			Mirror M;
			Fill(R, N, M);
			for (const ERammsRtpsCdrVersion Version : { ERammsRtpsCdrVersion::Xcdr1, ERammsRtpsCdrVersion::Xcdr2 })
			{
				const TCHAR*			   VersionName = Version == ERammsRtpsCdrVersion::Xcdr1 ? TEXT("XCDR1") : TEXT("XCDR2");
				const std::vector<uint8_t> NativeBytesStd = ramms_rtps::encode(N, Version == ERammsRtpsCdrVersion::Xcdr1 ? ramms_rtps::CdrVersion::Xcdr1 : ramms_rtps::CdrVersion::Xcdr2);
				const TArray<uint8>		   NativeBytes(NativeBytesStd.data(), static_cast<int32>(NativeBytesStd.size()));
				if (!Test.TestTrue(FString::Printf(TEXT("%s %s: cdr::serialize encodes"), Name, VersionName), NativeBytes.Num() > 0))
				{
					return;
				}

				TArray<uint8> Ours;
				FString		  Error;
				if (!Test.TestTrue(FString::Printf(TEXT("%s %s: FRammsRtpsCdr encodes (%s)"), Name, VersionName, *Error),
						FRammsRtpsCdr::Encode(Mirror::StaticStruct(), &M, Version, Ours, &Error)))
				{
					return;
				}
				const int32 Diff = FirstDifference(Ours, NativeBytes);
				if (Diff >= 0)
				{
					Test.AddError(FString::Printf(TEXT("%s %s sample %d: %d bytes vs cdr::serialize's %d, first difference at byte %d: ours %s / cdr %s"), Name, VersionName, Iter, Ours.Num(),
						NativeBytes.Num(), Diff, *Hex(Ours, FMath::Max(0, Diff - 4), 12), *Hex(NativeBytes, FMath::Max(0, Diff - 4), 12)));
					return;
				}

				// cdr's bytes decode into the mirror and encode back to themselves.
				Mirror Decoded;
				if (!Test.TestTrue(FString::Printf(TEXT("%s %s: decodes cdr's bytes (%s)"), Name, VersionName, *Error), FRammsRtpsCdr::Decode(Mirror::StaticStruct(), &Decoded, NativeBytes, &Error)))
				{
					return;
				}
				TArray<uint8> Again;
				FRammsRtpsCdr::Encode(Mirror::StaticStruct(), &Decoded, Version, Again, &Error);
				if (!Test.TestEqual(FString::Printf(TEXT("%s %s: decode then encode gives cdr's bytes"), Name, VersionName), FirstDifference(Again, NativeBytes), -1))
				{
					return;
				}

				// Our bytes decode as the rammp-rtps type.
				Native Back{};
				Test.TestTrue(FString::Printf(TEXT("%s %s: cdr::deserialize reads our bytes"), Name, VersionName), ramms_rtps::decode(Ours.GetData(), static_cast<std::size_t>(Ours.Num()), Back));
			}
		}
	}
} // namespace RammsRtpsCdrTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsCdrConformance, "Ramms.Rtps.Cdr.Conformance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsCdrConformance::RunTest(const FString& Parameters)
{
	using namespace RammsRtpsCdrTest;
	RegisterMotorStateWires();
	Check<rammp::Odometry, FRammsRtpsTestOdometry>(*this, TEXT("Odometry"), 1);
	Check<rammp::TFMessage, FRammsRtpsTestTFMessage>(*this, TEXT("TFMessage"), 2);
	Check<rammp::Imu, FRammsRtpsTestImu>(*this, TEXT("Imu"), 3);
	Check<rammp::JointState, FRammsRtpsTestJointState>(*this, TEXT("JointState"), 4);
	Check<rammp::MotorState, FRammsRtpsTestMotorState>(*this, TEXT("MotorState"), 5);
	Check<rammp::MibStatus, FRammsRtpsTestMibStatus>(*this, TEXT("MibStatus"), 6);
	Check<rammp::Diagnostics, FRammsRtpsTestDiagnostics>(*this, TEXT("Diagnostics"), 7);
	Check<rammp::Motors, FRammsRtpsTestMotors>(*this, TEXT("Motors"), 8);

	// TArray fields as fixed-length arrays: short ones are padded with zeros, as the native arrays hold.
	RegisterImuArrayLengths();
	Check<rammp::Imu, FRammsRtpsTestImuArrays>(*this, TEXT("Imu (TArray covariances)"), 9);
	FRammsRtpsTestImuArrays TooLong;
	TooLong.OrientationCovariance.SetNumZeroed(10);
	TArray<uint8> Bytes;
	FString		  Error;
	TestFalse(TEXT("ten elements in a 9-element wire array do not encode"), FRammsRtpsCdr::Encode(FRammsRtpsTestImuArrays::StaticStruct(), &TooLong, ERammsRtpsCdrVersion::Xcdr1, Bytes, &Error));
	TestTrue(TEXT("and say why"), Error.Contains(TEXT("holds 9")));
	return true;
}

// The generated structs (RammpMessages.h) against the rammp-rtps types they mirror: random samples of every type the
// native library is built with (messages and service types, encoded by cdr::serialize) must decode into the generated
// struct and encode back to the same bytes, in XCDR1 and XCDR2. A rammp-rtps bump without a regeneration fails here.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsCdrGenerated, "Ramms.Rtps.Cdr.Generated",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsCdrGenerated::RunTest(const FString& Parameters)
{
	using namespace RammsRtpsCdrTest;
	TMap<FString, UScriptStruct*> Generated;
	for (const TPair<UScriptStruct*, FString>& Pair : RammsRtpsRammpStructs())
	{
		Generated.Add(Pair.Value, Pair.Key);
	}
	int32 Checked = 0;
	for (const std::string& NativeName : ramms_rtps::type_names())
	{
		const FString  Name = UTF8_TO_TCHAR(NativeName.c_str());
		UScriptStruct* Struct = Generated.FindRef(Name);
		if (!TestNotNull(FString::Printf(TEXT("%s has a generated struct (run Scripts/generate_messages.py)"), *Name), Struct))
		{
			continue;
		}
		for (uint32 Seed = 1; Seed <= 30; ++Seed)
		{
			for (const ERammsRtpsCdrVersion Version : { ERammsRtpsCdrVersion::Xcdr1, ERammsRtpsCdrVersion::Xcdr2 })
			{
				const TCHAR*			   VersionName = Version == ERammsRtpsCdrVersion::Xcdr1 ? TEXT("XCDR1") : TEXT("XCDR2");
				const std::vector<uint8_t> SampleStd = ramms_rtps::random_sample(NativeName, Seed, Version == ERammsRtpsCdrVersion::Xcdr1 ? ramms_rtps::CdrVersion::Xcdr1 : ramms_rtps::CdrVersion::Xcdr2);
				const TArray<uint8>		   Sample(SampleStd.data(), static_cast<int32>(SampleStd.size()));
				if (!TestTrue(FString::Printf(TEXT("%s: a native sample"), *Name), Sample.Num() > 0))
				{
					return false;
				}
				FInstancedStruct Message;
				Message.InitializeAs(Struct);
				FString Error;
				if (!TestTrue(FString::Printf(TEXT("%s %s seed %u: decodes into %s (%s)"), *Name, VersionName, Seed, *Struct->GetName(), *Error),
						FRammsRtpsCdr::Decode(Struct, Message.GetMutableMemory(), Sample, &Error)))
				{
					break;
				}
				TArray<uint8> Again;
				if (!TestTrue(FString::Printf(TEXT("%s %s seed %u: encodes back (%s)"), *Name, VersionName, Seed, *Error), FRammsRtpsCdr::Encode(Struct, Message.GetMemory(), Version, Again, &Error)))
				{
					break;
				}
				const int32 Diff = FirstDifference(Again, Sample);
				if (Diff >= 0)
				{
					AddError(FString::Printf(TEXT("%s %s seed %u: %d bytes vs cdr's %d, first difference at byte %d: ours %s / cdr %s"), *Name, VersionName, Seed, Again.Num(), Sample.Num(), Diff,
						*Hex(Again, FMath::Max(0, Diff - 4), 12), *Hex(Sample, FMath::Max(0, Diff - 4), 12)));
					break;
				}
				++Checked;
			}
		}
	}
	TestTrue(TEXT("some types were checked"), Checked > 0);
	AddInfo(FString::Printf(TEXT("%d samples of %d native types matched byte for byte"), Checked, static_cast<int32>(ramms_rtps::type_names().size())));

	// The registries the components rely on.
	TestEqual(TEXT("Odometry's type name"), FRammsRtpsMessageTypes::GetTypeName(FRammpOdometry::StaticStruct()), FString(TEXT("nav_msgs::msg::dds_::Odometry_")));
	TestEqual(TEXT("Odometry's default topic"), FRammsRtpsMessageTypes::GetDefaultTopic(FRammpOdometry::StaticStruct()), FString(TEXT("rt/base/odom")));
	TestEqual(TEXT("MotorState has no default topic (one per axis)"), FRammsRtpsMessageTypes::GetDefaultTopic(FRammpMotorState::StaticStruct()), FString());
	// SeatCommand's legacy and ROS topics use different type names: it resolves by topic only.
	TestEqual(TEXT("SeatCommand has no single type name"), FRammsRtpsMessageTypes::GetTypeName(FRammpSeatCommand::StaticStruct()), FString());
	TestEqual(TEXT("SeatCommand on its ROS topic"), FRammsRtpsMessageTypes::GetTypeName(FRammpSeatCommand::StaticStruct(), TEXT("rt/rammp/seat_command")),
		FString(TEXT("rammp_base_interfaces::msg::dds_::SeatCommand_")));
	TestEqual(TEXT("SeatCommand on its legacy topic"), FRammsRtpsMessageTypes::GetTypeName(FRammpSeatCommand::StaticStruct(), TEXT("rammp/joystick/seat_command")),
		FString(TEXT("rammp/msg/SeatCommand")));
	TestEqual(TEXT("Odometry on its topic, as without one"), FRammsRtpsMessageTypes::GetTypeName(FRammpOdometry::StaticStruct(), TEXT("rt/base/odom")),
		FString(TEXT("nav_msgs::msg::dds_::Odometry_")));
	FString		   Service;
	FString		   ServiceType;
	UScriptStruct* Response = nullptr;
	TestTrue(TEXT("AcquireControl is registered by its request"), FRammsRtpsServiceTypes::Find(FRammpAcquireControlRequest::StaticStruct(), Service, ServiceType, Response));
	TestEqual(TEXT("its name"), Service, FString(TEXT("/base/acquire_control")));
	TestTrue(TEXT("its response"), Response == FRammpAcquireControlResponse::StaticStruct());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsCdrRoundTrip, "Ramms.Rtps.Cdr.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsCdrRoundTrip::RunTest(const FString& Parameters)
{
	FRammsRtpsTestEverything In;
	In.BaseValue = -12345;
	In.bFlag = true;
	In.Small = -100;
	In.Medium = 65000;
	In.Large = 4000000000u;
	In.Huge = 18000000000000000000ull;
	In.Name = TEXT("base_link");
	In.Text = FText::FromString(TEXT("café ✓"));
	In.Flags = { true, false, true, true };
	In.Bytes = { 0, 1, 254, 255 };
	In.Points = { FVector(1.5, -2.25, 3.0), FVector(-4.0, 5.5, 6.75) };
	In.Words[0] = TEXT("one");
	In.Words[2] = TEXT("three");
	In.Axis = ERammsRtpsTestAxis::A5;
	In.Wrapped16.Value = -30000;
	In.Wrapped32.Value = 0.25;
	for (const ERammsRtpsCdrVersion Version : { ERammsRtpsCdrVersion::Xcdr1, ERammsRtpsCdrVersion::Xcdr2 })
	{
		TArray<uint8> Bytes;
		FString		  Error;
		if (!TestTrue(FString::Printf(TEXT("encodes (%s)"), *Error), FRammsRtpsCdr::Encode(FRammsRtpsTestEverything::StaticStruct(), &In, Version, Bytes, &Error)))
		{
			return false;
		}
		FRammsRtpsTestEverything Out;
		if (!TestTrue(FString::Printf(TEXT("decodes (%s)"), *Error), FRammsRtpsCdr::Decode(FRammsRtpsTestEverything::StaticStruct(), &Out, Bytes, &Error)))
		{
			return false;
		}
		TestEqual(TEXT("base member"), Out.BaseValue, In.BaseValue);
		TestTrue(TEXT("bool"), Out.bFlag);
		TestEqual(TEXT("int8"), Out.Small, In.Small);
		TestEqual(TEXT("uint16"), Out.Medium, In.Medium);
		TestEqual(TEXT("uint32"), Out.Large, In.Large);
		TestEqual(TEXT("uint64"), Out.Huge, In.Huge);
		TestEqual(TEXT("name"), Out.Name, In.Name);
		TestEqual(TEXT("text (UTF-8)"), Out.Text.ToString(), In.Text.ToString());
		TestEqual(TEXT("bools"), Out.Flags, In.Flags);
		TestEqual(TEXT("bytes"), Out.Bytes, In.Bytes);
		TestEqual(TEXT("vectors"), Out.Points.Num(), In.Points.Num());
		if (Out.Points.Num() == 2)
		{
			TestEqual(TEXT("vector"), Out.Points[1], In.Points[1]);
		}
		TestEqual(TEXT("C array of strings"), Out.Words[2], In.Words[2]);
		TestEqual(TEXT("C array of strings, empty"), Out.Words[1], FString());
		TestEqual(TEXT("enum"), Out.Axis, In.Axis);
		TestEqual(TEXT("int16 wrapper"), Out.Wrapped16.Value, In.Wrapped16.Value);
		TestEqual(TEXT("float32 wrapper"), Out.Wrapped32.Value, In.Wrapped32.Value);
	}

	// A value outside its wire type fails the encode.
	FRammsRtpsTestEverything Bad = In;
	Bad.Wrapped16.Value = 40000;
	TArray<uint8> Bytes;
	FString		  Error;
	TestFalse(TEXT("an int16 wrapper holding 40000 does not encode"), FRammsRtpsCdr::Encode(FRammsRtpsTestEverything::StaticStruct(), &Bad, ERammsRtpsCdrVersion::Xcdr1, Bytes, &Error));
	TestTrue(TEXT("and says why"), Error.Contains(TEXT("does not fit")));

	// Truncated and corrupt input fails cleanly.
	FRammsRtpsCdr::Encode(FRammsRtpsTestEverything::StaticStruct(), &In, ERammsRtpsCdrVersion::Xcdr1, Bytes, &Error);
	FRammsRtpsTestEverything Out;
	TestFalse(TEXT("a truncated sample does not decode"), FRammsRtpsCdr::Decode(FRammsRtpsTestEverything::StaticStruct(), &Out, TConstArrayView<uint8>(Bytes.GetData(), Bytes.Num() / 2), &Error));
	// XCDR1 payload offsets: BaseValue 0, bFlag 4, Small 5, Medium 6, Large 8, (pad) Huge 16, then Name's length at 24.
	// A length of 0xffffffff runs past the buffer.
	TArray<uint8> Corrupt = Bytes;
	for (int32 I = 0; I < 4; ++I)
	{
		Corrupt[4 + 24 + I] = 0xff;
	}
	TestFalse(TEXT("a string length past the end does not decode"), FRammsRtpsCdr::Decode(FRammsRtpsTestEverything::StaticStruct(), &Out, Corrupt, &Error));
	TestFalse(TEXT("an empty buffer does not decode"), FRammsRtpsCdr::Decode(FRammsRtpsTestEverything::StaticStruct(), &Out, TConstArrayView<uint8>(), &Error));

	// An empty struct has no CDR form (IDL has none; in XCDR1 a sequence of them would be a bare count): refused when
	// checked and when encoded, rather than written as samples no reader can take back.
	Error.Reset();
	TestFalse(TEXT("an empty struct cannot be encoded"), FRammsRtpsCdr::CanEncode(FRammsRtpsTestEmpty::StaticStruct(), &Error));
	TestTrue(FString::Printf(TEXT("and says why (%s)"), *Error), Error.Contains(TEXT("no members")));
	TestFalse(TEXT("nor a struct with a sequence of them"), FRammsRtpsCdr::CanEncode(FRammsRtpsTestEmpties::StaticStruct(), &Error));
	FRammsRtpsTestEmpties Empties;
	Empties.Items.SetNum(3);
	TArray<uint8> EmptyBytes;
	TestFalse(TEXT("and Encode refuses three of them"), FRammsRtpsCdr::Encode(FRammsRtpsTestEmpties::StaticStruct(), &Empties, ERammsRtpsCdrVersion::Xcdr1, EmptyBytes, &Error));

	// A floating field sent as an integer: its value, truncated, when it fits; refused when it does not (never an
	// undefined cast, and a uint64 is not always 0).
	FRammsRtpsCdr::SetFieldWire(FRammsRtpsTestFloatAsInt::StaticStruct(), TEXT("AsU64"), ERammsRtpsWire::U64);
	FRammsRtpsCdr::SetFieldWire(FRammsRtpsTestFloatAsInt::StaticStruct(), TEXT("AsI32"), ERammsRtpsWire::I32);
	FRammsRtpsTestFloatAsInt Floats;
	Floats.AsU64 = 12345.0;
	Floats.AsI32 = -7.0;
	TArray<uint8> FloatBytes;
	if (TestTrue(FString::Printf(TEXT("floats in range encode as integers (%s)"), *Error), FRammsRtpsCdr::Encode(FRammsRtpsTestFloatAsInt::StaticStruct(), &Floats, ERammsRtpsCdrVersion::Xcdr1, FloatBytes, &Error)))
	{
		FRammsRtpsTestFloatAsInt Back;
		TestTrue(TEXT("and decode"), FRammsRtpsCdr::Decode(FRammsRtpsTestFloatAsInt::StaticStruct(), &Back, FloatBytes, &Error));
		TestEqual(TEXT("12345.0 as a uint64 is 12345"), Back.AsU64, 12345.0);
		TestEqual(TEXT("-7.0 as an int32 is -7"), Back.AsI32, -7.0);
	}
	const double OutOfRange[][2] = { { -1.0, 0.0 }, { 1e30, 0.0 }, { std::numeric_limits<double>::quiet_NaN(), 0.0 }, { 1.0, 1e12 }, { 1.0, -3e9 } };
	for (const auto& Pair : OutOfRange)
	{
		Floats.AsU64 = Pair[0];
		Floats.AsI32 = Pair[1];
		TestFalse(FString::Printf(TEXT("(%g, %g) does not fit (uint64, int32)"), Pair[0], Pair[1]),
			FRammsRtpsCdr::Encode(FRammsRtpsTestFloatAsInt::StaticStruct(), &Floats, ERammsRtpsCdrVersion::Xcdr1, FloatBytes, &Error));
	}

	// An integer field sent as a double: a NaN on the wire is refused rather than cast.
	FRammsRtpsCdr::SetFieldWire(FRammsRtpsTestIntAsDouble::StaticStruct(), TEXT("Value"), ERammsRtpsWire::F64);
	FRammsRtpsTestIntAsDouble IntIn;
	IntIn.Value = 42;
	TArray<uint8>			  IntBytes;
	FRammsRtpsTestIntAsDouble IntOut;
	TestTrue(TEXT("an int sent as a double round-trips"), FRammsRtpsCdr::Encode(FRammsRtpsTestIntAsDouble::StaticStruct(), &IntIn, ERammsRtpsCdrVersion::Xcdr1, IntBytes, &Error) && FRammsRtpsCdr::Decode(FRammsRtpsTestIntAsDouble::StaticStruct(), &IntOut, IntBytes, &Error) && IntOut.Value == 42);
	const TArray<uint8> NaNBytes = { 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF8, 0x7F }; // CDR_LE, then a NaN
	TestFalse(TEXT("a NaN does not decode into an int"), FRammsRtpsCdr::Decode(FRammsRtpsTestIntAsDouble::StaticStruct(), &IntOut, NaNBytes, &Error));

	// A sequence count the bytes left cannot hold, at each element's fewest bytes (8 for a Time), is refused before
	// anything is allocated: 100 claimed in 100 bytes.
	TArray<uint8> Bomb = { 0x00, 0x01, 0x00, 0x00, 100, 0, 0, 0 };
	Bomb.AddZeroed(100);
	FRammsRtpsTestTimes Times;
	Error.Reset();
	TestFalse(TEXT("100 Times in 100 bytes do not decode"), FRammsRtpsCdr::Decode(FRammsRtpsTestTimes::StaticStruct(), &Times, Bomb, &Error));
	TestTrue(FString::Printf(TEXT("refused at the count (%s)"), *Error), Error.Contains(TEXT("cannot fit")));
	TestEqual(TEXT("nothing allocated"), Times.Items.Num(), 0);

	// PLAIN_CDR2 (a final struct: no struct DHEADER) still delimits a collection of strings: the collection's own
	// rule. { names: ["ab", "c"] }: DHEADER 18, count 2, "ab\0" (padded to 4), "c\0".
	const TArray<uint8> FinalNames = {
		0x00, 0x07, 0x00, 0x00,						  // PLAIN_CDR2, little-endian
		0x12, 0x00, 0x00, 0x00,						  // the sequence's DHEADER: 18 bytes follow
		0x02, 0x00, 0x00, 0x00,						  // 2 elements
		0x03, 0x00, 0x00, 0x00, 'a', 'b', 0x00, 0x00, // "ab" (length 3 with the NUL), padded to 4
		0x02, 0x00, 0x00, 0x00, 'c', 0x00,			  // "c"
	};
	FRammsRtpsTestNames Names;
	if (TestTrue(FString::Printf(TEXT("a final struct's sequence of strings decodes (%s)"), *Error), FRammsRtpsCdr::Decode(FRammsRtpsTestNames::StaticStruct(), &Names, FinalNames, &Error)))
	{
		TestEqual(TEXT("both names"), Names.Names.Num(), 2);
		TestEqual(TEXT("the second"), Names.Names.Num() == 2 ? Names.Names[1] : FString(), FString(TEXT("c")));
	}
	return true;
}

#endif
