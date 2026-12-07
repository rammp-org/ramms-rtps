// Copyright (c) 2026 RAMMP. MIT License.
//
// The participant's lifecycle, which the project drives (the plugin starts nothing): Start and Stop, On Started and
// On Stopping around them, a Start with other options as a stop then a start, the refusals (domain 0 under Refuse, a
// domain out of range), which stop nothing that runs, and Start or Stop called from the events themselves (the
// latest wins). On test-only domains (197..199).
//
// Run: Automation RunTests Ramms.Rtps.Subsystem

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && RAMMS_RTPS_WITH_NATIVE

	#include "Engine/GameInstance.h"
	#include "RammsRtpsSubsystem.h"
	#include "Tests/RammsRtpsTestMessages.h"
	#include "UObject/Package.h"

namespace RammsRtpsSubsystemTest
{
	FRammsRtpsParticipantOptions On(int32 Domain, ERammsRtpsDomainZeroPolicy Policy = ERammsRtpsDomainZeroPolicy::Warn)
	{
		FRammsRtpsParticipantOptions Options;
		Options.DomainId = Domain;
		Options.DomainZeroPolicy = Policy;
		return Options;
	}
} // namespace RammsRtpsSubsystemTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsSubsystemLifecycle, "Ramms.Rtps.Subsystem.Lifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsSubsystemLifecycle::RunTest(const FString& Parameters)
{
	using namespace RammsRtpsSubsystemTest;

	// A game instance of its own (no world, so nothing drains: the test never needs a sample).
	UGameInstance*			GameInstance = NewObject<UGameInstance>(GetTransientPackage(), NAME_None, RF_Transient);
	URammsRtpsSubsystem*	Rtps = NewObject<URammsRtpsSubsystem>(GameInstance, NAME_None, RF_Transient);
	URammsRtpsTestListener* Listener = NewObject<URammsRtpsTestListener>(GetTransientPackage(), NAME_None, RF_Transient);
	Listener->Rtps = Rtps;
	Rtps->OnStarted.AddDynamic(Listener, &URammsRtpsTestListener::OnStarted);
	Rtps->OnStopping.AddDynamic(Listener, &URammsRtpsTestListener::OnStopping);
	auto Counts = [this, Listener](const TCHAR* What, int32 Started, int32 Stopping) {
		TestEqual(FString::Printf(TEXT("%s: On Started"), What), Listener->Started, Started);
		TestEqual(FString::Printf(TEXT("%s: On Stopping"), What), Listener->Stopping, Stopping);
	};

	// Nothing until the project calls Start.
	TestFalse(TEXT("not running before Start"), Rtps->IsRunning());
	TestEqual(TEXT("no domain before Start"), Rtps->GetDomainId(), -1);
	TestNull(TEXT("no endpoints before Start"), Rtps->GetEndpoints());

	if (!TestTrue(FString::Printf(TEXT("starts on domain 199 (%s)"), *Rtps->GetStatusText()), Rtps->Start(On(199))))
	{
		return false; // no usable network interface
	}
	TestTrue(TEXT("running"), Rtps->IsRunning());
	TestEqual(TEXT("on domain 199"), Rtps->GetDomainId(), 199);
	TestTrue(TEXT("its endpoints exist by On Started"), Listener->bEndpointsOnStarted);
	Counts(TEXT("started"), 1, 0);

	TestTrue(TEXT("Start with the same options: still running"), Rtps->Start(On(199)));
	Counts(TEXT("the same options change nothing"), 1, 0);

	TestTrue(TEXT("Start with other options"), Rtps->Start(On(198)));
	Counts(TEXT("other options: a stop, then a start"), 2, 1);
	TestTrue(TEXT("the endpoints still exist in On Stopping"), Listener->bEndpointsOnStopping);
	TestEqual(TEXT("now on domain 198"), Rtps->GetDomainId(), 198);

	Rtps->Stop();
	Counts(TEXT("Stop"), 2, 2);
	TestFalse(TEXT("not running after Stop"), Rtps->IsRunning());
	TestNull(TEXT("no endpoints after Stop"), Rtps->GetEndpoints());
	TestEqual(TEXT("no domain after Stop"), Rtps->GetDomainId(), -1);
	Rtps->Stop();
	Counts(TEXT("a second Stop does nothing"), 2, 2);

	// Refused, with a reason: the real robots' domain under Refuse, and domains out of range (-1 is a mistyped
	// -RammsRtpsDomain=, see GetDefaultOptions).
	AddExpectedMessage(TEXT("DomainZeroPolicy is Refuse"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedError(TEXT("is outside 0..232"), EAutomationExpectedErrorFlags::Contains, 3);
	TestFalse(TEXT("domain 0 under Refuse"), Rtps->Start(On(0, ERammsRtpsDomainZeroPolicy::Refuse)));
	TestTrue(FString::Printf(TEXT("says why (%s)"), *Rtps->GetStatusText()), Rtps->GetStatusText().Contains(TEXT("Refuse")));
	TestFalse(TEXT("domain 233"), Rtps->Start(On(233)));
	TestTrue(FString::Printf(TEXT("says why (%s)"), *Rtps->GetStatusText()), Rtps->GetStatusText().Contains(TEXT("outside")));
	TestFalse(TEXT("domain -1"), Rtps->Start(On(-1)));
	TestTrue(FString::Printf(TEXT("and points at the command line (%s)"), *Rtps->GetStatusText()), Rtps->GetStatusText().Contains(TEXT("-RammsRtpsDomain=")));
	TestFalse(TEXT("nothing runs after the refusals"), Rtps->IsRunning());
	Counts(TEXT("refusals fire no events"), 2, 2);

	// Options refused while it runs leave it running as it was: nothing stops for them.
	TestTrue(TEXT("starts again"), Rtps->Start(On(199)));
	TestFalse(TEXT("domain 233 while running"), Rtps->Start(On(233)));
	TestTrue(TEXT("still running"), Rtps->IsRunning());
	TestEqual(TEXT("on its domain"), Rtps->GetDomainId(), 199);
	TestTrue(FString::Printf(TEXT("says so (%s)"), *Rtps->GetStatusText()), Rtps->GetStatusText().Contains(TEXT("running on domain 199")));
	Counts(TEXT("a refusal while running stops nothing"), 3, 2);

	// A Start from On Stopping waits for the stop to finish, then runs.
	Listener->bStartOnStopping = true;
	Listener->StartOptions = On(197);
	Rtps->Stop();
	TestFalse(TEXT("a Start from On Stopping says it has not started yet"), Listener->bStartReturned);
	TestTrue(TEXT("and runs once the stop has finished"), Rtps->IsRunning());
	TestEqual(TEXT("with its options"), Rtps->GetDomainId(), 197);
	Counts(TEXT("Start from On Stopping"), 4, 3);

	// The latest request wins when a Start with other options stops it: a Start from On Stopping...
	Listener->bStartOnStopping = true;
	Listener->StartOptions = On(198);
	TestTrue(TEXT("Start(199), with a Start(198) from On Stopping"), Rtps->Start(On(199)));
	TestEqual(TEXT("runs on the later one's domain"), Rtps->GetDomainId(), 198);
	Counts(TEXT("Start from On Stopping of a restart"), 5, 4);
	// ... and a Stop from On Stopping.
	Listener->bStopOnStopping = true;
	TestFalse(TEXT("Start(199), with a Stop from On Stopping"), Rtps->Start(On(199)));
	TestFalse(TEXT("stays stopped"), Rtps->IsRunning());
	Counts(TEXT("Stop from On Stopping of a restart"), 5, 5);

	// A Stop from On Started: the Start that started it reports it does not run.
	Listener->bStopOnStarted = true;
	TestFalse(TEXT("Start, stopped from On Started, says so"), Rtps->Start(On(199)));
	TestFalse(TEXT("and nothing runs"), Rtps->IsRunning());
	Counts(TEXT("Stop from On Started"), 6, 6);

	// Play ending stops it, and a Start from On Stopping then does nothing.
	TestTrue(TEXT("starts again"), Rtps->Start(On(199)));
	Listener->bStartOnStopping = true;
	Listener->StartOptions = On(197);
	Rtps->Deinitialize();
	TestFalse(TEXT("play ending stops it"), Rtps->IsRunning());
	TestFalse(TEXT("and a Start from On Stopping is refused"), Listener->bStartReturned);
	Counts(TEXT("play ending"), 7, 7);

	Rtps->OnStarted.RemoveAll(Listener);
	Rtps->OnStopping.RemoveAll(Listener);
	return !HasAnyErrors();
}

#endif
