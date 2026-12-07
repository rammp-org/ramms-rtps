# RAMMS RTPS

An RTPS (DDS) participant inside the RAMMS simulator, so robot software in C++ or Python finds
the simulated robot the way it finds the real one: the same topics, types and QoS, on the wire.
Robot code built on [espp](https://github.com/esp-cpp/espp)'s RTPS stack, or ROS 2 nodes on
Fast DDS or Cyclone DDS, need no bridge and no changes.

The topics and types are the RAMMP robots' own, from
[rammp-rtps](https://github.com/rammp-org/rammp-rtps).

## What it publishes

| Topic | Type | From |
| --- | --- | --- |
| `rt/base/odom` | `nav_msgs/Odometry` (frame `odom`, child `base_link`) | the robot's base body (Gen1: `chassis`) |
| `rt/tf` | `tf2_msgs/TFMessage` (`odom` -> `base_link`) | the same |
| `rt/base/imu` | `sensor_msgs/Imu` (frame `base_imu_link`) | the robot's IMU sensor component |

They match the real MIB's:
- **Reliability:** reliable.
- **Rate:** 50 Hz, capped by the frame rate.
- **Units and frames:** REP-103/105.
- **Stamps:** wall-clock UTC.
- **History:** a 16-sample ring, as on the robot's own boards.

The possessed robot publishes them; when possession moves to another robot (the robot picker), its base topics move with it.

Known gaps:
- **Odometry** is the base body's true motion, with no slip or drift model.
- **`base_link`** is that body's origin. On Gen1 that is the MuJoCo chassis, not the wheel-axle centre, so turning in place shows a sideways velocity.

## Your own topics and services

Add these components to any actor, robot Blueprints included, and set them up in the Details panel:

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

**Delivery:** what arrives is handed out on the game thread at the start of each world tick, before actors tick. **Lifetime:** endpoints last until play ends.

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

Objects, maps and sets have no CDR form: a struct with one is refused when play begins.

### The RAMMP structs

`RammpMessages.h` is generated from rammp-rtps by `Scripts/generate_messages.py`:

- `ThirdParty/build.ps1` builds `ramms_rtps_schema`, which dumps every rammp-rtps message and service type as the compiler sees it. The dump is kept in `ThirdParty/rammp_schema.json`.
- The script turns that into Blueprint-ready `USTRUCT`s and `UENUM`s, plus their wire registration.
- Members keep their ROS names (`child_frame_id`), so JSON matches ROS.
- Where Blueprint lacks a type, the member is widened and the wire type registered: `uint32` becomes `int64`, and `std::array<T, N>` becomes a `TArray` of N.
- After changing `RAMMP_RTPS_REF`, run `build.ps1`, then the script.

The test `Ramms.Rtps.Cdr.Generated` holds every generated struct to the native type, byte for byte, in XCDR1 and XCDR2.

## Setup

1. Build the native library once, and again whenever `ThirdParty/versions.txt` or
   `ThirdParty/ramms_rtps_native/` changes:

   ```powershell
   Plugins/RammsRtps/ThirdParty/build.ps1
   ```

   It needs Visual Studio 2022 (C++), CMake 3.24+, Ninja (Visual Studio's) and git. It
   fetches the pinned espp and rammp-rtps sources into `ThirdParty/src` and installs into
   `ThirdParty/install/Win64`.
   - Without it the plugin still compiles, but the participant never starts.
   - With a stale install (other pinned commits, or an edited facade) the Unreal build stops and says so.

2. Rebuild the Unreal target (RammsEditor, or whichever you run) and restart the editor. A target
   built before step 1 has RTPS compiled out. The rebuild compiles it back in, since the build
   re-reads the install when `install/Win64/INSTALLED.txt` appears or changes. The restart loads
   the rebuilt module.

3. Turn it on: **Project Settings > Plugins > RAMMS RTPS > Enabled**, or `-RammsRtps` on the
   command line. It is off by default: it announces the simulator on the network.

## Settings

| Setting | Command line | Default | |
| --- | --- | --- | --- |
| Enabled | `-RammsRtps` / `-NoRammsRtps` | off | start the participant when play begins |
| Domain Id | `-RammsRtpsDomain=N` | 46 | the DDS domain (`ROS_DOMAIN_ID`); robot software uses the same id |
| Interface Address | `-RammsRtpsInterface=A.B.C.D` | auto | set it when the machine has several networks (Hyper-V, WSL) |
| Interface Netmask | | the interface's | |
| Domain Zero Policy | `-RammsRtpsDomainZero=Allow\|Warn\|Refuse` | Warn | domain 0 is the real robots' domain |
| Publish Base Topics | | on | the possessed robot's odometry, TF and IMU |

The settings are Blueprint- and Python-visible (`unreal.get_default_object(unreal.RammsRtpsSettings)`); a change takes effect at the next play.

A `-RammsRtpsDomain=` that is not a whole number (`abc`, `4x6`, empty) keeps the participant off and says why in the log and status, instead of joining some other domain (a lenient parse would make `abc` domain 0).

The real robots use **domain 0**. Running the simulator there lets it reach a real robot on the
same network, so the default is a sim-only domain. Domain 0 is still allowed for
hardware-in-the-loop benches on an isolated network, with a warning (`Warn`) or silently
(`Allow`).

On domain 0 nothing is filtered: the simulator's publishers and service calls reach the real
robot's command topics and services too (`rammp/mib/motor_command/*`, `/base/acquire_control`,
...). That is what a hardware-in-the-loop bench is for, so keep the bench's network isolated
and use `Refuse` on machines that should never drive real hardware.

## Check it without ROS

`ThirdParty/install/Win64/bin/ramms_rtps_echo.exe` (on domain 46 unless `--domain` says otherwise) subscribes to the three topics and
prints what arrives each second. It exits 0 when every topic delivered.

With espp's Python package (a release with `Config.domain_id`, esp-cpp/espp#981):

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
  - `tools/ramms_rtps_echo.cpp` is the echo tool.
- **`ThirdParty/versions.txt`:** the pinned espp and rammp-rtps commits.
  - `build.ps1` builds them.
  - `facade_hash.ps1` and `RammsRtps.Build.cs` agree on the facade's source hash, so a stale install is caught.
- **`ThirdParty/ramms_rtps_native/include/ramms_rtps/cdr_stream.hpp`:** `CdrWriter` / `CdrReader`, one sample written or read field by field over espp's cdr stream layer, for code that knows its layout only at run time.
- **`ThirdParty/ramms_rtps_native/tools/ramms_rtps_schema.cpp`:** the rammp-rtps types as JSON, for `Scripts/generate_messages.py`.
- **`Source/RammsRtps/`:** the Unreal module.
  - `URammsRtpsSubsystem` owns the participant for the game instance's lifetime.
  - `URammsRtpsWorldSubsystem` adds `URammsRtpsBaseTopicsComponent` to the possessed robot.
  - `FRammsRtpsEndpoints` holds the components' endpoints: writers, readers fanned out to subscribers, service servers and calls. espp's threads only queue; the subsystem hands out at the start of each world tick.
  - `FRammsRtpsCdr`: any struct to and from CDR.
  - `RammpMessages.h`: the generated RAMMP structs.
- **Tests:** `Automation RunTests Ramms.Rtps`.
  - `Cdr.Conformance` and `Cdr.Generated`: byte-for-byte against espp's cdr.
  - `Cdr.RoundTrip`: every mapping, plus bad input.
  - `Endpoints.Loopback`: topics and services both ways, over the wire, against a second participant.

## Platforms

Win64 today. Linux and LinuxArm64 builds will follow RAMMS's URLab pattern: UE's clang and libc++
cross toolchain, into `ThirdParty/install/Linux` and `LinuxArm64`.

## Roadmap

Later phases of the integration:
- interface profiles (a robot's endpoints as data) and an RTPS editor panel;
- the full MIB contract;
- the Kinova arm through its real driver;
- the sensors;
- the time modes;
- simulation control;
- the MIB firmware on host.
