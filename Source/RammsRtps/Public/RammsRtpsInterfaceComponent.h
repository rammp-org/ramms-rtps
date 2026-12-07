// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "RammsRtpsInterfaceProfile.h"
#include "RammsRtpsInterfaceComponent.generated.h"

/**
 * Runs an RTPS interface profile on a robot: makes each endpoint while the participant runs (from Begin Play, or from
 * when it starts), and moves data through its binding: publishing at its rate, handing received samples to the binding,
 * answering requests. When the participant stops, the endpoints go and the bindings are paused and unbound; they are
 * made again when it starts.
 *
 * Place one on a robot, or add one at run time: the project decides which robots get which profile. While it is not
 * the possessed robot (Only While Possessed) it neither publishes nor acts on what it receives, so one robot plays the
 * robot at a time.
 */
UCLASS(ClassGroup = (Ramms), meta = (BlueprintSpawnableComponent, DisplayName = "RTPS Interface"))
class RAMMSRTPS_API URammsRtpsInterfaceComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	URammsRtpsInterfaceComponent();

	/** The interface. Empty: nothing runs. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	TObjectPtr<URammsRtpsInterfaceProfile> Profile;

	/** What "{ns}" in the profile's topics becomes (a robot's own topics when several share a domain); empty drops it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	FString Namespace;

	/** Publish and act only while this robot is the first local player's pawn. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	bool bOnlyWhilePossessed = true;

	/** One line per endpoint: what it does, or why it is off. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	TArray<FString> Status;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	int32 Published = 0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	int32 Received = 0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	int32 Answered = 0;

	/** Whether this robot is the one that plays the robot now (see Only While Possessed). */
	UFUNCTION(BlueprintPure, Category = "RTPS")
	bool IsPlayingRobot() const;

	/** "{ns}" replaced by Namespace, doubled slashes collapsed. */
	FString ApplyNamespace(const FString& Topic) const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	struct FRunning
	{
		ERammsRtpsEndpointKind Kind = ERammsRtpsEndpointKind::Publish;
		FString				   Topic;
		FString				   TypeName;
		ERammsRtpsBand		   Band = ERammsRtpsBand::Normal;
		UScriptStruct*		   MessageType = nullptr;
		UScriptStruct*		   ResponseType = nullptr;
		ERammsRtpsCdrVersion   CdrVersion = ERammsRtpsCdrVersion::Xcdr1;
		double				   Period = 0.0;
		double				   NextTime = 0.0;
		int32				   BindingIndex = INDEX_NONE;
		int32				   StatusIndex = INDEX_NONE;
		int32				   SubscriptionId = 0;
		int32				   ServerId = 0; // bound only while this robot plays the robot
		bool				   bWarnedType = false;
	};

	/** Make the profile's endpoints (Begin Play while the participant runs, or when it starts) / drop them and pause and
	 *  unbind the bindings (when it stops, or at End Play). */
	void StartEndpoints();
	void StopEndpoints();
	void Start(const FRammsRtpsProfileEndpoint& Spec);

	UFUNCTION()
	void OnRtpsStarted();
	UFUNCTION()
	void OnRtpsStopping();

	/** Follow IsPlayingRobot: on becoming the robot, bindings resume and services are bound; on stopping, services
	 *  are let go (another robot can then serve them). */
	void UpdatePlaying();
	void BindServer(int32 RunningIndex);
	/** While this robot plays the robot: bind services that are not yet (another robot let go of them since). */
	void			   RetryServers();
	void			   OnSample(int32 RunningIndex, TConstArrayView<uint8> Bytes);
	void			   OnRequest(int32 RunningIndex, TConstArrayView<uint8> Bytes, FRammsRtpsResponder Responder);
	URammsRtpsBinding* BindingOf(const FRunning& R) const;
	/** Whether a binding's event left Message a struct of Expected (it may replace the instance); warns once if not. */
	bool CheckType(FRunning& R, const FInstancedStruct& Message, const UScriptStruct* Expected, const TCHAR* What);

	/** The bindings, copied from the profile per robot (kept here for the garbage collector). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<URammsRtpsBinding>> Bindings;

	TArray<FRunning> Running;
	bool			 bStarted = false; // StartEndpoints ran (and StopEndpoints has not since)
	bool			 bPlaying = false;
	double			 NextServerRetry = 0.0; // FPlatformTime::Seconds
	/** Changes when its endpoints start or stop (play beginning or ending, the participant starting or stopping): a
	 *  binding's event may end this component's play (destroy its robot) or stop RTPS, and whoever called it must then
	 *  stop touching Running and the endpoints. */
	uint32 PlayGeneration = 0;
};
