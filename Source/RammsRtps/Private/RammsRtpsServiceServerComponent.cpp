// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsServiceServerComponent.h"

#include "Blueprint/BlueprintExceptionInfo.h"
#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"
#include "RammsRtpsComponentUtils.h"
#include "RammsRtpsNative.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#define LOCTEXT_NAMESPACE "RammsRtpsServiceServer"

bool URammsRtpsServiceServerComponent::Fail(const FString& Error)
{
	if (LastError != Error)
	{
		UE_LOG(LogRammsRtps, Warning, TEXT("%s on %s: %s"), *GetName(), GetOwner() ? *GetOwner()->GetName() : TEXT("?"), *Error);
	}
	LastError = Error;
	return false;
}

void URammsRtpsServiceServerComponent::BeginPlay()
{
	Super::BeginPlay();
	RAMMS_RTPS_FOLLOW_PARTICIPANT();
	StartEndpoint();
}

void URammsRtpsServiceServerComponent::OnRtpsStarted()
{
	if (HasBegunPlay())
	{
		StartEndpoint();
	}
}

void URammsRtpsServiceServerComponent::OnRtpsStopping()
{
	StopEndpoint();
}

void URammsRtpsServiceServerComponent::StartEndpoint()
{
	if (ServerId != 0)
	{
		return;
	}
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsToStartOn(this);
	if (!Endpoints)
	{
		return; // RTPS not running: served when it starts
	}
	FString Error;
	// A registered request type (the generated RAMMP services) brings its service, type name and response type.
	FString		   KnownService;
	FString		   KnownType;
	UScriptStruct* KnownResponse = nullptr;
	if (RequestType && FRammsRtpsServiceTypes::Find(RequestType, KnownService, KnownType, KnownResponse))
	{
		if (Service.TrimStartAndEnd().IsEmpty())
		{
			Service = KnownService;
		}
		if (TypeName.TrimStartAndEnd().IsEmpty())
		{
			TypeName = KnownType;
		}
		if (!ResponseType)
		{
			ResponseType = KnownResponse;
		}
	}
	if (Service.TrimStartAndEnd().IsEmpty() || TypeName.TrimStartAndEnd().IsEmpty() || !RequestType || !ResponseType)
	{
		Fail(TEXT("Service, Type Name, Request Type and Response Type are all needed"));
		return;
	}
	if (!FRammsRtpsCdr::CanEncode(RequestType, &Error) || !FRammsRtpsCdr::CanEncode(ResponseType, &Error))
	{
		Fail(Error);
		return;
	}
	TWeakObjectPtr<URammsRtpsServiceServerComponent> Weak(this);
	ServerId = Endpoints->AddServiceServer(
		Service.TrimStartAndEnd(), TypeName.TrimStartAndEnd(), Band,
		[Weak](TConstArrayView<uint8> Bytes, FRammsRtpsResponder Responder) {
			if (URammsRtpsServiceServerComponent* Self = Weak.Get())
			{
				Self->OnRequestBytes(Bytes, Responder);
			}
		},
		Error);
	if (ServerId == 0)
	{
		Fail(Error);
	}
}

void URammsRtpsServiceServerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RammsRtps::Unfollow(this);
	StopEndpoint();
	Super::EndPlay(EndPlayReason);
}

void URammsRtpsServiceServerComponent::StopEndpoint()
{
	if (ServerId != 0)
	{
		if (FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this))
		{
			Endpoints->RemoveServiceServer(ServerId);
		}
		ServerId = 0;
	}
}

void URammsRtpsServiceServerComponent::OnRequestBytes(TConstArrayView<uint8> Bytes, FRammsRtpsResponder Responder)
{
	// Nobody can answer it: drop its responder now rather than hold it until the server leaves play.
	auto Drop = [this, &Responder]() {
		if (FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this))
		{
			Endpoints->Discard(Responder);
		}
	};
	if (!OnRequest.IsBound())
	{
		Drop();
		if (!bWarnedUnbound)
		{
			bWarnedUnbound = true;
			UE_LOG(LogRammsRtps, Warning, TEXT("%s: a request to %s, but nothing handles On Request: left unanswered"), *GetNameSafe(GetOwner()), *Service);
		}
		return;
	}
	FInstancedStruct Request;
	Request.InitializeAs(RequestType);
	FString Error;
	if (!FRammsRtpsCdr::Decode(RequestType, Request.GetMutableMemory(), Bytes, &Error))
	{
		Drop();
		Fail(FString::Printf(TEXT("a request to %s did not decode as %s: %s (left unanswered)"), *Service, *RequestType->GetName(), *Error));
		return;
	}
	++RequestCount;
	OnRequest.Broadcast(Request, Responder);
}

bool URammsRtpsServiceServerComponent::RespondStruct(FRammsRtpsResponder Responder, const UScriptStruct* Struct, const void* Data)
{
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	if (!Endpoints || !Responder.IsValid())
	{
		return Fail(TEXT("no request to answer (RTPS not running, or an empty responder)"));
	}
	if (ServerId == 0)
	{
		return Fail(TEXT("this server is not in play (it answers only while it serves)"));
	}
	if (Responder.Server != ServerId)
	{
		// Checked before encoding, and the request is left for its own server to answer.
		return Fail(TEXT("that request came to another service: answer it with that service's server"));
	}
	if (!Struct || !Data || !ResponseType || (Struct != ResponseType && !Struct->IsChildOf(ResponseType)))
	{
		return Fail(FString::Printf(TEXT("the response is not a %s"), ResponseType ? *ResponseType->GetName() : TEXT("(no Response Type)")));
	}
	TArray<uint8> Bytes;
	FString		  Error;
	if (!FRammsRtpsCdr::Encode(ResponseType, Data, CdrVersion, Bytes, &Error))
	{
		return Fail(Error);
	}
	if (!Endpoints->Respond(Responder, Bytes))
	{
		return Fail(TEXT("that request was already answered, or is from an earlier play"));
	}
	return true;
}

bool URammsRtpsServiceServerComponent::Respond(FRammsRtpsResponder Responder, const int32& Response)
{
	checkNoEntry(); // CustomThunk: execRespond runs instead
	return false;
}

DEFINE_FUNCTION(URammsRtpsServiceServerComponent::execRespond)
{
	P_GET_STRUCT(FRammsRtpsResponder, Responder);
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentPropertyContainer = nullptr;
	Stack.StepCompiledIn<FStructProperty>(nullptr);
	const FStructProperty* ResponseProp = CastField<FStructProperty>(Stack.MostRecentProperty);
	const void*			   ResponsePtr = Stack.MostRecentPropertyAddress;
	P_FINISH;

	if (!ResponseProp || !ResponsePtr)
	{
		FBlueprintExceptionInfo ExceptionInfo(EBlueprintExceptionType::AbortExecution, LOCTEXT("RespondNoResponse", "Respond needs a response struct"));
		FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
		*static_cast<bool*>(RESULT_PARAM) = false;
		return;
	}
	P_NATIVE_BEGIN;
	*static_cast<bool*>(RESULT_PARAM) = P_THIS->RespondStruct(Responder, ResponseProp->Struct, ResponsePtr);
	P_NATIVE_END;
}

bool URammsRtpsServiceServerComponent::RespondInstanced(FRammsRtpsResponder Responder, const FInstancedStruct& Response)
{
	return RespondStruct(Responder, Response.GetScriptStruct(), Response.GetMemory());
}

bool URammsRtpsServiceServerComponent::RespondJson(FRammsRtpsResponder Responder, const FString& Json)
{
	if (!ResponseType)
	{
		return Fail(TEXT("no Response Type"));
	}
	TSharedPtr<FJsonObject>			Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid())
	{
		return Fail(TEXT("not a JSON object"));
	}
	FInstancedStruct Response;
	Response.InitializeAs(ResponseType);
	FText Why;
	if (!FJsonObjectConverter::JsonObjectToUStruct(Object.ToSharedRef(), ResponseType, Response.GetMutableMemory(), 0, 0, false, &Why))
	{
		return Fail(FString::Printf(TEXT("the JSON is not a %s: %s"), *ResponseType->GetName(), *Why.ToString()));
	}
	return RespondStruct(Responder, ResponseType, Response.GetMemory());
}

#undef LOCTEXT_NAMESPACE
