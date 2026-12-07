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
- **`Source/RammsRtps/`:** the Unreal module.
  - `URammsRtpsSubsystem` owns the participant for the game instance's lifetime.
  - `URammsRtpsWorldSubsystem` adds `URammsRtpsBaseTopicsComponent` to the possessed robot.

## Platforms

Win64 today. Linux and LinuxArm64 builds will follow RAMMS's URLab pattern: UE's clang and libc++
cross toolchain, into `ThirdParty/install/Linux` and `LinuxArm64`.

## Roadmap

Later phases of the integration:
- the full MIB contract;
- the Kinova arm through its real driver;
- the sensors;
- the time modes;
- simulation control;
- the MIB firmware on host.
