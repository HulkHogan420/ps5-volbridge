// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/upnp_output_backend.hpp"

#include "discovery_util.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace ps5vol::host {

namespace {

constexpr const char *kService =
    "urn:schemas-upnp-org:service:RenderingControl:1";

std::string soap_envelope(const char *action, const std::string &params) {
  const std::string verb(action);
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
         "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
         "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
         "<s:Body><u:" +
         verb + " xmlns:u=\"" + kService + "\">" + params + "</u:" + verb +
         "></s:Body></s:Envelope>";
}

bool parse_xml_int(const std::string &text, int &out, int min_value,
                   int max_value) {
  if (text.empty()) return false;
  char *end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (!end || *end != '\0' || value < min_value || value > max_value)
    return false;
  out = static_cast<int>(value);
  return true;
}

} // namespace

bool UpnpRenderingOutputBackend::configure(const OutputConfig &cfg) {
  const bool changed = HttpOutputBase::configure(cfg);
  if (changed) control_url_.clear();
  return changed;
}

void UpnpRenderingOutputBackend::reset() {
  HttpOutputBase::reset();
  control_url_.clear();
}

bool UpnpRenderingOutputBackend::discover_control_url(std::string &error) {
  std::vector<std::pair<std::string, int>> endpoints;
  if (config_.port > 0) {
    endpoints.emplace_back(config_.scheme.empty() ? "http" : config_.scheme,
                           config_.port);
  } else {
    endpoints = {{config_.scheme.empty() ? "http" : config_.scheme, 1400},
                 {"http", 49152},
                 {"http", 80}};
  }
  std::vector<std::string> paths;
  if (!config_.base_path.empty()) {
    paths.push_back(config_.base_path);
  } else {
    paths = {"/description.xml", "/rootDesc.xml", "/upnp/description.xml"};
  }
  for (const auto &endpoint : endpoints) {
    for (const std::string &path : paths) {
      HttpRequest req;
      req.method = "GET";
      req.url = endpoint.first + "://" + config_.ip + ":" +
                std::to_string(endpoint.second) + path;
      req.timeout_ms = 800;
      HttpResponse resp;
      std::string ignored;
      if (!request_absolute(req, resp, ignored)) continue;
      if (resp.status != 200) continue;
      const std::string &xml = resp.body;
      size_t pos = 0;
      while ((pos = xml.find("<service>", pos)) != std::string::npos) {
        const size_t end = xml.find("</service>", pos);
        if (end == std::string::npos) break;
        const std::string service = xml.substr(pos, end - pos);
        if (service.find("RenderingControl") != std::string::npos) {
          const std::string control =
              ps5vol::discover::xml_tag(service, "controlURL");
          if (!control.empty()) {
            std::string base;
            if (control.rfind("http://", 0) == 0 ||
                control.rfind("https://", 0) == 0) {
              control_url_ = control;
            } else {
              base = endpoint.first + "://" + config_.ip + ":" +
                     std::to_string(endpoint.second);
              if (control[0] == '/') {
                control_url_ = base + control;
              } else {
                const size_t slash = path.rfind('/');
                control_url_ = base + path.substr(0, slash + 1) + control;
              }
            }
            return true;
          }
        }
        pos = end + 1;
      }
    }
  }
  error = "RenderingControl service not found";
  return false;
}

bool UpnpRenderingOutputBackend::soap(const char *action,
                                      const std::string &params,
                                      const char *soap_action,
                                      std::string &body, std::string &error) {
  if (control_url_.empty() && !discover_control_url(error)) return false;
  HttpRequest req;
  req.method = "POST";
  req.url = control_url_;
  req.timeout_ms = 2000;
  req.headers.emplace_back("Content-Type", "text/xml; charset=\"utf-8\"");
  req.headers.emplace_back("SOAPACTION", std::string("\"") + kService + "#" +
                                             soap_action + "\"");
  req.body = soap_envelope(action, params);
  HttpResponse response;
  if (!request_absolute(req, response, error)) return false;
  body = response.body;
  return true;
}

bool UpnpRenderingOutputBackend::fetch_status(int &volume_norm, int &mute,
                                              std::string &error) {
  const std::string params =
      "<InstanceID>0</InstanceID><Channel>Master</Channel>";
  std::string body;
  if (!soap("GetVolume", params, "GetVolume", body, error)) return false;
  int volume = 0;
  if (!parse_xml_int(ps5vol::discover::xml_tag(body, "CurrentVolume"), volume,
                     0, 100)) {
    error = "could not parse UPnP volume";
    return false;
  }
  if (!soap("GetMute", params, "GetMute", body, error)) return false;
  int muted = 0;
  if (!parse_xml_int(ps5vol::discover::xml_tag(body, "CurrentMute"), muted, 0,
                     1)) {
    error = "could not parse UPnP mute";
    return false;
  }
  volume_norm = volume;
  mute = muted;
  return true;
}

bool UpnpRenderingOutputBackend::write_volume(int target_norm,
                                              std::string &error) {
  const std::string params =
      "<InstanceID>0</InstanceID><Channel>Master</Channel>"
      "<DesiredVolume>" +
      std::to_string(target_norm) + "</DesiredVolume>";
  std::string body;
  return soap("SetVolume", params, "SetVolume", body, error);
}

bool UpnpRenderingOutputBackend::write_mute(int target, std::string &error) {
  const std::string params =
      "<InstanceID>0</InstanceID><Channel>Master</Channel>"
      "<DesiredMute>" +
      std::string(target ? "1" : "0") + "</DesiredMute>";
  std::string body;
  return soap("SetMute", params, "SetMute", body, error);
}

} // namespace ps5vol::host
