// SPDX-License-Identifier: GPL-3.0-or-later
/* OutputBackend implementation driven by a declarative HTTP profile. */
#pragma once

#include "outputs/http_transport.hpp"
#include "outputs/output_backend.hpp"
#include "outputs/profile.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ps5vol::host {

class HttpProfileOutput final : public OutputBackend {
public:
  HttpProfileOutput(OutputProfile profile,
                    std::unique_ptr<HttpTransport> transport);

  std::string id() const override;
  std::string display_name() const override;
  OutputCapabilities capabilities() const override;

  bool configure(const OutputConfig &cfg) override;
  const OutputConfig &config() const override { return config_; }

  bool is_open() const override { return opened_; }
  bool open() override;
  void reset() override;
  bool sync() override;

  void volume_up(int64_t now_ms) override;
  void volume_down(int64_t now_ms) override;
  void toggle_mute(int64_t now_ms) override;

  void note_attempt(int64_t now_ms) override;
  void mark_unsynced(int64_t now_ms) override;

  OutputState state() const override;

private:
  struct TemplateContext {
    std::string scheme;
    std::string ip;
    std::string base_path;
    int port = 0;
    int step = 1;
    int volume_dev = 0;
    int volume_norm = 0;
    int target_dev = 0;
    int target_norm = 0;
    int delta = 0;
    int mute = 0;
  };

  bool run_step(const ProfileRequestStep &step, const TemplateContext &ctx,
                std::string &error, HttpResponse *response);
  bool run_steps(const std::vector<ProfileRequestStep> &steps,
                 const TemplateContext &ctx, std::string &error);
  bool build_url(const std::string &path_template, const TemplateContext &ctx,
                 std::string &url, std::string &error) const;
  bool fetch_status(std::string &error);
  bool ensure_synced(int64_t now_ms);
  bool send_mute(int target, int64_t now_ms);
  void send_volume_delta(int delta, int64_t now_ms);
  int device_to_norm(int dev) const;
  int norm_to_device(int norm) const;
  int effective_port() const;
  std::string basic_path() const;
  bool resolve_template_value(const TemplateContext &ctx,
                              const std::string &name,
                              std::string &value) const;
  void set_error(const std::string &message);

  OutputProfile profile_;
  std::unique_ptr<HttpTransport> transport_;
  OutputConfig config_;
  bool configured_ = false;
  bool opened_ = false;
  int volume_ = -1;
  int mute_ = -1;
  bool synced_ = false;
  int64_t last_sync_ms_ = 0;
  int64_t last_attempt_ms_ = 0;
  std::string last_error_;
  int64_t last_error_ms_ = 0;
};

} // namespace ps5vol::host
