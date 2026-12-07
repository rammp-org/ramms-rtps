// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsCallServiceAction.h"

#include "Engine/Engine.h"
#include "RammsRtpsComponentUtils.h"

URammsRtpsCallServiceAction* URammsRtpsCallServiceAction::CallRtpsService(UObject* WorldContextObject, const FString& Service, const FString& TypeName,
	const FInstancedStruct& Request, UScriptStruct* ResponseType, float TimeoutSeconds, ERammsRtpsCdrVersion CdrVersion)
{
	URammsRtpsCallServiceAction* Action = NewObject<URammsRtpsCallServiceAction>();
	Action->WorldContext = WorldContextObject;
	Action->Service = Service.TrimStartAndEnd();
	Action->TypeName = TypeName.TrimStartAndEnd();
	Action->Request = Request;
	Action->ResponseType = ResponseType;
	Action->TimeoutSeconds = TimeoutSeconds;
	Action->CdrVersion = CdrVersion;
	if (UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr)
	{
		Action->RegisterWithGameInstance(World->GetGameInstance());
	}
	return Action;
}

void URammsRtpsCallServiceAction::Activate()
{
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsToStartOn(WorldContext.Get());
	if (!Endpoints)
	{
		Finish(false, {}, TEXT("RTPS is not running (nothing has called URammsRtpsSubsystem::Start), or is stopping"));
		return;
	}
	// A registered request type (the generated RAMMP services) brings its service, type name and response type.
	FString		   KnownService;
	FString		   KnownType;
	UScriptStruct* KnownResponse = nullptr;
	if (Request.IsValid() && FRammsRtpsServiceTypes::Find(Request.GetScriptStruct(), KnownService, KnownType, KnownResponse))
	{
		Service = Service.IsEmpty() ? KnownService : Service;
		TypeName = TypeName.IsEmpty() ? KnownType : TypeName;
		ResponseType = ResponseType ? ResponseType.Get() : KnownResponse;
	}
	if (Service.IsEmpty() || TypeName.IsEmpty() || !ResponseType || !Request.IsValid())
	{
		Finish(false, {}, TEXT("Service, Type Name, Request and Response Type are all needed"));
		return;
	}
	TArray<uint8> Bytes;
	FString		  Error;
	if (!FRammsRtpsCdr::Encode(Request.GetScriptStruct(), Request.GetMemory(), CdrVersion, Bytes, &Error))
	{
		Finish(false, {}, Error);
		return;
	}
	TWeakObjectPtr<URammsRtpsCallServiceAction> Weak(this);
	Endpoints->Call(Service, TypeName, MoveTemp(Bytes), TimeoutSeconds, [Weak](bool bOk, TConstArrayView<uint8> Reply, const FString& Why) {
		if (URammsRtpsCallServiceAction* Self = Weak.Get())
		{
			Self->Finish(bOk, Reply, Why);
		}
	});
}

void URammsRtpsCallServiceAction::Finish(bool bOk, TConstArrayView<uint8> Reply, const FString& Error)
{
	if (bOk)
	{
		FInstancedStruct Response;
		Response.InitializeAs(ResponseType);
		FString Why;
		if (FRammsRtpsCdr::Decode(ResponseType, Response.GetMutableMemory(), Reply, &Why))
		{
			OnReply.Broadcast(Response);
		}
		else
		{
			OnFailed.Broadcast(FString::Printf(TEXT("the reply did not decode as %s: %s"), *ResponseType->GetName(), *Why));
		}
	}
	else
	{
		OnFailed.Broadcast(Error);
	}
	SetReadyToDestroy();
}
