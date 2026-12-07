// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "RammsRtpsInterfaceProfile.h"
#include "RammsRtpsSettings.generated.h"

/** What happens when the participant would join DDS domain 0, the domain the real robots use. */
UENUM(BlueprintType)
enum class ERammsRtpsDomainZeroPolicy : uint8
{
	/** Join it quietly: a hardware-in-the-loop bench on an isolated network. */
	Allow,
	/** Join it, with a warning in the log and on screen while play runs. */
	Warn,
	/** Do not start the participant. */
	Refuse,
};

/**
 * Project settings for the RTPS participant (Project Settings > Plugins > RAMMS RTPS; saved to
 * DefaultGame.ini). Each can be overridden on the command line:
 *   -RammsRtps / -NoRammsRtps            enable or disable
 *   -RammsRtpsDomain=N                   the DDS domain id
 *   -RammsRtpsInterface=A.B.C.D          the network interface
 *   -RammsRtpsDomainZero=Allow|Warn|Refuse
 */
UCLASS(Config = Game, DefaultConfig, BlueprintType, meta = (DisplayName = "RAMMS RTPS"))
class RAMMSRTPS_API URammsRtpsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** Start the participant when play begins. Off by default: it announces the simulator on the network. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	bool bEnabled = false;

	/** DDS domain id (the ROS_DOMAIN_ID equivalent, 0..232). Robot software joins the simulator by using the
	 *  same id. The default keeps the simulator off domain 0, where the real robots are. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "RTPS", meta = (ClampMin = "0", ClampMax = "232", UIMin = "0", UIMax = "232"))
	int32 DomainId = 46;

	/** IPv4 address of the network interface to use. Empty picks the first non-loopback IPv4 interface, which
	 *  may be a Hyper-V or WSL adapter: set it when there are several. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	FString InterfaceAddress;

	/** That interface's netmask ("255.255.255.0") or prefix length ("24"). Empty: the interface's own. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	FString InterfaceNetmask;

	/** What happens when DomainId is 0, the domain the real robots use. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "RTPS")
	ERammsRtpsDomainZeroPolicy DomainZeroPolicy = ERammsRtpsDomainZeroPolicy::Warn;

	/** Give the possessed robot its RTPS interface (Robot Profile): by default its base topics (rt/base/odom, rt/tf,
	 *  rt/base/imu), as the real robot's MIB publishes them. An RTPS Interface component placed on a robot by hand is
	 *  not governed by this setting. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Robot")
	bool bPublishBaseTopics = true;

	/** The possessed robot's RTPS interface. Empty: the built-in RAMMP base (odometry, TF, IMU at 50 Hz). A robot with
	 *  an RTPS Interface component of its own keeps that one. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Robot")
	TSoftObjectPtr<URammsRtpsInterfaceProfile> RobotProfile;
};
