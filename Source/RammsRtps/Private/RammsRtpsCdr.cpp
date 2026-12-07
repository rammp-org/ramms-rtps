// Copyright (c) 2026 RAMMP. MIT License.
//
// FRammsRtpsCdr: Unreal's property reflection driving ramms_rtps::CdrWriter / CdrReader (espp's cdr stream layer).
// The walk makes, for each property, the calls cdr::serialize makes for the C++ type of the same shape; the
// conformance tests (Tests/RammsRtpsCdrTests.cpp) hold the bytes equal.

#include "RammsRtpsCdr.h"

#include "Misc/ScopeRWLock.h"
#include "RammsRtpsNative.h"
#include "UObject/EnumProperty.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

#include <cmath>
#include <limits>
#include <type_traits>

namespace
{
	// --- Registries ------------------------------------------------------------------------------------------------

	struct FRegistries
	{
		FRWLock													 Lock;
		TMap<TPair<const UScriptStruct*, FName>, ERammsRtpsWire> FieldWires;
		TMap<TPair<const UScriptStruct*, FName>, int32>			 FixedLengths;
		TMap<const UScriptStruct*, ERammsRtpsWire>				 LeafStructs;
		struct FMessage
		{
			FString TypeName;
			FString DefaultTopic;
		};
		TMap<const UScriptStruct*, FMessage>				Messages;
		TMap<TPair<const UScriptStruct*, FString>, FString> TopicTypes;
		struct FService
		{
			UScriptStruct* Response = nullptr;
			FString		   Name;
			FString		   TypeName;
		};
		TMap<const UScriptStruct*, FService> Services;
	};

	FRegistries& Registries()
	{
		static FRegistries Instance;
		return Instance;
	}

	ERammsRtpsWire FieldWire(const FProperty* Prop)
	{
		const UScriptStruct* Owner = Cast<UScriptStruct>(Prop->GetOwnerStruct());
		if (!Owner)
		{
			return ERammsRtpsWire::Default;
		}
		FRegistries&		  R = Registries();
		FReadScopeLock		  Lock(R.Lock);
		const ERammsRtpsWire* Wire = R.FieldWires.Find({ Owner, Prop->GetFName() });
		return Wire ? *Wire : ERammsRtpsWire::Default;
	}

	/** A TArray field registered as a fixed-length CDR array: its length, or 0. */
	int32 FixedLength(const FProperty* Prop)
	{
		const UScriptStruct* Owner = Cast<UScriptStruct>(Prop->GetOwnerStruct());
		if (!Owner || !Prop->IsA<FArrayProperty>())
		{
			return 0;
		}
		FRegistries&   R = Registries();
		FReadScopeLock Lock(R.Lock);
		const int32*   Length = R.FixedLengths.Find({ Owner, Prop->GetFName() });
		return Length ? *Length : 0;
	}

	ERammsRtpsWire LeafWire(const UScriptStruct* Struct)
	{
		FRegistries&		  R = Registries();
		FReadScopeLock		  Lock(R.Lock);
		const ERammsRtpsWire* Wire = R.LeafStructs.Find(Struct);
		return Wire ? *Wire : ERammsRtpsWire::Default;
	}

	/** The struct's properties in wire order: base-struct members first, then each derived struct's own. */
	TArray<const FProperty*> WireOrder(const UStruct* Struct)
	{
		TArray<const UStruct*> Chain;
		for (const UStruct* S = Struct; S; S = S->GetSuperStruct())
		{
			Chain.Insert(S, 0);
		}
		TArray<const FProperty*> Props;
		for (const UStruct* S : Chain)
		{
			for (TFieldIterator<FProperty> It(S, EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				Props.Add(*It);
			}
		}
		return Props;
	}

	/** The wire type a numeric or bool property has with no override. */
	ERammsRtpsWire NaturalWire(const FProperty* Prop)
	{
		if (Prop->IsA<FBoolProperty>())
		{
			return ERammsRtpsWire::Bool;
		}
		if (const FEnumProperty* Enum = CastField<FEnumProperty>(Prop))
		{
			return NaturalWire(Enum->GetUnderlyingProperty());
		}
		if (Prop->IsA<FInt8Property>())
		{
			return ERammsRtpsWire::I8;
		}
		if (Prop->IsA<FByteProperty>())
		{
			return ERammsRtpsWire::U8;
		}
		if (Prop->IsA<FInt16Property>())
		{
			return ERammsRtpsWire::I16;
		}
		if (Prop->IsA<FUInt16Property>())
		{
			return ERammsRtpsWire::U16;
		}
		if (Prop->IsA<FIntProperty>())
		{
			return ERammsRtpsWire::I32;
		}
		if (Prop->IsA<FUInt32Property>())
		{
			return ERammsRtpsWire::U32;
		}
		if (Prop->IsA<FInt64Property>())
		{
			return ERammsRtpsWire::I64;
		}
		if (Prop->IsA<FUInt64Property>())
		{
			return ERammsRtpsWire::U64;
		}
		if (Prop->IsA<FFloatProperty>())
		{
			return ERammsRtpsWire::F32;
		}
		if (Prop->IsA<FDoubleProperty>())
		{
			return ERammsRtpsWire::F64;
		}
		return ERammsRtpsWire::Default;
	}

	bool IsScalar(const FProperty* Prop)
	{
		return NaturalWire(Prop) != ERammsRtpsWire::Default;
	}

	/** A leaf wrapper struct's value property (its first). */
	const FProperty* LeafValue(const UScriptStruct* Struct)
	{
		TArray<const FProperty*> Props = WireOrder(Struct);
		return Props.Num() > 0 && IsScalar(Props[0]) ? Props[0] : nullptr;
	}

	/** Primitive-like for XCDR2's collection DHEADER rule: numbers, bools, enums, and the leaf wrappers. */
	bool IsPrimitiveElement(const FProperty* Prop)
	{
		if (IsScalar(Prop))
		{
			return true;
		}
		if (const FStructProperty* S = CastField<FStructProperty>(Prop))
		{
			return LeafWire(S->Struct) != ERammsRtpsWire::Default;
		}
		return false;
	}

	int32 WireSize(ERammsRtpsWire Wire)
	{
		switch (Wire)
		{
			case ERammsRtpsWire::Bool:
			case ERammsRtpsWire::U8:
			case ERammsRtpsWire::I8:
				return 1;
			case ERammsRtpsWire::U16:
			case ERammsRtpsWire::I16:
				return 2;
			case ERammsRtpsWire::U32:
			case ERammsRtpsWire::I32:
			case ERammsRtpsWire::F32:
				return 4;
			case ERammsRtpsWire::U64:
			case ERammsRtpsWire::I64:
			case ERammsRtpsWire::F64:
				return 8;
			default:
				return 1;
		}
	}

	FString Describe(const FProperty* Prop)
	{
		return FString::Printf(TEXT("%s (%s)"), *Prop->GetAuthoredName(), *Prop->GetCPPType());
	}

	/**
	 * The fewest bytes a value of Prop takes on the wire (alignment and DHEADERs left out, so a lower bound): what a
	 * sequence count is checked against before its elements are allocated, so a short, malformed sample cannot claim
	 * more elements than it could hold. A string or a sequence is its 4-byte length at least.
	 */
	int64 MinWireSize(const FProperty* Prop, ERammsRtpsWire Wire, int32 Depth)
	{
		if (Depth > 32)
		{
			return 1;
		}
		if (IsScalar(Prop))
		{
			return WireSize(Wire != ERammsRtpsWire::Default ? Wire : NaturalWire(Prop));
		}
		if (Prop->IsA<FStrProperty>() || Prop->IsA<FNameProperty>() || Prop->IsA<FTextProperty>())
		{
			return 4;
		}
		if (const FArrayProperty* A = CastField<FArrayProperty>(Prop))
		{
			const int32 Fixed = FixedLength(Prop);
			return Fixed > 0 ? Fixed * MinWireSize(A->Inner, Wire, Depth + 1) : 4;
		}
		if (const FStructProperty* S = CastField<FStructProperty>(Prop))
		{
			const ERammsRtpsWire Leaf = LeafWire(S->Struct);
			if (Leaf != ERammsRtpsWire::Default)
			{
				return WireSize(Leaf);
			}
			int64 Sum = 0;
			for (const FProperty* Member : WireOrder(S->Struct))
			{
				Sum += Member->ArrayDim * MinWireSize(Member, FieldWire(Member), Depth + 1);
			}
			return Sum;
		}
		return 1;
	}

	/** Whether Prop (with its wire override, if any) has a CDR form. */
	bool CheckProperty(const FProperty* Prop, FString& Error, int32 Depth);

	bool CheckStruct(const UScriptStruct* Struct, FString& Error, int32 Depth)
	{
		if (Depth > 32)
		{
			Error = FString::Printf(TEXT("%s nests too deep"), *Struct->GetName());
			return false;
		}
		if (LeafWire(Struct) != ERammsRtpsWire::Default)
		{
			if (!LeafValue(Struct))
			{
				Error = FString::Printf(TEXT("leaf struct %s has no numeric first property"), *Struct->GetName());
				return false;
			}
			return true;
		}
		const TArray<const FProperty*> Props = WireOrder(Struct);
		if (Props.IsEmpty())
		{
			// IDL has no empty struct (ROS gives an empty message a uint8 structure_needs_at_least_one_member), and in
			// XCDR1 a sequence of them would be a count with nothing after it, which no reader can bound.
			Error = FString::Printf(TEXT("%s has no members: an empty struct has no CDR form (add one, as ROS adds a uint8 to an empty message)"),
				*Struct->GetName());
			return false;
		}
		for (const FProperty* Prop : Props)
		{
			if (!CheckProperty(Prop, Error, Depth + 1))
			{
				return false;
			}
		}
		return true;
	}

	bool CheckProperty(const FProperty* Prop, FString& Error, int32 Depth)
	{
		if (IsScalar(Prop) || Prop->IsA<FStrProperty>() || Prop->IsA<FNameProperty>() || Prop->IsA<FTextProperty>())
		{
			return true;
		}
		if (const FStructProperty* S = CastField<FStructProperty>(Prop))
		{
			return CheckStruct(S->Struct, Error, Depth);
		}
		if (const FArrayProperty* A = CastField<FArrayProperty>(Prop))
		{
			return CheckProperty(A->Inner, Error, Depth);
		}
		Error = FString::Printf(TEXT("%s has no CDR form (objects, maps, sets and delegates are not sent)"), *Describe(Prop));
		return false;
	}
} // namespace

#if RAMMS_RTPS_WITH_NATIVE

namespace
{
	ramms_rtps::CdrPrimitive ToPrimitive(ERammsRtpsWire Wire)
	{
		switch (Wire)
		{
			case ERammsRtpsWire::I8:
				return ramms_rtps::CdrPrimitive::I8;
			case ERammsRtpsWire::U16:
				return ramms_rtps::CdrPrimitive::U16;
			case ERammsRtpsWire::I16:
				return ramms_rtps::CdrPrimitive::I16;
			case ERammsRtpsWire::U32:
				return ramms_rtps::CdrPrimitive::U32;
			case ERammsRtpsWire::I32:
				return ramms_rtps::CdrPrimitive::I32;
			case ERammsRtpsWire::U64:
				return ramms_rtps::CdrPrimitive::U64;
			case ERammsRtpsWire::I64:
				return ramms_rtps::CdrPrimitive::I64;
			case ERammsRtpsWire::F32:
				return ramms_rtps::CdrPrimitive::F32;
			case ERammsRtpsWire::F64:
				return ramms_rtps::CdrPrimitive::F64;
			case ERammsRtpsWire::U8:
			case ERammsRtpsWire::Bool:
			default:
				return ramms_rtps::CdrPrimitive::U8;
		}
	}

	/** A numeric (or bool) property's value at Addr, as both integer and floating forms. */
	struct FNumber
	{
		bool   bFloating = false;
		bool   bUnsigned = false;
		int64  Signed = 0;
		uint64 Unsigned = 0;
		double Floating = 0.0;
	};

	const FNumericProperty* NumericOf(const FProperty* Prop)
	{
		if (const FEnumProperty* Enum = CastField<FEnumProperty>(Prop))
		{
			return Enum->GetUnderlyingProperty();
		}
		return CastField<FNumericProperty>(Prop);
	}

	FNumber ReadNumber(const FProperty* Prop, const void* Addr)
	{
		FNumber N;
		if (const FBoolProperty* B = CastField<FBoolProperty>(Prop))
		{
			N.Signed = B->GetPropertyValue(Addr) ? 1 : 0;
			N.Unsigned = static_cast<uint64>(N.Signed);
			N.Floating = static_cast<double>(N.Signed);
			return N;
		}
		const FNumericProperty* Num = NumericOf(Prop);
		if (Num->IsFloatingPoint())
		{
			N.bFloating = true;
			N.Floating = Num->GetFloatingPointPropertyValue(Addr);
		}
		else if (Num->IsA<FUInt64Property>() || Num->IsA<FUInt32Property>() || Num->IsA<FUInt16Property>() || Num->IsA<FByteProperty>())
		{
			N.bUnsigned = true;
			N.Unsigned = Num->GetUnsignedIntPropertyValue(Addr);
		}
		else
		{
			N.Signed = Num->GetSignedIntPropertyValue(Addr);
		}
		return N;
	}

	/** Whether a floating value truncates into an integer type T without undefined behaviour: finite, and inside T's
	 *  range (below 2^digits, and for an unsigned type not below 0). */
	template <typename T>
	bool FloatingFits(double Value)
	{
		if (!FMath::IsFinite(Value))
		{
			return false;
		}
		const double Limit = std::ldexp(1.0, std::numeric_limits<T>::digits); // 2^digits: T's max is one below
		return Value < Limit && (std::is_signed_v<T> ? Value >= -Limit : Value >= 0.0);
	}

	/** False for a floating wire value an integer property cannot take (not finite, or past int64). */
	bool WriteNumber(const FProperty* Prop, void* Addr, int64 Signed, uint64 Unsigned, double Floating, bool bFloating, bool bUnsigned)
	{
		if (const FBoolProperty* B = CastField<FBoolProperty>(Prop))
		{
			B->SetPropertyValue(Addr, bFloating ? Floating != 0.0 : (bUnsigned ? Unsigned != 0 : Signed != 0));
			return true;
		}
		const FNumericProperty* Num = NumericOf(Prop);
		if (Num->IsFloatingPoint())
		{
			Num->SetFloatingPointPropertyValue(Addr, bFloating ? Floating : (bUnsigned ? static_cast<double>(Unsigned) : static_cast<double>(Signed)));
		}
		else if (bUnsigned)
		{
			Num->SetIntPropertyValue(Addr, Unsigned);
		}
		else if (bFloating)
		{
			if (!FloatingFits<int64>(Floating))
			{
				return false;
			}
			Num->SetIntPropertyValue(Addr, static_cast<int64>(Floating));
		}
		else
		{
			Num->SetIntPropertyValue(Addr, Signed);
		}
		return true;
	}

	template <typename T>
	bool InRange(const FNumber& N)
	{
		if (N.bFloating)
		{
			return FloatingFits<T>(N.Floating); // truncated toward zero, as long as it fits
		}
		if (N.bUnsigned)
		{
			return N.Unsigned <= static_cast<uint64>(TNumericLimits<T>::Max());
		}
		if constexpr (std::is_signed_v<T>)
		{
			return N.Signed >= static_cast<int64>(TNumericLimits<T>::Lowest()) && N.Signed <= static_cast<int64>(TNumericLimits<T>::Max());
		}
		else
		{
			return N.Signed >= 0 && static_cast<uint64>(N.Signed) <= static_cast<uint64>(TNumericLimits<T>::Max());
		}
	}

	template <typename T>
	T As(const FNumber& N)
	{
		if (N.bFloating)
		{
			// Out of range is refused by InRange (the encode fails); this only keeps the cast defined meanwhile.
			return FloatingFits<T>(N.Floating) ? static_cast<T>(N.Floating) : T(0);
		}
		return N.bUnsigned ? static_cast<T>(N.Unsigned) : static_cast<T>(N.Signed);
	}

	class FEncoder
	{
	public:
		explicit FEncoder(ERammsRtpsCdrVersion Version)
			: W(Version == ERammsRtpsCdrVersion::Xcdr2 ? ramms_rtps::CdrVersion::Xcdr2 : ramms_rtps::CdrVersion::Xcdr1)
		{
		}

		ramms_rtps::CdrWriter W;
		FString				  Error;

		bool Fail(const FString& Message)
		{
			if (Error.IsEmpty())
			{
				Error = Message;
			}
			W.fail(TCHAR_TO_UTF8(*Message));
			return false;
		}

		bool Scalar(const FProperty* Prop, const void* Addr, ERammsRtpsWire Wire)
		{
			const FNumber N = ReadNumber(Prop, Addr);
			if (Wire == ERammsRtpsWire::Default)
			{
				Wire = NaturalWire(Prop);
			}
			bool bOk = true;
			switch (Wire)
			{
				case ERammsRtpsWire::Bool:
					W.write_bool(N.bFloating ? N.Floating != 0.0 : (N.bUnsigned ? N.Unsigned != 0 : N.Signed != 0));
					break;
				case ERammsRtpsWire::U8:
					bOk = InRange<uint8>(N);
					W.write_u8(As<uint8>(N));
					break;
				case ERammsRtpsWire::I8:
					bOk = InRange<int8>(N);
					W.write_i8(As<int8>(N));
					break;
				case ERammsRtpsWire::U16:
					bOk = InRange<uint16>(N);
					W.write_u16(As<uint16>(N));
					break;
				case ERammsRtpsWire::I16:
					bOk = InRange<int16>(N);
					W.write_i16(As<int16>(N));
					break;
				case ERammsRtpsWire::U32:
					bOk = InRange<uint32>(N);
					W.write_u32(As<uint32>(N));
					break;
				case ERammsRtpsWire::I32:
					bOk = InRange<int32>(N);
					W.write_i32(As<int32>(N));
					break;
				case ERammsRtpsWire::U64:
					// An int64 holding a uint64 (Blueprint has no uint64) carries its bits: values from 2^63 read as
					// negative and go back out unchanged. A floating value goes out as its own (truncated) value.
					bOk = N.bFloating ? InRange<uint64>(N) : true;
					W.write_u64(N.bFloating ? As<uint64>(N) : (N.bUnsigned ? N.Unsigned : static_cast<uint64>(N.Signed)));
					break;
				case ERammsRtpsWire::I64:
					bOk = InRange<int64>(N);
					W.write_i64(As<int64>(N));
					break;
				case ERammsRtpsWire::F32:
					W.write_f32(N.bFloating ? static_cast<float>(N.Floating) : (N.bUnsigned ? static_cast<float>(N.Unsigned) : static_cast<float>(N.Signed)));
					break;
				case ERammsRtpsWire::F64:
					W.write_f64(N.bFloating ? N.Floating : (N.bUnsigned ? static_cast<double>(N.Unsigned) : static_cast<double>(N.Signed)));
					break;
				default:
					return Fail(FString::Printf(TEXT("%s is not a number"), *Describe(Prop)));
			}
			if (!bOk)
			{
				return Fail(FString::Printf(TEXT("%s: the value does not fit its wire type"), *Describe(Prop)));
			}
			return true;
		}

		bool Value(const FProperty* Prop, const void* Addr, ERammsRtpsWire Wire, int32 Depth)
		{
			if (IsScalar(Prop))
			{
				return Scalar(Prop, Addr, Wire);
			}
			if (const FStrProperty* Str = CastField<FStrProperty>(Prop))
			{
				const FTCHARToUTF8 Utf8(*Str->GetPropertyValue(Addr));
				W.write_string(std::string_view(Utf8.Get(), Utf8.Length()));
				return true;
			}
			if (const FNameProperty* Name = CastField<FNameProperty>(Prop))
			{
				const FTCHARToUTF8 Utf8(*Name->GetPropertyValue(Addr).ToString());
				W.write_string(std::string_view(Utf8.Get(), Utf8.Length()));
				return true;
			}
			if (const FTextProperty* Text = CastField<FTextProperty>(Prop))
			{
				const FTCHARToUTF8 Utf8(*Text->GetPropertyValue(Addr).ToString());
				W.write_string(std::string_view(Utf8.Get(), Utf8.Length()));
				return true;
			}
			if (const FStructProperty* S = CastField<FStructProperty>(Prop))
			{
				return Struct(S->Struct, Addr, Depth + 1);
			}
			if (const FArrayProperty* A = CastField<FArrayProperty>(Prop))
			{
				FScriptArrayHelper Array(A, Addr);
				const int32		   Count = Array.Num();
				const int32		   Fixed = FixedLength(Prop);
				if (Fixed > 0 && Count > Fixed)
				{
					return Fail(FString::Printf(TEXT("%s has %d elements; its wire array holds %d"), *Describe(Prop), Count, Fixed));
				}
				if (Fixed > 0)
				{
					W.begin_array(IsPrimitiveElement(A->Inner));
				}
				else
				{
					W.begin_sequence(static_cast<uint32_t>(Count), IsPrimitiveElement(A->Inner));
				}
				const ERammsRtpsWire ElementWire = Wire != ERammsRtpsWire::Default ? Wire : NaturalWire(A->Inner);
				const bool			 bBulk = Count > 0 && Wire == ERammsRtpsWire::Default && ElementWire != ERammsRtpsWire::Default && ElementWire != ERammsRtpsWire::Bool
					&& !A->Inner->IsA<FEnumProperty>() && A->Inner->GetElementSize() == WireSize(ElementWire);
				if (bBulk)
				{
					W.write_primitives(Array.GetRawPtr(0), static_cast<std::size_t>(Count), ToPrimitive(ElementWire));
				}
				else
				{
					for (int32 I = 0; I < Count && W.ok(); ++I)
					{
						if (!Value(A->Inner, Array.GetRawPtr(I), Wire, Depth))
						{
							return false;
						}
					}
				}
				if (Fixed > 0)
				{
					// Pad a short array with default elements up to the wire array's length.
					if (Count < Fixed)
					{
						TArray<uint8, TAlignedHeapAllocator<16>> Element;
						Element.SetNumZeroed(A->Inner->GetElementSize());
						A->Inner->InitializeValue(Element.GetData());
						for (int32 I = Count; I < Fixed && W.ok(); ++I)
						{
							if (!Value(A->Inner, Element.GetData(), Wire, Depth))
							{
								A->Inner->DestroyValue(Element.GetData());
								return false;
							}
						}
						A->Inner->DestroyValue(Element.GetData());
					}
					W.end_array();
				}
				else
				{
					W.end_sequence();
				}
				return W.ok() || Fail(UTF8_TO_TCHAR(W.error().c_str()));
			}
			return Fail(FString::Printf(TEXT("%s has no CDR form"), *Describe(Prop)));
		}

		bool Struct(const UScriptStruct* Type, const void* Data, int32 Depth)
		{
			if (Depth > 32)
			{
				return Fail(FString::Printf(TEXT("%s nests too deep"), *Type->GetName()));
			}
			const ERammsRtpsWire Leaf = LeafWire(Type);
			if (Leaf != ERammsRtpsWire::Default)
			{
				const FProperty* Inner = LeafValue(Type);
				if (!Inner)
				{
					return Fail(FString::Printf(TEXT("leaf struct %s has no numeric first property"), *Type->GetName()));
				}
				return Scalar(Inner, Inner->ContainerPtrToValuePtr<void>(Data), Leaf);
			}
			const TArray<const FProperty*> Props = WireOrder(Type);
			if (Props.IsEmpty())
			{
				return Fail(FString::Printf(TEXT("%s has no members: an empty struct has no CDR form"), *Type->GetName()));
			}
			W.begin_struct();
			for (const FProperty* Prop : Props)
			{
				const ERammsRtpsWire Wire = FieldWire(Prop);
				if (Prop->ArrayDim > 1)
				{
					W.begin_array(IsPrimitiveElement(Prop));
					for (int32 I = 0; I < Prop->ArrayDim; ++I)
					{
						if (!Value(Prop, Prop->ContainerPtrToValuePtr<void>(Data, I), Wire, Depth))
						{
							return false;
						}
					}
					W.end_array();
				}
				else if (!Value(Prop, Prop->ContainerPtrToValuePtr<void>(Data), Wire, Depth))
				{
					return false;
				}
			}
			W.end_struct();
			return W.ok() || Fail(UTF8_TO_TCHAR(W.error().c_str()));
		}
	};

	class FDecoder
	{
	public:
		FDecoder(const uint8* Data, int32 Size)
			: R(Data, static_cast<std::size_t>(Size))
		{
		}

		ramms_rtps::CdrReader R;
		FString				  Error;

		bool Fail(const FString& Message)
		{
			if (Error.IsEmpty())
			{
				Error = Message;
			}
			R.fail(TCHAR_TO_UTF8(*Message));
			return false;
		}

		bool Check()
		{
			return R.ok() || Fail(UTF8_TO_TCHAR(R.error().c_str()));
		}

		bool Scalar(const FProperty* Prop, void* Addr, ERammsRtpsWire Wire)
		{
			if (Wire == ERammsRtpsWire::Default)
			{
				Wire = NaturalWire(Prop);
			}
			switch (Wire)
			{
				case ERammsRtpsWire::Bool:
					WriteNumber(Prop, Addr, R.read_bool() ? 1 : 0, 0, 0.0, false, false);
					break;
				case ERammsRtpsWire::U8:
					WriteNumber(Prop, Addr, 0, R.read_u8(), 0.0, false, true);
					break;
				case ERammsRtpsWire::I8:
					WriteNumber(Prop, Addr, R.read_i8(), 0, 0.0, false, false);
					break;
				case ERammsRtpsWire::U16:
					WriteNumber(Prop, Addr, 0, R.read_u16(), 0.0, false, true);
					break;
				case ERammsRtpsWire::I16:
					WriteNumber(Prop, Addr, R.read_i16(), 0, 0.0, false, false);
					break;
				case ERammsRtpsWire::U32:
					WriteNumber(Prop, Addr, 0, R.read_u32(), 0.0, false, true);
					break;
				case ERammsRtpsWire::I32:
					WriteNumber(Prop, Addr, R.read_i32(), 0, 0.0, false, false);
					break;
				case ERammsRtpsWire::U64:
					WriteNumber(Prop, Addr, 0, R.read_u64(), 0.0, false, true);
					break;
				case ERammsRtpsWire::I64:
					WriteNumber(Prop, Addr, R.read_i64(), 0, 0.0, false, false);
					break;
				case ERammsRtpsWire::F32:
					if (!WriteNumber(Prop, Addr, 0, 0, static_cast<double>(R.read_f32()), true, false))
					{
						return Fail(FString::Printf(TEXT("%s: the float on the wire does not fit an integer"), *Describe(Prop)));
					}
					break;
				case ERammsRtpsWire::F64:
					if (!WriteNumber(Prop, Addr, 0, 0, R.read_f64(), true, false))
					{
						return Fail(FString::Printf(TEXT("%s: the double on the wire does not fit an integer"), *Describe(Prop)));
					}
					break;
				default:
					return Fail(FString::Printf(TEXT("%s is not a number"), *Describe(Prop)));
			}
			return Check();
		}

		bool Value(const FProperty* Prop, void* Addr, ERammsRtpsWire Wire, int32 Depth)
		{
			if (IsScalar(Prop))
			{
				return Scalar(Prop, Addr, Wire);
			}
			if (Prop->IsA<FStrProperty>() || Prop->IsA<FNameProperty>() || Prop->IsA<FTextProperty>())
			{
				const std::string Utf8 = R.read_string();
				if (!Check())
				{
					return false;
				}
				const FUTF8ToTCHAR Converted(Utf8.data(), static_cast<int32>(Utf8.size()));
				const FString	   Value(Converted.Length(), Converted.Get());
				if (const FStrProperty* Str = CastField<FStrProperty>(Prop))
				{
					Str->SetPropertyValue(Addr, Value);
				}
				else if (const FNameProperty* Name = CastField<FNameProperty>(Prop))
				{
					Name->SetPropertyValue(Addr, FName(*Value));
				}
				else
				{
					CastField<FTextProperty>(Prop)->SetPropertyValue(Addr, FText::FromString(Value));
				}
				return true;
			}
			if (const FStructProperty* S = CastField<FStructProperty>(Prop))
			{
				return Struct(S->Struct, Addr, Depth + 1);
			}
			if (const FArrayProperty* A = CastField<FArrayProperty>(Prop))
			{
				const bool			 bPrimitive = IsPrimitiveElement(A->Inner);
				const ERammsRtpsWire ElementWire = Wire != ERammsRtpsWire::Default ? Wire : NaturalWire(A->Inner);
				// Each element's fewest bytes: a count the bytes left cannot hold is refused before anything is allocated.
				const std::size_t MinSize = bPrimitive ? static_cast<std::size_t>(WireSize(ElementWire)) : static_cast<std::size_t>(FMath::Max<int64>(1, MinWireSize(A->Inner, Wire, 0)));
				const int32		  Fixed = FixedLength(Prop);
				uint32_t		  Count = 0;
				if (Fixed > 0)
				{
					R.begin_array(bPrimitive);
					Count = static_cast<uint32_t>(Fixed);
				}
				else
				{
					Count = R.begin_sequence(bPrimitive, MinSize);
				}
				if (!Check())
				{
					return false;
				}
				FScriptArrayHelper Array(A, Addr);
				Array.EmptyAndAddValues(static_cast<int32>(Count));
				const bool bBulk = Count > 0 && Wire == ERammsRtpsWire::Default && ElementWire != ERammsRtpsWire::Default && ElementWire != ERammsRtpsWire::Bool
					&& !A->Inner->IsA<FEnumProperty>() && A->Inner->GetElementSize() == WireSize(ElementWire);
				if (bBulk)
				{
					R.read_primitives(Array.GetRawPtr(0), Count, ToPrimitive(ElementWire));
				}
				else
				{
					for (uint32_t I = 0; I < Count; ++I)
					{
						if (!Value(A->Inner, Array.GetRawPtr(static_cast<int32>(I)), Wire, Depth))
						{
							return false;
						}
					}
				}
				if (Fixed > 0)
				{
					R.end_array();
				}
				else
				{
					R.end_sequence();
				}
				return Check();
			}
			return Fail(FString::Printf(TEXT("%s has no CDR form"), *Describe(Prop)));
		}

		bool Struct(const UScriptStruct* Type, void* Data, int32 Depth)
		{
			if (Depth > 32)
			{
				return Fail(FString::Printf(TEXT("%s nests too deep"), *Type->GetName()));
			}
			const ERammsRtpsWire Leaf = LeafWire(Type);
			if (Leaf != ERammsRtpsWire::Default)
			{
				const FProperty* Inner = LeafValue(Type);
				if (!Inner)
				{
					return Fail(FString::Printf(TEXT("leaf struct %s has no numeric first property"), *Type->GetName()));
				}
				return Scalar(Inner, Inner->ContainerPtrToValuePtr<void>(Data), Leaf);
			}
			R.begin_struct();
			for (const FProperty* Prop : WireOrder(Type))
			{
				// An older peer's (shorter) version of the type ends here: the rest keep their values.
				if (!R.member_available())
				{
					break;
				}
				const ERammsRtpsWire Wire = FieldWire(Prop);
				if (Prop->ArrayDim > 1)
				{
					R.begin_array(IsPrimitiveElement(Prop));
					for (int32 I = 0; I < Prop->ArrayDim; ++I)
					{
						if (!Value(Prop, Prop->ContainerPtrToValuePtr<void>(Data, I), Wire, Depth))
						{
							return false;
						}
					}
					R.end_array();
				}
				else if (!Value(Prop, Prop->ContainerPtrToValuePtr<void>(Data), Wire, Depth))
				{
					return false;
				}
			}
			R.end_struct();
			return Check();
		}
	};
} // namespace

#endif // RAMMS_RTPS_WITH_NATIVE

bool FRammsRtpsCdr::Encode(const UScriptStruct* Struct, const void* Data, ERammsRtpsCdrVersion Version, TArray<uint8>& Out, FString* Error)
{
	Out.Reset();
	if (!Struct || !Data)
	{
		if (Error)
		{
			*Error = TEXT("no struct to encode");
		}
		return false;
	}
#if RAMMS_RTPS_WITH_NATIVE
	FEncoder Encoder(Version);
	if (!Encoder.Struct(Struct, Data, 0) || !Encoder.W.ok())
	{
		if (Error)
		{
			*Error = Encoder.Error.IsEmpty() ? FString(UTF8_TO_TCHAR(Encoder.W.error().c_str())) : Encoder.Error;
		}
		return false;
	}
	const std::vector<uint8_t> Bytes = Encoder.W.take();
	Out.Append(Bytes.data(), static_cast<int32>(Bytes.size()));
	return true;
#else
	if (Error)
	{
		*Error = TEXT("RammsRtps was built without its native library (run ThirdParty/build.ps1)");
	}
	return false;
#endif
}

bool FRammsRtpsCdr::Decode(const UScriptStruct* Struct, void* Data, TConstArrayView<uint8> Bytes, FString* Error)
{
	if (!Struct || !Data)
	{
		if (Error)
		{
			*Error = TEXT("no struct to decode into");
		}
		return false;
	}
#if RAMMS_RTPS_WITH_NATIVE
	FDecoder Decoder(Bytes.GetData(), Bytes.Num());
	if (!Decoder.Struct(Struct, Data, 0) || !Decoder.R.ok())
	{
		if (Error)
		{
			*Error = Decoder.Error.IsEmpty() ? FString(UTF8_TO_TCHAR(Decoder.R.error().c_str())) : Decoder.Error;
		}
		return false;
	}
	return true;
#else
	if (Error)
	{
		*Error = TEXT("RammsRtps was built without its native library (run ThirdParty/build.ps1)");
	}
	return false;
#endif
}

bool FRammsRtpsCdr::CanEncode(const UScriptStruct* Struct, FString* Error)
{
	FString	   Why;
	const bool bOk = Struct && CheckStruct(Struct, Why, 0);
	if (!bOk && Error)
	{
		*Error = Struct ? Why : TEXT("no struct");
	}
	return bOk;
}

void FRammsRtpsCdr::SetFieldWire(const UScriptStruct* Struct, FName Field, ERammsRtpsWire Wire)
{
	FRegistries&	R = Registries();
	FWriteScopeLock Lock(R.Lock);
	R.FieldWires.Add({ Struct, Field }, Wire);
}

void FRammsRtpsCdr::SetLeafStruct(const UScriptStruct* Struct, ERammsRtpsWire Wire)
{
	FRegistries&	R = Registries();
	FWriteScopeLock Lock(R.Lock);
	R.LeafStructs.Add(Struct, Wire);
}

void FRammsRtpsCdr::SetFieldFixedLength(const UScriptStruct* Struct, FName Field, int32 Length)
{
	FRegistries&	R = Registries();
	FWriteScopeLock Lock(R.Lock);
	if (Length > 0)
	{
		R.FixedLengths.Add({ Struct, Field }, Length);
	}
	else
	{
		R.FixedLengths.Remove({ Struct, Field });
	}
}

void FRammsRtpsMessageTypes::Register(const UScriptStruct* Struct, const FString& TypeName, const FString& DefaultTopic)
{
	FRegistries&	R = Registries();
	FWriteScopeLock Lock(R.Lock);
	R.Messages.Add(Struct, { TypeName, DefaultTopic });
}

void FRammsRtpsMessageTypes::RegisterTopic(const UScriptStruct* Struct, const FString& Topic, const FString& TypeName)
{
	FRegistries&	R = Registries();
	FWriteScopeLock Lock(R.Lock);
	R.TopicTypes.Add({ Struct, Topic }, TypeName);
}

FString FRammsRtpsMessageTypes::GetTypeName(const UScriptStruct* Struct, const FString& Topic)
{
	FRegistries&   R = Registries();
	FReadScopeLock Lock(R.Lock);
	if (!Topic.IsEmpty())
	{
		if (const FString* OnTopic = R.TopicTypes.Find({ Struct, Topic }))
		{
			return *OnTopic;
		}
	}
	const FRegistries::FMessage* M = R.Messages.Find(Struct);
	return M ? M->TypeName : FString();
}

FString FRammsRtpsMessageTypes::GetDefaultTopic(const UScriptStruct* Struct)
{
	FRegistries&				 R = Registries();
	FReadScopeLock				 Lock(R.Lock);
	const FRegistries::FMessage* M = R.Messages.Find(Struct);
	return M ? M->DefaultTopic : FString();
}

void FRammsRtpsServiceTypes::Register(UScriptStruct* Request, UScriptStruct* Response, const FString& Service, const FString& TypeName)
{
	FRegistries&	R = Registries();
	FWriteScopeLock Lock(R.Lock);
	R.Services.Add(Request, { Response, Service, TypeName });
}

bool FRammsRtpsServiceTypes::Find(const UScriptStruct* Request, FString& OutService, FString& OutTypeName, UScriptStruct*& OutResponse)
{
	FRegistries&				 R = Registries();
	FReadScopeLock				 Lock(R.Lock);
	const FRegistries::FService* S = R.Services.Find(Request);
	if (!S)
	{
		return false;
	}
	OutService = S->Name;
	OutTypeName = S->TypeName;
	OutResponse = S->Response;
	return true;
}
