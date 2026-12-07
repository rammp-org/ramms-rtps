// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsInterfaceComponent.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "RammsRtpsComponentUtils.h"
#include "RammsRtpsNative.h"
#include "RammsRtpsWorldSubsystem.h"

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
	// The world's, kept across this robot's possessions (a new interface each time); this interface's own without one.
	UWorld* World = GetWorld();
	if (URammsRtpsWorldSubsystem* Worlds = World ? World->GetSubsystem<URammsRtpsWorldSubsystem>() : nullptr)
	{
		return Worlds->GetOdomOrigin(Body);
	}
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
	++PlayGeneration;
	Status.Reset();
	Running.Reset();
	Bindings.Reset();
	OdomOrigins.Reset();
	bPlaying = false;
	if (!RammsRtps::EndpointsOf(this))
	{
		return; // RTPS off
	}
	// A binding's Bind (or Resumed) may end this component's play (destroy its robot): then stop, as EndPlay has
	// already cleaned up what was made.
	const uint32					  Generation = PlayGeneration;
	const URammsRtpsInterfaceProfile* Used = Profile ? Profile.Get() : URammsRtpsInterfaceProfile::GetBuiltInBaseProfile();
	// A copy: a Bind may edit the profile's endpoints (they are BlueprintReadWrite), which must not move the ones being
	// started.
	const TArray<FRammsRtpsProfileEndpoint> Specs = Used->Endpoints;
	for (const FRammsRtpsProfileEndpoint& Spec : Specs)
	{
		if (Spec.bEnabled)
		{
			Start(Spec);
			if (Generation != PlayGeneration)
			{
				return;
			}
		}
	}
	UpdatePlaying();
	if (Generation != PlayGeneration)
	{
		return;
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
	R.Band = Spec.Band;
	R.Period = Spec.RateHz > 0.0f ? 1.0 / Spec.RateHz : 0.0;
	R.TypeName = Spec.TypeName.TrimStartAndEnd();
	if (Spec.Kind == ERammsRtpsEndpointKind::ServiceServer)
	{
		// A registered request type brings its service name, type name and response type.
		FString		   KnownService;
		FString		   KnownType;
		UScriptStruct* KnownResponse = nullptr;
		FRammsRtpsServiceTypes::Find(Spec.MessageType, KnownService, KnownType, KnownResponse);
		R.Topic = ApplyNamespace(Spec.Topic.TrimStartAndEnd().IsEmpty() ? KnownService : Spec.Topic.TrimStartAndEnd());
		R.TypeName = R.TypeName.IsEmpty() ? KnownType : R.TypeName;
		R.ResponseType = Spec.ResponseType ? Spec.ResponseType.Get() : KnownResponse;
		if (R.Topic.IsEmpty() || R.TypeName.IsEmpty() || !R.ResponseType)
		{
			Off(TEXT("a service needs its name, type name and response type (or a registered request type)"));
			return;
		}
		if (!FRammsRtpsCdr::CanEncode(R.ResponseType, &Error))
		{
			Off(FString::Printf(TEXT("its response: %s"), *Error));
			return;
		}
	}
	else
	{
		R.Topic = RammsRtps::DdsTopic(ApplyNamespace(Spec.Topic.TrimStartAndEnd().IsEmpty() ? FRammsRtpsMessageTypes::GetDefaultTopic(Spec.MessageType) : Spec.Topic));
		R.TypeName = RammsRtps::ResolveTypeName(R.TypeName, Spec.MessageType, R.Topic);
		if (R.Topic.IsEmpty() || R.TypeName.IsEmpty())
		{
			Off(TEXT("no topic or type name (and the message type has no registered ones)"));
			return;
		}
	}

	// The binding, copied for this robot: its state is the robot's own.
	URammsRtpsBinding* Binding = DuplicateObject<URammsRtpsBinding>(Spec.Binding, this);
	Binding->MessageType = Spec.MessageType;
	Binding->ResponseType = R.ResponseType;
	FString		 Why;
	const uint32 Generation = PlayGeneration;
	const bool	 bBound = Binding->Bind(GetOwner(), Why);
	if (Generation != PlayGeneration)
	{
		if (bBound)
		{
			Binding->Unbind(); // Bind ended this component's play: undo it, and nothing more is made
		}
		return;
	}
	if (!bBound)
	{
		Off(Why.IsEmpty() ? FString(TEXT("the binding did not bind")) : Why);
		return;
	}
	// The endpoint did not start after all: the binding undoes its Bind and is let go.
	auto Abandon = [&Off, Binding](const FString& Reason) {
		Off(Reason);
		Binding->Unbind();
	};

	const FRammsRtpsQos							 Qos = RammsRtps::Qos(Spec.Reliability, Spec.Band);
	const int32									 Index = Running.Num();
	TWeakObjectPtr<URammsRtpsInterfaceComponent> Weak(this);
	switch (Spec.Kind)
	{
		case ERammsRtpsEndpointKind::Publish:
			if (!Endpoints->AddWriter(R.Topic, R.TypeName, Qos, Error))
			{
				Abandon(Error);
				return;
			}
			R.StatusIndex = Status.Add(FString::Printf(TEXT("%s: publishing %s at %s (%s)"), *R.Topic, *Spec.MessageType->GetName(),
				Spec.RateHz > 0.0f ? *FString::Printf(TEXT("%g Hz"), Spec.RateHz) : TEXT("every frame"), *Binding->GetClass()->GetName()));
			break;
		case ERammsRtpsEndpointKind::Subscribe:
		{
			auto OnBytes = [Weak, Index](TConstArrayView<uint8> Bytes) {
				if (URammsRtpsInterfaceComponent* Self = Weak.Get())
				{
					Self->OnSample(Index, Bytes);
				}
			};
			R.SubscriptionId = Endpoints->Subscribe(R.Topic, R.TypeName, Qos, Spec.Delivery, 16, MoveTemp(OnBytes), Error);
			if (R.SubscriptionId == 0)
			{
				Abandon(Error);
				return;
			}
			R.StatusIndex = Status.Add(FString::Printf(TEXT("%s: subscribed (%s, %s)"), *R.Topic, *Spec.MessageType->GetName(), *Binding->GetClass()->GetName()));
			break;
		}
		case ERammsRtpsEndpointKind::ServiceServer:
			// Served while this robot plays the robot (UpdatePlaying), so a robot not played leaves the service to the
			// one that is.
			R.StatusIndex = Status.Add(FString::Printf(TEXT("%s: serves (%s -> %s, %s) while this robot plays the robot"), *R.Topic, *Spec.MessageType->GetName(),
				*R.ResponseType->GetName(), *Binding->GetClass()->GetName()));
			break;
	}
	// Kept only with an endpoint that started: a binding whose endpoint is off gets no events (Resumed included).
	R.BindingIndex = Bindings.Add(Binding);
	Running.Add(R);
}

URammsRtpsBinding* URammsRtpsInterfaceComponent::BindingOf(const FRunning& R) const
{
	return Bindings.IsValidIndex(R.BindingIndex) ? Bindings[R.BindingIndex].Get() : nullptr;
}

void URammsRtpsInterfaceComponent::UpdatePlaying()
{
	const bool bNow = IsPlayingRobot();
	if (bNow == bPlaying)
	{
		if (bNow)
		{
			RetryServers();
		}
		return;
	}
	bPlaying = bNow;
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	if (!bNow)
	{
		for (FRunning& R : Running)
		{
			if (R.ServerId != 0)
			{
				if (Endpoints)
				{
					Endpoints->RemoveServiceServer(R.ServerId);
				}
				R.ServerId = 0;
				Status[R.StatusIndex] = FString::Printf(TEXT("%s: not serving: this robot does not play the robot now"), *R.Topic);
			}
		}
		// Then each binding stops driving the robot (a latched command must not keep it moving).
		const uint32 Generation = PlayGeneration;
		for (int32 Index = 0; Index < Bindings.Num(); ++Index)
		{
			if (URammsRtpsBinding* Binding = Bindings[Index].Get())
			{
				Binding->Paused();
				if (Generation != PlayGeneration)
				{
					return; // the event ended this component's play
				}
			}
		}
		return;
	}
	const uint32 Generation = PlayGeneration;
	for (int32 Index = 0; Index < Running.Num(); ++Index)
	{
		if (Running[Index].Kind == ERammsRtpsEndpointKind::ServiceServer)
		{
			BindServer(Index);
		}
	}
	for (int32 Index = 0; Index < Bindings.Num(); ++Index)
	{
		if (URammsRtpsBinding* Binding = Bindings[Index].Get())
		{
			Binding->Resumed();
			if (Generation != PlayGeneration)
			{
				return; // the event ended this component's play
			}
			if (!IsPlayingRobot())
			{
				UpdatePlaying(); // the event possessed another robot: let go of the services, and stop
				return;
			}
		}
	}
}

void URammsRtpsInterfaceComponent::RetryServers()
{
	// A service another robot still held when this one became the robot (its interface had not yet ticked, so not yet
	// let go): taken as soon as it is free, whichever order the robots' interfaces update in.
	const double Now = FPlatformTime::Seconds();
	if (Now < NextServerRetry)
	{
		return;
	}
	NextServerRetry = Now + 0.25;
	for (int32 Index = 0; Index < Running.Num(); ++Index)
	{
		if (Running[Index].Kind == ERammsRtpsEndpointKind::ServiceServer && Running[Index].ServerId == 0)
		{
			BindServer(Index);
		}
	}
}

void URammsRtpsInterfaceComponent::BindServer(int32 RunningIndex)
{
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	FRunning&			 R = Running[RunningIndex];
	if (!Endpoints || R.ServerId != 0)
	{
		return;
	}
	TWeakObjectPtr<URammsRtpsInterfaceComponent> Weak(this);
	auto										 OnBytes = [Weak, RunningIndex](TConstArrayView<uint8> Bytes, FRammsRtpsResponder Responder) {
		if (URammsRtpsInterfaceComponent* Self = Weak.Get())
		{
			Self->OnRequest(RunningIndex, Bytes, Responder);
		}
	};
	FString Error;
	R.ServerId = Endpoints->AddServiceServer(R.Topic, R.TypeName, R.Band, MoveTemp(OnBytes), Error);
	const URammsRtpsBinding* Binding = BindingOf(R);
	Status[R.StatusIndex] = R.ServerId != 0
		? FString::Printf(TEXT("%s: serving (%s -> %s, %s)"), *R.Topic, *R.MessageType->GetName(), *R.ResponseType->GetName(), Binding ? *Binding->GetClass()->GetName() : TEXT("?"))
		: FString::Printf(TEXT("%s: off: %s"), *R.Topic, *Error);
}

void URammsRtpsInterfaceComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	++PlayGeneration;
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
	// The endpoints are gone first (nothing more arrives); then the bindings stop driving the robot and undo their Bind.
	const TArray<TObjectPtr<URammsRtpsBinding>> Ending = Bindings;
	const bool									bWasPlaying = bPlaying;
	Running.Reset();
	Bindings.Reset();
	bPlaying = false;
	for (URammsRtpsBinding* Binding : Ending)
	{
		if (Binding)
		{
			if (bWasPlaying)
			{
				Binding->Paused();
			}
			Binding->Unbind();
		}
	}
	Super::EndPlay(EndPlayReason);
}

bool URammsRtpsInterfaceComponent::CheckType(FRunning& R, const FInstancedStruct& Message, const UScriptStruct* Expected, const TCHAR* What)
{
	const UScriptStruct* Got = Message.GetScriptStruct();
	if (Got && Expected && Message.GetMemory() && (Got == Expected || Got->IsChildOf(Expected)))
	{
		return true;
	}
	if (!R.bWarnedType)
	{
		R.bWarnedType = true;
		UE_LOG(LogRammsRtps, Warning, TEXT("%s: %s on %s: the binding left a %s, not a %s: not sent"), *GetNameSafe(GetOwner()), What, *R.Topic,
			Got ? *Got->GetName() : TEXT("(nothing)"), Expected ? *Expected->GetName() : TEXT("?"));
	}
	return false;
}

void URammsRtpsInterfaceComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const uint32 Generation = PlayGeneration;
	UpdatePlaying();
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	if (Generation != PlayGeneration || !Endpoints || !bPlaying)
	{
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	// By index, and checked after each event: a binding's Fill may end this component's play (destroy its robot).
	for (int32 Index = 0; Index < Running.Num(); ++Index)
	{
		FRunning& Due = Running[Index];
		if (Due.Kind != ERammsRtpsEndpointKind::Publish || Now < Due.NextTime)
		{
			continue;
		}
		Due.NextTime = RammsRtps::NextSlot(Due.NextTime, Due.Period, Now);
		URammsRtpsBinding* Binding = BindingOf(Due);
		if (!Binding)
		{
			continue;
		}
		UScriptStruct*	 MessageType = Due.MessageType;
		FInstancedStruct Message;
		Message.InitializeAs(MessageType);
		const bool bFilled = Binding->Fill(Message);
		if (Generation != PlayGeneration)
		{
			return;
		}
		if (!IsPlayingRobot())
		{
			UpdatePlaying(); // Fill possessed another robot: this one stops publishing now
			return;
		}
		FRunning& R = Running[Index]; // the array is the same (same play), but found again after the event
		if (!bFilled || !CheckType(R, Message, MessageType, TEXT("Fill")))
		{
			continue;
		}
		TArray<uint8> Bytes;
		FString		  Error;
		if (FRammsRtpsCdr::Encode(MessageType, Message.GetMemory(), R.CdrVersion, Bytes, &Error) && Endpoints->Publish(R.Topic, Bytes))
		{
			++Published;
		}
	}
}

void URammsRtpsInterfaceComponent::OnSample(int32 RunningIndex, TConstArrayView<uint8> Bytes)
{
	const uint32 Generation = PlayGeneration;
	UpdatePlaying(); // a robot just possessed resumes its bindings before it acts on a sample
	if (Generation != PlayGeneration || !bPlaying || !Running.IsValidIndex(RunningIndex))
	{
		return; // not the robot that plays the robot now: it does not act on commands
	}
	const FRunning&	   R = Running[RunningIndex];
	URammsRtpsBinding* Binding = BindingOf(R);
	FInstancedStruct   Message;
	Message.InitializeAs(R.MessageType);
	if (Binding && FRammsRtpsCdr::Decode(R.MessageType, Message.GetMutableMemory(), Bytes))
	{
		++Received;
		Binding->Consume(Message); // last: R is not touched after it
	}
}

void URammsRtpsInterfaceComponent::OnRequest(int32 RunningIndex, TConstArrayView<uint8> Bytes, FRammsRtpsResponder Responder)
{
	FRammsRtpsEndpoints* Endpoints = RammsRtps::EndpointsOf(this);
	if (!Endpoints)
	{
		return;
	}
	const uint32 Before = PlayGeneration;
	UpdatePlaying();
	if (Before == PlayGeneration && bPlaying && Running.IsValidIndex(RunningIndex))
	{
		// Copied: Answer may end this component's play (destroy its robot), and Running with it.
		const FRunning	   R = Running[RunningIndex];
		URammsRtpsBinding* Binding = BindingOf(R);
		const uint32	   Generation = PlayGeneration;
		FInstancedStruct   Request;
		FInstancedStruct   Response;
		TArray<uint8>	   Reply;
		Request.InitializeAs(R.MessageType);
		Response.InitializeAs(R.ResponseType);
		if (Binding && FRammsRtpsCdr::Decode(R.MessageType, Request.GetMutableMemory(), Bytes))
		{
			const bool bAnswered = Binding->Answer(Request, Response);
			if (Generation != PlayGeneration)
			{
				Endpoints->Discard(Responder); // its server went with its play; the responder already did, too
				return;
			}
			if (!IsPlayingRobot())
			{
				// Answer possessed another robot: this one neither replies nor keeps the service.
				Endpoints->Discard(Responder);
				UpdatePlaying();
				return;
			}
			if (bAnswered && CheckType(Running[RunningIndex], Response, R.ResponseType, TEXT("Answer"))
				&& FRammsRtpsCdr::Encode(R.ResponseType, Response.GetMemory(), R.CdrVersion, Reply))
			{
				Endpoints->Respond(Responder, Reply);
				++Answered;
				return;
			}
		}
	}
	Endpoints->Discard(Responder); // unanswered: the caller times out
}
