// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsPublisherComponent.h"

#include "Blueprint/BlueprintExceptionInfo.h"
#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "RammsRtpsComponentUtils.h"
#include "RammsRtpsNative.h"

#define LOCTEXT_NAMESPACE "RammsRtpsPublisher"

URammsRtpsPublisherComponent::URammsRtpsPublisherComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

bool URammsRtpsPublisherComponent::Fail(const FString& Error)
{
	if (LastError != Error)
	{
		UE_LOG(LogRammsRtps, Warning, TEXT("%s on %s: %s"), *GetName(), GetOwner() ? *GetOwner()->GetName() : TEXT("?"), *Error);
	}
	LastError = Error;
	return false;
}

void URammsRtpsPublisherComponent::BeginPlay()
{
	Super::BeginPlay();
	bReady = false;
	RAMMS_RTPS_FOLLOW_PARTICIPANT();
	StartEndpoint();
}

void URammsRtpsPublisherComponent::OnRtpsStarted()
{
	if (HasBegunPlay())
	{
		StartEndpoint();
	}
}

void URammsRtpsPublisherComponent::OnRtpsStopping()
{
	// The writer goes with the participant: none until it starts again.
	bReady = false;
}

void URammsRtpsPublisherComponent::StartEndpoint()
{
	if (bReady)
	{
		return;
	}
	ResolvedTopic = RammsRtps::ResolveTopic(Topic, MessageType);
	ResolvedTypeName = RammsRtps::ResolveTypeName(TypeName, MessageType, ResolvedTopic);
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsToStartOn(this);
	if (!Endpoints)
	{
		// RTPS not running: made when it starts.
		return;
	}
	FString Error;
	if (!MessageType)
	{
		Fail(TEXT("no Message Type"));
		return;
	}
	if (ResolvedTopic.IsEmpty())
	{
		Fail(TEXT("no Topic (and the message type has no default)"));
		return;
	}
	if (ResolvedTypeName.IsEmpty())
	{
		Fail(FString::Printf(TEXT("no Type Name for %s (and %s has no registered one)"), *ResolvedTopic, *MessageType->GetName()));
		return;
	}
	if (!FRammsRtpsCdr::CanEncode(MessageType, &Error))
	{
		Fail(Error);
		return;
	}
	if (!Endpoints->AddWriter(ResolvedTopic, ResolvedTypeName, RammsRtps::Qos(Reliability, Band), Error))
	{
		Fail(Error);
		return;
	}
	bReady = true;
	LastError.Reset();
	NextPublishTime = 0.0;
}

void URammsRtpsPublisherComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Its play is over: no more samples, even through a reference kept to it (the writer stays while the participant
	// runs, shared with any publisher of the topic).
	RammsRtps::Unfollow(this);
	bReady = false;
	Super::EndPlay(EndPlayReason);
}

void URammsRtpsPublisherComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bReady || PublishRateHz <= 0.0f || !GetWorld())
	{
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now < NextPublishTime)
	{
		return;
	}
	// The next slot of the rate's grid after now: a slow frame skips the slots it missed, and the rate stays the grid's.
	NextPublishTime = RammsRtps::NextSlot(NextPublishTime, 1.0 / PublishRateHz, Now);
	OnPublish.Broadcast();
}

bool URammsRtpsPublisherComponent::PublishStruct(const UScriptStruct* Struct, const void* Data)
{
	if (!bReady)
	{
		return RammsRtps::EndpointsOf(this) ? Fail(LastError.IsEmpty() ? TEXT("not ready (before Begin Play?)") : LastError) : false;
	}
	if (!Struct || !Data)
	{
		return Fail(TEXT("no message"));
	}
	if (Struct != MessageType && !Struct->IsChildOf(MessageType))
	{
		return Fail(FString::Printf(TEXT("a %s is not the Message Type %s"), *Struct->GetName(), *MessageType->GetName()));
	}
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	if (!Endpoints)
	{
		return false;
	}
	TArray<uint8> Bytes;
	FString		  Error;
	if (!FRammsRtpsCdr::Encode(MessageType, Data, CdrVersion, Bytes, &Error))
	{
		return Fail(Error);
	}
	if (!Endpoints->Publish(ResolvedTopic, Bytes))
	{
		return Fail(FString::Printf(TEXT("%s: the sample was not accepted (%d bytes)"), *ResolvedTopic, Bytes.Num()));
	}
	++SentCount;
	return true;
}

bool URammsRtpsPublisherComponent::Publish(const int32& Message)
{
	checkNoEntry(); // CustomThunk: execPublish runs instead
	return false;
}

DEFINE_FUNCTION(URammsRtpsPublisherComponent::execPublish)
{
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentPropertyContainer = nullptr;
	Stack.StepCompiledIn<FStructProperty>(nullptr);
	const FStructProperty* MessageProp = CastField<FStructProperty>(Stack.MostRecentProperty);
	const void*			   MessagePtr = Stack.MostRecentPropertyAddress;
	P_FINISH;

	if (!MessageProp || !MessagePtr)
	{
		FBlueprintExceptionInfo ExceptionInfo(EBlueprintExceptionType::AbortExecution, LOCTEXT("PublishNoMessage", "Publish needs a message struct"));
		FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
		*static_cast<bool*>(RESULT_PARAM) = false;
		return;
	}
	P_NATIVE_BEGIN;
	*static_cast<bool*>(RESULT_PARAM) = P_THIS->PublishStruct(MessageProp->Struct, MessagePtr);
	P_NATIVE_END;
}

bool URammsRtpsPublisherComponent::PublishInstanced(const FInstancedStruct& Message)
{
	return PublishStruct(Message.GetScriptStruct(), Message.GetMemory());
}

bool URammsRtpsPublisherComponent::PublishJson(const FString& Json)
{
	if (!MessageType)
	{
		return Fail(TEXT("no Message Type"));
	}
	TSharedPtr<FJsonObject>			Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid())
	{
		return Fail(TEXT("not a JSON object"));
	}
	FInstancedStruct Message;
	Message.InitializeAs(MessageType);
	FText Why;
	if (!FJsonObjectConverter::JsonObjectToUStruct(Object.ToSharedRef(), MessageType, Message.GetMutableMemory(), 0, 0, false, &Why))
	{
		return Fail(FString::Printf(TEXT("the JSON is not a %s: %s"), *MessageType->GetName(), *Why.ToString()));
	}
	return PublishStruct(MessageType, Message.GetMemory());
}

int32 URammsRtpsPublisherComponent::GetMatchedReaders() const
{
	const FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	return Endpoints && bReady ? Endpoints->MatchedReaders(ResolvedTopic) : 0;
}

#undef LOCTEXT_NAMESPACE
