// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_EVENT_INITIATOR_UTILS_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_EVENT_INITIATOR_UTILS_H_

#include <optional>

#include "components/enterprise/common/proto/synced/browser_events.pb.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"

class SessionID;

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace download {
class DownloadItem;
}  // namespace download

namespace enterprise_connectors {

// Returns an `ExtensionInfo` describing the extension that initiated
// `download`. The extension is identified by the first of:
//
// 1. `extensions::DownloadedByExtension`, which is attached to downloads
//    started via the `chrome.downloads` API and restored from download history.
// 2. The request initiator, when a `chrome-extension://` origin requested a
//    navigation or renderer-initiated download, e.g. an extension page
//    navigated to the file or the extension called `chrome.tabs.update()`.
//    Downloads started from browser UI (e.g. "Save as", retry) or by a reload
//    or back/forward navigation are excluded, because they reuse the initiator
//    of an earlier request. So is the built-in PDF Viewer, which navigates the
//    links a user clicks in a PDF. The initiator is not persisted, so a
//    download restored from history is not attributed this way.
// 3. The extension that was acting on the tab when a navigation or
//    renderer-initiated download was checked, as saved by
//    `ExtensionActorTracker`. A renderer-initiated download is checked when it
//    starts, and a navigation when its response arrives. This identifies an
//    extension that acts on a web page, e.g. by clicking a link through
//    `chrome.debugger` or from a script that it runs in the page. It never
//    identifies the built-in PDF Viewer, which the tracker ignores. The tab's
//    current actor is not used, because it can change before the download is
//    reported. The saved actor is not persisted either.
//
//    This signal is a heuristic. It names the last extension that acted on the
//    tab, so it also attributes a download that the page itself starts before
//    the user interacts with the tab again. It is only available where
//    `ExtensionActorTracker` is built and enabled: not on Android, and only in
//    a profile that reports security events or checks URLs in real time.
//
// Returns `std::nullopt` if `download` is null or none of these identifies an
// extension. A download started by a content script that is declared in the
// manifest is not attributed, because `ExtensionActorTracker` only tracks the
// scripts that an extension runs with `chrome.scripting.executeScript()` or
// `chrome.tabs.executeScript()`. For an installed extension, `ExtensionInfo` is
// filled with its ID, name, version, install location and whether it is from
// the Chrome Web Store. If `download` has no associated `BrowserContext` or the
// extension is no longer installed, only the ID is set, plus the name
// snapshotted by `DownloadedByExtension` if there is one.
//
// Must be called on the UI thread.
std::optional<safe_browsing::ExtensionTelemetryReportRequest::ExtensionInfo>
GetExtensionInitiatorInfo(download::DownloadItem* download);

// Returns an `ExtensionInfo` describing the extension currently acting on
// `web_contents`, as recorded by `ExtensionActorTracker`.
//
// Returns `std::nullopt` if `web_contents` is null, the feature or reporting is
// off, or no extension is active. Name, version and provenance are unset if the
// extension is no longer installed.
//
// Must be called on the UI thread.
std::optional<safe_browsing::ExtensionTelemetryReportRequest::ExtensionInfo>
GetActiveExtensionInitiatorInfo(content::WebContents* web_contents);

// Same as above for the tab identified by `tab_id` in `browser_context`, for
// callers that only know a tab's `SessionID` (e.g. the real-time URL lookup
// service). Off-the-record tabs of `browser_context` are included.
//
// Returns `std::nullopt` if `browser_context` is null, the feature is off, no
// such tab exists, or under the same conditions as the `WebContents` overload.
//
// Must be called on the UI thread.
std::optional<safe_browsing::ExtensionTelemetryReportRequest::ExtensionInfo>
GetActiveExtensionInitiatorInfo(content::BrowserContext* browser_context,
                                SessionID tab_id);

// Returns a `BrowserAgentInfo` describing the Gemini in Chrome (Glic) actor
// task currently acting on the tab that hosts `web_contents`.
//
// Returns `std::nullopt` if `web_contents` is null, the
// `kEnterpriseGlicActorAttribution` feature is off, the profile has no actor
// service (e.g. it is off the record), or no Glic task is acting on the tab.
// Paused and finished tasks are not acting. `conversation_id` is only set for
// tasks started from a Gemini in Chrome conversation.
//
// Must be called on the UI thread.
std::optional<chrome::cros::reporting::proto::BrowserAgentInfo>
GetActiveGlicActorInitiatorInfo(content::WebContents* web_contents);

// Resolves `EventInitiatorInfo` for the entity currently acting on
// `web_contents`, checking `GetActiveExtensionInitiatorInfo()` first, then
// `CdpActorSessionTracker::GetEventInitiatorInfo()`, and falling back to
// `GetActiveGlicActorInitiatorInfo()`. Device-level CDP attribution
// (`ExternalProcessInfo` / `BrowserFeatureInfo`) is included only when
// `web_contents`'s security event reporting policy scope allows device info;
// otherwise only extension and Gemini in Chrome attribution are returned.
// Returns `std::nullopt` if `web_contents` is null or no eligible actor is
// currently attributed.
//
// Must be called on the UI thread.
std::optional<chrome::cros::reporting::proto::EventInitiatorInfo>
GetActiveEventInitiatorInfo(content::WebContents* web_contents);

// Same as above for the tab identified by `tab_id` in `browser_context`, for
// callers that only know a tab's `SessionID` (e.g. the real-time URL lookup
// service). Device-level CDP attribution (`ExternalProcessInfo` /
// `BrowserFeatureInfo`) is included only when `browser_context`'s real-time URL
// lookup policy scope allows device info; otherwise only extension and Gemini
// in Chrome attribution are returned. Returns `std::nullopt` if
// `browser_context` is null, no such tab exists, or no eligible actor is
// currently attributed.
//
// Must be called on the UI thread.
std::optional<chrome::cros::reporting::proto::EventInitiatorInfo>
GetActiveEventInitiatorInfo(content::BrowserContext* browser_context,
                            SessionID tab_id);

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_EVENT_INITIATOR_UTILS_H_
