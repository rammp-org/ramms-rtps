// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "RammsRtpsTypes.h"
#include "RammsRtpsSettings.generated.h"

/**
 * The project's defaults for joining the RTPS network (Project Settings > Plugins > RAMMS RTPS; saved to
 * DefaultGame.ini): what URammsRtpsSubsystem::GetDefaultOptions returns, with the command line's overrides:
 *   -RammsRtpsDomain=N                   the DDS domain id
 *   -RammsRtpsInterface=A.B.C.D          the network interface
 *   -RammsRtpsDomainZero=Allow|Warn|Refuse
 * Nothing here starts a participant: the project does (URammsRtpsSubsystem::Start).
 */
UCLASS(Config = Game, DefaultConfig, BlueprintType, meta = (DisplayName = "RAMMS RTPS"))
class RAMMSRTPS_API URammsRtpsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** DDS domain id (the ROS_DOMAIN_ID equivalent, 0..232). Robot software joins by using the same id. The default
	 *  keeps a simulator off domain 0, where the real robots are. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (ClampMin = "0", ClampMax = "232", UIMin = "0", UIMax = "232"))
	int32 DomainId = 46;

	/** IPv4 address of the network interface to use. Empty picks the first non-loopback IPv4 interface, which may be a
	 *  Hyper-V or WSL adapter: set it when there are several. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	FString InterfaceAddress;

	/** That interface's netmask ("255.255.255.0") or prefix length ("24"). Empty: the interface's own. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	FString InterfaceNetmask;

	/** What happens when the domain is 0, the domain the real robots use. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	ERammsRtpsDomainZeroPolicy DomainZeroPolicy = ERammsRtpsDomainZeroPolicy::Warn;
};
