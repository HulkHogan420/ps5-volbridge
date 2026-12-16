/* Local-network WiiM/Linkplay discovery for the settings page. */
#pragma once

#include <string>

/* Sends SSDP M-SEARCH requests for UPnP MediaRenderer devices, fetches each
 * responder's description.xml, keeps Linkplay/WiiM devices and returns a JSON
 * array:
 *   [{"ip":"192.168.1.50","name":"Living Room","model":"WiiM Amp",
 *     "manufacturer":"Linkplay Technology Inc.","uuid":"..."}]
 * Blocking (roughly timeout_ms plus description fetches). Returns "[]" when
 * nothing is found or sockets fail. */
std::string discover_wiim_json(int timeout_ms = 2200);
