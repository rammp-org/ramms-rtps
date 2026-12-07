// ramms_rtps_selftest: the native library on this platform, in one process, without Unreal. Two
// participants on a test domain find each other; one publishes Odometry and the other must read
// the same values back (the typed API, rammp-rtps' cdr); one serves a service and the other calls
// it (the bytes API, CdrWriter / CdrReader); then both stop. Run it first on a new platform or
// device: CI runs it on Windows, Linux (x86_64, arm64) and macOS.
//
//   ramms_rtps_selftest [--domain N] [--interface A.B.C.D] [--seconds S]
//
// --domain defaults to 201, a test domain (never the robots' 0, nor the simulator's 46).
// Exits 0 when everything passed, 1 otherwise.

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "messages.hpp"
#include "ramms_rtps/cdr_stream.hpp"
#include "ramms_rtps/participant.hpp"

using namespace std::chrono_literals;

namespace {

constexpr const char *kService = "/ramms_rtps_selftest/increment";
constexpr const char *kServiceType = "ramms_rtps_selftest::srv::dds_::Increment";

/// The whole of `text` as an integer in [lo, hi], or false: no narrowing, no trailing junk.
bool parse_int(const char *text, long lo, long hi, long &out) {
  char *end = nullptr;
  errno = 0;
  const long value = std::strtol(text, &end, 10);
  if (errno != 0 || end == text || *end != '\0' || value < lo || value > hi) {
    return false;
  }
  out = value;
  return true;
}

std::vector<uint8_t> encode_value(int32_t value) {
  ramms_rtps::CdrWriter w;
  w.begin_struct();
  w.write_i32(value);
  w.end_struct();
  return w.take();
}

bool decode_value(const uint8_t *data, std::size_t size, int32_t &value) {
  ramms_rtps::CdrReader r(data, size);
  r.begin_struct();
  value = r.read_i32();
  r.end_struct();
  return r.ok();
}

rammp::Odometry sample_odometry() {
  rammp::Odometry odom{};
  odom.header.stamp = {123, 456789};
  odom.header.frame_id = "odom";
  odom.child_frame_id = "base_link";
  odom.pose.pose.position = {1.5, -2.0, 0.25};
  odom.pose.pose.orientation = {0.0, 0.0, 0.38268343236, 0.92387953251};
  odom.twist.twist.linear = {0.4, 0.0, 0.0};
  odom.twist.twist.angular = {0.0, 0.0, -0.3};
  return odom;
}

bool same_odometry(const rammp::Odometry &a, const rammp::Odometry &b) {
  return a.header.stamp.sec == b.header.stamp.sec &&
         a.header.stamp.nanosec == b.header.stamp.nanosec &&
         a.header.frame_id == b.header.frame_id && a.child_frame_id == b.child_frame_id &&
         a.pose.pose.position.x == b.pose.pose.position.x &&
         a.pose.pose.position.y == b.pose.pose.position.y &&
         a.pose.pose.orientation.w == b.pose.pose.orientation.w &&
         a.twist.twist.angular.z == b.twist.twist.angular.z;
}

int check(bool ok, const char *what) {
  std::printf("%s: %s\n", ok ? "pass" : "FAIL", what);
  return ok ? 0 : 1;
}

} // namespace

int main(int argc, char **argv) {
  long domain = 201;
  long seconds = 20;
  std::string interface_address;
  for (int i = 1; i < argc; ++i) {
    const bool has_value = i + 1 < argc;
    if (std::strcmp(argv[i], "--domain") == 0 && has_value) {
      if (!parse_int(argv[++i], 0, ramms_rtps::Participant::max_domain_id(), domain)) {
        std::printf("--domain %s: not a domain id (0..%u)\n", argv[i],
                    static_cast<unsigned>(ramms_rtps::Participant::max_domain_id()));
        return 2;
      }
    } else if (std::strcmp(argv[i], "--interface") == 0 && has_value) {
      interface_address = argv[++i];
    } else if (std::strcmp(argv[i], "--seconds") == 0 && has_value) {
      if (!parse_int(argv[++i], 1, 3600, seconds)) {
        std::printf("--seconds %s: not a number of seconds (1..3600)\n", argv[i]);
        return 2;
      }
    } else {
      std::printf("usage: %s [--domain N] [--interface A.B.C.D] [--seconds S]\n", argv[0]);
      return 2;
    }
  }

  auto make_config = [&]() {
    ramms_rtps::ParticipantConfig config;
    config.domain_id = static_cast<int>(domain);
    config.interface_address = interface_address;
    config.log_sink = [](ramms_rtps::LogLevel level, const std::string &message) {
      if (level >= ramms_rtps::LogLevel::Warn) {
        std::fprintf(stderr, "[facade] %s\n", message.c_str());
      }
    };
    return config;
  };
  ramms_rtps::Participant publisher(make_config());
  ramms_rtps::Participant subscriber(make_config());
  if (!publisher.start() || !subscriber.start()) {
    std::printf(
        "FAIL: the participants did not start (no usable network interface? pass --interface)\n");
    return 1;
  }
  std::printf("two participants on domain %ld\n", domain);

  // Topic: typed Odometry from one participant to the other.
  std::mutex mutex;
  rammp::Odometry received{};
  std::atomic<int> received_count{0};
  int failures = 0;
  failures += check(publisher.add_writer(rammp::kBaseOdom), "add a writer for rt/base/odom");
  failures += check(subscriber.add_reader(rammp::kBaseOdom,
                                          [&](const rammp::Odometry &m) {
                                            std::lock_guard<std::mutex> lock(mutex);
                                            received = m;
                                            received_count++;
                                          }),
                    "add a reader for rt/base/odom");

  // Service: the subscriber serves value + 1; the publisher calls it with 41.
  std::atomic<int> served{0};
  failures +=
      check(subscriber.add_service_server(
                kService, kServiceType,
                [&](const uint8_t *data, std::size_t size, ramms_rtps::ServiceResponder responder) {
                  int32_t value = 0;
                  if (decode_value(data, size, value)) {
                    const std::vector<uint8_t> reply = encode_value(value + 1);
                    responder.reply(reply.data(), reply.size());
                    served++;
                  }
                }),
            "serve a service");
  std::shared_ptr<ramms_rtps::ServiceClient> client =
      publisher.add_service_client(kService, kServiceType);
  failures += check(client != nullptr, "add a service client");
  std::atomic<int32_t> reply_value{0};
  bool called = false;

  const rammp::Odometry sent = sample_odometry();
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
  while (std::chrono::steady_clock::now() < deadline) {
    publisher.publish(rammp::kBaseOdom, sent);
    if (client && !called && client->server_count() > 0) {
      const std::vector<uint8_t> request = encode_value(41);
      called = client->call_async(
          request.data(), request.size(),
          [&](const uint8_t *data, std::size_t size) {
            int32_t value = 0;
            if (decode_value(data, size, value)) {
              reply_value = value;
            }
          },
          nullptr);
    }
    if (received_count > 0 && reply_value != 0) {
      break;
    }
    std::this_thread::sleep_for(50ms);
  }

  failures += check(received_count > 0, "the subscriber received Odometry");
  {
    std::lock_guard<std::mutex> lock(mutex);
    failures += check(received_count > 0 && same_odometry(received, sent), "with the values sent");
  }
  failures += check(called, "the client found the server and sent its request");
  failures += check(reply_value == 42, "the reply to 41 is 42");

  publisher.stop();
  subscriber.stop();
#if defined(__APPLE__)
  if (failures > 0 && interface_address.empty()) {
    std::printf("On macOS 15 and later, sending to the local network needs the app's Local Network "
                "permission (System Settings > Privacy & Security > Local Network): its sends fail "
                "with 'No route to host' until then. Loopback needs none: after 'sudo route -n add "
                "-net 239.0.0.0/8 -interface lo0', --interface 127.0.0.1 tests on it.\n");
  }
#endif
  std::printf("%s\n", failures == 0 ? "PASS" : "FAIL");
  return failures == 0 ? 0 : 1;
}
