# Supervised User Component

Supervised User is a multiprocess [layered
component](https://www.chromium.org/developers/design-documents/layered-components-design/)
that implements cross-platform parental controls, URL filtering, web approvals,
supervision state management, and Kids Management API networking across Chrome
(Desktop, Android, ChromeOS, iOS) and shared interstitial resources used by
Android WebView.

This document describes how the main services fit together. For the map of
the directories in this product area, see [AGENTS.md](AGENTS.md). For the
threat model, see [SECURITY.md](SECURITY.md). Per-class rules live in the
headers in [`core/browser/`](core/browser).

## Directory Structure

- [`core/common/`](core/common): Feature flags, pref names, and constants
  shared by the browser and the renderer.
- [`core/browser/`](core/browser): Keyed services, URL filtering,
  interstitials, approvals, and the Kids Management API fetchers.
- [`core/browser/android/`](core/browser/android): Native side of Android
  device parental controls.
- [`core/browser/proto/`](core/browser/proto): Protos for the Kids Management
  API and Parent Access.
- [`core/browser/resources/`](core/browser/resources): Resources for the
  blocking interstitials, also used by Android WebView.
- [`android/`](android): Java side of Android device parental controls, and
  its Robolectric tests.
- [`test_support/`](test_support): Shared fakes and mocks for tests.

`core/` must not depend on `content/`, `chrome/`, or `ios/` (enforced by
[DEPS](DEPS)). Embedders and other directories of this product area are listed
in [AGENTS.md](AGENTS.md).

## Architecture

```
  Family Link (Account-Scoped)                 Device Parental Controls (OS-Scoped)
  ────────────────────────────                 ────────────────────────────────────
  IdentityManager / AccountCapabilities        OS Content Filters (Android JNI / NoOp)
         │                                                    │
         ├────────────────────────┐                           ▼
         ▼                        ▼                    DeviceParentalControls (singleton)
  ChildAccountService     ListFamilyMembersService            │
    (updates supervision    (updates custodian                ├────────────────┐
     & SafeSearch prefs)     prefs via ProtoFetcher)          │                │
         │                                                    ▼                ▼
         ▼                                             SupervisedUser   DeviceParentalControls
  FamilyLinkSettingsService ─────────────────────────► PrefStore        UrlFilter (no OAuth)
    (Sync + local store)                               (merges FL +            │
         │                                              DPC into Prefs)        │
         ▼                                                                     │
  FamilyLinkUrlFilter ────────────────────────────────────────┬────────────────┘
                                                              ▼
  SupervisedUserService                          SupervisedUserUrlFilteringService
    (Custodians, Incognito,                        (Single facade; aggregates & routes
     RemoteWebApprovalsManager)                     results + InterstitialMode)
         │                                                    │
         └────────────────────────┬───────────────────────────┘
                                  ▼
                       SupervisedUserInterstitial
                         ├──► Remote approvals: RemoteWebApprovalsManager ──► ProtoFetcher
                         └──► Local approvals:  WebContentHandler (embedder UI/OS)
                                                    └──► FamilyLinkSettingsService
```

### Supervision Sources

Two independent sources can supervise a profile:

- **Family Link (account-scoped):** Comes from the signed-in Google account.
  [`ChildAccountService`](core/browser/child_account_service.h) derives the
  supervision state from the account's capabilities.
  [`FamilyLinkSettingsService`](core/browser/family_link_settings_service.h)
  holds the parent's settings, synced through Sync, and
  [`ListFamilyMembersService`](core/browser/list_family_members_service.h)
  fetches the custodians.
  [`SupervisedUserService`](core/browser/supervised_user_service.h) handles
  the rest of the account-scoped lifecycle, such as remote web approvals.
- **Device Parental Controls (device-scoped):**
  [`DeviceParentalControls`](core/browser/device_parental_controls.h) reports
  restrictions set in the operating system (currently on Android). It needs no
  Google account, Sync, or custodian, and all profiles share it.

Supervision reaches the rest of the browser through:

- [`SupervisedUserPrefStore`](core/browser/supervised_user_pref_store.h),
  which maps both sources onto prefs that other components read (for example
  incognito availability and SafeSearch). Mandatory policy outranks it.
- [`SupervisedUserContentSettingsProvider`](core/browser/supervised_user_content_settings_provider.h),
  which maps Family Link settings onto site permissions.
- [`SupervisedUserUrlFilteringService`](core/browser/supervised_user_url_filtering_service.h),
  which decides which URLs load.

### URL Filtering

`SupervisedUserUrlFilteringService` is the single entry point for URL
filtering decisions. It asks one filter per source:
[`DeviceParentalControlsUrlFilter`](core/browser/device_parental_controls_url_filter.h)
checks URLs against Safe Sites without end-user credentials, and
[`FamilyLinkUrlFilter`](core/browser/family_link_url_filter.h) applies the
parent's allow and block lists, then Safe Sites. The service stops at the first
filter that blocks, so that filter's `InterstitialMode` reaches the caller.

### Approvals

A blocked page shows a
[`SupervisedUserInterstitial`](core/browser/supervised_user_interstitial.h).
Only Family Link blocks (`InterstitialMode::kParentalReviewInterstitial`) offer
approvals, because only Family Link has a parent. Device Parental Controls
blocks show a page with a "Learn more" link instead.

- **Remote approvals:**
  [`RemoteWebApprovalsManager`](core/browser/remote_web_approvals_manager.h)
  sends a request to the parent, whose decision arrives through Sync.
- **Local approvals:** The embedder's
  [`WebContentHandler`](core/browser/web_content_handler.h) runs the
  platform's in-person approval flow. Every implementation must end in
  `WebContentHandler::OnLocalApprovalRequestCompleted()`.
