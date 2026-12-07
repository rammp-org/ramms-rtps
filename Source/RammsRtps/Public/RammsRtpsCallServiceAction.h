// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintAsyncActionBase.h"
#include "RammsRtpsTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "RammsRtpsCallServiceAction.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FRammsRtpsReplyEvent, const FInstancedStruct&, Response);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FRammsRtpsCallFailedEvent, const FString&, Reason);

/**
 * Calls a ROS 2 service over the simulator's RTPS participant, as a Blueprint async node: waits for a server for up to
 * Timeout, sends Request, and fires On Reply with the response decoded as Response Type, or On Failed with the reason.
 */
UCLASS()
class RAMMSRTPS_API URammsRtpsCallServiceAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	/**
	 * @param Service		The ROS 2 service name ("/add_two_ints").
	 * @param TypeName		The base DDS service type ("example_interfaces::srv::dds_::AddTwoInts").
	 * @param Request		The request (Make Instanced Struct of the request struct).
	 * @param ResponseType	The struct the reply decodes into.
	 * @param TimeoutSeconds	For a server to appear and answer.
	 */
	UFUNCTION(BlueprintCallable, Category = "RTPS", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Call RTPS Service"))
	static URammsRtpsCallServiceAction* CallRtpsService(UObject* WorldContextObject, const FString& Service, const FString& TypeName, const FInstancedStruct& Request,
		UScriptStruct* ResponseType, float TimeoutSeconds = 5.0f, ERammsRtpsCdrVersion CdrVersion = ERammsRtpsCdrVersion::Xcdr1);

	UPROPERTY(BlueprintAssignable)
	FRammsRtpsReplyEvent OnReply;

	UPROPERTY(BlueprintAssignable)
	FRammsRtpsCallFailedEvent OnFailed;

	virtual void Activate() override;

private:
	void Finish(bool bOk, TConstArrayView<uint8> Reply, const FString& Error);

	TWeakObjectPtr<UObject> WorldContext;
	FString					Service;
	FString					TypeName;
	/** A property, so the garbage collector keeps its struct type (a Blueprint struct, say) while the call waits. */
	UPROPERTY()
	FInstancedStruct Request;
	UPROPERTY()
	TObjectPtr<UScriptStruct> ResponseType;
	float					  TimeoutSeconds = 5.0f;
	ERammsRtpsCdrVersion	  CdrVersion = ERammsRtpsCdrVersion::Xcdr1;
};
