// SPDX-License-Identifier: GPL-3.0-or-later
#include "ps5_net.hpp"

#include <pthread.h>

#include <cstddef>

extern "C" {
int sceNetInit(void);
int sceNetPoolCreate(const char *, int, int);
int sceSslInit(size_t);
int sceHttpInit(int, int, size_t);
int sceHttpCreateTemplate(int, const char *, int, int);
int sceHttpsSetSslCallback(int, void *, void *);
int sceHttpSetResponseHeaderMaxSize(int, size_t);
int sceHttpSetResolveTimeOut(int, unsigned int);
int sceHttpSetConnectTimeOut(int, unsigned int);
int sceHttpSetSendTimeOut(int, unsigned int);
int sceHttpSetRecvTimeOut(int, unsigned int);
}

namespace ps5vol::host {

namespace {

constexpr unsigned int kHttpTimeoutUs = 2u * 1000u * 1000u;

pthread_mutex_t g_http_mu;
pthread_once_t g_http_mu_once = PTHREAD_ONCE_INIT;
int g_http_ctx = -1;
int g_http_tmpl = -1;

int ssl_accept_all(void) {
  return 0;
}

void init_http_mutex() {
  pthread_mutexattr_t attr;
  pthread_mutexattr_init(&attr);
  pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
  pthread_mutex_init(&g_http_mu, &attr);
  pthread_mutexattr_destroy(&attr);
}

} // namespace

bool ps5_net_ensure(int &net_mem_id, int &ssl_ctx_id, Ps5NetInitError *error) {
  static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
  static bool net_inited = false;
  static int net_mem = -1;
  static int ssl_ctx = -1;
  pthread_mutex_lock(&mu);
  if (!net_inited) {
    const int rc = sceNetInit();
    if (rc != 0) {
      if (error) {
        error->stage = 0;
        error->rc = rc;
      }
      pthread_mutex_unlock(&mu);
      return false;
    }
    net_inited = true;
  }
  if (net_mem < 0) {
    const int rc = sceNetPoolCreate("ps5vol", 32 * 1024, 0);
    if (rc < 0) {
      if (error) {
        error->stage = 1;
        error->rc = rc;
      }
      pthread_mutex_unlock(&mu);
      return false;
    }
    net_mem = rc;
  }
  if (ssl_ctx < 0) {
    const int rc = sceSslInit(256 * 1024);
    if (rc < 0) {
      if (error) {
        error->stage = 2;
        error->rc = rc;
      }
      pthread_mutex_unlock(&mu);
      return false;
    }
    ssl_ctx = rc;
  }
  net_mem_id = net_mem;
  ssl_ctx_id = ssl_ctx;
  pthread_mutex_unlock(&mu);
  return true;
}

void ps5_http_lock() {
  pthread_once(&g_http_mu_once, init_http_mutex);
  pthread_mutex_lock(&g_http_mu);
}

void ps5_http_unlock() {
  pthread_mutex_unlock(&g_http_mu);
}

bool ps5_http_ensure(int &http_ctx_id, int &template_id,
                     Ps5HttpInitError *error) {
  int net_mem = -1, ssl_ctx = -1;
  Ps5NetInitError net_err;
  if (!ps5_net_ensure(net_mem, ssl_ctx, &net_err)) {
    if (error) {
      error->net = net_err;
      error->http_rc = 0;
      error->template_rc = 0;
    }
    return false;
  }
  if (g_http_ctx < 0) {
    const int rc = sceHttpInit(net_mem, ssl_ctx, 1024 * 1024);
    if (rc < 0) {
      if (error) {
        error->net = Ps5NetInitError{};
        error->http_rc = rc;
        error->template_rc = 0;
      }
      return false;
    }
    g_http_ctx = rc;
  }
  if (g_http_tmpl < 0) {
    const int tmpl = sceHttpCreateTemplate(g_http_ctx, "ps5vol/1.0", 2, 1);
    if (tmpl < 0) {
      if (error) {
        error->net = Ps5NetInitError{};
        error->http_rc = 0;
        error->template_rc = tmpl;
      }
      return false;
    }
    (void)sceHttpSetResponseHeaderMaxSize(tmpl, 0x2000);
    (void)sceHttpSetResolveTimeOut(tmpl, kHttpTimeoutUs);
    (void)sceHttpSetConnectTimeOut(tmpl, kHttpTimeoutUs);
    (void)sceHttpSetSendTimeOut(tmpl, kHttpTimeoutUs);
    (void)sceHttpSetRecvTimeOut(tmpl, kHttpTimeoutUs);
    (void)sceHttpsSetSslCallback(tmpl, reinterpret_cast<void *>(ssl_accept_all),
                                 nullptr);
    g_http_tmpl = tmpl;
  }
  http_ctx_id = g_http_ctx;
  template_id = g_http_tmpl;
  return true;
}

} // namespace ps5vol::host
