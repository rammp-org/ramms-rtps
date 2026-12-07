// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RammsRtpsEndpoints.h"
#include "RammsRtpsNative.h"

namespace
{
	// On-screen message key for the domain-0 warning (kept while play runs), one per subsystem: stopping one PIE
	// instance must not clear another's warning.
	uint64 DomainZeroMessageKey(const UObject* Subsystem)
	{
		return 0x52544D5053300000ull + Subsystem->GetUniqueID(); // "RTMPS0" + the instance
	}

	bool ParseDomainZeroPolicy(const FString& Text, ERammsRtpsDomainZeroPolicy& Out)
	{
		if (Text.Equals(TEXT("Allow"), ESearchCase::IgnoreCase))
		{
			Out = ERammsRtpsDomainZeroPolicy::Allow;
			return true;
		}
		if (Text.Equals(TEXT("Warn"), ESearchCase::IgnoreCase))
		{
			Out = ERammsRtpsDomainZeroPolicy::Warn;
			return true;
		}
		if (Text.Equals(TEXT("Refuse"), ESearchCase::IgnoreCase))
		{
			Out = ERammsRtpsDomainZeroPolicy::Refuse;
			return true;
		}
		return false;
	}
} // namespace

URammsRtpsSubsystem::URammsRtpsSubsystem() = default;
URammsRtpsSubsystem::~URammsRtpsSubsystem() = default;

URammsRtpsSubsystem::FResolved URammsRtpsSubsystem::Resolve()
{
	const URammsRtpsSettings* Settings = GetDefault<URammsRtpsSettings>();
	FResolved				  Config;
	Config.bEnabled = Settings->bEnabled;
	Config.DomainId = Settings->DomainId;
	Config.InterfaceAddress = Settings->InterfaceAddress;
	Config.InterfaceNetmask = Settings->InterfaceNetmask;
	Config.DomainZeroPolicy = Settings->DomainZeroPolicy;
	Config.bPublishBaseTopics = Settings->bPublishBaseTopics;

	const TCHAR* CommandLine = FCommandLine::Get();
	if (FParse::Param(CommandLine, TEXT("RammsRtps")))
	{
		Config.bEnabled = true;
	}
	if (FParse::Param(CommandLine, TEXT("NoRammsRtps")))
	{
		Config.bEnabled = false;
	}
	FString DomainText;
	// The whole value, to the next space: FParse stops at a comma by default, which made "0,46" read as 0.
	if (FParse::Value(CommandLine, TEXT("RammsRtpsDomain="), DomainText, /*bShouldStopOnSeparator=*/false) && !ParseDomainId(DomainText, Config.DomainId))
	{
		Config.DomainError = FString::Printf(TEXT("-RammsRtpsDomain=%s is not a domain id"), *DomainText);
	}
	FParse::Value(CommandLine, TEXT("RammsRtpsInterface="), Config.InterfaceAddress, /*bShouldStopOnSeparator=*/false);
	FString Policy;
	if (FParse::Value(CommandLine, TEXT("RammsRtpsDomainZero="), Policy, /*bShouldStopOnSeparator=*/false)
		&& !ParseDomainZeroPolicy(Policy, Config.DomainZeroPolicy))
	{
		UE_LOG(LogRammsRtps, Warning, TEXT("-RammsRtpsDomainZero=%s is not Allow, Warn or Refuse: kept %s"), *Policy,
			*UEnum::GetValueAsString(Config.DomainZeroPolicy));
	}
	return Config;
}

bool URammsRtpsSubsystem::ParseDomainId(const FString& Text, int32& Out)
{
	const FString Trimmed = Text.TrimStartAndEnd();
	const int32	  Start = (Trimmed.StartsWith(TEXT("-")) || Trimmed.StartsWith(TEXT("+"))) ? 1 : 0;
	const int32	  Digits = Trimmed.Len() - Start;
	if (Digits < 1 || Digits > 9) // 9 digits fit an int32; any of them is out of range anyway
	{
		return false;
	}
	for (int32 Index = Start; Index < Trimmed.Len(); ++Index)
	{
		if (!FChar::IsDigit(Trimmed[Index]))
		{
			return false;
		}
	}
	Out = FCString::Atoi(*Trimmed);
	return true;
}

void URammsRtpsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	const FResolved Config = Resolve();
	if (!Config.bEnabled)
	{
		StatusText = TEXT("RTPS: off (Project Settings > Plugins > RAMMS RTPS, or -RammsRtps)");
		return;
	}
	Start(Config);
}

void URammsRtpsSubsystem::Deinitialize()
{
	Stop();
	Super::Deinitialize();
}

void URammsRtpsSubsystem::Start(const FResolved& Config)
{
#if RAMMS_RTPS_WITH_NATIVE
	const int32 MaxDomain = ramms_rtps::Participant::max_domain_id();
	if (!Config.DomainError.IsEmpty())
	{
		// Not the setting's domain either: a mistyped override is not what was asked for.
		StatusText = FString::Printf(TEXT("RTPS: not started: %s (0..%d)"), *Config.DomainError, MaxDomain);
		UE_LOG(LogRammsRtps, Error, TEXT("%s"), *StatusText);
		return;
	}
	if (Config.DomainId < 0 || Config.DomainId > MaxDomain)
	{
		StatusText = FString::Printf(TEXT("RTPS: not started: domain %d is outside 0..%d"), Config.DomainId, MaxDomain);
		UE_LOG(LogRammsRtps, Error, TEXT("%s"), *StatusText);
		return;
	}
	if (Config.DomainId == 0 && Config.DomainZeroPolicy == ERammsRtpsDomainZeroPolicy::Refuse)
	{
		StatusText = TEXT("RTPS: not started: domain 0 is the real robots' domain, and DomainZeroPolicy is Refuse");
		UE_LOG(LogRammsRtps, Warning, TEXT("%s"), *StatusText);
		return;
	}

	ramms_rtps::ParticipantConfig NativeConfig;
	NativeConfig.domain_id = Config.DomainId; // in range (checked above)
	NativeConfig.interface_address = TCHAR_TO_UTF8(*Config.InterfaceAddress);
	NativeConfig.interface_netmask = TCHAR_TO_UTF8(*Config.InterfaceNetmask);
	// Called from espp's worker threads as well as this one: UE_LOG is thread-safe.
	NativeConfig.log_sink = [](ramms_rtps::LogLevel Level, const std::string& Message) {
		const FString Text = UTF8_TO_TCHAR(Message.c_str());
		switch (Level)
		{
			case ramms_rtps::LogLevel::Error:
				UE_LOG(LogRammsRtps, Error, TEXT("%s"), *Text);
				break;
			case ramms_rtps::LogLevel::Warn:
				UE_LOG(LogRammsRtps, Warning, TEXT("%s"), *Text);
				break;
			default:
				UE_LOG(LogRammsRtps, Log, TEXT("%s"), *Text);
				break;
		}
	};

	Participant = MakeShared<ramms_rtps::Participant>(std::move(NativeConfig));
	if (!Participant->start())
	{
		Participant.Reset();
		StatusText = FString::Printf(TEXT("RTPS: not started on domain %d (see the log)"), Config.DomainId);
		UE_LOG(LogRammsRtps, Error, TEXT("%s"), *StatusText);
		return;
	}
	ActiveDomainId = Config.DomainId;
	bPublishBaseTopics = Config.bPublishBaseTopics;
	Endpoints = MakeShared<FRammsRtpsEndpoints>(*Participant);
	WorldTickStartHandle = FWorldDelegates::OnWorldTickStart.AddUObject(this, &URammsRtpsSubsystem::OnWorldTickStart);
	const FString Interface = Config.InterfaceAddress.IsEmpty() ? TEXT("auto") : Config.InterfaceAddress;
	StatusText = FString::Printf(TEXT("RTPS: running on domain %d (interface %s)"), ActiveDomainId, *Interface);
	UE_LOG(LogRammsRtps, Log, TEXT("%s"), *StatusText);
	// Only once it runs there: a start that failed must not say the simulator is on the robots' domain.
	if (ActiveDomainId == 0 && Config.DomainZeroPolicy == ERammsRtpsDomainZeroPolicy::Warn)
	{
		const FString Message = TEXT("RTPS is on domain 0, the real robots' domain: the simulator can reach a real robot on this network.");
		UE_LOG(LogRammsRtps, Warning, TEXT("%s"), *Message);
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(DomainZeroMessageKey(this), 3600.f, FColor::Yellow, Message);
		}
	}
#else
	StatusText = TEXT("RTPS: not available: the plugin was built without its native library (run ThirdParty/build.ps1)");
	UE_LOG(LogRammsRtps, Warning, TEXT("%s"), *StatusText);
#endif
}

void URammsRtpsSubsystem::Stop()
{
	if (WorldTickStartHandle.IsValid())
	{
		FWorldDelegates::OnWorldTickStart.Remove(WorldTickStartHandle);
		WorldTickStartHandle.Reset();
	}
	// Before the participant: pending calls are told RTPS stopped, and what espp still delivers while it stops is dropped.
	Endpoints.Reset();
#if RAMMS_RTPS_WITH_NATIVE
	if (Participant)
	{
		Participant->stop();
		Participant.Reset();
		UE_LOG(LogRammsRtps, Log, TEXT("RTPS: stopped (domain %d)"), ActiveDomainId);
	}
#endif
	if (GEngine)
	{
		GEngine->RemoveOnScreenDebugMessage(DomainZeroMessageKey(this));
	}
	ActiveDomainId = -1;
	StatusText = TEXT("RTPS: stopped");
}

bool URammsRtpsSubsystem::IsRunning() const
{
#if RAMMS_RTPS_WITH_NATIVE
	return Participant.IsValid() && Participant->is_started();
#else
	return false;
#endif
}

ramms_rtps::Participant* URammsRtpsSubsystem::GetParticipant() const
{
	return IsRunning() ? Participant.Get() : nullptr;
}

ERammsRtpsWriterClaim URammsRtpsSubsystem::ClaimWriter(const FString& Topic, const FString& TypeName, FString* Error)
{
	FString						Why = TEXT("RTPS is not running");
	const ERammsRtpsWriterClaim Claim = Endpoints.IsValid() ? Endpoints->ClaimTypedWriter(Topic, TypeName, Why) : ERammsRtpsWriterClaim::Conflict;
	if (Error && Claim == ERammsRtpsWriterClaim::Conflict)
	{
		*Error = Why;
	}
	return Claim;
}

FRammsRtpsEndpoints* URammsRtpsSubsystem::GetEndpoints() const
{
	return IsRunning() ? Endpoints.Get() : nullptr;
}

void URammsRtpsSubsystem::OnWorldTickStart(UWorld* World, ELevelTick TickType, float DeltaSeconds)
{
	// Every world ticks through here (the editor's too): drain once per tick of this game instance's world.
	if (Endpoints.IsValid() && World && World->GetGameInstance() == GetGameInstance())
	{
		Endpoints->Drain();
	}
}

void URammsRtpsSubsystem::ReleaseWriter(const FString& Topic)
{
	if (Endpoints.IsValid())
	{
		Endpoints->ReleaseTypedWriter(Topic);
	}
}
