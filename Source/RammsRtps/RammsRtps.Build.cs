// Copyright (c) 2026 RAMMP. MIT License.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using UnrealBuildTool;

public class RammsRtps : ModuleRules
{
	public RammsRtps(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"DeveloperSettings",
		});
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"RammsCore",
			// PublishJson / GetLatestJson / RespondJson: members by name, for Python and scripts.
			"Json",
			"JsonUtilities",
		});

		AddNative(Target);
	}

	// The prebuilt ramms_rtps_native + espp_pc, per target platform in ThirdParty/install/<Platform>
	// (Win64, Linux, LinuxArm64, Mac): ThirdParty/build.ps1 on Windows (Win64, and Linux / LinuxArm64
	// cross-compiled), ThirdParty/build.sh on macOS and Linux. Without an install the module
	// compiles to a participant that never starts (RAMMS_RTPS_WITH_NATIVE=0), so the project
	// builds before anyone has run them.
	private void AddNative(ReadOnlyTargetRules Target)
	{
		string ThirdParty = Path.Combine(PluginDirectory, "ThirdParty");
		string PlatformDir = Target.Platform.ToString();
		string Install = Path.Combine(ThirdParty, "install", PlatformDir);
		string Installed = Path.Combine(Install, "INSTALLED.txt");

		// UBT keeps the makefile this method fed until one of these changes: so an install that
		// appears (build.ps1 run after a first build), changes or goes away is noticed, and so is an
		// edit to the pins or the facade (the stale check below). While INSTALLED.txt is missing UBT
		// rebuilds the makefile on every build, a few seconds, until build.ps1 is run.
		ExternalDependencies.Add(Installed);
		ExternalDependencies.Add(Path.Combine(ThirdParty, "versions.txt"));
		string FacadeDir = Path.Combine(ThirdParty, "ramms_rtps_native");
		if (Directory.Exists(FacadeDir))
		{
			ExternalDependencies.AddRange(Directory.GetFiles(FacadeDir, "*", SearchOption.AllDirectories));
		}

		if (!File.Exists(Installed))
		{
			PublicDefinitions.Add("RAMMS_RTPS_WITH_NATIVE=0");
			Console.WriteLine("RammsRtps: no native install for {0} ({1}); run ThirdParty/{2}. Building without RTPS.", PlatformDir, Install,
				BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64 ? "build.ps1 -Platform " + PlatformDir : "build.sh");
			return;
		}

		CheckInstall(ThirdParty, Installed);

		PublicDefinitions.Add("RAMMS_RTPS_WITH_NATIVE=1");
		// System include path: the facade and rammp-rtps headers are third-party to UE's warnings.
		PublicSystemIncludePaths.Add(Path.Combine(Install, "include"));
		// The facade is built with exceptions on (espp's host library); the module handles none, but
		// matching the STL's exception mode keeps the two sides' standard library identical.
		bEnableExceptions = true;

		string LibDir = Path.Combine(Install, "lib");
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicAdditionalLibraries.Add(Path.Combine(LibDir, "ramms_rtps_native.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibDir, "espp_pc.lib"));
			PublicSystemLibraries.AddRange(new string[] { "ws2_32.lib", "iphlpapi.lib", "winmm.lib" });
		}
		else
		{
			// Linux, LinuxArm64 (Unreal's clang + libc++) and Mac (Apple clang, universal): static
			// archives, built with the engine's own C++ runtime, and only POSIX underneath.
			PublicAdditionalLibraries.Add(Path.Combine(LibDir, "libramms_rtps_native.a"));
			PublicAdditionalLibraries.Add(Path.Combine(LibDir, "libespp_pc.a"));
			if (Target.Platform.IsInGroup(UnrealPlatformGroup.Linux))
			{
				PublicSystemLibraries.Add("pthread");
			}
		}
	}

	// The install must come from the sources the plugin pins (versions.txt) and from this
	// facade (its source hash): a stale library links but misbehaves, so refuse it here.
	private static void CheckInstall(string ThirdParty, string Installed)
	{
		Dictionary<string, string> Pinned = ReadKeyValues(Path.Combine(ThirdParty, "versions.txt"));
		Dictionary<string, string> Built = ReadKeyValues(Installed);

		string Value(Dictionary<string, string> D, string Key) => D.TryGetValue(Key, out string V) ? V : "(none)";
		bool Unpinned = Value(Built, "UNPINNED") == "1";

		// Other sources than the pins: allowed for an install built with build.ps1 -AllowUnpinned (a local
		// experiment, said so when it was built), as a warning.
		List<string> Unpinnable = new List<string>();
		foreach (string Key in new string[] { "ESPP_REF", "RAMMP_RTPS_REF" })
		{
			if (Value(Built, Key) != Value(Pinned, Key))
			{
				Unpinnable.Add(string.Format("{0} built {1}, pinned {2}", Key, Value(Built, Key), Value(Pinned, Key)));
			}
		}
		// A facade other than this one: never allowed, -AllowUnpinned or not. Its headers are compiled into this
		// module, so a library built from other facade sources disagrees with them.
		string Facade = FacadeHash(Path.Combine(ThirdParty, "ramms_rtps_native"));
		bool bFacadeStale = Value(Built, "FACADE_HASH") != Facade;

		if (Unpinnable.Count == 0 && !bFacadeStale)
		{
			return;
		}
		List<string> Problems = new List<string>(Unpinnable);
		if (bFacadeStale)
		{
			Problems.Add("ramms_rtps_native changed since it was built");
		}
		string Message = "RammsRtps: the native install is stale (" + string.Join("; ", Problems) + "). Run ThirdParty/build.ps1 -Platform " + Path.GetFileName(Path.GetDirectoryName(Installed)) + " (Windows) or ThirdParty/build.sh (macOS, Linux).";
		if (Unpinned && !bFacadeStale)
		{
			Console.WriteLine("Warning: " + Message);
			return;
		}
		throw new BuildException(Message);
	}

	private static Dictionary<string, string> ReadKeyValues(string File_)
	{
		Dictionary<string, string> Result = new Dictionary<string, string>();
		if (!File.Exists(File_))
		{
			return Result;
		}
		foreach (string Line in File.ReadAllLines(File_))
		{
			string Trimmed = Line.Trim();
			if (Trimmed.Length == 0 || Trimmed.StartsWith("#"))
			{
				continue;
			}
			int Eq = Trimmed.IndexOf('=');
			if (Eq > 0)
			{
				Result[Trimmed.Substring(0, Eq).Trim()] = Trimmed.Substring(Eq + 1).Trim();
			}
		}
		return Result;
	}

	// As ThirdParty/facade_hash.ps1: SHA-256 over every file under the facade, in ordinal order of
	// the '/'-separated relative path, each as its path, a newline, then its bytes.
	private static string FacadeHash(string FacadeDir)
	{
		string Root = Path.GetFullPath(FacadeDir).TrimEnd('\\', '/');
		// Hidden files included, nothing under a folder or named with a leading dot (.vs, .clang-format): as
		// facade_hash.ps1 does.
		List<string> Rels = Directory.GetFiles(Root, "*", SearchOption.AllDirectories)
			.Select(F => F.Substring(Root.Length + 1).Replace('\\', '/'))
			.Where(Rel => !Rel.Split('/').Any(Segment => Segment.StartsWith(".")))
			.ToList();
		Rels.Sort(StringComparer.Ordinal);
		using (MemoryStream Stream = new MemoryStream())
		{
			foreach (string Rel in Rels)
			{
				byte[] PathBytes = Encoding.UTF8.GetBytes(Rel + "\n");
				Stream.Write(PathBytes, 0, PathBytes.Length);
				byte[] Bytes = File.ReadAllBytes(Path.Combine(Root, Rel));
				Stream.Write(Bytes, 0, Bytes.Length);
			}
			using (SHA256 Sha = SHA256.Create())
			{
				byte[] Hash = Sha.ComputeHash(Stream.ToArray());
				return BitConverter.ToString(Hash).Replace("-", "").ToLowerInvariant();
			}
		}
	}
}
