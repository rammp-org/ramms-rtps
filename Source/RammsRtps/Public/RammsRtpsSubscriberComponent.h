// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "RammsRtpsTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "RammsRtpsSubscriberComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FRammsRtpsMessageEvent, const FInstancedStruct&, Message);

/**
 * Subscribes to a topic on the RTPS participant and decodes each sample into Message Type (a C++ USTRUCT or
 * a Blueprint struct; see FRammsRtpsCdr for how members map).
 *
 * Samples arrive on the game thread at the start of the world tick, before actors tick: On Message fires for each (or
 * the newest, with Latest Only), and Get Latest holds the newest. Use Get Instanced Struct Value on On Message's
 * message to read it as Message Type.
 */
UCLASS(ClassGroup = (Ramms), meta = (BlueprintSpawnableComponent, DisplayName = "RTPS Subscriber"))
class RAMMSRTPS_API URammsRtpsSubscriberComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	/** The DDS topic ("rt/chatter"), or a ROS 2 name ("/chatter"). Empty: the message type's registered default. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	FString Topic;

	/** The struct each sample decodes into. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	TObjectPtr<UScriptStruct> MessageType;

	/** The DDS type name. Empty: the message type's registered name. Writers match only when the names agree. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	FString TypeName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	ERammsRtpsReliability Reliability = ERammsRtpsReliability::Reliable;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS", AdvancedDisplay)
	ERammsRtpsBand Band = ERammsRtpsBand::Normal;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	ERammsRtpsDelivery Delivery = ERammsRtpsDelivery::EverySample;

	/** Every Sample: at most this many samples a frame; older ones past it are dropped (Dropped Count). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS", meta = (ClampMin = "1", ClampMax = "10000", EditCondition = "Delivery == ERammsRtpsDelivery::EverySample"))
	int32 MaxPerFrame = 16;

	/** Each delivered sample, decoded as Message Type. */
	UPROPERTY(BlueprintAssignable, Category = "RTPS")
	FRammsRtpsMessageEvent OnMessage;

	/** The newest sample into Message (a struct of Message Type). False before the first. */
	UFUNCTION(BlueprintCallable, CustomThunk, Category = "RTPS", meta = (CustomStructureParam = "Message"))
	bool GetLatest(int32& Message);
	DECLARE_FUNCTION(execGetLatest);

	/** The newest sample (empty before the first). */
	UFUNCTION(BlueprintPure, Category = "RTPS")
	FInstancedStruct GetLatestInstanced() const { return Latest; }

	/** The newest sample as JSON (its members by name), "" before the first: Python and scripts. */
	UFUNCTION(BlueprintCallable, Category = "RTPS")
	FString GetLatestJson() const;

	UFUNCTION(BlueprintPure, Category = "RTPS")
	bool HasMessage() const { return Latest.IsValid(); }

	/** Writers on the network matched to this topic's reader now. */
	UFUNCTION(BlueprintPure, Category = "RTPS")
	int32 GetMatchedWriters() const;

	UFUNCTION(BlueprintPure, Category = "RTPS")
	FString GetResolvedTopic() const { return ResolvedTopic; }

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	int32 ReceivedCount = 0;

	/** Samples not delivered: past Max Per Frame, superseded (Latest Only), or not decodable as Message Type. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	int32 DroppedCount = 0;

	/** World time of the newest sample, or -1. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	double LastReceiveTime = -1.0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	FString LastError;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	void OnSample(TConstArrayView<uint8> Bytes);
	bool Fail(const FString& Error);
	void StartEndpoint();
	void StopEndpoint();

	UFUNCTION()
	void OnRtpsStarted();
	UFUNCTION()
	void OnRtpsStopping();

	FInstancedStruct Latest;
	FString			 ResolvedTopic;
	int32			 SubscriptionId = 0;
	int32			 DecodeFailures = 0;
	int32			 DroppedEarlier = 0; // by the endpoints, for subscriptions before this one (RTPS stopped since)
};
