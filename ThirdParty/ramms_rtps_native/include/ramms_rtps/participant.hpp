// ramms_rtps: an RTPS participant for the RAMMS simulator, in front of espp's.
//
// This header is the whole boundary between Unreal and the RTPS stack. It is
// plain C++20 with nothing but the standard library and rammp-rtps' message
// headers (themselves plain C++20 structs): espp, the cdr serializer, fmt,
// reflect-cpp and the platform's socket headers stay inside the prebuilt
// library, so an Unreal module (C++20, no exceptions, no RTTI, unity builds)
// can include it as is.
//
// Every function here returns normally: nothing throws across this boundary.
//
// Threads: publish() only queues the sample (espp sends it on its own worker
// threads); a reader's callback runs on one of espp's worker threads, never on
// the caller's.
//
// Message types: the member templates are instantiated inside the library for
// the rammp-rtps messages listed in CMakeLists.txt (RAMMS_RTPS_MESSAGES, one
// generated msg_<Message>.cpp each). Another type links to nothing: add it
// there, or use the calls by topic and type name with a CdrWriter
// (cdr_stream.hpp).

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>

#include "messages/topic.hpp"

namespace ramms_rtps {

enum class Reliability : uint8_t { BestEffort, Reliable };

/// espp's per-endpoint priority (espp::QosBand): a non-Normal band asks for a dedicated
/// receive port, rationed (4 per participant).
enum class Band : uint8_t { Critical, High, Normal, Low };

/// The QoS of an endpoint added by topic and type name.
struct EndpointOptions {
  Reliability reliability{Reliability::Reliable};
  Band band{Band::Normal};
};

/// A sample as it arrived: CDR-encapsulated bytes (header included), valid only for the
/// duration of the call.
using SampleCallback = std::function<void(const uint8_t *data, std::size_t size)>;

/// Replies to one service request, once (later calls are ignored), from any thread. Copyable.
class ServiceResponder {
public:
  ServiceResponder();
  ~ServiceResponder();
  ServiceResponder(const ServiceResponder &);
  ServiceResponder &operator=(const ServiceResponder &);
  /// False for a default-constructed responder.
  bool valid() const;
  /// Send the CDR-encapsulated reply, correlated to the request.
  void reply(const uint8_t *data, std::size_t size) const;

private:
  friend class Participant;
  struct State;
  std::shared_ptr<State> state_;
};

/// A service server's handler: the CDR-encapsulated request, and the responder to answer it
/// with, now or later. Runs on an espp worker thread: return promptly.
using ServiceHandler =
    std::function<void(const uint8_t *request, std::size_t size, ServiceResponder responder)>;

/// A service server or client's options.
struct ServiceOptions {
  Band band{Band::Normal};
  /// Client: a request unanswered this long is given up on (its abandon callback runs).
  /// 0: never.
  uint32_t request_timeout_ms{30000};
  /// Client: requests that may be pending at once. 0: unlimited.
  uint32_t max_pending_requests{64};
};

/// Calls one service. Obtained from Participant::add_service_client(); valid until the
/// participant stops.
class ServiceClient {
public:
  ~ServiceClient();
  ServiceClient(const ServiceClient &) = delete;
  ServiceClient &operator=(const ServiceClient &) = delete;

  /// Servers matched right now (0 until discovery has run).
  std::size_t server_count() const;
  /// Requests sent and not yet answered or given up on.
  std::size_t pending_count() const;
  /// Send a CDR-encapsulated request. `on_reply` gets the CDR-encapsulated reply;
  /// `on_abandon` runs instead when the request is given up on (timeout, or the
  /// participant stopping). Both run on espp threads. False (and neither runs) when no
  /// server is matched, the request could not be queued, or the participant has stopped.
  bool call_async(const uint8_t *request, std::size_t size, SampleCallback on_reply,
                  std::function<void()> on_abandon);

private:
  friend class Participant;
  struct Impl;
  explicit ServiceClient(std::shared_ptr<Impl> impl);
  // Shared with the participant, which detaches it when it stops: espp's client is only
  // valid until then.
  std::shared_ptr<Impl> impl_;
};

enum class LogLevel : uint8_t { Debug, Info, Warn, Error };

/// Where the participant's own messages go (why start() failed, a sample that
/// would not serialize). espp's internal log is set to `engine_log_level` and
/// still prints to stdout.
using LogSink = std::function<void(LogLevel level, const std::string &message)>;

struct ParticipantConfig {
  /// DDS domain id (the ROS_DOMAIN_ID equivalent), 0..max_domain_id(); start()
  /// refuses any other. An int, so start() checks the value as given: a
  /// uint8_t would turn 256 into 0, the real robots' domain. Only
  /// participants on the same id discover each other.
  int domain_id{0};
  /// IPv4 address of the interface to use; empty picks the first non-loopback
  /// IPv4 interface (which may be a Hyper-V or WSL adapter: set it).
  std::string interface_address{};
  /// Its netmask ("255.255.255.0") or prefix length ("24"); empty: the
  /// interface's own.
  std::string interface_netmask{};
  LogSink log_sink{};
  /// espp's own log level (stdout).
  LogLevel engine_log_level{LogLevel::Warn};
};

class Participant {
public:
  explicit Participant(ParticipantConfig config);
  ~Participant();
  Participant(const Participant &) = delete;
  Participant &operator=(const Participant &) = delete;

  /// The highest domain id UDPv4 allows (232).
  static uint8_t max_domain_id();

  /// Bring up the transport and start discovery. False (and a log line) when
  /// the domain id is out of range, the interface cannot be used, or it is
  /// already started.
  bool start();
  /// Stop discovery and the transport. Must not be called from a reader
  /// callback. Readers and writers are gone afterwards.
  void stop();
  bool is_started() const;
  int domain_id() const;

  /// Add a writer for `topic` (one per topic). False when not started, the
  /// topic already has a writer, or espp's pool is full.
  template <class Msg>
  bool add_writer(const rammp::Topic<Msg> &topic, Reliability reliability = Reliability::Reliable);

  /// Serialize `msg` (XCDR1, the ROS 2 wire format) and queue it on `topic`'s
  /// writer. False when there is no such writer or it would not serialize.
  template <class Msg> bool publish(const rammp::Topic<Msg> &topic, const Msg &msg);

  /// Add a reader for `topic`; `on_sample` runs on an espp worker thread for
  /// each sample that deserializes as Msg (others are dropped, with a log line).
  /// Msg comes from the topic alone, so a lambda can be passed as is.
  template <class Msg>
  bool add_reader(const rammp::Topic<Msg> &topic,
                  std::function<void(const std::type_identity_t<Msg> &)> on_sample,
                  Reliability reliability = Reliability::Reliable);

  /// Remote readers matched to this topic's writer, or remote writers matched
  /// to its reader.
  std::size_t matched_readers(const char *topic) const;
  std::size_t matched_writers(const char *topic) const;

  // --- Endpoints by topic and type name, for samples the caller encodes itself ---------
  // (CdrWriter / CdrReader, Unreal's reflection). The same engine endpoints as the typed
  // calls above: one writer per topic, one reader per topic.

  /// Add a writer for `topic` with DDS type `type_name` (e.g. "std_msgs::msg::dds_::String_").
  bool add_writer(const std::string &topic, const std::string &type_name,
                  const EndpointOptions &options = {});
  /// Queue a CDR-encapsulated sample on `topic`'s writer. False when there is no such
  /// writer or the sample is too large.
  bool publish(const std::string &topic, const uint8_t *data, std::size_t size);
  /// Add a reader for `topic`; `on_sample` runs on an espp worker thread for each sample.
  bool add_reader(const std::string &topic, const std::string &type_name, SampleCallback on_sample,
                  const EndpointOptions &options = {});

  // --- Services: ROS 2 request/reply (rq/<name>Request, rr/<name>Reply) ----------------

  /// Serve `service` (a ROS 2 name, "/add_two_ints") of base type `type_name`
  /// ("example_interfaces::srv::dds_::AddTwoInts"; the _Request_/_Response_ suffixes are
  /// added). The handler answers each request through its responder.
  bool add_service_server(const std::string &service, const std::string &type_name,
                          ServiceHandler handler, const ServiceOptions &options = {});
  /// A client for `service`, or nullptr (not started, or the endpoints failed).
  std::shared_ptr<ServiceClient> add_service_client(const std::string &service,
                                                    const std::string &type_name,
                                                    const ServiceOptions &options = {});

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace ramms_rtps
