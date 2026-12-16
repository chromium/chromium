# Reader Mode (`chrome/browser/reader_mode`)

Reader Mode shows a simplified copy of a page at a `chrome-distiller://` URL.
The shared distiller and viewer code lives in `components/web_distiller/`. This
directory holds the Chrome native glue for every platform. Platform UI lives in
subdirectories: `android/` owns the Android UI (see
[android/AGENTS.md](android/AGENTS.md)), and other platforms would get their own
subdirectory here.

## Viewer URLs

- `url_utils::GetDistillerViewUrlFromUrl()` builds the host as
  `<uuid>_<sha256hex(original url)>`. `IsDistilledPage()` recomputes the hash
  from the `url` query parameter and rejects any other host, so a hand-built
  host such as `chrome-distiller://test/` shows the error page. In native code
  and browser tests, build viewer URLs with `GetDistillerViewUrlFromUrl()` or go
  through `DistillCurrentPageAndViewIfSuccessful()`.
- Session restore and Android tab state save viewer URLs across restarts
  (recently closed tabs, sync, and history drop them). After a restart, the
  renderer checks them again in `DistillerJsRenderFrameObserver` with
  `IsDistilledPage()`. Keep the host hash a stable function of the original
  URL. Do not switch to a per-process key (for example an HMAC) without
  migrating that check and handling URLs saved before the restart.

## Lifetimes

- `RegisterViewerSource()` (`profile_utils.cc`) adds one
  `WebDistillerViewerSource` per profile with `content::URLDataSource::Add()`.
  The source outlives the profile's `KeyedService`s. Its
  `web_distiller_service_` points at `LazyReaderModeService`, which is Profile
  user data and looks up `ReaderModeServiceFactory` on every call. That is the
  allowed pattern.
- Do not store a `KeyedService` `raw_ptr` or per-tab state on
  `WebDistillerViewerSource`. Keep per-request state in
  `WebDistillerViewerSource::RequestViewerHandle` and per-tab state in a
  `WebContentsUserData`, as `ViewerWebContentsObserver` does.

## Naming

- Name shared and Android page-check code, flags, and histograms after
  eligibility, not after the UI that reacts to it or one heuristic. Follow
  `ReaderModeEligibilityTabHelper`, `web_distiller::EligibilityDecider`,
  `kReaderModeEligibilityDecider`, and `DomDistiller.Android.Eligibility.*`. Do
  not use "triggering" or heuristic names in new identifiers. Leave the existing
  `GetDistillerTriggeringScript()` as is.
