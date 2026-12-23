#pragma once

#include <stdint.h>

// ──────────────────────────────────────────────
// Public half of the release-signing key (ECDSA P-256), the same as
// tools/ota_signing_pub.pem. The private half never enters the repo: the
// release workflow reads it from the OTA_SIGNING_KEY secret.
//
// A release carries firmware.bin and firmware.bin.sig. The signature is
// ECDSA-SHA256 over the image bytes followed by the release tag ("v0.5.17"),
// so an old signed image cannot be passed off as a newer release.
// ──────────────────────────────────────────────
static const char OTA_PUBKEY_PEM[] =
    "-----BEGIN PUBLIC KEY-----\n"
    "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEnlYinVk8+qOTdVRbmdMoLb9GQq9O\n"
    "I2PTZPqwB6upzd5XO5HAuXdTHFdlfxUUCrsNioEVZezsWqOLO91PZPXkrw==\n"
    "-----END PUBLIC KEY-----\n";

// Self-test vector, checked at every boot: the signature over
// "alert-lamp signature self-test" followed by the tag "v0.0.0", made with
// the release key. Proves the verifier and the embedded key work together.
static const char OTA_SELFTEST_BODY[] = "alert-lamp signature self-test";
static const char OTA_SELFTEST_TAG[] = "v0.0.0";
static const uint8_t OTA_SELFTEST_SIG[] = {
    0x30, 0x45, 0x02, 0x20, 0x44, 0x3d, 0xc2, 0xc5, 0xf8, 0x4f, 0x46, 0xee,
    0x91, 0xa8, 0x3a, 0x46, 0xeb, 0xe1, 0x9b, 0x66, 0x06, 0xc4, 0x96, 0x3d,
    0x5d, 0x34, 0x1a, 0x67, 0x09, 0xb3, 0x98, 0x51, 0x4c, 0xb6, 0x2e, 0x26,
    0x02, 0x21, 0x00, 0xe2, 0x34, 0x15, 0x4b, 0x38, 0xe0, 0xfb, 0x8b, 0xb5,
    0xf6, 0x5e, 0x32, 0x58, 0x97, 0x5c, 0x4c, 0x89, 0x50, 0xfe, 0xd7, 0x4c,
    0xde, 0x54, 0x3b, 0xe5, 0x2f, 0x17, 0x2f, 0xbf, 0x36, 0x0e, 0x6e};
