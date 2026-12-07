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
// generated msg_<Message>.cpp each). Another type links to
// nothing: add it there.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "messages/topic.hpp"

namespace ramms_rtps {

enum class Reliability : uint8_t { BestEffort, Reliable };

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
  template <class Msg>
  bool add_reader(const rammp::Topic<Msg> &topic, std::function<void(const Msg &)> on_sample,
                  Reliability reliability = Reliability::Reliable);

  /// Remote readers matched to this topic's writer, or remote writers matched
  /// to its reader.
  std::size_t matched_readers(const char *topic) const;
  std::size_t matched_writers(const char *topic) const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace ramms_rtps
