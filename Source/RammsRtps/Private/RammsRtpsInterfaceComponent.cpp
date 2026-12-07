// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsInterfaceComponent.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "RammsRtpsComponentUtils.h"
#include "RammsRtpsNative.h"

URammsRtpsInterfaceComponent::URammsRtpsInterfaceComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	// After physics, so what the bindings read is this frame's.
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

bool URammsRtpsInterfaceComponent::IsPlayingRobot() const
{
	if (!bOnlyWhilePossessed)
	{
		return true;
	}
	const UWorld*			 World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	return Controller && Controller->GetPawn() == GetOwner();
}

FTransform URammsRtpsInterfaceComponent::GetOdomOrigin(const USceneComponent* Body)
{
	if (const FTransform* Origin = OdomOrigins.Find(Body))
	{
		return *Origin;
	}
	// odom: where the base was the first time, gravity-aligned (its heading only).
	const FTransform Pose = Body ? Body->GetComponentTransform() : FTransform::Identity;
	const FTransform Origin(FRotator(0.0, Pose.Rotator().Yaw, 0.0).Quaternion(), Pose.GetLocation());
	OdomOrigins.Add(Body, Origin);
	return Origin;
}

FString URammsRtpsInterfaceComponent::ApplyNamespace(const FString& Topic) const
{
	FString Out = Topic.Replace(TEXT("{ns}"), *Namespace.TrimStartAndEnd());
	while (Out.Contains(TEXT("//")))
	{
		Out.ReplaceInline(TEXT("//"), TEXT("/"));
	}
	return Out;
}

void URammsRtpsInterfaceComponent::BeginPlay()
{
	Super::BeginPlay();
	Status.Reset();
	Running.Reset();
	Bindings.Reset();
	OdomOrigins.Reset();
	if (!RammsRtps::EndpointsOf(this))
	{
		return; // RTPS off
	}
	const URammsRtpsInterfaceProfile* Used = Profile ? Profile.Get() : URammsRtpsInterfaceProfile::GetBuiltInBaseProfile();
	for (const FRammsRtpsProfileEndpoint& Spec : Used->Endpoints)
	{
		if (Spec.bEnabled)
		{
			Start(Spec);
		}
	}
	UE_LOG(LogRammsRtps, Log, TEXT("%s: RTPS interface %s:\n  %s"), *GetNameSafe(GetOwner()), Profile ? *Profile->GetName() : TEXT("(built-in RAMMP base)"),
		*FString::Join(Status, TEXT("\n  ")));
}

void URammsRtpsInterfaceComponent::Start(const FRammsRtpsProfileEndpoint& Spec)
{
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	const FString		 Label = Spec.Topic.IsEmpty() ? (Spec.MessageType ? Spec.MessageType->GetName() : FString(TEXT("?"))) : Spec.Topic;
	auto				 Off = [this, &Label](const FString& Why) { Status.Add(FString::Printf(TEXT("%s: off: %s"), *Label, *Why)); };
	if (!Endpoints)
	{
		return;
	}
	if (!Spec.MessageType)
	{
		Off(TEXT("no Message Type"));
		return;
	}
	if (!Spec.Binding)
	{
		Off(TEXT("no binding"));
		return;
	}
	FString Error;
	if (!FRammsRtpsCdr::CanEncode(Spec.MessageType, &Error))
	{
		Off(Error);
		return;
	}

	FRunning R;
	R.Kind = Spec.Kind;
	R.MessageType = Spec.MessageType;
	R.CdrVersion = Spec.CdrVersion;
	R.Period = Spec.RateHz > 0.0f ? 1.0 / Spec.RateHz : 0.0;
	FString TypeName = Spec.TypeName.TrimStartAndEnd();
	if (Spec.Kind == ERammsRtpsEndpointKind::ServiceServer)
	{
		// A registered request type brings its service name, type name and response type.
		FString		   KnownService;
		FString		   KnownType;
		UScriptStruct* KnownResponse = nullptr;
		FRammsRtpsServiceTypes::Find(Spec.MessageType, KnownService, KnownType, KnownResponse);
		R.Topic = ApplyNamespace(Spec.Topic.TrimStartAndEnd().IsEmpty() ? KnownService : Spec.Topic.TrimStartAndEnd());
		TypeName = TypeName.IsEmpty() ? KnownType : TypeName;
		R.ResponseType = Spec.ResponseType ? Spec.ResponseType.Get() : KnownResponse;
		if (R.Topic.IsEmpty() || TypeName.IsEmpty() || !R.ResponseType)
		{
			Off(TEXT("a service needs its name, type name and response type (or a registered request type)"));
			return;
		}
	}
	else
	{
		R.Topic = RammsRtps::DdsTopic(ApplyNamespace(Spec.Topic.TrimStartAndEnd().IsEmpty() ? FRammsRtpsMessageTypes::GetDefaultTopic(Spec.MessageType) : Spec.Topic));
		TypeName = RammsRtps::ResolveTypeName(TypeName, Spec.MessageType, R.Topic);
		if (R.Topic.IsEmpty() || TypeName.IsEmpty())
		{
			Off(TEXT("no topic or type name (and the message type has no registered ones)"));
			return;
		}
	}

	// The binding, copied for this robot: its state is the robot's own.
	URammsRtpsBinding* Binding = DuplicateObject<URammsRtpsBinding>(Spec.Binding, this);
	Binding->MessageType = Spec.MessageType;
	Binding->ResponseType = R.ResponseType;
	FString Why;
	if (!Binding->Bind(GetOwner(), Why))
	{
		Off(Why.IsEmpty() ? FString(TEXT("the binding did not bind")) : Why);
		return;
	}
	R.BindingIndex = Bindings.Add(Binding);

	const FRammsRtpsQos Qos = RammsRtps::Qos(Spec.Reliability, Spec.Band);
	const int32			Index = Running.Num();
	TWeakObjectPtr<URammsRtpsInterfaceComponent> Weak(this);
	switch (Spec.Kind)
	{
		case ERammsRtpsEndpointKind::Publish:
			if (!Endpoints->AddWriter(R.Topic, TypeName, Qos, Error))
			{
				Off(Error);
				return;
			}
			Status.Add(FString::Printf(TEXT("%s: publishing %s at %s (%s)"), *R.Topic, *Spec.MessageType->GetName(),
				Spec.RateHz > 0.0f ? *FString::Printf(TEXT("%.0f Hz"), Spec.RateHz) : TEXT("every frame"), *Binding->GetClass()->GetName()));
			break;
		case ERammsRtpsEndpointKind::Subscribe:
			R.SubscriptionId = Endpoints->Subscribe(R.Topic, TypeName, Qos, Spec.Delivery, 16,
				[Weak, Index](TConstArrayView<uint8> Bytes) {
					if (URammsRtpsInterfaceComponent* Self = Weak.Get())
					{
						Self->OnSample(Index, Bytes);
					}
				},
				Error);
			if (R.SubscriptionId == 0)
			{
				Off(Error);
				return;
			}
			Status.Add(FString::Printf(TEXT("%s: subscribed (%s, %s)"), *R.Topic, *Spec.MessageType->GetName(), *Binding->GetClass()->GetName()));
			break;
		case ERammsRtpsEndpointKind::ServiceServer:
			R.ServerId = Endpoints->AddServiceServer(R.Topic, TypeName, Spec.Band,
				[Weak, Index](TConstArrayView<uint8> Bytes, FRammsRtpsResponder Responder) {
					if (URammsRtpsInterfaceComponent* Self = Weak.Get())
					{
						Self->OnRequest(Index, Bytes, Responder);
					}
				},
				Error);
			if (R.ServerId == 0)
			{
				Off(Error);
				return;
			}
			Status.Add(FString::Printf(TEXT("%s: serving (%s -> %s, %s)"), *R.Topic, *Spec.MessageType->GetName(), *R.ResponseType->GetName(), *Binding->GetClass()->GetName()));
			break;
	}
	Running.Add(R);
}

void URammsRtpsInterfaceComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this))
	{
		for (const FRunning& R : Running)
		{
			if (R.SubscriptionId != 0)
			{
				Endpoints->Unsubscribe(R.SubscriptionId);
			}
			if (R.ServerId != 0)
			{
				Endpoints->RemoveServiceServer(R.ServerId);
			}
		}
	}
	Running.Reset();
	Bindings.Reset();
	Super::EndPlay(EndPlayReason);
}

void URammsRtpsInterfaceComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	if (!Endpoints || Running.Num() == 0 || !IsPlayingRobot())
	{
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	for (FRunning& R : Running)
	{
		if (R.Kind != ERammsRtpsEndpointKind::Publish || Now < R.NextTime)
		{
			continue;
		}
		// The next slot after now: a slow frame skips slots rather than bursting to catch up.
		R.NextTime = FMath::Max(R.NextTime + R.Period, Now);
		URammsRtpsBinding* Binding = Bindings.IsValidIndex(R.BindingIndex) ? Bindings[R.BindingIndex].Get() : nullptr;
		if (!Binding)
		{
			continue;
		}
		FInstancedStruct Message;
		Message.InitializeAs(R.MessageType);
		if (!Binding->Fill(Message))
		{
			continue;
		}
		TArray<uint8> Bytes;
		FString		  Error;
		if (FRammsRtpsCdr::Encode(R.MessageType, Message.GetMemory(), R.CdrVersion, Bytes, &Error) && Endpoints->Publish(R.Topic, Bytes))
		{
			++Published;
		}
	}
}

void URammsRtpsInterfaceComponent::OnSample(int32 RunningIndex, TConstArrayView<uint8> Bytes)
{
	if (!Running.IsValidIndex(RunningIndex) || !IsPlayingRobot())
	{
		return; // not the robot that plays the robot now: it does not act on commands
	}
	const FRunning&	   R = Running[RunningIndex];
	URammsRtpsBinding* Binding = Bindings.IsValidIndex(R.BindingIndex) ? Bindings[R.BindingIndex].Get() : nullptr;
	FInstancedStruct   Message;
	Message.InitializeAs(R.MessageType);
	if (Binding && FRammsRtpsCdr::Decode(R.MessageType, Message.GetMutableMemory(), Bytes))
	{
		++Received;
		Binding->Consume(Message);
	}
}

void URammsRtpsInterfaceComponent::OnRequest(int32 RunningIndex, TConstArrayView<uint8> Bytes, FRammsRtpsResponder Responder)
{
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	if (!Endpoints)
	{
		return;
	}
	const FRunning*	   R = Running.IsValidIndex(RunningIndex) ? &Running[RunningIndex] : nullptr;
	URammsRtpsBinding* Binding = R && Bindings.IsValidIndex(R->BindingIndex) ? Bindings[R->BindingIndex].Get() : nullptr;
	FInstancedStruct   Request;
	FInstancedStruct   Response;
	TArray<uint8>	   Reply;
	if (R && Binding && IsPlayingRobot())
	{
		Request.InitializeAs(R->MessageType);
		Response.InitializeAs(R->ResponseType);
		if (FRammsRtpsCdr::Decode(R->MessageType, Request.GetMutableMemory(), Bytes) && Binding->Answer(Request, Response)
			&& FRammsRtpsCdr::Encode(R->ResponseType, Response.GetMemory(), R->CdrVersion, Reply))
		{
			Endpoints->Respond(Responder, Reply);
			++Answered;
			return;
		}
	}
	Endpoints->Discard(Responder); // unanswered: the caller times out
}
