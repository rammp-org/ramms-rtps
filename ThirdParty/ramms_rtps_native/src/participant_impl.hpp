// Private to ramms_rtps_native: the Participant's state and its member templates.
//
// The templates are instantiated one message per translation unit (CMakeLists.txt
// generates msg_<Message>.cpp from RAMMS_RTPS_MESSAGES): MSVC 19.44 compiles every
// message's cdr reflection on its own but crashes (C1001) with all of them in one unit.

#pragma once

#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <array>
#include <cstring>
#include <string_view>
#include <type_traits>

#include "cdr.hpp"
#include "messages.hpp"
#include "ramms_rtps/cdr_stream.hpp"
#include "ramms_rtps/participant.hpp"
#include "rtps_participant.hpp"
#include "samples.hpp"
#include "services.hpp"

namespace ramms_rtps {

inline espp::RtpsParticipant::Reliability to_reliability(Reliability reliability) {
  return reliability == Reliability::Reliable ? espp::RtpsParticipant::Reliability::RELIABLE
                                              : espp::RtpsParticipant::Reliability::BEST_EFFORT;
}

inline espp::QosBand to_band(Band band) {
  switch (band) {
  case Band::Critical:
    return espp::QosBand::Critical;
  case Band::High:
    return espp::QosBand::High;
  case Band::Low:
    return espp::QosBand::Low;
  case Band::Normal:
  default:
    return espp::QosBand::Normal;
  }
}

inline std::span<const uint8_t> as_u8(const std::vector<std::byte> &bytes) {
  return {reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()};
}

struct ServiceClient::Impl {
  // Guards client: Participant::stop() resets it (espp's client is only valid until the
  // participant stops), so a call after that is refused rather than reaching freed state.
  mutable std::mutex mutex;
  std::shared_ptr<espp::RtpsParticipant::ServiceClient> client;

  /// The client, taken under the mutex, for a call made outside it (see participant.cpp).
  std::shared_ptr<espp::RtpsParticipant::ServiceClient> get() const;
};

struct ServiceResponder::State {
  espp::RtpsParticipant::ServiceResponder responder;
};

struct Participant::Impl {
  ParticipantConfig config;
  // Guards rtps (created by start(), destroyed by stop()). The engine's own
  // calls are thread-safe; this only keeps publish() off a participant that
  // stop() is tearing down.
  mutable std::mutex mutex;
  std::unique_ptr<espp::RtpsParticipant> rtps;
  // The service clients handed out, detached by stop().
  std::vector<std::weak_ptr<ServiceClient::Impl>> clients;

  void log(LogLevel level, const std::string &message) const {
    if (config.log_sink) {
      try {
        config.log_sink(level, message);
      } catch (...) {
        // a sink that throws loses its line; nothing crosses the boundary
      }
    }
  }
};

template <class Msg>
bool Participant::add_writer(const rammp::Topic<Msg> &topic, Reliability reliability) {
  try {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->rtps) {
      return false;
    }
    const bool ok = impl_->rtps->add_writer(
        {.topic = topic.name, .type_name = topic.type, .reliability = to_reliability(reliability)});
    if (!ok) {
      impl_->log(LogLevel::Error, std::string("add_writer(") + topic.name + ") failed");
    }
    return ok;
  } catch (const std::exception &e) {
    impl_->log(LogLevel::Error, std::string("add_writer(") + topic.name + "): " + e.what());
  } catch (...) {
  }
  return false;
}

template <class Msg> bool Participant::publish(const rammp::Topic<Msg> &topic, const Msg &msg) {
  try {
    auto bytes = cdr::serialize<cdr::xcdr1>(msg);
    if (!bytes) {
      impl_->log(LogLevel::Error, std::string("publish(") + topic.name + "): did not serialize");
      return false;
    }
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->rtps && impl_->rtps->publish(topic.name, as_u8(*bytes));
  } catch (const std::exception &e) {
    impl_->log(LogLevel::Error, std::string("publish(") + topic.name + "): " + e.what());
  } catch (...) {
  }
  return false;
}

template <class Msg>
bool Participant::add_reader(const rammp::Topic<Msg> &topic,
                             std::function<void(const std::type_identity_t<Msg> &)> on_sample,
                             Reliability reliability) {
  try {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->rtps) {
      return false;
    }
    Impl *impl = impl_.get();
    std::string name = topic.name;
    auto callback = [impl, name,
                     on_sample = std::move(on_sample)](std::span<const uint8_t> payload) {
      try {
        auto msg = cdr::deserialize<Msg>(std::as_bytes(payload));
        if (!msg) {
          impl->log(LogLevel::Warn, "dropped a sample on " + name + " that did not deserialize");
          return;
        }
        if (on_sample) {
          on_sample(*msg);
        }
      } catch (...) {
        impl->log(LogLevel::Error, "a reader callback on " + name + " threw");
      }
    };
    const bool ok = impl_->rtps->add_reader({.topic = topic.name,
                                             .type_name = topic.type,
                                             .reliability = to_reliability(reliability),
                                             .on_sample = std::move(callback)});
    if (!ok) {
      impl_->log(LogLevel::Error, std::string("add_reader(") + topic.name + ") failed");
    }
    return ok;
  } catch (const std::exception &e) {
    impl_->log(LogLevel::Error, std::string("add_reader(") + topic.name + "): " + e.what());
  } catch (...) {
  }
  return false;
}

template <class Msg> std::vector<uint8_t> encode(const Msg &msg, CdrVersion version) {
  try {
    auto bytes = version == CdrVersion::Xcdr1 ? cdr::serialize<cdr::xcdr1>(msg)
                                              : cdr::serialize<cdr::xcdr2>(msg);
    if (!bytes) {
      return {};
    }
    const auto view = as_u8(*bytes);
    return std::vector<uint8_t>(view.begin(), view.end());
  } catch (...) {
    return {};
  }
}

namespace detail {

template <typename T> inline constexpr bool is_vector = false;
template <typename U, typename A> inline constexpr bool is_vector<std::vector<U, A>> = true;
template <typename T> inline constexpr bool is_std_array = false;
template <typename U, std::size_t N> inline constexpr bool is_std_array<std::array<U, N>> = true;

/// xorshift32: deterministic across platforms, unlike the standard distributions.
struct Rng {
  uint32_t state;
  uint32_t next() {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
  }
};

/// Every member of `value` pseudo-random, walking the struct as cdr does. Floats are
/// finite and exact in float32; sequences hold 0..4 elements; strings 0..8 letters.
template <class T> void randomize(T &value, Rng &rng) {
  if constexpr (std::is_same_v<T, bool>) {
    value = (rng.next() & 1) != 0;
  } else if constexpr (std::is_scoped_enum_v<T>) {
    value = static_cast<T>(static_cast<std::underlying_type_t<T>>(rng.next()));
  } else if constexpr (std::is_floating_point_v<T>) {
    value = static_cast<T>(static_cast<float>(static_cast<int32_t>(rng.next() % 200001) - 100000) /
                           64.0f);
  } else if constexpr (std::is_integral_v<T>) {
    uint64_t bits = (static_cast<uint64_t>(rng.next()) << 32) | rng.next();
    std::memcpy(&value, &bits, sizeof(T));
  } else if constexpr (std::is_same_v<T, std::string>) {
    value.clear();
    for (uint32_t i = 0, n = rng.next() % 9; i < n; ++i) {
      value.push_back(static_cast<char>('a' + rng.next() % 26));
    }
  } else if constexpr (is_vector<T>) {
    value.clear();
    value.resize(rng.next() % 5);
    for (auto &e : value) {
      randomize(e, rng);
    }
  } else if constexpr (is_std_array<T>) {
    for (auto &e : value) {
      randomize(e, rng);
    }
  } else {
    cdr::reflect::for_each_field(value,
                                 [&](std::string_view, auto &field) { randomize(field, rng); });
  }
}

template <class Msg> std::vector<uint8_t> random_sample(uint32_t seed, CdrVersion version) {
  Rng rng{seed == 0 ? 0x9e3779b9u : seed};
  Msg msg{};
  randomize(msg, rng);
  return encode(msg, version);
}

} // namespace detail

template <class Msg> bool decode(const uint8_t *data, std::size_t size, Msg &out) {
  try {
    auto msg = cdr::deserialize<Msg>(
        std::as_bytes(std::span<const uint8_t>(data, data == nullptr ? 0 : size)));
    if (!msg) {
      return false;
    }
    out = std::move(*msg);
    return true;
  } catch (...) {
    return false;
  }
}

} // namespace ramms_rtps

// Instantiate the templates for one rammp-rtps message.
#define RAMMS_RTPS_INSTANTIATE(Msg)                                                                \
  namespace ramms_rtps {                                                                           \
  template bool Participant::add_writer<rammp::Msg>(const rammp::Topic<rammp::Msg> &,              \
                                                    Reliability);                                  \
  template bool Participant::publish<rammp::Msg>(const rammp::Topic<rammp::Msg> &,                 \
                                                 const rammp::Msg &);                              \
  template bool Participant::add_reader<rammp::Msg>(                                               \
      const rammp::Topic<rammp::Msg> &,                                                            \
      std::function<void(const std::type_identity_t<rammp::Msg> &)>, Reliability);                 \
  template std::vector<uint8_t> encode<rammp::Msg>(const rammp::Msg &, CdrVersion);                \
  template bool decode<rammp::Msg>(const uint8_t *, std::size_t, rammp::Msg &);                    \
  template std::vector<uint8_t> detail::random_sample<rammp::Msg>(uint32_t, CdrVersion);           \
  }

// A service's request or response type: the codec only (no topic of its own).
#define RAMMS_RTPS_INSTANTIATE_CODEC(Type)                                                         \
  namespace ramms_rtps {                                                                           \
  template std::vector<uint8_t> encode<rammp::Type>(const rammp::Type &, CdrVersion);              \
  template bool decode<rammp::Type>(const uint8_t *, std::size_t, rammp::Type &);                  \
  template std::vector<uint8_t> detail::random_sample<rammp::Type>(uint32_t, CdrVersion);          \
  }
