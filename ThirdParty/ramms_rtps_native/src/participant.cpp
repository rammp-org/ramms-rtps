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
      // Detach the service clients first: espp's clients are only valid until stop().
      for (auto &weak : impl_->clients) {
        if (auto client = weak.lock()) {
          std::lock_guard<std::mutex> client_lock(client->mutex);
          client->client.reset();
        }
      }
      impl_->clients.clear();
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

// --- Endpoints by topic and type name -----------------------------------------------------

bool Participant::add_writer(const std::string &topic, const std::string &type_name,
                             const EndpointOptions &options) {
  try {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->rtps) {
      return false;
    }
    const bool ok = impl_->rtps->add_writer({.topic = topic,
                                             .type_name = type_name,
                                             .reliability = to_reliability(options.reliability),
                                             .band = to_band(options.band)});
    if (!ok) {
      impl_->log(LogLevel::Error, "add_writer(" + topic + ", " + type_name + ") failed");
    }
    return ok;
  } catch (const std::exception &e) {
    impl_->log(LogLevel::Error, "add_writer(" + topic + "): " + e.what());
  } catch (...) {
  }
  return false;
}

bool Participant::publish(const std::string &topic, const uint8_t *data, std::size_t size) {
  if (data == nullptr || size < 4) {
    return false;
  }
  try {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->rtps && impl_->rtps->publish(topic, std::span<const uint8_t>(data, size));
  } catch (const std::exception &e) {
    impl_->log(LogLevel::Error, "publish(" + topic + "): " + e.what());
  } catch (...) {
  }
  return false;
}

bool Participant::add_reader(const std::string &topic, const std::string &type_name,
                             SampleCallback on_sample, const EndpointOptions &options) {
  try {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->rtps) {
      return false;
    }
    Impl *impl = impl_.get();
    auto callback = [impl, topic,
                     on_sample = std::move(on_sample)](std::span<const uint8_t> payload) {
      try {
        if (on_sample) {
          on_sample(payload.data(), payload.size());
        }
      } catch (...) {
        impl->log(LogLevel::Error, "a reader callback on " + topic + " threw");
      }
    };
    const bool ok = impl_->rtps->add_reader({.topic = topic,
                                             .type_name = type_name,
                                             .reliability = to_reliability(options.reliability),
                                             .on_sample = std::move(callback),
                                             .band = to_band(options.band)});
    if (!ok) {
      impl_->log(LogLevel::Error, "add_reader(" + topic + ", " + type_name + ") failed");
    }
    return ok;
  } catch (const std::exception &e) {
    impl_->log(LogLevel::Error, "add_reader(" + topic + "): " + e.what());
  } catch (...) {
  }
  return false;
}

// --- Services ---------------------------------------------------------------------------

ServiceResponder::ServiceResponder() = default;
ServiceResponder::~ServiceResponder() = default;
ServiceResponder::ServiceResponder(const ServiceResponder &) = default;
ServiceResponder &ServiceResponder::operator=(const ServiceResponder &) = default;

bool ServiceResponder::valid() const { return state_ && state_->responder.valid(); }

void ServiceResponder::reply(const uint8_t *data, std::size_t size) const {
  if (!state_ || data == nullptr) {
    return;
  }
  try {
    // espp's responder replies once and no-ops after its participant stops.
    state_->responder.reply(std::span<const uint8_t>(data, size));
  } catch (...) {
  }
}

ServiceClient::ServiceClient(std::shared_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
ServiceClient::~ServiceClient() = default;

// The calls below take espp's client under the mutex and call it outside: espp runs an
// expired request's on_abandon synchronously from pending_count() and call_async(), and a
// callback that called back into this client (or stopped the participant) would otherwise
// deadlock. Outside the lock is safe: espp pins every client call against its run's
// liveness token, so a call that races Participant::stop() does nothing.
std::shared_ptr<espp::RtpsParticipant::ServiceClient> ServiceClient::Impl::get() const {
  std::lock_guard<std::mutex> lock(mutex);
  return client;
}

std::size_t ServiceClient::server_count() const {
  try {
    const auto client = impl_->get();
    return client ? client->server_count() : 0;
  } catch (...) {
    return 0;
  }
}

std::size_t ServiceClient::pending_count() const {
  try {
    const auto client = impl_->get();
    return client ? client->pending_count() : 0;
  } catch (...) {
    return 0;
  }
}

bool ServiceClient::call_async(const uint8_t *request, std::size_t size, SampleCallback on_reply,
                               std::function<void()> on_abandon) {
  if (request == nullptr) {
    return false;
  }
  try {
    const auto client = impl_->get();
    if (!client) {
      return false;
    }
    auto reply = [on_reply = std::move(on_reply)](std::span<const uint8_t> payload) {
      try {
        if (on_reply) {
          on_reply(payload.data(), payload.size());
        }
      } catch (...) {
      }
    };
    auto abandon = [on_abandon = std::move(on_abandon)]() {
      try {
        if (on_abandon) {
          on_abandon();
        }
      } catch (...) {
      }
    };
    return client->call_async(std::span<const uint8_t>(request, size), std::move(reply),
                              std::move(abandon));
  } catch (...) {
    return false;
  }
}

bool Participant::add_service_server(const std::string &service, const std::string &type_name,
                                     ServiceHandler handler, const ServiceOptions &options) {
  try {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->rtps) {
      return false;
    }
    Impl *impl = impl_.get();
    auto deferred = [impl, service, handler = std::move(handler)](
                        std::span<const uint8_t> request,
                        espp::RtpsParticipant::ServiceResponder responder) {
      try {
        ServiceResponder wrapped;
        wrapped.state_ = std::make_shared<ServiceResponder::State>(
            ServiceResponder::State{std::move(responder)});
        if (handler) {
          handler(request.data(), request.size(), std::move(wrapped));
        }
      } catch (...) {
        impl->log(LogLevel::Error, "the service handler for " + service + " threw");
      }
    };
    const bool ok = impl_->rtps->add_service_server_deferred(
        {.service = service, .type_name = type_name, .band = to_band(options.band)},
        std::move(deferred));
    if (!ok) {
      impl_->log(LogLevel::Error, "add_service_server(" + service + ", " + type_name + ") failed");
    }
    return ok;
  } catch (const std::exception &e) {
    impl_->log(LogLevel::Error, "add_service_server(" + service + "): " + e.what());
  } catch (...) {
  }
  return false;
}

std::shared_ptr<ServiceClient> Participant::add_service_client(const std::string &service,
                                                               const std::string &type_name,
                                                               const ServiceOptions &options) {
  try {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->rtps) {
      return nullptr;
    }
    auto client = impl_->rtps->add_service_client(
        {.service = service,
         .type_name = type_name,
         .band = to_band(options.band),
         .request_timeout = std::chrono::milliseconds(options.request_timeout_ms),
         .max_pending_requests = options.max_pending_requests});
    if (!client) {
      impl_->log(LogLevel::Error, "add_service_client(" + service + ", " + type_name + ") failed");
      return nullptr;
    }
    auto state = std::make_shared<ServiceClient::Impl>();
    state->client = std::move(client);
    impl_->clients.push_back(state);
    return std::shared_ptr<ServiceClient>(new ServiceClient(std::move(state)));
  } catch (const std::exception &e) {
    impl_->log(LogLevel::Error, "add_service_client(" + service + "): " + e.what());
  } catch (...) {
  }
  return nullptr;
}

} // namespace ramms_rtps
