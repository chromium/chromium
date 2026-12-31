// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "base/base64.h"
#include "base/base64url.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/rand_util.h"
#include "base/run_loop.h"
#include "base/strings/string_tokenizer.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_logging_settings.h"
#include "base/test/simple_test_clock.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_future.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/webauthn/authenticator_request_dialog_controller.h"
#include "chrome/browser/webauthn/authenticator_request_dialog_model.h"
#include "chrome/browser/webauthn/change_pin_controller_impl.h"
#include "chrome/browser/webauthn/chrome_authenticator_request_delegate.h"
#include "chrome/browser/webauthn/enclave_authenticator_browsertest_base.h"
#include "chrome/browser/webauthn/enclave_keys_waiter.h"
#include "chrome/browser/webauthn/enclave_manager.h"
#include "chrome/browser/webauthn/enclave_manager_factory.h"
#include "chrome/browser/webauthn/fake_magic_arch.h"
#include "chrome/browser/webauthn/gpm_enclave_controller.h"
#include "chrome/browser/webauthn/gpm_pin_crypto.h"
#include "chrome/browser/webauthn/passkey_model_factory.h"
#include "chrome/browser/webauthn/proto/enclave_local_state.pb.h"
#include "chrome/browser/webauthn/test_util.h"
#include "chrome/browser/webauthn/unexportable_key_utils.h"
#include "chrome/browser/webauthn/webauthn_pref_names.h"
#include "chrome/browser/webauthn/webauthn_scoped_fake_unexportable_key_provider.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/cbor/values.h"
#include "components/cbor/writer.h"
#include "components/device_event_log/device_event_log.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/sync/protocol/webauthn_credential_specifics.pb.h"
#include "components/trusted_vault/gpm_pin_crypto.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/test/mock_trusted_vault_throttling_connection.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/webauthn/core/browser/cryptauth_cmtg_device_key_provider.h"
#include "components/webauthn/core/browser/fake_cmtg_device_key_provider.h"
#include "components/webauthn/core/browser/passkey_model.h"
#include "components/webauthn/core/browser/passkey_model_change.h"
#include "components/webauthn/core/browser/passkey_model_utils.h"
#include "components/webauthn/core/browser/webauthn_metrics_util.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "crypto/hash.h"
#include "crypto/keypair.h"
#include "crypto/scoped_fake_user_verifying_key_provider.h"
#include "crypto/sign.h"
#include "crypto/test_support.h"
#include "crypto/unexportable_key.h"
#include "crypto/user_verifying_key.h"
#include "device/fido/fido_request_handler_base.h"
#include "device/fido/public/features.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public/fido_transport_protocol.h"
#include "device/fido/public/fido_types.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

#if BUILDFLAG(IS_WIN)
#include "device/fido/win/fake_webauthn_api.h"
#include "device/fido/win/util.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/test/test_future.h"
#include "chrome/browser/sync/test/integration/sync_service_impl_harness.h"
#include "chrome/browser/webauthn/chrome_authenticator_request_delegate_mac.h"
#include "chrome/browser/webauthn/passkey_unlock_manager.h"
#include "chrome/browser/webauthn/passkey_unlock_manager_factory.h"
#include "chrome/common/chrome_version.h"
#include "components/trusted_vault/icloud_recovery_key_mac.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "crypto/apple/scoped_fake_keychain_v2.h"
#include "device/fido/mac/fake_icloud_keychain.h"
#endif  // BUILDFLAG(IS_MAC)

// These tests are disabled under MSAN. The enclave subprocess is written in
// Rust and FFI from Rust to C++ doesn't work in Chromium at this time
// (crbug.com/40240570).
#if !defined(MEMORY_SANITIZER)

namespace {

using trusted_vault::MockTrustedVaultThrottlingConnection;

// Creates a serialized `EnclaveLocalState::WrappedPIN` protobuf suitable for
// putting into a simulated security domain member in tests.
std::string MakeWrappedPINForTesting(
    base::span<const uint8_t> security_domain_secret,
    std::string_view pin) {
  std::unique_ptr<webauthn::HashedPIN> hashed = webauthn::HashPINSlowly(pin);
  std::unique_ptr<webauthn_pb::EnclaveLocalState_WrappedPIN> wrapped_pin =
      hashed->ToWrappedPIN();
  static constexpr std::array<uint8_t, 8> kFakeCounterId = {};
  static constexpr std::array<uint8_t, 16> kFakeVaultHandle = {};
  static constexpr std::array<uint8_t, 16> kFakeCohortPublicKey = {};
  static constexpr int32_t kFakeSerialNumber = 1;

  CHECK_EQ(wrapped_pin->claim_key().size(), 32u);
  cbor::Value::MapValue map;
  map.emplace(1, base::span<const uint8_t>(hashed->hashed));
  // 2 used to correspond to the generation.
  map.emplace(3, base::span<const uint8_t, 32>(
                     base::as_byte_span(wrapped_pin->claim_key())));
  map.emplace(4, base::span<const uint8_t>(kFakeCounterId));
  map.emplace(5, base::span<const uint8_t>(kFakeVaultHandle));
  map.emplace(6, base::span<const uint8_t>(kFakeCohortPublicKey));
  map.emplace(7, kFakeSerialNumber);
  const std::vector<uint8_t> cbor_bytes =
      cbor::Writer::Write(cbor::Value(std::move(map))).value();
  const std::vector<uint8_t> encrypted =
      trusted_vault::EncryptGpmPinPayload(security_domain_secret, cbor_bytes);
  wrapped_pin->set_wrapped_pin(std::string(base::as_string_view(encrypted)));
  return wrapped_pin->SerializeAsString();
}

static constexpr char kMakeCredentialLargeBlob[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{ type: "public-key", alg: -7 }],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      userVerification: "discouraged",
      requireResidentKey: true
    },
    // Ask for large-blob support at registration time.
    extensions: { largeBlob: { support: "preferred" } },
  }}).then(c => {
    const lb = c.getClientExtensionResults().largeBlob;
    // Pass back the value we care about.
    window.domAutomationController.send(
        "largeblob " + (lb ? lb.supported : lb));
  }, e => window.domAutomationController.send("error " + e));
})())";

static constexpr char kGetAssertionWriteLargeBlob[] = R"((() => {
  const credIdB64 = "$1";
  const blob      = new TextEncoder().encode("hello world");

  // helper
  const b64ToBuf = b64 => {
    const bin = atob(b64);
    const u8  = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; ++i) u8[i] = bin.charCodeAt(i);
    return u8.buffer;
  };

  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: "discouraged",
    allowCredentials: [{ type: "public-key", id: b64ToBuf(credIdB64) }],
    extensions: { largeBlob: { write: blob } },
  }}).then(_ => window.domAutomationController.send("write ok"),
           e  => window.domAutomationController.send("error " + e));
})())";

static constexpr char kGetAssertionReadLargeBlob[] = R"((() => {
  const credIdB64 = "$1";

  const b64ToBuf = b64 => {
    const bin = atob(b64);
    const u8  = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; ++i) u8[i] = bin.charCodeAt(i);
    return u8.buffer;
  };

  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: "discouraged",
    allowCredentials: [{ type: "public-key", id: b64ToBuf(credIdB64) }],
    extensions: { largeBlob: { read: true } },
  }}).then(c => {
      const lb = c.getClientExtensionResults().largeBlob;
      const txt = lb && lb.blob
                  ? new TextDecoder().decode(lb.blob)
                  : "";
      window.domAutomationController.send("read " + txt);
    },
    e => window.domAutomationController.send("error " + e));
})())";

static constexpr char kMakeCredentialUvDiscouraged[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      userVerification: 'discouraged',
      requireResidentKey: true,
    },
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

// A create() request that only allows RS256, which the enclave does not
// support.
static constexpr char kMakeCredentialUnsupportedAlgorithm[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -257}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      userVerification: 'discouraged',
      requireResidentKey: true,
    },
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kMakeCredentialReturnId[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      userVerification: 'discouraged',
      requireResidentKey: true,
    },
  }}).then(c => window.domAutomationController.send(
                  'webauthn: ' + c.id),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kMakeCredentialWithExcludedCredential[] = R"((() => {
  const base64ToArrayBuffer = (base64) => {
    const bytes = window.atob(base64);
    const len = bytes.length;
    const ret = new Uint8Array(len);
    for (var i = 0; i < len; i++) {
        ret[i] = bytes.charCodeAt(i);
    }
    return ret.buffer;
  }
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      userVerification: 'required',
      requireResidentKey: true,
      authenticatorAttachment: "platform",
    },
    excludeCredentials: [{type: "public-key",
                          transports: [],
                          id: base64ToArrayBuffer("$1")}],
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kMakeCredentialCrossPlatform[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      userVerification: 'discouraged',
      requireResidentKey: true,
      authenticatorAttachment: "cross-platform",
    },
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kMakeCredentialAttachmentPlatform[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "www.example.com" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      authenticatorAttachment: 'platform',
      userVerification: 'discouraged',
      requireResidentKey: true,
    },
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kMakeCredentialUvRequired[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      requireResidentKey: true,
      userVerification: 'required',
    },
  }}).then(c => window.domAutomationController.send(
              'webauthn: uv=' +
              // This gets the UV bit from the response.
              ((new Uint8Array(c.response.getAuthenticatorData())[32]&4) != 0)),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kMakeCredentialWithPrf[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { name: "" },
    user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      requireResidentKey: true,
      userVerification: 'discouraged',
    },
    extensions: {
      prf: {$1},
    },
  }}).then(c => {
    const showValue = (results, key) => {
        if (results === undefined) {
            return "none";
        }
        return btoa(String.fromCharCode.apply(
                        null, new Uint8Array(results[key])));
    };
    const results = c.getClientExtensionResults().prf.results;
    window.domAutomationController.send(
              'prf ' +
              c.getClientExtensionResults().prf.enabled +
              ' ' +
              showValue(results, 'first') +
              ' ' +
              showValue(results, 'second'));
    },
    e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kMakeCredentialWithCmtg[] = R"(
  window.cmtgPromise = new Promise(async (resolve) => {
    try {
      const c = await navigator.credentials.create({
        publicKey: {
          rp: { name: "" },
          user: { id: new Uint8Array([0]), name: "foo", displayName: "" },
          pubKeyCredParams: [{type: "public-key", alg: -7}],
          challenge: new Uint8Array([0]),
          timeout: 10000,
          authenticatorSelection: {
            requireResidentKey: true,
            userVerification: 'discouraged',
          },
          extensions: {
            cmtgKeys: true,
          },
        }
      });
      const ext = c.getClientExtensionResults();
      if (!ext?.cmtgKeys) {
        resolve('cmtg NONE');
      } else if (ext.cmtgKeys.length !== 1) {
        resolve('cmtg COUNT: ' + ext.cmtgKeys.length);
      } else {
        const hex = Array.from(new Uint8Array(ext.cmtgKeys[0].cmtgKey))
                        .map(b => b.toString(16).padStart(2, '0'))
                        .join('');
        resolve('cmtg OK: ' + hex);
      }
    } catch (e) {
      resolve('error ' + e.toString());
    }
  });
  "this string avoids having the expression evaluate into a promise";
)";

static constexpr char kGetAssertionWithCmtg[] = R"(
  window.cmtgPromise = new Promise(async (resolve) => {
    try {
      let c = await navigator.credentials.get({ publicKey: {
        challenge: new Uint8Array([0]),
        timeout: 10000,
        userVerification: "discouraged",
        allowCredentials: [],
        extensions: { cmtgKeys: true },
      }});
      const ext = c.getClientExtensionResults();
      if (!ext?.cmtgKeys) {
        resolve('cmtg NONE');
      } else if (ext.cmtgKeys.length !== 1) {
        resolve('cmtg COUNT: ' + ext.cmtgKeys.length);
      } else {
        const hex = Array.from(new Uint8Array(ext.cmtgKeys[0].cmtgKey))
                        .map(b => b.toString(16).padStart(2, '0'))
                        .join('');
        resolve('cmtg OK: ' + hex);
      }
    } catch (e) {
      resolve('error ' + e);
    }
  });
  "this string avoids having the expression evaluate into a promise";
)";

static constexpr char kMakeCredentialGoogle[] = R"((() => {
  return navigator.credentials.create({ publicKey: {
    rp: { id: "google.com", name: "google.com" },
    user: { id: new Uint8Array([0]), name: "$1", displayName: "" },
    pubKeyCredParams: [{type: "public-key", alg: -7}],
    challenge: new Uint8Array([0]),
    timeout: 10000,
    authenticatorSelection: {
      userVerification: 'discouraged',
      requireResidentKey: true,
    },
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kGetAssertionWithPrf[] = R"((() => {
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'discouraged',
    allowCredentials: [],
    extensions: {
      prf: {$1},
    },
  }}).then(c => {
    const showValue = (results, key) => {
        if (results === undefined) {
            return "none";
        }
        return btoa(String.fromCharCode.apply(
            null, new Uint8Array(results[key])));
    };
    const results = c.getClientExtensionResults().prf.results;
    window.domAutomationController.send(
              'prf ' +
              c.getClientExtensionResults().prf.enabled +
              ' ' +
              showValue(results, 'first') +
              ' ' +
              showValue(results, 'second'));
    },
    e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kGetAssertionUvDiscouraged[] = R"((() => {
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'discouraged',
    allowCredentials: [],
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kGetAssertionSecurityKey[] = R"((() => {
  const credId = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16];
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'discouraged',
    allowCredentials: [
      {type: 'public-key', id: new Uint8Array(credId), transports: ["usb"]}
    ],
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kGetAssertionCredId1[] = R"((() => {
  const credId = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16];
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    allowCredentials: [{type: 'public-key', id: new Uint8Array(credId)}],
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kGetAssertionUvDiscouragedWithGoogleRp[] = R"((() => {
  return navigator.credentials.get({ publicKey: {
    rpId: "google.com",
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'discouraged',
    allowCredentials: [],
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kAbortableGetAssertion[] = R"((() => {
  window.enclaveAbortSignal = new AbortController();
  navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'discouraged',
    allowCredentials: [],
  },
  signal: window.enclaveAbortSignal.signal,
  });
})())";

static constexpr char kAbort[] = R"((() => {
  window.enclaveAbortSignal.abort();
})())";

static constexpr char kGetAssertionUvDiscouragedWithCredId[] = R"((() => {
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'discouraged',
    allowCredentials: [{
      'type': 'public-key',
      'transports': ['internal', 'hybrid', 'usb'],
      'id': Uint8Array.from(atob("$1"), c => c.charCodeAt(0)).buffer}],
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char
    kGetAssertionUvDiscouragedWithCredIdAndInternalTransport[] = R"((() => {
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'discouraged',
    allowCredentials: [{
      'type': 'public-key',
      'transports': ['internal'],
      'id': Uint8Array.from(atob("$1"), c => c.charCodeAt(0)).buffer}],
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kGetAssertionUvRequired[] = R"((() => {
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'required',
    allowCredentials: [],
  }}).then(c => window.domAutomationController.send('webauthn: OK'),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kGetAssertionUvPreferred[] = R"((() => {
  return navigator.credentials.get({ publicKey: {
    challenge: new Uint8Array([0]),
    timeout: 10000,
    userVerification: 'preferred',
    allowCredentials: [],
  }}).then(c => window.domAutomationController.send(
              'webauthn: uv=' +
              // This gets the UV bit from the response.
              ((new Uint8Array(c.response.authenticatorData)[32]&4) != 0)),
           e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kGetAssertionConditionalUI[] = R"((() => {
  return navigator.credentials.get({
    mediation: "conditional",
    publicKey: {
        challenge: new Uint8Array([0]),
        timeout: 10000,
        userVerification: 'discouraged',
        allowCredentials: [],
    }}).then(c => window.domAutomationController.send('webauthn: OK'),
             e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kMakeCredentialConditionalCreate[] = R"((() => {
  return navigator.credentials.create({
    mediation: "conditional",
    publicKey: {
      rp: { name: "www.example.com" },
      user: {
        id: new Uint8Array([1]),
        name: "user1@gmail.com",
        displayName: "Foo Bar"
      },
      pubKeyCredParams: [{type: "public-key", alg: -7}],
      challenge: new Uint8Array([0]),
    }
  }).then(c => window.domAutomationController.send('webauthn: ' + c.id),
          e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kMakeCredentialConditionalCreateWithCmtg[] = R"(
  window.cmtgPromise = new Promise(async (resolve) => {
    try {
      let c = await navigator.credentials.create({
        mediation: "conditional",
        publicKey: {
          rp: { name: "www.example.com" },
          user: {
            id: new Uint8Array([1]),
            name: "user1@gmail.com",
            displayName: "Foo Bar"
          },
          pubKeyCredParams: [{type: "public-key", alg: -7}],
          challenge: new Uint8Array([0]),
          extensions: {
            cmtgKeys: true,
          },
        }
      });
      const ext = c.getClientExtensionResults();
      if (!ext?.cmtgKeys) {
        resolve('cmtg NONE');
      } else if (ext.cmtgKeys.length !== 1) {
        resolve('cmtg COUNT: ' + ext.cmtgKeys.length);
      } else {
        const hex = Array.from(new Uint8Array(ext.cmtgKeys[0].cmtgKey))
                        .map(b => b.toString(16).padStart(2, '0'))
                        .join('');
        resolve('cmtg OK: ' + hex);
      }
    } catch (e) {
      resolve('error ' + e.toString());
    }
  });
  "this string avoids having the expression evaluate into a promise";
)";

static constexpr char kMakeCredentialConditionalCreateWithExcludeList[] =
    R"((() => {
  const base64ToArrayBuffer = (base64) => {
    const bytes = window.atob(base64);
    const len = bytes.length;
    const ret = new Uint8Array(len);
    for (var i = 0; i < len; i++) {
        ret[i] = bytes.charCodeAt(i);
    }
    return ret.buffer;
  }
  return navigator.credentials.create({
    mediation: "conditional",
    publicKey: {
      rp: { name: "www.example.com" },
      user: {
        id: new Uint8Array([1]),
        name: "user1@gmail.com",
        displayName: "Foo Bar"
      },
      pubKeyCredParams: [{type: "public-key", alg: -7}],
      challenge: new Uint8Array([0]),
      excludeCredentials: [{type: "public-key",
                            transports: [],
                            id: base64ToArrayBuffer("$1")}],
    }
  }).then(c => window.domAutomationController.send('webauthn: ' + c.id),
          e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kSignalHideTestPasskey[] = R"((() => {
  PublicKeyCredential.signalAllAcceptedCredentials({
    rpId: "www.example.com",
    allAcceptedCredentialIds: [],
    userId: "AA",
  }).then(c => window.domAutomationController.send('webauthn: OK'),
          e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kSignalRestoreTestPasskey[] = R"((() => {
  PublicKeyCredential.signalAllAcceptedCredentials({
    rpId: "www.example.com",
    allAcceptedCredentialIds: ["SHQCLMWFONoi2Iyv1AUphA"],
    userId: "AA",
  }).then(c => window.domAutomationController.send('webauthn: OK'),
          e => window.domAutomationController.send('error ' + e));
})())";

static constexpr char kGetAssertionViaButtonClickImmediateUvPreferred[] = R"(
  document.body.innerHTML = '<button id="testButton"">Get Assertion</button>';
  function triggerGetAssertion() {
    navigator.credentials.get({
      uiMode: "immediate",
      publicKey: {
        challenge: new Uint8Array([0]),
        timeout: 10000,
        userVerification: 'preferred',
      }
    }).then(c => window.domAutomationController.send('webauthn: OK'),
             e => window.domAutomationController.send('error ' + e));
  }
  const button = document.getElementById('testButton');
  button.addEventListener('click', triggerGetAssertion);
)";

bool IsReady(GPMEnclaveController::AccountState state) {
  switch (state) {
    case GPMEnclaveController::AccountState::kReady:
      return true;
    default:
      LOG(ERROR) << "State " << static_cast<int>(state)
                 << " is not a ready state";
      return false;
  }
}

std::string GetDeviceLog() {
  return device_event_log::GetAsString(
      device_event_log::NEWEST_FIRST, /*format=*/"level",
      /*types=*/"fido",
      /*max_level=*/device_event_log::LOG_LEVEL_EVENT, /*max_events=*/0);
}

bool IsMechanismEnclaveCredential(
    const AuthenticatorRequestDialogModel::Mechanism& mechanism) {
  if (std::holds_alternative<
          AuthenticatorRequestDialogModel::Mechanism::Credential>(
          mechanism.type)) {
    return std::get<AuthenticatorRequestDialogModel::Mechanism::Credential>(
               mechanism.type)
               ->source == device::AuthenticatorType::kEnclave;
  }
  return false;
}

class EnclaveAuthenticatorBrowserTest : public EnclaveAuthenticatorTestBase {
 public:
  class DelegateObserver
      : public ChromeAuthenticatorRequestDelegate::TestObserver {
   public:
    explicit DelegateObserver(EnclaveAuthenticatorBrowserTest* test_instance)
        : test_instance_(test_instance) {}
    virtual ~DelegateObserver() = default;

    void WaitForUI() {
      ui_shown_run_loop_->Run();
      ui_shown_run_loop_ = std::make_unique<base::RunLoop>();
    }

    void WaitForPreTransportAvailabilityEnumerated() {
      pre_tai_run_loop_->Run();
      pre_tai_run_loop_ = std::make_unique<base::RunLoop>();
    }

    void WaitForDelegateDestruction() {
      destruction_run_loop_->Run();
      destruction_run_loop_ = std::make_unique<base::RunLoop>();
    }

    void AddAdditionalTransport(device::FidoTransportProtocol transport) {
      additional_transport_ = transport;
    }

    void SetUseSyncedDeviceCablePairing(bool use_pairing) {
      use_synced_device_cable_pairing_ = use_pairing;
    }

    bool ui_shown() { return ui_shown_; }

    bool on_transport_availability_enumerated_called() {
      return on_transport_availability_enumerated_called_;
    }

    const std::optional<device::FidoTransportProtocolSet>& transports_observed()
        const {
      return transports_observed_;
    }

    // ChromeAuthenticatorRequestDelegate::TestObserver:
    void Created(ChromeAuthenticatorRequestDelegate* delegate) override {
      test_instance_->UpdateRequestDelegate(delegate);
      GpmTickAndTaskRunnerProvider::SetOverrideForFrame(
          delegate->GetRenderFrameHost(),
          test_instance_->timer_task_runner_->GetMockTickClock(),
          test_instance_->timer_task_runner_);
      transports_observed_ = std::nullopt;
    }

    void PreStartOver() override {
      // Start over creates a new request handler and invokes
      // OnTransportAvailabilityEnumerated() again.
      transports_observed_ = std::nullopt;
    }

    void OnDestroy(ChromeAuthenticatorRequestDelegate* delegate) override {
      test_instance_->UpdateRequestDelegate(nullptr);
      destruction_run_loop_->QuitWhenIdle();
    }

    void OnTransportAvailabilityEnumerated(
        ChromeAuthenticatorRequestDelegate* delegate,
        device::FidoRequestHandlerBase::TransportAvailabilityInfo* tai)
        override {
      CHECK(!transports_observed_);
      transports_observed_ = tai->available_transports;
      if (additional_transport_.has_value()) {
        tai->available_transports.Put(*additional_transport_);
      }
      on_transport_availability_enumerated_called_ = true;
    }

    void OnPreTransportAvailabilityEnumerated(
        ChromeAuthenticatorRequestDelegate* delegate) override {
      pre_tai_run_loop_->QuitWhenIdle();
    }

    void UIShown(ChromeAuthenticatorRequestDelegate* delegate) override {
      ui_shown_ = true;
      ui_shown_run_loop_->QuitWhenIdle();
    }

    void AccountSelectorShown(
        const std::vector<device::AuthenticatorGetAssertionResponse>& responses)
        override {}

   private:
    raw_ptr<EnclaveAuthenticatorBrowserTest> test_instance_;
    std::optional<device::FidoTransportProtocolSet> transports_observed_;
    std::optional<device::FidoTransportProtocol> additional_transport_;
    bool use_synced_device_cable_pairing_ = false;
    bool ui_shown_ = false;
    bool on_transport_availability_enumerated_called_ = false;
    std::unique_ptr<base::RunLoop> ui_shown_run_loop_ =
        std::make_unique<base::RunLoop>();
    std::unique_ptr<base::RunLoop> pre_tai_run_loop_ =
        std::make_unique<base::RunLoop>();
    std::unique_ptr<base::RunLoop> destruction_run_loop_ =
        std::make_unique<base::RunLoop>();
  };

  class ModelObserver : public AuthenticatorRequestDialogModel::Observer {
   public:
    explicit ModelObserver(AuthenticatorRequestDialogModel* model)
        : model_(model) {
      model_->observers.AddObserver(this);
    }

    ~ModelObserver() override {
      if (model_) {
        model_->observers.RemoveObserver(this);
        model_ = nullptr;
      }
    }

    // Call this before the state transition you are looking to observe.
    void SetStepToObserve(AuthenticatorRequestDialogModel::Step step) {
      ASSERT_FALSE(run_loop_);
      step_ = step;
      run_loop_ = std::make_unique<base::RunLoop>();
    }

    // Call this to observer the next step change, whatever it might be.
    void ObserveNextStep() {
      ASSERT_FALSE(run_loop_);
      observe_next_step_ = true;
      run_loop_ = std::make_unique<base::RunLoop>();
    }

    // This will return after a transition to the state previously specified by
    // `SetStepToObserver`. Returns immediately if the current step matches.
    void WaitForStep() {
      if (!observe_next_step_ && model_->step() == step_) {
        run_loop_.reset();
        return;
      }
      ASSERT_TRUE(run_loop_);
      run_loop_->Run();
      // When waiting for `kClosed` the model is deleted at this point.
      if (!observe_next_step_ &&
          step_ != AuthenticatorRequestDialogModel::Step::kClosed) {
        CHECK_EQ(step_, model_->step());
      }
      Reset();
    }

    // This will return immediately if the step is not kNotStarted. Otherwise,
    // it will wait for the next step, whichever it may be.
    void WaitForStart() {
      if (model_->step() !=
          AuthenticatorRequestDialogModel::Step::kNotStarted) {
        return;
      }
      ObserveNextStep();
      WaitForStep();
    }

    // AuthenticatorRequestDialogModel::Observer:
    void OnStepTransition() override {
      all_steps_.push_back(model_->step());

      if (run_loop_ && (observe_next_step_ || step_ == model_->step())) {
        run_loop_->QuitWhenIdle();
      }
    }

    void OnGPMLoadingEnclaveTimeout() override {
      loading_enclave_timed_out_ = true;
    }

    void OnModelDestroyed(AuthenticatorRequestDialogModel* model) override {
      model_ = nullptr;
    }

    void Reset() {
      step_ = AuthenticatorRequestDialogModel::Step::kNotStarted;
      observe_next_step_ = false;
      run_loop_.reset();
    }

    base::span<const AuthenticatorRequestDialogModel::Step> all_steps() const {
      return all_steps_;
    }

    bool loading_enclave_timed_out() { return loading_enclave_timed_out_; }

   private:
    raw_ptr<AuthenticatorRequestDialogModel> model_;
    AuthenticatorRequestDialogModel::Step step_ =
        AuthenticatorRequestDialogModel::Step::kNotStarted;
    std::vector<AuthenticatorRequestDialogModel::Step> all_steps_;
    bool loading_enclave_timed_out_ = false;
    bool observe_next_step_ = false;
    std::unique_ptr<base::RunLoop> run_loop_;
  };

  EnclaveAuthenticatorBrowserTest() = default;
  ~EnclaveAuthenticatorBrowserTest() override = default;

  EnclaveAuthenticatorBrowserTest(const EnclaveAuthenticatorBrowserTest&) =
      delete;
  EnclaveAuthenticatorBrowserTest& operator=(
      const EnclaveAuthenticatorBrowserTest&) = delete;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    EnclaveAuthenticatorTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII("enable-blink-features",
                                    "WebAuthenticationCmtgKey");
  }

  void SetUpOnMainThread() override {
    EnclaveAuthenticatorTestBase::SetUpOnMainThread();

    delegate_observer_ = std::make_unique<DelegateObserver>(this);
    ChromeAuthenticatorRequestDelegate::SetGlobalObserverForTesting(
        delegate_observer_.get());

    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), https_server_.GetURL("www.example.com", "/title1.html")));
  }

  void UpdateRequestDelegate(ChromeAuthenticatorRequestDelegate* delegate) {
    request_delegate_ = delegate;
    if (request_delegate_) {
      model_observer_ = std::make_unique<ModelObserver>(dialog_model());
    }
  }

  ChromeAuthenticatorRequestDelegate* request_delegate() {
    return request_delegate_;
  }

  DelegateObserver* delegate_observer() { return delegate_observer_.get(); }

  AuthenticatorRequestDialogModel* dialog_model() {
    return request_delegate()->dialog_model();
  }

  ModelObserver* model_observer() { return model_observer_.get(); }

  content::WebContents* active_web_contents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  void SetVaultConnectionToTimeout() {
    auto connection = std::make_unique<
        testing::NiceMock<MockTrustedVaultThrottlingConnection>>();
    EXPECT_CALL(*connection,
                DownloadAuthenticationFactorsRegistrationState(
                    testing::_, trusted_vault::SecurityDomainId::kPasskeys,
                    testing::_, testing::_))
        .WillOnce(
            [](const CoreAccountInfo&, trusted_vault::SecurityDomainId,
               base::OnceCallback<void(AuthenticationFactorsResult)> callback,
               base::RepeatingClosure _) mutable {
              return std::make_unique<
                  trusted_vault::TrustedVaultConnection::Request>();
            });
    GpmTrustedVaultConnectionProvider::SetOverrideForFrame(
        browser()
            ->tab_strip_model()
            ->GetActiveWebContents()
            ->GetPrimaryMainFrame(),
        std::move(connection));
  }

  void CheckRegistrationStateNotRequested() {
    auto connection = std::make_unique<
        testing::NiceMock<MockTrustedVaultThrottlingConnection>>();
    EXPECT_CALL(*connection,
                DownloadAuthenticationFactorsRegistrationState(
                    testing::_, trusted_vault::SecurityDomainId::kPasskeys,
                    testing::_, testing::_))
        .WillRepeatedly(
            [](const CoreAccountInfo&, trusted_vault::SecurityDomainId,
               base::OnceCallback<void(AuthenticationFactorsResult)> callback,
               base::RepeatingClosure _)
                -> std::unique_ptr<
                    trusted_vault::TrustedVaultConnection::Request> {
              NOTREACHED() << "account state unexpectedly requested";
            });
    CHECK(!request_delegate_);
    GpmTrustedVaultConnectionProvider::SetOverrideForFrame(
        browser()
            ->tab_strip_model()
            ->GetActiveWebContents()
            ->GetPrimaryMainFrame(),
        std::move(connection));
  }

 protected:
  std::unique_ptr<DelegateObserver> delegate_observer_;
  std::unique_ptr<ModelObserver> model_observer_;
  raw_ptr<ChromeAuthenticatorRequestDelegate> request_delegate_;
  base::HistogramTester histogram_tester_;
  base::test::ScopedFeatureList scoped_feature_list_{
      device::kWebAuthnEnclaveUseAuthDataFromEnclave};
};

// Parses the string resulting from the Javascript snippets that exercise the
// PRF extension.
std::tuple<bool, std::string, std::string> ParsePrfResult(
    std::string_view result_view) {
  // Javascript strings end up with "" around them. Trim that.
  if (!result_view.empty() && result_view[0] == '"') {
    result_view.remove_prefix(1);
  }
  if (!result_view.empty() && result_view.back() == '"') {
    result_view.remove_suffix(1);
  }

  // The string is now a series of space-deliminated tokens:
  //   * "prf"
  //   * the `enabled` value: "true" / "false" / "undefined"
  //   * the base64-encoded `first` result, or "none".
  //   * the base64-encoded `second` result, or "none".
  const std::string result(result_view);
  auto tokenizer = base::StringTokenizer(result, " ");
  CHECK(tokenizer.GetNext());
  CHECK_EQ(tokenizer.token(), "prf");

  CHECK(tokenizer.GetNext());
  const std::string& enabled_str = tokenizer.token();
  CHECK(enabled_str == "true" || enabled_str == "false" ||
        enabled_str == "undefined")
      << enabled_str;
  const bool enabled = enabled_str == "true";

  CHECK(tokenizer.GetNext());
  const std::string first = tokenizer.token();
  CHECK(tokenizer.GetNext());
  const std::string second = tokenizer.token();

  return std::make_tuple(enabled, std::move(first), std::move(second));
}

// Parses the output of `kMakeCredentialReturnId` and returns the credential ID
// that was created.
std::optional<std::vector<uint8_t>> ParseCredentialId(
    std::string_view result_view) {
  // Javascript strings end up with "" around them. Trim that.
  if (!result_view.empty() && result_view[0] == '"') {
    result_view.remove_prefix(1);
  }
  if (!result_view.empty() && result_view.back() == '"') {
    result_view.remove_suffix(1);
  }

  // The string is now "webauthn: " followed by the base64url credential ID,
  // which is returned from this function.
  if (!base::StartsWith(result_view, "webauthn: ")) {
    return std::nullopt;
  }
  std::string_view base64url_cred_id = result_view.substr(10);
  return base::Base64UrlDecode(base64url_cred_id,
                               base::Base64UrlDecodePolicy::IGNORE_PADDING);
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       RegisterDeviceWithGpmPin_MakeCredential_Success) {
  /* Test script:
   *  - Prerequisites:
   *       Enclave not registered
   *       No existing security domain secrets
   *       Existing user account with password sync enabled
   *       Platform UV unavailable
   * 1. Modal MakeCredential request invoked by RP
   * 2. Mechanism selection appears; test chooses enclave credential
   * 3. UI for creating passkey appears; test chooses create
   * 4. UI for creating GPM Pin appears; test selects pin
   * 5. Device registration with enclave succeeds
   * 6. MakeCredential succeeds
   */
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  // Ensure the security domain secret is redacted from logs.
  EXPECT_THAT(GetDeviceLog(), testing::HasSubstr("\"secret\": \"[redacted]\""));

  // Verify the secret was redacted when being sent for wrapping.
  EXPECT_THAT(GetDeviceLog(), testing::HasSubstr("\"key\": \"[redacted]\""));
}

// Regression test for https://crbug.com/571594985.
// The enclave only supports ES256. A request for any other algorithm is
// rejected by the enclave, which should result in an error rather than the
// request hanging forever.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MakeCredentialUnsupportedAlgorithm) {
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents,
                              kMakeCredentialUnsupportedAlgorithm);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  ASSERT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kMissingCapability);
  dialog_model()->OnGPMPinEntered(u"123456");
  model_observer()->WaitForStep();

  // The request is resolved once the user dismisses the error sheet.
  dialog_model()->CancelAuthenticatorRequest();
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("\"error NotAllowedError"));
}

// Regression test for https://crbug.com/451876194.
// Tests a make credential operation when the enclave is already loaded and
// ready and checking for UV takes long enough that the enclave is selected
// before the check is complete. At the time of writing, that resulted in a GPM
// failure.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MakeCredentialEnclaveLoadedButWaitingForUv) {
  // First we need to set up and make ready the enclave with a PIN.
  SetTrustedVaultEmpty();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // At this point, the enclave should be ready with a PIN. Make a UV = required
  // request, and stall the UV key check.
  crypto::UserVerifyingKeysSupportedCallback uv_callback;
  crypto::ScopedUserVerifyingKeysSupportedOverride uvkey_supported_override(
      base::BindLambdaForTesting(
          [&](crypto::UserVerifyingKeysSupportedCallback callback) {
            uv_callback = std::move(callback);
          }));
  SetTrustedVaultRecoverable();
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);

  // The enclave is still loading so the UI should not be shown yet.
  delegate_observer()->WaitForUI();
  ASSERT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kNotStarted);
  ASSERT_TRUE(uv_callback);

  // Run the UV callback, which should advance the UI and resolve the request.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  std::move(uv_callback).Run(false);
  model_observer()->WaitForStep();

  // Finish the request.
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnGPMPinEntered(u"123456");
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

// Regression test for crbug.com/469125044.
// Tests that the user can set a new PIN if the user doesn't have one and
// user-verifying keys become unavailable during make credential.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MakeCredentialUvUnsatisfiable) {
  // Bootstrap the user with an LSKF and UV so they don't end up with a PIN.
  SetTrustedVaultRecoverable();
  EnableUVKeySupport();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  // The user should not be prompted for a PIN and the request should succeed.
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // Disable user verification support. This can happen e.g. if the user
  // disables Windows Hello or Touch ID.
  OverrideUVKeyAvailability(false);

  // Try to make a new credential. The UI should go to the onboarding screen to
  // avoid surprising the user with a gaia prompt.
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();

  // Select GPM and go through the steps to create a new PIN.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMReauthForPinReset);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMReauthComplete("rapt");
  model_observer()->WaitForStep();

  histogram_tester_.ExpectBucketCount(
      "WebAuthentication.Enclave.ChangePinEventsV2",
      EnclaveChangePinEvent::kFlowStartedFromUnsatisfiableUv, 1);

  dialog_model()->OnGPMPinEntered(u"123456");
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // The PIN should work fine the next time.
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

// Regression test for crbug.com/469125044.
// Tests that the user can set a new PIN if the user doesn't have one and
// user-verifying keys become unavailable during get assertion.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       GetAssertionUvUnsatisfiable) {
  // Bootstrap the user with an LSKF and UV so they don't end up with a PIN.
  SetTrustedVaultRecoverable();
  EnableUVKeySupport();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  // The user should not be prompted for a PIN and the request should succeed.
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // Disable user verification support. This can happen e.g. if the user
  // disables Windows Hello or Touch ID.
  OverrideUVKeyAvailability(false);

  // Try to get an assertion with the credential. The UI should go to the
  // onboarding screen to avoid surprising the user with a gaia prompt.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  // Select GPM and go through the steps to create a new PIN.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMReauthForPinReset);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMReauthComplete("rapt");
  model_observer()->WaitForStep();

  histogram_tester_.ExpectBucketCount(
      "WebAuthentication.Enclave.ChangePinEventsV2",
      EnclaveChangePinEvent::kFlowStartedFromUnsatisfiableUv, 1);

  dialog_model()->OnGPMPinEntered(u"123456");
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  // The PIN should work fine the next time.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

// Tests an edge case where:
// * A user bootstraps without a PIN.
// * System user verification becomes unavailable.
// * The user creates a PIN on a new device.
// * The user starts a get assertion flow.
// In this case, Chrome should not prompt the user to create a new PIN. Instead,
// the new PIN should be used.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       GetAssertionUvUnsatisfiableDetectsChangedPin) {
  // Bootstrap the user with an LSKF and UV so they don't end up with a PIN.
  SetTrustedVaultRecoverable();
  EnableUVKeySupport();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  // The user should not be prompted for a PIN and the request should succeed.
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // Disable user verification support. This can happen e.g. if the user
  // disables Windows Hello or Touch ID.
  OverrideUVKeyAvailability(false);

  // Simulate adding a PIN from another device.
  AuthenticationFactorsResult registration_state_result;
  registration_state_result.state =
      AuthenticationFactorsResult::State::kRecoverable;
  registration_state_result.key_version = kSecretVersion;
  registration_state_result.gpm_pin_metadata = trusted_vault::GpmPinMetadata(
      "public key",
      trusted_vault::UsableRecoveryPinMetadata(
          MakeWrappedPINForTesting(kSecurityDomainSecret, "123456"),
          /*expiry=*/base::Time::Now() + base::Seconds(10000)));
  SetMockVaultConnectionOnRequestDelegate(std::move(registration_state_result));

  // Try to get an assertion with the credential. The UI should go to the
  // PIN screen, since system biometrics have been disabled.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, MakeCredentialWithPrf) {
  /* Test script:
   *  - Prerequisites:
   *       Enclave not registered
   *       No existing security domain secrets
   *       Existing user account with password sync enabled
   *       Platform UV unavailable
   * 1. Modal MakeCredential with PRF request invoked by RP
   * 2. Mechanism selection appears; test chooses enclave credential
   * 3. UI for creating passkey appears; test chooses create
   * 4. UI for creating GPM pin appears; test selects pin
   * 5. Device registration with enclave succeeds
   * 6. MakeCredential succeeds and evaluates PRF.
   * 7. Second MakeCredential is made, just enabling PRF.
   * 8. Mechanism selection appears; test chooses enclave credential
   * 9. User confirms creation.
   * 10. MakeCredential succeeds and PRF reports enabled.
   */
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  const std::string kEval =
      "eval: { first: new Uint8Array([1]), second: new Uint8Array([2]) }";
  content::ExecuteScriptAsync(
      web_contents, base::ReplaceStringPlaceholders(
                        kMakeCredentialWithPrf, {kEval}, /*offsets=*/nullptr));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));

  bool enabled;
  std::string first, second;
  std::tie(enabled, first, second) = ParsePrfResult(script_result);
  EXPECT_TRUE(enabled);
  // Since the HMAC key is randomly generated the two values are random. But we
  // can assert that they are distinct.
  EXPECT_NE(first, "none");
  EXPECT_NE(second, "none");
  EXPECT_NE(first, second);

  const std::string kEnable = "enable: true";
  content::ExecuteScriptAsync(
      web_contents,
      base::ReplaceStringPlaceholders(kMakeCredentialWithPrf, {kEnable},
                                      /*offsets=*/nullptr));

  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMCreationConfirmed();

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));

  std::tie(enabled, first, second) = ParsePrfResult(script_result);
  EXPECT_TRUE(enabled);
  EXPECT_EQ(first, "none");
  EXPECT_EQ(second, "none");

  // Ensure the PRF is redacted from logs.
  EXPECT_THAT(GetDeviceLog(), testing::HasSubstr("\"prf\": \"[redacted]\""));
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, GetAssertionWithPrf) {
  /* Test script:
   *  - Prerequisites:
   *       Enclave not registered
   *       Trusted vault state is recoverable
   *       Existing user account with password sync enabled
   *       Platform UV unavailable
   *       Synced passkey for the RP available
   * 1. Modal GetAssertion request invoked by RP, includes PRF request.
   * 2. Priority mechanism selection for synced passkey appears, test confirms
   * 3. Window to recover security domain appears, test simulates reauth
   * 4. Test selects a GPM PIN
   * 5. Device registration with enclave succeeds
   * 6. GetAssertion succeeds with PRF results.
   */
  SetTrustedVaultRecoverable();
  AddTestPasskeyToModel();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  const std::string kEval =
      "eval: { first: new Uint8Array([1]), second: new Uint8Array([2]) }";
  content::ExecuteScriptAsync(
      web_contents, base::ReplaceStringPlaceholders(
                        kGetAssertionWithPrf, {kEval}, /*offsets=*/nullptr));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  bool enabled;
  std::string first, second;
  std::tie(enabled, first, second) = ParsePrfResult(script_result);
  EXPECT_FALSE(enabled);
  EXPECT_EQ(first, "wxrrL9DHkZivKyIp/cg2mRfnB2v4J+M8EevFaBqxpRc=");
  EXPECT_EQ(second, "zx7riv8qxdelsyWdRRSZSrzFji35j4fZFnr30gKf8r8=");
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       RegisterDeviceWithGpmPin_MakeCredentialWithUV_Success) {
  /* Test script:
   *  - Prerequisites:
   *       Enclave not registered
   *       No existing security domain secrets
   *       Existing user account with password sync enabled
   *       Platform UV unavailable
   * 1. Modal MakeCredential request invoked by RP, requires UV.
   * 2. Mechanism selection appears; test chooses enclave.
   * 3. UI for creating passkey appears; test chooses create
   * 4. UI for creating GPM pin appears; test selects pin
   * 5. Device registration with enclave succeeds
   * 6. MakeCredential succeeds
   *
   * Notably, user verification is asserted without a second GPM PIN prompt.
   */
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MakeCredential_RecoverWithGPMPIN_Success) {
  /* Test script:
   *  - Prerequisites:
   *       Enclave not registered
   *       Security domain exists with GPM PIN.
   *       Existing user account with password sync enabled
   *       Platform UV unavailable
   * 1. Modal MakeCredential request invoked by RP, requires UV.
   * 2. Mechanism selection appears; test chooses enclave.
   * 3. UI for onboarding appears; test accepts it
   * 4. Test simiulates MagicArch
   * 5. Test selects a GPM PIN
   * 6. Device registration with enclave succeeds
   * 7. MakeCredential succeeds
   *
   * Notably, user verification is asserted without a second GPM PIN prompt.
   */
  AuthenticationFactorsResult registration_state_result;
  registration_state_result.state =
      AuthenticationFactorsResult::State::kRecoverable;
  registration_state_result.key_version = kSecretVersion;
  registration_state_result.gpm_pin_metadata = trusted_vault::GpmPinMetadata(
      "public key",
      trusted_vault::UsableRecoveryPinMetadata(
          MakeWrappedPINForTesting(kSecurityDomainSecret, "123456"),
          /*expiry=*/base::Time::Now() + base::Seconds(10000)));
  SetMockVaultConnectionOnRequestDelegate(std::move(registration_state_result));

  security_domain_service_->pretend_there_are_members();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

// Regression test for https://crbug.com/465139934 ("Chrome crashes after
// unlocking passkeys in a different browser tab").
IN_PROC_BROWSER_TEST_F(
    EnclaveAuthenticatorBrowserTest,
    MakeCredential_WhenPasskeysUnlockedViaExplicitFlowInOtherTab) {
  // Starting from the passkey locked state.
  SetTrustedVaultRecoverable();
  EnableUVKeySupport();

  // Opening a browser tab and perforing the passkey creation operation there.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();
  // Since passkeys are locked, the passkey creation operation triggers the
  // passkey unlock flow.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();

  // After the first step of the given passkey unlock flow we are simulating
  // the concurrent passkey unlocking: storing a key from an explicit flow and
  // adding device to account.
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  base::test::TestFuture<bool> add_future;
  enclave_manager().AddDeviceToAccount(std::nullopt, add_future.GetCallback());
  EXPECT_TRUE(add_future.Wait());
  EXPECT_TRUE(add_future.Get());

  // Resuming the passkey creation flow.
  dialog_model()->OnGPMTrustThisComputer();
  // Since passkeys are already unlocked, GPM Enclave Controller is supposed to
  // restart the passkey creation operation (so the expected step is
  // `kGPMCreatePasskey`).
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  // And it is expected that the passkey can be successfully created.
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

// Regression test for https://crbug.com/465139934 ("Chrome crashes after
// unlocking passkeys in a different browser tab").
IN_PROC_BROWSER_TEST_F(
    EnclaveAuthenticatorBrowserTest,
    MakeCredential_WhenPasskeysUnlockedViaOpportunisticFlowInOtherTab) {
  // Starting from the passkey locked state.
  SetTrustedVaultRecoverable();
  EnableUVKeySupport();

  // Opening a browser tab and perforing the passkey creation operation there.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();
  // Since passkeys are locked, the passkey creation operation triggers the
  // passkey unlock flow.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();

  // After the first step of the given passkey unlock flow we are simulating
  // the concurrent passkey unlocking: storing a key from an opportunistic flow.
  // As a part of opportunistic key retrieval flow Enclave Manager adds device
  // to account.
  SimulateOpportunisticTrustedVaultKeyRetrieval();

  // Resuming the passkey creation flow.
  dialog_model()->OnGPMTrustThisComputer();
  // Since passkeys are already unlocked, GPM Enclave Controller is supposed to
  // restart the passkey creation operation (so the expected step is
  // `kGPMCreatePasskey`).
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  // And it is expected that the passkey can be successfully created.
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

// Regression test for https://crbug.com/465139934 ("Chrome crashes after
// unlocking passkeys in a different browser tab"). This test simulates
// unlocking passkeys and creating a GPM PIN, with concurrent unlocking of
// passkeys during the PIN creation.
IN_PROC_BROWSER_TEST_F(
    EnclaveAuthenticatorBrowserTest,
    MakeCredential_AndCreateGpmPin_WhenPasskeysUnlockedViaOpportunisticFlowInOtherTab) {
  // Starting from the passkey locked state and empty security domain (for
  // ensuring that we will be prompted to create a PIN).
  EnableUVKeySupport();
  SetTrustedVaultEmpty();

  // Opening a browser tab and perforing the passkey creation operation there.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();
  // Since passkeys are locked and there are no security domain members, the
  // passkey creation operation triggers the PIN creation flow.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  model_observer()->WaitForStep();

  // After the PIN creation prompt we are simulating the concurrent passkey
  // unlocking: storing a key from an opportunistic flow. As a part of
  // opportunistic key retrieval flow Enclave Manager adds device to account.
  SetTrustedVaultRecoverable();
  SimulateOpportunisticTrustedVaultKeyRetrieval();

  // Resuming the passkey and PIN creation flow.
  dialog_model()->OnGPMPinEntered(u"123456");
  // Since passkeys are already unlocked, GPM Enclave Controller is supposed to
  // restart the passkey creation operation (so the expected step is
  // `kGPMCreatePasskey`).
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  // And it is expected that the passkey can be successfully created.
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

// Regression test for crbug.com/389093329.
// Tests that Chrome doesn't crash when recovering from another source during a
// WebAuthn request if GPMEnclaveController advances a step after keys have been
// stored but before the enclave is ready.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MakeCredentialStoreKeysFromAnotherSource) {
  // First, make sure we can recover from a PIN.
  const std::string pin = "123456";
  base::test::TestFuture<bool> setup_future;
  enclave_manager().SetupWithPIN(pin, setup_future.GetCallback());
  ASSERT_TRUE(setup_future.Wait());
  ASSERT_TRUE(setup_future.Get());

  // Throw away the registration so the UI wants to recover.
  enclave_manager().ClearRegistrationForTesting();

  // Start a passkey make credential and get to the "trust this device" screen.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();

  // Simulate key retrieval from another source. This must not yet finish
  // enrollment (or we are not testing the conditions that cause the crash).
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  ASSERT_FALSE(enclave_manager().IsReady());

  // Accepting the dialog should trigger the "trust this computer" screen again,
  // since the dialog is reset after key retrieval made the state stale.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  // Now finish enrolling with the enclave.
  base::test::TestFuture<bool> enroll_enclave_future;
  enclave_manager().AddDeviceAndPINToAccount(
      pin, security_domain_service_->GetPinMemberPublicKey(),
      enroll_enclave_future.GetCallback());
  ASSERT_TRUE(enroll_enclave_future.Wait());
  ASSERT_TRUE(enroll_enclave_future.Get());
  ASSERT_TRUE(enclave_manager().IsReady());

  // Finally, go through recovery. This used to make Chrome crash.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

// Regression test for https://crbug.com/445161563 ("Chrome on Linux crashes
// after removing passkey access in GPM settings").
// TODO(http://crbug.com/467196933) Fix this test on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_MakeCredential_WhenPasskeysBecomingUnregistered \
  DISABLED_MakeCredential_WhenPasskeysBecomingUnregistered
#else
#define MAYBE_MakeCredential_WhenPasskeysBecomingUnregistered \
  MakeCredential_WhenPasskeysBecomingUnregistered
#endif
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MAYBE_MakeCredential_WhenPasskeysBecomingUnregistered) {
  // Starting from the passkeys unlocked state.
  EnableUVKeySupport();
  SetTrustedVaultRecoverable();
  SimulateOpportunisticTrustedVaultKeyRetrieval();

  // Opening a browser tab and perforing the passkey creation operation there.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();
  // Since passkeys are unlocked, the expected step is `kGPMCreatePasskey`.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  // After the first step of the given passkey creation flow we are simulating
  // the concurrent removal of the passkey access by clearing registration of
  // Enclave Manager.
  enclave_manager().ClearRegistrationForTesting();
  // But we are keeping the trusted vault recoverable.
  SetTrustedVaultRecoverable();

  // Resuming the passkey creation flow.
  dialog_model()->OnGPMCreationConfirmed();
  // GPM Enclave Controller is supposed to recognize that passkeys are locked
  // now, and the passkey creation operation must be restarted. Since passkeys
  // are locked, the user will need to unlock passkeys (so the expected step is
  // `kGPMTrustThisComputerCreation`).
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  model_observer()->WaitForStep();
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();
  // And it is expected that the passkey can be successfully created.
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

// Regression test for crbug.com/485281824.
// Tests that after recovering via the opportunistic flow, the GPM PIN works.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       UnlockedViaOpportunisticFlowWithGpmPin) {
  // First, register the device with a GPM PIN.
  SetTrustedVaultEmpty();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  const std::optional<std::vector<uint8_t>> security_domain_secret =
      FakeMagicArch::RecoverWithPIN("123456", *security_domain_service_,
                                    *recovery_key_store_);
  ASSERT_TRUE(security_domain_secret);

  // Unregister the device.
  enclave_manager().ClearRegistrationForTesting();

  // Perform opportunistic key retrieval.
  EnclaveKeysWaiter enclave_keys_waiter(&enclave_manager());
  SimulateTrustedVaultKeyRetrieval(*security_domain_secret, kSecretVersion,
                                   /*with_store_keys_lock=*/false);
  ASSERT_EQ(enclave_keys_waiter.Wait(),
            EnclaveManager::OutOfContextRecoveryOutcome::
                kStoreKeysFromOpportunisticFlowSucceeded);
  ASSERT_TRUE(enclave_manager().has_wrapped_pin());

  // Make a credential with UV = required.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
  EXPECT_TRUE(enclave_manager().has_wrapped_pin());
}

// Regression test for crbug.com/489315488.
// Tests that concurrent change of Sync consent shouldn't impact the
// opportunistic key retrieval.
IN_PROC_BROWSER_TEST_F(
    EnclaveAuthenticatorBrowserTest,
    UnlockedViaOpportunisticFlowWithConcurrentSyncConsentChange) {
  auto* const identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  SetTrustedVaultRecoverable();
  EnableUVKeySupport();

  // Loading Enclave Manager (the loaded state of Enclave Manager is helpful for
  // reproducing the conditions for testing the aforementioned regression).
  base::test::TestFuture<void> add_future;
  enclave_manager().Load(add_future.GetCallback());
  EXPECT_TRUE(add_future.Wait());

  // Perform opportunistic key retrieval.
  EnclaveKeysWaiter enclave_keys_waiter(&enclave_manager());
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/false);
  // Simulate the concurrent change of Sync consent (in case of the
  // aforementioned regression the concurrent modification of the sync consent
  // was causing the failure of the opportunistic retrieval).
  identity_manager->GetPrimaryAccountMutator()->RevokeSyncConsent(
      signin_metrics::ProfileSignout::kTest);
  // The change of the Sync consent shouldn't impact the opportunistic key
  // retrieval.
  EXPECT_EQ(enclave_keys_waiter.Wait(),
            EnclaveManager::OutOfContextRecoveryOutcome::
                kStoreKeysFromOpportunisticFlowSucceeded);

  // Verify that we can successfully use passkeys.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MakeCredential_RecoverWithLSKF_Success) {
  /* Test script:
   *  - Prerequisites:
   *       Enclave not registered
   *       Security domain exists with GPM PIN.
   *       Existing user account with password sync enabled
   *       Platform UV unavailable
   * 1. Modal MakeCredential request invoked by RP, requires UV.
   * 2. Mechanism selection appears; test chooses enclave.
   * 3. UI for onboarding appears; test accepts it
   * 4. Test simiulates MagicArch
   * 5. Test selects a GPM PIN
   * 6. Device registration with enclave succeeds
   * 7. MakeCredential succeeds
   *
   * Notably, user verification is asserted without a second GPM PIN prompt.
   */
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);

  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

// Tests recovering from an LSKF when there is also a GPM PIN that cannot be
// used for recovery. Regression test for crbug.com/402427390.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MakeCredential_RecoverWithLSKFAndUnusablePIN) {
  // First, register with a PIN.
  {
    SetTrustedVaultEmpty();
  }
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  // Then, have the security domain service mark the PIN as unusable and recover
  // from an LSKF.
  security_domain_service_->MakePinMemberUnusable();
  enclave_manager().ClearRegistrationForTesting();
  AuthenticationFactorsResult registration_state_result;
  registration_state_result.state =
      AuthenticationFactorsResult::State::kRecoverable;
  registration_state_result.key_version = kSecretVersion;
  registration_state_result.gpm_pin_metadata = trusted_vault::GpmPinMetadata(
      security_domain_service_->GetPinMemberPublicKey(),
      /*pin_metadata=*/std::nullopt);
  SetMockVaultConnectionOnRequestDelegate(std::move(registration_state_result));
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       CreatingDuplicateGivesInvalidStateError) {
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialReturnId);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  std::optional<std::vector<uint8_t>> cred_id =
      ParseCredentialId(script_result);
  ASSERT_TRUE(cred_id);

  content::ExecuteScriptAsync(
      web_contents,
      base::ReplaceStringPlaceholders(kMakeCredentialWithExcludedCredential,
                                      {base::Base64Encode(*cred_id)},
                                      /*offsets=*/nullptr));
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("InvalidStateError"));
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       RecoverWithLSKF_GetAssertion_Success) {
  /* Test script:
   *  - Prerequisites:
   *       Enclave not registered
   *       Trusted vault state is recoverable
   *       Existing user account with password sync enabled
   *       Platform UV unavailable
   *       Synced passkey for the RP available
   * 1. Modal GetAssertion request invoked by RP
   * 2. Priority mechanism selection for synced passkey appears, test confirms
   * 3. Window to recover security domain appears, test simulates reauth
   * 4. Test selects a GPM PIN
   * 5. Device registration with enclave succeeds
   * 6. GetAssertion succeeds
   */
  SetTrustedVaultRecoverable();
  AddTestPasskeyToModel();

  class PasskeyModelObserver : public webauthn::PasskeyModel::Observer {
   public:
    void OnPasskeysChanged(
        const std::vector<webauthn::PasskeyModelChange>& changes) override {
      for (const auto& change : changes) {
        if (change.type() == webauthn::PasskeyModelChange::ChangeType::UPDATE) {
          CHECK(!did_update);
          did_update = true;
        }
      }
    }

    void OnPasskeyModelShuttingDown() override {}
    void OnPasskeyModelIsReady(bool is_ready) override {}

    bool did_update = false;
  };
  PasskeyModelObserver passkey_model_observer;
  passkey_model().AddObserver(&passkey_model_observer);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  EXPECT_FALSE(passkey_model_observer.did_update);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
  passkey_model().RemoveObserver(&passkey_model_observer);
  EXPECT_TRUE(passkey_model_observer.did_update);
  auto passkeys = passkey_model().GetPasskeys(
      webauthn::PasskeyModel::AnyRp(),
      webauthn::PasskeyModel::ShadowedCredentials::kInclude);
  ASSERT_EQ(passkeys.size(), 1u);
  // The update time should be in the last 10 minutes.
  EXPECT_LT((base::Time::Now() -
             base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(
                 passkeys[0].last_used_time_windows_epoch_micros())))
                .InMinutes(),
            10);
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       RegisterDeviceWithGpmPin_UVRequestsWithWrongPIN) {
  /* Test script:
   *  - Prerequisites:
   *       Enclave not registered
   *       No existing security domain secrets
   *       Existing user account with password sync enabled
   *       Platform UV unavailable
   * 1.  Modal MakeCredential request invoked by RP, requires UV.
   * 2.  Mechanism selection appears; test chooses enclave.
   * 3.  UI for creating passkey appears; test chooses create
   * 4.  UI for creating GPM pin appears; test selects pin
   * 5.  Device registration with enclave succeeds
   * 6.  MakeCredential succeeds
   * 7.  Another modal MakeCredential request is invoked by RP, requiring UV
   * 8.  Test enters wrong PIN
   * 9.  PIN entry dialog appears again, test enters correct PIN
   * 10. Modal GetAssertion request invoked by RP, requires UV
   * 11. Test enters wrong PIN
   * 12. PIN entry dialog appears again, test enters correct PIN
   *
   * Notably, user verification is asserted without a second GPM PIN prompt.
   */
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // A second MakeCredential, with incorrect PIN and then correct PIN.
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  EXPECT_EQ(browser()->GetProfile()->GetPrefs()->GetInteger(
                webauthn::pref_names::kEnclaveFailedPINAttemptsCount),
            0);
  model_observer()->ObserveNextStep();
  dialog_model()->OnGPMPinEntered(u"111111");
  model_observer()->WaitForStep();

  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  EXPECT_EQ(browser()->GetProfile()->GetPrefs()->GetInteger(
                webauthn::pref_names::kEnclaveFailedPINAttemptsCount),
            1);
  dialog_model()->OnGPMPinEntered(u"123456");

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // GetAssertion, with incorrect and then correct PIN.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  EXPECT_EQ(browser()->GetProfile()->GetPrefs()->GetInteger(
                webauthn::pref_names::kEnclaveFailedPINAttemptsCount),
            0);
  model_observer()->ObserveNextStep();
  dialog_model()->OnGPMPinEntered(u"111111");
  model_observer()->WaitForStep();

  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  EXPECT_EQ(browser()->GetProfile()->GetPrefs()->GetInteger(
                webauthn::pref_names::kEnclaveFailedPINAttemptsCount),
            1);
  dialog_model()->OnGPMPinEntered(u"123456");

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  EXPECT_EQ(browser()->GetProfile()->GetPrefs()->GetInteger(
                webauthn::pref_names::kEnclaveFailedPINAttemptsCount),
            0);
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       GpmPinRegistrationPersistAcrossRestart) {
  /* Test script:
   *  - Prerequisites:
   *       Enclave not registered
   *       No existing security domain secrets
   *       Existing user account with password sync enabled
   *       Platform UV unavailable
   * 1. Modal MakeCredential request invoked by RP
   * 2. Mechanism selection appears; test chooses enclave credential
   * 3. UI for creating passkey appears; test chooses create
   * 4. UI for creating GPM pin appears; test selects pin
   * 5. Device registration with enclave succeeds
   * 6. MakeCredential succeeds
   * 7. Test clears the EnclaveManager state to force load from disk
   * 8. Modal MakeCredential request invoked by RP
   * 9. Mechanism selection appears; test chooses enclave credential
   */
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  delegate_observer()->WaitForDelegateDestruction();

  enclave_manager().ResetForTesting();

  EXPECT_EQ(enclave_manager().IsLoaded(), false);

  // Checks that a following request goes straight to ready state.
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_TRUE(IsReady(request_delegate()
                          ->enclave_controller_for_testing()
                          ->account_state_for_testing()));
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, UserCancelsUV) {
  EnableUVKeySupport();
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // Do a get() to ensure that any deferred UV key creation has happened.

  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  // Do a get() where the signing fails, simulating the user canceling the
  // request. There should not be any Chrome error UI.

  fake_uv_provider_.emplace<crypto::ScopedFailingUserVerifyingKeyProvider>();
  enclave_manager().ClearCachedKeysForTesting();

  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kClosed);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("\"error NotAllowedError"));
}

// Tests that if the enclave is still loading when the user taps a passkey from
// autofill, Chrome does not jump to the modal loading UI as autofill can
// display that instead. Regression test for crbug.com/343480031.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       ConditionalMediationLoading) {
  // Set up a trusted vault connection that lets us control the time it
  // resolves.
  SetTrustedVaultSlowAndCacheCallback();

  // Execute a conditional UI request.
  AddTestPasskeyToModel();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionConditionalUI);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kPasskeyAutofill);
  model_observer()->WaitForStep();

  dialog_model()->OnAccountPreselectedIndex(0);

  // The modal UI should not be shown yet.
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kPasskeyAutofill);

  // Resolve the connection and wait for the next step.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  AuthenticationFactorsResult registration_state_result;
  registration_state_result.state =
      AuthenticationFactorsResult::State::kRecoverable;
  registration_state_result.key_version = kSecretVersion;
  std::move(cached_connection_cb()).Run(std::move(registration_state_result));
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       ConditionalAssertionWhileFullySetUp) {
  // This test reproduces crbug.com/374366241. It performs a conditional request
  // to generate an assertion and then triggers another conditional UI request.
  // At one point this crashed.
  SetTrustedVaultRecoverable();
  AddTestPasskeyToModel();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionConditionalUI);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kPasskeyAutofill);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnAccountPreselectedIndex(0);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  content::ExecuteScriptAsync(web_contents, kGetAssertionConditionalUI);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kPasskeyAutofill);
  model_observer()->WaitForStep();
  // Not crashing here is success.
  dialog_model()->OnAccountPreselectedIndex(0);
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, GpmEnclaveNeedsReauth) {
  // Set the account state to a recoverable signin error.
  auto* const identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  CoreAccountId account =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_manager, account,
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));

  // Add a passkey to make sure it's not shown.
  AddTestPasskeyToModel();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvDiscouraged);
  delegate_observer()->WaitForUI();

  // The dialog should always jump to the mechanism selection for signin errors.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kMechanismSelection);
  model_observer()->WaitForStep();
  ASSERT_EQ(browser()->tab_strip_model()->count(), 1);

  // No credentials should be displayed since tapping on them won't work.
  EXPECT_FALSE(
      std::ranges::any_of(dialog_model()->mechanisms, [](const auto& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::Credential>(m.type);
      }));

  // The button has text indicating the user they need to sign in.
  const auto sign_in_again_mech =
      std::ranges::find_if(dialog_model()->mechanisms, [](const auto& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::SignInAgain>(m.type);
      });
  ASSERT_NE(sign_in_again_mech, dialog_model()->mechanisms.end());
  EXPECT_EQ(sign_in_again_mech->name,
            l10n_util::GetStringUTF16(IDS_WEBAUTHN_SIGN_IN_AGAIN_TITLE));
  std::move(sign_in_again_mech->callback).Run();

  // Tapping the button should cancel the request and open a new tab for reauth.
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_TRUE(script_result.starts_with("\"error NotAllowedError"))
      << script_result;
  EXPECT_EQ(browser()->tab_strip_model()->count(), 2);
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       NoReauthButtonForSecurityKeyRequests) {
  // Set the account state to a recoverable signin error.
  auto* const identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  CoreAccountId account =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_manager, account,
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));

  // Add a passkey to make sure it's not shown.
  AddTestPasskeyToModel();

  // Make a get assertion request that has a USB-only list of transports.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionSecurityKey);
  delegate_observer()->WaitForUI();

  // The reauth button should not be displayed.
  EXPECT_FALSE(
      std::ranges::any_of(dialog_model()->mechanisms, [](const auto& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::SignInAgain>(m.type);
      }));
}

// Tests that if the enclave is the default, but loading takes too long, the
// user is sent to the mechanism selection screen instead.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       EnclaveIsDefaultButTakesTooLong) {
  // Set up a trusted vault connection that lets us control the time it
  // resolves.
  SetTrustedVaultSlowAndCacheCallback();

  // Execute a make credential request.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);

  // The UI should be made ready, but not shown yet.
  delegate_observer()->WaitForUI();
  ASSERT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kNotStarted);

  // Wait for time it takes to decide to jump to the mechanism selection screen.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kMechanismSelection);
  timer_task_runner_->FastForwardBy(GPMEnclaveController::kLoadingTimeout);
  model_observer()->WaitForStep();
  EXPECT_FALSE(dialog_model()->ui_disabled_);

  // Select Google Password Manager. This should trigger the loading UI.
  dialog_model()->OnGPMCreationSelected();
  EXPECT_TRUE(dialog_model()->ui_disabled_);
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kMechanismSelection);

  // Resolve the connection.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  AuthenticationFactorsResult registration_state_result;
  registration_state_result.state =
      AuthenticationFactorsResult::State::kRecoverable;
  registration_state_result.key_version = kSecretVersion;
  std::move(cached_connection_cb()).Run(std::move(registration_state_result));
  model_observer()->WaitForStep();
}

// Tests that if another authenticator takes over the UI (e.g. kClientPinEntry)
// while the enclave is still loading its account state, completing the account
// state download does not overwrite the active UI step.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       StepTransitionWhileLoadingCancelsPendingGpmFlow) {
  SetTrustedVaultSlowAndCacheCallback();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);

  // Enclave is the priority mechanism and is still loading, so the UI is not
  // shown yet.
  delegate_observer()->WaitForUI();
  ASSERT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kNotStarted);

  // Simulate another authenticator (e.g. a USB security key) transitioning the
  // dialog to kClientPinEntry while the enclave account state is still loading.
  dialog_model()->SetStep(
      AuthenticatorRequestDialogModel::Step::kClientPinEntry);

  // Resolve the trusted vault connection. The UI should remain on
  // kClientPinEntry instead of being overwritten by GPM.
  AuthenticationFactorsResult registration_state_result;
  registration_state_result.state =
      AuthenticationFactorsResult::State::kRecoverable;
  registration_state_result.key_version = kSecretVersion;
  std::move(cached_connection_cb()).Run(std::move(registration_state_result));
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kClientPinEntry);

  // Fast-forwarding past the loading timeout should also not overwrite the
  // active step.
  timer_task_runner_->FastForwardBy(GPMEnclaveController::kLoadingTimeout);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kClientPinEntry);
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       GpmEnclaveNeedsReauthOnGoogleCom) {
  // Set the account state to a recoverable signin error.
  auto* const identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  CoreAccountId account =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_manager, account,
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));

  // Add a passkey to make sure it's not shown.
  AddTestPasskeyToModel();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("accounts.google.com", "/title1.html")));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents,
                              kGetAssertionUvDiscouragedWithGoogleRp);
  delegate_observer()->WaitForUI();

  ASSERT_EQ(browser()->tab_strip_model()->count(), 1);
  // The sign in button is not visible.
  const auto sign_in_again_mech =
      std::ranges::find_if(dialog_model()->mechanisms, [](const auto& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::SignInAgain>(m.type);
      });
  ASSERT_EQ(sign_in_again_mech, dialog_model()->mechanisms.end());
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       UserResetsSecurityDomain) {
  EnableUVKeySupport();
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  // Now simulate a security domain reset by increasing the epoch. Chrome must
  // not create a credential encrypted to the previous security domain secret.
  // Instead it should notice the reset and try to set up the security domain
  // again.

  AuthenticationFactorsResult registration_state_result;
  registration_state_result.state = AuthenticationFactorsResult::State::kEmpty;
  registration_state_result.key_version = kSecretVersion + 1;
  SetMockVaultConnectionOnRequestDelegate(std::move(registration_state_result));

  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
}

#if BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, BiometricsInPWA) {
  // When requesting biometrics in a PWA, Touch ID should never be used.
  // Create a BrowserWindowInterface of type `TYPE_APP`, like a PWA.
  BrowserWindowInterface* app_browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForApp(
          "appname", /*trusted_source=*/true, gfx::Rect(0, 0, 500, 500),
          browser()->GetProfile(),
          /*from_user_gesture=*/true));
  ASSERT_EQ(app_browser->GetType(), BrowserWindowInterface::Type::TYPE_APP);
  app_browser->GetWindow()->Show();

  ASSERT_TRUE(NavigateToURLWithDisposition(
      app_browser, https_server_.GetURL("www.example.com", "/title1.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  content::WebContents* web_contents =
      app_browser->tab_strip_model()->GetActiveWebContents();

  SetTrustedVaultRecoverable(kSecretVersion,
                             web_contents->GetPrimaryMainFrame());
  AddTestPasskeyToModel();
  EnableUVKeySupport();
  SetBiometricsEnabled(true);

  // Trigger a get() call to initialize the enclave. UV will be satisfied by
  // entering the PIN.
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  // Do a get() call that uses biometrics. Check that Touch ID wasn't used.

  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  EXPECT_FALSE(std::ranges::contains(
      model_observer()->all_steps(),
      AuthenticatorRequestDialogModel::Step::kGPMTouchID));
}
#endif

// Without a Windows-on-ARM device we've been unable to debug why these
// tests fail in that that context.
#if BUILDFLAG(IS_WIN) && defined(ARCH_CPU_ARM64)
#define MAYBE_NoGpmForCrossPlatformAttachment \
  DISABLED_NoGpmForCrossPlatformAttachment
#else
#define MAYBE_NoGpmForCrossPlatformAttachment NoGpmForCrossPlatformAttachment
#endif
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MAYBE_NoGpmForCrossPlatformAttachment) {
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialCrossPlatform);
  delegate_observer()->WaitForUI();

  EXPECT_TRUE(
      std::ranges::none_of(dialog_model()->mechanisms, [](const auto& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::Enclave>(m.type);
      }));
  EXPECT_FALSE(request_delegate()->enclave_controller_for_testing());
}

#if BUILDFLAG(IS_WIN) && defined(ARCH_CPU_ARM64)
#define MAYBE_NoGpmCreationIfPasswordManagerDisabled \
  DISABLED_NoGpmCreationIfPasswordManagerDisabled
#else
#define MAYBE_NoGpmCreationIfPasswordManagerDisabled \
  NoGpmCreationIfPasswordManagerDisabled
#endif
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MAYBE_NoGpmCreationIfPasswordManagerDisabled) {
  EnableUVKeySupport();
  CheckRegistrationStateNotRequested();

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableService, false);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  EXPECT_TRUE(
      std::ranges::none_of(dialog_model()->mechanisms, [](const auto& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::Enclave>(m.type);
      }));
  EXPECT_FALSE(request_delegate()->enclave_controller_for_testing());
  EXPECT_TRUE(dialog_model()->gpm_create_available_but_disabled_by_policy);
}

#if BUILDFLAG(IS_WIN) && defined(ARCH_CPU_ARM64)
#define MAYBE_NoGpmCreationIfPasswordManagerPasskeysDisabled \
  DISABLED_NoGpmCreationIfPasswordManagerPasskeysDisabled
#else
#define MAYBE_NoGpmCreationIfPasswordManagerPasskeysDisabled \
  NoGpmCreationIfPasswordManagerPasskeysDisabled
#endif
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MAYBE_NoGpmCreationIfPasswordManagerPasskeysDisabled) {
  EnableUVKeySupport();
  CheckRegistrationStateNotRequested();

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnablePasskeys, false);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  EXPECT_TRUE(
      std::ranges::none_of(dialog_model()->mechanisms, [](const auto& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::Enclave>(m.type);
      }));
  EXPECT_FALSE(request_delegate()->enclave_controller_for_testing());
  EXPECT_TRUE(dialog_model()->gpm_create_available_but_disabled_by_policy);
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, EnrollAndCreate) {
  EnableUVKeySupport();
  SetTrustedVaultRecoverable();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();
  EXPECT_TRUE(
      request_delegate()->enclave_controller_for_testing()->is_active());
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       GetAssertionWithPlatformUV) {
  SetTrustedVaultRecoverable();
  AddTestPasskeyToModel();
  EnableUVKeySupport();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

// Tests hiding a passkey using the Signal API, then restoring it.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       SignalApiHideAndRestorePasskey) {
  AddTestPasskeyToModel();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);

  // Make a request and expect to see the credential listed as a mechanism.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvDiscouraged);
  delegate_observer()->WaitForUI();
  std::vector<uint8_t> user_id =
      std::get<AuthenticatorRequestDialogModel::Mechanism::Credential>(
          dialog_model()
              ->mechanisms.at(*dialog_model()->priority_mechanism_index)
              .type)
          ->user_id;
  EXPECT_EQ(base::span(user_id), TestProtobufUserId());
  dialog_model()->CancelAuthenticatorRequest();
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));

  // Hide the passkey.
  content::ExecuteScriptAsync(web_contents, kSignalHideTestPasskey);
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ("\"webauthn: OK\"", script_result);

  // The credential should not be offered in the next request.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvDiscouraged);
  delegate_observer()->WaitForUI();
  EXPECT_TRUE(
      std::ranges::none_of(dialog_model()->mechanisms, [](const auto& mech) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::Credential>(mech.type);
      }));
  dialog_model()->CancelAuthenticatorRequest();
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));

  // Restore the passkey.
  content::ExecuteScriptAsync(web_contents, kSignalRestoreTestPasskey);
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ("\"webauthn: OK\"", script_result);

  // Make a request and expect to see the credential listed again.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvDiscouraged);
  delegate_observer()->WaitForUI();
  user_id = std::get<AuthenticatorRequestDialogModel::Mechanism::Credential>(
                dialog_model()
                    ->mechanisms.at(*dialog_model()->priority_mechanism_index)
                    .type)
                ->user_id;
  EXPECT_EQ(base::span(user_id), TestProtobufUserId());
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       NotForSameGoogleAccount) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("accounts.google.com", "/title1.html")));
  EnableUVKeySupport();

  // The enclave should not appear when attempting to create a Google passkey
  // for the same account.
  {
    CheckRegistrationStateNotRequested();
    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    content::DOMMessageQueue message_queue(web_contents);
    content::ExecuteScriptAsync(
        web_contents,
        base::ReplaceStringPlaceholders(kMakeCredentialGoogle, {kSyncEmail},
                                        /*offsets=*/nullptr));
    delegate_observer()->WaitForUI();
    model_observer_->WaitForStart();
    EXPECT_TRUE(
        std::ranges::none_of(dialog_model()->mechanisms, [](const auto& m) {
          return std::holds_alternative<
              AuthenticatorRequestDialogModel::Mechanism::Enclave>(m.type);
        }));
    dialog_model()->CancelAuthenticatorRequest();
    std::string script_result;
    ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
    delegate_observer()->WaitForDelegateDestruction();
  }

  // For Google-internal users, the username in the create request is just the
  // local part of the email address. Enclave should not appear for those cases
  // either.
  {
    CheckRegistrationStateNotRequested();
    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    content::DOMMessageQueue message_queue(web_contents);
    content::ExecuteScriptAsync(
        web_contents, base::ReplaceStringPlaceholders(kMakeCredentialGoogle,
                                                      {kSyncEmailLocalPartOnly},
                                                      /*offsets=*/nullptr));
    delegate_observer()->WaitForUI();
    model_observer_->WaitForStart();
    EXPECT_TRUE(
        std::ranges::none_of(dialog_model()->mechanisms, [](const auto& m) {
          return std::holds_alternative<
              AuthenticatorRequestDialogModel::Mechanism::Enclave>(m.type);
        }));
    dialog_model()->CancelAuthenticatorRequest();
    std::string script_result;
    ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
    delegate_observer()->WaitForDelegateDestruction();
  }

  // But trying to create a passkey for a different account is fine.
  {
    SetTrustedVaultRecoverable();

    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    content::DOMMessageQueue message_queue(web_contents);
    content::ExecuteScriptAsync(
        web_contents,
        base::ReplaceStringPlaceholders(
            kMakeCredentialGoogle, {std::string(kSyncEmail) + "_different"},
            /*offsets=*/nullptr));
    delegate_observer()->WaitForUI();
    model_observer_->WaitForStart();
    EXPECT_FALSE(
        std::ranges::none_of(dialog_model()->mechanisms, [](const auto& m) {
          return std::holds_alternative<
              AuthenticatorRequestDialogModel::Mechanism::Enclave>(m.type);
        }));
    dialog_model()->CancelAuthenticatorRequest();
    std::string script_result;
    ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
    delegate_observer()->WaitForDelegateDestruction();
  }
}

// Tests that an allow list filters the available GPM credentials.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       GetAssertionWithAllowList) {
  const std::vector<uint8_t> kCredId1 = {1, 2,  3,  4,  5,  6,  7,  8,
                                         9, 10, 11, 12, 13, 14, 15, 16};
  constexpr char kUserName1[] = "ruby";
  const std::vector<uint8_t> kCredId2 = {16, 15, 14, 13, 12, 11, 10, 9,
                                         8,  7,  6,  5,  4,  3,  2,  1};
  constexpr char kUserName2[] = "yang";

  SetTrustedVaultRecoverable();

  sync_pb::WebauthnCredentialSpecifics passkey1;
  CHECK(passkey1.ParseFromArray(kTestProtobuf, sizeof(kTestProtobuf)));
  passkey1.set_sync_id(kCredId1.data(), kCredId1.size());
  passkey1.set_credential_id(kCredId1.data(), kCredId1.size());
  passkey1.set_user_id(kCredId1.data(), kCredId1.size());
  passkey1.set_user_name(kUserName1);
  passkey1.set_user_display_name(kUserName1);
  passkey_model().AddNewPasskeyForTesting(passkey1);

  sync_pb::WebauthnCredentialSpecifics passkey2;
  CHECK(passkey2.ParseFromArray(kTestProtobuf, sizeof(kTestProtobuf)));
  passkey1.set_sync_id(kCredId2.data(), kCredId2.size());
  passkey2.set_credential_id(kCredId2.data(), kCredId2.size());
  passkey2.set_user_id(kCredId2.data(), kCredId2.size());
  passkey2.set_user_name(kUserName2);
  passkey1.set_user_display_name(kUserName2);
  passkey_model().AddNewPasskeyForTesting(passkey2);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionCredId1);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  // Only the first passkey should be included in the request.
  std::optional<int> found;
  for (size_t i = 0; i < dialog_model()->mechanisms.size(); ++i) {
    if (IsMechanismEnclaveCredential(dialog_model()->mechanisms[i])) {
      ASSERT_EQ(
          std::get<AuthenticatorRequestDialogModel::Mechanism::Credential>(
              dialog_model()->mechanisms[i].type)
              ->user_id,
          kCredId1);
      found = i;
    }
  }
  ASSERT_TRUE(found);
  EXPECT_EQ(found, dialog_model()->priority_mechanism_index);
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       IncognitoModeMakeCredential) {
  BrowserWindowInterface* otr_browser = OpenURLOffTheRecord(
      browser()->GetProfile(),
      https_server_.GetURL("www.example.com", "/title1.html"));
  SetTrustedVaultRecoverable(kSecretVersion, otr_browser->tab_strip_model()
                                                 ->GetActiveWebContents()
                                                 ->GetPrimaryMainFrame());

  // Initially bootstrap from LSKF, ensuring the incognito warning is shown.
  content::WebContents* web_contents =
      otr_browser->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  delegate_observer()->WaitForDelegateDestruction();

  // Ensure the incognito warning is also shown in the non-bootstrapping flow.
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       IncognitoModeGetAssertion) {
  BrowserWindowInterface* otr_browser = OpenURLOffTheRecord(
      browser()->GetProfile(),
      https_server_.GetURL("www.example.com", "/title1.html"));
  SetTrustedVaultRecoverable(kSecretVersion, otr_browser->tab_strip_model()
                                                 ->GetActiveWebContents()
                                                 ->GetPrimaryMainFrame());
  AddTestPasskeyToModel();

  content::WebContents* web_contents =
      otr_browser->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

#if BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       BiometricsDisabledDuringRequest) {
  // If Touch ID is disabled during the course of a request, the UV disposition
  // shouldn't also change. I.e. if we started with the expectation of doing
  // UV=true, the UI expects that to continue, even if we need macOS to prompt
  // for the system password.
  SetTrustedVaultRecoverable();
  AddTestPasskeyToModel();
  EnableUVKeySupport();

  SetBiometricsEnabled(true);

  // The first get() request is satisfied implicitly because recovery was done.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvPreferred);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // During this second get() request, Touch ID will be disabled.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvPreferred);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTouchID);
  model_observer()->WaitForStep();
  SetBiometricsEnabled(false);
  // Disable Touch ID. The request should still resolve with uv=true.
  request_delegate()->dialog_model()->OnGPMTouchIDComplete(false);

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
}

constexpr char kICloudKeychainRecoveryKeyAccessGroup[] =
    MAC_TEAM_IDENTIFIER_STRING ".com.google.common.folsom";

class EnclaveICloudRecoveryKeyTest : public EnclaveAuthenticatorBrowserTest {
 protected:
  crypto::apple::ScopedFakeKeychainV2 scoped_fake_keychain_{
      kICloudKeychainRecoveryKeyAccessGroup};
};

// Tests enrolling an iCloud recovery key when there are no keys already
// enrolled with the recovery service or present in iCloud keychain.
IN_PROC_BROWSER_TEST_F(EnclaveICloudRecoveryKeyTest, Enroll) {
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  delegate_observer()->WaitForDelegateDestruction();

  // Find the iCloud recovery key member.
  const auto icloud_member = std::ranges::find_if(
      security_domain_service_->members(),
      [](const trusted_vault_pb::SecurityDomainMember& member) {
        return member.member_type() == trusted_vault_pb::SecurityDomainMember::
                                           MEMBER_TYPE_ICLOUD_KEYCHAIN;
      });
  ASSERT_NE(icloud_member, security_domain_service_->members().end());

  // Find the recovery key on iCloud keychain.
  base::test::TestFuture<
      std::vector<std::unique_ptr<trusted_vault::ICloudRecoveryKey>>>
      future;
  trusted_vault::ICloudRecoveryKey::Retrieve(
      future.GetCallback(), trusted_vault::SecurityDomainId::kPasskeys,
      kICloudKeychainRecoveryKeyAccessGroup);
  EXPECT_TRUE(future.Wait());
  std::vector<std::unique_ptr<trusted_vault::ICloudRecoveryKey>> recovery_keys =
      future.Take();
  ASSERT_EQ(recovery_keys.size(), 1u);
  std::unique_ptr<trusted_vault::ICloudRecoveryKey> icloud_key =
      std::move(recovery_keys.at(0));

  // Make sure they match.
  EXPECT_EQ(trusted_vault::ProtoStringToBytes(icloud_member->public_key()),
            icloud_key->key()->public_key().ExportToBytes());
}

// Tests enrolling an iCloud recovery key when there is already a recovery key
// stored in iCloud keychain. A new key should be created.
// Regression test for https://crbug.com/360321350.
IN_PROC_BROWSER_TEST_F(EnclaveICloudRecoveryKeyTest,
                       EnrollWithExistingKeyInICloud) {
  // Create an iCloud recovery key.
  base::test::TestFuture<std::unique_ptr<trusted_vault::ICloudRecoveryKey>>
      future;
  trusted_vault::ICloudRecoveryKey::Create(
      future.GetCallback(), trusted_vault::SecurityDomainId::kPasskeys,
      kICloudKeychainRecoveryKeyAccessGroup);
  EXPECT_TRUE(future.Wait());
  std::unique_ptr<trusted_vault::ICloudRecoveryKey> existing_icloud_key =
      future.Take();
  ASSERT_TRUE(existing_icloud_key);

  // Do a make credential request and enroll a PIN.
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  delegate_observer()->WaitForDelegateDestruction();

  // Find the iCloud recovery key member.
  const auto icloud_member = std::ranges::find_if(
      security_domain_service_->members(),
      [](const trusted_vault_pb::SecurityDomainMember& member) {
        return member.member_type() == trusted_vault_pb::SecurityDomainMember::
                                           MEMBER_TYPE_ICLOUD_KEYCHAIN;
      });
  ASSERT_NE(icloud_member, security_domain_service_->members().end());

  // Make sure it does not match the existing key.
  EXPECT_NE(trusted_vault::ProtoStringToBytes(icloud_member->public_key()),
            existing_icloud_key->key()->public_key().ExportToBytes());

  // Instead, a new key should have been created.
  base::test::TestFuture<
      std::vector<std::unique_ptr<trusted_vault::ICloudRecoveryKey>>>
      list_future;
  trusted_vault::ICloudRecoveryKey::Retrieve(
      list_future.GetCallback(), trusted_vault::SecurityDomainId::kPasskeys,
      kICloudKeychainRecoveryKeyAccessGroup);
  EXPECT_TRUE(list_future.Wait());
  std::vector<std::unique_ptr<trusted_vault::ICloudRecoveryKey>> recovery_keys =
      list_future.Take();
  EXPECT_EQ(recovery_keys.size(), 2u);
}

// TODO(crbug.com/368799197): The test is flaky.
// Tests enrolling an iCloud recovery key, then recovering from it.
IN_PROC_BROWSER_TEST_F(EnclaveICloudRecoveryKeyTest, DISABLED_Recovery) {
  {
    // Do a make credential request and enroll a PIN.
    SetTrustedVaultEmpty();

    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    content::DOMMessageQueue message_queue(web_contents);
    content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
    delegate_observer()->WaitForUI();

    model_observer()->SetStepToObserve(
        AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
    model_observer()->WaitForStep();
    EXPECT_EQ(request_delegate()
                  ->enclave_controller_for_testing()
                  ->account_state_for_testing(),
              GPMEnclaveController::AccountState::kEmpty);
    dialog_model()->OnGPMCreationConfirmed();
    EXPECT_EQ(dialog_model()->step(),
              AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
    dialog_model()->OnGPMPinEntered(u"123456");

    std::string script_result;
    ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
    EXPECT_EQ(script_result, "\"webauthn: OK\"");

    delegate_observer()->WaitForDelegateDestruction();

    // Make sure a new recovery key was enrolled.
    base::test::TestFuture<
        std::vector<std::unique_ptr<trusted_vault::ICloudRecoveryKey>>>
        future;
    trusted_vault::ICloudRecoveryKey::Retrieve(
        future.GetCallback(), trusted_vault::SecurityDomainId::kPasskeys,
        kICloudKeychainRecoveryKeyAccessGroup);
    EXPECT_TRUE(future.Wait());
    ASSERT_EQ(future.Get().size(), 1u);
  }

  // Unenroll the current device from the enclave.
  enclave_manager().ClearRegistrationForTesting();
  enclave_manager().ResetForTesting();

  // Do a make credential request and recover with the iCloud key.
  {
    // Set up the mock trusted vault connection to download the iCloud recovery
    // factor that should have been added.
    AuthenticationFactorsResult registration_state_result;
    const auto pin_member = std::ranges::find_if(
        security_domain_service_->members(),
        [](const trusted_vault_pb::SecurityDomainMember& member) {
          return member.member_type() ==
                 trusted_vault_pb::SecurityDomainMember::
                     MEMBER_TYPE_GOOGLE_PASSWORD_MANAGER_PIN;
        });
    const auto& pin_metadata =
        pin_member->member_metadata().google_password_manager_pin_metadata();
    registration_state_result.gpm_pin_metadata = trusted_vault::GpmPinMetadata(
        pin_member->public_key(),
        trusted_vault::UsableRecoveryPinMetadata(
            pin_metadata.encrypted_pin_hash(),
            base::Time::FromSecondsSinceUnixEpoch(
                pin_metadata.expiration_time().seconds())));
    registration_state_result.state =
        AuthenticationFactorsResult::State::kRecoverable;
    registration_state_result.key_version = kSecretVersion;
    const auto icloud_member = std::ranges::find_if(
        security_domain_service_->members(),
        [](const trusted_vault_pb::SecurityDomainMember& member) {
          return member.member_type() ==
                 trusted_vault_pb::SecurityDomainMember::
                     MEMBER_TYPE_ICLOUD_KEYCHAIN;
        });
    ASSERT_NE(icloud_member, security_domain_service_->members().end());
    std::vector<trusted_vault::MemberKeys> member_keys;
    auto member_key = icloud_member->memberships().at(0).keys().at(0);
    member_keys.emplace_back(
        member_key.epoch(),
        std::vector<uint8_t>(member_key.wrapped_key().begin(),
                             member_key.wrapped_key().end()),
        std::vector<uint8_t>(member_key.member_proof().begin(),
                             member_key.member_proof().end()));
    registration_state_result.icloud_keys.emplace_back(
        trusted_vault::SecureBoxPublicKey::CreateByImport(
            std::vector<uint8_t>(icloud_member->public_key().begin(),
                                 icloud_member->public_key().end())),
        std::move(member_keys));
    SetMockVaultConnectionOnRequestDelegate(
        std::move(registration_state_result));

    // Running the request should result in recovering automatically after the
    // "Trust this computer" screen.
    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    content::DOMMessageQueue message_queue(web_contents);
    content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
    delegate_observer()->WaitForUI();

    model_observer()->SetStepToObserve(
        AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
    model_observer()->WaitForStep();
    EXPECT_EQ(request_delegate()
                  ->enclave_controller_for_testing()
                  ->account_state_for_testing(),
              GPMEnclaveController::AccountState::kRecoverable);

    // User verification must not be skipped when recovering from an iCloud key.
    model_observer()->SetStepToObserve(
        AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
    dialog_model()->OnGPMTrustThisComputer();
    model_observer()->WaitForStep();
    dialog_model()->OnGPMPinEntered(u"123456");

    std::string script_result;
    ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
    EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

    delegate_observer()->WaitForDelegateDestruction();

    // Make sure no new recovery key was enrolled.
    base::test::TestFuture<
        std::vector<std::unique_ptr<trusted_vault::ICloudRecoveryKey>>>
        future;
    trusted_vault::ICloudRecoveryKey::Retrieve(
        future.GetCallback(), trusted_vault::SecurityDomainId::kPasskeys,
        kICloudKeychainRecoveryKeyAccessGroup);
    EXPECT_TRUE(future.Wait());
    ASSERT_EQ(future.Get().size(), 1u);
  }
}

class EnclavePasskeyUnlockICloudRecoveryTest
    : public EnclaveICloudRecoveryKeyTest {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      device::kPasskeyUnlockICloudRecovery};
};

IN_PROC_BROWSER_TEST_F(
    EnclavePasskeyUnlockICloudRecoveryTest,
    PasskeyUnlockManagerRecoversWithICloudKeychainOnStartup) {
  // Enroll the device with the enclave and set up a GPM PIN.
  base::test::TestFuture<bool> setup_future;
  enclave_manager().SetupWithPIN("123456", setup_future.GetCallback());
  ASSERT_TRUE(setup_future.Wait());
  ASSERT_TRUE(setup_future.Get());
  ASSERT_TRUE(enclave_manager().IsReady());

  // Create an iCloud recovery key in the fake keychain and enroll it with the
  // enclave and fake security domain service.
  base::test::TestFuture<std::unique_ptr<trusted_vault::ICloudRecoveryKey>>
      create_key_future;
  trusted_vault::ICloudRecoveryKey::Create(
      create_key_future.GetCallback(),
      trusted_vault::SecurityDomainId::kPasskeys,
      kICloudKeychainRecoveryKeyAccessGroup);
  ASSERT_TRUE(create_key_future.Wait());
  std::unique_ptr<trusted_vault::ICloudRecoveryKey> icloud_key =
      create_key_future.Take();
  ASSERT_TRUE(icloud_key);

  base::test::TestFuture<bool> add_key_future;
  enclave_manager().AddICloudRecoveryKey(std::move(icloud_key),
                                         add_key_future.GetCallback());
  ASSERT_TRUE(add_key_future.Wait());
  ASSERT_TRUE(add_key_future.Get());

  // Simulate a locked device by clearing local enclave registration and cached
  // keys, waiting for the state write to complete, and reloading the enclave so
  // that PasskeyUnlockManager observes the unready state while EnclaveManager
  // remains loaded.
  enclave_manager().ClearRegistrationForTesting();
  enclave_manager().ClearCachedKeysForTesting();
  base::test::TestFuture<void> write_future;
  enclave_manager().RunWhenStoppedForTesting(write_future.GetCallback());
  ASSERT_TRUE(write_future.Wait());
  enclave_manager().ResetForTesting();
  WaitForEnclaveLoaded();
  ASSERT_TRUE(enclave_manager().IsLoaded());
  ASSERT_FALSE(enclave_manager().IsReady());

  // Ensure sync is active and no recovery attempt has fired before a passkey
  // exists.
  ASSERT_TRUE(sync_harness_->AwaitSyncTransportActive());
  histogram_tester_.ExpectTotalCount(
      "WebAuthentication.Enclave.ActionOutcome.RecoverWithICloudKeychain", 0);

  // Add a GPM passkey so PasskeyUnlockManager sees locked passkeys and triggers
  // a single startup iCloud Keychain recovery attempt.
  AddTestPasskeyToModel();

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return enclave_manager().IsReady(); }));
  EXPECT_TRUE(enclave_manager().IsReady());
  EXPECT_FALSE(webauthn::PasskeyUnlockManagerFactory::GetForProfile(
                   browser()->GetProfile())
                   ->ShouldDisplayErrorUi());
  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.Enclave.ActionOutcome.RecoverWithICloudKeychain",
      EnclaveManager::ActionOutcome::kSuccess, 1);
}

#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_MAC)
#define MAYBE_MakeCredentialDeclineGPMThenAccept \
  DISABLED_MakeCredentialDeclineGPMThenAccept
#else
#define MAYBE_MakeCredentialDeclineGPMThenAccept \
  MakeCredentialDeclineGPMThenAccept
#endif
// TODO(crbug.com/345308672): Failing on various Mac bots.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MAYBE_MakeCredentialDeclineGPMThenAccept) {
  SetTrustedVaultEmpty();
  delegate_observer()->AddAdditionalTransport(
      device::FidoTransportProtocol::kInternal);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
  delegate_observer()->WaitForDelegateDestruction();

  // With the enclave configured, the next request should offer GPM as a
  // priority mechanism for an attachment=platform request. Decline it.
  content::ExecuteScriptAsync(web_contents, kMakeCredentialAttachmentPlatform);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kMechanismSelection);
  dialog_model()->StartOver();
  model_observer()->WaitForStep();
  dialog_model()->CancelAuthenticatorRequest();
  delegate_observer()->WaitForDelegateDestruction();
  EXPECT_EQ(
      browser()->GetProfile()->GetPrefs()->GetInteger(
          webauthn::pref_names::kEnclaveDeclinedGPMCredentialCreationCount),
      1);

  // Decline a second time.
  content::ExecuteScriptAsync(web_contents, kMakeCredentialAttachmentPlatform);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kMechanismSelection);
  dialog_model()->StartOver();
  model_observer()->WaitForStep();
  dialog_model()->CancelAuthenticatorRequest();
  delegate_observer()->WaitForDelegateDestruction();
  EXPECT_EQ(
      browser()->GetProfile()->GetPrefs()->GetInteger(
          webauthn::pref_names::kEnclaveDeclinedGPMCredentialCreationCount),
      2);

  // After backing out of GPM twice, the next attempt should default to
  // either mechanism selection or, on Mac, the custom platform authenticator
  // passkey creation dialog.
  content::ExecuteScriptAsync(web_contents, kMakeCredentialAttachmentPlatform);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kMechanismSelection);
  model_observer()->WaitForStep();

  // Now, select GPM from the list and complete the creation.
  dialog_model()->OnGPMCreationSelected();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kReady);
  dialog_model()->OnGPMCreationConfirmed();
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  delegate_observer()->WaitForDelegateDestruction();

  // The decline count should be reset.
  EXPECT_EQ(
      browser()->GetProfile()->GetPrefs()->GetInteger(
          webauthn::pref_names::kEnclaveDeclinedGPMCredentialCreationCount),
      0);

  // The next request should have GPM as the priority again.
  content::ExecuteScriptAsync(web_contents, kMakeCredentialAttachmentPlatform);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->CancelAuthenticatorRequest();
  delegate_observer()->WaitForDelegateDestruction();
}

class EnclaveAuthenticatorIncognitoBrowserTest
    : public EnclaveAuthenticatorBrowserTest,
      public testing::WithParamInterface<bool> {};

// Attempt a GetAssertion multiple times with GPM passkey bootstrapping
// offered, and decline each time. The default should change away from GPM after
// two times declined.
IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorIncognitoBrowserTest,
                       MultipleDeclinedBootstrappings) {
  content::WebContents* web_contents;
  if (GetParam()) {
    BrowserWindowInterface* otr_browser = OpenURLOffTheRecord(
        browser()->GetProfile(),
        https_server_.GetURL("www.example.com", "/title1.html"));
    web_contents = otr_browser->tab_strip_model()->GetActiveWebContents();
  } else {
    web_contents = browser()->tab_strip_model()->GetActiveWebContents();
  }
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  EnableUVKeySupport();
  delegate_observer()->SetUseSyncedDeviceCablePairing(/*use_pairing=*/true);

  SetTrustedVaultRecoverable(kSecretVersion, rfh);
  AddTestPasskeyToModel();

  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  // Enclave will be the priority mechanism. Select it.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();

  // Now cancel the request...
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kMechanismSelection);
  SetTrustedVaultRecoverable(kSecretVersion, rfh);
  dialog_model()->StartOver();
  model_observer()->WaitForStep();

  // ...and select it again from the mechanism list.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  EXPECT_TRUE(std::ranges::any_of(
      dialog_model()->mechanisms,
      [](const auto& m) { return IsMechanismEnclaveCredential(m); }));
  for (auto& mechanism : request_delegate_->dialog_model()->mechanisms) {
    if (IsMechanismEnclaveCredential(mechanism)) {
      mechanism.callback.Run();
      break;
    }
  }
  model_observer()->WaitForStep();

  // Cancel the request once more.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kMechanismSelection);
  dialog_model()->StartOver();
  model_observer()->WaitForStep();

  // Terminate the request and send a new one so newly-enumerated credentials
  // will be used.
  dialog_model()->CancelAuthenticatorRequest();
  delegate_observer()->WaitForDelegateDestruction();

  SetTrustedVaultRecoverable(kSecretVersion, rfh);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  // Passkeys from GPM should still be present, but they should not be the
  // default.
  model_observer_->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kMechanismSelection);
  model_observer_->WaitForStep();
  EXPECT_TRUE(std::ranges::any_of(
      dialog_model()->mechanisms,
      [](const auto& m) { return IsMechanismEnclaveCredential(m); }));

  // Finally, if the user manually chooses the enclave, it should be the default
  // again. Attempting to bootstrap should be enough.
  dialog_model()->OnGPMCreationSelected();
  EXPECT_EQ(
      dialog_model()->step(),
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  dialog_model()->OnGPMTrustThisComputer();

  // Terminate the request and send a new one. The enclave should once again be
  // the default.
  dialog_model()->CancelAuthenticatorRequest();
  delegate_observer()->WaitForDelegateDestruction();

  SetTrustedVaultRecoverable(kSecretVersion, rfh);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
}

INSTANTIATE_TEST_SUITE_P(Incognito,
                         EnclaveAuthenticatorIncognitoBrowserTest,
                         testing::Values(false, true));

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       ChangedPINDetectedWhenDoingUV) {
  // Set up an account with a GPM PIN and create a credential. Then create a
  // second `EnclaveManager` to change the PIN. Lastly, assert that credential
  // with the updated GPM PIN for UV. This tests that the updated PIN is used
  // for the UV.
  const std::string pin = "123456";
  const std::string newpin = "111111";

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(base::UTF8ToUTF16(pin));

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  EXPECT_EQ(security_domain_service_->num_physical_members(), 1u);
  EXPECT_EQ(security_domain_service_->num_pin_members(), 1u);

  const std::optional<std::vector<uint8_t>> security_domain_secret =
      FakeMagicArch::RecoverWithPIN(pin, *security_domain_service_,
                                    *recovery_key_store_);

  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();
  dialog_model()->OnGPMPinEntered(base::UTF8ToUTF16(pin));

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // Simulate adding a PIN from another device.
  AuthenticationFactorsResult registration_state_result;
  registration_state_result.state =
      AuthenticationFactorsResult::State::kRecoverable;
  registration_state_result.key_version = kSecretVersion;
  registration_state_result.gpm_pin_metadata = trusted_vault::GpmPinMetadata(
      "public key",
      trusted_vault::UsableRecoveryPinMetadata(
          MakeWrappedPINForTesting(*security_domain_secret, newpin),
          /*expiry=*/base::Time::Now() + base::Seconds(10000)));
  SetMockVaultConnectionOnRequestDelegate(std::move(registration_state_result));

  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();
  dialog_model()->OnGPMPinEntered(base::UTF8ToUTF16(newpin));

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

class NoSoftwareKeysFallbackEnclaveAuthenticatorBrowserTest
    : public EnclaveAuthenticatorBrowserTest {
 public:
  NoSoftwareKeysFallbackEnclaveAuthenticatorBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        device::kWebAuthnSoftwareKeysWhenTpmAbsent);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

#if BUILDFLAG(IS_LINUX)
// These tests are run on Linux because Linux has no platform authenticator
// that can effect whether IsUVPAA returns true or not.

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, IsUVPAA) {
  // With the enclave authenticator in place, IsUVPAA should return true.
  EXPECT_TRUE(IsUVPAA());
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, IsUVPAA_GoogleSite) {
  // With the enclave authenticator in place, IsUVPAA should return false for
  // google.com sites because we won't create a credential for an account in
  // that same account. But since we don't know the user.id value at IsUVPAA
  // time, the result has to be conservative.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("accounts.google.com", "/title1.html")));
  EXPECT_FALSE(IsUVPAA());
}

IN_PROC_BROWSER_TEST_F(NoSoftwareKeysFallbackEnclaveAuthenticatorBrowserTest,
                       IsUVPAA_NoUnexportableKeys) {
  // Without support for unexportable keys, IsUVPAA should return false because
  // the enclave cannot be used.
  fake_hw_provider_.reset();
  WebAuthnScopedNullUnexportableKeyProvider no_hw_key_support;
  EXPECT_FALSE(IsUVPAA());
}

#endif  // IS_LINUX

// Verify that GPM will do UV on a uv=preferred request if and only if
// biometrics are available.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       UserVerificationPolicy) {
  SetTrustedVaultRecoverable();
  AddTestPasskeyToModel();
  EnableUVKeySupport();

  // The first get() request is satisfied implicitly because recovery was done.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvPreferred);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  SetBiometricsEnabled(false);

  content::ExecuteScriptAsync(web_contents, kGetAssertionUvPreferred);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=false\"");

  // On Linux biometrics is not available so the test is done.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  SetBiometricsEnabled(true);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvPreferred);
  delegate_observer()->WaitForUI();
#if BUILDFLAG(IS_MAC)
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTouchID);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMTouchIDComplete(true);
#else
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();
#endif

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
#endif
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, Bug_354083161) {
  // Reproduces the crash from b/354083161

  // Do an assertion to set up the enclave.
  SetTrustedVaultRecoverable();
  AddTestPasskeyToModel();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  // Do an assertion to trigger the UI pattern that caused the crash.
  content::ExecuteScriptAsync(
      web_contents,
      base::ReplaceStringPlaceholders(
          kGetAssertionUvDiscouragedWithCredId,
          {base::Base64Encode(TestProtobufCredId())}, /*offsets=*/nullptr));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, NoSilentOperations) {
  // Check that the enclave doesn't allow silent operations.

  // Do an assertion to set up the enclave.
  SetTrustedVaultRecoverable();
  AddTestPasskeyToModel();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kRecoverable);
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  // Do an assertion with an allowlist and check that the assertion isn't
  // immediately run.
  content::ExecuteScriptAsync(
      web_contents,
      base::ReplaceStringPlaceholders(
          // Setting the transport hint to just `internal` means that there are
          // no other mechanisms and so the credential will be the priority
          // mechanism.
          kGetAssertionUvDiscouragedWithCredIdAndInternalTransport,
          {base::Base64Encode(TestProtobufCredId())}, /*offsets=*/nullptr));
  delegate_observer()->WaitForUI();

  // The UI must not be, e.g., kGPMConnecting as that indicates that the
  // operation is happening without any UI.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
}

// Allows a `BlockingUnexportableKeyProvider` to block inside a thread-pool
// thread so that the main test can synchronize with it on the UI thread.
class BlockingUnexportableKeyProviderRendezvous {
 public:
  void Block() {
    base::ScopedAllowBaseSyncPrimitivesForTesting locks_allowed;
    base::AutoLock locked(lock_);

    blocked_ = true;
    while (!ready_to_continue_) {
      condition_.Wait();
    }
  }

  bool IsBlocked() {
    base::AutoLock locked(lock_);
    return blocked_;
  }

  void Continue() {
    base::AutoLock locked(lock_);
    CHECK(!ready_to_continue_);

    ready_to_continue_ = true;
    condition_.Broadcast();
  }

 private:
  base::Lock lock_;
  base::ConditionVariable condition_{&lock_};
  bool blocked_ GUARDED_BY(lock_) = false;
  bool ready_to_continue_ GUARDED_BY(lock_) = false;
};

BlockingUnexportableKeyProviderRendezvous&
GetBlockingUnexportableKeyProviderRendezvous() {
  static base::NoDestructor<BlockingUnexportableKeyProviderRendezvous> instance;
  return *instance;
}

// An `UnexportableKeyProvider` that blocks inside `SelectAlgorithm` and waits
// for the UI thread to synchronize with it. It doesn't implement any other
// functions.
class BlockingUnexportableKeyProvider : public crypto::UnexportableKeyProvider {
 public:
  std::optional<crypto::sign::SignatureKind> SelectAlgorithm(
      base::span<const crypto::sign::SignatureKind> acceptable_algorithms)
      override {
    CHECK(!acceptable_algorithms.empty());

    // This function runs in a thread-pool thread.
    GetBlockingUnexportableKeyProviderRendezvous().Block();
    return acceptable_algorithms[0];
  }

  std::unique_ptr<crypto::UnexportableSigningKey> GenerateSigningKeySlowly(
      base::span<const crypto::sign::SignatureKind> acceptable_algorithms)
      override {
    NOTREACHED();
  }

  std::unique_ptr<crypto::UnexportableSigningKey> FromWrappedSigningKeySlowly(
      base::span<const uint8_t> wrapped_key) override {
    NOTREACHED();
  }

  crypto::StatefulUnexportableKeyProvider* AsStatefulUnexportableKeyProvider()
      override {
    NOTREACHED();
  }
};

std::unique_ptr<crypto::UnexportableKeyProvider>
BlockingUnexportableKeyProviderFactory() {
  return std::make_unique<BlockingUnexportableKeyProvider>();
}

IN_PROC_BROWSER_TEST_F(NoSoftwareKeysFallbackEnclaveAuthenticatorBrowserTest,
                       CancelRacesTPMCheck) {
  // https://crbug.com/352532554

  // Set the UnexportableKeyProvider to one that will block inside
  // `SelectAlgorithm` so that we can simulate a slow TPM check.
  fake_hw_provider_.reset();
  SetWebAuthnUnexportableKeyProviderForTesting(
      BlockingUnexportableKeyProviderFactory);

  // Start a WebAuthn request. It'll block when checking the TPM.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  EXPECT_TRUE(content::ExecJs(web_contents, kAbortableGetAssertion));

  // Wait until the request is blocked on checking the TPM.
  auto run_loop = std::make_unique<base::RunLoop>();
  while (!GetBlockingUnexportableKeyProviderRendezvous().IsBlocked()) {
    run_loop->RunUntilIdle();
  }

  // Cancel the outstanding request.
  EXPECT_TRUE(content::ExecJs(web_contents, kAbort));

  // Let the TPM check complete.
  GetBlockingUnexportableKeyProviderRendezvous().Continue();
  run_loop->RunUntilIdle();

  // This test is successful if it doesn't crash. It reliably crashed prior to
  // the fix for https://crbug.com/352532554.
}

// Regression test for crbug.com/399937685.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, SelectDeletedPasskey) {
  SetTrustedVaultRecoverable();
  AddTestPasskeyToModel();

  // Set up a conditional UI request.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kGetAssertionConditionalUI);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kPasskeyAutofill);
  model_observer()->WaitForStep();

  // Delete the credential during the request. Websites could do this through
  // the signal API, and users through the password manager.
  passkey_model().DeleteAllPasskeys();

  // Go through all the steps to get the enclave set up.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  dialog_model()->OnAccountPreselectedIndex(0);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMError);
  dialog_model()->OnGPMPinEntered(u"123456");
  model_observer()->WaitForStep();
}

#if BUILDFLAG(IS_WIN)
// UV key creation deferral only happens on Windows.
// See https://crbug.com/416664004.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       SimultaneousRequestsWithDeferredUVKey) {
  EnableUVKeySupport(true);
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_EQ(request_delegate()
                ->enclave_controller_for_testing()
                ->account_state_for_testing(),
            GPMEnclaveController::AccountState::kEmpty);
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // The EnclaveManager should be in a state where UV key creation is pending.
  ASSERT_TRUE(enclave_manager()
                  .local_state_for_testing()
                  .mutable_users()
                  ->begin()
                  ->second.deferred_uv_key_creation());

  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();

  // Wrap the enclave request invocation callback so that it can be delayed.
  base::test::TestFuture<std::unique_ptr<device::enclave::CredentialRequest>>
      enclave_request_future;
  auto original_enclave_request_callback =
      request_delegate()
          ->enclave_controller_for_testing()
          ->enclave_request_callback_for_testing();
  request_delegate()
      ->enclave_controller_for_testing()
      ->enclave_request_callback_for_testing() = base::BindRepeating(
      [](base::RepeatingCallback<void(
             std::unique_ptr<device::enclave::CredentialRequest>)>
             future_callback,
         std::unique_ptr<device::enclave::CredentialRequest> request) {
        future_callback.Run(std::move(request));
      },
      enclave_request_future.GetRepeatingCallback());

  dialog_model()->OnUserConfirmedPriorityMechanism();

  EXPECT_TRUE(enclave_request_future.Wait());

  // A second WebContents attempts a transaction while the first is pending.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), https_server_.GetURL("www.example.com", "/title1.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WebContents* second_web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  content::DOMMessageQueue second_message_queue(second_web_contents);
  content::ExecuteScriptAsync(second_web_contents, kGetAssertionUvRequired);

  // NB: We no longer have access to the original request_delegate() or
  // dialog_model().
  delegate_observer()->WaitForUI();
  model_observer_->WaitForStart();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  // Resume the first request.
  original_enclave_request_callback.Run(enclave_request_future.Take());

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  ASSERT_TRUE(second_message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}

// Verifies that GPM passkey creation and assertion work when the native
// Windows WebAuthn API (`webauthn.dll`) is available, even though
// `FidoRequestHandlerBase::InitDiscoveries()` clears `kInternal` from
// `available_transports`.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MakeCredentialAndGetAssertionWithWinWebAuthnApi) {
  fake_webauthn_dll_->set_available(true);
  fake_webauthn_dll_->set_is_uvpaa(true);
  fake_webauthn_dll_->set_supports_silent_discovery(true);
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  EXPECT_TRUE(std::ranges::any_of(
      dialog_model()->mechanisms,
      [](const AuthenticatorRequestDialogModel::Mechanism& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::WindowsAPI>(m.type);
      }));
  dialog_model()->OnGPMCreationConfirmed();
  ASSERT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  content::ExecuteScriptAsync(web_contents, kGetAssertionUvRequired);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  EXPECT_TRUE(std::ranges::any_of(
      dialog_model()->mechanisms,
      [](const AuthenticatorRequestDialogModel::Mechanism& m) {
        return std::holds_alternative<
            AuthenticatorRequestDialogModel::Mechanism::WindowsAPI>(m.type);
      }));

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMEnterPin);
  dialog_model()->OnUserConfirmedPriorityMechanism();
  model_observer()->WaitForStep();
  dialog_model()->OnGPMPinEntered(u"123456");

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");
}
#endif  // BUILDFLAG(IS_WIN)

class EnclaveAuthenticatorConditionalCreateBrowserTest
    : public EnclaveAuthenticatorBrowserTest,
      public testing::WithParamInterface<bool> {
 protected:
  EnclaveAuthenticatorConditionalCreateBrowserTest() {
    sync_feature_enabled_ = GetParam();
  }

  void SetUpInProcessBrowserTestFixture() override {
    EnclaveAuthenticatorBrowserTest::SetUpInProcessBrowserTestFixture();
    affiliation_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  if (context->IsOffTheRecord()) {
                    return;
                  }
                  AffiliationServiceFactory::GetInstance()->SetTestingFactory(
                      context,
                      base::BindRepeating([](content::BrowserContext*)
                                              -> std::unique_ptr<KeyedService> {
                        return std::make_unique<
                            affiliations::FakeAffiliationService>();
                      }));
                }));
  }

  affiliations::FakeAffiliationService* fake_affiliation_service() {
    return static_cast<affiliations::FakeAffiliationService*>(
        AffiliationServiceFactory::GetForProfile(browser()->GetProfile()));
  }

  affiliations::Facet MakeFacetForHost(std::string_view host) const {
    return affiliations::Facet(
        affiliations::FacetURI::FromPotentiallyInvalidSpec(
            https_server_.GetURL(host, "/").spec()));
  }

  bool use_account_password_store() { return !sync_feature_enabled_; }

  password_manager::PasswordStoreInterface* password_store() {
    return use_account_password_store()
               ? AccountPasswordStoreFactory::GetForProfile(
                     browser()->GetProfile(),
                     ServiceAccessType::IMPLICIT_ACCESS)
                     .get()
               : ProfilePasswordStoreFactory::GetForProfile(
                     browser()->GetProfile(),
                     ServiceAccessType::IMPLICIT_ACCESS)
                     .get();
  }

  // Creates a credential to ensure the enclave authenticator is in a usable
  // state prior to making a conditional create request.
  void BootstrapEnclave() {
    SetTrustedVaultEmpty();

    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    content::DOMMessageQueue message_queue(web_contents);
    content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
    delegate_observer()->WaitForUI();

    model_observer()->SetStepToObserve(
        AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
    model_observer()->WaitForStep();
    EXPECT_EQ(request_delegate()
                  ->enclave_controller_for_testing()
                  ->account_state_for_testing(),
              GPMEnclaveController::AccountState::kEmpty);
    dialog_model()->OnGPMCreationConfirmed();
    EXPECT_EQ(dialog_model()->step(),
              AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
    dialog_model()->OnGPMPinEntered(u"123456");

    std::string script_result;
    ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
    EXPECT_EQ(script_result, "\"webauthn: uv=true\"");
  }

  void InjectPassword(base::Time last_used,
                      std::string_view host = "example.com") {
    password_manager::PasswordForm saved_form;
    saved_form.signon_realm = https_server_.GetURL(host, "/").spec();
    saved_form.url =
        https_server_.GetURL(host, "/password/prefilled_username.html");
    saved_form.username_value = base::UTF8ToUTF16(std::string(kSyncEmail));
    saved_form.password_value = password_manager::PasswordString(u"hunter1");
    saved_form.date_last_used = last_used;
    password_store()->AddLogin(password_manager::FromPasswordForm(saved_form));
  }

  sync_pb::WebauthnCredentialSpecifics InjectPasskey() {
    sync_pb::WebauthnCredentialSpecifics passkey;
    CHECK(passkey.ParseFromArray(kTestProtobuf, sizeof(kTestProtobuf)));
    // Sync ID and credential ID must be 16 bytes long.
    passkey.set_sync_id(base::RandBytesAsString(16));
    passkey.set_credential_id(base::RandBytesAsString(16));
    passkey.set_user_id(base::RandBytesAsString(16));
    passkey.set_user_name(kSyncEmail);
    passkey.set_user_display_name(kSyncEmail);
    passkey_model().AddNewPasskeyForTesting(passkey);
    return passkey;
  }

 private:
  base::CallbackListSubscription affiliation_services_subscription_;
};

INSTANTIATE_TEST_SUITE_P(WithSyncFeatureEnabled,
                         EnclaveAuthenticatorConditionalCreateBrowserTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreate) {
  // Set up the enclave and inject a password with a recent last use timestamp.
  // A conditional create request for the same username should succeed.
  BootstrapEnclave();
  InjectPassword(base::Time::Now());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("www.example.com", "/title1.html")));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialConditionalCreate);
  delegate_observer()->WaitForUI();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  std::optional<std::vector<uint8_t>> cred_id =
      ParseCredentialId(script_result);
  EXPECT_TRUE(cred_id);

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/webauthn::metrics::PasskeyUpgradeResult::kSuccess,
      /*expected_bucket_count=*/1);

  // The request should not have instantiated non-enclave discoveries.
  ASSERT_TRUE(
      delegate_observer()->on_transport_availability_enumerated_called());
  EXPECT_TRUE(delegate_observer()->transports_observed()->empty());
}

IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreateWithCmtg) {
  BootstrapEnclave();
  InjectPassword(base::Time::Now());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("www.example.com", "/title1.html")));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(
      content::ExecJs(web_contents, kMakeCredentialConditionalCreateWithCmtg));
  delegate_observer()->WaitForUI();

  std::string script_result =
      content::EvalJs(web_contents, "window.cmtgPromise").ExtractString();
  EXPECT_TRUE(base::StartsWith(script_result, "cmtg OK:"));

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/webauthn::metrics::PasskeyUpgradeResult::kSuccess,
      /*expected_bucket_count=*/1);
  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.CmtgDeviceKeys.Result",
      webauthn::CmtgDeviceKeysResult::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreate_EnclaveNotLoaded) {
  // Set up the enclave and then reset it to force it to be loaded from disk at
  // the beginning of the subsequent conditional create request.
  BootstrapEnclave();
  enclave_manager().ResetForTesting();
  InjectPassword(base::Time::Now());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("www.example.com", "/title1.html")));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialConditionalCreate);
  delegate_observer()->WaitForUI();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  std::optional<std::vector<uint8_t>> cred_id =
      ParseCredentialId(script_result);
  EXPECT_TRUE(cred_id);

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/webauthn::metrics::PasskeyUpgradeResult::kSuccess,
      /*expected_bucket_count=*/1);

  // The request should not have instantiated non-enclave discoveries.
  ASSERT_TRUE(
      delegate_observer()->on_transport_availability_enumerated_called());
  EXPECT_TRUE(delegate_observer()->transports_observed()->empty());
}

IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreate_FailsWithSettingDisabled) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kAutomaticPasskeyUpgrades, false);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("www.example.com", "/title1.html")));

  BootstrapEnclave();
  InjectPassword(base::Time::Now());

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialConditionalCreate);
  delegate_observer()->WaitForUI();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/webauthn::metrics::PasskeyUpgradeResult::kOptOut,
      /*expected_bucket_count=*/1);
}

// Regression test for crbug.com/414750307.
IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreate_FailsWithGPMDisabledByPolicy) {
  // Disabling GPM via policy should cause upgrade requests to fail.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableService, false);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("www.example.com", "/title1.html")));

  InjectPassword(base::Time::Now());

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialConditionalCreate);
  delegate_observer()->WaitForUI();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/webauthn::metrics::PasskeyUpgradeResult::kGpmDisabled,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreate_FailsWithoutBootstrappedEnclave) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("www.example.com", "/title1.html")));

  InjectPassword(base::Time::Now());

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialConditionalCreate);
  delegate_observer()->WaitForUI();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/
      webauthn::metrics::PasskeyUpgradeResult::kEnclaveNotInitialized,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreate_FailsWithoutMatchingPassword) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("www.example.com", "/title1.html")));

  BootstrapEnclave();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialConditionalCreate);
  delegate_observer()->WaitForUI();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/webauthn::metrics::PasskeyUpgradeResult::kNoMatchingPassword,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreate_ExcludeListMatch) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("www.example.com", "/title1.html")));

  BootstrapEnclave();
  sync_pb::WebauthnCredentialSpecifics passkey = InjectPasskey();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  std::string script = base::ReplaceStringPlaceholders(
      kMakeCredentialConditionalCreateWithExcludeList,
      {base::Base64Encode(passkey.credential_id())},
      /*offsets=*/nullptr);
  content::ExecuteScriptAsync(web_contents, script);
  delegate_observer()->WaitForUI();

  // It shouldn't be possible to test the matches on an exclude list without
  // also having an upgrade eligible password for the request. I.e., without an
  // upgrade-eligible password, this create() request results in the generic
  // NotAllowedError, rather than the exclude-list specific InvalidStateError.
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/webauthn::metrics::PasskeyUpgradeResult::kNoMatchingPassword,
      /*expected_bucket_count=*/1);

  // With an upgrade eligible password, we signal the exclude list match with an
  // InvalidStateError.
  InjectPassword(base::Time::Now());
  content::ExecuteScriptAsync(web_contents, script);
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("InvalidStateError"));

  // PasskeyUpgradeRequestController does not directly observe the authenticator
  // request result, such as the authenticator error that indicates the exclude
  // list match. Hence, no additional histogram value should have been emitted
  // for the second request.
  histogram_tester_.ExpectTotalCount(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result", 1);
}

IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreateSecurityDomainReset) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("www.example.com", "/title1.html")));

  BootstrapEnclave();
  security_domain_service_->ResetSecurityDomain();
  InjectPassword(base::Time::Now());

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialConditionalCreate);
  delegate_observer()->WaitForUI();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/
      webauthn::metrics::PasskeyUpgradeResult::kSecurityDomainStateStale,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreate_Incognito) {
  BootstrapEnclave();
  InjectPassword(base::Time::Now());

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      incognito_browser,
      https_server_.GetURL("www.example.com", "/title1.html")));

  content::WebContents* web_contents =
      incognito_browser->GetTabStripModel()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialConditionalCreate);
  delegate_observer()->WaitForUI();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/webauthn::metrics::PasskeyUpgradeResult::kOffTheRecord,
      /*expected_bucket_count=*/1);
}

// Upgrading from a grouped password should fail with NotAllowedError.
IN_PROC_BROWSER_TEST_P(EnclaveAuthenticatorConditionalCreateBrowserTest,
                       ConditionalCreate_FailsWithGroupedCredential) {
  BootstrapEnclave();
  affiliations::GroupedFacets grouped_facets;
  grouped_facets.facets = {MakeFacetForHost("www.example.com"),
                           MakeFacetForHost("grouped.example.org")};
  fake_affiliation_service()->AddGroupedFacets(grouped_facets);
  InjectPassword(base::Time::Now(), "grouped.example.org");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_server_.GetURL("www.example.com", "/title1.html")));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsyncWithoutUserGesture(
      web_contents, kMakeCredentialConditionalCreate);
  delegate_observer()->WaitForUI();

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));

  sync_pb::WebauthnCredentialSpecifics passkey = InjectPasskey();
  std::string exclude_script = base::ReplaceStringPlaceholders(
      kMakeCredentialConditionalCreateWithExcludeList,
      {base::Base64Encode(passkey.credential_id())},
      /*offsets=*/nullptr);
  content::ExecuteScriptAsyncWithoutUserGesture(web_contents, exclude_script);
  delegate_observer()->WaitForUI();

  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));

  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result",
      /*sample=*/webauthn::metrics::PasskeyUpgradeResult::kNoMatchingPassword,
      /*expected_bucket_count=*/2);
}

using EnclaveAuthenticatorImmediateMediationBrowserTest =
    EnclaveAuthenticatorBrowserTest;

#if BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(
    EnclaveAuthenticatorImmediateMediationBrowserTest,
    GivenOnlyOneGpmPasskeyWithBiometricsEnabled_WhenImmediateRequestWithUv_TouchIdShown) {
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);

  // GPM setup with one passkey
  SetTrustedVaultRecoverable();
  AddTestPasskeyToModel();
  EnableUVKeySupport();
  SetBiometricsEnabled(true);

  // The first get() request is satisfied implicitly because recovery was done.
  content::ExecuteScriptAsync(web_contents, kGetAssertionUvPreferred);
  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerAssertion);
  model_observer()->WaitForStep();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();
  SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: uv=true\"");

  // Setup page for immediate request:
  ASSERT_TRUE(content::ExecJs(web_contents,
                              kGetAssertionViaButtonClickImmediateUvPreferred));

  // Simulate button click to trigger the navigator.credentials.get() call
  content::ExecuteScriptAsync(web_contents,
                              "document.getElementById('testButton').click();");

  // Wait for TAI to be processed. This ensures SetUIPresentation has been
  // called with kModalImmediate.
  delegate_observer()->WaitForPreTransportAvailabilityEnumerated();
  // Wait for the UI to be shown. For kModalImmediate, this means a specific
  // sheet (like bootstrapping or Touch ID) is shown.
  delegate_observer()->WaitForUI();

  // Simulate successful recovery/enrollment by storing keys.
  // This should lead to OnEnclaveAccountSetUpComplete, which then picks
  // kUVKeyWithChromeUI and sets step to kGPMTouchID.
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTouchID);
  model_observer()->WaitForStep();

  // At this point, step should be kGPMTouchID
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMTouchID);
  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.GetAssertion.Immediate.EnclaveReady",
      /*sample=*/true,
      /*expected_bucket_count=*/1);
}

#endif  // BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorImmediateMediationBrowserTest,
                       ImmediateRequest_EnclaveNotReady_NoPasskeys) {
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);

  // GPM setup with one passkey
  AddTestPasskeyToModel();

  // 2. Setup page for immediate request and click button.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              kGetAssertionViaButtonClickImmediateUvPreferred));
  content::ExecuteScriptAsync(web_contents,
                              "document.getElementById('testButton').click();");

  // 3. Wait for the request to complete.
  // It's expected to fail as no credentials should be found.
  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_THAT(script_result, testing::HasSubstr("NotAllowedError"));
  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.GetAssertion.Immediate.EnclaveReady",
      /*sample=*/false,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       MakeCredential_LargeBlobSupported) {
  // New empty vault.
  SetTrustedVaultEmpty();

  content::WebContents* const web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  // Start JS create() call.
  content::DOMMessageQueue queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialLargeBlob);

  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  // Collect the JS result and verify the extension bit.
  std::string script_result;
  ASSERT_TRUE(queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"largeblob true\"");
}

IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       GetAssertion_LargeBlobWriteThenRead) {
  // New empty vault.
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialLargeBlob);

  delegate_observer()->WaitForUI();
  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();
  dialog_model()->OnGPMCreationConfirmed();
  EXPECT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"largeblob true\"");

  const auto passkeys = passkey_model().GetPasskeys(
      webauthn::PasskeyModel::AnyRp(),
      webauthn::PasskeyModel::ShadowedCredentials::kInclude);
  ASSERT_EQ(passkeys.size(), 1u);
  const std::string cred_id_b64 =
      base::Base64Encode(passkeys[0].credential_id());

  auto run_get_and_confirm = [&](const std::string& js) {
    content::DOMMessageQueue q(web_contents);
    content::ExecuteScriptAsync(web_contents, js);

    // Wait for Chrome UI.
    delegate_observer()->WaitForUI();

    model_observer()->SetStepToObserve(
        AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
    model_observer()->WaitForStep();
    dialog_model()->OnUserConfirmedPriorityMechanism();

    // Collect the JS result.
    std::string r;
    CHECK(q.WaitForMessage(&r));
    return r;
  };

  // Write the blob.
  std::string write_js = base::ReplaceStringPlaceholders(
      kGetAssertionWriteLargeBlob, {cred_id_b64}, nullptr);
  EXPECT_EQ(run_get_and_confirm(write_js), "\"write ok\"");
  histogram_tester_.ExpectBucketCount(
      "WebAuthentication.GPM.GetAssertion.LargeBlobSucceeded.Write",
      /*sample=*/true, /*expected_count=*/1);

  // Read it back and verify contents.
  std::string read_js = base::ReplaceStringPlaceholders(
      kGetAssertionReadLargeBlob, {cred_id_b64}, nullptr);
  EXPECT_EQ(run_get_and_confirm(read_js), "\"read hello world\"");
  histogram_tester_.ExpectBucketCount(
      "WebAuthentication.GPM.GetAssertion.LargeBlobSucceeded.Read",
      /*sample=*/true, /*expected_count=*/1);

  // Ensure the large blob is redacted from logs.
  EXPECT_THAT(GetDeviceLog(),
              testing::HasSubstr("\"largeBlob\": \"[redacted]\""));
}

// Regression test for crbug.com/505059790.
// Simulate MagicArch returning keys for the wrong user. This used to crash, now
// it should result in a GPM error.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       RecoverSecurityDomainGaiaMismatchedFailure) {
  SetTrustedVaultRecoverable();
  EnableUVKeySupport();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);

  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvRequired);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMTrustThisComputerCreation);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
  dialog_model()->OnGPMTrustThisComputer();
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMError);
  auto store_keys_lock = enclave_manager().GetStoreKeysLock();
  enclave_manager().StoreKeys(
      GaiaId("mismatched_gaia_id"),
      {trusted_vault::TrustedVaultKeyAndVersion(
          base::ToVector(kSecurityDomainSecret), kSecretVersion)},
      std::nullopt);
  model_observer()->WaitForStep();
}

// Tests creating a credential with a CMTG key, then asserting it.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, CmtgKeyRoundTrip) {
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::ExecJs(web_contents, kMakeCredentialWithCmtg));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");
  std::string make_script_result =
      content::EvalJs(web_contents, "window.cmtgPromise").ExtractString();
  EXPECT_TRUE(base::StartsWith(make_script_result, "cmtg OK:"))
      << "Got: " << make_script_result;

  ASSERT_TRUE(content::ExecJs(web_contents, kGetAssertionWithCmtg));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  std::string get_script_result =
      content::EvalJs(web_contents, "window.cmtgPromise").ExtractString();
  EXPECT_TRUE(base::StartsWith(get_script_result, "cmtg OK:"))
      << "Got: " << get_script_result;
  EXPECT_EQ(make_script_result, get_script_result);

  histogram_tester_.ExpectTotalCount("WebAuthentication.Cmtg.BlockedDelay", 0);
  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.CmtgDeviceKeys.Result",
      webauthn::CmtgDeviceKeysResult::kSuccess, 2);

  // Ensure the CMTG device keys are redacted from logs.
  const std::string device_log = GetDeviceLog();
  EXPECT_THAT(device_log,
              testing::HasSubstr("\"cmtg_device_key\": \"[redacted]\""));
  EXPECT_THAT(device_log,
              testing::HasSubstr("\"cmtg_device_keys\": \"[redacted]\""));
}

// Tests creating a credential without a CMTG key, then asserting it with
// a CMTG key to verify that the enclave creates one on demand. We run one final
// assertion to verify that the second assertion uses the same key from the
// first.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       CmtgKeyAssertionCreatesKey) {
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  ASSERT_TRUE(content::ExecJs(web_contents, kGetAssertionWithCmtg));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  std::string get_script_result_1 =
      content::EvalJs(web_contents, "window.cmtgPromise").ExtractString();
  EXPECT_TRUE(base::StartsWith(get_script_result_1, "cmtg OK:"))
      << "Got: " << get_script_result_1;

  ASSERT_TRUE(content::ExecJs(web_contents, kGetAssertionWithCmtg));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  std::string get_script_result_2 =
      content::EvalJs(web_contents, "window.cmtgPromise").ExtractString();
  EXPECT_TRUE(base::StartsWith(get_script_result_2, "cmtg OK:"))
      << "Got: " << get_script_result_2;

  EXPECT_EQ(get_script_result_1, get_script_result_2);
  // Only the two assertions fetch CMTG keys.
  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.CmtgDeviceKeys.Result",
      webauthn::CmtgDeviceKeysResult::kSuccess, 2);
}

// Tests that when the CMTG key fetch times out, the flow proceeds and returns
// no CMTG key.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, CmtgKeyTimeout) {
  cmtg_device_key_provider_fake().SetHoldCallback(true);
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::ExecJs(web_contents, kMakeCredentialWithCmtg));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  // Fast forward only after the transaction is actively waiting for keys.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return request_delegate()
        ->enclave_controller_for_testing()
        ->is_waiting_for_cmtg_keys_for_testing();
  }));
  timer_task_runner_->FastForwardBy(
      GPMEnclaveController::kFetchDeviceKeysTimeout);

  EXPECT_EQ(content::EvalJs(web_contents, "window.cmtgPromise").ExtractString(),
            "cmtg NONE");

  histogram_tester_.ExpectTotalCount("WebAuthentication.Cmtg.BlockedDelay", 1);
  // The request was abandoned before the provider received a response.
  histogram_tester_.ExpectTotalCount("WebAuthentication.CmtgDeviceKeys.Result",
                                     0);
}

// Tests that when the CMTG key fetch for an assertion returns an empty list of
// keys, the flow proceeds instantly and returns no CMTG key.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, CmtgKeyEmptyKeys) {
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::DOMMessageQueue message_queue(web_contents);
  content::ExecuteScriptAsync(web_contents, kMakeCredentialUvDiscouraged);
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string script_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&script_result));
  EXPECT_EQ(script_result, "\"webauthn: OK\"");

  cmtg_device_key_provider_fake().SetNextKeys({});
  ASSERT_TRUE(content::ExecJs(web_contents, kGetAssertionWithCmtg));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  EXPECT_EQ(content::EvalJs(web_contents, "window.cmtgPromise").ExtractString(),
            "cmtg NONE");
  // Only the assertion fetches CMTG keys, and an empty list is not an error.
  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.CmtgDeviceKeys.Result",
      webauthn::CmtgDeviceKeysResult::kSuccess, 1);
}

// Tests that when the CMTG key fetch returns a provider error, the flow
// proceeds instantly and returns no CMTG key.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest, CmtgKeyError) {
  cmtg_device_key_provider_fake().SetNextError(
      webauthn::CmtgDeviceKeyProvider::Error::kNetworkError);
  SetTrustedVaultEmpty();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::ExecJs(web_contents, kMakeCredentialWithCmtg));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  EXPECT_EQ(content::EvalJs(web_contents, "window.cmtgPromise").ExtractString(),
            "cmtg NONE");
  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.CmtgDeviceKeys.Result",
      webauthn::CmtgDeviceKeysResult::kNetworkError, 1);
}

// Tests creating a credential on one device, then asserting it from a second
// device in a different trust group, which returns a different CMTG key. After
// merging both trust groups, asserting from the second device returns the CMTG
// key the credential was created with.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorBrowserTest,
                       CmtgKeyMultipleKeysSelection) {
  // Make credential on the first device.
  SetTrustedVaultEmpty();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::ExecJs(web_contents, kMakeCredentialWithCmtg));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
  model_observer()->WaitForStep();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
  dialog_model()->OnGPMCreationConfirmed();
  model_observer()->WaitForStep();

  dialog_model()->OnGPMPinEntered(u"123456");

  std::string make_script_result =
      content::EvalJs(web_contents, "window.cmtgPromise").ExtractString();
  EXPECT_TRUE(base::StartsWith(make_script_result, "cmtg OK:"))
      << "Got: " << make_script_result;

  // Get from a second device in its own trust group.
  webauthn::FakeCmtgDeviceKeyProvider& fake = cmtg_device_key_provider_fake();
  const size_t second_device = fake.AddDevice();
  fake.SetCurrentDevice(second_device);
  ASSERT_TRUE(content::ExecJs(web_contents, kGetAssertionWithCmtg));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  std::string get_script_result_other =
      content::EvalJs(web_contents, "window.cmtgPromise").ExtractString();
  EXPECT_TRUE(base::StartsWith(get_script_result_other, "cmtg OK:"))
      << "Got: " << get_script_result_other;
  EXPECT_NE(get_script_result_other, make_script_result);

  // Get from the second device after merging both trust groups.
  fake.MergeTrustGroups(webauthn::FakeCmtgDeviceKeyProvider::kInitialDevice,
                        second_device);
  ASSERT_TRUE(content::ExecJs(web_contents, kGetAssertionWithCmtg));
  delegate_observer()->WaitForUI();

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
  model_observer()->WaitForStep();
  dialog_model()->OnUserConfirmedPriorityMechanism();

  std::string get_script_result_both =
      content::EvalJs(web_contents, "window.cmtgPromise").ExtractString();
  EXPECT_TRUE(base::StartsWith(get_script_result_both, "cmtg OK:"))
      << "Got: " << get_script_result_both;
  EXPECT_EQ(get_script_result_both, make_script_result);
  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.CmtgDeviceKeys.Result",
      webauthn::CmtgDeviceKeysResult::kSuccess, 3);
}

class EnclaveAuthenticatorP384BrowserTestBase
    : public EnclaveAuthenticatorBrowserTest {
 protected:
  // Decode the base64 SPKI in `result["spkiB64"]`.
  static std::optional<crypto::keypair::PublicKey> ParseResultPublicKey(
      const base::DictValue& result) {
    std::optional<std::string_view> spki_b64 = result.FindStr("spkiB64");
    if (!spki_b64) {
      return std::nullopt;
    }
    std::optional<std::vector<uint8_t>> spki = base::Base64Decode(*spki_b64);
    if (!spki) {
      return std::nullopt;
    }
    return crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(*spki);
  }

  // Verify the WebAuthn assertion signature in `assertion_dict`.
  static bool VerifyAssertionSignature(
      const base::DictValue& assertion_dict,
      const crypto::keypair::PublicKey& public_key,
      crypto::sign::SignatureKind signature_kind) {
    std::optional<std::string_view> auth_data_b64 =
        assertion_dict.FindStr("authenticatorDataB64");
    std::optional<std::string_view> client_data_b64 =
        assertion_dict.FindStr("clientDataJsonB64");
    std::optional<std::string_view> signature_b64 =
        assertion_dict.FindStr("signatureB64");
    if (!auth_data_b64 || !client_data_b64 || !signature_b64) {
      return false;
    }
    std::optional<std::vector<uint8_t>> auth_data =
        base::Base64Decode(*auth_data_b64);
    std::optional<std::vector<uint8_t>> client_data =
        base::Base64Decode(*client_data_b64);
    std::optional<std::vector<uint8_t>> signature =
        base::Base64Decode(*signature_b64);
    if (!auth_data || !client_data || !signature) {
      return false;
    }
    std::vector<uint8_t> signed_data = std::move(*auth_data);
    base::Extend(signed_data, crypto::hash::Sha256(*client_data));
    return crypto::sign::Verify(signature_kind, public_key, signed_data,
                                *signature);
  }

  // Start MakeCredential with `pub_key_cred_params` and confirm GPM creation.
  void CreateGpmPasskey(std::string_view pub_key_cred_params,
                        std::string_view user_id = "0",
                        std::string_view extensions = "{}") {
    ASSERT_TRUE(
        content::ExecJs(active_web_contents(),
                        base::ReplaceStringPlaceholders(
                            kMakeCredentialWithParamsReturnKeyInfo,
                            {std::string(pub_key_cred_params),
                             std::string(user_id), std::string(extensions)},
                            /*offsets=*/nullptr)));
    delegate_observer()->WaitForUI();
    model_observer()->SetStepToObserve(
        AuthenticatorRequestDialogModel::Step::kGPMCreatePasskey);
    model_observer()->WaitForStep();
    dialog_model()->OnGPMCreationConfirmed();
  }

  // Create a GPM passkey and resolve `window.webauthnPromise`.
  base::DictValue CreateGpmPasskeyAndEvalResult(
      std::string_view pub_key_cred_params,
      std::string_view user_id = "0",
      bool enter_pin = true,
      std::string_view extensions = "{}") {
    CreateGpmPasskey(pub_key_cred_params, user_id, extensions);
    if (enter_pin) {
      EXPECT_EQ(dialog_model()->step(),
                AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
      dialog_model()->OnGPMPinEntered(u"123456");
    }
    return EvalWebAuthnResult();
  }

  // Resolve `window.webauthnPromise` as a dictionary.
  base::DictValue EvalWebAuthnResult() {
    content::EvalJsResult eval =
        content::EvalJs(active_web_contents(), "window.webauthnPromise");
    EXPECT_TRUE(eval.is_dict());
    return eval.is_dict() ? eval.ExtractDict().Clone() : base::DictValue();
  }

  // Run GetAssertion with GPM, optionally recovering the security domain and
  // creating a PIN, and resolve `window.webauthnPromise`.
  base::DictValue GetGpmAssertionAndEvalResult(
      bool recover_security_domain = false,
      std::string_view extensions = "{}") {
    EXPECT_TRUE(content::ExecJs(
        active_web_contents(),
        base::ReplaceStringPlaceholders(kGetAssertionReturnSignature,
                                        {std::string(extensions)},
                                        /*offsets=*/nullptr)));
    delegate_observer()->WaitForUI();
    model_observer()->SetStepToObserve(
        AuthenticatorRequestDialogModel::Step::kSelectPriorityMechanism);
    model_observer()->WaitForStep();
    if (recover_security_domain) {
      model_observer()->SetStepToObserve(AuthenticatorRequestDialogModel::Step::
                                             kGPMTrustThisComputerAssertion);
      dialog_model()->OnUserConfirmedPriorityMechanism();
      model_observer()->WaitForStep();
      model_observer()->SetStepToObserve(
          AuthenticatorRequestDialogModel::Step::kGPMRecoverSecurityDomain);
      dialog_model()->OnGPMTrustThisComputer();
      model_observer()->WaitForStep();
      model_observer()->SetStepToObserve(
          AuthenticatorRequestDialogModel::Step::kGPMCreatePin);
      SimulateTrustedVaultKeyRetrieval(/*with_store_keys_lock=*/true);
      model_observer()->WaitForStep();
      dialog_model()->OnGPMPinEntered(u"123456");
    } else {
      dialog_model()->OnUserConfirmedPriorityMechanism();
    }
    return EvalWebAuthnResult();
  }

 private:
  static constexpr char kMakeCredentialWithParamsReturnKeyInfo[] = R"(
    window.webauthnPromise = new Promise(async (resolve) => {
      try {
        const c = await navigator.credentials.create({ publicKey: {
          rp: { name: "www.example.com" },
          user: { id: new Uint8Array([$2]), name: "foo", displayName: "" },
          pubKeyCredParams: $1,
          challenge: new Uint8Array([0]),
          timeout: 10000,
          authenticatorSelection: {
            userVerification: 'discouraged',
            requireResidentKey: true,
          },
          extensions: $3,
        }});
        const spki = c.response.getPublicKey();
        const spkiB64 = spki
            ? btoa(String.fromCharCode(...new Uint8Array(spki)))
            : '';
        const ext = c.getClientExtensionResults();
        resolve({
          ok: true,
          alg: c.response.getPublicKeyAlgorithm(),
          spkiB64,
          hasCmtg: Boolean(ext?.cmtgKeys?.length),
        });
      } catch (e) {
        resolve({ ok: false, error: e.toString() });
      }
    });
    "promise set";
  )";

  static constexpr char kGetAssertionReturnSignature[] = R"(
    window.webauthnPromise = new Promise(async (resolve) => {
      try {
        const c = await navigator.credentials.get({ publicKey: {
          challenge: new Uint8Array([1, 2, 3, 4]),
          timeout: 10000,
          userVerification: 'discouraged',
          allowCredentials: [],
          extensions: $1,
        }});
        const toB64 = (buf) =>
            btoa(String.fromCharCode(...new Uint8Array(buf)));
        const ext = c.getClientExtensionResults();
        resolve({
          ok: true,
          authenticatorDataB64: toB64(c.response.authenticatorData),
          clientDataJsonB64: toB64(c.response.clientDataJSON),
          signatureB64: toB64(c.response.signature),
          hasCmtg: Boolean(ext?.cmtgKeys?.length),
        });
      } catch (e) {
        resolve({ ok: false, error: e.toString() });
      }
    });
    "promise set";
  )";
};

class EnclaveAuthenticatorP384DisabledBrowserTest
    : public EnclaveAuthenticatorP384BrowserTestBase {
 public:
  EnclaveAuthenticatorP384DisabledBrowserTest() {
    p384_feature_list_.InitAndDisableFeature(
        device::kWebAuthnGpmPasskeysP384Create);
  }

 private:
  base::test::ScopedFeatureList p384_feature_list_;
};

// Creating an ES384-only passkey with P-384 creation disabled should fail with
// NotAllowedError.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorP384DisabledBrowserTest,
                       MakeCredentialP384OnlyFailsWhenDisabled) {
  SetTrustedVaultEmpty();
  CreateGpmPasskey("[{type: 'public-key', alg: -35}]");
  ASSERT_EQ(dialog_model()->step(),
            AuthenticatorRequestDialogModel::Step::kGPMCreatePin);

  model_observer()->SetStepToObserve(
      AuthenticatorRequestDialogModel::Step::kMissingCapability);
  dialog_model()->OnGPMPinEntered(u"123456");
  model_observer()->WaitForStep();
  dialog_model()->CancelAuthenticatorRequest();

  base::DictValue result = EvalWebAuthnResult();
  EXPECT_EQ(result.FindBool("ok"), false);
  EXPECT_THAT(result.FindStr("error"),
              testing::Optional(testing::HasSubstr("NotAllowedError")));
}

// Creating a passkey with [-35, -7] while P-384 creation is disabled should
// fall back to ES256.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorP384DisabledBrowserTest,
                       MakeCredentialP384FallbackToP256WhenDisabled) {
  SetTrustedVaultEmpty();
  base::DictValue result = CreateGpmPasskeyAndEvalResult(
      "[{type: 'public-key', alg: -35}, {type: 'public-key', alg: -7}]");
  ASSERT_EQ(result.FindBool("ok"), true) << result.DebugString();
  EXPECT_EQ(result.FindInt("alg"),
            static_cast<int>(device::CoseAlgorithmIdentifier::kEs256));
  std::optional<crypto::keypair::PublicKey> pubkey =
      ParseResultPublicKey(result);
  ASSERT_TRUE(pubkey);
  EXPECT_TRUE(pubkey->IsEcP256());
}

// Asserting a pre-existing synced P-384 passkey should succeed even with P-384
// creation disabled.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorP384DisabledBrowserTest,
                       GetAssertionP384PasskeyWhenCreateDisabled) {
  SetTrustedVaultRecoverable();

  sync_pb::WebauthnCredentialSpecifics passkey;
  passkey.set_sync_id(std::string(16, 's'));
  passkey.set_credential_id(std::string(16, 'c'));
  passkey.set_rp_id("www.example.com");
  passkey.set_user_id(std::string(1, '\0'));
  passkey.set_user_name("foo");
  passkey.set_creation_time(1);
  sync_pb::WebauthnCredentialSpecifics_Encrypted encrypted_data;
  const std::vector<uint8_t> p384_pkcs8 =
      crypto::test::FixedEcP384PrivateKeyForTesting().ToPrivateKeyInfo();
  encrypted_data.set_private_key(p384_pkcs8.data(), p384_pkcs8.size());
  ASSERT_TRUE(
      webauthn::passkey_model_utils::EncryptWebauthnCredentialSpecificsData(
          trusted_vault::TrustedVaultKeyAndVersion(
              base::ToVector(kSecurityDomainSecret), kSecretVersion),
          /*device_authorization_key=*/std::nullopt, encrypted_data, &passkey));
  passkey_model().AddNewPasskeyForTesting(passkey);

  base::DictValue result =
      GetGpmAssertionAndEvalResult(/*recover_security_domain=*/true);
  ASSERT_EQ(result.FindBool("ok"), true) << result.DebugString();
  EXPECT_TRUE(VerifyAssertionSignature(
      result, crypto::test::FixedEcP384PublicKeyForTesting(),
      crypto::sign::ECDSA_SHA384));
}

class EnclaveAuthenticatorP384BrowserTest
    : public EnclaveAuthenticatorP384BrowserTestBase {
 private:
  base::test::ScopedFeatureList p384_feature_list_{
      device::kWebAuthnGpmPasskeysP384Create};
};

// Creating and asserting an ES384-only passkey should return a P-384 SPKI
// public key and a valid ECDSA-SHA384 signature.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorP384BrowserTest,
                       MakeCredentialAndGetAssertionP384) {
  SetTrustedVaultEmpty();
  base::DictValue make_result =
      CreateGpmPasskeyAndEvalResult("[{type: 'public-key', alg: -35}]");
  ASSERT_EQ(make_result.FindBool("ok"), true) << make_result.DebugString();
  EXPECT_EQ(make_result.FindInt("alg"),
            static_cast<int>(device::CoseAlgorithmIdentifier::kEs384));
  std::optional<crypto::keypair::PublicKey> pubkey =
      ParseResultPublicKey(make_result);
  ASSERT_TRUE(pubkey);
  EXPECT_TRUE(pubkey->IsEcP384());

  base::DictValue get_result = GetGpmAssertionAndEvalResult();
  ASSERT_EQ(get_result.FindBool("ok"), true) << get_result.DebugString();
  EXPECT_TRUE(VerifyAssertionSignature(get_result, *pubkey,
                                       crypto::sign::ECDSA_SHA384));
}

// Creating passkeys with [-35, -7] and [-7, -35] should respect the RP's
// algorithm preference order.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorP384BrowserTest,
                       MakeCredentialPreferenceOrder) {
  SetTrustedVaultEmpty();

  base::DictValue first_result = CreateGpmPasskeyAndEvalResult(
      "[{type: 'public-key', alg: -35}, {type: 'public-key', alg: -7}]",
      /*user_id=*/"0", /*enter_pin=*/true);
  ASSERT_EQ(first_result.FindBool("ok"), true) << first_result.DebugString();
  EXPECT_EQ(first_result.FindInt("alg"),
            static_cast<int>(device::CoseAlgorithmIdentifier::kEs384));

  base::DictValue second_result = CreateGpmPasskeyAndEvalResult(
      "[{type: 'public-key', alg: -7}, {type: 'public-key', alg: -35}]",
      /*user_id=*/"1", /*enter_pin=*/false);
  ASSERT_EQ(second_result.FindBool("ok"), true) << second_result.DebugString();
  EXPECT_EQ(second_result.FindInt("alg"),
            static_cast<int>(device::CoseAlgorithmIdentifier::kEs256));
}

// Creating and asserting a P-384 passkey with the CMTG extension should
// succeed without returning a CMTG key.
IN_PROC_BROWSER_TEST_F(EnclaveAuthenticatorP384BrowserTest,
                       MakeCredentialAndGetAssertionP384SkipsCmtg) {
  SetTrustedVaultEmpty();
  base::DictValue make_result = CreateGpmPasskeyAndEvalResult(
      "[{type: 'public-key', alg: -35}]", /*user_id=*/"0",
      /*enter_pin=*/true, /*extensions=*/"{cmtgKeys: true}");
  ASSERT_EQ(make_result.FindBool("ok"), true) << make_result.DebugString();
  EXPECT_EQ(make_result.FindBool("hasCmtg"), false);

  base::DictValue get_result = GetGpmAssertionAndEvalResult(
      /*recover_security_domain=*/false, /*extensions=*/"{cmtgKeys: true}");
  ASSERT_EQ(get_result.FindBool("ok"), true) << get_result.DebugString();
  EXPECT_EQ(get_result.FindBool("hasCmtg"), false);
  histogram_tester_.ExpectUniqueSample(
      "WebAuthentication.CmtgDeviceKeys.Result",
      webauthn::CmtgDeviceKeysResult::kSuccess, 2);
}

}  // namespace

#endif  // !defined(MEMORY_SANITIZER)
