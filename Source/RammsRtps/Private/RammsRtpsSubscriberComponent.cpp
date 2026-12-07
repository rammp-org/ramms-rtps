// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsSubscriberComponent.h"

#include "Blueprint/BlueprintExceptionInfo.h"
#include "JsonObjectConverter.h"
#include "RammsRtpsComponentUtils.h"
#include "RammsRtpsNative.h"

#define LOCTEXT_NAMESPACE "RammsRtpsSubscriber"

bool URammsRtpsSubscriberComponent::Fail(const FString& Error)
{
	if (LastError != Error)
	{
		UE_LOG(LogRammsRtps, Warning, TEXT("%s on %s: %s"), *GetName(), GetOwner() ? *GetOwner()->GetName() : TEXT("?"), *Error);
	}
	LastError = Error;
	return false;
}

void URammsRtpsSubscriberComponent::BeginPlay()
{
	Super::BeginPlay();
	RAMMS_RTPS_FOLLOW_PARTICIPANT();
	StartEndpoint();
}

void URammsRtpsSubscriberComponent::OnRtpsStarted()
{
	if (HasBegunPlay())
	{
		StartEndpoint();
	}
}

void URammsRtpsSubscriberComponent::OnRtpsStopping()
{
	StopEndpoint();
}

void URammsRtpsSubscriberComponent::StartEndpoint()
{
	if (SubscriptionId != 0)
	{
		return;
	}
	ResolvedTopic = RammsRtps::ResolveTopic(Topic, MessageType);
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsToStartOn(this);
	if (!Endpoints)
	{
		return; // RTPS not running: made when it starts
	}
	const FString ResolvedTypeName = RammsRtps::ResolveTypeName(TypeName, MessageType, ResolvedTopic);
	FString		  Error;
	if (!MessageType)
	{
		Fail(TEXT("no Message Type"));
		return;
	}
	if (ResolvedTopic.IsEmpty() || ResolvedTypeName.IsEmpty())
	{
		Fail(TEXT("no Topic or Type Name (and the message type has no registered ones)"));
		return;
	}
	if (!FRammsRtpsCdr::CanEncode(MessageType, &Error))
	{
		Fail(Error);
		return;
	}
	TWeakObjectPtr<URammsRtpsSubscriberComponent> Weak(this);
	SubscriptionId = Endpoints->Subscribe(
		ResolvedTopic, ResolvedTypeName, RammsRtps::Qos(Reliability, Band), Delivery, MaxPerFrame,
		[Weak](TConstArrayView<uint8> Bytes) {
			if (URammsRtpsSubscriberComponent* Self = Weak.Get())
			{
				Self->OnSample(Bytes);
			}
		},
		Error);
	if (SubscriptionId == 0)
	{
		Fail(Error);
	}
}

void URammsRtpsSubscriberComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RammsRtps::Unfollow(this);
	StopEndpoint();
	Super::EndPlay(EndPlayReason);
}

void URammsRtpsSubscriberComponent::StopEndpoint()
{
	if (SubscriptionId != 0)
	{
		if (FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this))
		{
			// Kept: the next subscription (after RTPS starts again) counts from 0.
			DroppedEarlier += Endpoints->Dropped(SubscriptionId);
			Endpoints->Unsubscribe(SubscriptionId);
		}
		SubscriptionId = 0;
	}
}

void URammsRtpsSubscriberComponent::OnSample(TConstArrayView<uint8> Bytes)
{
	FInstancedStruct Message;
	Message.InitializeAs(MessageType);
	FString	   Error;
	const bool bDecoded = FRammsRtpsCdr::Decode(MessageType, Message.GetMutableMemory(), Bytes, &Error);
	if (!bDecoded)
	{
		++DecodeFailures;
	}
	// Dropped: the ones that did not decode, and the endpoints' (past the per-frame limit, or superseded), either way.
	const FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	DroppedCount = DecodeFailures + DroppedEarlier + (Endpoints ? Endpoints->Dropped(SubscriptionId) : 0);
	if (!bDecoded)
	{
		Fail(FString::Printf(TEXT("a sample on %s did not decode as %s: %s"), *ResolvedTopic, *MessageType->GetName(), *Error));
		return;
	}
	++ReceivedCount;
	LastReceiveTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	Latest = Message;
	OnMessage.Broadcast(Message);
}

bool URammsRtpsSubscriberComponent::GetLatest(int32& Message)
{
	checkNoEntry(); // CustomThunk: execGetLatest runs instead
	return false;
}

DEFINE_FUNCTION(URammsRtpsSubscriberComponent::execGetLatest)
{
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentPropertyContainer = nullptr;
	Stack.StepCompiledIn<FStructProperty>(nullptr);
	const FStructProperty* MessageProp = CastField<FStructProperty>(Stack.MostRecentProperty);
	void*				   MessagePtr = Stack.MostRecentPropertyAddress;
	P_FINISH;

	if (!MessageProp || !MessagePtr)
	{
		FBlueprintExceptionInfo ExceptionInfo(EBlueprintExceptionType::AbortExecution, LOCTEXT("GetLatestNoMessage", "Get Latest needs a message struct"));
		FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
		*static_cast<bool*>(RESULT_PARAM) = false;
		return;
	}
	P_NATIVE_BEGIN;
	const FInstancedStruct& Latest = P_THIS->Latest;
	const bool				bOk = Latest.IsValid() && Latest.GetScriptStruct()->IsChildOf(MessageProp->Struct);
	if (bOk)
	{
		MessageProp->Struct->CopyScriptStruct(MessagePtr, Latest.GetMemory());
	}
	*static_cast<bool*>(RESULT_PARAM) = bOk;
	P_NATIVE_END;
}

FString URammsRtpsSubscriberComponent::GetLatestJson() const
{
	FString Json;
	if (Latest.IsValid())
	{
		FJsonObjectConverter::UStructToJsonObjectString(Latest.GetScriptStruct(), Latest.GetMemory(), Json, 0, 0, 0, nullptr, false);
	}
	return Json;
}

int32 URammsRtpsSubscriberComponent::GetMatchedWriters() const
{
	const FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	return Endpoints && SubscriptionId != 0 ? Endpoints->MatchedWriters(ResolvedTopic) : 0;
}

#undef LOCTEXT_NAMESPACE
