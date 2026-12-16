// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_GLIC_ENABLING_H_
#define CHROME_BROWSER_GLIC_PUBLIC_GLIC_ENABLING_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_user_status_fetcher.h"
#include "chrome/browser/glic/host/glic_webui.mojom-forward.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/subscription_eligibility/subscription_eligibility_service.h"
#include "components/sync_device_info/device_info.h"

#if BUILDFLAG(IS_ANDROID)
#include "ui/base/device_form_factor.h"
#endif  // BUILDFLAG(IS_ANDROID)

class AccountCapabilities;
class AccountInfo;
class GoogleServiceAuthError;
class GURL;
class Profile;
class ProfileAttributesStorage;

struct CoreAccountId;
struct CoreAccountInfo;

namespace signin {
class PrimaryAccountChangeEvent;
}  // namespace signin

namespace signin_metrics {
enum class SourceForRefreshTokenOperation;
}  // namespace signin_metrics

namespace glic {

#if BUILDFLAG(IS_ANDROID)
class BackgroundActuationCapability;
#endif  // BUILDFLAG(IS_ANDROID)
class GlicActorPolicyChecker;
class GlicKeyedService;
class GlicProviderSpec;
namespace prefs {
enum class FreStatus;
}  // namespace prefs

// Trial and group names for the GlicHotkeyDefaultScope synthetic field trial.
inline constexpr char kGlicHotkeyDefaultScopeTrialName[] =
    "GlicHotkeyDefaultScope";
inline constexpr char kGlicHotkeyDefaultLocalScopeGroupName[] =
    "GlicHotkeyDefaultLocalScope";
inline constexpr char kGlicHotkeyDefaultGlobalScopeGroupName[] =
    "GlicHotkeyDefaultGlobalScope";

// Feature flag kGlicCountryFiltering controls whether country filtering is
// applied client side. Two finch params are used to control this, both are a
// comma separated string.
// disabled_countries:
//   - Optional, default to empty.
//   - The country must not be in this list to be enabled.
// enabled_countries:
//   - Optional, default to kDefaultEnabledCountries (see glic_enabling.h).
//   - If the size is 1 and the string is "*", then all countries are enabled.
//   - Otherwise, the country must be in this list to be enabled.

// Feature flag kGlicMinorCountryFiltering controls country filtering for users
// who cannot use adult features (e.g. minors). It uses the same finch params as
// kGlicCountryFiltering (disabled_countries, enabled_countries), with
// enabled_countries defaulting to kDefaultEnabledCountriesMinor (see
// glic_enabling.h). Unlike kGlicCountryFiltering, if the feature is disabled
// then all countries are blocked for these users.

// Comma separated list of countries to enable Glic, by default, if country
// filtering (kGlicCountryFiltering) is enabled.
//
// When changing this list, consider whether kDefaultEnabledCountriesMinor
// should also be updated. This is enforced by the GlicEnablingCountryListTest
// change-detector test in glic_enabling_unittest.cc.
#if BUILDFLAG(IS_ANDROID)
inline constexpr char kDefaultEnabledCountries[] = "us,in";
#else
inline constexpr char kDefaultEnabledCountries[] =
    // Phase 1
    "us,ca,nz,in,"
    // Phase 2
    "as,au,bd,bn,bt,cc,ck,cx,fj,fm,gu,hk,hm,id,jp,kh,ki,kr,la,lk,mh,mm,mn,mo,"
    "mp,mv,my,nc,nf,np,nr,nu,pf,pg,ph,pk,pn,pw,sb,sg,th,tk,tl,to,tv,tw,vn,vu,"
    "wf,ws,"
    // Phase 3a
    "ag,ar,bb,bo,br,bs,bz,cl,co,cr,dm,do,ec,gd,gt,gy,hn,ht,jm,kn,lc,mx,ni,pa,"
    "pe,py,sr,sv,tt,uy,vc,ve,"
    // Phase 3b
    "ae,am,ao,aq,az,ba,bf,bh,bi,bj,bw,cd,cf,cg,ci,cm,cv,dj,dz,eg,eh,er,et,ga,"
    "ge,gh,gm,gn,gq,gw,il,iq,jo,ke,kg,km,kw,kz,lb,lr,ls,ly,ma,md,me,mg,mk,ml,"
    "mr,mu,mw,mz,na,ne,ng,om,pr,ps,qa,rs,rw,sa,sc,sd,sl,sn,so,ss,st,sz,td,tg,"
    "tj,tm,tn,tz,ua,ug,um,uz,vi,xk,ye,za,zm,zw,"
    // Phase 4
    "ai,bm,fk,gb,gg,gi,gs,im,io,je,ky,ms,sh,tc,vg";
#endif

// Comma separated list of countries to enable Glic for users who cannot use
// adult features (e.g. minors), by default, if minor country filtering
// (kGlicMinorCountryFiltering) is enabled. Must be a subset of
// kDefaultEnabledCountries.
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
inline constexpr char kDefaultEnabledCountriesMinor[] =
    "as,au,bd,bn,bt,ca,cc,ck,cx,fj,fm,gu,hk,hm,in,jp,kh,ki,la,lk,mh,mm,mn,mo,"
    "mp,mv,my,nf,np,nr,nu,nz,pg,pk,pw,sb,tk,tl,to,tv,us,vu,ws";
#else
inline constexpr char kDefaultEnabledCountriesMinor[] = "";
#endif

// Delegate for GlicGlobalEnabling and GlicEnabling.
class GlicEnablingDelegate {
 public:
  GlicEnablingDelegate() = default;
  GlicEnablingDelegate(const GlicEnablingDelegate&) = delete;
  GlicEnablingDelegate& operator=(const GlicEnablingDelegate&) = delete;
  virtual ~GlicEnablingDelegate() = default;

  // Returns the permanent country code from the variations service.
  virtual std::string GetPermanentCountryCode() const;
  // Returns the session country code from the variations service.
  virtual std::string GetSessionCountryCode() const;
  // Returns the locale applied to the Chrome app.
  virtual std::string GetLocale() const;

 protected:
  friend class GlicGlobalEnabling;
  friend class GlicEnabling;
  static bool GetCountryEnablement(std::string_view permanent_country,
                                   std::string_view session_country);
  // Same as GetCountryEnablement(), but for users who cannot use adult
  // features (e.g. minors). Controlled by kGlicMinorCountryFiltering.
  static bool GetCountryEnablementForMinorAccounts(
      std::string_view permanent_country,
      std::string_view session_country);
};

struct LastCheckedCountries {
  std::string permanent_country;
  std::string session_country;

  bool operator==(const LastCheckedCountries&) const = default;
};

// Global state used by GlicEnabling.
class GlicGlobalEnabling {
 public:
  explicit GlicGlobalEnabling(std::unique_ptr<GlicEnablingDelegate> delegate =
                                  std::make_unique<GlicEnablingDelegate>());
  ~GlicGlobalEnabling();

  bool IsEnabledByGlobalCriteria() const;
  bool IsSystemRequirementMet() const;
  static bool IsOsVersionSupported();
#if BUILDFLAG(IS_ANDROID)
  // Returns whether Glic supports the given Android form factor. Foldables
  // (`is_foldable`) are allowed in either posture without kGlicAndroidTablet,
  // since ui::GetDeviceFormFactor() reports an unfolded foldable as a tablet.
  static bool IsAndroidFormFactorAllowed(ui::DeviceFormFactor form_factor,
                                         bool is_foldable);
  // Returns whether the given Android form factor uses the Glic side panel
  // instead of the bottom sheet. Callers must also check that the side panel
  // is enabled (kGlicAndroidSidePanel and AndroidSidePanelEnabledFn). Desktop
  // always does; tablets only with kGlicAndroidTablet. Foldables never do in
  // either posture.
  // TODO(crbug.com/519677400): Let foldables use the side panel once Glic can
  // switch containers when the device folds or unfolds.
  static bool IsAndroidSidePanelFormFactor(ui::DeviceFormFactor form_factor,
                                           bool is_foldable);
  // Returns whether kGlicVoice is enabled and `form_factor` is a phone or
  // tablet, which covers foldables in either posture. Voice stays off on
  // desktop, TV, automotive, and XR, and checks kGlicVoice only for allowed
  // form factors so other devices never activate a GlicVoice study.
  static bool IsGlicVoiceEnabledForFormFactor(ui::DeviceFormFactor form_factor);
  // Same as above for ui::GetDeviceFormFactor(). Backs
  // GlicEnabling.isVoiceEnabled() in Java.
  static bool IsGlicVoiceEnabled();
#endif  // BUILDFLAG(IS_ANDROID)
  bool IsLocaleEnabled() const { return locale_enablement_.value_or(true); }
  // Note that country checks are executed along profile-level checks because
  // country information may not be ready at startup and can change.
  bool IsCountryEnabled();
  // Same as IsCountryEnabled(), but for users who cannot use adult features
  // (e.g. minors).
  bool IsCountryEnabledForMinorAccounts();
  // Whether Auto Browse settings should show the country variant of the
  // "things to consider" disclosure. Controlled by
  // kGlicWebActuationDisclosureCountryVariant.
  bool ShouldUseWebActuationDisclosureCountryVariant() const;

  void UpdateStateForTesting(
      std::unique_ptr<GlicEnablingDelegate> new_delegate);

 private:
  using CountryEvaluator = bool (*)(std::string_view permanent_country,
                                    std::string_view session_country);

  // Shared implementation of IsCountryEnabled() and
  // IsCountryEnabledForMinorAccounts(). Once `is_enabled` becomes true it
  // remains true. Otherwise `evaluate` is re-run only when the current
  // countries differ from `last_checked`.
  bool IsCountryEnabledImpl(
      CountryEvaluator evaluate,
      bool& is_enabled,
      std::optional<LastCheckedCountries>& last_checked_countries);

  std::unique_ptr<GlicEnablingDelegate> delegate_;
  std::optional<bool> locale_enablement_;
  bool is_country_enabled_ = false;
  std::optional<LastCheckedCountries> last_checked_countries_;
  bool is_country_enabled_for_minor_accounts_ = false;
  std::optional<LastCheckedCountries>
      last_checked_countries_for_minor_accounts_;
};

// LINT.IfChange(RequiredExperimentalOptIn)
enum class RequiredExperimentalOptIn {
  kGlic = 0,
  kActuation = 1,
  kExperimental = 2,
  kNotNeeded = 3,
  kMaxValue = kNotNeeded,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicRequiredExperimentalOptIn)

// Why experimental triggering isn't ready, i.e. why
// GlicEnabling::GetExperimentalTriggeringState() isn't kReady. Logged to the
// actor journal and UMA.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ExperimentalTriggeringNotReadyReason)
enum class ExperimentalTriggeringNotReadyReason {
  kNone = 0,
  kGlicNotEnabled = 1,
  kFeatureDisabled = 2,
  kDisabledBySparkPolicy = 3,
  kCannotActOnWeb = 4,
  kMissingGlicOptIn = 5,
  kMissingActuationOptIn = 6,
  kMissingExperimentalOptIn = 7,
  kMaxValue = kMissingExperimentalOptIn,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicExperimentalTriggeringNotReadyReason)

// Transitions between persisted GlicExperimentalTriggeringState values.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ExperimentalTriggeringStateTransition)
enum class ExperimentalTriggeringStateTransition {
  kUnavailableToNeedsOptIn = 0,
  kUnavailableToReady = 1,
  kNeedsOptInToUnavailable = 2,
  kNeedsOptInToReady = 3,
  kReadyToUnavailable = 4,
  kReadyToNeedsOptIn = 5,
  kMaxValue = kReadyToNeedsOptIn,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicExperimentalTriggeringStateTransition)

// Returns true if any Glic entry point (such as the tab strip button or the
// OS-level shortcut) is enabled in settings.
bool IsAnyEntryPointEnabled(Profile* profile);

// Sets the state of Glic entry points for testing.
void SetAnyEntryPointEnabledForTesting(Profile* profile, bool is_enabled);

// This class provides a central location for checking if Glic is enabled. It
// allows for future expansion to include other ways the feature may be disabled
// such as based on user preferences or system settings.
//
// There are multiple notions of "enabled". The highest level is
// IsEnabledByGlobalCriteria which controls whether any global-Glic
// infrastructure is created. It checks the feature flag, locale, and
// system requirements (country checks are executed later, along profile-level
// checks). If these criteria are not met, nothing Glic-related should be
// created.
//
// If the above checks pass, various global objects are created as well as a
// GlicKeyedService for each "eligible" profile. Eligible profiles exclude
// incognito, guest mode, system profile, etc. i.e. include only real user
// profiles. An eligible profile will create various Glic decorations and views
// for the profile's browser windows, regardless of whether Glic is actually
// "enabled" for the given profile. If disabled, those decorations should remain
// inert.  The GlicKeyedService is created for all eligible profiles so it can
// listen for changes to prefs which control the per-profile Glic-Enabled state.
//
// Finally, an eligible profile may be Glic-Enabled, in which case the Glic UI
// is visible and usable by the user. A profile's enablement state can change at
// runtime, so Glic entry points should depend on this state.
class GlicEnabling final : public signin::IdentityManager::Observer,
                           public subscription_eligibility::
                               SubscriptionEligibilityService::Observer {
 public:
  enum class EnablementMetricsPhase { kStartup, kSteadyState };

  // Version of the Glic experimental triggering protocol implemented by this
  // client. `GetExperimentalTriggeringVersion()` returns this value when
  // experimental triggering is available (or `std::nullopt` when unavailable).
  static constexpr int kExperimentalTriggeringProtocolVersion = 1;

  // Returns whether the global Glic feature is enabled for Chrome. This status
  // will not change at runtime.
  static bool IsEnabledByGlobalCriteria();

  // Unified helper methods for checking enterprise account and device/browser
  // management state.
  static bool IsBrowserManaged(Profile* profile);
  static bool IsDeviceManaged();
  static bool IsAccountDataProtected(Profile* profile);
  static signin::Tribool IsAccountManaged(Profile* profile);
  static bool IsEnterpriseAccount(Profile* profile);

  // Returns whether the account capability permits using Glic features that are
  // available only to adult users.
  static bool CanUseAdultFeatures(const AccountCapabilities& capabilities);

  // Profile-level eligibility outcome for the Android native FRE.
  enum class NativeFreProfileEligibility {
    kEligible,
    kSignedOut,
    kSignInError,
    kNotReadyOther,
    kIneligibleOrDisabled,
  };

  // Returns whether `profile` is eligible for the Android native FRE, or the
  // reason it is not eligible.
  static NativeFreProfileEligibility GetNativeFreProfileEligibility(
      Profile* profile);

  // Returns whether `profile` is eligible for the Android native FRE.
  static bool IsProfileEligibleForNativeFre(Profile* profile);

  // Returns whether the OS version is supported.
  static bool IsOsVersionSupported();
  // Returns whether system requirements (like RAM and Chromebook hardware) are
  // met.
  static bool IsSystemRequirementMet();
  // Checks whether this client is likely a dogfooder, taking the ignore dogfood
  // feature into account.
  static bool IsLikelyDogfoodClient();

#if BUILDFLAG(IS_CHROMEOS)
  // Returns whether `profile` belongs to a ChromeOS regular or child user
  // session. Returns false if `profile` is null, belongs to a guest, managed
  // guest or kiosk session, or has no signed-in user.
  static bool IsChromeOSProfileEligible(Profile* profile);
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Returns true if a profile is eligible for Glic. Some profiles - such as
  // incognito, guest, system profile, etc. - are never eligible. An eligible
  // profile is one where Glic could potentially be enabled, regardless of
  // whether it is currently enabled or not.
  //
  // NOTE: This only represents static structural suitability (i.e., the client
  // device is globally capable and the profile type is suitable). It does NOT
  // check active user account status (such as sign-in state or GAIA account
  // capabilities).
  //
  // This is a foundational, static check that does not change at runtime. It
  // controls whether Glic infrastructure (e.g., `GlicKeyedService`, UI
  // controllers) is created for the profile.
  //
  // Always returns false if `IsEnabledByGlobalCriteria()` is off.
  static bool IsProfileEligible(Profile* profile);

  // Returns true if the profile is technically ineligible due to global
  // criteria but the entry point remains anchored because the user has
  // onboarded previously.
  static bool IsAnchoredButIneligible(bool global_criteria_met, bool consented);

  // This is a convenience method for code outside of //chrome/browser/glic.
  // Code inside should use instance method IsAllowed() instead.
  static bool IsEnabledForProfile(Profile* profile);

  // Evaluates whether the GiC opt-in should be shown during the First Run
  // Experience. Unlike `IsEnabledForProfile`, this method does not rely on
  // the standard country determination methods, nor does it query
  // `IdentityManager` directly. The caller is responsible for resolving the
  // country data and account capabilities and providing them as arguments.
  //
  // Certain users may not be eligible for the GiC opt-in in Chrome First Run
  // (e.g. U18).
  static bool IsEnabledForFirstRunProfile(Profile* profile,
                                          std::string_view permanent_country,
                                          std::string_view session_country,
                                          const AccountInfo& account_info);

  // Returns true if the device is running in retail demo mode on Android
  // Desktop.
  static bool IsRetailDemoModeDesktop();

  // Returns true if the user was previously determined to be ineligible for
  // Glic.
  static bool WasPreviouslyNotAllowed(Profile* profile);

  // Returns true if the profile has completed the FRE.
  static bool HasConsentedForProfile(Profile* profile);

  // Registers the synthetic trial for default hotkey scope
  // ("GlicHotkeyDefaultScope") based on the `prefs::kGlicDefaultHotkeyScope`
  // local state pref if `kGlicHotkeyLocalScope` feature is enabled and the
  // given profile has completed the First Run Experience (FRE).
  static void RegisterDefaultHotkeyScopeSyntheticTrial(Profile* profile);

  // Returns true if the given profile has Glic enabled and has completed the
  // FRE. True implies that IsEnabledByGlobalCriteria(),
  // IsProfileEligible(profile), and IsEnabledForProfile(profile) are also true.
  // This value can change at runtime.
  static bool IsEnabledAndConsentForProfile(Profile* profile);

  // Returns true if the given profile was shown the FRE but did not complete
  // it. This value can change at runtime.
  static bool DidDismissForProfile(Profile* profile);

  // Whether or not the profile is currently ready for Glic. This means no
  // additional steps must be taken before opening Glic.
  static bool IsReadyForProfile(Profile* profile);

  // Same as IsReadyForProfile, but returns a more detailed state.
  static mojom::ProfileReadyState GetProfileReadyState(Profile* profile);

  // Returns the provider change that a relaunch would apply to `profile`. Can
  // change at runtime. Always `kNone` unless `kGeicProviderChangePrompt` is
  // enabled.
  //
  // Doesn't consider whether `profile` is eligible for Glic, before or after
  // the relaunch: the provider is latched regardless of eligibility, and
  // enablement is computed for the latched provider, so it can't tell whether
  // the profile would be eligible under the new one. Callers decide whether to
  // act on the change.
  static GlicProviderChange GetPendingProviderChange(Profile* profile);

  // If Glic has recovered to a ready state since the last check, logs the
  // previous unhealthy state as a recovery outcome on user interaction.
  void MaybeRecordRecoveryOnInteraction();

  // Whether the profile is in the Glic tiered rollout population.
  static bool IsEligibleForGlicTieredRollout(Profile* profile);

  // Whether Glic would be enabled for `profile` if it were latched to
  // `provider`, using that provider's checks instead of the latched one's. Like
  // `ProfileEnablement::IsEnabled()`, it doesn't consider FRE consent.
  static bool IsEnabledForProvider(Profile* profile, GlicProvider provider);

  // Whether `profile` can switch to a provider other than its current one (see
  // `GlicProviderSpec::CanSwitchToProvider()`) and would be enabled for it
  // after the relaunch (see `IsEnabledForProvider()`).
  static bool CanSwitchToEligibleProvider(Profile* profile);

  // Whether the Settings page shows the control to switch providers. Can change
  // at runtime.
  static bool ShouldShowProviderSwitcherInSettings(Profile* profile);

  // Whether the glic internals page is enabled.
  static bool IsInternalsWebUIEnabled(Profile* profile);

  // The settings page is shown when:
  // * Flags are enabled
  // * The profile is eligible (regular, non-incognito, non-guest, etc.)
  // * The profile has model execution privileges
  // * The profile has completed the first run experience
  static bool ShouldShowSettingsPage(Profile* profile);

  // Whether Auto Browse settings should show the country variant of the "things
  // to consider" disclosure. Controlled by
  // `features::kGlicWebActuationDisclosureCountryVariant`.
  static bool ShouldUseWebActuationDisclosureCountryVariant();

  // The Glic Button is shown when:
  // * Glic is enabled for the client and profile
  // * OR the user has lost access for a reason that may be recoverable.
  static bool ShouldShowGlicButton(Profile* profile);

  // Whether the PDF viewer's summarize button and its API are enabled for the
  // profile. This includes the kPdfGlicSummarize flag.
  static bool IsPdfSummarizeEnabled(Profile* profile);

  // Whether the tab web contents contextual menu item is enabled.
  static bool IsContextualMenuItemEnabled(Profile* profile,
                                          const std::u16string& selection_text);

  // Whether the text selection contextual menu item is enabled for the profile.
  static bool IsTextSelectionContextMenuEnabled(Profile* profile);

  // Whether the inline cue is enabled.
  static bool IsInlineCueEnabledForProfile(Profile* profile);

  // Returns true if Glic is enabled for the profile, the account is
  // non-enterprise (or for Glic dev), and the profile's provider supports
  // `GlicFeature::kShareImage` (e.g. disabled for Gemini Enterprise).
  static bool IsShareImageEnabledForProfile(Profile* profile);

  // Returns true if the profile can be launched from OS-level entry points
  // (the OS launcher and the OS-global hotkey): Glic is enabled and consented
  // for the profile (see IsEnabledAndConsentForProfile()), and its provider
  // supports `GlicFeature::kOsEntryPoints` (e.g. not Gemini Enterprise). This
  // value can change at runtime.
  static bool IsOsEntryPointEnabledForProfile(Profile* profile);

  // Whether live mode and the floaty window are supported for `profile`'s
  // provider (checks `GetGlicProviderSpec(profile).SupportsFeature(
  // GlicFeature::kLive)` only; unlike `IsShareImageEnabledForProfile()` and
  // `IsOsEntryPointEnabledForProfile()` above, this does not check
  // `IsEnabledForProfile()` or `EligibleForLive()`).
  static bool IsLiveAndFloatyEnabledForProfile(Profile* profile);

  struct ProfileEnablement {
    ProfileEnablement();
    ProfileEnablement(ProfileEnablement&&);
    ~ProfileEnablement();

    // These conditions are checked first and may prevent following checks from
    // occurring.
    bool feature_enabled : 1 = true;
    bool is_regular_profile : 1 = true;

    // These are checked separately, so may be present in various combinations.
    bool is_rolled_out : 1 = true;
    bool primary_account_is_capable : 1 = true;
    bool primary_account_is_fully_signed_in : 1 = true;
    // The profile is signed out, but kGlicShowForSignedOut is enabled, so the
    // GiC panel can be shown to show the sign-in promotion.
    bool primary_account_needs_signed_in : 1 = false;
    bool allowed_by_chrome_policy : 1 = true;
    bool allowed_by_remote_admin : 1 = true;
    bool allowed_by_remote_other : 1 = true;
    bool fre_is_consented : 1 = true;

    // Whether allowed by country filtering.
    bool allowed_by_country_filter : 1 = true;

    // Whether allowed by locale filtering.
    bool allowed_by_locale_filter : 1 = true;

    // Whether the Glic feature flag is enabled.
    bool feature_flag_enabled : 1 = true;

    // Whether system requirements (relevant to ChromeOS only) for Glic are
    // met.
    bool system_requirement_met : 1 = true;

    // Whether the OS version is supported.
    bool os_version_supported : 1 = true;

    // Whether the user has onboarded with this profile previously which keeps
    // Glic partially enabled to show error states instead of hiding the button.
    bool anchor_entrypoint_override_active : 1 = false;

    // Whether live (audio) functionality is allowed for this provider, flag,
    // and account type.
    bool live_allowed : 1 = true;

    // Whether share image functionality is allowed for this provider, flag,
    // and account type.
    bool share_image_allowed : 1 = true;

    // LINT.IfChange(FeatureDisabledReason)
    enum class FeatureDisabledReason {
      kFeatureFlagDisabled = 0,
      kCountryDisabled = 1,
      kLocaleDisabled = 2,
      kSystemRequirementNotMet = 3,
      kOsVersionNotSupported = 4,
      kMaxValue = kOsVersionNotSupported,
    };
    // LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicFeatureDisabledReason)

    // LINT.IfChange(GlicAnchoredDespiteEligibilityReason)
    enum class AnchoredDespiteEligibilityReason {
      kFeatureFlagDisabled = 0,
      kCountryDisabled = 1,
      kLocaleDisabled = 2,
      kSystemRequirementNotMet = 3,
      kOsVersionNotSupported = 4,
      kPrimaryAccountNotCapable = 5,
      kDisallowedByChromePolicy = 6,
      kDisallowedByRemoteAdmin = 7,
      kDisallowedByRemoteOther = 8,
      kNotRegularProfile = 9,
      kNotRolledOut = 10,
      kMaxValue = kNotRolledOut,
    };
    // LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicAnchoredDespiteEligibilityReason)

    enum class DisabledReason {
      kFeatureDisabled = 0,
      kNotRegularProfile = 1,
      kNotRolledOut = 2,
      kPrimaryAccountNotCapable = 3,
      kDisallowedByChromePolicy = 4,
      kDisallowedByRemoteAdmin = 5,
      kDisallowedByRemoteOther = 6,
      kMaxValue = kDisallowedByRemoteOther,
    };

    bool IsProfileEligible() const;

    // Returns true if Glic is fully enabled and allowed to run on this profile.
    // Unlike `GlicEnabling::IsProfileEligible()`, this is a dynamic check that
    // can change at runtime. It evaluates dynamic profile state such as whether
    // the user is signed in, active user account capabilities (e.g.,
    // GAIA/Gemini capabilities), rollout groups, enterprise policies, and
    // location filters.
    bool IsEnabled() const;

    bool IsEnabledAndConsented() const;

    bool ShouldShowSettingsPage() const;

    // Returns true if the Glic button/entrypoint should be dynamically visible
    // in the UI at the current moment.
    //
    // NOTE: This represents dynamic, runtime visibility, not static structural
    // capability. During window startup construction (such as in
    // `HorizontalTabStripRegionView` or `ToolbarView`), the parent view
    // container must be created if Glic could potentially become active
    // (meaning `GlicEnabling::IsProfileEligible()` is true, even if the user
    // starts signed out). Once the container is created, this method is used by
    // `GlicButtonController` to dynamically show or hide the button inside the
    // container at runtime (e.g., rendering it immediately after sign-in
    // completes).
    //
    // Always returns false if the Glic feature is disabled by feature flag,
    // enterprise admin policy, or if the user is not in the rollout group.
    bool ShouldShowGlicButton() const;

    // Returns true if the Glic button is kept visible via the onboarding anchor
    // override despite the profile failing an overridable eligibility check.
    bool ShouldShowAnchoredGlicButton() const;

    bool EligibleForLive() const;

    bool EligibleForShareImage() const;

    bool DisallowedByAdmin() const;
  };
  static ProfileEnablement EnablementForProfile(Profile* profile);

  static std::unique_ptr<GlicEnabling> CreateForTesting(
      Profile* profile,
      ProfileAttributesStorage* profile_attributes_storage);

  // `actor_policy_checker` may be null (e.g. if the actor framework is not
  // available for `profile`), in which case the profile is treated as unable to
  // act on the web. If non-null, it must outlive this object.
  GlicEnabling(base::PassKey<GlicKeyedService, GlicEnabling> pass_key,
               Profile* profile,
               ProfileAttributesStorage* profile_attributes_storage,
               GlicActorPolicyChecker* actor_policy_checker);
  ~GlicEnabling() override;

  // Returns true if the given profile is allowed to use Glic. This is the
  // primary check to determine if Glic can be opened at all (i.e. entrypoints
  // are available). Being "allowed" to use Glic means:
  //   * `IsProfileEligible()` returns true
  //   * the profile is signed in
  //   * can_use_model_execution is true
  //   * Glic is allowed by enterprise policy.
  // This value can change at runtime. If this returns false, all entry points
  // should be hidden or disabled and Glic is functionally disabled.
  //
  // Note that once a profile is allowed to run Glic, there are several more
  // requirements for actually using Glic (i.e. opening the UI and not being
  // blocked on an error state):
  //   * FRE has been passed. There is no way to permanently decline FRE, as
  //     it's only invoked on user interaction with Glic entry points.
  //   * Profile is not paused.
  // There are also settings that affect entry points:
  //   * The tab strip GlicButton can be unpinned in settings; this state is
  //     tracked by the `kGlicPinnedToTabstrip` preference.
  //   * The OS-level entry point can be disabled in settings; this state is
  //     tracked by the `kGlicLauncherEnabled` preference. It also cannot be
  //     enabled without FRE completion.
  // Many callsites do not care about all of these additional conditions.
  bool IsAllowed();

  // Returns true if the given profile has completed the FRE and false
  // otherwise.
  bool HasConsented() const;

  // Returns the status of the FRE the profile's provider uses (see
  // `GlicProviderSpec::GetFreStore()`).
  static prefs::FreStatus GetCompletedFre(Profile* profile);
  prefs::FreStatus GetCompletedFre() const;
  // Sets the status of the FRE the profile's provider uses (see
  // `GlicProviderSpec::GetFreStore()`). Statuses that FRE doesn't support are
  // ignored, e.g. the GEiC FRE can only be completed.
  void SetCompletedFre(prefs::FreStatus status);

  // Whether the Web Actuation Toggle (Auto Browse) should be shown in Settings.
  bool ShouldShowWebActuationToggle() const;

  // Whether the experimental triggering ("Gemini Spark") toggle should be shown
  // in Settings. Shared by the desktop and Android settings UIs.
  bool ShouldShowExperimentalTriggeringToggle() const;

  // Returns whether user enabled actuation on web.
  bool GetUserEnabledActuationOnWeb() const;
  // Returns true if the user enabled actuation on web pref is at its default
  // value.
  bool IsUserEnabledActuationOnWebDefault() const;
  // Returns true if the experimental triggering enabled pref is at its default
  // value.
  bool IsExperimentalTriggeringEnabledDefault() const;
  // Returns true if the experimental triggering enabled pref is user
  // controlled.
  bool IsExperimentalTriggeringUserControlled() const;
  // Sets whether user enabled actuation on web.
  void SetUserEnabledActuationOnWeb(bool enabled);

  // Returns whether experimental triggering is enabled. This only checks the
  // experimental triggering value, for a complete opt-in check, use
  // `IsExperimentalTriggeringFullyOptedIn()`.
  bool GetExperimentalTriggeringEnabled() const;

  // Sets whether experimental triggering is enabled.
  void SetExperimentalTriggeringEnabled(bool enabled);

  // Returns the state of experimental triggering. This is reported to other
  // devices via Sync, and is kUnavailable whenever the profile is not allowed
  // to act on the web (see GlicActorPolicyChecker::CanActOnWeb()).
  syncer::DeviceInfo::GlicExperimentalTriggeringState
  GetExperimentalTriggeringState() const;

  // Returns why `GetExperimentalTriggeringState()` is not `kReady` (or `kNone`
  // when ready).
  ExperimentalTriggeringNotReadyReason GetExperimentalTriggeringNotReadyReason()
      const;

  // Returns the capabilities supported for Glic experimental triggering, or
  // an empty set if unavailable.
  base::flat_set<std::string> GetExperimentalTriggeringCapabilities() const;

  // Returns the version of the Glic experimental triggering protocol
  // supported by the current client, or std::nullopt if unavailable.
  std::optional<int> GetExperimentalTriggeringVersion() const;

  // Returns the experimental triggering info to publish to Sync DeviceInfo, or
  // `NotReady` when startup dependencies are still initializing so Sync
  // preserves the previously restored state.
  syncer::DeviceInfo::GlicExperimentalTriggeringInfo::StatusOrInfo
  GetExperimentalTriggeringSyncInfo() const;

  // Returns the required opt-in state for experimental triggering.
  RequiredExperimentalOptIn GetRequiredExperimentalOptIn() const;

  // Checks if startup metrics have already been recorded, and if not, records
  // them.
  void MaybeRecordStartupMetrics();

  static void RecordSteadyStateMetrics(Profile* profile,
                                       const ProfileEnablement& enablement);

  static void RecordProfileEnablementMetricsForTesting(
      Profile* profile,
      EnablementMetricsPhase phase,
      const ProfileEnablement& enablement);

  // Records startup metrics related to profile ineligibility. Should only be
  // called once per profile.
  static void RecordProfileIneligibilityMetricsAtStartup(Profile* profile);

  // The user status fetcher only exists if `features::kGlicUserStatusCheck` is
  // enabled and the profile's provider requires Gemini account eligibility, or
  // the profile can switch between Gemini providers.
  bool HasUserStatusFetcherForTesting() const {
    return !!glic_user_status_fetcher_;
  }

  void SetGlicUserStatusUrlForTest(const GURL& test_url) {
    CHECK(glic_user_status_fetcher_);
    glic_user_status_fetcher_->SetGlicUserStatusUrlForTest(test_url);
  }

  void SetUserStatusFetchOverrideForTest(
      GlicUserStatusFetcher::FetchOverrideCallback fetch_override) {
    CHECK(glic_user_status_fetcher_);
    glic_user_status_fetcher_->SetFetchOverrideForTest(
        std::move(fetch_override));
  }

  // Updates the user status when information suggests that it might have
  // changed recently. This is internally debounced to avoid excessive
  // requests, for signals that might be received multiple times. Does nothing
  // if there is no user status fetcher.
  void UpdateUserStatusWithThrottling() {
    if (glic_user_status_fetcher_) {
      glic_user_status_fetcher_->UpdateUserStatusWithThrottling();
    }
  }

  // RAII helper to temporarily bypass enablement checks during a test, and
  // restore the previous state upon destruction.
  class ScopedBypassEnablementChecksForTesting {
   public:
    ScopedBypassEnablementChecksForTesting();
    ~ScopedBypassEnablementChecksForTesting();
    ScopedBypassEnablementChecksForTesting(
        const ScopedBypassEnablementChecksForTesting&) = delete;
    ScopedBypassEnablementChecksForTesting& operator=(
        const ScopedBypassEnablementChecksForTesting&) = delete;

   private:
    base::AutoReset<bool> auto_reset_;
  };

  // Test-only method to bypass system requirement checks.
  static void SetSystemRequirementMetForTesting(std::optional<bool> met);

  // This is called anytime IsAllowed() might return a different value.
  using EnableChangedCallback = base::RepeatingClosure;
  base::CallbackListSubscription RegisterAllowedChanged(
      EnableChangedCallback callback);

  using ConsentChangedCallback = base::RepeatingClosure;
  base::CallbackListSubscription RegisterOnConsentChanged(
      ConsentChangedCallback callback);

  using UserEnabledActuationOnWebChangedCallback = base::RepeatingClosure;
  base::CallbackListSubscription RegisterOnUserEnabledActuationOnWebChanged(
      UserEnabledActuationOnWebChangedCallback callback);

  using ExperimentalTriggeringEnabledChangedCallback = base::RepeatingClosure;
  base::CallbackListSubscription RegisterOnExperimentalTriggeringEnabledChanged(
      ExperimentalTriggeringEnabledChangedCallback callback);

  // Called when `GetExperimentalTriggeringState()` or
  // `GetExperimentalTriggeringCapabilities()` might return a different value,
  // or when `GetExperimentalTriggeringSyncInfo()` transitions out of
  // `NotReady` to an authoritative `kUnavailable` state.
  using ExperimentalTriggeringStateChangedCallback = base::RepeatingClosure;
  base::CallbackListSubscription RegisterOnExperimentalTriggeringStateChanged(
      ExperimentalTriggeringStateChangedCallback callback);

  // This is called anytime ShouldShowSettingsPage() might return a different
  // value.
  using ShowSettingsPageChangedCallback = base::RepeatingClosure;
  base::CallbackListSubscription RegisterOnShowSettingsPageChanged(
      ShowSettingsPageChangedCallback callback);

  using ProfileReadyStateChangedCallback = base::RepeatingClosure;
  base::CallbackListSubscription RegisterProfileReadyStateChanged(
      ProfileReadyStateChangedCallback callback);

 private:
  void OnGlicSettingsPolicyChanged();
  void OnUserEnabledActuationOnWebChanged();
  void OnExperimentalTriggeringEnabledChanged();
  void OnActOnWebCapabilityChanged(bool can_act_on_web);
  std::pair<syncer::DeviceInfo::GlicExperimentalTriggeringState,
            ExperimentalTriggeringNotReadyReason>
  ComputeExperimentalTriggeringState() const;
  // Returns whether `reason` represents an authoritative (non-transient)
  // unavailable state rather than a startup race.
  bool IsExperimentalTriggeringUnavailableAuthoritative(
      ExperimentalTriggeringNotReadyReason reason) const;
  void MaybeNotifyExperimentalTriggeringStateChanged();

  // IdentityManagerObserver:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

  // subscription_eligibility::SubscriptionEligibilityService::Observer:
  void OnAiSubscriptionTierUpdated(int32_t new_subscription_tier) override;
  void OnSubscriptionBenefitsUpdated(
      const base::flat_set<std::string>& subscription_benefits) override;

  // Detects changes to capabilities.
  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override;
  void OnExtendedAccountInfoRemoved(const AccountInfo& info) override;
  void OnRefreshTokensLoaded() override;
  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override;

  // Detects potential changes to tiered rollout status.
  void OnTieredRolloutStatusMaybeChanged();

  // Detects paused state.
  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override;

  void UpdateEnabledStatus();
  void UpdateConsentStatus();

  void MaybeNotifyProfileReadyStateChanged();

  static void RecordProfileEnablementMetrics(
      Profile* profile,
      EnablementMetricsPhase phase,
      const ProfileEnablement& enablement);

  bool recorded_startup_metrics_ = false;

  const raw_ref<const GlicProviderSpec> provider_spec_;
  raw_ptr<Profile> profile_;
  raw_ptr<ProfileAttributesStorage> profile_attributes_storage_;
  // Owned by the GlicKeyedService, which also owns this object. May be null.
  raw_ptr<GlicActorPolicyChecker> actor_policy_checker_;
  base::CallbackListSubscription act_on_web_capability_subscription_;
  using EnableChangedCallbackList = base::RepeatingCallbackList<void()>;
  EnableChangedCallbackList enable_changed_callback_list_;
  using OnConsentChangeCallbackList = base::RepeatingCallbackList<void()>;
  OnConsentChangeCallbackList consent_changed_callback_list_;
  using UserEnabledActuationOnWebChangedCallbackList =
      base::RepeatingCallbackList<void()>;
  UserEnabledActuationOnWebChangedCallbackList
      user_enabled_actuation_on_web_changed_callback_list_;
  using ExperimentalTriggeringEnabledChangedCallbackList =
      base::RepeatingCallbackList<void()>;
  ExperimentalTriggeringEnabledChangedCallbackList
      experimental_triggering_enabled_changed_callback_list_;
  using ExperimentalTriggeringStateChangedCallbackList =
      base::RepeatingCallbackList<void()>;
  ExperimentalTriggeringStateChangedCallbackList
      experimental_triggering_state_changed_callback_list_;
  using OnShowSettingsPageChangeCallbackList =
      base::RepeatingCallbackList<void()>;
  OnShowSettingsPageChangeCallbackList
      show_settings_page_changed_callback_list_;
  using ProfileReadyStateChangedCallbackList =
      base::RepeatingCallbackList<void()>;
  ProfileReadyStateChangedCallbackList
      profile_ready_state_changed_callback_list_;
  class StartupSignalObserver;
  PrefChangeRegistrar pref_registrar_;
  std::unique_ptr<GlicUserStatusFetcher> glic_user_status_fetcher_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::ScopedObservation<
      subscription_eligibility::SubscriptionEligibilityService,
      subscription_eligibility::SubscriptionEligibilityService::Observer>
      subscription_eligibility_service_observation_{this};
  std::unique_ptr<StartupSignalObserver> startup_signal_observer_;
  CoreAccountId last_primary_account_id_;
  std::optional<std::pair<syncer::DeviceInfo::GlicExperimentalTriggeringState,
                          ExperimentalTriggeringNotReadyReason>>
      last_experimental_triggering_state_;
  // Whether `last_experimental_triggering_state_` was authoritative (i.e.
  // published to Sync rather than returning `NotReady`). Used to ensure a
  // transition from `NotReady` to an authoritative `kUnavailable` triggers a
  // Sync DeviceInfo refresh.
  bool last_experimental_triggering_is_authoritative_ = false;
  // The experimental triggering capabilities as of the last
  // `ExperimentalTriggeringStateChangedCallback` notification. Observers are
  // notified when either the state or the capabilities change.
  base::flat_set<std::string> last_experimental_triggering_capabilities_;
  mojom::ProfileReadyState last_profile_ready_state_;
#if BUILDFLAG(IS_ANDROID)
  // Tracks the "background_actuation" capability. Only created while
  // `GlicFeature::kExperimentalTriggering` is supported and
  // `kGlicBackgroundActuation` is enabled.
  std::unique_ptr<BackgroundActuationCapability>
      background_actuation_capability_;
#endif  // BUILDFLAG(IS_ANDROID)
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_PUBLIC_GLIC_ENABLING_H_
