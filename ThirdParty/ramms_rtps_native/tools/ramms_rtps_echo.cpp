// ramms_rtps_echo: subscribe to a robot base's ROS-facing topics and print what arrives,
// once a second. A stand-in for `ros2 topic echo` on a machine with no ROS 2, built on the
// same facade the RammsRtps plugin publishes through.
//
//   ramms_rtps_echo [--domain N] [--interface A.B.C.D] [--seconds S]
//
// --domain defaults to 46, the simulator's default (0 is the real robots'). Exits 0 when
// every topic delivered at least one sample within --seconds (default 10),
// 1 otherwise, so it can gate a script.

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include "messages.hpp"
#include "ramms_rtps/participant.hpp"

using namespace std::chrono_literals;

namespace {

struct Latest {
  std::mutex mutex;
  std::atomic<int> count{0};
  rammp::Imu imu{};
  rammp::Odometry odom{};
  rammp::TFMessage tf{};
};

double yaw_of(const rammp::Quaternion &q) {
  return std::atan2(2.0 * (q.w * q.z + q.x * q.y), 1.0 - 2.0 * (q.y * q.y + q.z * q.z));
}

double stamp_of(const rammp::Header &h) { return h.stamp.sec + h.stamp.nanosec * 1e-9; }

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

} // namespace

int main(int argc, char **argv) {
  ramms_rtps::ParticipantConfig config;
  // The simulator's default domain (URammsRtpsSettings::DomainId), never the real robots' 0 unless
  // asked.
  config.domain_id = 46;
  int seconds = 10;
  for (int i = 1; i < argc; ++i) {
    const bool has_value = i + 1 < argc;
    long value = 0;
    if (std::strcmp(argv[i], "--domain") == 0 && has_value) {
      // Checked whole before narrowing: 256 must not become domain 0 (the robots').
      if (!parse_int(argv[++i], 0, ramms_rtps::Participant::max_domain_id(), value)) {
        std::printf("--domain %s: not a domain id (0..%u)\n", argv[i],
                    static_cast<unsigned>(ramms_rtps::Participant::max_domain_id()));
        return 2;
      }
      config.domain_id = static_cast<int>(value);
    } else if (std::strcmp(argv[i], "--interface") == 0 && has_value) {
      config.interface_address = argv[++i];
    } else if (std::strcmp(argv[i], "--seconds") == 0 && has_value) {
      if (!parse_int(argv[++i], 1, 3600, value)) {
        std::printf("--seconds %s: not a number of seconds (1..3600)\n", argv[i]);
        return 2;
      }
      seconds = static_cast<int>(value);
    } else {
      std::printf("usage: %s [--domain N] [--interface A.B.C.D] [--seconds S]\n", argv[0]);
      return 2;
    }
  }
  config.log_sink = [](ramms_rtps::LogLevel, const std::string &message) {
    std::printf("[ramms_rtps] %s\n", message.c_str());
  };

  ramms_rtps::Participant participant(config);
  if (!participant.start()) {
    return 1;
  }
  Latest imu, odom, tf;
  participant.add_reader(rammp::kBaseImu,
                         std::function<void(const rammp::Imu &)>([&imu](const rammp::Imu &m) {
                           std::lock_guard<std::mutex> lock(imu.mutex);
                           imu.imu = m;
                           imu.count++;
                         }));
  participant.add_reader(rammp::kBaseOdom, std::function<void(const rammp::Odometry &)>(
                                               [&odom](const rammp::Odometry &m) {
                                                 std::lock_guard<std::mutex> lock(odom.mutex);
                                                 odom.odom = m;
                                                 odom.count++;
                                               }));
  participant.add_reader(
      rammp::kTf, std::function<void(const rammp::TFMessage &)>([&tf](const rammp::TFMessage &m) {
        std::lock_guard<std::mutex> lock(tf.mutex);
        tf.tf = m;
        tf.count++;
      }));
  std::printf("listening on domain %d for %d s\n", participant.domain_id(), seconds);

  int last_imu = 0, last_odom = 0, last_tf = 0;
  for (int s = 0; s < seconds; ++s) {
    std::this_thread::sleep_for(1s);
    const int n_imu = imu.count.load(), n_odom = odom.count.load(), n_tf = tf.count.load();
    std::printf("t=%2ds  imu %3d Hz  odom %3d Hz  tf %3d Hz  (matched writers %zu/%zu/%zu)\n",
                s + 1, n_imu - last_imu, n_odom - last_odom, n_tf - last_tf,
                participant.matched_writers(rammp::kBaseImu.name),
                participant.matched_writers(rammp::kBaseOdom.name),
                participant.matched_writers(rammp::kTf.name));
    last_imu = n_imu;
    last_odom = n_odom;
    last_tf = n_tf;
    if (n_imu > 0) {
      std::lock_guard<std::mutex> lock(imu.mutex);
      const auto &m = imu.imu;
      std::printf("  imu  [%s] t=%.3f acc=(%.3f %.3f %.3f) m/s^2 gyro=(%.3f %.3f %.3f) rad/s "
                  "q=(w %.3f x %.3f y %.3f z %.3f)\n",
                  m.header.frame_id.c_str(), stamp_of(m.header), m.linear_acceleration.x,
                  m.linear_acceleration.y, m.linear_acceleration.z, m.angular_velocity.x,
                  m.angular_velocity.y, m.angular_velocity.z, m.orientation.w, m.orientation.x,
                  m.orientation.y, m.orientation.z);
    }
    if (n_odom > 0) {
      std::lock_guard<std::mutex> lock(odom.mutex);
      const auto &m = odom.odom;
      std::printf("  odom [%s -> %s] t=%.3f pos=(%.3f %.3f %.3f) m yaw=%.1f deg "
                  "v=(%.3f %.3f) m/s w=%.3f rad/s\n",
                  m.header.frame_id.c_str(), m.child_frame_id.c_str(), stamp_of(m.header),
                  m.pose.pose.position.x, m.pose.pose.position.y, m.pose.pose.position.z,
                  yaw_of(m.pose.pose.orientation) * 180.0 / 3.14159265358979,
                  m.twist.twist.linear.x, m.twist.twist.linear.y, m.twist.twist.angular.z);
    }
    if (n_tf > 0) {
      std::lock_guard<std::mutex> lock(tf.mutex);
      for (const auto &t : tf.tf.transforms) {
        std::printf("  tf   %s -> %s (%.3f %.3f %.3f)\n", t.header.frame_id.c_str(),
                    t.child_frame_id.c_str(), t.transform.translation.x, t.transform.translation.y,
                    t.transform.translation.z);
      }
    }
  }
  participant.stop();
  const bool all = imu.count.load() > 0 && odom.count.load() > 0 && tf.count.load() > 0;
  std::printf("%s\n", all ? "PASS: every topic delivered" : "FAIL: a topic delivered nothing");
  return all ? 0 : 1;
}
