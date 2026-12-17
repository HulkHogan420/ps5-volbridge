// SPDX-License-Identifier: GPL-3.0-or-later
#include "config_util.hpp"
#include "pin_hash_util.hpp"

#include <cassert>
#include <cstdio>
#include <string>

using namespace ps5vol::web;

int main() {
  uint8_t salt[kPinSaltBytes];
  for (size_t i = 0; i < sizeof(salt); ++i)
    salt[i] = static_cast<uint8_t>(i);

  // Known PBKDF2-HMAC-SHA256 vectors (Python hashlib.pbkdf2_hmac).
  const std::string encoded = encode_pin_hash("secret1", salt, 4096);
  assert(encoded ==
         "pbkdf2-sha256$4096$000102030405060708090a0b0c0d0e0f$"
         "77920132e7278ba6f9f16971b650cc56dd978f926c83465637e39995e2f4de75");
  assert(is_valid_pin_hash(encoded));
  assert(verify_pin_hash(encoded, "secret1"));
  assert(!verify_pin_hash(encoded, "secret2"));
  assert(!verify_pin_hash(encoded, ""));
  assert(encode_pin_hash("pin", salt, 1) ==
         "pbkdf2-sha256$1$000102030405060708090a0b0c0d0e0f$"
         "62034ccf83567dfc3eb7e9a3ac36666bf41836112a479845258db1729230f94c");
  // Longer than the HMAC block size exercises key hashing.
  const std::string long_pin(80, 'a');
  assert(encode_pin_hash(long_pin, salt, 2) ==
         "pbkdf2-sha256$2$000102030405060708090a0b0c0d0e0f$"
         "740bef08a347a9d2edae7b3e207cf93c18551af5b5f410a0749f5ed0395c89dc");
  assert(verify_pin_hash(encode_pin_hash(long_pin, salt, 2), long_pin));
  assert(encode_pin_hash("pin", salt, 0).empty());
  assert(encode_pin_hash("pin", salt, kPinHashMaxIterations + 1).empty());

  ParsedPinHash parsed;
  assert(parse_pin_hash(encoded, parsed));
  assert(parsed.iterations == 4096);
  assert(parsed.salt[0] == 0 && parsed.salt[15] == 15);
  assert(!is_valid_pin_hash(""));
  assert(!is_valid_pin_hash("secret1"));
  assert(!is_valid_pin_hash("pbkdf2-sha256$0$" + std::string(32, '0') + "$" +
                            std::string(64, '0')));
  assert(!is_valid_pin_hash("pbkdf2-sha256$99999999$" + std::string(32, '0') +
                            "$" + std::string(64, '0')));
  assert(!is_valid_pin_hash("pbkdf2-sha256$4096$00$" + std::string(64, '0')));
  assert(!is_valid_pin_hash("pbkdf2-sha256$4096$" + std::string(32, 'g') + "$" +
                            std::string(64, '0')));
  assert(!is_valid_pin_hash(encoded + "$extra"));
  assert(!verify_pin_hash("not-a-hash", "secret1"));

  // Legacy plaintext PIN parsing stays compatible, and rendering migrates it
  // to a hash without keeping the plaintext.
  const std::string legacy = "# comment\n"
                             "wiim_ip=192.168.1.50\n"
                             "settings_pin=oldpin\n"
                             "settings_pin_hash=" +
                             encoded + "\n";
  const ConfigValues parsed_legacy = parse_config_text(legacy);
  assert(parsed_legacy.has_pin());
  assert(parsed_legacy.settings_pin == "oldpin");
  assert(parsed_legacy.settings_pin_hash == encoded);
  assert(verify_config_pin(parsed_legacy, "secret1"));
  assert(!verify_config_pin(parsed_legacy, "oldpin"));

  const std::string legacy_only = "# comment\n"
                                  "wiim_ip=192.168.1.50\n"
                                  "settings_pin=oldpin\n";
  ConfigValues old = parse_config_text(legacy_only);
  assert(old.has_pin());
  assert(verify_config_pin(old, "oldpin"));
  assert(!verify_config_pin(old, "wrong"));
  old.settings_pin.clear();
  old.settings_pin_hash = encoded;
  const std::string migrated = render_config(legacy_only, old);
  assert(migrated.find("# comment\n") == 0);
  assert(migrated.find("settings_pin=") == std::string::npos);
  assert(migrated.find("settings_pin_hash=" + encoded + "\n") !=
         std::string::npos);
  const ConfigValues migrated_parsed = parse_config_text(migrated);
  assert(migrated_parsed.settings_pin.empty());
  assert(verify_config_pin(migrated_parsed, "secret1"));
  assert(!verify_config_pin(migrated_parsed, "oldpin"));

  // An invalid or missing hash cannot lock the user out of a valid legacy PIN.
  const ConfigValues bad_hash =
      parse_config_text("settings_pin=oldpin\nsettings_pin_hash=bogus\n");
  assert(bad_hash.settings_pin_hash.empty());
  assert(verify_config_pin(bad_hash, "oldpin"));

  // Rendering a legacy-only value preserves the plaintext PIN rather than
  // silently dropping PIN protection unless the caller hashed/cleared it.
  const ConfigValues keep_legacy = parse_config_text(legacy_only);
  const std::string kept_legacy = render_config(legacy_only, keep_legacy);
  assert(kept_legacy.find("settings_pin=oldpin\n") != std::string::npos);
  assert(verify_config_pin(parse_config_text(kept_legacy), "oldpin"));

  // Verification-cache fingerprints depend on both the stored hash and PIN.
  const std::string fp = pin_verify_fingerprint(encoded, "secret1");
  assert(fp.size() == 64);
  assert(fp == pin_verify_fingerprint(encoded, "secret1"));
  assert(fp != pin_verify_fingerprint(encoded, "secret2"));
  assert(fp != pin_verify_fingerprint(encode_pin_hash("secret1", salt, 64),
                                      "secret1"));

  printf("pin hash util tests passed\n");
  return 0;
}
