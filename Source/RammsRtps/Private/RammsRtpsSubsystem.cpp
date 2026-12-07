// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RammsRtpsEndpoints.h"
#include "RammsRtpsNative.h"

namespace
{
	// On-screen message key for the domain-0 warning (kept while it runs), one per subsystem: stopping one PIE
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

URammsRtpsSubsystem* URammsRtpsSubsystem::Get(const UObject* WorldContextObject)
{
	const UWorld*  World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<URammsRtpsSubsystem>() : nullptr;
}

FRammsRtpsParticipantOptions URammsRtpsSubsystem::GetDefaultOptions()
{
	const URammsRtpsSettings*	 Settings = GetDefault<URammsRtpsSettings>();
	FRammsRtpsParticipantOptions Options;
	Options.DomainId = Settings->DomainId;
	Options.InterfaceAddress = Settings->InterfaceAddress;
	Options.InterfaceNetmask = Settings->InterfaceNetmask;
	Options.DomainZeroPolicy = Settings->DomainZeroPolicy;

	const TCHAR* CommandLine = FCommandLine::Get();
	FString		 DomainText;
	// The whole value, to the next space: FParse stops at a comma by default, which made "0,46" read as 0.
	if (FParse::Value(CommandLine, TEXT("RammsRtpsDomain="), DomainText, /*bShouldStopOnSeparator=*/false) && !ParseDomainId(DomainText, Options.DomainId))
	{
		// Not the setting's domain either: a mistyped override is not what was asked for.
		Options.DomainId = INDEX_NONE;
		// Once (a Blueprint pure node runs this each time its pin is read).
		static FString Logged;
		if (Logged != DomainText)
		{
			Logged = DomainText;
			UE_LOG(LogRammsRtps, Error, TEXT("-RammsRtpsDomain=%s is not a domain id: these options will not start a participant"), *DomainText);
		}
	}
	FParse::Value(CommandLine, TEXT("RammsRtpsInterface="), Options.InterfaceAddress, /*bShouldStopOnSeparator=*/false);
	FString Policy;
	if (FParse::Value(CommandLine, TEXT("RammsRtpsDomainZero="), Policy, /*bShouldStopOnSeparator=*/false)
		&& !ParseDomainZeroPolicy(Policy, Options.DomainZeroPolicy))
	{
		UE_LOG(LogRammsRtps, Warning, TEXT("-RammsRtpsDomainZero=%s is not Allow, Warn or Refuse: kept %s"), *Policy,
			*UEnum::GetValueAsString(Options.DomainZeroPolicy));
	}
	return Options;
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

void URammsRtpsSubsystem::Deinitialize()
{
	bDeinitializing = true;
	Pending = EPendingRequest::None;
	StopNow();
	Super::Deinitialize();
}

bool URammsRtpsSubsystem::Start(const FRammsRtpsParticipantOptions& Options)
{
	if (bDeinitializing)
	{
		return false;
	}
	if (bStopping)
	{
		// From On Stopping: done once the stop under way has finished (the latest Start or Stop made meanwhile wins).
		Pending = EPendingRequest::Start;
		PendingOptions = Options;
		return false;
	}
	if (Participant.IsValid() && Options == ActiveOptions && IsRunning())
	{
		return true;
	}
	// Refused before anything stops: options that cannot start leave a running participant running.
	FString Why;
	if (!CanStart(Options, Why))
	{
		const bool bRefuse = Options.DomainId == 0 && Options.DomainZeroPolicy == ERammsRtpsDomainZeroPolicy::Refuse;
		StatusText = Participant.IsValid() ? FString::Printf(TEXT("RTPS: running on domain %d; not started with the new options: %s"), ActiveOptions.DomainId, *Why)
										   : FString::Printf(TEXT("RTPS: not started: %s"), *Why);
		if (bRefuse)
		{
			UE_LOG(LogRammsRtps, Warning, TEXT("%s"), *StatusText);
		}
		else
		{
			UE_LOG(LogRammsRtps, Error, TEXT("%s"), *StatusText);
		}
		return false;
	}
	FRammsRtpsParticipantOptions Wanted = Options;
	if (Participant.IsValid())
	{
		Pending = EPendingRequest::None;
		StopNow(); // other options: leave first
		const EPendingRequest Meanwhile = Pending;
		Pending = EPendingRequest::None;
		if (Meanwhile == EPendingRequest::Stop)
		{
			return false; // a Stop from On Stopping: it stays stopped
		}
		if (Meanwhile == EPendingRequest::Start)
		{
			Wanted = PendingOptions; // a Start from On Stopping: the latest wins
		}
	}
	return StartNow(Wanted);
}

void URammsRtpsSubsystem::Stop()
{
	if (bStopping)
	{
		// From On Stopping: it stays stopped, whatever was asked before (the latest request wins).
		Pending = EPendingRequest::Stop;
		return;
	}
	Pending = EPendingRequest::None;
	StopNow();
	const EPendingRequest Meanwhile = Pending;
	Pending = EPendingRequest::None;
	if (Meanwhile == EPendingRequest::Start && !bDeinitializing)
	{
		// A Start from On Stopping: what it asked for, now that the stop has finished.
		StartNow(PendingOptions);
	}
}

bool URammsRtpsSubsystem::CanStart(const FRammsRtpsParticipantOptions& Options, FString& Why)
{
#if RAMMS_RTPS_WITH_NATIVE
	const int32 MaxDomain = ramms_rtps::Participant::max_domain_id();
	if (Options.DomainId < 0 || Options.DomainId > MaxDomain)
	{
		Why = FString::Printf(TEXT("domain %d is outside 0..%d"), Options.DomainId, MaxDomain);
		if (Options.DomainId == INDEX_NONE)
		{
			Why += TEXT(" (a -RammsRtpsDomain= that is not a whole number gives -1: see the log)");
		}
		return false;
	}
	if (Options.DomainId == 0 && Options.DomainZeroPolicy == ERammsRtpsDomainZeroPolicy::Refuse)
	{
		Why = TEXT("domain 0 is the real robots' domain, and DomainZeroPolicy is Refuse");
		return false;
	}
	return true;
#else
	Why = TEXT("the plugin was built without its native library (run ThirdParty/build.ps1 or build.sh)");
	return false;
#endif
}

bool URammsRtpsSubsystem::StartNow(const FRammsRtpsParticipantOptions& Options)
{
#if RAMMS_RTPS_WITH_NATIVE
	FString Why;
	if (!CanStart(Options, Why))
	{
		// A Start from On Stopping, checked only now.
		StatusText = FString::Printf(TEXT("RTPS: not started: %s"), *Why);
		UE_LOG(LogRammsRtps, Warning, TEXT("%s"), *StatusText);
		return false;
	}
	ramms_rtps::ParticipantConfig NativeConfig;
	NativeConfig.domain_id = Options.DomainId; // in range (checked above)
	NativeConfig.interface_address = TCHAR_TO_UTF8(*Options.InterfaceAddress);
	NativeConfig.interface_netmask = TCHAR_TO_UTF8(*Options.InterfaceNetmask);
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

	TSharedPtr<ramms_rtps::Participant> Starting = MakeShared<ramms_rtps::Participant>(std::move(NativeConfig));
	if (!Starting->start())
	{
		StatusText = FString::Printf(TEXT("RTPS: not started on domain %d (see the log)"), Options.DomainId);
		UE_LOG(LogRammsRtps, Error, TEXT("%s"), *StatusText);
		return false;
	}
	Participant = MoveTemp(Starting);
	ActiveOptions = Options;
	Endpoints = MakeShared<FRammsRtpsEndpoints>(*Participant);
	WorldTickStartHandle = FWorldDelegates::OnWorldTickStart.AddUObject(this, &URammsRtpsSubsystem::OnWorldTickStart);
	const FString Interface = Options.InterfaceAddress.IsEmpty() ? TEXT("auto") : Options.InterfaceAddress;
	StatusText = FString::Printf(TEXT("RTPS: running on domain %d (interface %s)"), Options.DomainId, *Interface);
	UE_LOG(LogRammsRtps, Log, TEXT("%s"), *StatusText);
	// Only once it runs there: a start that failed must not say it is on the robots' domain.
	if (Options.DomainId == 0 && Options.DomainZeroPolicy == ERammsRtpsDomainZeroPolicy::Warn)
	{
		const FString Message = TEXT("RTPS is on domain 0, the real robots' domain: this can reach a real robot on this network.");
		UE_LOG(LogRammsRtps, Warning, TEXT("%s"), *Message);
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(DomainZeroMessageKey(this), 3600.f, FColor::Yellow, Message);
		}
	}
	OnStarted.Broadcast();
	return IsRunning(); // a handler may have stopped it again
#else
	StatusText = TEXT("RTPS: not available: the plugin was built without its native library (run ThirdParty/build.ps1 or build.sh)");
	UE_LOG(LogRammsRtps, Warning, TEXT("%s"), *StatusText);
	return false;
#endif
}

void URammsRtpsSubsystem::StopNow()
{
	if (bStopping || !Participant.IsValid())
	{
		return; // a Stop from On Stopping is the stop under way
	}
	bStopping = true;
	// First, while the endpoints still work: whoever made endpoints drops them.
	OnStopping.Broadcast();

	if (WorldTickStartHandle.IsValid())
	{
		FWorldDelegates::OnWorldTickStart.Remove(WorldTickStartHandle);
		WorldTickStartHandle.Reset();
	}
	// Out of the members first, so the subsystem reads as stopped while they go (the endpoints tell pending calls RTPS
	// stopped, which runs their handlers). A drain under way (a handler called Stop) holds both until it returns.
	TSharedPtr<FRammsRtpsEndpoints>		Dropping = MoveTemp(Endpoints);
	TSharedPtr<ramms_rtps::Participant> Leaving = MoveTemp(Participant);
	if (Dropping.IsValid())
	{
		Dropping->Close();
		Dropping.Reset(); // before the participant: what espp still delivers while it stops is dropped
	}
#if RAMMS_RTPS_WITH_NATIVE
	Leaving->stop();
	UE_LOG(LogRammsRtps, Log, TEXT("RTPS: stopped (domain %d)"), ActiveOptions.DomainId);
#endif
	Leaving.Reset();
	if (GEngine)
	{
		GEngine->RemoveOnScreenDebugMessage(DomainZeroMessageKey(this));
	}
	StatusText = TEXT("RTPS: stopped");
	bStopping = false;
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
	if (!Endpoints.IsValid() || !World || World->GetGameInstance() != GetGameInstance())
	{
		return;
	}
	// Held for the drain: a handler may stop the participant (or start another), and what is draining must outlive the
	// call. Declared in this order so the endpoints go first, as in Stop.
	const TSharedPtr<ramms_rtps::Participant> KeepParticipant = Participant;
	const TSharedPtr<FRammsRtpsEndpoints>	  Draining = Endpoints;
	Draining->Drain();
}

void URammsRtpsSubsystem::ReleaseWriter(const FString& Topic)
{
	if (Endpoints.IsValid())
	{
		Endpoints->ReleaseTypedWriter(Topic);
	}
}
