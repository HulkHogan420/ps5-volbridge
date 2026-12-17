// SPDX-License-Identifier: GPL-3.0-or-later
/* Shared one-time PS5 libnet/libssl/libhttp initialization for host HTTP
 * clients. The console allows a single sceHttp context/template per process,
 * so the built-in WiiM client and custom HTTP profile transport share them
 * and serialize their requests with Ps5HttpLock. */
#pragma once

namespace ps5vol::host {

struct Ps5NetInitError {
  int stage = 0; /* 0 sceNetInit, 1 sceNetPoolCreate, 2 sceSslInit */
  int rc = 0;
};

struct Ps5HttpInitError {
  Ps5NetInitError net;
  int http_rc = 0;
  int template_rc = 0;
};

bool ps5_net_ensure(int &net_mem_id, int &ssl_ctx_id,
                    Ps5NetInitError *error = nullptr);

void ps5_http_lock();
void ps5_http_unlock();

/* Requires ps5_http_lock to be held. Creates the shared sceHttp context and
 * configured template on first use and returns their ids. */
bool ps5_http_ensure(int &http_ctx_id, int &template_id,
                     Ps5HttpInitError *error = nullptr);

/* Scoped recursive lock for all sceHttp use in the host process. */
class Ps5HttpLock {
public:
  Ps5HttpLock() { ps5_http_lock(); }
  ~Ps5HttpLock() { ps5_http_unlock(); }
  Ps5HttpLock(const Ps5HttpLock &) = delete;
  Ps5HttpLock &operator=(const Ps5HttpLock &) = delete;
};

} // namespace ps5vol::host
