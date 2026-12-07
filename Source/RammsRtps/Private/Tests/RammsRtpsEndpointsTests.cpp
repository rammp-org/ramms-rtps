// Copyright (c) 2026 RAMMP. MIT License.
//
// FRammsRtpsEndpoints over the wire, in one process: a "sim" participant with the endpoints, and a "peer" participant
// standing in for robot software (typed rammp-rtps endpoints, as robot code has), on a test-only domain.
// 1. The peer publishes Odometry; the sim's subscription decodes it into the Unreal mirror, equal to what was sent.
// 2. The sim publishes the JointState mirror; the peer's typed reader gets the same values.
// 3. The sim calls a service the peer serves; 4. the peer calls a service the sim serves (deferred responder).
//
// Run: Automation RunTests Ramms.Rtps.Endpoints

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && RAMMS_RTPS_WITH_NATIVE

	#include "HAL/PlatformProcess.h"
	#include "HAL/PlatformTime.h"
	#include "RammsRtpsCdr.h"
	#include "RammsRtpsEndpoints.h"
	#include "RammsRtpsNative.h"
	#include "Tests/RammsRtpsTestMessages.h"

	#include <atomic>
	#include "HAL/CriticalSection.h"
	#include "Misc/Optional.h"
	#include "Misc/ScopeLock.h"

namespace RammsRtpsEndpointsTest
{
	// Away from 0 (robots) and 46 (the sim's default).
	constexpr uint8 Domain = 199;
	const TCHAR*	IncService = TEXT("/ramms_rtps_test_inc");
	const TCHAR*	DecService = TEXT("/ramms_rtps_test_dec");
	const TCHAR*	TimeService = TEXT("ramms_rtps_test::srv::dds_::Time");

	TArray<uint8> EncodeTime(int32 Sec, int64 NanoSec)
	{
		FRammsRtpsTestTime T;
		T.Sec = Sec;
		T.NanoSec.Value = NanoSec;
		TArray<uint8> Bytes;
		FRammsRtpsCdr::Encode(FRammsRtpsTestTime::StaticStruct(), &T, ERammsRtpsCdrVersion::Xcdr1, Bytes);
		return Bytes;
	}

	/** The peer's side of a Time request, with the native stream directly (as robot code with a CdrWriter would). */
	std::vector<uint8_t> PeerTime(int32 Sec, uint32 NanoSec)
	{
		ramms_rtps::CdrWriter W;
		W.begin_struct();
		W.write_i32(Sec);
		W.write_u32(NanoSec);
		W.end_struct();
		return W.take();
	}

	bool PeerReadTime(const uint8_t* Data, std::size_t Size, int32& Sec, uint32& NanoSec)
	{
		ramms_rtps::CdrReader R(Data, Size);
		R.begin_struct();
		Sec = R.read_i32();
		NanoSec = R.read_u32();
		R.end_struct();
		return R.ok();
	}
} // namespace RammsRtpsEndpointsTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsEndpointsLoopback, "Ramms.Rtps.Endpoints.Loopback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsEndpointsLoopback::RunTest(const FString& Parameters)
{
	using namespace RammsRtpsEndpointsTest;

	ramms_rtps::ParticipantConfig SimConfig;
	SimConfig.domain_id = Domain;
	ramms_rtps::ParticipantConfig PeerConfig;
	PeerConfig.domain_id = Domain;
	ramms_rtps::Participant Sim(SimConfig);
	ramms_rtps::Participant Peer(PeerConfig);
	if (!Sim.start() || !Peer.start())
	{
		AddError(TEXT("the participants did not start (no usable network interface?)"));
		return false;
	}

	bool bOk = true;
	{
		FRammsRtpsEndpoints Endpoints(Sim);
		FString				Error;
		FRammsRtpsQos		Qos;

		// 1. Peer -> sim: Odometry.
		rammp::Odometry Sent{};
		Sent.header.stamp = { 123, 456789 };
		Sent.header.frame_id = "odom";
		Sent.child_frame_id = "base_link";
		Sent.pose.pose.position = { 1.5, -2.0, 0.25 };
		Sent.pose.pose.orientation = { 0.0, 0.0, 0.38268343236, 0.92387953251 };
		Sent.twist.twist.linear = { 0.4, 0.0, 0.0 };
		Sent.twist.twist.angular = { 0.0, 0.0, -0.3 };
		Sent.pose.covariance[0] = 0.01;
		TestTrue(TEXT("peer adds an Odometry writer"), Peer.add_writer(rammp::kBaseOdom));
		TArray<TArray<uint8>> OdomSamples;
		const int32			  Sub = Endpoints.Subscribe(
			  TEXT("rt/base/odom"), UTF8_TO_TCHAR(rammp::kBaseOdom.type), Qos, ERammsRtpsDelivery::EverySample, 64,
			  [&OdomSamples](TConstArrayView<uint8> Bytes) { OdomSamples.Emplace(Bytes); }, Error);
		TestTrue(FString::Printf(TEXT("sim subscribes to rt/base/odom (%s)"), *Error), Sub != 0);

		// 2. Sim -> peer: JointState (the mirror).
		FRammsRtpsTestJointState Joints;
		Joints.Header.Stamp.Sec = 77;
		Joints.Header.Stamp.NanoSec.Value = 4000000000ll; // above int32: a uint32 on the wire
		Joints.Header.FrameId = TEXT("base_link");
		Joints.Name = { TEXT("left_wheel"), TEXT("right_wheel") };
		Joints.Position = { 1.25, -3.5 };
		Joints.Velocity = { 0.5, 0.75 };
		TArray<uint8> JointBytes;
		TestTrue(TEXT("the JointState mirror encodes"), FRammsRtpsCdr::Encode(FRammsRtpsTestJointState::StaticStruct(), &Joints, ERammsRtpsCdrVersion::Xcdr1, JointBytes, &Error));
		TestTrue(FString::Printf(TEXT("sim adds a JointState writer (%s)"), *Error),
			Endpoints.AddWriter(TEXT("rt/base/joint_states"), UTF8_TO_TCHAR(rammp::kBaseJointStates.type), Qos, Error));
		FCriticalSection  PeerMutex;
		rammp::JointState PeerJoints{};
		std::atomic<int>  PeerJointCount{ 0 };
		Peer.add_reader(rammp::kBaseJointStates, [&](const rammp::JointState& Msg) {
			FScopeLock Lock(&PeerMutex);
			PeerJoints = Msg;
			++PeerJointCount;
		});

		// 3. Peer serves Inc (sec + 1); the sim calls it.
		TestTrue(TEXT("peer serves Inc"), Peer.add_service_server(TCHAR_TO_UTF8(IncService), TCHAR_TO_UTF8(TimeService), [](const uint8_t* Data, std::size_t Size, ramms_rtps::ServiceResponder Responder) {
			int32  Sec = 0;
			uint32 NanoSec = 0;
			if (PeerReadTime(Data, Size, Sec, NanoSec))
			{
				const std::vector<uint8_t> Reply = PeerTime(Sec + 1, NanoSec);
				Responder.reply(Reply.data(), Reply.size());
			}
		}));
		bool	bCallDone = false;
		bool	bCallOk = false;
		int32	CallSec = 0;
		FString CallError;
		Endpoints.Call(IncService, TimeService, EncodeTime(41, 7), 10.0, [&](bool bReplyOk, TConstArrayView<uint8> Reply, const FString& Why) {
			bCallDone = true;
			bCallOk = bReplyOk;
			CallError = Why;
			FRammsRtpsTestTime T;
			if (bReplyOk && FRammsRtpsCdr::Decode(FRammsRtpsTestTime::StaticStruct(), &T, Reply))
			{
				CallSec = T.Sec;
			}
		});

		// 4. The sim serves Dec (sec - 1), answering through the deferred responder; the peer calls it.
		const int32 ServerId = Endpoints.AddServiceServer(
			DecService, TimeService, ERammsRtpsBand::Normal,
			[this, &Endpoints](TConstArrayView<uint8> Request, FRammsRtpsResponder Responder) {
				FRammsRtpsTestTime T;
				if (FRammsRtpsCdr::Decode(FRammsRtpsTestTime::StaticStruct(), &T, Request))
				{
					// A responder said to be another server's neither answers nor uses up the request.
					FRammsRtpsResponder Elsewhere = Responder;
					Elsewhere.Server += 1;
					TestFalse(TEXT("another server's responder does not answer"), Endpoints.Respond(Elsewhere, EncodeTime(0, 0)));
					Endpoints.Discard(Elsewhere);
					Endpoints.Respond(Responder, EncodeTime(T.Sec - 1, T.NanoSec.Value));
				}
			},
			Error);
		TestTrue(FString::Printf(TEXT("sim serves Dec (%s)"), *Error), ServerId != 0);
		std::shared_ptr<ramms_rtps::ServiceClient> PeerClient = Peer.add_service_client(TCHAR_TO_UTF8(DecService), TCHAR_TO_UTF8(TimeService));
		TestTrue(TEXT("peer has a Dec client"), PeerClient != nullptr);
		std::atomic<bool>  bPeerCalled{ false };
		std::atomic<int32> PeerReplySec{ TNumericLimits<int32>::Min() };

		const double Start = FPlatformTime::Seconds();
		const double Deadline = Start + 20.0;
		while (FPlatformTime::Seconds() < Deadline)
		{
			const double Now = FPlatformTime::Seconds();
			Peer.publish(rammp::kBaseOdom, Sent);
			Endpoints.Publish(TEXT("rt/base/joint_states"), JointBytes);
			if (PeerClient && !bPeerCalled && PeerClient->server_count() > 0)
			{
				const std::vector<uint8_t> Request = PeerTime(100, 5);
				bPeerCalled = PeerClient->call_async(
					Request.data(), Request.size(), [&PeerReplySec](const uint8_t* Data, std::size_t Size) {
						int32  Sec = 0;
						uint32 NanoSec = 0;
						if (PeerReadTime(Data, Size, Sec, NanoSec))
						{
							PeerReplySec = Sec;
						}
					},
					nullptr);
			}
			Endpoints.Drain();
			if (OdomSamples.Num() > 0 && PeerJointCount > 0 && bCallDone && PeerReplySec != TNumericLimits<int32>::Min())
			{
				break;
			}
			FPlatformProcess::Sleep(0.05f);
		}

		// 1.
		if (TestTrue(TEXT("the sim received the peer's Odometry"), OdomSamples.Num() > 0))
		{
			FRammsRtpsTestOdometry Got;
			TestTrue(FString::Printf(TEXT("it decodes as the mirror (%s)"), *Error), FRammsRtpsCdr::Decode(FRammsRtpsTestOdometry::StaticStruct(), &Got, OdomSamples.Last(), &Error));
			TestEqual(TEXT("frame_id"), Got.Header.FrameId, FString(TEXT("odom")));
			TestEqual(TEXT("child_frame_id"), Got.ChildFrameId, FString(TEXT("base_link")));
			TestEqual(TEXT("stamp.nanosec"), Got.Header.Stamp.NanoSec.Value, static_cast<int64>(456789));
			TestEqual(TEXT("position.x"), Got.Pose.Pose.Position.X, 1.5);
			TestEqual(TEXT("orientation.w"), Got.Pose.Pose.Orientation.W, 0.92387953251);
			TestEqual(TEXT("angular.z"), Got.Twist.Twist.Angular.Z, -0.3);
			TestEqual(TEXT("covariance[0]"), Got.Pose.Covariance[0], 0.01);
		}
		// 2.
		if (TestTrue(TEXT("the peer received the sim's JointState"), PeerJointCount > 0))
		{
			FScopeLock Lock(&PeerMutex);
			TestEqual(TEXT("names"), static_cast<int32>(PeerJoints.name.size()), 2);
			TestTrue(TEXT("name[1]"), PeerJoints.name.size() == 2 && PeerJoints.name[1] == "right_wheel");
			TestTrue(TEXT("position[1]"), PeerJoints.position.size() == 2 && PeerJoints.position[1] == -3.5);
			TestEqual(TEXT("nanosec above int32"), static_cast<int64>(PeerJoints.header.stamp.nanosec), 4000000000ll);
			TestTrue(TEXT("no effort"), PeerJoints.effort.empty());
		}
		// 3.
		TestTrue(FString::Printf(TEXT("the sim's call of the peer's Inc was answered (%s)"), *CallError), bCallDone && bCallOk);
		TestEqual(TEXT("Inc(41) = 42"), CallSec, 42);
		// 4.
		TestEqual(TEXT("the peer's call of the sim's Dec: Dec(100) = 99"), PeerReplySec.load(), 99);

		// The sharing rules, no network needed: a topic's writers and readers agree on type and QoS, and a topic
		// belongs to the typed path (the base topics) or to publisher components, never both.
		FRammsRtpsQos BestEffort;
		BestEffort.Reliability = ERammsRtpsReliability::BestEffort;
		TestFalse(TEXT("a second writer with other QoS is refused"),
			Endpoints.AddWriter(TEXT("rt/base/joint_states"), UTF8_TO_TCHAR(rammp::kBaseJointStates.type), BestEffort, Error));
		TestEqual(TEXT("a publisher component's topic is not the typed path's"),
			Endpoints.ClaimTypedWriter(TEXT("rt/base/joint_states"), UTF8_TO_TCHAR(rammp::kBaseJointStates.type), Error), ERammsRtpsWriterClaim::Conflict);
		TestEqual(TEXT("a free topic is the typed path's"), Endpoints.ClaimTypedWriter(TEXT("rt/ramms_test/typed"), TEXT("T"), Error), ERammsRtpsWriterClaim::New);
		TestEqual(TEXT("and shared with it again"), Endpoints.ClaimTypedWriter(TEXT("rt/ramms_test/typed"), TEXT("T"), Error), ERammsRtpsWriterClaim::Shared);
		TestEqual(TEXT("but not with another type"), Endpoints.ClaimTypedWriter(TEXT("rt/ramms_test/typed"), TEXT("U"), Error), ERammsRtpsWriterClaim::Conflict);
		TestFalse(TEXT("nor with a publisher component"), Endpoints.AddWriter(TEXT("rt/ramms_test/typed"), TEXT("T"), Qos, Error));
		Endpoints.ReleaseTypedWriter(TEXT("rt/ramms_test/typed"));
		TestEqual(TEXT("a released claim is new again"), Endpoints.ClaimTypedWriter(TEXT("rt/ramms_test/typed"), TEXT("T"), Error), ERammsRtpsWriterClaim::New);
		TestEqual(TEXT("a second subscriber with other QoS is refused"),
			Endpoints.Subscribe(
				TEXT("rt/base/odom"), UTF8_TO_TCHAR(rammp::kBaseOdom.type), BestEffort, ERammsRtpsDelivery::EverySample, 16, [](TConstArrayView<uint8>) {}, Error),
			0);

		bOk = !HasAnyErrors();
		// Stopped here, before the state the callbacks capture (by reference, above) goes: their threads are joined.
		Peer.stop();
		Sim.stop();
	}
	return bOk;
}

// Services across a component's play and a stall:
// 1. A served service whose server was removed (its component left play, a level travelled) can be served again with
//    the same type and band, and the peer's calls reach the new handler; an old id cannot remove the new binding.
// 2. A call's deadline counts from Call(): time before the first drain (a loading stall) counts.
// 3. A reply that arrives after the deadline fails the call, even when the game thread drains it later.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsEndpointsServices, "Ramms.Rtps.Endpoints.Services",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsEndpointsServices::RunTest(const FString& Parameters)
{
	using namespace RammsRtpsEndpointsTest;
	const TCHAR* Rebound = TEXT("/ramms_rtps_test_rebound");
	const TCHAR* Absent = TEXT("/ramms_rtps_test_absent");
	const TCHAR* Late = TEXT("/ramms_rtps_test_late");

	ramms_rtps::ParticipantConfig SimConfig;
	SimConfig.domain_id = Domain;
	ramms_rtps::ParticipantConfig PeerConfig;
	PeerConfig.domain_id = Domain;
	ramms_rtps::Participant Sim(SimConfig);
	ramms_rtps::Participant Peer(PeerConfig);
	if (!Sim.start() || !Peer.start())
	{
		AddError(TEXT("the participants did not start (no usable network interface?)"));
		return false;
	}

	bool bOk = true;
	{
		FRammsRtpsEndpoints Endpoints(Sim);
		FString				Error;
		auto				Answer = [&Endpoints](int32 Add) {
			   return [&Endpoints, Add](TConstArrayView<uint8> Request, FRammsRtpsResponder Responder) {
				   FRammsRtpsTestTime T;
				   if (FRammsRtpsCdr::Decode(FRammsRtpsTestTime::StaticStruct(), &T, Request))
				   {
					   Endpoints.Respond(Responder, EncodeTime(T.Sec + Add, T.NanoSec.Value));
				   }
			   };
		};

		// 1.
		const int32 First = Endpoints.AddServiceServer(Rebound, TimeService, ERammsRtpsBand::Normal, Answer(1), Error);
		TestTrue(FString::Printf(TEXT("the sim serves the service (%s)"), *Error), First != 0);
		TestEqual(TEXT("a second server while the first serves is refused"), Endpoints.AddServiceServer(Rebound, TimeService, ERammsRtpsBand::Normal, Answer(2), Error), 0);
		TestEqual(TEXT("nor one spelled without the leading slash: the same DDS topics"), Endpoints.AddServiceServer(TEXT("ramms_rtps_test_rebound"), TimeService, ERammsRtpsBand::Normal, Answer(2), Error), 0);
		TestEqual(TEXT("nor one with spaces around it"), Endpoints.AddServiceServer(TEXT(" /ramms_rtps_test_rebound "), TimeService, ERammsRtpsBand::Normal, Answer(2), Error), 0);
		// "//name" keeps one slash in its topics (espp drops one): another service, served alongside (the peer's call to
		// "/name" below must not reach it).
		int32		DoubledRequests = 0;
		const int32 Doubled = Endpoints.AddServiceServer(TEXT("//ramms_rtps_test_rebound"), TimeService, ERammsRtpsBand::Normal, [&DoubledRequests](TConstArrayView<uint8>, FRammsRtpsResponder) { ++DoubledRequests; }, Error);
		TestTrue(FString::Printf(TEXT("\"//name\" is another service (%s)"), *Error), Doubled != 0);
		Endpoints.RemoveServiceServer(First);
		TestEqual(TEXT("a removed server cannot come back as another type"), Endpoints.AddServiceServer(Rebound, TEXT("other::srv::dds_::Type"), ERammsRtpsBand::Normal, Answer(2), Error), 0);
		TestEqual(TEXT("nor on another band"), Endpoints.AddServiceServer(Rebound, TimeService, ERammsRtpsBand::Low, Answer(2), Error), 0);
		const int32 Second = Endpoints.AddServiceServer(Rebound, TimeService, ERammsRtpsBand::Normal, Answer(100), Error);
		TestTrue(FString::Printf(TEXT("a removed server can be served again (%s)"), *Error), Second != 0 && Second != First);
		Endpoints.RemoveServiceServer(First); // stale: the first binding's id
		TestEqual(TEXT("an old id does not remove the new binding"), Endpoints.AddServiceServer(Rebound, TimeService, ERammsRtpsBand::Normal, Answer(2), Error), 0);

		std::shared_ptr<ramms_rtps::ServiceClient> PeerClient = Peer.add_service_client(TCHAR_TO_UTF8(Rebound), TCHAR_TO_UTF8(TimeService));
		std::atomic<int32>						   ReboundReply{ TNumericLimits<int32>::Min() };
		bool									   bPeerCalled = false;

		// 2. No server: the call times out at its first drain once its timeout has passed, however late that drain is.
		bool	bAbsentDone = false;
		FString AbsentError;
		Endpoints.Call(Absent, TimeService, EncodeTime(1, 0), 0.2, [&](bool, TConstArrayView<uint8>, const FString& Why) {
			bAbsentDone = true;
			AbsentError = Why;
		});
		FPlatformProcess::Sleep(0.3f);
		Endpoints.Drain();
		TestTrue(FString::Printf(TEXT("a call past its timeout fails at the first drain (%s)"), *AbsentError), bAbsentDone);

		// 3. The peer's server appears 1 s into a 2 s call, takes the request, and answers after the deadline, while the
		// game thread is stalled (no drain). espp's own request timeout runs from the send (>= 1 s in), so the reply
		// still arrives; the next drain must fail the call rather than report it answered.
		FCriticalSection						HeldMutex;
		TOptional<ramms_rtps::ServiceResponder> Held;
		std::atomic<bool>						bPeerGotLate{ false };
		bool									bLateDone = false;
		bool									bLateOk = true;
		FString									LateError;
		const double							CallTime = FPlatformTime::Seconds();
		Endpoints.Call(Late, TimeService, EncodeTime(5, 0), 2.0, [&](bool bReplyOk, TConstArrayView<uint8>, const FString& Why) {
			bLateDone = true;
			bLateOk = bReplyOk;
			LateError = Why;
		});
		bool bLateServed = false;
		while (FPlatformTime::Seconds() < CallTime + 1.9 && !bPeerGotLate)
		{
			if (!bLateServed && FPlatformTime::Seconds() >= CallTime + 1.0)
			{
				bLateServed = Peer.add_service_server(TCHAR_TO_UTF8(Late), TCHAR_TO_UTF8(TimeService), [&](const uint8_t*, std::size_t, ramms_rtps::ServiceResponder Responder) {
					FScopeLock Lock(&HeldMutex);
					Held.Emplace(MoveTemp(Responder));
					bPeerGotLate = true;
				});
				TestTrue(TEXT("the peer serves the late service"), bLateServed);
			}
			if (PeerClient && !bPeerCalled && PeerClient->server_count() > 0)
			{
				const std::vector<uint8_t> Request = PeerTime(7, 0);
				bPeerCalled = PeerClient->call_async(
					Request.data(), Request.size(), [&ReboundReply](const uint8_t* Data, std::size_t Size) {
						int32  Sec = 0;
						uint32 NanoSec = 0;
						if (PeerReadTime(Data, Size, Sec, NanoSec))
						{
							ReboundReply = Sec;
						}
					},
					nullptr);
			}
			Endpoints.Drain();
			FPlatformProcess::Sleep(0.02f);
		}
		if (TestTrue(TEXT("the late call reached the peer before its deadline"), bPeerGotLate.load()))
		{
			FPlatformProcess::Sleep(static_cast<float>(FMath::Max(0.0, CallTime + 2.1 - FPlatformTime::Seconds()))); // past the deadline, no drain
			{
				FScopeLock				   Lock(&HeldMutex);
				const std::vector<uint8_t> Reply = PeerTime(6, 0);
				Held->reply(Reply.data(), Reply.size());
			}
			FPlatformProcess::Sleep(0.2f);
			Endpoints.Drain();
			TestTrue(TEXT("the late call finished"), bLateDone);
			TestFalse(TEXT("a reply after the deadline fails the call"), bLateOk);
			TestTrue(FString::Printf(TEXT("because it came late (%s)"), *LateError), LateError.Contains(TEXT("came after")));
		}

		// 1, continued: the peer's call reaches the new binding (sec + 100).
		const double Until = FPlatformTime::Seconds() + 10.0;
		while (FPlatformTime::Seconds() < Until && ReboundReply == TNumericLimits<int32>::Min())
		{
			if (PeerClient && !bPeerCalled && PeerClient->server_count() > 0)
			{
				const std::vector<uint8_t> Request = PeerTime(7, 0);
				bPeerCalled = PeerClient->call_async(
					Request.data(), Request.size(), [&ReboundReply](const uint8_t* Data, std::size_t Size) {
						int32  Sec = 0;
						uint32 NanoSec = 0;
						if (PeerReadTime(Data, Size, Sec, NanoSec))
						{
							ReboundReply = Sec;
						}
					},
					nullptr);
			}
			Endpoints.Drain();
			FPlatformProcess::Sleep(0.02f);
		}
		TestEqual(TEXT("the peer's call reaches the server served again: 7 + 100"), ReboundReply.load(), 107);
		TestEqual(TEXT("and not \"//name\"'s server: its topics are its own"), DoubledRequests, 0);
		Endpoints.RemoveServiceServer(Doubled);

		bOk = !HasAnyErrors();
		Peer.stop();
		Sim.stop();
	}
	return bOk;
}

// What waits in the inbox between two drains:
// 1. A request that arrived under one server binding is not answered by the binding that replaced it before the drain
//    (a level travelled between the request and the next frame).
// 2. A call is not sent once its deadline has passed, even when the drain began before it: a slow On Message handler
//    earlier in the same drain cannot get an expired request sent.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsEndpointsStale, "Ramms.Rtps.Endpoints.Stale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsEndpointsStale::RunTest(const FString& Parameters)
{
	using namespace RammsRtpsEndpointsTest;
	const TCHAR* StaleService = TEXT("/ramms_rtps_test_stale");
	const TCHAR* SlowService = TEXT("/ramms_rtps_test_slow");

	ramms_rtps::ParticipantConfig SimConfig;
	SimConfig.domain_id = Domain;
	ramms_rtps::ParticipantConfig PeerConfig;
	PeerConfig.domain_id = Domain;
	ramms_rtps::Participant Sim(SimConfig);
	ramms_rtps::Participant Peer(PeerConfig);
	if (!Sim.start() || !Peer.start())
	{
		AddError(TEXT("the participants did not start (no usable network interface?)"));
		return false;
	}

	bool bOk = true;
	{
		FRammsRtpsEndpoints Endpoints(Sim);
		FString				Error;
		auto				DrainFor = [&Endpoints](double Seconds, TFunctionRef<bool()> Done) {
			   const double Until = FPlatformTime::Seconds() + Seconds;
			   while (FPlatformTime::Seconds() < Until && !Done())
			   {
				   Endpoints.Drain();
				   FPlatformProcess::Sleep(0.02f);
			   }
			   return Done();
		};

		// 1.
		int32		AnsweredByFirst = 0;
		int32		AnsweredBySecond = 0;
		const int32 First = Endpoints.AddServiceServer(StaleService, TimeService, ERammsRtpsBand::Normal, [&](TConstArrayView<uint8>, FRammsRtpsResponder Responder) {
				++AnsweredByFirst;
				Endpoints.Respond(Responder, EncodeTime(1, 0)); }, Error);
		TestTrue(FString::Printf(TEXT("the sim serves the service (%s)"), *Error), First != 0);
		std::shared_ptr<ramms_rtps::ServiceClient> PeerClient = Peer.add_service_client(TCHAR_TO_UTF8(StaleService), TCHAR_TO_UTF8(TimeService));
		std::atomic<int32>						   PeerReply{ TNumericLimits<int32>::Min() };
		auto									   PeerCall = [&](int32 Sec) {
			  const std::vector<uint8_t> Request = PeerTime(Sec, 0);
			  return PeerClient->call_async(
				  Request.data(), Request.size(), [&PeerReply](const uint8_t* Data, std::size_t Size) {
					  int32	 S = 0;
					  uint32 N = 0;
					  if (PeerReadTime(Data, Size, S, N))
					  {
						  PeerReply = S;
					  }
				  },
				  nullptr);
		};
		if (TestTrue(TEXT("the peer finds the sim's server"), PeerClient && DrainFor(10.0, [&]() { return PeerClient->server_count() > 0; })))
		{
			TestTrue(TEXT("the peer calls"), PeerCall(10));
			FPlatformProcess::Sleep(0.5f); // it arrives; no drain yet
			Endpoints.RemoveServiceServer(First);
			const int32 Second = Endpoints.AddServiceServer(StaleService, TimeService, ERammsRtpsBand::Normal, [&](TConstArrayView<uint8> Request, FRammsRtpsResponder Responder) {
					++AnsweredBySecond;
					FRammsRtpsTestTime T;
					if (FRammsRtpsCdr::Decode(FRammsRtpsTestTime::StaticStruct(), &T, Request))
					{
						Endpoints.Respond(Responder, EncodeTime(T.Sec + 100, 0));
					} }, Error);
			TestTrue(FString::Printf(TEXT("the service is served again (%s)"), *Error), Second != 0);
			DrainFor(0.5, []() { return false; });
			TestEqual(TEXT("the request from before is answered by neither binding: the first"), AnsweredByFirst, 0);
			TestEqual(TEXT("nor the second"), AnsweredBySecond, 0);
			TestEqual(TEXT("so the peer has no reply"), PeerReply.load(), TNumericLimits<int32>::Min());
			TestTrue(TEXT("the peer calls again"), PeerCall(20));
			TestTrue(TEXT("and the new binding answers it: 20 + 100"), DrainFor(10.0, [&]() { return PeerReply.load() == 120; }));
			TestEqual(TEXT("once"), AnsweredBySecond, 1);
		}

		// 2. The peer serves Slow and counts what reaches it; the sim's On Message handler takes 0.6 s once.
		std::atomic<int32> SlowRequests{ 0 };
		TestTrue(TEXT("the peer serves Slow"), Peer.add_service_server(TCHAR_TO_UTF8(SlowService), TCHAR_TO_UTF8(TimeService), [&SlowRequests](const uint8_t*, std::size_t, ramms_rtps::ServiceResponder Responder) {
			++SlowRequests;
			const std::vector<uint8_t> Reply = PeerTime(0, 0);
			Responder.reply(Reply.data(), Reply.size());
		}));
		// The sim's client for Slow (one per timeout) finds the server: warm-up calls until one is answered.
		bool bWarm = false;
		for (int32 Attempt = 0; Attempt < 20 && !bWarm; ++Attempt)
		{
			bool bDone = false;
			Endpoints.Call(SlowService, TimeService, EncodeTime(0, 0), 0.5, [&](bool bReplyOk, TConstArrayView<uint8>, const FString&) {
				bDone = true;
				bWarm = bReplyOk;
			});
			DrainFor(1.0, [&bDone]() { return bDone; });
		}
		TestTrue(TEXT("the sim's client for Slow is matched"), bWarm);

		TestTrue(TEXT("the peer adds an Odometry writer"), Peer.add_writer(rammp::kBaseOdom));
		bool		bSlept = false;
		const int32 Sub = Endpoints.Subscribe(
			TEXT("rt/base/odom"), UTF8_TO_TCHAR(rammp::kBaseOdom.type), FRammsRtpsQos(), ERammsRtpsDelivery::LatestOnly, 1,
			[&bSlept](TConstArrayView<uint8>) {
				if (!bSlept)
				{
					bSlept = true;
					FPlatformProcess::Sleep(0.6f); // a slow handler
				}
			},
			Error);
		TestTrue(FString::Printf(TEXT("the sim subscribes to rt/base/odom (%s)"), *Error), Sub != 0);
		if (bWarm && TestTrue(TEXT("the peer's writer is matched"), DrainFor(10.0, [&]() { return Endpoints.MatchedWriters(TEXT("rt/base/odom")) > 0; })))
		{
			Endpoints.Drain(); // nothing left over
			const int32		Before = SlowRequests.load();
			rammp::Odometry Sample{};
			Peer.publish(rammp::kBaseOdom, Sample);
			FPlatformProcess::Sleep(0.2f); // the sample arrives
			bool	bLateDone = false;
			bool	bLateOk = true;
			FString LateError;
			Endpoints.Call(SlowService, TimeService, EncodeTime(0, 0), 0.5, [&](bool bReplyOk, TConstArrayView<uint8>, const FString& Why) {
				bLateDone = true;
				bLateOk = bReplyOk;
				LateError = Why;
			});
			Endpoints.Drain(); // the handler sleeps 0.6 s, past the call's 0.5 s, before the call would be sent
			TestTrue(TEXT("the slow handler ran"), bSlept);
			FPlatformProcess::Sleep(0.3f);
			TestEqual(TEXT("the expired request never reached the server"), SlowRequests.load(), Before);
			TestTrue(TEXT("the call finished"), bLateDone);
			TestFalse(TEXT("and failed"), bLateOk);
			TestTrue(FString::Printf(TEXT("as not sent in time (%s)"), *LateError), LateError.Contains(TEXT("could not be sent")));
		}

		bOk = !HasAnyErrors();
		Peer.stop();
		Sim.stop();
	}
	return bOk;
}

// Close (the first step of stopping the participant): a drain under way stops after the handler that closed the
// endpoints (one that called Stop), and a closed endpoints' drain hands out nothing more.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsEndpointsClose, "Ramms.Rtps.Endpoints.Close", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsEndpointsClose::RunTest(const FString& Parameters)
{
	using namespace RammsRtpsEndpointsTest;

	ramms_rtps::ParticipantConfig SimConfig;
	SimConfig.domain_id = Domain;
	ramms_rtps::ParticipantConfig PeerConfig;
	PeerConfig.domain_id = Domain;
	ramms_rtps::Participant Sim(SimConfig);
	ramms_rtps::Participant Peer(PeerConfig);
	if (!Sim.start() || !Peer.start())
	{
		AddError(TEXT("the participants did not start (no usable network interface?)"));
		return false;
	}

	bool bOk = true;
	{
		FRammsRtpsEndpoints Endpoints(Sim);
		FString				Error;
		FRammsRtpsQos		Qos;
		TestTrue(TEXT("peer adds an Odometry writer"), Peer.add_writer(rammp::kBaseOdom));
		int32		Handled = 0;
		bool		bCloseOnSample = false;
		const int32 Sub = Endpoints.Subscribe(
			TEXT("rt/base/odom"), UTF8_TO_TCHAR(rammp::kBaseOdom.type), Qos, ERammsRtpsDelivery::EverySample, 64,
			[&Handled, &bCloseOnSample, &Endpoints](TConstArrayView<uint8>) {
				++Handled;
				if (bCloseOnSample)
				{
					Endpoints.Close();
				}
			},
			Error);
		TestTrue(FString::Printf(TEXT("sim subscribes to rt/base/odom (%s)"), *Error), Sub != 0);

		rammp::Odometry Sent{};
		Sent.header.frame_id = "odom";
		const double Deadline = FPlatformTime::Seconds() + 20.0;
		while (Handled == 0 && FPlatformTime::Seconds() < Deadline)
		{
			Peer.publish(rammp::kBaseOdom, Sent);
			FPlatformProcess::Sleep(0.05f);
			Endpoints.Drain();
		}
		if (TestTrue(TEXT("the peer's samples arrive"), Handled > 0))
		{
			FPlatformProcess::Sleep(0.5f);
			Endpoints.Drain(); // what the loop above still had in flight
			// Several waiting (reliable, in one process), and the first one's handler closes the endpoints.
			for (int32 Index = 0; Index < 5; ++Index)
			{
				Peer.publish(rammp::kBaseOdom, Sent);
			}
			FPlatformProcess::Sleep(1.0f);
			bCloseOnSample = true;
			const int32 Before = Handled;
			Endpoints.Drain();
			TestEqual(TEXT("the drain stopped after the handler that closed them"), Handled, Before + 1);
			for (int32 Index = 0; Index < 5; ++Index)
			{
				Peer.publish(rammp::kBaseOdom, Sent);
			}
			FPlatformProcess::Sleep(0.5f);
			Endpoints.Drain();
			TestEqual(TEXT("and a drain of closed endpoints hands out nothing"), Handled, Before + 1);
		}

		bOk = !HasAnyErrors();
		// Stopped here, before the state the callbacks capture (by reference, above) goes: their threads are joined.
		Peer.stop();
		Sim.stop();
	}
	return bOk;
}

// RammsRtps::NextSlot: a periodic publisher's next deadline.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsNextSlot, "Ramms.Rtps.NextSlot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsNextSlot::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("on time: one period on"), RammsRtps::NextSlot(1.0, 0.02, 1.005), 1.02, 1e-9);
	TestEqual(TEXT("several periods late: the first slot after now, not now"), RammsRtps::NextSlot(1.0, 0.02, 1.101), 1.12, 1e-9);
	TestTrue(TEXT("always after now"), RammsRtps::NextSlot(0.0, 0.02, 1.0) > 1.0);
	TestEqual(TEXT("from the start of play"), RammsRtps::NextSlot(0.0, 0.02, 1.0), 1.02, 1e-9);
	TestEqual(TEXT("every frame"), RammsRtps::NextSlot(1.0, 0.0, 3.5), 3.5, 1e-12);
	return true;
}

#endif
