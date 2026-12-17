// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/panasonic_output_backend.hpp"

#include "discovery_util.hpp"

#include <cstdlib>
#include <string>

namespace ps5vol::host {

namespace {

constexpr const char *kService = "schemas-upnp-org:service:RenderingControl:1";

std::string envelope(const char *action, const std::string &params) {
  const std::string verb(action);
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
         "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
         "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
         "<s:Body><m:" +
         verb + " xmlns:m=\"urn:" + kService + "\">" + params + "</m:" + verb +
         "></s:Body></s:Envelope>";
}

} // namespace

bool PanasonicOutputBackend::soap(const char *action, const std::string &params,
                                  const char *soap_action, std::string &body,
                                  std::string &error) {
  std::vector<std::pair<std::string, std::string>> headers;
  headers.emplace_back("Content-Type", "text/xml; charset=utf-8");
  headers.emplace_back("SOAPAction", std::string("\"urn:") + kService + "#" +
                                         soap_action + "\"");
  HttpResponse response;
  if (!request("POST", "/dmr/control_0", headers, envelope(action, params),
               response, error))
    return false;
  body = response.body;
  return true;
}

bool PanasonicOutputBackend::fetch_status(int &volume_norm, int &mute,
                                          std::string &error) {
  const std::string params =
      "<InstanceID>0</InstanceID><Channel>Master</Channel>";
  std::string body;
  if (!soap("GetVolume", params, "GetVolume", body, error)) return false;
  const std::string vol = ps5vol::discover::xml_tag(body, "CurrentVolume");
  char *end = nullptr;
  const long volume = std::strtol(vol.c_str(), &end, 10);
  if (vol.empty() || !end || *end != '\0' || volume < 0 || volume > 100) {
    error = "could not parse Panasonic volume";
    return false;
  }
  if (!soap("GetMute", params, "GetMute", body, error)) return false;
  const std::string muted = ps5vol::discover::xml_tag(body, "CurrentMute");
  char *muted_end = nullptr;
  const long mute_value = std::strtol(muted.c_str(), &muted_end, 10);
  if (muted.empty() || !muted_end || *muted_end != '\0' ||
      (mute_value != 0 && mute_value != 1)) {
    error = "could not parse Panasonic mute";
    return false;
  }
  volume_norm = static_cast<int>(volume);
  mute = static_cast<int>(mute_value);
  return true;
}

bool PanasonicOutputBackend::write_volume(int target_norm, std::string &error) {
  const std::string params =
      "<InstanceID>0</InstanceID><Channel>Master</Channel>"
      "<DesiredVolume>" +
      std::to_string(target_norm) + "</DesiredVolume>";
  std::string body;
  return soap("SetVolume", params, "SetVolume", body, error);
}

bool PanasonicOutputBackend::write_mute(int target, std::string &error) {
  const std::string params =
      "<InstanceID>0</InstanceID><Channel>Master</Channel>"
      "<DesiredMute>" +
      std::string(target ? "1" : "0") + "</DesiredMute>";
  std::string body;
  return soap("SetMute", params, "SetMute", body, error);
}

} // namespace ps5vol::host
