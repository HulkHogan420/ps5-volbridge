// SPDX-License-Identifier: GPL-3.0-or-later
/* Local-network SSDP/UPnP discovery enriched with output/profile matches. */
#pragma once

#include "discovery_util.hpp"

#include <pthread.h>

#include <cstdint>
#include <string>
#include <vector>

namespace ps5vol::host {

struct DiscoverableOutput {
  std::string id;
  std::string display_name;
  bool builtin = true;
  std::vector<ps5vol::discover::DiscoveryRule> rules;
};

class DiscoveryService {
public:
  /* Sends SSDP M-SEARCH requests for UPnP MediaRenderer devices, fetches each
   * responder's description.xml, keeps devices that match at least one
   * registered output/profile rule and returns a JSON array:
   *   [{"ip":"192.168.1.50","name":"Living Room","model":"WiiM Amp",
   *     "manufacturer":"Linkplay Technology Inc.","uuid":"...",
   *     "model_number":"...", "model_description":"...",
   *     "serial_number":"...", "device_type":"...",
   *     "matches":[{"id":"wiim","name":"WiiM / Linkplay","builtin":true}]}]
   * Blocking (roughly timeout_ms plus description fetches). Returns "[]" when
   * nothing is found or sockets fail. */
  std::string discover(int timeout_ms,
                       const std::vector<DiscoverableOutput> &outputs);

  /* Drops the short result cache after output/profile rules change. */
  void invalidate();

private:
  pthread_mutex_t cache_mu_ = PTHREAD_MUTEX_INITIALIZER;
  std::string cache_json_;
  int64_t cache_ms_ = 0;
};

DiscoveryService &discovery_service();

} // namespace ps5vol::host
