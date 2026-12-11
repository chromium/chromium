// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBAUTHN_IOS_IOS_PASSKEY_CLIENT_H_
#define COMPONENTS_WEBAUTHN_IOS_IOS_PASSKEY_CLIENT_H_

#import <cstdint>
#import <optional>
#import <string>

#import "base/functional/callback_forward.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/webauthn/core/browser/device_authorization/device_authorization_types.h"
#import "components/webauthn/ios/passkey_types.h"

@protocol IOSPasskeyClientCommands;

namespace sync_pb {
class WebauthnCredentialSpecifics;
}  // namespace sync_pb

namespace webauthn {

// Virtual class which exposes the API required by the PasskeyTabHelper to
// perform passkey related tasks.
class IOSPasskeyClient {
 public:
  // Provides information used by bottom sheets to fulfill passkey requests.
  struct RequestInfo {
    RequestInfo(std::string frame_id,
                std::string request_id,
                std::optional<autofill::RemoteFrameToken> remote_frame_token =
                    std::nullopt);
    RequestInfo(const RequestInfo& other);
    RequestInfo& operator=(const RequestInfo& other);
    RequestInfo(RequestInfo&& other);
    RequestInfo& operator=(RequestInfo&& other);
    ~RequestInfo();

    bool operator==(const RequestInfo& other) const;

    // The web::WebFrame's identifier.
    std::string frame_id;
    // The request id associated with a PublicKeyCredential promise.
    std::string request_id;
    // The remote frame token used by ChildFrameRegistrar.
    std::optional<autofill::RemoteFrameToken> remote_frame_token;
  };

  using InterstitialCallback = base::OnceCallback<void(bool)>;
  // Invoked with the ReAuth proof token on success, or an empty string on
  // failure or cancellation.
  using EmbeddedReAuthCallback = base::OnceCallback<void(std::string)>;

  virtual ~IOSPasskeyClient() = default;

  // Sets the passkey command handler.
  virtual void SetIOSPasskeyClientCommandsHandler(
      id<IOSPasskeyClientCommands> handler) = 0;

  // Fetches the trusted vault keys (ordered by ascending version from oldest to
  // newest) for the provided `purpose` and calls `callback` with the fetched
  // keys as input. When `allow_ui` is `false`, no UI is presented (nor should
  // `user_verification_status` be `kRequired`), and `callback` is invoked with
  // an empty list if keys cannot be retrieved silently.
  virtual void FetchTrustedVaultKeys(
      ReauthenticatePurpose purpose,
      PasskeyUserVerificationStatus user_verification_status,
      bool allow_ui,
      FetchTrustedVaultKeysCallback callback) = 0;

  // Fetches the device authorization keys, which are needed to encrypt and
  // decrypt passkeys stored in the `security_domain_encrypted` format, and
  // calls `callback` with the result. When `allow_reauth` is `true`, embedded
  // ReAuth UI may be presented if required to fetch the keys.
  virtual void FetchDeviceAuthorizationKeys(
      bool allow_reauth,
      FetchDeviceAuthKeysCallback callback) = 0;

  // Shows the bottom sheet with passkey suggestions.
  virtual void ShowSuggestionBottomSheet(RequestInfo request_info) = 0;

  // Shows the bottom sheet to confirm passkey creation.
  virtual void ShowCreationBottomSheet(RequestInfo request_info) = 0;

  // Shows a warning that passkeys created in Incognito persist beyond
  // the session. Executes the callback with the user's decision.
  virtual void ShowInterstitial(InterstitialCallback callback) = 0;

  // Displays a confirmation infobar for the newly created `passkey`.
  virtual void ShowPasskeyCreationInfobar(
      const sync_pb::WebauthnCredentialSpecifics& passkey) = 0;

  // Cancels the passkey request matching the given `request_info`.
  virtual void CancelPasskeyRequest(RequestInfo request_info) = 0;

  // Returns whether passkeys can be saved to Google Password Manager based on
  // enterprise policies and sync status.
  virtual bool IsGpmPasskeySavingEnabled() const = 0;

  // Returns whether automatic passkey upgrades are enabled based on user
  // preferences.
  virtual bool IsAutomaticPasskeyUpgradeEnabled() const = 0;

  // Returns whether biometric authentication is enabled.
  virtual bool IsBiometricsEnabled() const = 0;

  // Notifies the client that a passkey was successfully created.
  virtual void OnPasskeyCreated();

 protected:
  IOSPasskeyClient() = default;
};

}  // namespace webauthn

#endif  // COMPONENTS_WEBAUTHN_IOS_IOS_PASSKEY_CLIENT_H_
