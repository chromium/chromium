// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_WEBID_DIALOG_CONTROLLER_H_
#define CONTENT_PUBLIC_BROWSER_WEBID_DIALOG_CONTROLLER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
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
  friend bool operator==(const IdentityCredentialTokenError&,
                         const IdentityCredentialTokenError&) = default;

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
  // mode, fields, params, federation, ...). See
  // ComputeUrlEncodedTokenPostData().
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
  // The URLs of the federations that the IdP's accounts belong to. A registered
  // IdP is only offered to an RP that requests one of them.
  std::vector<GURL> federations;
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

namespace webid {

// A window that shows a page of the IdP on top of the dialog.
struct CONTENT_EXPORT IdpPopup {
  enum class Type {
    // The IdP's login page.
    kIdpLogin,
    // The page that the IdP asked to continue the request on.
    kContinuation,
    // The page that explains an error from the IdP.
    kErrorUrl,
  };

  IdpPopup();
  IdpPopup(Type type, const GURL& idp_config_url, const GURL& url);
  IdpPopup(const IdpPopup&);
  IdpPopup(IdpPopup&&) noexcept;
  IdpPopup& operator=(const IdpPopup&);
  IdpPopup& operator=(IdpPopup&&);
  ~IdpPopup();

  friend bool operator==(const IdpPopup&, const IdpPopup&) = default;

  Type type = Type::kIdpLogin;
  // The config URL of the IdP that this popup is for.
  GURL idp_config_url;
  // The HTTP(S) URL of the IdP page to load in the popup.
  GURL url;
};

// DialogController is the protocol-level embedder interface for FedCM UI.
// Content asks the embedder to display high-level FedCM protocol steps
// (loading, accounts offer, auto re-authn, IdP login prompt, error, or IdP
// popup) and receives protocol-level outcomes through `Delegate`.
class CONTENT_EXPORT DialogController {
 public:
  // Convenience aliases for the ref-counted data types passed across
  // `DialogController` signatures. Callers may rely on them remaining aliases
  // for `scoped_refptr<IdentityProviderData>` and
  // `scoped_refptr<IdentityRequestAccount>`.
  using IdentityProviderDataPtr = scoped_refptr<IdentityProviderData>;
  using IdentityRequestAccountPtr = scoped_refptr<IdentityRequestAccount>;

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
  struct CONTENT_EXPORT NativeAppResult {
    enum class Type { kToken, kError, kLoginFinished };
    Type type = Type::kError;
    std::string token;
    std::optional<IdentityCredentialTokenError> error;
  };
  using ShownModalAsyncCallback =
      base::OnceCallback<void(content::WebContents*)>;

  // Receives protocol-level user outcomes from the embedder. Implemented by
  // `content::webid::RequestHandler`.
  //
  // Any of these calls may complete the request and destroy the dialog
  // controller synchronously, so dialog controllers must not access their
  // members after making one.
  class CONTENT_EXPORT Delegate {
   public:
    // The accounts (or verifying dialog) became visible to the user.
    virtual void OnAccountsDisplayed() = 0;

    // The user (or embedder) selected an account from the current offer.
    // `is_sign_in` is true for a returning sign-in account and false for a
    // sign-up account (for which disclosure text was shown).
    virtual void OnAccountSelected(const GURL& idp_config_url,
                                   const std::string& account_id,
                                   bool is_sign_in) = 0;

    // The user asked to log in to an IdP. `can_append_hints` is true when
    // request login/domain hints may be appended (e.g. from the failure
    // dialog), and false when the user explicitly asked for another account.
    virtual void OnLoginToIdP(const GURL& idp_config_url,
                              const GURL& login_url,
                              bool can_append_hints) = 0;

    // The user acknowledged the error UI, asking for more details if
    // `more_details` is true.
    virtual void OnErrorAcknowledged(bool more_details) = 0;

    // The user dismissed the UI, or closed a popup that ends the request.
    virtual void OnDismissed(DismissReason dismiss_reason) = 0;

    // The popup that `OpenPopup()` could not return synchronously was opened.
    virtual void OnPopupOpened(WebContents* popup) = 0;

    // A native application of the IdP finished.
    virtual void OnNativeAppResult(NativeAppResult result) = 0;

   protected:
    virtual ~Delegate() = default;
  };

  DialogController() = default;

  DialogController(const DialogController&) = delete;
  DialogController& operator=(const DialogController&) = delete;

  virtual ~DialogController() = default;

  // Sets the delegate that receives protocol outcomes. Must outlive the
  // dialog controller, or be reset with nullptr.
  virtual void SetDelegate(Delegate* delegate);
  Delegate* delegate() { return delegate_; }

  // Returns the ideal size for the identity provider brand icon. The brand icon
  // is displayed in the accounts dialog.
  virtual int GetBrandIconIdealSize(blink::mojom::RpMode rp_mode);

  // Returns the minimum size for the identity provider brand icon. The brand
  // icon is displayed in the accounts dialog.
  virtual int GetBrandIconMinimumSize(blink::mojom::RpMode rp_mode);

  // When this is true, the dialog should not be immediately auto-accepted.
  virtual void SetIsInterceptionEnabled(bool enabled);

  // Computes the passive dialog volume to show. Will be called before
  // `ShowAccounts()`, but only in passive mode.
  virtual void GetPassiveDialogVolume(GetPassiveDialogVolumeCallback cb);

  // Shows a loading UI when the user triggers an active-mode flow while waiting
  // for their accounts to be fetched. Returns true if the UI was shown; when
  // false, the caller should assume the request was terminated.
  virtual bool ShowLoading(const RelyingPartyData& rp_data,
                           const std::string& idp_for_display,
                           blink::mojom::RpContext rp_context,
                           blink::mojom::RpMode rp_mode);

  // Shows an accounts offer for the given IdPs. Accounts with
  // `DisplayPriority::kNew` should be prioritized in the UI. User outcomes
  // (selection, add-account login, dismissal, display) are reported through
  // `delegate()`. `is_autofill_disclosure` is true when triggered from an
  // autofill suggestion that needs a disclosure modal. Returns true if the UI
  // was shown (or held back under an open login popup); when false, the caller
  // should assume the request was terminated. `accounts` are available for
  // selection while `filtered_accounts` were excluded by filters such as login
  // hint.
  virtual bool ShowAccounts(
      const RelyingPartyData& rp_data,
      std::vector<IdentityProviderDataPtr> idps,
      std::vector<IdentityRequestAccountPtr> accounts,
      std::vector<IdentityRequestAccountPtr> filtered_accounts,
      blink::mojom::RpMode rp_mode,
      bool is_autofill_disclosure);

  // Shows an auto re-authentication UI for `account` from `idp`. Both `idp` and
  // `account` must be non-null. `Delegate::OnAccountsDisplayed()` is called
  // when the UI is shown so the backend can record display timing metrics.
  // Returns true if the UI was shown.
  virtual bool ShowAutoReauthn(const RelyingPartyData& rp_data,
                               IdentityProviderDataPtr idp,
                               IdentityRequestAccountPtr account,
                               blink::mojom::RpMode rp_mode);

  // Prompts the user to log in to `idp` when accounts could not be fetched
  // (e.g. login status mismatch or all accounts filtered out). `idp` must be
  // non-null. Returns true if the UI was shown; when false, the caller should
  // assume the request was terminated.
  virtual bool ShowIdpLoginPrompt(
      const RelyingPartyData& rp_data,
      IdentityProviderDataPtr idp,
      std::vector<IdentityRequestAccountPtr> filtered_accounts,
      blink::mojom::RpMode rp_mode);

  // Shows an error UI when `idp` did not issue a token. `idp` must be
  // non-null. Returns true if the UI was shown; when false, the caller should
  // assume the request was terminated.
  virtual bool ShowError(const RelyingPartyData& rp_data,
                         IdentityProviderDataPtr idp,
                         std::optional<IdentityCredentialTokenError> error,
                         blink::mojom::RpMode rp_mode);

  // Shows the native app UI flow. Outcomes (dismissal or native app result) are
  // reported through `delegate()`. Returns true if the native app UI was
  // initiated. When false, the caller should assume the flow cannot be shown.
  virtual bool ShowNativeAppUi(const NativeAppRequestOptions& request_options);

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

  // Opens an IdP popup window. Returns its WebContents, or null if opened
  // asynchronously (reported via `Delegate::OnPopupOpened()`) or unavailable.
  // `Delegate::OnDismissed` is called when the popup is dismissed or closed
  // without completing. `Delegate::OnNativeAppResult` is called when a native
  // application completes a continuation flow (with a token) or a login flow.
  virtual WebContents* OpenPopup(const IdpPopup& popup,
                                 blink::mojom::RpMode rp_mode);

  // Closes the active IdP popup window, if any.
  virtual void ClosePopup();

  // When called on an object corresponding to the popup opened by
  // `OpenPopup()`, returns the web contents for the original RP page. On
  // Android, the first such call also associates the popup with the request
  // that opened it, which calls `Delegate::OnPopupOpened()` on that request's
  // delegate with the popup's WebContents.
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

 private:
  // Non-owning pointer to the active request delegate; cleared via
  // `SetDelegate(nullptr)` when the delegate tears down.
  raw_ptr<Delegate> delegate_ = nullptr;
};

}  // namespace webid

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_WEBID_DIALOG_CONTROLLER_H_
