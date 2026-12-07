// CdrWriter / CdrReader over espp's cdr stream layer (cdr::basic_writer, cdr::reader) and
// its codec's string rules. See cdr_stream.hpp for the wire rules they keep.

#include "ramms_rtps/cdr_stream.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstring>
#include <optional>
#include <span>
#include <utility>

#include "cdr.hpp"

static_assert(std::endian::native == std::endian::little,
              "the bulk primitive copies assume a little-endian host, as Unreal's targets are");

namespace ramms_rtps {

std::size_t cdr_primitive_size(CdrPrimitive kind) {
  switch (kind) {
  case CdrPrimitive::U8:
  case CdrPrimitive::I8:
    return 1;
  case CdrPrimitive::U16:
  case CdrPrimitive::I16:
    return 2;
  case CdrPrimitive::U32:
  case CdrPrimitive::I32:
  case CdrPrimitive::F32:
    return 4;
  case CdrPrimitive::U64:
  case CdrPrimitive::I64:
  case CdrPrimitive::F64:
  default:
    return 8;
  }
}

namespace {

// The encapsulation identifiers written: XCDR1 is plain CDR, little-endian (0x0001);
// XCDR2 is DELIMIT_CDR2, little-endian (0x0009), as cdr::serialize<xcdr2> writes for an
// appendable struct, cdr's default extensibility.
constexpr std::array<std::byte, 4> kXcdr1Header{std::byte{0x00}, std::byte{0x01}, std::byte{0},
                                                std::byte{0}};
constexpr std::array<std::byte, 4> kXcdr2Header{std::byte{0x00}, std::byte{0x09}, std::byte{0},
                                                std::byte{0}};

// A collection or struct opened by begin_*: the DHEADER slot it owns, if any.
constexpr std::size_t kNoDheader = static_cast<std::size_t>(-1);

std::string describe(const cdr::error &e) {
  std::string what;
  switch (e.code) {
  case cdr::errc::out_of_bounds:
    what = "out of bounds";
    break;
  case cdr::errc::bad_encapsulation:
    what = "bad encapsulation";
    break;
  case cdr::errc::bad_dheader:
    what = "bad DHEADER";
    break;
  case cdr::errc::invalid_string:
    what = "invalid string";
    break;
  default:
    what = "cdr error " + std::to_string(static_cast<int>(e.code));
    break;
  }
  return what + " at byte " + std::to_string(e.offset);
}

} // namespace

// ---------------------------------------------------------------------------------------
// Writer
// ---------------------------------------------------------------------------------------

struct CdrWriter::Impl {
  using W1 = cdr::basic_writer<cdr::xcdr1, cdr::vector_sink>;
  using W2 = cdr::basic_writer<cdr::xcdr2, cdr::vector_sink>;

  CdrVersion version;
  std::vector<std::byte> out;
  cdr::vector_sink sink{&out};
  // Constructed after the header is in `out`: the writer's alignment origin is the sink's
  // size when it is made, the first byte after the encapsulation header.
  std::optional<W1> w1;
  std::optional<W2> w2;
  std::vector<std::size_t> open; // DHEADER slots (absolute offsets) or kNoDheader
  std::string error;
  std::vector<uint8_t> bytes_view;

  explicit Impl(CdrVersion v)
      : version(v) {
    const auto &header = v == CdrVersion::Xcdr1 ? kXcdr1Header : kXcdr2Header;
    out.insert(out.end(), header.begin(), header.end());
    if (v == CdrVersion::Xcdr1) {
      w1.emplace(sink, std::endian::little);
    } else {
      w2.emplace(sink, std::endian::little);
    }
  }

  template <class F> void with(F &&f) {
    if (!error.empty()) {
      return;
    }
    if (w1) {
      f(*w1);
    } else {
      f(*w2);
    }
    const bool writer_ok = w1 ? w1->ok() : w2->ok();
    if (!writer_ok && error.empty()) {
      error = "the writer failed";
    }
  }

  void open_dheader(bool delimited) {
    if (!delimited || !w2) {
      open.push_back(kNoDheader);
      return;
    }
    std::size_t abs = kNoDheader;
    with([&](auto &w) { abs = w.begin_dheader().abs; });
    open.push_back(abs);
  }

  void close() {
    if (open.empty()) {
      if (error.empty()) {
        error = "end_* without a matching begin_*";
      }
      return;
    }
    const std::size_t abs = open.back();
    open.pop_back();
    if (abs != kNoDheader && w2) {
      with([&](auto &w) {
        using Slot = typename std::remove_reference_t<decltype(w)>::dheader_slot;
        w.end_dheader(Slot{abs});
      });
    }
  }
};

CdrWriter::CdrWriter(CdrVersion version)
    : impl_(std::make_unique<Impl>(version)) {}
CdrWriter::~CdrWriter() = default;

CdrVersion CdrWriter::version() const { return impl_->version; }

void CdrWriter::write_bool(bool value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}
void CdrWriter::write_u8(uint8_t value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}
void CdrWriter::write_i8(int8_t value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}
void CdrWriter::write_u16(uint16_t value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}
void CdrWriter::write_i16(int16_t value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}
void CdrWriter::write_u32(uint32_t value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}
void CdrWriter::write_i32(int32_t value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}
void CdrWriter::write_u64(uint64_t value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}
void CdrWriter::write_i64(int64_t value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}
void CdrWriter::write_f32(float value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}
void CdrWriter::write_f64(double value) {
  impl_->with([&](auto &w) { cdr::codec::write(w, value); });
}

void CdrWriter::write_string(std::string_view utf8) {
  impl_->with([&](auto &w) { cdr::codec::write_string(w, utf8); });
}

void CdrWriter::write_primitives(const void *data, std::size_t count, CdrPrimitive kind) {
  if (count == 0) {
    return; // no alignment either: an empty run writes nothing, as element-wise writes would
  }
  const std::size_t size = cdr_primitive_size(kind);
  impl_->with([&](auto &w) {
    // Contiguous elements of a power-of-two size stay aligned once the first one is, so
    // one align and one copy give the element-wise bytes.
    w.align(size);
    w.write_bytes(std::span<const std::byte>(static_cast<const std::byte *>(data), count * size));
  });
}

void CdrWriter::begin_struct() { impl_->open_dheader(true); }
void CdrWriter::end_struct() { impl_->close(); }

void CdrWriter::begin_sequence(uint32_t count, bool primitive_elements) {
  impl_->open_dheader(!primitive_elements);
  impl_->with([&](auto &w) { w.template write<uint32_t>(count); });
}
void CdrWriter::end_sequence() { impl_->close(); }

void CdrWriter::begin_array(bool primitive_elements) { impl_->open_dheader(!primitive_elements); }
void CdrWriter::end_array() { impl_->close(); }

void CdrWriter::fail(std::string message) {
  if (impl_->error.empty()) {
    impl_->error = message.empty() ? std::string("failed") : std::move(message);
  }
}

bool CdrWriter::ok() const { return impl_->error.empty(); }
const std::string &CdrWriter::error() const { return impl_->error; }

const std::vector<uint8_t> &CdrWriter::bytes() const {
  auto &view = impl_->bytes_view;
  view.resize(impl_->out.size());
  std::memcpy(view.data(), impl_->out.data(), impl_->out.size());
  return view;
}

std::vector<uint8_t> CdrWriter::take() {
  std::vector<uint8_t> result(impl_->out.size());
  std::memcpy(result.data(), impl_->out.data(), impl_->out.size());
  impl_->out.clear();
  return result;
}

// ---------------------------------------------------------------------------------------
// Reader
// ---------------------------------------------------------------------------------------

struct CdrReader::Impl {
  CdrVersion version{CdrVersion::Xcdr1};
  std::endian source{std::endian::little};
  // XCDR2 with a DELIMIT_CDR2 header: structs are appendable (DHEADERs). PLAIN_CDR2 (a
  // final top-level type): no DHEADERs on structs, and nested types are taken as final too.
  // Either way an XCDR2 collection of non-primitive elements has its own DHEADER: that is
  // the collection's rule, not its struct's (cdr's codec applies it independently).
  bool appendable{false};
  std::optional<cdr::reader<cdr::xcdr1>> r1;
  std::optional<cdr::reader<cdr::xcdr2>> r2;
  std::vector<std::size_t> open; // the end offset each open delimited scope must reach
  std::string error;

  void fail(std::string message) {
    if (error.empty()) {
      error = std::move(message);
    }
  }

  template <class F> void with(F &&f) {
    if (!error.empty()) {
      return;
    }
    if (r1) {
      f(*r1);
    } else if (r2) {
      f(*r2);
    } else {
      fail("no payload");
    }
  }

  std::size_t position() const { return r1 ? r1->position() : (r2 ? r2->position() : 0); }
  std::size_t total() const { return r1 ? r1->total_size() : (r2 ? r2->total_size() : 0); }

  template <class T> T read_value() {
    T value{};
    with([&](auto &r) {
      auto res = cdr::codec::read(r, value);
      if (!res) {
        fail(describe(res.error()));
        value = T{};
      }
    });
    return value;
  }

  /// `is_struct`: a struct's DHEADER depends on its extensibility (appendable); a
  /// collection's does not.
  void open_dheader(bool delimited, bool is_struct) {
    if (!delimited || !r2 || (is_struct && !appendable)) {
      open.push_back(kNoDheader);
      return;
    }
    std::size_t end = kNoDheader;
    with([&](auto &r) {
      auto dh = r.template read<uint32_t>();
      if (!dh) {
        fail(describe(dh.error()));
        return;
      }
      end = r.position() + *dh;
      if (end > r.total_size()) {
        fail("bad DHEADER at byte " + std::to_string(r.position()));
        end = kNoDheader;
      }
    });
    open.push_back(error.empty() ? end : kNoDheader);
  }

  void close() {
    if (open.empty()) {
      fail("end_* without a matching begin_*");
      return;
    }
    const std::size_t end = open.back();
    open.pop_back();
    if (end == kNoDheader) {
      return;
    }
    with([&](auto &r) {
      if (r.position() > end) {
        fail("bad DHEADER: read past it to byte " + std::to_string(r.position()));
        return;
      }
      if (auto res = r.seek(end); !res) {
        fail(describe(res.error()));
      }
    });
  }
};

CdrReader::CdrReader(const uint8_t *data, std::size_t size)
    : impl_(std::make_unique<Impl>()) {
  if (data == nullptr || size < 4) {
    impl_->fail("shorter than the 4-byte encapsulation header");
    return;
  }
  const auto id = static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
  const std::endian source = (id & 1u) ? std::endian::little : std::endian::big;
  impl_->source = source;
  const std::span<const std::byte> payload(reinterpret_cast<const std::byte *>(data) + 4, size - 4);
  switch (static_cast<cdr::encapsulation>(id & 0xfffeu)) {
  case cdr::encapsulation::cdr_be:
    impl_->version = CdrVersion::Xcdr1;
    impl_->r1.emplace(payload, source);
    break;
  case cdr::encapsulation::cdr2_be:
    impl_->version = CdrVersion::Xcdr2;
    impl_->appendable = false;
    impl_->r2.emplace(payload, source);
    break;
  case cdr::encapsulation::d_cdr2_be:
    impl_->version = CdrVersion::Xcdr2;
    impl_->appendable = true;
    impl_->r2.emplace(payload, source);
    break;
  default: {
    char hex[8];
    std::snprintf(hex, sizeof(hex), "%04x", static_cast<unsigned>(id));
    impl_->fail(std::string("unsupported encapsulation 0x") + hex);
  } break;
  }
}

CdrReader::~CdrReader() = default;

CdrVersion CdrReader::version() const { return impl_->version; }

bool CdrReader::read_bool() { return impl_->read_value<bool>(); }
uint8_t CdrReader::read_u8() { return impl_->read_value<uint8_t>(); }
int8_t CdrReader::read_i8() { return impl_->read_value<int8_t>(); }
uint16_t CdrReader::read_u16() { return impl_->read_value<uint16_t>(); }
int16_t CdrReader::read_i16() { return impl_->read_value<int16_t>(); }
uint32_t CdrReader::read_u32() { return impl_->read_value<uint32_t>(); }
int32_t CdrReader::read_i32() { return impl_->read_value<int32_t>(); }
uint64_t CdrReader::read_u64() { return impl_->read_value<uint64_t>(); }
int64_t CdrReader::read_i64() { return impl_->read_value<int64_t>(); }
float CdrReader::read_f32() { return impl_->read_value<float>(); }
double CdrReader::read_f64() { return impl_->read_value<double>(); }

std::string CdrReader::read_string() {
  std::string out;
  impl_->with([&](auto &r) {
    if (auto res = cdr::codec::read_string(r, out); !res) {
      impl_->fail(describe(res.error()));
      out.clear();
    }
  });
  return out;
}

void CdrReader::read_primitives(void *out, std::size_t count, CdrPrimitive kind) {
  if (count == 0) {
    return;
  }
  const std::size_t size = cdr_primitive_size(kind);
  impl_->with([&](auto &r) {
    if (auto a = r.align(size); !a) {
      impl_->fail(describe(a.error()));
      return;
    }
    auto bytes = r.read_bytes(count * size);
    if (!bytes) {
      impl_->fail(describe(bytes.error()));
      return;
    }
    std::memcpy(out, bytes->data(), count * size);
  });
  if (!impl_->error.empty() || size == 1 || impl_->source == std::endian::native) {
    return;
  }
  // A big-endian payload: swap each element in place, as cdr::reader::read<T> does.
  auto *p = static_cast<std::byte *>(out);
  for (std::size_t i = 0; i < count; ++i, p += size) {
    std::reverse(p, p + size);
  }
}

void CdrReader::begin_struct() { impl_->open_dheader(true, true); }

bool CdrReader::member_available() const {
  if (!impl_->error.empty()) {
    return false;
  }
  if (impl_->open.empty() || impl_->open.back() == kNoDheader) {
    return true;
  }
  return impl_->position() < impl_->open.back();
}

void CdrReader::end_struct() { impl_->close(); }

uint32_t CdrReader::begin_sequence(bool primitive_elements, std::size_t min_element_size) {
  impl_->open_dheader(!primitive_elements, false);
  uint32_t count = 0;
  impl_->with([&](auto &r) {
    auto c = r.template read<uint32_t>();
    if (!c) {
      impl_->fail(describe(c.error()));
      return;
    }
    const std::size_t each = std::max<std::size_t>(min_element_size, 1);
    if (*c > r.remaining() / each) {
      impl_->fail("sequence count " + std::to_string(*c) + " cannot fit in the " +
                  std::to_string(r.remaining()) + " bytes left");
      return;
    }
    count = *c;
  });
  return impl_->error.empty() ? count : 0;
}

void CdrReader::end_sequence() { impl_->close(); }

void CdrReader::begin_array(bool primitive_elements) {
  impl_->open_dheader(!primitive_elements, false);
}
void CdrReader::end_array() { impl_->close(); }

void CdrReader::fail(std::string message) {
  impl_->fail(message.empty() ? std::string("failed") : std::move(message));
}

bool CdrReader::ok() const { return impl_->error.empty(); }
const std::string &CdrReader::error() const { return impl_->error; }

std::size_t CdrReader::remaining() const {
  const std::size_t pos = impl_->position();
  const std::size_t total = impl_->total();
  return pos < total ? total - pos : 0;
}

} // namespace ramms_rtps
