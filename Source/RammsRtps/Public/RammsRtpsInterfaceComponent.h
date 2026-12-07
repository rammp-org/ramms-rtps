// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "RammsRtpsInterfaceProfile.h"
#include "RammsRtpsInterfaceComponent.generated.h"

/**
 * Runs an RTPS interface profile on a robot: makes each endpoint when play begins, and moves data through its binding:
 * publishing at its rate, handing received samples to the binding, answering requests.
 *
 * URammsRtpsWorldSubsystem gives the possessed robot one with the project's robot profile (the built-in RAMMP base,
 * unless Project Settings say otherwise); one can also be placed by hand. While it is not the possessed robot (Only
 * While Possessed) it neither publishes nor acts on what it receives, so one robot plays the robot at a time.
 */
UCLASS(ClassGroup = (Ramms), meta = (BlueprintSpawnableComponent, DisplayName = "RTPS Interface"))
class RAMMSRTPS_API URammsRtpsInterfaceComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	URammsRtpsInterfaceComponent();

	/** The interface. Empty: the built-in RAMMP base (odometry, TF, IMU). */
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

	/** The odom frame's origin for Body: where it was the first time one was asked for in this world (its heading only,
	 *  gravity-aligned), shared so odometry and TF agree and kept across the robot's possessions (the world subsystem). */
	FTransform GetOdomOrigin(const USceneComponent* Body);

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

	void Start(const FRammsRtpsProfileEndpoint& Spec);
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

	TArray<FRunning>										Running;
	TMap<TWeakObjectPtr<const USceneComponent>, FTransform> OdomOrigins;
	bool													bPlaying = false;
	double													NextServerRetry = 0.0; // FPlatformTime::Seconds
	/** Changes when play begins or ends: a binding's event may end this component's play (destroy its robot), and
	 *  whoever called it must then stop touching Running. */
	uint32 PlayGeneration = 0;
};
