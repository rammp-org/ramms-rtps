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

#include "cdr.hpp"
#include "messages.hpp"
#include "ramms_rtps/participant.hpp"
#include "rtps_participant.hpp"

namespace ramms_rtps {

inline espp::RtpsParticipant::Reliability to_reliability(Reliability reliability) {
  return reliability == Reliability::Reliable ? espp::RtpsParticipant::Reliability::RELIABLE
                                              : espp::RtpsParticipant::Reliability::BEST_EFFORT;
}

inline std::span<const uint8_t> as_u8(const std::vector<std::byte> &bytes) {
  return {reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()};
}

struct Participant::Impl {
  ParticipantConfig config;
  // Guards rtps (created by start(), destroyed by stop()). The engine's own
  // calls are thread-safe; this only keeps publish() off a participant that
  // stop() is tearing down.
  mutable std::mutex mutex;
  std::unique_ptr<espp::RtpsParticipant> rtps;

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
                             std::function<void(const Msg &)> on_sample, Reliability reliability) {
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

} // namespace ramms_rtps

// Instantiate the three templates for one rammp-rtps message.
#define RAMMS_RTPS_INSTANTIATE(Msg)                                                                \
  namespace ramms_rtps {                                                                           \
  template bool Participant::add_writer<rammp::Msg>(const rammp::Topic<rammp::Msg> &,              \
                                                    Reliability);                                  \
  template bool Participant::publish<rammp::Msg>(const rammp::Topic<rammp::Msg> &,                 \
                                                 const rammp::Msg &);                              \
  template bool Participant::add_reader<rammp::Msg>(const rammp::Topic<rammp::Msg> &,              \
                                                    std::function<void(const rammp::Msg &)>,       \
                                                    Reliability);                                  \
  }
