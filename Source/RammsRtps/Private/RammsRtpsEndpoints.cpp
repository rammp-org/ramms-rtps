// Copyright (c) 2026 RAMMP. MIT License.

#include "RammsRtpsEndpoints.h"

#include "Containers/Queue.h"
#include "RammsRtpsNative.h"

#include <atomic>

#if RAMMS_RTPS_WITH_NATIVE

namespace
{
	ramms_rtps::EndpointOptions ToOptions(const FRammsRtpsQos& Qos)
	{
		ramms_rtps::EndpointOptions Options;
		Options.reliability = Qos.Reliability == ERammsRtpsReliability::Reliable ? ramms_rtps::Reliability::Reliable : ramms_rtps::Reliability::BestEffort;
		Options.band = static_cast<ramms_rtps::Band>(static_cast<uint8>(Qos.Band));
		return Options;
	}

	/** What espp's threads hand to the game thread. */
	struct FInbound
	{
		enum class EKind : uint8
		{
			Sample,
			Request,
			Reply,
			Abandon,
		};
		EKind									 Kind = EKind::Sample;
		int32									 Key = 0; // reader or server
		int64									 CallId = 0;
		double									 ReceivedAt = 0.0; // FPlatformTime::Seconds, for replies
		int32									 Binding = 0;	   // requests: the server's binding when it arrived
		TArray<uint8>							 Bytes;
		TSharedPtr<ramms_rtps::ServiceResponder> Responder;
	};

	/**
	 * The name a service's DDS topics carry: espp drops one leading '/' from the name it is given (strip_leading_slash),
	 * so this is the trimmed name less one leading '/'. It keys servers and clients; espp itself is given the trimmed
	 * name, never this one, so the slash is dropped once ("/a" and "a" are one service, rq/aRequest; "//a" is another).
	 */
	FString CanonicalServiceName(const FString& Service)
	{
		FString Name = Service.TrimStartAndEnd();
		if (Name.StartsWith(TEXT("/")))
		{
			Name.RightChopInline(1);
		}
		return Name;
	}

	/** Responder ids, unique across the process (every play): see Drain. */
	std::atomic<int64> GNextResponderId{ 1 };

	/** Subscription and server-binding ids, unique across the process too: an id kept from a participant that has since
	 *  stopped (a component's, or a responder's server) never names an endpoint of the next one. */
	std::atomic<int32> GNextKey{ 1 };
	int32			   NextKey()
	{
		return GNextKey.fetch_add(1, std::memory_order_relaxed);
	}

	/** Shared with the callbacks, which may outlive the endpoints (espp stops after them): closing it drops what still comes. */
	struct FInbox
	{
		// Samples waiting for the next drain, at most: a flood between two frames is cut here, not in memory.
		static constexpr int32 MaxPending = 20000;
		// Requests, on their own budget: a flood of samples cannot crowd out a call to a service the sim serves.
		static constexpr int32 MaxPendingRequests = 4096;

		TQueue<FInbound, EQueueMode::Mpsc> Queue;
		TQueue<FInbound, EQueueMode::Mpsc> Requests;
		// Replies and abandoned calls: a queue of their own, never cut (at most one each per call sent), and drained
		// before the samples, so a flood of samples cannot cost a call its reply.
		TQueue<FInbound, EQueueMode::Mpsc> Completions;
		std::atomic<int32>				   Pending{ 0 };
		std::atomic<int32>				   PendingRequests{ 0 };
		std::atomic<int32>				   Overflowed{ 0 };
		std::atomic<int32>				   OverflowedRequests{ 0 };
		std::atomic<bool>				   bOpen{ true };

		void Push(FInbound&& Item)
		{
			if (!bOpen.load(std::memory_order_acquire))
			{
				return;
			}
			if (Item.Kind == FInbound::EKind::Reply || Item.Kind == FInbound::EKind::Abandon)
			{
				Completions.Enqueue(MoveTemp(Item));
				return;
			}
			const bool			bRequest = Item.Kind == FInbound::EKind::Request;
			std::atomic<int32>& Count = bRequest ? PendingRequests : Pending;
			const int32			Limit = bRequest ? MaxPendingRequests : MaxPending;
			if (Count.fetch_add(1, std::memory_order_relaxed) >= Limit)
			{
				Count.fetch_sub(1, std::memory_order_relaxed);
				(bRequest ? OverflowedRequests : Overflowed).fetch_add(1, std::memory_order_relaxed);
				return;
			}
			(bRequest ? Requests : Queue).Enqueue(MoveTemp(Item));
		}
	};
} // namespace

struct FRammsRtpsEndpoints::FImpl
{
	explicit FImpl(ramms_rtps::Participant& InParticipant)
		: Participant(InParticipant)
		, Inbox(MakeShared<FInbox, ESPMode::ThreadSafe>())
	{
	}

	ramms_rtps::Participant&				Participant;
	TSharedRef<FInbox, ESPMode::ThreadSafe> Inbox;
	bool									bClosed = false; // Close(): Drain hands out nothing more

	/** Writers by topic: their type and QoS, and whether the typed C++ path (ClaimTypedWriter) owns them. */
	struct FWriter
	{
		FString		  TypeName;
		FRammsRtpsQos Qos;
		bool		  bTyped = false;
	};
	TMap<FString, FWriter> Writers;

	struct FSubscription
	{
		FString			   Topic;
		ERammsRtpsDelivery Delivery = ERammsRtpsDelivery::EverySample;
		int32			   MaxPerFrame = 16;
		FSampleHandler	   Handler;
		int32			   Dropped = 0;
	};
	struct FReader
	{
		FString		  TypeName;
		FRammsRtpsQos Qos;
		int32		  Key = 0;
		// The engine keeps a reader until the participant stops: with no subscriber left its samples are not queued at all, so a
		// topic nobody listens to uses none of the inbox.
		TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> Wanted = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(true);
	};
	TMap<FString, FReader>	   Readers;
	TMap<int32, FString>	   ReaderTopics; // key -> topic
	TMap<int32, FSubscription> Subscriptions;

	/** The engine keeps a server until the participant stops (it has no removal): a component's server is a binding to it, which
	 *  ends with the component's play, and a later component (after level travel) binds to it again. */
	struct FServer
	{
		FString			Service;
		FString			TypeName;
		ERammsRtpsBand	Band = ERammsRtpsBand::Normal;
		FRequestHandler Handler;	 // empty: unbound, its requests go unanswered
		int32			Binding = 0; // the id AddServiceServer returned for the current binding, 0 when unbound
		// Binding, for the native callback to stamp each request with as it arrives: a request is answered only by the
		// binding it arrived under, never by one that replaced it before the drain.
		TSharedRef<std::atomic<int32>, ESPMode::ThreadSafe> LiveBinding = MakeShared<std::atomic<int32>, ESPMode::ThreadSafe>(0);

		void SetBinding(int32 Id)
		{
			Binding = Id;
			LiveBinding->store(Id, std::memory_order_release);
		}
	};
	TMap<int32, FServer> Servers;	 // by key (what its native callback reports)
	TMap<FString, int32> ServerKeys; // service -> key
	struct FHeldResponder
	{
		TSharedPtr<ramms_rtps::ServiceResponder> Native;
		int32									 Binding = 0;
	};
	TMap<int64, FHeldResponder> Responders;

	// By service, type and timeout: espp expires a client's requests after the client's own timeout, so each call
	// timeout gets its client.
	TMap<FString, std::shared_ptr<ramms_rtps::ServiceClient>> Clients;
	struct FCall
	{
		std::shared_ptr<ramms_rtps::ServiceClient> Client;
		FString									   Service;
		TArray<uint8>							   Request;
		double									   Deadline = 0.0; // FPlatformTime::Seconds, from Call()
		double									   TimeoutSeconds = 5.0;
		bool									   bSent = false;
		FCallDone								   Done;
	};
	TMap<int64, FCall> Calls;
	int64			   NextCall = 1;

	void Finish(int64 CallId, bool bOk, TConstArrayView<uint8> Reply, const FString& Error)
	{
		FCall Call;
		if (!Calls.RemoveAndCopyValue(CallId, Call))
		{
			return; // already finished (timed out, then answered)
		}
		if (Call.Done)
		{
			Call.Done(bOk, Reply, Error);
		}
	}
};

FRammsRtpsEndpoints::FRammsRtpsEndpoints(ramms_rtps::Participant& InParticipant)
	: Impl(MakeUnique<FImpl>(InParticipant))
{
}

FRammsRtpsEndpoints::~FRammsRtpsEndpoints()
{
	Impl->Inbox->bOpen.store(false, std::memory_order_release);
	// Calls still pending end with play: tell their owners.
	TArray<int64> Pending;
	Impl->Calls.GetKeys(Pending);
	for (const int64 Id : Pending)
	{
		Impl->Finish(Id, false, {}, TEXT("RTPS stopped"));
	}
}

void FRammsRtpsEndpoints::Close()
{
	Impl->bClosed = true;
	Impl->Inbox->bOpen.store(false, std::memory_order_release);
}

bool FRammsRtpsEndpoints::AddWriter(const FString& Topic, const FString& TypeName, const FRammsRtpsQos& Qos, FString& Error)
{
	if (const FImpl::FWriter* Existing = Impl->Writers.Find(Topic))
	{
		if (Existing->bTyped)
		{
			Error = FString::Printf(TEXT("%s is claimed by the typed C++ path (URammsRtpsSubsystem::ClaimWriter)"), *Topic);
			return false;
		}
		if (Existing->TypeName != TypeName)
		{
			Error = FString::Printf(TEXT("%s already has a writer of type %s"), *Topic, *Existing->TypeName);
			return false;
		}
		if (!(Existing->Qos == Qos))
		{
			Error = FString::Printf(TEXT("%s already has a writer with other QoS (%s, band %s): its publishers must agree"), *Topic,
				*UEnum::GetValueAsString(Existing->Qos.Reliability), *UEnum::GetValueAsString(Existing->Qos.Band));
			return false;
		}
		return true;
	}
	if (!Impl->Participant.add_writer(TCHAR_TO_UTF8(*Topic), TCHAR_TO_UTF8(*TypeName), ToOptions(Qos)))
	{
		Error = FString::Printf(TEXT("the participant refused a writer for %s (%s): see the log"), *Topic, *TypeName);
		return false;
	}
	Impl->Writers.Add(Topic, { TypeName, Qos, false });
	return true;
}

bool FRammsRtpsEndpoints::Publish(const FString& Topic, TConstArrayView<uint8> Bytes)
{
	return Impl->Participant.publish(std::string(TCHAR_TO_UTF8(*Topic)), Bytes.GetData(), static_cast<std::size_t>(Bytes.Num()));
}

ERammsRtpsWriterClaim FRammsRtpsEndpoints::ClaimTypedWriter(const FString& Topic, const FString& TypeName, FString& Error)
{
	if (const FImpl::FWriter* Existing = Impl->Writers.Find(Topic))
	{
		if (!Existing->bTyped)
		{
			Error = FString::Printf(TEXT("%s already has a publisher component (%s)"), *Topic, *Existing->TypeName);
			return ERammsRtpsWriterClaim::Conflict;
		}
		if (Existing->TypeName != TypeName)
		{
			Error = FString::Printf(TEXT("%s already has a writer of type %s"), *Topic, *Existing->TypeName);
			return ERammsRtpsWriterClaim::Conflict;
		}
		return ERammsRtpsWriterClaim::Shared;
	}
	Impl->Writers.Add(Topic, { TypeName, FRammsRtpsQos(), true });
	return ERammsRtpsWriterClaim::New;
}

void FRammsRtpsEndpoints::ReleaseTypedWriter(const FString& Topic)
{
	if (const FImpl::FWriter* Existing = Impl->Writers.Find(Topic); Existing && Existing->bTyped)
	{
		Impl->Writers.Remove(Topic);
	}
}

int32 FRammsRtpsEndpoints::MatchedReaders(const FString& Topic) const
{
	return static_cast<int32>(Impl->Participant.matched_readers(TCHAR_TO_UTF8(*Topic)));
}

int32 FRammsRtpsEndpoints::Subscribe(const FString& Topic, const FString& TypeName, const FRammsRtpsQos& Qos, ERammsRtpsDelivery Delivery, int32 MaxPerFrame, FSampleHandler Handler,
	FString& Error)
{
	FImpl::FReader* Reader = Impl->Readers.Find(Topic);
	if (Reader && Reader->TypeName != TypeName)
	{
		Error = FString::Printf(TEXT("%s is already read as %s"), *Topic, *Reader->TypeName);
		return 0;
	}
	if (Reader && !(Reader->Qos == Qos))
	{
		Error = FString::Printf(TEXT("%s is already read with other QoS (%s, band %s): its subscribers must agree"), *Topic,
			*UEnum::GetValueAsString(Reader->Qos.Reliability), *UEnum::GetValueAsString(Reader->Qos.Band));
		return 0;
	}
	if (!Reader)
	{
		const int32 Key = NextKey();
		// The callback keeps the inbox alive: espp may still call it while the participant stops, after the endpoints are gone.
		TSharedRef<FInbox, ESPMode::ThreadSafe>			   Inbox = Impl->Inbox;
		TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> Wanted = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(true);
		auto											   OnSample = [Inbox, Key, Wanted](const uint8_t* Data, std::size_t Size) {
			  if (!Wanted->load(std::memory_order_acquire))
			  {
				  return; // nobody subscribes now
			  }
			  FInbound Item;
			  Item.Kind = FInbound::EKind::Sample;
			  Item.Key = Key;
			  Item.Bytes.Append(Data, static_cast<int32>(Size));
			  Inbox->Push(MoveTemp(Item));
		};
		if (!Impl->Participant.add_reader(TCHAR_TO_UTF8(*Topic), TCHAR_TO_UTF8(*TypeName), std::move(OnSample), ToOptions(Qos)))
		{
			Error = FString::Printf(TEXT("the participant refused a reader for %s (%s): see the log"), *Topic, *TypeName);
			return 0;
		}
		Reader = &Impl->Readers.Add(Topic, { TypeName, Qos, Key, Wanted });
		Impl->ReaderTopics.Add(Key, Topic);
	}
	Reader->Wanted->store(true, std::memory_order_release);
	const int32			  Id = NextKey();
	FImpl::FSubscription& Sub = Impl->Subscriptions.Add(Id);
	Sub.Topic = Topic;
	Sub.Delivery = Delivery;
	Sub.MaxPerFrame = FMath::Max(1, MaxPerFrame);
	Sub.Handler = MoveTemp(Handler);
	return Id;
}

void FRammsRtpsEndpoints::Unsubscribe(int32 Id)
{
	FImpl::FSubscription Gone;
	if (!Impl->Subscriptions.RemoveAndCopyValue(Id, Gone))
	{
		return;
	}
	for (const TPair<int32, FImpl::FSubscription>& Sub : Impl->Subscriptions)
	{
		if (Sub.Value.Topic == Gone.Topic)
		{
			return; // still listened to
		}
	}
	if (FImpl::FReader* Reader = Impl->Readers.Find(Gone.Topic))
	{
		Reader->Wanted->store(false, std::memory_order_release);
	}
}

int32 FRammsRtpsEndpoints::MatchedWriters(const FString& Topic) const
{
	return static_cast<int32>(Impl->Participant.matched_writers(TCHAR_TO_UTF8(*Topic)));
}

int32 FRammsRtpsEndpoints::Dropped(int32 Id) const
{
	const FImpl::FSubscription* Sub = Impl->Subscriptions.Find(Id);
	return Sub ? Sub->Dropped : 0;
}

int32 FRammsRtpsEndpoints::AddServiceServer(const FString& ServiceAsGiven, const FString& TypeName, ERammsRtpsBand Band, FRequestHandler Handler, FString& Error)
{
	// Keyed by the name its topics carry ("/a" and "a" are both rq/aRequest): the same service is never served twice,
	// nor its clients kept apart.
	const FString Service = CanonicalServiceName(ServiceAsGiven);
	if (const int32* Existing = Impl->ServerKeys.Find(Service))
	{
		FImpl::FServer& Server = Impl->Servers.FindChecked(*Existing);
		if (Server.Handler)
		{
			Error = FString::Printf(TEXT("%s already has a server in this participant"), *Service);
			return 0;
		}
		if (Server.TypeName != TypeName || Server.Band != Band)
		{
			Error = FString::Printf(TEXT("%s was served as %s (band %d) earlier, and the participant keeps that server until it stops"),
				*Service, *Server.TypeName, static_cast<int32>(Server.Band));
			return 0;
		}
		// Unbound (its component's play ended, a level left): bind it again.
		Server.Handler = MoveTemp(Handler);
		Server.SetBinding(NextKey());
		return Server.Binding;
	}
	const int32											Key = NextKey();
	TSharedRef<FInbox, ESPMode::ThreadSafe>				Inbox = Impl->Inbox;
	TSharedRef<std::atomic<int32>, ESPMode::ThreadSafe> LiveBinding = MakeShared<std::atomic<int32>, ESPMode::ThreadSafe>(0);
	auto												OnRequest = [Inbox, Key, LiveBinding](const uint8_t* Data, std::size_t Size, ramms_rtps::ServiceResponder Responder) {
		   FInbound Item;
		   Item.Kind = FInbound::EKind::Request;
		   Item.Key = Key;
		   Item.Binding = LiveBinding->load(std::memory_order_acquire);
		   Item.Bytes.Append(Data, static_cast<int32>(Size));
		   Item.Responder = MakeShared<ramms_rtps::ServiceResponder>(std::move(Responder));
		   Inbox->Push(MoveTemp(Item));
	};
	ramms_rtps::ServiceOptions Options;
	Options.band = static_cast<ramms_rtps::Band>(static_cast<uint8>(Band));
	if (!Impl->Participant.add_service_server(TCHAR_TO_UTF8(*ServiceAsGiven.TrimStartAndEnd()), TCHAR_TO_UTF8(*TypeName), std::move(OnRequest), Options))
	{
		Error = FString::Printf(TEXT("the participant refused a server for %s (%s): see the log"), *Service, *TypeName);
		return 0;
	}
	FImpl::FServer& Server = Impl->Servers.Add(Key);
	Server.Service = Service;
	Server.TypeName = TypeName;
	Server.Band = Band;
	Server.Handler = MoveTemp(Handler);
	Server.LiveBinding = LiveBinding;
	Server.SetBinding(Key);
	Impl->ServerKeys.Add(Service, Key);
	return Key;
}

void FRammsRtpsEndpoints::RemoveServiceServer(int32 Id)
{
	if (Id == 0)
	{
		return;
	}
	for (TPair<int32, FImpl::FServer>& Server : Impl->Servers)
	{
		if (Server.Value.Binding == Id)
		{
			// The engine's server stays until the participant stops: its requests go unanswered until something binds it again.
			Server.Value.Handler = nullptr;
			Server.Value.SetBinding(0);
		}
	}
	// Requests the binding held and did not answer: nobody can answer them now.
	for (auto It = Impl->Responders.CreateIterator(); It; ++It)
	{
		if (It.Value().Binding == Id)
		{
			It.RemoveCurrent();
		}
	}
}

bool FRammsRtpsEndpoints::Respond(const FRammsRtpsResponder& Responder, TConstArrayView<uint8> Reply)
{
	// Only for the server the request came to (a responder names it): another's would neither answer nor consume it.
	const FImpl::FHeldResponder* Found = Impl->Responders.Find(Responder.Id);
	if (!Found || Found->Binding != Responder.Server || !Found->Native.IsValid())
	{
		return false;
	}
	const FImpl::FHeldResponder Held = *Found;
	Impl->Responders.Remove(Responder.Id);
	Held.Native->reply(Reply.GetData(), static_cast<std::size_t>(Reply.Num()));
	return true;
}

void FRammsRtpsEndpoints::Discard(const FRammsRtpsResponder& Responder)
{
	const FImpl::FHeldResponder* Found = Impl->Responders.Find(Responder.Id);
	if (Found && Found->Binding == Responder.Server)
	{
		Impl->Responders.Remove(Responder.Id);
	}
}

int64 FRammsRtpsEndpoints::Call(const FString& ServiceAsGiven, const FString& TypeName, TArray<uint8> Request, double TimeoutSeconds, FCallDone Done)
{
	const FString Service = CanonicalServiceName(ServiceAsGiven);
	// The call's own timeout (0.1 s to an hour) is its deadline, enforced here. The native client's, which only has
	// to outlast it, is the next of a few steps up: one client per step, not per timeout, so varied timeouts neither
	// pile up clients nor pay a fresh discovery each.
	const double	 Timeout = FMath::Clamp(TimeoutSeconds, 0.1, 3600.0);
	constexpr double Steps[] = { 1.0, 2.0, 5.0, 10.0, 30.0, 60.0, 300.0, 3600.0 };
	double			 ClientTimeout = Steps[UE_ARRAY_COUNT(Steps) - 1];
	for (const double Step : Steps)
	{
		if (Timeout <= Step)
		{
			ClientTimeout = Step;
			break;
		}
	}
	const uint32								TimeoutMs = static_cast<uint32>(ClientTimeout * 1000.0);
	const FString								ClientKey = FString::Printf(TEXT("%s|%s|%u"), *Service, *TypeName, TimeoutMs);
	std::shared_ptr<ramms_rtps::ServiceClient>* Client = Impl->Clients.Find(ClientKey);
	if (!Client)
	{
		ramms_rtps::ServiceOptions Options;
		Options.request_timeout_ms = TimeoutMs;
		auto Created = Impl->Participant.add_service_client(TCHAR_TO_UTF8(*ServiceAsGiven.TrimStartAndEnd()), TCHAR_TO_UTF8(*TypeName), Options);
		if (!Created)
		{
			if (Done)
			{
				Done(false, {}, FString::Printf(TEXT("the participant refused a client for %s (%s): see the log"), *Service, *TypeName));
			}
			return 0;
		}
		Client = &Impl->Clients.Add(ClientKey, std::move(Created));
	}
	const int64	  Id = Impl->NextCall++;
	FImpl::FCall& Call = Impl->Calls.Add(Id);
	Call.Client = *Client;
	Call.Service = Service;
	Call.Request = MoveTemp(Request);
	Call.TimeoutSeconds = Timeout;
	// From now, on the clock Drain and the replies use: time spent before the next drain (a loading stall) counts.
	Call.Deadline = FPlatformTime::Seconds() + Call.TimeoutSeconds;
	Call.Done = MoveTemp(Done);
	return Id;
}

void FRammsRtpsEndpoints::Drain()
{
	FImpl& I = *Impl;
	// Closed (the participant stopped): nothing more is handed out, and after each handler below (it may have stopped it)
	// this returns.
	if (I.bClosed)
	{
		return;
	}
	TSharedRef<FInbox, ESPMode::ThreadSafe> Inbox = I.Inbox;

	// Replies and abandoned calls, all of them: on time is when a reply arrived, not when the game thread got to it, so
	// one after the deadline fails its call, and one before it succeeds even after a stall.
	auto DrainCompletions = [&I, &Inbox]() {
		FInbound Done;
		while (Inbox->Completions.Dequeue(Done))
		{
			const FImpl::FCall* Call = I.Calls.Find(Done.CallId);
			if (Done.Kind == FInbound::EKind::Abandon)
			{
				I.Finish(Done.CallId, false, {}, TEXT("the request was given up on (no reply in time)"));
			}
			else if (Call && Done.ReceivedAt >= Call->Deadline)
			{
				I.Finish(Done.CallId, false, {}, FString::Printf(TEXT("the reply from %s came after %.1f s"), *Call->Service, Call->TimeoutSeconds));
			}
			else
			{
				I.Finish(Done.CallId, true, Done.Bytes, FString());
			}
			if (I.bClosed)
			{
				return;
			}
		}
	};
	DrainCompletions();
	if (I.bClosed)
	{
		return;
	}

	// Requests, all of them (at most MaxPendingRequests wait, on their own budget).
	FInbound Item;
	while (Inbox->Requests.Dequeue(Item))
	{
		Inbox->PendingRequests.fetch_sub(1, std::memory_order_relaxed);
		// Only the binding it arrived under answers it: one that ended before this drain took its requests with it,
		// and its replacement does not answer them.
		const FImpl::FServer* Server = I.Servers.Find(Item.Key);
		if (Server && Server->Handler && Item.Binding != 0 && Item.Binding == Server->Binding)
		{
			// Unique across every endpoints instance (every play): a responder kept from an earlier play cannot answer
			// this one's request.
			const int64 ResponderId = GNextResponderId.fetch_add(1, std::memory_order_relaxed);
			I.Responders.Add(ResponderId, { Item.Responder, Server->Binding });
			FRammsRtpsResponder Responder;
			Responder.Id = ResponderId;
			Responder.Server = Server->Binding;
			const FRequestHandler Handler = Server->Handler; // the handler may add or remove servers
			Handler(Item.Bytes, Responder);
			if (I.bClosed)
			{
				return;
			}
		}
	}
	if (const int32 Overflowed = Inbox->OverflowedRequests.exchange(0); Overflowed > 0)
	{
		UE_LOG(LogRammsRtps, Warning, TEXT("RTPS: %d service requests dropped: more than %d arrived between two frames"), Overflowed, FInbox::MaxPendingRequests);
	}

	// Samples are grouped per reader, so each subscription sees this frame's in order and its limit applies to them.
	// At most MaxDrainPerCall items a call: a flood cannot hold the game thread, and what is left waits a frame.
	TMap<int32, TArray<TArray<uint8>>> Samples;
	int32							   Drained = 0;
	while (Drained < MaxDrainPerCall && Inbox->Queue.Dequeue(Item))
	{
		++Drained;
		Inbox->Pending.fetch_sub(1, std::memory_order_relaxed);
		Samples.FindOrAdd(Item.Key).Add(MoveTemp(Item.Bytes));
	}
	if (const int32 Overflowed = Inbox->Overflowed.exchange(0); Overflowed > 0)
	{
		UE_LOG(LogRammsRtps, Warning, TEXT("RTPS: %d samples dropped: more than %d arrived between two frames"), Overflowed, FInbox::MaxPending);
	}

	for (TPair<int32, TArray<TArray<uint8>>>& Arrived : Samples)
	{
		const FString* Topic = I.ReaderTopics.Find(Arrived.Key);
		if (!Topic)
		{
			continue;
		}
		TArray<int32> Ids;
		for (const TPair<int32, FImpl::FSubscription>& Sub : I.Subscriptions)
		{
			if (Sub.Value.Topic == *Topic)
			{
				Ids.Add(Sub.Key);
			}
		}
		const TArray<TArray<uint8>>& List = Arrived.Value;
		for (const int32 Id : Ids)
		{
			FImpl::FSubscription* Sub = I.Subscriptions.Find(Id);
			if (!Sub || !Sub->Handler)
			{
				continue;
			}
			const int32 Keep = Sub->Delivery == ERammsRtpsDelivery::LatestOnly ? 1 : Sub->MaxPerFrame;
			const int32 First = FMath::Max(0, List.Num() - Keep);
			Sub->Dropped += First;
			for (int32 Index = First; Index < List.Num(); ++Index)
			{
				// Found again for each sample: a handler may end its component's play and unsubscribe.
				const FImpl::FSubscription* Current = I.Subscriptions.Find(Id);
				if (!Current || !Current->Handler)
				{
					break;
				}
				const FSampleHandler Handler = Current->Handler; // the map may change under the call
				Handler(List[Index]);
				if (I.bClosed)
				{
					return;
				}
			}
		}
	}

	// Calls: send once a server is matched, and only before the deadline (a request sent late could still act at the
	// server after its caller was told it failed); time out the rest. The handlers above may have taken a while, so the
	// clock is read now: replies that came meanwhile are taken first, and each send checks it again.
	const double TimeoutNow = FPlatformTime::Seconds();
	DrainCompletions();
	if (I.bClosed)
	{
		return;
	}
	TArray<int64> CallIds;
	I.Calls.GetKeys(CallIds);
	for (const int64 Id : CallIds)
	{
		FImpl::FCall* Call = I.Calls.Find(Id);
		if (!Call)
		{
			continue;
		}
		const bool bServed = Call->Client && Call->Client->server_count() > 0;
		if (!Call->bSent && bServed && FPlatformTime::Seconds() < Call->Deadline)
		{
			auto OnReply = [Inbox, Id](const uint8_t* Data, std::size_t Size) {
				FInbound Reply;
				Reply.Kind = FInbound::EKind::Reply;
				Reply.CallId = Id;
				Reply.ReceivedAt = FPlatformTime::Seconds();
				Reply.Bytes.Append(Data, static_cast<int32>(Size));
				Inbox->Push(MoveTemp(Reply));
			};
			auto OnAbandon = [Inbox, Id]() {
				FInbound Abandon;
				Abandon.Kind = FInbound::EKind::Abandon;
				Abandon.CallId = Id;
				Inbox->Push(MoveTemp(Abandon));
			};
			if (Call->Client->call_async(Call->Request.GetData(), static_cast<std::size_t>(Call->Request.Num()), std::move(OnReply), std::move(OnAbandon)))
			{
				Call->bSent = true;
			}
		}
		if (TimeoutNow >= Call->Deadline || (!Call->bSent && FPlatformTime::Seconds() >= Call->Deadline))
		{
			const FString Why = Call->bSent ? FString::Printf(TEXT("no reply from %s within %.1f s"), *Call->Service, Call->TimeoutSeconds)
				: bServed					? FString::Printf(TEXT("the request to %s could not be sent within %.1f s"), *Call->Service, Call->TimeoutSeconds)
											: FString::Printf(TEXT("no server for %s within %.1f s"), *Call->Service, Call->TimeoutSeconds);
			I.Finish(Id, false, {}, Why);
			if (I.bClosed)
			{
				return;
			}
		}
	}
}

#else // RAMMS_RTPS_WITH_NATIVE

struct FRammsRtpsEndpoints::FImpl
{
};
FRammsRtpsEndpoints::FRammsRtpsEndpoints(ramms_rtps::Participant&) {}
FRammsRtpsEndpoints::~FRammsRtpsEndpoints() = default;
void FRammsRtpsEndpoints::Close() {}
bool FRammsRtpsEndpoints::AddWriter(const FString&, const FString&, const FRammsRtpsQos&, FString& Error)
{
	Error = TEXT("RTPS is compiled out");
	return false;
}
bool FRammsRtpsEndpoints::Publish(const FString&, TConstArrayView<uint8>)
{
	return false;
}
ERammsRtpsWriterClaim FRammsRtpsEndpoints::ClaimTypedWriter(const FString&, const FString&, FString& Error)
{
	Error = TEXT("RTPS is compiled out");
	return ERammsRtpsWriterClaim::Conflict;
}
void  FRammsRtpsEndpoints::ReleaseTypedWriter(const FString&) {}
int32 FRammsRtpsEndpoints::MatchedReaders(const FString&) const
{
	return 0;
}
int32 FRammsRtpsEndpoints::Subscribe(const FString&, const FString&, const FRammsRtpsQos&, ERammsRtpsDelivery, int32, FSampleHandler, FString& Error)
{
	Error = TEXT("RTPS is compiled out");
	return 0;
}
void  FRammsRtpsEndpoints::Unsubscribe(int32) {}
int32 FRammsRtpsEndpoints::MatchedWriters(const FString&) const
{
	return 0;
}
int32 FRammsRtpsEndpoints::Dropped(int32) const
{
	return 0;
}
int32 FRammsRtpsEndpoints::AddServiceServer(const FString&, const FString&, ERammsRtpsBand, FRequestHandler, FString& Error)
{
	Error = TEXT("RTPS is compiled out");
	return 0;
}
void FRammsRtpsEndpoints::RemoveServiceServer(int32) {}
bool FRammsRtpsEndpoints::Respond(const FRammsRtpsResponder&, TConstArrayView<uint8>)
{
	return false;
}
void  FRammsRtpsEndpoints::Discard(const FRammsRtpsResponder&) {}
int64 FRammsRtpsEndpoints::Call(const FString&, const FString&, TArray<uint8>, double, FCallDone Done)
{
	if (Done)
	{
		Done(false, {}, TEXT("RTPS is compiled out"));
	}
	return 0;
}
void FRammsRtpsEndpoints::Drain() {}

#endif // RAMMS_RTPS_WITH_NATIVE
