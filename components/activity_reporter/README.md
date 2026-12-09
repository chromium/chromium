`activity_reporter` is responsible for reporting when the browser (or other
embedder) is actively used to the browser's vendor. This enables the vendor to
count the number of active users of the browser.

Historically, this data was reported only through the updater: the browser would
signal the updater that it had been used, and when the updater next checked for
updates, it would tell the update server whether or not the browser had been
actively used. This report happens regardless of usage-stat opt-in, in a
de-identified and privacy-preserving way.

`activity_reporter` re-implements that same function, but separate from the
updater, to better isolate functionality. It may be disabled by the
`report_activity=false` GN arg.

`activity_reporter` is never built on ChromeOS. Its `BUILD.gn` asserts
`!is_chromeos`, and `BrowserProcess::activity_reporter()` and its callers in
`//chrome` are compiled out with `!is_chromeos` / `!BUILDFLAG(IS_CHROMEOS)`, so
that activity reporting cannot be accidentally enabled there.

The [update protocol documentation](//docs/updater/protocol_4.md) describes the
transmitted information and deduplication algorithm in more detail.

## Ping Freshness

When the `ActivityReporterPingFreshnessRotation` feature is enabled (it is
disabled by default), the activity reporter checks the `ping_freshness` value of
each app id in a report's update check. If any value has reached its max age, or
if the time it was written is unknown or in the future, the reporter replaces
the `ping_freshness` value of every activity app id that has one. Rotating them
together keeps an old value from being sent alongside a new one and linking a
client's reports across a rotation when update checks don't complete. The
feature's `PingFreshnessRotationMaxAge` parameter sets the max age: 53 hours by
default (`update_client::kPingFreshnessMaxAge`), clamped to between 24 hours and
28 days. The `ActivityReporter.PingFreshness*` histograms describe only the
value of `kChromeActivityId`, and are recorded only for update checks that
include it.

## Custom Tabs

Every platform that builds the activity reporter reports active use under
`kChromeActivityId`. On Android, when the `ActivityReporterCustomTabAppId`
feature is enabled, the reporter also reports each use under a second app id:
`kCustomTabActivityId` while a custom tab (a Custom Tab, including ones Chrome
opens itself such as info pages and the media viewer, a Trusted Web Activity, or
an Auth Tab) is in the foreground, else `kBrowserActivityId` (the tabbed
browser, WebAPKs, webapps, DevTools, and every other activity type). The update
server can then count custom tab users and browser users, and
`kChromeActivityId` still counts all users. Each app id is throttled and
deduplicated on its own: using both the browser and a custom tab on the same day
counts as one active user of each of the three app ids. A single update check
carries every app id that is due. The feature is disabled by default, so that a
Finch experiment controls the rollout; with it on or off, `kChromeActivityId` is
reported at the same times.

Callers of `ReportActive()` don't say which app was used: on each call, the
reporter runs the `custom_tab_in_foreground_provider` callback that its embedder
passed to `CreateActivityReporter()`. Embedders without custom tabs pass a null
callback (enforced by a `CHECK` outside Android). Android calls
`ReportActive()` when it closes a UMA log or ends a foreground session, before
switching to the next activity type, so each session reports its own activity.
Use can still go uncounted if the process is killed before its session ends, or
if a report on a new calendar day is throttled within 5 hours of the previous
report for the same app id.

## Incognito Mode and Privacy

### Interaction with Incognito Browsing
`activity_reporter` operates as a process-wide, browser-level service
(`g_browser_process->activity_reporter()`) rather than a per-profile service.
User engagement is detected globally across all browser windows by session
duration trackers (`DesktopSessionDurationTracker` on desktop,
`UmaSessionStats` on Android) observing raw user inputs (keyboard, mouse,
touch).

As a result:
* Active user input inside an Incognito window triggers `ReportActive()` just
  as it would in a normal browsing window.
* The reporter is unaware of whether the user is browsing in normal, Guest, or
  Incognito mode. The transmitted payload only reports that the browser was used
  (and on Android, with `ActivityReporterCustomTabAppId` enabled, whether it was
  the browser or a custom tab). It contains no profile attributes, URLs, tabs,
  identity of the app that opened a custom tab, or indicators of Incognito
  usage.
* Network requests use the system network context
  (`SystemNetworkContextManager`) with cookies explicitly disabled.

### Persistence Implementation
`activity_reporter` does not touch profile directories or profile preferences
(`Profile::GetPrefs()`). Instead:
* All persisted state—specifically the `DateLastActive` and
  `DateLastRollCall` dates, the ping freshness value, and the time the value
  was written, all managed by `update_client::PersistedData`—is stored
  exclusively in `Local State` (`g_browser_process->local_state()`), located at
  the root of the User Data Directory.
* The pending `Local State` write is committed to disk as soon as each update
  check completes, so that the server-provided `DateLastActive` survives the
  browser process terminating before the pref store's scheduled write.
  The activity reporter also commits it as soon as it replaces the ping
  freshness value before an update check, so that the next launch reuses the
  new value instead of replacing it again.
* Because state is stored at the browser level and no profile-specific data is
  created or retained, browsing in Incognito mode leaves no browsing traces in
  profile storage while still allowing the browser installation to track its
  last active date.

### Impact of Incognito and Normal Browsing on Reports
* **Same App Ids**: Normal and Incognito browsing report under the same app
  ids: `kChromeActivityId`, and on Android with `ActivityReporterCustomTabAppId`
  enabled, also `kBrowserActivityId` in the browser or `kCustomTabActivityId` in
  a custom tab.
* **Deduplication**: In-memory throttling drops subsequent reports for the same
  app id triggered within a 5-hour window, and the update server aggregates
  reports by calendar date.
* **Count Aggregation**: Browsing in normal mode, Incognito mode, or a
  combination of both on the same day counts as **exactly one active user (1
  DAU)** of each app id that the browsing reports under. Using Incognito mode
  neither creates a separate active user nor leaks that Incognito was used.
