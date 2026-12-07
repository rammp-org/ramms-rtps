// ramms_rtps_schema: the rammp-rtps types, as the compiler sees them, in JSON.
//
// Walks every message and service type with cdr's reflect shim (reflect-cpp over the
// structs themselves), so the schema is what cdr::serialize encodes, member by member:
//
//   {"structs":  [{"cpp": "rammp::Header", "fields": [{"name": "stamp", "type": T}, ...]}, ...],
//    "enums":    [{"cpp": "rammp::AxisId", "underlying": "u8", "values": [["DRIVE_LEFT", 0],
//    ...]}], "messages": [{"cpp": "rammp::Odometry", "topics": [{"name": "rt/base/odom",
//                  "dds_type": "nav_msgs::msg::dds_::Odometry_"}]}, ...],
//    (each topic with its own DDS type: SeatCommand's legacy and ROS topics differ)
//    "services": [{"name": "/base/acquire_control", "dds_type": "...", "request": "...",
//                  "response": "..."}, ...]}
//
//   T: {"kind": "bool" | "u8" | "i8" | "u16" | "i16" | "u32" | "i32" | "u64" | "i64" |
//               "f32" | "f64" | "string"}
//      {"kind": "enum", "cpp": ..., "underlying": T} | {"kind": "struct", "cpp": ...}
//      {"kind": "sequence", "element": T} | {"kind": "array", "size": N, "element": T}
//
// Structs are listed dependencies first. Scripts/generate_messages.py turns this into the
// Unreal structs (Source/RammsRtps/.../RammpMessages.*).
//
//   ramms_rtps_schema [out.json]     (stdout without an argument)

#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "cdr.hpp"
#include "messages.hpp"
#include "services.hpp"

#include <rfl/enums.hpp>
#include <rfl/internal/get_type_name.hpp>

namespace {

template <typename T> inline constexpr bool is_vector = false;
template <typename U, typename A> inline constexpr bool is_vector<std::vector<U, A>> = true;
template <typename T> inline constexpr bool is_std_array = false;
template <typename U, std::size_t N> inline constexpr bool is_std_array<std::array<U, N>> = true;
template <typename> inline constexpr bool always_false = false;

std::string quote(std::string_view s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
    }
    out += c;
  }
  return out + "\"";
}

template <class T> std::string cpp_name() {
  std::string name(rfl::internal::get_type_name_str_view<T>());
  // MSVC spells "struct rammp::X" / "enum rammp::E"; the others "rammp::X".
  for (std::string_view prefix : {"struct ", "class ", "enum "}) {
    if (name.rfind(prefix, 0) == 0) {
      name.erase(0, prefix.size());
    }
  }
  return name;
}

struct Schema {
  std::map<std::string, std::string> structs; // cpp -> JSON ("" while being described)
  std::vector<std::string> struct_order;
  std::map<std::string, std::string> enums;
  std::vector<std::string> enum_order;
  std::vector<std::string> messages;
  std::map<std::string, std::size_t> message_index; // cpp -> index into messages
  // cpp -> (topic, its DDS type), in declaration order
  std::map<std::string, std::vector<std::pair<std::string, std::string>>> message_topics;
  std::vector<std::string> services;
};

template <class T> std::string describe(Schema &s);

template <class T> void add_struct(Schema &s) {
  const std::string name = cpp_name<T>();
  if (s.structs.contains(name)) {
    return;
  }
  s.structs[name] = "";
  T obj{};
  std::vector<std::string> fields;
  cdr::reflect::for_each_field(obj, [&](std::string_view field, auto &value) {
    using F = std::remove_cvref_t<decltype(value)>;
    fields.push_back("{\"name\": " + quote(field) + ", \"type\": " + describe<F>(s) + "}");
  });
  std::ostringstream json;
  json << "{\"cpp\": " << quote(name) << ", \"fields\": [";
  for (std::size_t i = 0; i < fields.size(); ++i) {
    json << (i ? ", " : "") << fields[i];
  }
  json << "]}";
  s.structs[name] = json.str();
  s.struct_order.push_back(name); // after the structs its members needed
}

template <class E> void add_enum(Schema &s) {
  const std::string name = cpp_name<E>();
  if (s.enums.contains(name)) {
    return;
  }
  std::ostringstream json;
  json << "{\"cpp\": " << quote(name)
       << ", \"underlying\": " << describe<std::underlying_type_t<E>>(s) << ", \"values\": [";
  bool first = true;
  for (const auto &[label, value] : rfl::get_enumerator_array<E>()) {
    json << (first ? "" : ", ") << "[" << quote(label) << ", "
         << static_cast<long long>(static_cast<std::underlying_type_t<E>>(value)) << "]";
    first = false;
  }
  json << "]}";
  s.enums[name] = json.str();
  s.enum_order.push_back(name);
}

template <class T> std::string describe(Schema &s) {
  if constexpr (std::is_same_v<T, bool>) {
    return R"({"kind": "bool"})";
  } else if constexpr (std::is_same_v<T, uint8_t>) {
    return R"({"kind": "u8"})";
  } else if constexpr (std::is_same_v<T, int8_t>) {
    return R"({"kind": "i8"})";
  } else if constexpr (std::is_same_v<T, uint16_t>) {
    return R"({"kind": "u16"})";
  } else if constexpr (std::is_same_v<T, int16_t>) {
    return R"({"kind": "i16"})";
  } else if constexpr (std::is_same_v<T, uint32_t>) {
    return R"({"kind": "u32"})";
  } else if constexpr (std::is_same_v<T, int32_t>) {
    return R"({"kind": "i32"})";
  } else if constexpr (std::is_same_v<T, uint64_t>) {
    return R"({"kind": "u64"})";
  } else if constexpr (std::is_same_v<T, int64_t>) {
    return R"({"kind": "i64"})";
  } else if constexpr (std::is_same_v<T, float>) {
    return R"({"kind": "f32"})";
  } else if constexpr (std::is_same_v<T, double>) {
    return R"({"kind": "f64"})";
  } else if constexpr (std::is_same_v<T, std::string>) {
    return R"({"kind": "string"})";
  } else if constexpr (std::is_scoped_enum_v<T>) {
    add_enum<T>(s);
    return "{\"kind\": \"enum\", \"cpp\": " + quote(cpp_name<T>()) +
           ", \"underlying\": " + describe<std::underlying_type_t<T>>(s) + "}";
  } else if constexpr (is_vector<T>) {
    return "{\"kind\": \"sequence\", \"element\": " + describe<typename T::value_type>(s) + "}";
  } else if constexpr (is_std_array<T>) {
    return "{\"kind\": \"array\", \"size\": " + std::to_string(std::tuple_size_v<T>) +
           ", \"element\": " + describe<typename T::value_type>(s) + "}";
  } else if constexpr (std::is_aggregate_v<T> && std::is_class_v<T>) {
    add_struct<T>(s);
    return "{\"kind\": \"struct\", \"cpp\": " + quote(cpp_name<T>()) + "}";
  } else {
    static_assert(always_false<T>, "a member type the schema does not know");
  }
}

template <class Msg> void topic(Schema &s, const rammp::Topic<Msg> &t) {
  add_struct<Msg>(s);
  const std::string name = cpp_name<Msg>();
  if (!s.message_index.contains(name)) {
    s.message_index[name] = s.messages.size();
    s.messages.push_back(name);
  }
  s.message_topics[name].emplace_back(t.name, t.type);
}

template <class Req, class Resp> void service(Schema &s, const rammp::Service<Req, Resp> &svc) {
  add_struct<Req>(s);
  add_struct<Resp>(s);
  s.services.push_back("{\"name\": " + quote(svc.name) + ", \"dds_type\": " + quote(svc.type) +
                       ", \"request\": " + quote(cpp_name<Req>()) +
                       ", \"response\": " + quote(cpp_name<Resp>()) + "}");
}

} // namespace

int main(int argc, char **argv) {
  Schema s;
  // Every rammp-rtps topic constant: a message with one topic gets it as its default.
  topic(s, rammp::kBaseOdom);
  topic(s, rammp::kTf);
  topic(s, rammp::kBaseImu);
  topic(s, rammp::kBaseJointStates);
  topic(s, rammp::kBaseBatteryState);
  topic(s, rammp::kBaseControlStatus);
  topic(s, rammp::kBaseTwistSetpoint);
  topic(s, rammp::kEStop);
  topic(s, rammp::kMibStatus);
  topic(s, rammp::kMibMotors);
  topic(s, rammp::kMcbDiagnostics);
  topic(s, rammp::kDriveCommand);
  topic(s, rammp::kJoystickXYTwist);
  topic(s, rammp::kJoystickMotorJog);
  topic(s, rammp::kJoystickSeatCommand);
  topic(s, rammp::kSeatCommand);
  topic(s, rammp::kPushAssistHandleForce);
  for (const rammp::AxisSpec &axis : rammp::kAxes) {
    topic(s, axis.command);
    topic(s, axis.state);
    topic(s, axis.tuning);
  }
  service(s, rammp::kBaseAcquireControl);
  service(s, rammp::kBaseReleaseControl);
  service(s, rammp::kBaseRevokeControl);

  std::ostringstream json;
  json << "{\n  \"structs\": [\n";
  for (std::size_t i = 0; i < s.struct_order.size(); ++i) {
    json << "    " << s.structs[s.struct_order[i]] << (i + 1 < s.struct_order.size() ? "," : "")
         << "\n";
  }
  json << "  ],\n  \"enums\": [\n";
  for (std::size_t i = 0; i < s.enum_order.size(); ++i) {
    json << "    " << s.enums[s.enum_order[i]] << (i + 1 < s.enum_order.size() ? "," : "") << "\n";
  }
  json << "  ],\n  \"messages\": [\n";
  for (std::size_t i = 0; i < s.messages.size(); ++i) {
    const std::string &name = s.messages[i];
    json << "    {\"cpp\": " << quote(name) << ", \"topics\": [";
    const auto &topics = s.message_topics[name];
    for (std::size_t t = 0; t < topics.size(); ++t) {
      json << (t ? ", " : "") << "{\"name\": " << quote(topics[t].first)
           << ", \"dds_type\": " << quote(topics[t].second) << "}";
    }
    json << "]}" << (i + 1 < s.messages.size() ? "," : "") << "\n";
  }
  json << "  ],\n  \"services\": [\n";
  for (std::size_t i = 0; i < s.services.size(); ++i) {
    json << "    " << s.services[i] << (i + 1 < s.services.size() ? "," : "") << "\n";
  }
  json << "  ]\n}\n";

  if (argc > 1) {
    std::ofstream out(argv[1], std::ios::binary);
    out << json.str();
    return out ? 0 : 1;
  }
  std::cout << json.str();
  return 0;
}
