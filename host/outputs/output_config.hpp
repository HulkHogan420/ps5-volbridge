// SPDX-License-Identifier: GPL-3.0-or-later
/* Maps parsed config.ini values to a backend-neutral output configuration. */
#pragma once

#include "config_util.hpp"
#include "outputs/output_backend.hpp"

namespace ps5vol::host {

inline OutputConfig
output_config_from_values(const ps5vol::web::ConfigValues &values) {
  OutputConfig cfg;
  cfg.id = values.output.empty() ? "wiim" : values.output;
  cfg.ip = values.wiim_ip;
  const bool custom = cfg.id.rfind("custom:", 0) == 0;
  /* wiim_scheme is the legacy built-in WiiM transport setting; custom and
   * other built-in outputs use their own default/profile scheme so legacy
   * config files cannot override them. */
  cfg.scheme =
      (cfg.id == "wiim" && !custom) ? values.wiim_scheme : std::string();
  cfg.step = values.volume_step;
  return cfg;
}

/* True when a newly loaded config differs from the configuration currently
 * held by a backend. Empty scheme/port in `next` mean "backend default", so
 * the backend's resolved values are intentionally not compared in that case.
 * Options are included so credential/pairing updates trigger a reload. */
inline bool output_config_differs(const OutputConfig &current,
                                  const OutputConfig &next) {
  if (current.id != next.id || current.ip != next.ip ||
      current.step != next.step || current.base_path != next.base_path ||
      current.options != next.options)
    return true;
  if (!next.scheme.empty() && current.scheme != next.scheme) return true;
  if (next.port > 0 && current.port != next.port) return true;
  return false;
}

} // namespace ps5vol::host
