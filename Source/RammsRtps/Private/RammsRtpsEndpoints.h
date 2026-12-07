// Copyright (c) 2026 RAMMP. MIT License.
//
// The participant's endpoints by topic and type name, for the components and Blueprint: writers, readers fanned out
// to subscribers, service servers and calls. espp's threads only queue what arrives; Drain(), on the game thread at
// the start of each world tick, hands it out. Owned by URammsRtpsSubsystem, from Start() to Stop().

#pragma once

#include "CoreMinimal.h"
#include "RammsRtpsTypes.h"
#include "Templates/UniquePtr.h"

namespace ramms_rtps
{
	class Participant;
}

struct FRammsRtpsQos
{
	ERammsRtpsReliability Reliability = ERammsRtpsReliability::Reliable;
	ERammsRtpsBand		  Band = ERammsRtpsBand::Normal;

	bool operator==(const FRammsRtpsQos& Other) const { return Reliability == Other.Reliability && Band == Other.Band; }
};

class FRammsRtpsEndpoints
{
public:
	/** A received sample, CDR-encapsulated (valid for the call). */
	using FSampleHandler = TFunction<void(TConstArrayView<uint8> Bytes)>;
	/** A service request, and the responder to answer it with (Respond), now or later. */
	using FRequestHandler = TFunction<void(TConstArrayView<uint8> Request, FRammsRtpsResponder Responder)>;
	/** A call's outcome: the reply, or why there is none. */
	using FCallDone = TFunction<void(bool bOk, TConstArrayView<uint8> Reply, const FString& Error)>;

	explicit FRammsRtpsEndpoints(ramms_rtps::Participant& InParticipant);
	~FRammsRtpsEndpoints();

	/** Hand out nothing more: what arrives is dropped, and a Drain under way (whose handler stopped the participant)
	 *  returns after the handler it is in. The first step of stopping; destroying them tells pending calls. */
	void Close();

	/** A writer for Topic of TypeName. True when there is one already of that type and QoS (shared by every publisher
	 *  component of the topic); false (Error says why) for another type or QoS, or a topic the typed C++ path has. */
	bool AddWriter(const FString& Topic, const FString& TypeName, const FRammsRtpsQos& Qos, FString& Error);
	bool Publish(const FString& Topic, TConstArrayView<uint8> Bytes);
	/** Claim Topic's writer for the typed C++ path (reliable, normal band). A topic belongs to the typed path or to
	 *  publisher components, never both. */
	ERammsRtpsWriterClaim ClaimTypedWriter(const FString& Topic, const FString& TypeName, FString& Error);
	/** Give back a New claim whose writer the participant refused. */
	void  ReleaseTypedWriter(const FString& Topic);
	int32 MatchedReaders(const FString& Topic) const;

	/** Subscribe to Topic: one reader per topic, its samples handed to every subscription (which must agree on its type
	 *  and QoS). Returns the subscription's id, or 0 (Error says why). */
	int32 Subscribe(const FString& Topic, const FString& TypeName, const FRammsRtpsQos& Qos, ERammsRtpsDelivery Delivery, int32 MaxPerFrame, FSampleHandler Handler, FString& Error);
	/** Stop handing samples to the subscription. The reader stays until the participant stops. */
	void  Unsubscribe(int32 Id);
	int32 MatchedWriters(const FString& Topic) const;
	/** Samples dropped for the subscription: past its per-frame limit, or (LatestOnly) superseded in the frame. */
	int32 Dropped(int32 Id) const;

	/** Serve Service. Returns the server's id, or 0. One server per service at a time: the participant keeps a
	 *  service's server until it stops, so a service whose server was removed (its component left play, a level
	 *  travelled) can be served again, with the same type name and band. */
	int32 AddServiceServer(const FString& Service, const FString& TypeName, ERammsRtpsBand Band, FRequestHandler Handler, FString& Error);
	/** Stop handing requests to the server: later requests go unanswered (the callers time out) until it is served
	 *  again, and the requests it held unanswered are dropped. */
	void RemoveServiceServer(int32 Id);
	/** Answer a request (once). False for an unknown or already answered responder (one from an earlier play included:
	 *  responder ids are unique across the process). */
	bool Respond(const FRammsRtpsResponder& Responder, TConstArrayView<uint8> Reply);
	/** Drop a request without answering it (it did not decode): the caller times out. */
	void Discard(const FRammsRtpsResponder& Responder);

	/** Call Service: waits for a server for up to TimeoutSeconds (0.1 s to an hour) from now, then sends (never after that); Done runs on
	 *  the game thread with the reply, or the reason there is none. A reply that arrives after the deadline fails the
	 *  call. Returns the call's id. */
	int64 Call(const FString& Service, const FString& TypeName, TArray<uint8> Request, double TimeoutSeconds, FCallDone Done);

	/** Hand out what arrived since the last call (at most MaxDrainPerCall items: the rest wait for the next), and time
	 *  out calls. Deadlines run on the process's monotonic clock (FPlatformTime::Seconds), as the endpoints outlive a
	 *  world. Game thread. */
	void Drain();

	static constexpr int32 MaxDrainPerCall = 20000;

private:
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
