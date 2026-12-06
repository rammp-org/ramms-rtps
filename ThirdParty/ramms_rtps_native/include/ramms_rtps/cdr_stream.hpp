// ramms_rtps: write and read one CDR sample field by field, for code that knows its
// message's layout only at run time (Unreal's reflection, a Blueprint struct).
//
// Every wire rule comes from espp's cdr stream layer (cdr::basic_writer / cdr::reader),
// wrapped here so this header stays plain C++20 with no espp include:
// - the 4-byte encapsulation header, and alignment counted from the byte after it;
// - XCDR1 aligns 8-byte primitives to 8, XCDR2 caps alignment at 4;
// - a string is a uint32 length that counts its NUL, the bytes, then the NUL;
// - a sequence is a uint32 element count, then the elements; an array has no count;
// - under XCDR2 every struct is appendable (cdr's default) and carries a DHEADER (its
//   byte length), and so does every collection of non-primitive elements.
//
// Callers make the calls cdr::serialize<V>() makes for the same type, in the same order;
// the conformance tests hold the two byte for byte.
//
// Errors latch: after the first failure (a reader running out of bytes, a bad DHEADER, a
// string without its NUL) every call is a no-op returning zero, and ok() is false.

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ramms_rtps {

/// The CDR representation: XCDR1 is what ROS 2 (Fast DDS, Cyclone DDS) and the RAMMP
/// robots speak; XCDR2 is DDS-XTypes' newer one.
enum class CdrVersion : uint8_t { Xcdr1, Xcdr2 };

/// The element kinds a bulk array call takes: fixed-width little-endian primitives.
enum class CdrPrimitive : uint8_t { U8, I8, U16, I16, U32, I32, U64, I64, F32, F64 };

/// Bytes per element of a CdrPrimitive.
std::size_t cdr_primitive_size(CdrPrimitive kind);

/// Writes one encapsulated sample (little-endian, the encapsulation header first).
class CdrWriter {
public:
  explicit CdrWriter(CdrVersion version = CdrVersion::Xcdr1);
  ~CdrWriter();
  CdrWriter(const CdrWriter &) = delete;
  CdrWriter &operator=(const CdrWriter &) = delete;

  CdrVersion version() const;

  void write_bool(bool value);
  void write_u8(uint8_t value);
  void write_i8(int8_t value);
  void write_u16(uint16_t value);
  void write_i16(int16_t value);
  void write_u32(uint32_t value);
  void write_i32(int32_t value);
  void write_u64(uint64_t value);
  void write_i64(int64_t value);
  void write_f32(float value);
  void write_f64(double value);
  /// UTF-8 bytes, without a NUL (one is added).
  void write_string(std::string_view utf8);
  /// `count` elements of `kind`, contiguous and little-endian at `data`: the bytes
  /// element-by-element writes would produce, in one copy.
  void write_primitives(const void *data, std::size_t count, CdrPrimitive kind);

  /// A struct's members follow until end_struct(): a DHEADER under XCDR2.
  void begin_struct();
  void end_struct();
  /// A sequence: `count` elements follow until end_sequence(). `primitive_elements`:
  /// numbers, bools or enums (XCDR2 puts a DHEADER before the others).
  void begin_sequence(uint32_t count, bool primitive_elements);
  void end_sequence();
  /// A fixed-length array: its elements follow until end_array(), with no count.
  void begin_array(bool primitive_elements);
  void end_array();

  /// Fail the sample with a message (a value out of its wire range, say): latched like
  /// the writer's own errors.
  void fail(std::string message);

  bool ok() const;
  /// Why ok() is false ("" while it is true).
  const std::string &error() const;
  /// The encapsulated sample so far (header included).
  const std::vector<uint8_t> &bytes() const;
  /// Move the encapsulated sample out; the writer is then spent.
  std::vector<uint8_t> take();

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// Reads one encapsulated sample. The version, the byte order and whether the top-level
/// struct is delimited come from the encapsulation header.
class CdrReader {
public:
  /// `data` must stay valid while the reader is used.
  CdrReader(const uint8_t *data, std::size_t size);
  ~CdrReader();
  CdrReader(const CdrReader &) = delete;
  CdrReader &operator=(const CdrReader &) = delete;

  CdrVersion version() const;

  bool read_bool();
  uint8_t read_u8();
  int8_t read_i8();
  uint16_t read_u16();
  int16_t read_i16();
  uint32_t read_u32();
  int32_t read_i32();
  uint64_t read_u64();
  int64_t read_i64();
  float read_f32();
  double read_f64();
  std::string read_string();
  /// `count` elements of `kind` into `out` (host order).
  void read_primitives(void *out, std::size_t count, CdrPrimitive kind);

  void begin_struct();
  /// False once a delimited struct's bytes are used up: an older peer's version of the
  /// type ended there, and the remaining members keep their defaults.
  bool member_available() const;
  /// Skips members a newer peer appended (XCDR2).
  void end_struct();
  /// The element count. Fails (ok() false, 0 returned) when the count cannot fit in the
  /// bytes left, at `min_element_size` bytes each at least, so a corrupt count cannot
  /// ask for a huge allocation.
  uint32_t begin_sequence(bool primitive_elements, std::size_t min_element_size = 1);
  void end_sequence();
  void begin_array(bool primitive_elements);
  void end_array();

  void fail(std::string message);
  bool ok() const;
  const std::string &error() const;
  /// Bytes not yet read.
  std::size_t remaining() const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// A rammp-rtps message encoded by espp's cdr (cdr::serialize<V>), the reference the
/// field-by-field writer is held to. Instantiated for the messages the library is built
/// with (see participant.hpp); empty on failure.
template <class Msg> std::vector<uint8_t> encode(const Msg &msg, CdrVersion version);

/// The reverse, by cdr::deserialize. False when the bytes do not decode as Msg.
template <class Msg> bool decode(const uint8_t *data, std::size_t size, Msg &out);

/// The rammp-rtps types the library is built with ("rammp::Odometry", ...): its messages
/// and its services' request and response types.
std::vector<std::string> type_names();

/// One sample of the named type with every member pseudo-random (from `seed`), encoded by
/// cdr::serialize: for conformance tests of code that maps the type some other way. Empty
/// for an unknown name.
std::vector<uint8_t> random_sample(const std::string &cpp_name, uint32_t seed, CdrVersion version);

} // namespace ramms_rtps
