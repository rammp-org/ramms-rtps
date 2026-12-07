// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "RammsRtpsTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "RammsRtpsServiceServerComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FRammsRtpsRequestEvent, const FInstancedStruct&, Request, FRammsRtpsResponder, Responder);

/**
 * Serves a ROS 2 service on the RTPS participant: each request is decoded into Request Type and handed to
 * On Request with a responder; answer it with Respond (a struct of Response Type), then or later. ROS 2 clients
 * (rclcpp, rclpy, ros2 service call) and espp's ServiceClient call it alike.
 *
 * Requests arrive on the game thread at the start of the world tick. A request never answered times out at the caller.
 */
UCLASS(ClassGroup = (Ramms), meta = (BlueprintSpawnableComponent, DisplayName = "RTPS Service Server"))
class RAMMSRTPS_API URammsRtpsServiceServerComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	/** The ROS 2 service name ("/add_two_ints"). Empty with a registered Request Type (the RAMMP services): its own. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	FString Service;

	/** The base DDS service type ("example_interfaces::srv::dds_::AddTwoInts"; the _Request_/_Response_ suffixes are
	 *  added). Empty with a registered Request Type: its own (as is Response Type). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	FString TypeName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	TObjectPtr<UScriptStruct> RequestType;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS")
	TObjectPtr<UScriptStruct> ResponseType;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS", AdvancedDisplay)
	ERammsRtpsBand Band = ERammsRtpsBand::Normal;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RTPS", AdvancedDisplay)
	ERammsRtpsCdrVersion CdrVersion = ERammsRtpsCdrVersion::Xcdr1;

	UPROPERTY(BlueprintAssignable, Category = "RTPS")
	FRammsRtpsRequestEvent OnRequest;

	/** Answer the request Responder came with: Response is a struct of Response Type. False for a responder already
	 *  used (or from an earlier play), or a response that does not encode. */
	UFUNCTION(BlueprintCallable, CustomThunk, Category = "RTPS", meta = (CustomStructureParam = "Response"))
	bool Respond(FRammsRtpsResponder Responder, const int32& Response);
	DECLARE_FUNCTION(execRespond);

	UFUNCTION(BlueprintCallable, Category = "RTPS")
	bool RespondInstanced(FRammsRtpsResponder Responder, const FInstancedStruct& Response);

	/** Answer with Response Type given as JSON. */
	UFUNCTION(BlueprintCallable, Category = "RTPS")
	bool RespondJson(FRammsRtpsResponder Responder, const FString& Json);

	bool RespondStruct(FRammsRtpsResponder Responder, const UScriptStruct* Struct, const void* Data);

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	int32 RequestCount = 0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "RTPS")
	FString LastError;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	void OnRequestBytes(TConstArrayView<uint8> Bytes, FRammsRtpsResponder Responder);
	bool Fail(const FString& Error);
	void StartEndpoint();
	void StopEndpoint();

	UFUNCTION()
	void OnRtpsStarted();
	UFUNCTION()
	void OnRtpsStopping();

	int32 ServerId = 0;
	bool  bWarnedUnbound = false;
};
