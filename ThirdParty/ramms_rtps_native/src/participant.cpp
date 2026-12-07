// ramms_rtps::Participant over espp::RtpsParticipant: the non-template members. The
// message templates live in participant_impl.hpp, instantiated per message by the
// generated msg_<Message>.cpp units. See participant.hpp.

#include "participant_impl.hpp"

namespace ramms_rtps {

namespace {

espp::Logger::Verbosity to_verbosity(LogLevel level) {
  switch (level) {
  case LogLevel::Debug:
    return espp::Logger::Verbosity::DEBUG;
  case LogLevel::Info:
    return espp::Logger::Verbosity::INFO;
  case LogLevel::Warn:
    return espp::Logger::Verbosity::WARN;
  case LogLevel::Error:
  default:
    return espp::Logger::Verbosity::ERROR;
  }
}

} // namespace

Participant::Participant(ParticipantConfig config)
    : impl_(std::make_unique<Impl>()) {
  impl_->config = std::move(config);
}

Participant::~Participant() { stop(); }

uint8_t Participant::max_domain_id() { return espp::RtpsParticipant::max_domain_id(); }

bool Participant::start() {
  try {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->rtps) {
      impl_->log(LogLevel::Warn, "start(): already started");
      return false;
    }
    if (impl_->config.domain_id < 0 || impl_->config.domain_id > max_domain_id()) {
      impl_->log(LogLevel::Error, "start(): domain id " + std::to_string(impl_->config.domain_id) +
                                      " is outside 0.." + std::to_string(max_domain_id()));
      return false;
    }
    auto rtps = std::make_unique<espp::RtpsParticipant>(espp::RtpsParticipant::Config{
        .domain_id = impl_->config.domain_id,
        .interface_address = impl_->config.interface_address,
        .interface_netmask = impl_->config.interface_netmask,
        .log_level = to_verbosity(impl_->config.engine_log_level),
    });
    if (!rtps->start()) {
      impl_->log(LogLevel::Error, "start(): the RTPS participant did not start on domain " +
                                      std::to_string(impl_->config.domain_id) + " (interface '" +
                                      impl_->config.interface_address +
                                      "'; espp's log on stdout says why)");
      return false;
    }
    impl_->rtps = std::move(rtps);
    return true;
  } catch (const std::exception &e) {
    impl_->log(LogLevel::Error, std::string("start(): ") + e.what());
  } catch (...) {
    impl_->log(LogLevel::Error, "start(): unknown exception");
  }
  return false;
}

void Participant::stop() {
  try {
    std::unique_ptr<espp::RtpsParticipant> rtps;
    {
      std::lock_guard<std::mutex> lock(impl_->mutex);
      rtps = std::move(impl_->rtps);
    }
    if (rtps) {
      rtps->stop();
    }
  } catch (...) {
    // stop() runs from destructors: swallow
  }
}

bool Participant::is_started() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->rtps != nullptr;
}

int Participant::domain_id() const { return impl_->config.domain_id; }

std::size_t Participant::matched_readers(const char *topic) const {
  try {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->rtps ? impl_->rtps->matched_readers(topic) : 0;
  } catch (...) {
    return 0;
  }
}

std::size_t Participant::matched_writers(const char *topic) const {
  try {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->rtps ? impl_->rtps->matched_writers(topic) : 0;
  } catch (...) {
    return 0;
  }
}

} // namespace ramms_rtps
