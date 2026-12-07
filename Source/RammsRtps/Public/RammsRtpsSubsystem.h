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

/**
 * The simulator's RTPS participant: one per game instance, so one per PIE session. It starts
 * when play begins (when URammsRtpsSettings::bEnabled, or -RammsRtps) and stops when play ends.
 * Components publish through GetParticipant(): the robot's base topics are added to the
 * possessed robot by URammsRtpsWorldSubsystem.
 */
UCLASS()
class RAMMSRTPS_API URammsRtpsSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	URammsRtpsSubsystem();
	virtual ~URammsRtpsSubsystem() override;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** The participant is running: robot software on the same domain can discover the simulator. */
	UFUNCTION(BlueprintPure, Category = "Ramms|RTPS")
	bool IsRunning() const;

	/** The DDS domain id in use, or -1 when not running. */
	UFUNCTION(BlueprintPure, Category = "Ramms|RTPS")
	int32 GetDomainId() const { return IsRunning() ? ActiveDomainId : -1; }

	/** One line on the participant's state: running on which domain and interface, or why not. */
	UFUNCTION(BlueprintPure, Category = "Ramms|RTPS")
	FString GetStatusText() const { return StatusText; }

	/** Publish the possessed robot's base topics (URammsRtpsSettings::bPublishBaseTopics). */
	bool ShouldPublishBaseTopics() const { return IsRunning() && bPublishBaseTopics; }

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
	/** The settings, with the command line's overrides applied. */
	struct FResolved
	{
		bool					   bEnabled = false;
		int32					   DomainId = 46;
		FString					   DomainError; // a -RammsRtpsDomain= that is not a domain id: not started
		FString					   InterfaceAddress;
		FString					   InterfaceNetmask;
		ERammsRtpsDomainZeroPolicy DomainZeroPolicy = ERammsRtpsDomainZeroPolicy::Warn;
		bool					   bPublishBaseTopics = true;
	};
	static FResolved Resolve();

	void Start(const FResolved& Config);
	void Stop();
	void OnWorldTickStart(UWorld* World, ELevelTick TickType, float DeltaSeconds);

	/** Shared, not unique: its deleter is captured where it is made (the .cpp, where the type is
	 *  complete), so the generated code that sees only this header never needs the type. */
	TSharedPtr<ramms_rtps::Participant> Participant;
	TSharedPtr<FRammsRtpsEndpoints>		Endpoints;
	FDelegateHandle						WorldTickStartHandle;
	int32								ActiveDomainId = -1;
	bool								bPublishBaseTopics = true;
	FString								StatusText = TEXT("RTPS: not started");
};
