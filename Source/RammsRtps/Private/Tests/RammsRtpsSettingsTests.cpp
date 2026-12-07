// Copyright (c) 2026 RAMMP. MIT License.
//
// The command line's -RammsRtpsDomain= is read strictly: a typo must not become a domain, least of all 0, the real
// robots' domain.
//
// Run: Automation RunTests Ramms.Rtps.Settings

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

	#include "RammsRtpsSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsSettingsDomainArgument, "Ramms.Rtps.Settings.DomainArgument", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsSettingsDomainArgument::RunTest(const FString& Parameters)
{
	struct FCase
	{
		const TCHAR* Text;
		bool		 bValid;
		int32		 Domain;
	};
	const FCase Cases[] = {
		{ TEXT("46"), true, 46 },
		{ TEXT(" 7 "), true, 7 },
		{ TEXT("0"), true, 0 },
		{ TEXT("+12"), true, 12 },
		{ TEXT("-1"), true, -1 },		  // a number: refused later as out of range
		{ TEXT("300"), true, 300 },		  // likewise
		{ TEXT("abc"), false, 0 },		  // Atoi: 0
		{ TEXT("4x6"), false, 0 },		  // Atoi: 4
		{ TEXT("46abc"), false, 0 },	  // Atoi: 46
		{ TEXT(""), false, 0 },			  // "-RammsRtpsDomain="
		{ TEXT("-"), false, 0 },		  //
		{ TEXT("4.5"), false, 0 },		  //
		{ TEXT("0x2E"), false, 0 },		  // Atoi: 0
		{ TEXT("0,46"), false, 0 },		  // FParse used to stop at the comma: 0
		{ TEXT("9999999999"), false, 0 }, // past int32
	};
	for (const FCase& Case : Cases)
	{
		int32	   Domain = -12345;
		const bool bValid = URammsRtpsSubsystem::ParseDomainId(Case.Text, Domain);
		TestEqual(FString::Printf(TEXT("\"%s\" is %s"), Case.Text, Case.bValid ? TEXT("a domain id") : TEXT("not a domain id")), bValid, Case.bValid);
		if (Case.bValid)
		{
			TestEqual(FString::Printf(TEXT("\"%s\""), Case.Text), Domain, Case.Domain);
		}
		else
		{
			TestEqual(FString::Printf(TEXT("\"%s\" leaves the domain alone"), Case.Text), Domain, -12345);
		}
	}
	return !HasAnyErrors();
}

#endif

#if WITH_DEV_AUTOMATION_TESTS && RAMMS_RTPS_WITH_NATIVE

	#include "RammsRtpsNative.h"

// The native facade takes the domain id as an int and checks it as given: as a uint8_t, 256 became 0 (the real robots'
// domain) and 300 became 44 before anything could see them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsRtpsSettingsFacadeDomain, "Ramms.Rtps.Settings.FacadeDomain", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsRtpsSettingsFacadeDomain::RunTest(const FString& Parameters)
{
	for (const int Domain : { 256, 300, 233, -1, 1000 })
	{
		ramms_rtps::ParticipantConfig Config;
		Config.domain_id = Domain;
		ramms_rtps::Participant Participant(Config);
		TestEqual(FString::Printf(TEXT("domain %d is kept as given"), Domain), Participant.domain_id(), Domain);
		TestFalse(TEXT("and refused by start()"), Participant.start());
		TestFalse(FString::Printf(TEXT("so nothing runs on domain %d"), Domain), Participant.is_started());
	}
	TestEqual(TEXT("the limit"), static_cast<int>(ramms_rtps::Participant::max_domain_id()), 232);
	return !HasAnyErrors();
}

#endif
