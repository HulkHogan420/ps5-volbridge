// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/output_registry.hpp"

#include <utility>

namespace ps5vol::host {

void OutputRegistry::register_output(
    const std::string &id, const std::string &display_name,
    const OutputCapabilities &capabilities, bool builtin, Factory factory,
    const std::vector<ps5vol::discover::DiscoveryRule> &discovery_rules,
    const std::vector<std::string> &credential_keys, bool supports_pairing) {
  pthread_mutex_lock(&mu_);
  for (Entry &entry : entries_) {
    if (entry.descriptor.id == id) {
      entry.descriptor.display_name = display_name;
      entry.descriptor.capabilities = capabilities;
      entry.descriptor.builtin = builtin;
      entry.descriptor.discovery_rules = discovery_rules;
      entry.descriptor.credential_keys = credential_keys;
      entry.descriptor.supports_pairing = supports_pairing;
      entry.factory = std::move(factory);
      ++generation_;
      pthread_mutex_unlock(&mu_);
      return;
    }
  }
  Entry entry;
  entry.descriptor.id = id;
  entry.descriptor.display_name = display_name;
  entry.descriptor.capabilities = capabilities;
  entry.descriptor.builtin = builtin;
  entry.descriptor.discovery_rules = discovery_rules;
  entry.descriptor.credential_keys = credential_keys;
  entry.descriptor.supports_pairing = supports_pairing;
  entry.factory = std::move(factory);
  entries_.push_back(std::move(entry));
  ++generation_;
  pthread_mutex_unlock(&mu_);
}

bool OutputRegistry::has(const std::string &id) const {
  pthread_mutex_lock(&mu_);
  bool found = false;
  for (const Entry &entry : entries_) {
    if (entry.descriptor.id == id) {
      found = true;
      break;
    }
  }
  pthread_mutex_unlock(&mu_);
  return found;
}

std::unique_ptr<OutputBackend>
OutputRegistry::create(const std::string &id) const {
  Factory factory;
  bool found = false;
  pthread_mutex_lock(&mu_);
  for (const Entry &entry : entries_) {
    if (entry.descriptor.id == id) {
      factory = entry.factory;
      found = true;
      break;
    }
  }
  pthread_mutex_unlock(&mu_);
  return found && factory ? factory() : nullptr;
}

std::vector<OutputDescriptor> OutputRegistry::list() const {
  std::vector<OutputDescriptor> out;
  pthread_mutex_lock(&mu_);
  out.reserve(entries_.size());
  for (const Entry &entry : entries_)
    out.push_back(entry.descriptor);
  pthread_mutex_unlock(&mu_);
  return out;
}

bool OutputRegistry::unregister_output(const std::string &id) {
  pthread_mutex_lock(&mu_);
  bool removed = false;
  for (auto it = entries_.begin(); it != entries_.end(); ++it) {
    if (it->descriptor.id == id && !it->descriptor.builtin) {
      entries_.erase(it);
      ++generation_;
      removed = true;
      break;
    }
  }
  pthread_mutex_unlock(&mu_);
  return removed;
}

uint64_t OutputRegistry::generation() const {
  pthread_mutex_lock(&mu_);
  const uint64_t gen = generation_;
  pthread_mutex_unlock(&mu_);
  return gen;
}

} // namespace ps5vol::host
