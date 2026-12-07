// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "StructUtils/InstancedStruct.h"
#include "RammsRtpsBlueprintLibrary.generated.h"

/** Helpers for RTPS messages held in instanced structs (On Message, On Request): JSON in and out, for Python, scripts
 *  and debugging. */
UCLASS()
class RAMMSRTPS_API URammsRtpsBlueprintLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** The message as JSON, its members by name ("" for an empty instanced struct). */
	UFUNCTION(BlueprintPure, Category = "RTPS")
	static FString MessageToJson(const FInstancedStruct& Message);

	/** A message of Type from JSON (its members by name). Empty (not valid) when the JSON is not a Type. */
	UFUNCTION(BlueprintCallable, Category = "RTPS")
	static FInstancedStruct MessageFromJson(UScriptStruct* Type, const FString& Json);

	/** The DDS type name registered for Type ("nav_msgs::msg::dds_::Odometry_"), on Topic when given (a DDS name, or a
	 *  ROS 2 one: "/rammp/seat_command"), or "". */
	UFUNCTION(BlueprintPure, Category = "RTPS")
	static FString GetMessageTypeName(UScriptStruct* Type, const FString& Topic = TEXT(""));

	/** The default topic registered for Type ("rt/base/odom"), or "". */
	UFUNCTION(BlueprintPure, Category = "RTPS")
	static FString GetMessageDefaultTopic(UScriptStruct* Type);

	/**
	 * A component of Class on Owner during play, not yet registered, for scripts (Python) that add endpoints at run
	 * time: set its properties (Topic, Message Type, ...), then call Finish Component, which registers it and so begins
	 * its play. Blueprints add components the usual way.
	 */
	UFUNCTION(BlueprintCallable, Category = "RTPS", meta = (DeterminesOutputType = "Class"))
	static UActorComponent* CreateDeferredComponent(AActor* Owner, TSubclassOf<UActorComponent> Class);

	/** Register a component from Create Deferred Component: it begins play if its owner has. */
	UFUNCTION(BlueprintCallable, Category = "RTPS")
	static bool FinishComponent(UActorComponent* Component);
};
