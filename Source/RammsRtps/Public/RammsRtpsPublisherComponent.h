// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "RammsRtpsTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "RammsRtpsPublisherComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FRammsRtpsPublishTick);

/**
 * Publishes a topic on the RTPS participant: any struct (a C++ USTRUCT or a Blueprint struct) encoded as
 * CDR, the ROS 2 / DDS wire format (see FRammsRtpsCdr for how members map).
 *
 * Set Topic and Message Type, then call Publish with a message of that type, or set Publish Rate and build the message
 * in On Publish. The writer is made while the participant runs (at Begin Play, or when it starts) and goes when it
 * stops.
 */
UCLASS(ClassGroup = (Ramms), meta = (BlueprintSpawnableComponent, DisplayName = "RTPS Publisher"))
class RAMMSRTPS_API URammsRtpsPublisherComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	URammsRtpsPublisherComponent();

	/** The DDS topic ("rt/chatter"), or a ROS 2 name ("/chatter", sent as rt/chatter). Empty: the message type's
	 *  registered default topic. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	FString Topic;

	/** The struct published. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	TObjectPtr<UScriptStruct> MessageType;

	/** The DDS type name ("std_msgs::msg::dds_::String_"). Empty: the message type's registered name. Readers match a
	 *  writer only when the names agree. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	FString TypeName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	ERammsRtpsReliability Reliability = ERammsRtpsReliability::Reliable;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS", AdvancedDisplay)
	ERammsRtpsBand Band = ERammsRtpsBand::Normal;

	/** XCDR1 for ROS 2 and the RAMMP robots. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS", AdvancedDisplay)
	ERammsRtpsCdrVersion CdrVersion = ERammsRtpsCdrVersion::Xcdr1;

	/** When above 0, On Publish fires at this rate (bounded by the frame rate), for a handler that builds the message
	 *  and calls Publish. 0: publish only when called. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (ClampMin = "0.0", ClampMax = "1000.0"))
	float PublishRateHz = 0.0f;

	UPROPERTY(BlueprintAssignable, Category = "RTPS")
	FRammsRtpsPublishTick OnPublish;

	/** Publish Message, a struct of Message Type. False (Last Error says why) before Begin Play, without RTPS, or for a
	 *  message that does not encode. */
	UFUNCTION(BlueprintCallable, CustomThunk, Category = "RTPS", meta = (CustomStructureParam = "Message"))
	bool Publish(const int32& Message);
	DECLARE_FUNCTION(execPublish);

	/** Publish a message held in an instanced struct (C++ and Python). */
	UFUNCTION(BlueprintCallable, Category = "RTPS")
	bool PublishInstanced(const FInstancedStruct& Message);

	/** Publish a message of Message Type given as JSON (its members by name: Python and scripts). */
	UFUNCTION(BlueprintCallable, Category = "RTPS")
	bool PublishJson(const FString& Json);

	/** Publish the Struct at Data (C++). */
	bool PublishStruct(const UScriptStruct* Struct, const void* Data);

	/** Readers on the network matched to this topic's writer now. */
	UFUNCTION(BlueprintPure, Category = "RTPS")
	int32 GetMatchedReaders() const;

	/** The topic and type name in use (after Begin Play). */
	UFUNCTION(BlueprintPure, Category = "RTPS")
	FString GetResolvedTopic() const { return ResolvedTopic; }

	UFUNCTION(BlueprintPure, Category = "RTPS")
	FString GetResolvedTypeName() const { return ResolvedTypeName; }

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	int32 SentCount = 0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	FString LastError;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	bool Fail(const FString& Error);
	void StartEndpoint();

	UFUNCTION()
	void OnRtpsStarted();
	UFUNCTION()
	void OnRtpsStopping();

	FString ResolvedTopic;
	FString ResolvedTypeName;
	bool	bReady = false;
	double	NextPublishTime = 0.0;
};
