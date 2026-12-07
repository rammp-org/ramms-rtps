// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "RammsRtpsTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "RammsRtpsInterfaceProfile.generated.h"

class URammsRtpsInterfaceComponent;

/** What an endpoint of a profile does. */
UENUM(BlueprintType)
enum class ERammsRtpsEndpointKind : uint8
{
	/** The robot publishes: the binding fills each sample. */
	Publish,
	/** The robot subscribes: the binding takes each sample. */
	Subscribe,
	/** The robot serves a ROS 2 service: the binding answers each request. */
	ServiceServer,
};

/**
 * Moves data between a robot and one endpoint's messages: reads the robot to fill a sample it publishes, drives it from
 * a sample it receives, or answers a request. C++ or Blueprint (override the events); set up inline in a profile, and
 * copied per robot when play begins, so its state is the robot's own.
 */
UCLASS(Abstract, Blueprintable, EditInlineNew, DefaultToInstanced, CollapseCategories)
class RAMMSRTPS_API URammsRtpsBinding : public UObject
{
	GENERATED_BODY()

public:
	/** Find what the binding reads or drives on Robot. False (Why says why): the endpoint stays off. The endpoint's
	 *  message type is Message Type (and Response Type, for a service). */
	UFUNCTION(BlueprintNativeEvent, Category = "RTPS")
	bool Bind(AActor* Robot, FString& Why);

	/** Publish: fill Message (already a struct of Message Type) for one sample. False: no sample this time. */
	UFUNCTION(BlueprintNativeEvent, Category = "RTPS")
	bool Fill(UPARAM(ref) FInstancedStruct& Message);

	/** Subscribe: one received sample, a struct of Message Type. */
	UFUNCTION(BlueprintNativeEvent, Category = "RTPS")
	void Consume(const FInstancedStruct& Message);

	/** Service server: answer Request (a struct of Message Type) into Response (already a struct of Response Type).
	 *  False: no answer (the caller times out). */
	UFUNCTION(BlueprintNativeEvent, Category = "RTPS")
	bool Answer(const FInstancedStruct& Request, UPARAM(ref) FInstancedStruct& Response);

	/** The robot starts playing the robot (see the interface's Only While Possessed): when play begins if it already
	 *  does, and each time it is possessed again. Drop state from before it (a pose to difference against). */
	UFUNCTION(BlueprintNativeEvent, Category = "RTPS")
	void Resumed();

	/** The robot stops playing the robot (another is possessed, or play ends): stop driving it, as the real robot does
	 *  when its commands stop (zero a target Consume set). Resumed follows if it plays the robot again. */
	UFUNCTION(BlueprintNativeEvent, Category = "RTPS")
	void Paused();

	/** The binding is let go: its endpoint did not start after Bind, or play ends. Undo what Bind set up (a delegate it
	 *  bound on the robot). No event follows. */
	UFUNCTION(BlueprintNativeEvent, Category = "RTPS")
	void Unbind();

	/** The endpoint's message type (the request type, for a service). Set before Bind. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "RTPS")
	TObjectPtr<UScriptStruct> MessageType;

	/** A service's response type. Set before Bind. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "RTPS")
	TObjectPtr<UScriptStruct> ResponseType;

	/** The interface running this binding (its outer). */
	UFUNCTION(BlueprintPure, Category = "RTPS")
	URammsRtpsInterfaceComponent* GetInterface() const;

protected:
	/** Bind's check that Message Type is Expected (a binding written for one message). */
	bool ExpectMessageType(const UScriptStruct* Expected, FString& Why) const;
};

/** One endpoint of a robot's RTPS interface. */
USTRUCT(BlueprintType)
struct RAMMSRTPS_API FRammsRtpsProfileEndpoint
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	bool bEnabled = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	ERammsRtpsEndpointKind Kind = ERammsRtpsEndpointKind::Publish;

	/** The topic (DDS "rt/base/odom", or ROS 2 "/base/odom") or, for a service, its ROS 2 name. "{ns}" is the
	 *  interface's namespace (a robot's own topics when several share a domain). Empty: the message type's default
	 *  topic, or for a service its registered name. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	FString Topic;

	/** The message struct (the request struct, for a service). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	TObjectPtr<UScriptStruct> MessageType;

	/** A service's response struct. Empty with a registered request struct: its own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (EditCondition = "Kind == ERammsRtpsEndpointKind::ServiceServer"))
	TObjectPtr<UScriptStruct> ResponseType;

	/** The DDS type name (a service's base type). Empty: the registered one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", AdvancedDisplay)
	FString TypeName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	ERammsRtpsReliability Reliability = ERammsRtpsReliability::Reliable;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", AdvancedDisplay)
	ERammsRtpsBand Band = ERammsRtpsBand::Normal;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", AdvancedDisplay)
	ERammsRtpsCdrVersion CdrVersion = ERammsRtpsCdrVersion::Xcdr1;

	/** Publish: samples a second (bounded by the frame rate). 0: every frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (ClampMin = "0.0", EditCondition = "Kind == ERammsRtpsEndpointKind::Publish"))
	float RateHz = 50.0f;

	/** Subscribe: how samples are handed to the binding. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (EditCondition = "Kind == ERammsRtpsEndpointKind::Subscribe"))
	ERammsRtpsDelivery Delivery = ERammsRtpsDelivery::EverySample;

	/** What fills, takes or answers the messages. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced, Category = "RTPS")
	TObjectPtr<URammsRtpsBinding> Binding;
};

/**
 * A robot's RTPS interface as data: its endpoints, each bound to what it reads or drives on the robot. An RTPS
 * Interface component runs one on a robot. The RAMMP Gen1 base (odometry, TF, IMU) is the built-in default.
 */
UCLASS(BlueprintType)
class RAMMSRTPS_API URammsRtpsInterfaceProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	TArray<FRammsRtpsProfileEndpoint> Endpoints;

	/** The RAMMP base's built-in profile: rt/base/odom, rt/tf and rt/base/imu at 50 Hz from the robot's base body and
	 *  IMU, as the real MIB publishes them. Made once, kept for the process (transient, never saved). */
	static URammsRtpsInterfaceProfile* GetBuiltInBaseProfile();
};
