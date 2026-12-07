// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsBlueprintLibrary.h"

#include "Components/ActorComponent.h"
#include "Dom/JsonObject.h"
#include "GameFramework/Actor.h"
#include "JsonObjectConverter.h"
#include "RammsRtpsCdr.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

FString URammsRtpsBlueprintLibrary::MessageToJson(const FInstancedStruct& Message)
{
	FString Json;
	if (Message.IsValid())
	{
		FJsonObjectConverter::UStructToJsonObjectString(Message.GetScriptStruct(), Message.GetMemory(), Json, 0, 0, 0, nullptr, false);
	}
	return Json;
}

FInstancedStruct URammsRtpsBlueprintLibrary::MessageFromJson(UScriptStruct* Type, const FString& Json)
{
	FInstancedStruct Message;
	if (!Type)
	{
		return Message;
	}
	TSharedPtr<FJsonObject>			Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid())
	{
		return Message;
	}
	Message.InitializeAs(Type);
	if (!FJsonObjectConverter::JsonObjectToUStruct(Object.ToSharedRef(), Type, Message.GetMutableMemory()))
	{
		Message.Reset();
	}
	return Message;
}

FString URammsRtpsBlueprintLibrary::GetMessageTypeName(UScriptStruct* Type, const FString& Topic)
{
	const FString Trimmed = Topic.TrimStartAndEnd();
	return FRammsRtpsMessageTypes::GetTypeName(Type, Trimmed.StartsWith(TEXT("/")) ? TEXT("rt") + Trimmed : Trimmed);
}

FString URammsRtpsBlueprintLibrary::GetMessageDefaultTopic(UScriptStruct* Type)
{
	return FRammsRtpsMessageTypes::GetDefaultTopic(Type);
}

UActorComponent* URammsRtpsBlueprintLibrary::CreateDeferredComponent(AActor* Owner, TSubclassOf<UActorComponent> Class)
{
	if (!Owner || !*Class || Class->HasAnyClassFlags(CLASS_Abstract))
	{
		return nullptr;
	}
	return NewObject<UActorComponent>(Owner, Class, MakeUniqueObjectName(Owner, Class), RF_Transient);
}

bool URammsRtpsBlueprintLibrary::FinishComponent(UActorComponent* Component)
{
	AActor* Owner = Component ? Component->GetOwner() : nullptr;
	if (!Owner || Component->IsRegistered())
	{
		return false;
	}
	Owner->AddInstanceComponent(Component);
	Component->RegisterComponent(); // begins play when the owner has
	return Component->IsRegistered();
}
