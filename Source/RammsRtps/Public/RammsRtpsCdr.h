// Copyright (c) 2026 RAMMP. MIT License.

#pragma once

#include "CoreMinimal.h"
#include "RammsRtpsTypes.h"

/** The wire type a field is forced to (FRammsRtpsCdr::SetFieldWire), for widths Blueprint types lack. */
enum class ERammsRtpsWire : uint8
{
	Default,
	Bool,
	U8,
	I8,
	U16,
	I16,
	U32,
	I32,
	U64,
	I64,
	F32,
	F64,
};

/**
 * Encodes and decodes any Unreal struct (a C++ USTRUCT or a Blueprint user struct) as one CDR sample, the ROS 2 / DDS
 * wire format, by walking its properties in order. Every wire rule (alignment, string lengths, XCDR2 DHEADERs) comes
 * from espp's cdr stream layer through the native library: nothing here reimplements one.
 *
 * Property mapping:
 * - bool -> boolean; int8/uint8 (Byte, Blueprint enums), int16, uint16, int32 (Integer), uint32, int64 (Integer64),
 *   uint64, float, double (Blueprint's Float) -> the integer or floating type of the same width; an enum class -> its
 *   underlying type;
 * - FString, FName, FText -> string (UTF-8);
 * - a struct -> a nested struct (FVector and FQuat are geometry_msgs' Vector3/Point and Quaternion: doubles in order);
 * - TArray -> sequence; a C array (UPROPERTY() double X[36]) -> array;
 * - the wrappers FRammsRtpsUInt32 & co. -> their primitive.
 * Base-struct members come first. A property CDR has no form for (an object, a map, a set) fails the encode.
 *
 * A field can be forced to another wire type (SetFieldWire): a C++ int64 that is a uint32 on the wire, a double sent as
 * float32. Values outside the wire type's range fail the encode. The registrations are made at run time, since
 * UPROPERTY metadata does not survive packaging.
 *
 * Game thread, or any thread once registration is done (the registries are locked).
 */
struct RAMMSRTPS_API FRammsRtpsCdr
{
	/** Encode the Struct at Data as one CDR-encapsulated sample into Out. False, with the reason in Error, when a property has no CDR form, a value is outside its wire range, or the plugin was built without its native library. */
	static bool Encode(const UScriptStruct* Struct, const void* Data, ERammsRtpsCdrVersion Version, TArray<uint8>& Out, FString* Error = nullptr);

	/** Decode a CDR-encapsulated sample into Data, an initialized Struct. Members a shorter (older) sample lacks keep their values. False, with the reason, for bytes that do not decode as Struct. */
	static bool Decode(const UScriptStruct* Struct, void* Data, TConstArrayView<uint8> Bytes, FString* Error = nullptr);

	/** Whether every property of Struct has a CDR form, and the first that has none. */
	static bool CanEncode(const UScriptStruct* Struct, FString* Error = nullptr);

	/** Force Struct's field Field (declared by Struct itself) to Wire, for its value or, for an array, its elements. */
	static void SetFieldWire(const UScriptStruct* Struct, FName Field, ERammsRtpsWire Wire);

	/** Encode Struct as one primitive, its first property's value: FRammsRtpsUInt32 and the other wrappers. */
	static void SetLeafStruct(const UScriptStruct* Struct, ERammsRtpsWire Wire);

	/** Encode the TArray field Field (declared by Struct) as a fixed-length CDR array of Length elements, the form of a
	 *  C++ std::array / IDL T[N] (Blueprint has no fixed arrays): fewer elements are padded with defaults, more fail the
	 *  encode, and a decode yields exactly Length. */
	static void SetFieldFixedLength(const UScriptStruct* Struct, FName Field, int32 Length);
};

/**
 * Message structs and their DDS type names ("nav_msgs::msg::dds_::Odometry_"), so an endpoint given the struct knows
 * the type name, and its default topic. Registered at run time (generated structs register themselves).
 */
struct RAMMSRTPS_API FRammsRtpsMessageTypes
{
	/** Struct's DDS type name ("" when its topics use different ones: see RegisterTopic) and default topic. */
	static void Register(const UScriptStruct* Struct, const FString& TypeName, const FString& DefaultTopic = FString());

	/** Struct's DDS type on Topic (a DDS name, "rt/..."), for a message whose topics use different type names (RAMMP's
	 *  SeatCommand: its legacy and ROS topics). */
	static void RegisterTopic(const UScriptStruct* Struct, const FString& Topic, const FString& TypeName);

	/** The DDS type name for Struct on Topic: the topic's own when registered, else the struct's; "" when neither is
	 *  known (or the struct's topics differ and Topic is not one of them). */
	static FString GetTypeName(const UScriptStruct* Struct, const FString& Topic = FString());

	/** The registered default topic, or "". */
	static FString GetDefaultTopic(const UScriptStruct* Struct);
};

/**
 * Services by their request struct: the service's name ("/base/acquire_control"), base DDS type and response struct,
 * so a server or a call given only the request struct knows the rest. Registered at run time.
 */
struct RAMMSRTPS_API FRammsRtpsServiceTypes
{
	static void Register(UScriptStruct* Request, UScriptStruct* Response, const FString& Service, const FString& TypeName);

	/** The service Request belongs to. False when Request is not registered. */
	static bool Find(const UScriptStruct* Request, FString& OutService, FString& OutTypeName, UScriptStruct*& OutResponse);
};
