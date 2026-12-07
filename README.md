# RAMMS RTPS

Joins an RTPS (DDS) network from Unreal, so a project talks to robot software in C++ or Python
the way the robots do: the same topics, types and QoS, on the wire. Robot code built on
[espp](https://github.com/esp-cpp/espp)'s RTPS stack, or ROS 2 nodes on Fast DDS or Cyclone DDS,
need no bridge and no changes.

The RAMMP robots' topics and types come with it, from
[rammp-rtps](https://github.com/rammp-org/rammp-rtps).

**The plugin starts nothing by itself.** It provides the participant and the ways to publish,
subscribe, serve and call. The project decides whether to join, on which domain, and what to
publish or listen for:
- [RAMMS](https://github.com/rammp-org/ramms-sim) (the simulator) joins when asked to
  (`-RammsRtps`, or its project setting), and gives the possessed robot the real robot's base
  topics (`rt/base/odom`, `rt/tf`, `rt/base/imu`) through an interface profile of its own
  (`Source/Ramms/RammsRobotRtps.h`).
- [rammp-ui](https://github.com/rammp-org/rammp-ui), the real robot's UI, makes its own choice
  (it joins nothing yet).

## Joining

`URammsRtpsSubsystem` is the participant, one per game instance (so one per PIE session):

| | Does |
| --- | --- |
| `Start(Options)` | joins; true when it runs, else `GetStatusText()` says why. Running already with the same options: nothing changes; with others: it stops, then starts with them. Options refused for their domain (out of range, or 0 under `Refuse`) leave a running participant as it was |
| `Stop()` | leaves. Play ending does too |
| `GetDefaultOptions()` | the project's options: [Settings](#settings) plus the command line |
| `IsRunning()`, `GetDomainId()`, `GetStatusText()` | its state |
| `OnStarted`, `OnStopping` | after it starts; before it stops, while its endpoints still work |

The components below follow it: they make their endpoints when it starts (or at Begin Play,
if it already runs), drop them when it stops, and make them again when it starts again. So they
can be placed, or added, before anything has joined.

A `Start` or `Stop` called from `OnStopping` is held until that stop has finished, and the latest
one wins: a `Start` then runs with its options, a `Stop` leaves it stopped.

### C++

```cpp
// Build.cs: PrivateDependencyModuleNames.Add("RammsRtps");
#include "RammsRtpsSubsystem.h"

void UMyGameInstanceSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	URammsRtpsSubsystem* Rtps = Collection.InitializeDependency<URammsRtpsSubsystem>();
	FRammsRtpsParticipantOptions Options = URammsRtpsSubsystem::GetDefaultOptions(); // or set DomainId etc. yourself
	if (!Rtps->Start(Options))
	{
		UE_LOG(LogTemp, Warning, TEXT("%s"), *Rtps->GetStatusText());
	}
}
```

From anywhere in a game world, `URammsRtpsSubsystem::Get(WorldContextObject)` finds it.

A publisher and a subscriber, made in code (or placed on a Blueprint):

```cpp
#include "RammpMessages.h"
#include "RammsRtpsPublisherComponent.h"
#include "RammsRtpsSubscriberComponent.h"

// On an actor that has begun play: the writer is made now if RTPS runs, else when it starts.
URammsRtpsPublisherComponent* Pub = NewObject<URammsRtpsPublisherComponent>(Actor);
Pub->MessageType = FRammpJointState::StaticStruct(); // its topic: the type's (rt/base/joint_states)
Pub->RegisterComponent();

FRammpJointState Joints;
Joints.name = { TEXT("left_wheel") };
Joints.position = { 1.25 };
Pub->PublishStruct(FRammpJointState::StaticStruct(), &Joints); // false while RTPS does not run

URammsRtpsSubscriberComponent* Sub = NewObject<URammsRtpsSubscriberComponent>(Actor);
Sub->MessageType = FRammpBatteryState::StaticStruct(); // rt/base/battery_state
Sub->OnMessage.AddDynamic(this, &AMyActor::OnBattery); // UFUNCTION() void OnBattery(const FInstancedStruct& Message)
Sub->RegisterComponent();

void AMyActor::OnBattery(const FInstancedStruct& Message)
{
	if (const FRammpBatteryState* Battery = Message.GetPtr<FRammpBatteryState>())
	{
		UE_LOG(LogTemp, Log, TEXT("%.0f %%"), Battery->percentage * 100.0);
	}
}
```

C++ that already speaks rammp-rtps can use the native participant directly:
`Rtps->GetParticipant()` (while it runs) is a `ramms_rtps::Participant`
(`ramms_rtps/participant.hpp`, with `RAMMS_RTPS_WITH_NATIVE`), whose `add_writer`, `add_reader`,
`publish` and services take the rammp-rtps types. Claim a topic's writer with
`Rtps->ClaimWriter` first, so a publisher component and the typed path don't both write it.
Endpoints made this way are yours to drop in `OnStopping`.

### Blueprint

1. Wherever the project decides to join (a Game Instance, Game Mode or level Blueprint): **Get
   RTPS Subsystem** > **Start**, with **Get Default Options** or a **Make
   RammsRtpsParticipantOptions** of your own. **Stop** leaves.
2. Add **RTPS Publisher**, **RTPS Subscriber** or **RTPS Service Server** components to actors,
   or give a robot an **RTPS Interface** with a profile; call services with **Call RTPS
   Service**. See [Topics and services](#topics-and-services).
3. Bind **On Started** / **On Stopping** on the subsystem for anything of your own that should
   follow it.

### Python

In the editor, during play (PIE):

```python
import json
import unreal

world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
rtps = unreal.RammsRtpsSubsystem.get(world)
rtps.start(unreal.RammsRtpsSubsystem.get_default_options())
print(rtps.get_status_text())  # RTPS: running on domain 46 (interface auto)

lib = unreal.RammsRtpsBlueprintLibrary
actor = unreal.GameplayStatics.get_player_pawn(world, 0)

pub = lib.create_deferred_component(actor, unreal.RammsRtpsPublisherComponent)
pub.set_editor_property("message_type", unreal.RammpJointState.static_struct())
lib.finish_component(pub)
pub.publish_json(json.dumps({"name": ["left_wheel"], "position": [1.25]}))

sub = lib.create_deferred_component(actor, unreal.RammsRtpsSubscriberComponent)
sub.set_editor_property("message_type", unreal.RammpBatteryState.static_struct())
lib.finish_component(sub)
# ... later
print(sub.get_latest_json())

rtps.on_stopping.add_callable(lambda: print("RTPS stopping"))
rtps.stop()
```

JSON keys are the members' names (the RAMMP structs keep ROS's: `child_frame_id`).
`MessageToJson` / `MessageFromJson` convert an `On Message` or `On Request` message.

## Topics and services

For endpoints that belong to one actor, add these components to any actor, robot Blueprints
included, and set them up in the Details panel:

| Component | Does |
| --- | --- |
| **RTPS Publisher** | Publishes a topic: `Publish` (a message struct), or On Publish at a rate for a handler that builds it |
| **RTPS Subscriber** | Subscribes to a topic: On Message for each sample (or the newest, Latest Only), Get Latest |
| **RTPS Service Server** | Serves a ROS 2 service: On Request with a responder, answered by `Respond` now or later |
| **Call RTPS Service** (node) | Calls a service: On Reply with the response, or On Failed with the reason |

Each takes a **message struct**: one of the RAMMP robots' own (`FRammpOdometry`, `FRammpMotorState`, ...), a C++ `USTRUCT`, or a Blueprint struct.

- **The RAMMP structs** know their DDS type name, and the default topic if they have one. A service server or call given a RAMMP request struct knows the service too.
- **Other structs** need a Type Name (`std_msgs::msg::dds_::String_`) and a Topic.
- **Topics:** a ROS 2 name (`/chatter`) is sent as DDS spells it (`rt/chatter`).

Python and scripts can use JSON instead: `PublishJson`, `GetLatestJson`, `RespondJson`, and `URammsRtpsBlueprintLibrary`'s `MessageToJson` / `MessageFromJson`. Keys are the members' names.

**Delivery:** what arrives is handed out on the game thread at the start of each world tick, before actors tick. **Lifetime:** an endpoint lasts while its component plays and the participant runs. A call still waiting when the participant stops fails ("RTPS stopped"); a responder from before a stop can no longer answer.

A Stop from inside a handler (On Message, On Request, On Reply) is safe: nothing more is handed out that tick.

## A robot's interface

A robot's RTPS endpoints can be data: an **RTPS Interface Profile** (a data asset: Content Browser > Miscellaneous > Data Asset > `RammsRtpsInterfaceProfile`, or made in code) lists them. Each endpoint has:

- **Kind:** publish, subscribe, or serve a service.
- **Topic:** `{ns}` in it becomes the interface's Namespace, so several robots can share a domain.
- **Message Type:** the message struct (for a service, the request struct; Response Type is the reply's).
- **QoS and rate:** reliability, band, and for a publisher its rate in Hz (0: every frame).
- **Binding:** the object that moves the data between the robot and the message. A `RammsRtpsBinding` subclass, in C++ or Blueprint, overrides:
  - **Bind:** find what it needs on the robot (false, with a reason, turns the endpoint off);
  - **Fill:** a publisher's message, each time it is due (false: no sample this time);
  - **Consume:** each received sample;
  - **Answer:** a request, into the response;
  - **Resumed:** the robot starts playing the robot (when its endpoints start if it already does, and each time it is possessed again): drop state from before it;
  - **Paused:** it stops (another robot is possessed, RTPS stops, or play ends): stop driving it, as the real robot does when its commands stop (zero a target Consume set);
  - **Unbind:** the binding is let go (its endpoint did not start, RTPS stops, or play ends): undo what Bind set up. When RTPS starts again, a fresh copy is bound.

  Fill and Answer must leave a struct of the endpoint's type; anything else is not sent (with a warning).

  A profile's publisher and an RTPS Publisher component on the same topic (same type and QoS) share its writer, as ROS publishers on one topic do: their samples interleave (useful on `/tf`, confusing on odometry).

The **RTPS Interface** component runs a profile on a robot: place it on a robot Blueprint, or add it at run time (RAMMS adds one to the possessed robot). It copies each binding for that robot and makes the endpoints while the participant runs. With no Profile it runs nothing.
- **Only While Possessed** (on by default): a robot that isn't the first local player's pawn neither publishes nor acts on what it receives, so one robot plays the robot at a time. Its services are served only while it plays the robot, so the robot that does can serve them.
- Its Details panel shows one status line per endpoint (what it does, or why it is off), and counts of samples published, received and answered.

**`URammsRtpsRosLibrary`** has the Unreal/ROS conversions a binding needs (REP-103: x forward, y left, z up, metres):

| Node | Does |
| --- | --- |
| To / From ROS Position | centimetres to metres, y mirrored |
| To / From ROS Vector | y mirrored, times Scale (0.01 for cm/s or cm/s² to m/s or m/s²) |
| To / From ROS Quaternion | x and z negated (a rotation is a pseudovector) |
| To / From ROS Angular Velocity | x and z negated |
| Wall Clock Stamp | now, UTC, as the real robot stamps |
| Make Header | a stamped header with a frame id |

### How a struct becomes a message

`FRammsRtpsCdr` encodes any struct as CDR, the ROS 2 / DDS wire format, by walking its members in order. The wire rules themselves (alignment, strings, XCDR2's DHEADERs) come from espp's cdr stream layer.

| Unreal | On the wire |
| --- | --- |
| bool, uint8 (Byte, Blueprint enums), int32 (Integer), int64 (Integer64), float, double | the same type |
| C++ int8, int16, uint16, uint32, uint64, enum class | the same type (the enum's underlying type) |
| FString, FName, FText | string (UTF-8) |
| a struct; FVector, FQuat | a nested struct; geometry_msgs' Vector3 / Point and Quaternion |
| TArray | a sequence |
| a C array (`double X[9]`), or a TArray registered with `SetFieldFixedLength` | a fixed array |
| `FRammsRtpsUInt32`, `FRammsRtpsUInt16`, `FRammsRtpsInt16`, `FRammsRtpsInt8`, `FRammsRtpsUInt64`, `FRammsRtpsFloat32` | that primitive (for Blueprint structs that need one) |

Objects, maps and sets have no CDR form: an endpoint with one is refused when it would be made.

### The RAMMP structs

`RammpMessages.h` is generated from rammp-rtps by `Scripts/generate_messages.py`:

- `ThirdParty/build.ps1` builds `ramms_rtps_schema`, which dumps every rammp-rtps message and service type as the compiler sees it. The dump is kept in `ThirdParty/rammp_schema.json`.
- The script turns that into Blueprint-ready `USTRUCT`s and `UENUM`s, plus their wire registration.
- Members keep their ROS names (`child_frame_id`), so JSON matches ROS.
- Where Blueprint lacks a type, the member is widened and the wire type registered: `uint32` becomes `int64`, and `std::array<T, N>` becomes a `TArray` of N.
- After changing `RAMMP_RTPS_REF`, run `build.ps1`, then the script.

The test `Ramms.Rtps.Cdr.Generated` holds every generated struct to the native type, byte for byte, in XCDR1 and XCDR2.

## Setup

1. Build the native library for each platform you build or package Unreal for, once, and again
   whenever `ThirdParty/versions.txt` or `ThirdParty/ramms_rtps_native/` changes. Each lands in
   `ThirdParty/install/<Platform>`:

   | Platform | On | Run |
   | --- | --- | --- |
   | Win64 | Windows | `Plugins/RammsRtps/ThirdParty/build.ps1` |
   | Linux, LinuxArm64 (e.g. a Jetson) | Windows, packaging for Linux | `build.ps1 -Platform Linux` or `-Platform LinuxArm64` |
   | Linux, LinuxArm64 | Linux | `Plugins/RammsRtps/ThirdParty/build.sh --engine <UE_5.8>` (`--platform LinuxArm64` to cross-compile) |
   | Mac | macOS | `Plugins/RammsRtps/ThirdParty/build.sh` |

   - **All:** CMake 3.24+, Ninja (or make) and git. The scripts fetch the pinned espp and rammp-rtps sources into `ThirdParty/src`.
   - **Windows:** Visual Studio 2022 or 2026 (C++), with the MSVC toolset Unreal builds with. `build.ps1` picks it as UnrealBuildTool does, from the engine's `Config/Windows/Windows_SDK.json` (UE 5.8: 14.50, even with a newer one installed): a library built with a newer toolset's STL does not link into the module (`LNK2019 __std_min_element_8u`). The engine is the one the `.uproject` names; pass `-EngineDir` for another, or `-VcToolsVersion` (a folder under `VC/Tools/MSVC`) to pick by hand. `INSTALLED.txt` records it as `MSVC_TOOLSET`. For Linux targets, Unreal's Linux cross toolchain for UE 5.8 (`v26_clang-20.1.8-rockylinux8`, which sets `LINUX_MULTIARCH_ROOT`), as for any Linux packaging from Windows.
   - **Linux:** `--engine` builds with Unreal's own bundled clang and libc++, the C++ runtime the module links. Without it the system compiler builds only the tools, into `install/<Platform>-tools`, which Unreal doesn't read.
   - **macOS:** Xcode 15.2 or later, as for Unreal 5.8. The library is universal (arm64 + x86_64) for macOS 14.0 and later.
   - Without an install for a platform the plugin still compiles there, but `Start` fails and says so.
   - With a stale install (other pinned commits, or an edited facade) the Unreal build stops and says so.

2. Rebuild the Unreal target (the editor, or whichever you run) and restart the editor. A target
   built before step 1 has RTPS compiled out. The rebuild compiles it back in, since the build
   re-reads the install when `install/<Platform>/INSTALLED.txt` appears or changes. The restart
   loads the rebuilt module.

3. Have the project [join](#joining).

## Settings

**Project Settings > Plugins > RAMMS RTPS** (`DefaultGame.ini`, `[/Script/RammsRtps.RammsRtpsSettings]`) holds the project's network options: what `GetDefaultOptions()` returns. Nothing in them starts a participant.

| Setting | Command line | Default | |
| --- | --- | --- | --- |
| Domain Id | `-RammsRtpsDomain=N` | 46 | the DDS domain (`ROS_DOMAIN_ID`); robot software uses the same id |
| Interface Address | `-RammsRtpsInterface=A.B.C.D` | auto | set it when the machine has several networks (Hyper-V, WSL) |
| Interface Netmask | | the interface's | |
| Domain Zero Policy | `-RammsRtpsDomainZero=Allow\|Warn\|Refuse` | Warn | domain 0 is the real robots' domain |

A `-RammsRtpsDomain=` that is not a whole number (`abc`, `4x6`, empty) gives domain -1, which `Start` refuses, saying why in the log and status, instead of joining some other domain (a lenient parse would make `abc` domain 0).

The real robots use **domain 0**. A simulator there can reach a real robot on the same network,
so the default is a sim-only domain. Domain 0 is still allowed for hardware-in-the-loop benches
on an isolated network, with a warning (`Warn`) or silently (`Allow`); `Refuse` keeps `Start`
off it.

On domain 0 nothing is filtered: what the project publishes and calls reaches the real robot's
command topics and services too (`rammp/mib/motor_command/*`, `/base/acquire_control`, ...).
That is what a hardware-in-the-loop bench is for, so keep the bench's network isolated and use
`Refuse` on machines that should never drive real hardware.

## Check it without ROS

Two tools come with each install, in `ThirdParty/install/<Platform>/bin`:
- **`ramms_rtps_selftest`:** the native library on this machine, without Unreal. Two participants on test domain 201 exchange an Odometry and a service call, and it prints PASS. Run it first on a new platform or device (a Jetson: copy it there; it needs only glibc).
- **`ramms_rtps_echo`:** subscribes to the RAMMP base topics (`rt/base/odom`, `rt/tf`, `rt/base/imu`), on domain 46 unless `--domain` says otherwise, and prints what arrives each second. It exits 0 when every topic delivered.

With espp's Python package (built from espp main: `Config.domain_id` came with esp-cpp/espp#981, which no release has yet):

```python
import espp
p = espp.RtpsParticipant(espp.RtpsParticipant.Config(domain_id=46))
p.start()
p.add_reader("rt/base/odom", "nav_msgs::msg::dds_::Odometry_", True, lambda b: print(len(b)))
```

With ROS 2: `ROS_DOMAIN_ID=46 ros2 topic echo /base/odom`.

## Layout

- **`ThirdParty/ramms_rtps_native/`:** the native facade, a C++ library built outside UBT.
  - Its one header, `ramms_rtps/participant.hpp`, is plain C++20. espp, the cdr serializer and the platform's socket headers stay inside the library.
  - It is formatted in espp's style, with its own `.clang-format`, not the Unreal module's.
  - Message types are instantiated one per translation unit: MSVC 19.44 crashes (C1001) with all of them in one.
  - `tools/ramms_rtps_echo.cpp` is the echo tool; `tools/ramms_rtps_selftest.cpp` the self-test.
- **`ThirdParty/versions.txt`:** the pinned espp and rammp-rtps commits.
  - `build.ps1` (Windows) and `build.sh` (macOS, Linux) build them.
  - `facade_hash.ps1`, `build.sh` and `RammsRtps.Build.cs` agree on the facade's source hash, so a stale install is caught.
- **`.github/workflows/native.yml`:** CI builds the native library and runs the self-test on macOS (universal), Linux x86_64, Linux arm64 and Windows.
- **`ThirdParty/ramms_rtps_native/include/ramms_rtps/cdr_stream.hpp`:** `CdrWriter` / `CdrReader`, one sample written or read field by field over espp's cdr stream layer, for code that knows its layout only at run time.
- **`ThirdParty/ramms_rtps_native/tools/ramms_rtps_schema.cpp`:** the rammp-rtps types as JSON, for `Scripts/generate_messages.py`.
- **`Source/RammsRtps/`:** the Unreal module. It depends on the engine only.
  - `URammsRtpsSubsystem`: the participant, started and stopped by the project.
  - `URammsRtpsInterfaceProfile`, `URammsRtpsBinding` and `URammsRtpsInterfaceComponent`: a robot's interface as data, its bindings, and the component that runs it.
  - `URammsRtpsRosLibrary`: the Unreal/ROS conversions.
  - `FRammsRtpsEndpoints` holds the components' endpoints: writers, readers fanned out to subscribers, service servers and calls. espp's threads only queue; the subsystem hands out at the start of each world tick.
  - `FRammsRtpsCdr`: any struct to and from CDR.
  - `RammpMessages.h`: the generated RAMMP structs.
- **Tests:** `Automation RunTests Ramms.Rtps`.
  - `Cdr.Conformance` and `Cdr.Generated`: byte-for-byte against espp's cdr.
  - `Cdr.RoundTrip`: every mapping, plus bad input.
  - `Endpoints.Loopback`: topics and services both ways, over the wire, against a second participant.
  - `Endpoints.Services`: a service served again after its server left play, call deadlines, a late reply.
  - `Endpoints.Close`: a drain stops once a handler has stopped the participant.
  - `Endpoints.Stale`: a request is not answered by a server binding that replaced the one it arrived under, and a call is not sent once its deadline has passed.
  - `Subsystem.Lifecycle`: Start and Stop, their events, restarting with other options, the refusals, and Start or Stop from the events.
  - `Settings`: the strict `-RammsRtpsDomain=` and the facade's domain check.
  - `Profile.Namespace` and `Ros`: `{ns}` and the RAMMP types' own topics, and the REP-103 conversions.
  - `NextSlot`: a publisher's rate after a slow frame.

## Platforms

Win64, Linux, LinuxArm64 and Mac. The native library is built for each with the engine's own C++ runtime:
- **Win64:** MSVC.
- **Linux and LinuxArm64:** Unreal's clang 20 and libc++, the same toolchain URLab uses.
- **Mac:** Apple clang, universal arm64 + x86_64.

It uses only the platform's sockets and threads.

What has been run where:

| | Native library + self-test | Unreal module |
| --- | --- | --- |
| Win64 | built; self-test passes | editor, PIE and packaged game, all with RTPS |
| Linux x86_64 | cross-built from Windows; CI (Ubuntu 24.04, system clang + libc++): self-test passes | game target cross-compiles and links from Windows |
| LinuxArm64 | cross-built from Windows; CI (Ubuntu 24.04 arm64, system clang + libc++): self-test passes | game target cross-compiles and links from Windows; not yet run on a Jetson |
| Mac | CI (macos-latest, Xcode 26, universal, macOS 14.0 target): self-test passes as root on en0 and on loopback. Built with `build.sh` on an Apple silicon Mac (Xcode 27.2): self-test passes, not as root | editor (inside rammp-ui, Xcode 27.2) builds and links; `Ramms.Rtps` passes, 13/13, in an editor started from a terminal |

On a machine with several network interfaces (a Jetson: ethernet, wifi, docker0, l4tbr0), set **Interface Address**.

On macOS 15 and later, sending to the local network needs the app's **Local Network** permission: macOS asks the first time the editor or game starts RTPS, and **System Settings > Privacy & Security > Local Network** shows it later. Until it's allowed, every send fails with "No route to host" and nothing is discovered. Root is exempt, and so is loopback, but macOS routes multicast to `en0`: `sudo route -n add -net 239.0.0.0/8 -interface lo0` first, then `ramms_rtps_selftest --interface 127.0.0.1` runs on loopback. The macOS CI runs both ways, since a CI runner can't be allowed.

## Roadmap

Later phases of the integration:
- an RTPS editor panel (the participant, its endpoints and what it has discovered);
- the full MIB contract;
- the Kinova arm through its real driver;
- the sensors;
- the time modes;
- simulation control;
- the MIB firmware on host.
