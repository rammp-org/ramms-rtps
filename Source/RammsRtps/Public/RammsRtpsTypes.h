// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "RammsRtpsTypes.generated.h"

/** Delivery guarantee of an endpoint. */
UENUM(BlueprintType)
enum class ERammsRtpsReliability : uint8
{
	/** Acknowledged and resent (ROS 2's default). */
	Reliable,
	/** Sent once: a lost sample stays lost. */
	BestEffort,
};

/** espp's endpoint priority. A band other than Normal asks for a dedicated receive port (four per participant). */
UENUM(BlueprintType)
enum class ERammsRtpsBand : uint8
{
	Critical,
	High,
	Normal,
	Low,
};

/** The CDR representation of samples written. Received samples say which they are. */
UENUM(BlueprintType)
enum class ERammsRtpsCdrVersion : uint8
{
	/** What ROS 2 (Fast DDS, Cyclone DDS) and the RAMMP robots speak. */
	Xcdr1,
	/** DDS-XTypes' newer form (appendable types carry their byte length). */
	Xcdr2,
};

/** How a subscriber hands received samples to the game. */
UENUM(BlueprintType)
enum class ERammsRtpsDelivery : uint8
{
	/** Every sample, in order, up to the per-frame limit (older ones past it are dropped). */
	EverySample,
	/** Only the newest sample each frame (state topics: odometry, a joint state). */
	LatestOnly,
};

/** A claim on a topic's writer for the typed C++ path (C++ publishing rammp-rtps types through the participant directly:
 *  URammsRtpsSubsystem::ClaimWriter). */
enum class ERammsRtpsWriterClaim : uint8
{
	/** Nobody had it: the caller adds the writer to the participant (and releases the claim if that fails). */
	New,
	/** The typed path already has it, of the same type: publish through it. */
	Shared,
	/** A publisher component has it, or another type does: leave it alone. */
	Conflict,
};

/** What happens when the participant would join DDS domain 0, the domain the real robots use. */
UENUM(BlueprintType)
enum class ERammsRtpsDomainZeroPolicy : uint8
{
	/** Join it quietly: a hardware-in-the-loop bench on an isolated network. */
	Allow,
	/** Join it, with a warning in the log and on screen while it runs. */
	Warn,
	/** Do not start the participant. */
	Refuse,
};

/** How to join the RTPS network: what URammsRtpsSubsystem::Start takes. GetDefaultOptions gives the project's. */
USTRUCT(BlueprintType)
struct RAMMSRTPS_API FRammsRtpsParticipantOptions
{
	GENERATED_BODY()

	/** DDS domain id (the ROS_DOMAIN_ID equivalent, 0..232). Robot software joins by using the same id. 46 keeps a
	 *  simulator off domain 0, where the real robots are. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	int32 DomainId = 46;

	/** IPv4 address of the network interface to use. Empty picks the first non-loopback IPv4 interface, which may be a
	 *  Hyper-V or WSL adapter: set it when there are several. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	FString InterfaceAddress;

	/** That interface's netmask ("255.255.255.0") or prefix length ("24"). Empty: the interface's own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	FString InterfaceNetmask;

	/** What happens when DomainId is 0, the domain the real robots use. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	ERammsRtpsDomainZeroPolicy DomainZeroPolicy = ERammsRtpsDomainZeroPolicy::Warn;

	bool operator==(const FRammsRtpsParticipantOptions& Other) const
	{
		return DomainId == Other.DomainId && InterfaceAddress == Other.InterfaceAddress && InterfaceNetmask == Other.InterfaceNetmask
			&& DomainZeroPolicy == Other.DomainZeroPolicy;
	}
};

/**
 * Answers one service request (URammsRtpsServiceServerComponent::OnRequest), once: pass it to Respond. Valid until
 * answered or the participant stops.
 */
USTRUCT(BlueprintType)
struct RAMMSRTPS_API FRammsRtpsResponder
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "RTPS")
	int64 Id = 0;

	/** The server (its binding's id) the request came to: only it answers, so a responder from another service can't
	 *  send that service's reply type over this one's reply topic. */
	UPROPERTY(BlueprintReadOnly, Category = "RTPS")
	int32 Server = 0;

	bool IsValid() const { return Id != 0; }
};

// --- Wire-width wrappers ---------------------------------------------------------------------------------------------
// Blueprint has no uint32, uint16, int16, int8, uint64 or float32. A Blueprint struct that must match a type with one
// uses these: each is encoded as that primitive, holding its value in a Blueprint type.

/** A uint32 on the wire (0..4294967295). */
USTRUCT(BlueprintType)
struct RAMMSRTPS_API FRammsRtpsUInt32
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (ClampMin = "0", ClampMax = "4294967295"))
	int64 Value = 0;
};

/** A uint16 on the wire (0..65535). */
USTRUCT(BlueprintType)
struct RAMMSRTPS_API FRammsRtpsUInt16
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (ClampMin = "0", ClampMax = "65535"))
	int32 Value = 0;
};

/** An int16 on the wire (-32768..32767). */
USTRUCT(BlueprintType)
struct RAMMSRTPS_API FRammsRtpsInt16
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (ClampMin = "-32768", ClampMax = "32767"))
	int32 Value = 0;
};

/** An int8 on the wire (-128..127). */
USTRUCT(BlueprintType)
struct RAMMSRTPS_API FRammsRtpsInt8
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (ClampMin = "-128", ClampMax = "127"))
	int32 Value = 0;
};

/** A uint64 on the wire, held in an int64 (0..2^63-1 from Blueprint). */
USTRUCT(BlueprintType)
struct RAMMSRTPS_API FRammsRtpsUInt64
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (ClampMin = "0"))
	int64 Value = 0;
};

/** A float32 on the wire (Blueprint's Float is a double). */
USTRUCT(BlueprintType)
struct RAMMSRTPS_API FRammsRtpsFloat32
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	double Value = 0.0;
};
