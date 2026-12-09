// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_WEBID_IDENTITY_REQUEST_DIALOG_CONTROLLER_H_
#define CONTENT_PUBLIC_BROWSER_WEBID_IDENTITY_REQUEST_DIALOG_CONTROLLER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_forward.h"
#include "base/memory/ref_counted.h"
#include "content/common/content_export.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-forward.h"
#include "third_party/skia/include/core/SkColor.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {
class WebContents;

namespace webid {
enum class FederatedLoginResult;
}  // namespace webid

// The client metadata that will be used to display a FedCM dialog. This data is
// extracted from the client metadata endpoint from the FedCM API, where
// 'client' is essentially the relying party which invoked the API.
struct CONTENT_EXPORT ClientMetadata {
  ClientMetadata(const GURL& terms_of_service_url,
                 const GURL& privacy_policy_url,
                 const GURL& brand_icon_url,
                 const gfx::Image& brand_decoded_icon);
  ClientMetadata(const ClientMetadata& other);
  ~ClientMetadata();

  GURL terms_of_service_url;
  GURL privacy_policy_url;
  GURL brand_icon_url;
  // This will be an empty image if the fetching never happened or if it failed.
  gfx::Image brand_decoded_icon;
};

// The information about an error that will be used to display a FedCM dialog.
// This data is extracted from the error object returned by the identity
// provider when the user attempts to login via the FedCM API and an error
// occurs.
struct CONTENT_EXPORT IdentityCredentialTokenError {
  std::string code;
  GURL url;
};

// Everything a native identity provider application needs in order to take
// over both halves of an active mode FedCM request: rendering the account
// chooser, and issuing the assertion token that the id_assertion_endpoint would
// otherwise have returned.
//
// `assertion_params` carries the request parameters destined for the IdP. It is
// produced by ComputeUrlEncodedTokenPostData(), the same function that builds
// the id_assertion_endpoint POST body, so a native application receives exactly
// what an HTTP endpoint would and the two paths cannot drift as new request
// parameters are added. Anything the application needs in order to render its
// account chooser (`fields`, for instance) is in there too, so it is
// deliberately not duplicated as a separate member.
struct CONTENT_EXPORT NativeAppRequestOptions {
  NativeAppRequestOptions();
  NativeAppRequestOptions(const GURL& config_url,
                          const url::Origin& rp_origin,
                          const std::string& assertion_params,
                          const std::string& login_hint,
                          const std::string& domain_hint);
  NativeAppRequestOptions(const NativeAppRequestOptions& other);
  NativeAppRequestOptions(NativeAppRequestOptions&& other);
  NativeAppRequestOptions& operator=(const NativeAppRequestOptions& other);
  NativeAppRequestOptions& operator=(NativeAppRequestOptions&& other);
  ~NativeAppRequestOptions();

  // The IdP config URL. Identifies which IdP this request is for and is the
  // origin that the application's Digital Asset Links are verified against.
  GURL config_url;

  // The top frame (embedding) origin of the page that invoked FedCM. This
  // matches the origin used for the browser's own IdP network requests.
  url::Origin rp_origin;

  // URL-encoded id_assertion_endpoint request parameters (client_id, nonce,
  // mode, fields, params, type, ...). See ComputeUrlEncodedTokenPostData().
  std::string assertion_params;

  // Account filtering hints. Per spec these are used by the user agent and are
  // not forwarded to the IdP, so they are deliberately not part of
  // `assertion_params`. Empty when unspecified by the relying party.
  std::string login_hint;
  std::string domain_hint;
};

// The metadata about the identity provider that will be used to display a FedCM
// dialog. This data is extracted from the config file, except for the identity
// provider's links, which come from its well-known file. Both files are fetched
// when the FedCM API is invoked.
struct CONTENT_EXPORT IdentityProviderMetadata {
  IdentityProviderMetadata();
  IdentityProviderMetadata(const IdentityProviderMetadata& other);
  ~IdentityProviderMetadata();

  std::optional<SkColor> brand_text_color;
  std::optional<SkColor> brand_background_color;
  GURL brand_icon_url;
  GURL idp_login_url;
  std::string requested_label;
  // For registered IdPs, the type is used to only show the accounts when the
  // RP is compatible.
  std::vector<std::string> types;
  // The token formats that are supported.
  std::vector<std::string> formats;
  // The URL of the configuration endpoint. This is stored in
  // IdentityProviderMetadata so that the UI code can pass it along when an
  // Account is selected by the user.
  GURL config_url;
  // Whether this IdP supports signing in to additional accounts.
  bool supports_add_account{false};
  // Whether this IdP has any filtered out account. This is reset to false each
  // time the accounts dialog is shown and recomputed then.
  bool has_filtered_out_account{false};
  // This will be an empty image if fetching failed.
  gfx::Image brand_decoded_icon;
  // The identity provider's account management page, privacy policy and terms
  // of service, parsed from its well-known file. Each is empty if it's missing,
  // isn't an absolute HTTP(S) URL or isn't same-site with `config_url`.
  GURL account_management_url;
  GURL privacy_policy_url;
  GURL terms_of_service_url;
};

// This class contains all of the data specific to an identity provider that is
// going to be used to display a FedCM dialog. This data is gathered from
// endpoints fetched when the FedCM API is invoked as well as from the
// parameters provided by the relying party when the API is invoked.
class CONTENT_EXPORT IdentityProviderData
    : public base::RefCounted<IdentityProviderData> {
 public:
  IdentityProviderData(const std::string& idp_for_display,
                       const IdentityProviderMetadata& idp_metadata,
                       const ClientMetadata& client_metadata,
                       blink::mojom::RpContext rp_context,
                       std::optional<blink::mojom::Format> format,
                       const std::vector<IdentityRequestDialogDisclosureField>&
                           disclosure_fields,
                       bool has_login_status_mismatch);

  std::string idp_for_display;
  IdentityProviderMetadata idp_metadata;
  ClientMetadata client_metadata;
  blink::mojom::RpContext rp_context;
  std::optional<blink::mojom::Format> format;
  // For which fields should the dialog request permission for (assuming
  // this is for signup).
  std::vector<IdentityRequestDialogDisclosureField> disclosure_fields;
  // Whether there was some login status API mismatch when fetching the IDP's
  // accounts.
  bool has_login_status_mismatch;

 private:
  friend class base::RefCounted<IdentityProviderData>;

  ~IdentityProviderData();
};

// The relying party data that will be used to display a FedCM dialog. This data
// is extracted from the website which invoked the API, not from the FedCM
// endpoints themselves, although whether iframe_for_display is set depends on
// the response from the client metadata endpoint.
struct CONTENT_EXPORT RelyingPartyData {
 public:
  RelyingPartyData(const std::u16string& rp_for_display,
                   const std::u16string& iframe_for_display,
                   bool display_strings_may_change = false);
  RelyingPartyData(const RelyingPartyData& other);
  ~RelyingPartyData();

  std::u16string rp_for_display;
  // The formatted iframe origin. Empty if the iframe is same-site with
  // `rp_for_display`.
  std::u16string iframe_for_display;
  gfx::Image rp_icon;
  // This is true if the display strings in this object, especially
  // iframe_for_display, may change later on. This can happen for a cross-site
  // iframe before we receive the client metadata response, and the UI may want
  // to avoid showing a title until the data is final.
  bool display_strings_may_change;
};

// IdentityRequestDialogController is an interface, overridden and implemented
// by embedders, that controls the UI surfaces that are displayed to
// intermediate the exchange of federated accounts between identity providers
// and relying parties.
class CONTENT_EXPORT IdentityRequestDialogController {
 public:
  // This enum is used to back a histogram. Do not remove or reorder members.
  // A Java counterpart will be generated for this enum.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.content.webid
  // GENERATED_JAVA_CLASS_NAME_OVERRIDE: IdentityRequestDialogDismissReason
  // LINT.IfChange(DismissReason)
  enum class DismissReason {
    kOther = 0,
    kCloseButton = 1,
    // Android-specific
    kSwipe = 2,
    // Android-specific
    kVirtualKeyboardShown = 3,
    kGotItButton = 4,
    kMoreDetailsButton = 5,
    // Android-specific
    kBackPress = 6,
    // Android-specific
    kTapScrim = 7,
    kSuppressed = 8,  // obsolete

    kMaxValue = kSuppressed,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/blink/enums.xml:FedCmCancelReason)

  // A Java counterpart will be generated for this enum.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.content.webid
  // GENERATED_JAVA_CLASS_NAME_OVERRIDE: IdentityRequestDialogLinkType
  enum class LinkType {
    // The RP's privacy policy and terms of service.
    PRIVACY_POLICY,
    TERMS_OF_SERVICE,
    // The identity provider's account management page, privacy policy and
    // terms of service.
    // TODO(crbug.com/590120554): Support these in DevTools' `FedCm.openUrl`.
    IDP_ACCOUNT_MANAGEMENT,
    IDP_PRIVACY_POLICY,
    IDP_TERMS_OF_SERVICE,
  };

  // The volume of the dialog to show when in passive mode.
  enum class PassiveDialogVolume {
    // The standard volume UI (e.g. widget on desktop, bottom sheet on Android).
    kDefault,
    // The quieter volume UI (e.g. omnibox chip).
    kAmbient,
  };

  using GetPassiveDialogVolumeCallback =
      base::OnceCallback<void(PassiveDialogVolume)>;
  using AccountSelectionCallback =
      base::OnceCallback<void(const GURL& idp_config_url,
                              const std::string& /*account_id*/,
                              bool /*is_sign_in*/)>;
  struct CONTENT_EXPORT NativeAppResult {
    enum class Type { kToken, kError, kLoginFinished };
    Type type = Type::kError;
    std::string token;
    std::optional<IdentityCredentialTokenError> error;
  };

  using NativeAppResultCallback = base::OnceCallback<void(NativeAppResult)>;

  using DismissCallback =
      base::OnceCallback<void(DismissReason dismiss_reason)>;
  using LoginToIdPCallback =
      base::RepeatingCallback<void(const GURL& /*idp_config_url*/,
                                   GURL /*idp_login_url*/)>;
  using MoreDetailsCallback = base::OnceCallback<void()>;
  using AccountsDisplayedCallback = base::OnceCallback<void()>;
  using ShownModalAsyncCallback =
      base::OnceCallback<void(content::WebContents*)>;

  IdentityRequestDialogController() = default;

  IdentityRequestDialogController(const IdentityRequestDialogController&) =
      delete;
  IdentityRequestDialogController& operator=(
      const IdentityRequestDialogController&) = delete;

  virtual ~IdentityRequestDialogController() = default;

  // Returns the ideal size for the identity provider brand icon. The brand icon
  // is displayed in the accounts dialog.
  virtual int GetBrandIconIdealSize(blink::mojom::RpMode rp_mode);

  // Returns the minimum size for the identity provider brand icon. The brand
  // icon is displayed in the accounts dialog.
  virtual int GetBrandIconMinimumSize(blink::mojom::RpMode rp_mode);

  // When this is true, the dialog should not be immediately auto-accepted.
  virtual void SetIsInterceptionEnabled(bool enabled);

  // Computes the passive dialog volume to show. Will be called before
  // ShowAccountsDialog, but only in passive mode.
  virtual void GetPassiveDialogVolume(GetPassiveDialogVolumeCallback cb);

  // Shows and accounts selections for the given IDP. The `on_selected` callback
  // is called with the selected account id or empty string otherwise. Accounts
  // with `DisplayPriority::kNew` should be prioritized in the UI. The
  // `accounts_display_callback` is called when the dialog is successfully shown
  // so that the backend can record the time of display for metrics purposes.
  // Returns true if the method successfully showed UI. When false, the caller
  // should assume that the API invocation was terminated and the cleanup
  // methods invoked. `rp_data` may be modified by this method, such as by
  // setting the RP icon. `accounts` are the accounts which are displayed, while
  // `filtered_accounts` are the accounts that are not available for selection
  // due to filters such as login hint.
  virtual bool ShowAccountsDialog(
      RelyingPartyData rp_data,
      const std::vector<scoped_refptr<IdentityProviderData>>& idp_list,
      const std::vector<scoped_refptr<IdentityRequestAccount>>& accounts,
      const std::vector<scoped_refptr<IdentityRequestAccount>>&
          filtered_accounts,
      blink::mojom::RpMode rp_mode,
      AccountSelectionCallback on_selected,
      LoginToIdPCallback on_add_account,
      DismissCallback dismiss_callback,
      AccountsDisplayedCallback accounts_displayed_callback);

  // Shows a failure UI when the accounts fetch is failed such that it is
  // observable by users. This could happen when an IDP claims that the user is
  // signed in but not respond with any user account during browser fetches.
  // Returns true if the method successfully showed UI. It could also occur when
  // there are logged in accounts but none are available due to filters such as
  // login hint. When false, the caller should assume that the API invocation
  // was terminated and the cleanup methods invoked. `filtered_accounts` are the
  // accounts that are not available for selection due to filters.
  virtual bool ShowFailureDialog(
      const RelyingPartyData& rp_data,
      const std::string& idp_for_display,
      blink::mojom::RpContext rp_context,
      blink::mojom::RpMode rp_mode,
      const IdentityProviderMetadata& idp_metadata,
      const std::vector<scoped_refptr<IdentityRequestAccount>>&
          filtered_accounts,
      DismissCallback dismiss_callback,
      LoginToIdPCallback login_callback);

  // Shows an error UI when the user's sign-in attempt failed. Returns true if
  // the method successfully showed UI. When false, the caller should assume
  // that the API invocation was terminated and the cleanup methods invoked.
  virtual bool ShowErrorDialog(
      const RelyingPartyData& rp_data,
      const std::string& idp_for_display,
      blink::mojom::RpContext rp_context,
      blink::mojom::RpMode rp_mode,
      const IdentityProviderMetadata& idp_metadata,
      const std::optional<IdentityCredentialTokenError>& error,
      DismissCallback dismiss_callback,
      MoreDetailsCallback more_details_callback);

  // Shows a loading UI when the user triggers a button flow and while waiting
  // for their accounts to be fetched. Returns true if the method successfully
  // showed UI. When false, the caller should assume that the API invocation was
  // terminated and the cleanup methods invoked.
  virtual bool ShowLoadingDialog(const RelyingPartyData& rp_data,
                                 const std::string& idp_for_display,
                                 blink::mojom::RpContext rp_context,
                                 blink::mojom::RpMode rp_mode,
                                 DismissCallback dismiss_callback);

  // Shows a verifying dialog to the user. This is called after an account is
  // selected, either by the user in the explicit authentication flow or by the
  // browser in the auto re-authentication flow. The `accounts_display_callback`
  // is called when the dialog is successfully shown so that the backend can
  // record the time of display for metrics purposes. Returns true if it was
  // possible to show UI.
  virtual bool ShowVerifyingDialog(
      const content::RelyingPartyData& rp_data,
      const scoped_refptr<IdentityProviderData>& idp_data,
      const scoped_refptr<IdentityRequestAccount>& account,
      IdentityRequestAccount::SignInMode sign_in_mode,
      blink::mojom::RpMode rp_mode,
      AccountsDisplayedCallback accounts_displayed_callback);

  // Shows the native app UI flow. Returns true if the native app UI was
  // initiated. When false, the caller should assume the flow cannot be shown.
  virtual bool ShowNativeAppUi(const NativeAppRequestOptions& request_options,
                               DismissCallback dismiss_callback,
                               NativeAppResultCallback native_result_callback);

  // Only to be called after a dialog is shown.
  virtual std::string GetTitle() const;
  virtual std::optional<std::string> GetSubtitle() const;

  // Returns whether the accounts of the current request were shown in the
  // ambient bubble, which only desktop has. This is true once the bubble is
  // requested, even if it is shown later, and stays true for the rest of the
  // request, e.g. in the modal dialog that follows the bubble. It becomes
  // false if the bubble is cancelled before the user accepts it, e.g. when the
  // regular UI replaces it. While it is true, closing any UI of the request
  // doesn't embargo the relying party.
  virtual bool IsAmbientBubbleUsed() const;

  // Open a popup or similar that shows the specified URL.
  virtual void ShowUrl(LinkType type, const GURL& url);

  // Show a modal dialog that loads content from the IdP.
  // `dismiss_callback` is called when the dialog is dismissed or closed without
  // completing. `on_shown_async` is called when the modal WebContents surface
  // is created asynchronously, or on Android, once the modal dialog is
  // associated with the request that opened it (see `GetRpWebContents()`).
  // `native_result_callback` is called when a native application completes a
  // continuation flow (with a token) or a login flow.
  virtual WebContents* ShowModalDialog(
      const GURL& url,
      blink::mojom::RpMode rp_mode,
      DismissCallback dismiss_callback,
      ShownModalAsyncCallback on_shown_async,
      NativeAppResultCallback native_result_callback);

  // Closes the modal dialog.
  virtual void CloseModalDialog();

  // When called on an object corresponding to the popup opened by
  // `ShowModalDialog()`, returns the web contents for the original RP page. On
  // Android, the first such call also associates the popup with the request
  // that opened it, which runs that request's `on_shown_async` callback with
  // the popup's WebContents.
  virtual WebContents* GetRpWebContents();

  // Request the user's permission to register an origin as an identity
  // provider. Calls the callback with a response of whether the request was
  // accepted or not.
  virtual void RequestIdPRegistrationPermision(
      const url::Origin& origin,
      base::OnceCallback<void(bool accepted)> callback);

  // Notifies when the autofill data source is ready to be queried.
  virtual void NotifyAutofillSourceReadyForTesting();

 protected:
  bool is_interception_enabled_{false};
};

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_WEBID_IDENTITY_REQUEST_DIALOG_CONTROLLER_H_
