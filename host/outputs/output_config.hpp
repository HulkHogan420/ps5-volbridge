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

} // namespace ps5vol::host
