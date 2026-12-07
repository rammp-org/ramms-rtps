// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Templates/SharedPointer.h"
#include "RammsRtpsSettings.h"
#include "RammsRtpsTypes.h"
#include "RammsRtpsSubsystem.generated.h"

namespace ramms_rtps
{
	class Participant;
}
class FRammsRtpsEndpoints;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FRammsRtpsParticipantEvent);

/**
 * The game instance's RTPS participant: how a project joins the RTPS (DDS) network, one per game instance (so one per
 * PIE session). It joins nothing by itself. The project decides whether to join and what to say there: it calls Start
 * (C++, Blueprint or Python) with GetDefaultOptions() or options of its own, adds the endpoints it wants (the RTPS
 * components, interface profiles, the Call RTPS Service node, or GetParticipant() from C++), and calls Stop, or lets
 * play end.
 *
 * The components follow the participant: they make their endpoints when it starts (or at Begin Play, when it already
 * runs) and drop them when it stops, so they can be placed before anything has started it.
 */
UCLASS()
class RAMMSRTPS_API URammsRtpsSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	URammsRtpsSubsystem();
	virtual ~URammsRtpsSubsystem() override;

	virtual void Deinitialize() override;

	/** The subsystem of WorldContextObject's game instance (any object in a game or PIE world), or nullptr. */
	UFUNCTION(BlueprintPure, Category = "Ramms|RTPS", meta = (WorldContext = "WorldContextObject", DisplayName = "Get RTPS Subsystem"))
	static URammsRtpsSubsystem* Get(const UObject* WorldContextObject);

	/**
	 * Join the RTPS network with Options. True when the participant runs; when it does not, Status Text says why (a
	 * domain out of range, domain 0 refused by Options.DomainZeroPolicy, an interface that cannot be used, or a plugin
	 * built without its native library). Already running with the same options: nothing changes. With others: it stops
	 * (On Stopping) and starts again with them (On Started); options refused for their domain leave it running as it
	 * was. Called from On Stopping, it is held until the stop has finished (and a Stop called after it wins).
	 */
	UFUNCTION(BlueprintCallable, Category = "Ramms|RTPS")
	bool Start(const FRammsRtpsParticipantOptions& Options);

	/** Leave the RTPS network: On Stopping fires (the components drop their endpoints), then the participant stops.
	 *  Play ending does this too. Nothing when not running. Called from On Stopping, it keeps it stopped, whatever was
	 *  asked before. */
	UFUNCTION(BlueprintCallable, Category = "Ramms|RTPS")
	void Stop();

	/**
	 * The project's options: Project Settings > Plugins > RAMMS RTPS (URammsRtpsSettings), with the command line's
	 * -RammsRtpsDomain=N, -RammsRtpsInterface=A.B.C.D and -RammsRtpsDomainZero=Allow|Warn|Refuse applied. A
	 * -RammsRtpsDomain= that is not a whole number gives domain -1, which Start refuses: a typo must not become a domain,
	 * least of all 0, the real robots'.
	 */
	UFUNCTION(BlueprintPure, Category = "Ramms|RTPS")
	static FRammsRtpsParticipantOptions GetDefaultOptions();

	/** The participant is running: software on the same domain can discover this one. */
	UFUNCTION(BlueprintPure, Category = "Ramms|RTPS")
	bool IsRunning() const;

	/** The DDS domain id in use, or -1 when not running. */
	UFUNCTION(BlueprintPure, Category = "Ramms|RTPS")
	int32 GetDomainId() const { return IsRunning() ? ActiveOptions.DomainId : -1; }

	/** Between On Stopping and the participant going (inside Stop): endpoints made now would go with it, so the
	 *  components wait for the next start instead. */
	UFUNCTION(BlueprintPure, Category = "Ramms|RTPS")
	bool IsStopping() const { return bStopping; }

	/** The options it runs with (meaningful while running). */
	UFUNCTION(BlueprintPure, Category = "Ramms|RTPS")
	FRammsRtpsParticipantOptions GetOptions() const { return ActiveOptions; }

	/** One line on the participant's state: running on which domain and interface, or why not. */
	UFUNCTION(BlueprintPure, Category = "Ramms|RTPS")
	FString GetStatusText() const { return StatusText; }

	/** After the participant has started: endpoints can be made now. */
	UPROPERTY(BlueprintAssignable, Category = "Ramms|RTPS")
	FRammsRtpsParticipantEvent OnStarted;

	/** Before the participant stops (Stop, a Start with other options, or play ending): drop the endpoints made since it
	 *  started. */
	UPROPERTY(BlueprintAssignable, Category = "Ramms|RTPS")
	FRammsRtpsParticipantEvent OnStopping;

	/** The running participant, or nullptr. C++ only (the facade is not a UObject). */
	ramms_rtps::Participant* GetParticipant() const;

	/** Claim Topic's writer of DDS type TypeName for the typed C++ path (C++ publishing rammp-rtps types through
	 *  GetParticipant()): New the first time (the caller then adds it to the participant), Shared after (a component
	 *  attached again reuses it), Conflict when a publisher component or another type has the topic (Error says
	 *  which). */
	ERammsRtpsWriterClaim ClaimWriter(const FString& Topic, const FString& TypeName, FString* Error = nullptr);

	/** Give back a claim whose writer the participant refused, so a later attempt adds it again. */
	void ReleaseWriter(const FString& Topic);

	/** The endpoints by topic and type name the publisher, subscriber and service components use, or nullptr when
	 *  not running. Their samples, requests and replies are handed out at the start of each world tick. */
	FRammsRtpsEndpoints* GetEndpoints() const;

	/** A -RammsRtpsDomain= value: a whole decimal integer, optionally signed ("46", " 7 ", "-1"), else false. Strict, as
	 *  a lenient parse turns a typo ("4x6", "abc") into 4 or 0, and 0 is the real robots' domain. Range is checked
	 *  when the participant starts. */
	static bool ParseDomainId(const FString& Text, int32& Out);

private:
	/** Whether Options can start a participant (the domain's range, the domain-0 policy, the native library), else
	 *  Why not. Checked before a running participant is stopped for them. */
	static bool CanStart(const FRammsRtpsParticipantOptions& Options, FString& Why);
	bool		StartNow(const FRammsRtpsParticipantOptions& Options);
	void		StopNow();
	void		OnWorldTickStart(UWorld* World, ELevelTick TickType, float DeltaSeconds);

	/** Shared, not unique: its deleter is captured where it is made (the .cpp, where the type is
	 *  complete), so the generated code that sees only this header never needs the type. Shared also so a drain under
	 *  way keeps what it drains alive when a handler stops the participant. */
	TSharedPtr<ramms_rtps::Participant> Participant;
	TSharedPtr<FRammsRtpsEndpoints>		Endpoints;
	FDelegateHandle						WorldTickStartHandle;
	FRammsRtpsParticipantOptions		ActiveOptions;
	FString								StatusText = TEXT("RTPS: not started (nothing has called Start)");
	/** In Stop. A Start or Stop called from On Stopping is held (Pending) and done once the stop has finished, the latest
	 *  one winning; a Stop leaves it stopped. */
	enum class EPendingRequest : uint8
	{
		None,
		Start,
		Stop,
	};
	bool						 bStopping = false;
	EPendingRequest				 Pending = EPendingRequest::None;
	FRammsRtpsParticipantOptions PendingOptions;
	bool						 bDeinitializing = false;
};
