// SPDX-License-Identifier: GPL-3.0-or-later
/* Local-network WiiM/Linkplay discovery for the settings page. */
#pragma once

#include <pthread.h>

#include <cstdint>
#include <string>

namespace ps5vol::host {

class DiscoveryService {
public:
  /* Sends SSDP M-SEARCH requests for UPnP MediaRenderer devices, fetches each
   * responder's description.xml, keeps Linkplay/WiiM devices and returns a
   * JSON array:
   *   [{"ip":"192.168.1.50","name":"Living Room","model":"WiiM Amp",
   *     "manufacturer":"Linkplay Technology Inc.","uuid":"..."}]
   * Blocking (roughly timeout_ms plus description fetches). Returns "[]" when
   * nothing is found or sockets fail. */
  std::string discover(int timeout_ms = 1800);

private:
  pthread_mutex_t cache_mu_ = PTHREAD_MUTEX_INITIALIZER;
  std::string cache_json_;
  int64_t cache_ms_ = 0;
};

DiscoveryService &discovery_service();

} // namespace ps5vol::host
