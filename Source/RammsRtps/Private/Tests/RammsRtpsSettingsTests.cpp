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
