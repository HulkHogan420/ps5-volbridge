// SPDX-License-Identifier: GPL-3.0-or-later
/* Output backend registry. Built-in adapters and future user-defined outputs
 * are looked up by stable output ID. */
#pragma once

#include "discovery_util.hpp"
#include "outputs/output_backend.hpp"

#include <pthread.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ps5vol::host {

struct OutputDescriptor {
  std::string id;
  std::string display_name;
  OutputCapabilities capabilities;
  bool builtin = true;
  std::vector<ps5vol::discover::DiscoveryRule> discovery_rules;
  std::vector<std::string> credential_keys;
  bool supports_pairing = false;
};

class OutputRegistry {
public:
  using Factory = std::function<std::unique_ptr<OutputBackend>()>;

  void register_output(
      const std::string &id, const std::string &display_name,
      const OutputCapabilities &capabilities, bool builtin, Factory factory,
      const std::vector<ps5vol::discover::DiscoveryRule> &discovery_rules = {},
      const std::vector<std::string> &credential_keys = {},
      bool supports_pairing = false);
  bool has(const std::string &id) const;
  std::unique_ptr<OutputBackend> create(const std::string &id) const;
  std::vector<OutputDescriptor> list() const;
  bool unregister_output(const std::string &id);
  uint64_t generation() const;

  static const char *default_id() { return "wiim"; }

private:
  struct Entry {
    OutputDescriptor descriptor;
    Factory factory;
  };
  mutable pthread_mutex_t mu_ = PTHREAD_MUTEX_INITIALIZER;
  std::vector<Entry> entries_;
  uint64_t generation_ = 0;
};

OutputRegistry &output_registry();

} // namespace ps5vol::host
