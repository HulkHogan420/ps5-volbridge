// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/profile.hpp"

#include "json_value.hpp"

#include <regex.h>

#include <initializer_list>
#include <string>

namespace ps5vol::host {

namespace {

bool is_ascii_printable_without_space(char c) {
  const unsigned char u = static_cast<unsigned char>(c);
  return u >= 0x21 && u <= 0x7e;
}

bool valid_profile_id(const std::string &id) {
  if (id.empty() || id.size() > 48) return false;
  for (const unsigned char c : id) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    if (!ok) return false;
  }
  return true;
}

bool check_keys(const json::Value &obj,
                std::initializer_list<const char *> keys, const char *context,
                std::string &error) {
  if (!obj.is_object()) {
    error = std::string(context) + " must be an object";
    return false;
  }
  for (const auto &entry : obj.object) {
    bool found = false;
    for (const char *key : keys) {
      if (entry.first == key) {
        found = true;
        break;
      }
    }
    if (!found) {
      error = std::string(context) + ": unknown key '" + entry.first + "'";
      return false;
    }
  }
  return true;
}

bool get_required_string(const json::Value &obj, const char *key,
                         std::string &out, const char *context,
                         std::string &error) {
  const json::Value *v = obj.find(key);
  if (!v || !v->is_string()) {
    error = std::string(context) + ": missing string '" + key + "'";
    return false;
  }
  out = v->string_value;
  return true;
}

bool get_optional_string(const json::Value &obj, const char *key,
                         std::string &out, const char *context,
                         std::string &error) {
  const json::Value *v = obj.find(key);
  if (!v) return true;
  if (!v->is_string()) {
    error = std::string(context) + ": '" + key + "' must be a string";
    return false;
  }
  out = v->string_value;
  return true;
}

bool get_optional_int(const json::Value &obj, const char *key, int &out,
                      const char *context, std::string &error) {
  const json::Value *v = obj.find(key);
  if (!v) return true;
  if (!json::to_int(*v, out)) {
    error = std::string(context) + ": '" + key + "' must be an integer";
    return false;
  }
  return true;
}

bool get_optional_bool(const json::Value &obj, const char *key, bool &out,
                       const char *context, std::string &error) {
  const json::Value *v = obj.find(key);
  if (!v) return true;
  if (!v->is_bool()) {
    error = std::string(context) + ": '" + key + "' must be a boolean";
    return false;
  }
  out = v->bool_value;
  return true;
}

bool valid_placeholder_name(std::string_view name) {
  static const char *const kNames[] = {
      "ip",          "scheme",       "port",   "base_path",   "volume",
      "volume_norm", "volume_ratio", "target", "target_norm", "target_ratio",
      "step",        "delta",        "mute"};
  for (const char *allowed : kNames)
    if (name == allowed) return true;
  return false;
}

bool placeholder_start(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool validate_placeholders(const std::string &text, const char *context,
                           std::string &error) {
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '{' || i + 1 >= text.size() ||
        !placeholder_start(text[i + 1]))
      continue;
    const size_t close = text.find('}', i + 1);
    if (close == std::string::npos) {
      error = std::string(context) + ": unclosed '{' in template";
      return false;
    }
    const std::string_view name(text.data() + i + 1, close - i - 1);
    if (!valid_placeholder_name(name)) {
      error = std::string(context) + ": unknown placeholder '{" +
              std::string(name) + "}'";
      return false;
    }
    i = close;
  }
  return true;
}

bool valid_header_name(const std::string &name) {
  if (name.empty() || name.size() > 64) return false;
  for (const unsigned char c : name) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '-' || c == '_';
    if (!ok) return false;
  }
  return true;
}

std::string lower_ascii(std::string s) {
  for (char &c : s)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return s;
}

bool parse_headers(const json::Value &obj,
                   std::vector<std::pair<std::string, std::string>> &out,
                   const char *context, std::string &error) {
  if (!obj.is_object()) {
    error = std::string(context) + ": headers must be an object";
    return false;
  }
  if (obj.object.size() > kOutputProfileMaxHeaders) {
    error = std::string(context) + ": too many headers";
    return false;
  }
  for (const auto &entry : obj.object) {
    const std::string lname = lower_ascii(entry.first);
    if (!valid_header_name(entry.first)) {
      error = std::string(context) + ": invalid header name";
      return false;
    }
    if (lname == "host" || lname == "content-length" || lname == "connection" ||
        lname == "transfer-encoding") {
      error =
          std::string(context) + ": header '" + entry.first + "' is reserved";
      return false;
    }
    bool bad_header_value =
        !entry.second.is_string() || entry.second.string_value.size() > 256;
    if (!bad_header_value) {
      for (const unsigned char c : entry.second.string_value) {
        if ((c < 0x20 && c != '\t') || c == 0x7f) {
          bad_header_value = true;
          break;
        }
      }
    }
    if (bad_header_value) {
      error = std::string(context) + ": invalid header value";
      return false;
    }
    out.emplace_back(entry.first, entry.second.string_value);
  }
  return true;
}

bool parse_request_step(const json::Value &obj, ProfileRequestStep &out,
                        bool is_status, const char *context,
                        std::string &error) {
  if (is_status) {
    if (!check_keys(obj,
                    {"method", "path", "headers", "body", "volume", "mute"},
                    context, error))
      return false;
  } else if (!check_keys(obj, {"method", "path", "headers", "body"}, context,
                         error)) {
    return false;
  }
  out = ProfileRequestStep{};
  get_optional_string(obj, "method", out.method, context, error);
  if (!error.empty()) return false;
  if (out.method != "GET" && out.method != "POST" && out.method != "PUT") {
    error = std::string(context) + ": method must be GET, POST or PUT";
    return false;
  }
  if (!get_required_string(obj, "path", out.path, context, error)) return false;
  if (out.path.empty() || out.path[0] != '/' || out.path.size() > 512) {
    error =
        std::string(context) + ": path must start with '/' and be <=512 bytes";
    return false;
  }
  for (const char c : out.path) {
    if (!is_ascii_printable_without_space(c)) {
      error = std::string(context) + ": invalid character in path";
      return false;
    }
  }
  if (!validate_placeholders(out.path, context, error)) return false;
  if (const json::Value *headers = obj.find("headers")) {
    if (!parse_headers(*headers, out.headers, context, error)) return false;
  }
  if (!get_optional_string(obj, "body", out.body, context, error)) return false;
  if (out.body.size() > kOutputProfileMaxBody) {
    error = std::string(context) + ": body too large";
    return false;
  }
  if (!validate_placeholders(out.body, context, error)) return false;
  return true;
}

bool parse_value_parser(const json::Value &obj, ProfileValueParser &out,
                        bool required, const char *context,
                        std::string &error) {
  out = ProfileValueParser{};
  if (!check_keys(obj, {"type", "path", "pattern", "scale"}, context, error))
    return false;
  std::string type;
  if (!get_required_string(obj, "type", type, context, error)) return false;
  if (const json::Value *scale_v = obj.find("scale")) {
    double scale = 0.0;
    if (!json::to_double(*scale_v, scale) || scale <= 0.0 || scale > 100000.0) {
      error = std::string(context) + ": 'scale' must be a positive number";
      return false;
    }
    out.scale = scale;
  }
  if (type == "json") {
    if (!check_keys(obj, {"type", "path", "scale"}, context, error))
      return false;
    out.kind = ProfileValueParser::Kind::Json;
    if (!get_required_string(obj, "path", out.expr, context, error))
      return false;
    if (out.expr.empty() || out.expr.size() > 128) {
      error = std::string(context) + ": invalid JSON path";
      return false;
    }
    for (const unsigned char c : out.expr) {
      const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                      c == '.' || c == '$';
      if (!ok) {
        error = std::string(context) + ": invalid JSON path";
        return false;
      }
    }
  } else if (type == "regex") {
    if (!check_keys(obj, {"type", "pattern", "scale"}, context, error))
      return false;
    out.kind = ProfileValueParser::Kind::Regex;
    if (!get_required_string(obj, "pattern", out.expr, context, error))
      return false;
    if (out.expr.empty() || out.expr.size() > 256) {
      error = std::string(context) + ": invalid regex pattern";
      return false;
    }
    regex_t re{};
    if (regcomp(&re, out.expr.c_str(), REG_EXTENDED) != 0) {
      error = std::string(context) + ": invalid regex pattern";
      return false;
    }
    regfree(&re);
  } else {
    (void)required;
    error = std::string(context) + ": type must be 'json' or 'regex'";
    return false;
  }
  return true;
}

bool parse_steps(const json::Value &obj, const char *key,
                 std::vector<ProfileRequestStep> &out, bool required,
                 const char *context, std::string &error) {
  const json::Value *v = obj.find(key);
  if (!v) {
    if (required) {
      error = std::string(context) + ": missing '" + key + "'";
      return false;
    }
    return true;
  }
  if (!v->is_array() || v->array.empty() ||
      v->array.size() > kOutputProfileMaxSteps) {
    error = std::string(context) + ": '" + key + "' must have 1-" +
            std::to_string(kOutputProfileMaxSteps) + " request steps";
    return false;
  }
  for (size_t i = 0; i < v->array.size(); ++i) {
    ProfileRequestStep step;
    const std::string step_ctx =
        std::string(context) + "." + key + "[" + std::to_string(i) + "]";
    if (!parse_request_step(v->array[i], step, false, step_ctx.c_str(), error))
      return false;
    out.push_back(std::move(step));
  }
  return true;
}

bool parse_string_list(const json::Value &obj, const char *key,
                       std::vector<std::string> &out, const char *context,
                       std::string &error) {
  const json::Value *v = obj.find(key);
  if (!v) return true;
  if (!v->is_array() || v->array.size() > 8) {
    error = std::string(context) + ": '" + key +
            "' must be an array of up to 8 strings";
    return false;
  }
  for (const auto &item : v->array) {
    if (!item.is_string() || item.string_value.empty() ||
        item.string_value.size() > 128) {
      error = std::string(context) + ": invalid string in '" + key + "'";
      return false;
    }
    out.push_back(item.string_value);
  }
  return true;
}

} // namespace

bool valid_output_profile_id(const std::string &id) {
  return valid_profile_id(id);
}

bool parse_output_profile_json(const std::string &text, OutputProfile &out,
                               std::string &error) {
  error.clear();
  out = OutputProfile{};
  if (text.size() > kOutputProfileMaxBytes) {
    error = "profile is too large";
    return false;
  }
  json::Value root;
  if (!json::parse(text, root, &error)) return false;
  if (!check_keys(root,
                  {"schema", "id", "name", "description", "base", "volume",
                   "status", "commands", "discovery"},
                  "profile", error))
    return false;
  int schema = 0;
  const json::Value *schema_v = root.find("schema");
  if (!schema_v || !json::to_int(*schema_v, schema) || schema != 1) {
    error = "profile: schema must be 1";
    return false;
  }
  out.schema = schema;
  if (!get_required_string(root, "id", out.id, "profile", error)) return false;
  if (!valid_profile_id(out.id)) {
    error = "profile: id must be 1-48 characters of [A-Za-z0-9_.-]";
    return false;
  }
  if (!get_required_string(root, "name", out.name, "profile", error))
    return false;
  if (out.name.empty() || out.name.size() > 80) {
    error = "profile: name must be 1-80 characters";
    return false;
  }
  if (!get_optional_string(root, "description", out.description, "profile",
                           error))
    return false;
  if (out.description.size() > 200) {
    error = "profile: description too long";
    return false;
  }

  if (const json::Value *base = root.find("base")) {
    if (!check_keys(*base, {"scheme", "port", "path"}, "profile.base", error))
      return false;
    if (const json::Value *scheme = base->find("scheme")) {
      if (!scheme->is_string() ||
          (scheme->string_value != "http" && scheme->string_value != "https")) {
        error = "profile.base: scheme must be http or https";
        return false;
      }
      out.default_scheme = scheme->string_value;
    }
    if (!get_optional_int(*base, "port", out.default_port, "profile.base",
                          error))
      return false;
    if (out.default_port < 0 || out.default_port > 65535) {
      error = "profile.base: port must be 0-65535";
      return false;
    }
    if (!get_optional_string(*base, "path", out.base_path, "profile.base",
                             error))
      return false;
    if (!out.base_path.empty()) {
      if (out.base_path[0] != '/' || out.base_path.size() > 128) {
        error = "profile.base: path must start with '/' and be <=128 bytes";
        return false;
      }
      for (const char c : out.base_path) {
        if (!is_ascii_printable_without_space(c)) {
          error = "profile.base: invalid character in path";
          return false;
        }
      }
    }
  }

  if (const json::Value *volume = root.find("volume")) {
    if (!check_keys(*volume, {"min", "max", "unmute_on_volume", "mode"},
                    "profile.volume", error))
      return false;
    if (!get_optional_int(*volume, "min", out.volume_min, "profile.volume",
                          error))
      return false;
    if (!get_optional_int(*volume, "max", out.volume_max, "profile.volume",
                          error))
      return false;
    if (out.volume_min < -100000 || out.volume_max > 100000 ||
        out.volume_max <= out.volume_min) {
      error = "profile.volume: invalid min/max range";
      return false;
    }
    if (!get_optional_bool(*volume, "unmute_on_volume", out.unmute_on_volume,
                           "profile.volume", error))
      return false;
    if (const json::Value *mode = volume->find("mode")) {
      if (!mode->is_string() || (mode->string_value != "absolute" &&
                                 mode->string_value != "relative")) {
        error = "profile.volume: mode must be 'absolute' or 'relative'";
        return false;
      }
      out.relative_volume = mode->string_value == "relative";
    }
  }

  const json::Value *status = root.find("status");
  if (!status) {
    error = "profile: missing 'status'";
    return false;
  }
  if (!parse_request_step(*status, out.status, true, "profile.status", error))
    return false;
  const json::Value *volume_parser = status->find("volume");
  if (!volume_parser ||
      !parse_value_parser(*volume_parser, out.volume_parser, true,
                          "profile.status.volume", error))
    return false;
  if (const json::Value *mute_parser = status->find("mute")) {
    if (!parse_value_parser(*mute_parser, out.mute_parser, false,
                            "profile.status.mute", error))
      return false;
  }

  const json::Value *commands = root.find("commands");
  if (!commands) {
    error = "profile: missing 'commands'";
    return false;
  }
  if (!check_keys(
          *commands,
          {"volume_up", "volume_down", "mute_on", "mute_off", "mute_toggle"},
          "profile.commands", error))
    return false;
  if (!parse_steps(*commands, "volume_up", out.volume_up, true,
                   "profile.commands", error))
    return false;
  if (!parse_steps(*commands, "volume_down", out.volume_down, true,
                   "profile.commands", error))
    return false;
  if (!parse_steps(*commands, "mute_on", out.mute_on, false, "profile.commands",
                   error))
    return false;
  if (!parse_steps(*commands, "mute_off", out.mute_off, false,
                   "profile.commands", error))
    return false;
  if (!parse_steps(*commands, "mute_toggle", out.mute_toggle, false,
                   "profile.commands", error))
    return false;
  if (out.mute_on.empty() != out.mute_off.empty()) {
    error = "profile.commands: mute_on and mute_off must be provided together";
    return false;
  }

  if (const json::Value *discovery = root.find("discovery")) {
    if (!check_keys(*discovery, {"manufacturer", "model", "name"},
                    "profile.discovery", error))
      return false;
    if (!parse_string_list(*discovery, "manufacturer",
                           out.discovery.manufacturer, "profile.discovery",
                           error) ||
        !parse_string_list(*discovery, "model", out.discovery.model,
                           "profile.discovery", error) ||
        !parse_string_list(*discovery, "name", out.discovery.name,
                           "profile.discovery", error))
      return false;
    if (!ps5vol::discover::discovery_rule_has_patterns(out.discovery)) {
      error = "profile.discovery: at least one match pattern is required";
      return false;
    }
  }
  return true;
}

} // namespace ps5vol::host
