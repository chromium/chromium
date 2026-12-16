// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/script_injection_tracker.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/check_is_test.h"
#include "base/debug/crash_logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ref.h"
#include "base/strings/string_number_conversions.h"
#include "base/trace_event/typed_macros.h"
#include "components/guest_view/buildflags/buildflags.h"
#include "components/sessions/content/session_tab_helper.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/browser_frame_context_data.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/url_loader_factory_manager.h"
#include "extensions/browser/user_script_manager.h"
#include "extensions/common/constants.h"
#include "extensions/common/content_script_injection_url_getter.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest_handlers/content_scripts_handler.h"
#include "extensions/common/mojom/match_origin_as_fallback.mojom-shared.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/common/trace_util.h"
#include "extensions/common/user_script.h"
#include "net/base/net_errors.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_GUEST_VIEW)
#include <cstddef>
#include <string>
#include <string_view>

#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/strings/pattern.h"
#include "base/strings/strcat.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "extensions/browser/guest_view/web_view/web_view_content_script_manager.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "extensions/common/url_pattern.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)

using perfetto::protos::pbzero::ChromeTrackEvent;

namespace extensions {

namespace {

// Helper for lazily attaching ExtensionIdSet to a RenderProcessHost.  Used to
// track the set of extensions which have injected a JS script into a
// RenderProcessHost.
//
// We track script injection per-RenderProcessHost:
// 1. This matches the real security boundary that Site Isolation uses (the
//    boundary of OS processes) and follows the precedent of
//    content::ChildProcessSecurityPolicy.
// 2. This robustly handles initial empty documents (see the *InitialEmptyDoc*
//    tests in //script_injection_tracker_browsertest.cc) and isn't impacted
//    by ReadyToCommit races associated with DocumentUserData.
// For more information see:
// https://docs.google.com/document/d/1MFprp2ss2r9RNamJ7Jxva1bvRZvec3rzGceDGoJ6vW0/edit#
class RenderProcessHostUserData : public base::SupportsUserData::Data {
 public:
  static const RenderProcessHostUserData* Get(
      const content::RenderProcessHost& process) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    return static_cast<RenderProcessHostUserData*>(
        process.GetUserData(kUserDataKey));
  }

  static RenderProcessHostUserData* Get(content::RenderProcessHost& process) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    return static_cast<RenderProcessHostUserData*>(
        process.GetUserData(kUserDataKey));
  }

  static RenderProcessHostUserData& GetOrCreate(
      content::RenderProcessHost& process) {
    DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
    auto* self = static_cast<RenderProcessHostUserData*>(
        process.GetUserData(kUserDataKey));

    if (!self) {
      // Create a new RenderProcessHostUserData if needed.  The ownership is
      // passed to the `process` (i.e. the new RenderProcessHostUserData will be
      // destroyed at the same time as the `process` - this is why we don't need
      // to purge or destroy the set from within ScriptInjectionTracker).
      auto owned_self =
          base::WrapUnique(new RenderProcessHostUserData(process));
      self = owned_self.get();
      process.SetUserData(kUserDataKey, std::move(owned_self));
    }

    DCHECK(self);
    return *self;
  }

  // base::SupportsUserData::Data override:
  ~RenderProcessHostUserData() override {
    TRACE_EVENT_END("extensions", perfetto::Track::FromPointer(this));
  }

  bool HasScript(ScriptInjectionTracker::ScriptType script_type,
                 const ExtensionId& extension_id) const {
    return GetScripts(script_type).contains(extension_id);
  }

  void AddScript(ScriptInjectionTracker::ScriptType script_type,
                 const ExtensionId& extension_id) {
    TRACE_EVENT_INSTANT(
        "extensions",
        "ScriptInjectionTracker::RenderProcessHostUserData::AddScript",
        ChromeTrackEvent::kRenderProcessHost, *process_,
        ChromeTrackEvent::kChromeExtensionId,
        ExtensionIdForTracing(extension_id));
    GetScripts(script_type).insert(extension_id);
  }

  void AddPendingScript(content::GlobalRenderFrameHostId frame_id,
                        mojom::InjectionType injection_type,
                        ScriptInjectionTracker::ScriptType script_type,
                        const ExtensionId& extension_id) {
    std::erase_if(pending_scripts_, [](const auto& entry) {
      return !content::RenderFrameHost::FromID(entry.first.frame_id);
    });
    pending_scripts_[{frame_id, injection_type, extension_id}].insert(
        script_type);
  }

  std::set<ScriptInjectionTracker::ScriptType> TakePendingScripts(
      content::GlobalRenderFrameHostId frame_id,
      mojom::InjectionType injection_type,
      const ExtensionId& extension_id) {
    auto it = pending_scripts_.find({frame_id, injection_type, extension_id});
    if (it == pending_scripts_.end()) {
      return {};
    }
    std::set<ScriptInjectionTracker::ScriptType> scripts =
        std::move(it->second);
    pending_scripts_.erase(it);
    return scripts;
  }

  bool HasPendingScripts(content::GlobalRenderFrameHostId frame_id,
                         const ExtensionId& extension_id) const {
    return !pending_scripts_.empty() &&
           (pending_scripts_.contains(
                {frame_id, mojom::InjectionType::kProgrammaticScript,
                 extension_id}) ||
            pending_scripts_.contains({frame_id,
                                       mojom::InjectionType::kDeclarativeScript,
                                       extension_id}));
  }

  const ExtensionIdSet& content_scripts() const { return content_scripts_; }
  const ExtensionIdSet& user_scripts() const { return user_scripts_; }

 private:
  struct PendingScriptKey {
    content::GlobalRenderFrameHostId frame_id;
    mojom::InjectionType injection_type;
    ExtensionId extension_id;

    friend auto operator<=>(const PendingScriptKey&,
                            const PendingScriptKey&) = default;
  };

  explicit RenderProcessHostUserData(content::RenderProcessHost& process)
      : process_(process) {
    TRACE_EVENT_BEGIN("extensions",
                      "ScriptInjectionTracker::RenderProcessHostUserData",
                      perfetto::Track::FromPointer(this),
                      ChromeTrackEvent::kRenderProcessHost, *process_);
  }

  const ExtensionIdSet& GetScripts(
      ScriptInjectionTracker::ScriptType script_type) const {
    switch (script_type) {
      case ScriptInjectionTracker::ScriptType::kContentScript:
        return content_scripts_;
      case ScriptInjectionTracker::ScriptType::kUserScript:
        return user_scripts_;
    }
  }
  ExtensionIdSet& GetScripts(ScriptInjectionTracker::ScriptType script_type) {
    return const_cast<ExtensionIdSet&>(
        const_cast<const RenderProcessHostUserData*>(this)->GetScripts(
            script_type));
  }

  static const char* kUserDataKey;

  // The sets of extension ids that have *ever* injected a content script or
  // user script into this particular renderer process.  This is the core data
  // maintained by the ScriptInjectionTracker.
  ExtensionIdSet content_scripts_;
  ExtensionIdSet user_scripts_;

  // Browser-dispatched programmatic and declarative script injections whose
  // execution in a frame was deferred because host permissions were withheld.
  // Stored here (keyed by GlobalRenderFrameHostId, with destroyed frames pruned
  // on insertion) rather than in DocumentUserData to avoid ReadyToCommit /
  // DidCommit races and preserve injections queued on initial empty documents.
  std::map<PendingScriptKey, std::set<ScriptInjectionTracker::ScriptType>>
      pending_scripts_;

  // Only used for tracing.
  const raw_ref<content::RenderProcessHost> process_;
};

const char* RenderProcessHostUserData::kUserDataKey =
    "ScriptInjectionTracker's data";

std::vector<const UserScript*> GetVectorFromScriptList(
    const UserScriptList& scripts) {
  std::vector<const UserScript*> result;
  result.reserve(scripts.size());
  for (const auto& script : scripts) {
    result.push_back(script.get());
  }
  return result;
}

// Returns all the loaded dynamic scripts with `source` of `extension_id` on
// `frame`.
std::vector<const UserScript*> GetLoadedDynamicScripts(
    const ExtensionId& extension_id,
    UserScript::Source source,
    content::RenderProcessHost& process) {
  // `manager` can be null for some unit tests which do not initialize the
  // ExtensionSystem.
  UserScriptManager* manager =
      ExtensionSystem::Get(process.GetBrowserContext())->user_script_manager();
  if (!manager) {
    CHECK_IS_TEST();
    return std::vector<const UserScript*>();
  }

  const UserScriptList& loaded_dynamic_scripts =
      manager->GetUserScriptLoaderForExtension(extension_id)
          ->GetLoadedDynamicScripts();

  std::vector<const UserScript*> scripts;
  for (auto& loaded_script : loaded_dynamic_scripts) {
    if (loaded_script->GetSource() == source) {
      scripts.push_back(loaded_script.get());
    }
  }
  return scripts;
}

// This function approximates ScriptContext::GetEffectiveDocumentURLForInjection
// from the renderer side.
GURL GetEffectiveDocumentURL(
    content::RenderFrameHost* frame,
    const GURL& document_url,
    mojom::MatchOriginAsFallbackBehavior match_origin_as_fallback) {
  // This is a simplification to avoid calling
  // `BrowserFrameContextData::CanAccess` which is unable to replicate all of
  // WebSecurityOrigin::CanAccess checks (e.g. universal access or file
  // exceptions tracked on the renderer side).  This is okay, because our only
  // caller (DoesContentScriptMatch()) expects false positives.
  constexpr bool kAllowInaccessibleParents = true;

  return ContentScriptInjectionUrlGetter::Get(
      BrowserFrameContextData(frame), document_url, match_origin_as_fallback,
      kAllowInaccessibleParents);
}

// Returns whether the extension's scripts can run on `frame`.
bool CanExtensionScriptsAffectFrame(content::RenderFrameHost& frame,
                                    const Extension& extension) {
  // User and content scripts are never delivered to privileged or dedicated PDF
  // content processes (see `UserScriptLoader::SendUpdate`), so
  // `ScriptInjectionTracker` must not record script execution or grant
  // extension-script `URLLoaderFactory` access on them.
  if (frame.GetProcess()->IsPrivileged() || frame.GetProcess()->IsPdf()) {
    return false;
  }
#if BUILDFLAG(ENABLE_GUEST_VIEW)
  // Most extension's scripts won't run on webviews. The only ones that may are
  // those from extensions that can execute script everywhere.
  auto* guest = guest_view::GuestViewBase::FromRenderFrameHost(&frame);
  return !guest || PermissionsData::CanExecuteScriptEverywhere(
                       extension.id(), extension.location());
#else
  return true;
#endif
}

// Returns whether `extension` will inject any of `scripts` JavaScript content
// into the `frame` / `url`. Note that this function ignores CSS content
// scripts. This function approximates a subset of checks from
// UserScriptSet::GetInjectionForScript (which runs in the renderer process).
// Unlike the renderer version, the code below doesn't consider ability to
// create an injection host, only approximates the host permission checks of
// ScriptInjector::CanExecuteOnFrame (e.g. it ignores the PDF and extension
// page restrictions), and ignores the paths of both `url_patterns` and the
// extension's host permissions. Additionally the `effective_url` calculations
// are also only an approximation. This is okay because false positives are
// expected (see the top-level doc comment for ScriptInjectionTracker), but
// every check here must be at least as permissive as the renderer's, since a
// false negative results in a renderer kill.
bool DoesScriptMatch(const Extension& extension,
                     const UserScript& script,
                     content::RenderFrameHost& frame,
                     const GURL& url) {
  // ScriptInjectionTracker only needs to track Javascript content scripts (e.g.
  // doesn't track CSS-only injections).
  if (script.js_scripts().empty()) {
    return false;
  }

  GURL effective_url =
      GetEffectiveDocumentURL(&frame, url, script.match_origin_as_fallback());
  auto* web_contents = content::WebContents::FromRenderFrameHost(&frame);
  int tab_id = sessions::SessionTabHelper::IdForTab(web_contents).id();

  // The host permission checks below match at origin granularity because the
  // renderer evaluates injection against the document URL at each run
  // location, which may differ in path from `url` (e.g. after
  // history.pushState()). Matching paths here could cause false negatives.
  //
  // Dynamic scripts share the host permission requirements of programmatic
  // scripts and can only inject when the extension's page access (explicit
  // hosts or tab permissions, not withheld or blocked by policy/user) is
  // allowed for the url.
  auto script_source = script.GetSource();
  if ((script_source == UserScript::Source::kDynamicContentScript ||
       script_source == UserScript::Source::kDynamicUserScript) &&
      extension.permissions_data()->GetPageAccessForSecurityOrigin(
          effective_url, tab_id) != PermissionsData::PageAccess::kAllowed) {
    return false;
  }

  // Static content scripts can only inject when the extension's content script
  // access (scriptable hosts or tab permissions, not withheld or blocked by
  // policy/user) is allowed for the url.
  if (script_source == UserScript::Source::kStaticContentScript &&
      extension.permissions_data()->GetContentScriptAccessForSecurityOrigin(
          effective_url, tab_id) != PermissionsData::PageAccess::kAllowed) {
    return false;
  }

  return script.url_patterns().MatchesSecurityOrigin(effective_url);
}

void HandleProgrammaticScriptInjection(
    base::PassKey<ScriptInjectionTracker> pass_key,
    ScriptInjectionTracker::ScriptType script_type,
    content::RenderFrameHost* frame,
    const Extension& extension) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  // Store `extension.id()` in `process_data`.  ScriptInjectionTracker never
  // removes entries from this set - once a renderer process gains an ability to
  // talk on behalf of a content script, it retains this ability forever.  Note
  // that the `process_data` will be destroyed together with the
  // RenderProcessHost (see also a comment inside
  // RenderProcessHostUserData::GetOrCreate).
  auto& process_data =
      RenderProcessHostUserData::GetOrCreate(*frame->GetProcess());
  process_data.AddScript(script_type, extension.id());

  URLLoaderFactoryManager::WillProgrammaticallyInjectContentScript(
      pass_key, frame, extension);
}

// Returns whether ``extension` will inject any of `scripts` JavaScript content
// into the `frame` / `url`.
bool DoScriptsMatch(const Extension& extension,
                    const std::vector<const UserScript*>& scripts,
                    content::RenderFrameHost& frame,
                    const GURL& url) {
  return std::ranges::any_of(
      scripts.begin(), scripts.end(),
      [&extension, &frame, &url](const UserScript* script) {
        return DoesScriptMatch(extension, *script, frame, url);
      });
}

#if BUILDFLAG(ENABLE_GUEST_VIEW)
// Kill switch for matching `<webview>` content script metadata per frame in
// `DoWebViewScriptsMatch()`.
// TODO(crbug.com/590054225): Remove after rollout stabilizes.
BASE_FEATURE(kValidateWebViewContentScriptMatches,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Recovers `baseUrl` for a committed `webview.loadDataWithBaseUrl()` navigation
// on `guest`'s main frame (the only frame `loadDataWithBaseUrl()` targets).
// Verifies `entry->GetURL() == url` so a stale entry's base URL is not reused.
GURL GetCommittedBaseUrlForDataUrl(WebViewGuest& guest,
                                   content::RenderFrameHost& frame,
                                   const GURL& url) {
  if (&frame != guest.GetGuestMainFrame() || !url.SchemeIs(url::kDataScheme)) {
    return GURL();
  }
  content::NavigationEntry* entry =
      guest.GetController().GetLastCommittedEntry();
  if (!entry || entry->GetURL() != url) {
    return GURL();
  }
  return entry->GetBaseURLForDataURL();
}

// Returns true if `exclude_pattern` excludes every path on `url`'s origin
// (`<all_urls>` or `/*`), so `history.pushState()` cannot escape exclusion.
bool IsOriginExcludedByPattern(const URLPattern& exclude_pattern,
                               const GURL& url) {
  if (!url.is_valid() || !exclude_pattern.MatchesSecurityOrigin(url)) {
    return false;
  }
  if (exclude_pattern.match_all_urls()) {
    return true;
  }
  // Only treat `/*` as origin-wide when the URL (or inner URL for nested
  // schemes) has a leading-slash path.
  if (exclude_pattern.path() != "/*" || !url.has_path()) {
    return false;
  }
  const GURL& path_url = url.inner_url() ? *url.inner_url() : url;
  return path_url.path().starts_with('/');
}

// Returns a prefix guaranteed to remain fixed across same-document URL changes
// (such as `history.pushState()` / `replaceState()`) on `url`.
std::string GetImmutableUrlPrefix(const GURL& url) {
  if (!url.is_valid()) {
    return {};
  }
  if (url.IsStandard() && !url.inner_url() && !url.has_username() &&
      !url.has_password()) {
    std::string origin = url.DeprecatedGetOriginAsURL().spec();
    if (!origin.empty() && url.spec().starts_with(origin)) {
      return origin;
    }
  }
  if (url == GURL(url::kAboutBlankURL)) {
    return std::string(url::kAboutBlankURL);
  }
  return base::StrCat({url.scheme(), ":"});
}

// Returns true if some URL starting with `prefix` could match `glob` under
// `base::MatchPattern()`. Only rejects when `glob`'s unescaped literal prefix
// (before the first `*` or `?`) disagrees with `prefix`. Note that globs
// starting with a wildcard before the host (e.g., `*://app.example/*`) still
// match conservatively because `history.pushState()` can embed arbitrary paths.
bool CouldGlobMatchUrlPrefix(std::string_view glob, std::string_view prefix) {
  std::string literal_prefix;
  literal_prefix.reserve(glob.size());
  bool has_wildcard = false;
  bool escape = false;
  for (char c : glob) {
    if (escape) {
      literal_prefix.push_back(c);
      escape = false;
      continue;
    }
    if (c == '\\') {
      escape = true;
      continue;
    }
    if (c == '*' || c == '?') {
      has_wildcard = true;
      break;
    }
    literal_prefix.push_back(c);
  }
  if (has_wildcard) {
    const size_t compare_len = std::min(literal_prefix.size(), prefix.size());
    return literal_prefix.compare(0, compare_len, prefix, 0, compare_len) == 0;
  }
  return literal_prefix.starts_with(prefix);
}

// Returns true if every URL starting with `prefix` is guaranteed to match
// `exclude_glob` under `base::MatchPattern()`, so `history.pushState()` cannot
// escape exclusion.
bool IsOriginExcludedByGlob(std::string_view exclude_glob,
                            std::string_view prefix) {
  if (exclude_glob.empty() || exclude_glob.back() != '*') {
    return false;
  }
  // Ensure the trailing `*` is not escaped (preceded by an even number of `\`).
  size_t backslashes = 0;
  for (size_t i = exclude_glob.size() - 1; i > 0 && exclude_glob[i - 1] == '\\';
       --i) {
    ++backslashes;
  }
  if (backslashes % 2 != 0) {
    return false;
  }
  return base::MatchPattern(prefix, exclude_glob);
}

// Mirrors `ContentScriptInjectionUrlGetter::Get()`'s same-process
// `GetLocalParentOrOpener()` climb for opaque `about:` / empty frames with
// `match_about_blank: true`, returning the backing non-`about:` ancestor URL
// (or `std::nullopt` if none exists in-process). Returning the actual ancestor
// URL prevents isolated `data:`/`blob:null/` ancestors from masquerading as
// `precursor`.
// TODO(crbug.com/590054225): Unify with `BrowserFrameContextData` and
// `ContentScriptInjectionUrlGetter` once GuestView MPArch opener and
// error-document handling are fixed there.
std::optional<GURL> GetSameProcessNonErrorAncestorUrlWithPrecursor(
    content::RenderFrameHost& frame,
    const url::SchemeHostPort& precursor) {
  content::RenderProcessHost* const process = frame.GetProcess();
  base::flat_set<content::RenderFrameHost*> visited;
  for (content::RenderFrameHost* cur = &frame; visited.insert(cur).second;) {
    // Walk to the parent frame, or to the guest opener when at a guest main
    // frame (`!cur->GetParentOrOuterDocument()` excludes fenced-frame roots
    // while still matching pending-commit speculative guest main frames).
    content::RenderFrameHost* next = cur->GetParent();
    if (!next && !cur->GetParentOrOuterDocument()) {
      if (auto* cur_guest = WebViewGuest::FromRenderFrameHost(cur)) {
        next = cur_guest->GetOpenerFrame();
      }
    }
    if (!next || next->GetProcess() != process) {
      return std::nullopt;
    }
    const GURL& next_url = next->GetLastCommittedURL();
    // Error pages cannot lend their precursor origin to child or opened frames.
    if (!next_url.is_empty() && next->IsErrorDocument()) {
      return std::nullopt;
    }
    // Stop if the ancestor chain diverges from `precursor`.
    const url::SchemeHostPort& next_tuple =
        next->GetLastCommittedOrigin().GetTupleOrPrecursorTupleIfOpaque();
    if (!next_tuple.IsValid() || next_tuple != precursor) {
      return std::nullopt;
    }
    // Found a non-`about:` document backing `precursor`; return its URL (or
    // `baseUrl` for `loadDataWithBaseUrl()`).
    if (!next_url.is_empty() && !next_url.SchemeIs(url::kAboutScheme)) {
      if (auto* next_guest = WebViewGuest::FromRenderFrameHost(next)) {
        if (GURL base_url =
                GetCommittedBaseUrlForDataUrl(*next_guest, *next, next_url);
            base_url.is_valid()) {
          return base_url;
        }
      }
      return next_url;
    }
    cur = next;
  }
  return std::nullopt;
}

// Returns whether `<webview>` content script `script` can inject JavaScript
// into `frame` at `url` / `origin` (or `base_url_for_data_url` for
// `webview.loadDataWithBaseUrl()`). Ignores CSS-only rules. Approximates
// `UserScriptSet::GetInjectionForScript()` at security-origin granularity:
// unlike `DoesScriptMatch()`, `<webview>` scripts bypass `PermissionsData`,
// enforce `all_frames`, and honor origin-wide `exclude_matches`,
// `include_globs`, and `exclude_globs` (ignoring path-specific excludes and
// leading-wildcard include globs so `history.pushState()` cannot cause false
// negatives and renderer kills). Every check here must be at least as
// permissive as the renderer's.
bool DoesWebViewScriptMatch(const UserScript& script,
                            content::RenderFrameHost& frame,
                            const GURL& url,
                            const url::Origin& origin,
                            const GURL& base_url_for_data_url) {
  // `<webview>` rules only support `kNever` and
  // `kMatchForAboutSchemeAndClimbTree`; fail loudly if `kAlways` is ever added.
  CHECK_NE(script.match_origin_as_fallback(),
           mojom::MatchOriginAsFallbackBehavior::kAlways);

  if (script.js_scripts().empty()) {
    return false;
  }
  // `GetParentOrOuterDocument()` returns null for the guest main frame and
  // non-null for guest subframes and nested fenced frames.
  if (frame.GetParentOrOuterDocument() && !script.match_all_frames()) {
    return false;
  }

  // Checks security-origin match while honoring origin-wide excludes and globs.
  auto matches_url = [&script](const GURL& candidate_url) {
    if (!candidate_url.is_valid() ||
        !script.url_patterns().MatchesSecurityOrigin(candidate_url)) {
      return false;
    }
    if (std::ranges::any_of(
            script.exclude_url_patterns(),
            [&candidate_url](const URLPattern& exclude_pattern) {
              return IsOriginExcludedByPattern(exclude_pattern, candidate_url);
            })) {
      return false;
    }
    if (script.globs().empty() && script.exclude_globs().empty()) {
      return true;
    }
    const std::string prefix = GetImmutableUrlPrefix(candidate_url);
    if (!script.globs().empty() &&
        std::ranges::none_of(script.globs(),
                             [&prefix](const std::string& glob) {
                               return CouldGlobMatchUrlPrefix(glob, prefix);
                             })) {
      return false;
    }
    return std::ranges::none_of(
        script.exclude_globs(), [&prefix](const std::string& exclude_glob) {
          return IsOriginExcludedByGlob(exclude_glob, prefix);
        });
  };

  // Component-extension `SCHEME_ALL` rules matching `about:blank` can run in
  // unnavigated iframes or in frames whose `DocumentLoader` URL was rewritten
  // to `about:blank` via same-origin `document.open()` (also covering
  // `view-source:` for `<all_urls>`).
  if ((url.is_valid() || frame.IsRenderFrameLive()) &&
      matches_url(GURL(url::kAboutBlankURL))) {
    return true;
  }

  // For `webview.loadDataWithBaseUrl()`, the renderer may match scripts against
  // `base_url_for_data_url`. Fall through on non-match rather than returning
  // false unconditionally, in case a navigation carries a base URL that the
  // renderer does not use (e.g., non-primary main frames).
  if (base_url_for_data_url.is_valid() && matches_url(base_url_for_data_url)) {
    return true;
  }

  const bool is_live_empty_url = url.is_empty() && frame.IsRenderFrameLive();

  // Non-opaque `""`/`about:`/`blob:` documents can match against `origin`
  // (covering `match_about_blank` and same-origin `document.open()`).
  if (!origin.opaque() &&
      (is_live_empty_url || url.SchemeIs(url::kAboutScheme) ||
       url.SchemeIsBlob()) &&
      matches_url(origin.GetURL())) {
    return true;
  }

  // Opaque `about:`/`""` frames with `match_about_blank: true` can inherit
  // the URL of a non-error same-process parent or opener matching `precursor`.
  if (origin.opaque() &&
      script.match_origin_as_fallback() !=
          mojom::MatchOriginAsFallbackBehavior::kNever &&
      (is_live_empty_url || url.SchemeIs(url::kAboutScheme))) {
    const url::SchemeHostPort& precursor =
        origin.GetTupleOrPrecursorTupleIfOpaque();
    if (precursor.IsValid()) {
      if (std::optional<GURL> ancestor_url =
              GetSameProcessNonErrorAncestorUrlWithPrecursor(frame, precursor);
          ancestor_url && matches_url(*ancestor_url)) {
        return true;
      }
    }
  }

  return matches_url(url);
}
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)

// Returns whether `extension` can inject `<webview>` JS scripts into `frame` /
// `url`. `navigation` is non-null during `ReadyToCommitNavigation`.
bool DoWebViewScriptsMatch(const Extension& extension,
                           content::RenderFrameHost& frame,
                           const GURL& url,
                           content::NavigationHandle* navigation = nullptr) {
#if BUILDFLAG(ENABLE_GUEST_VIEW)
  content::RenderProcessHost& process = *frame.GetProcess();
  TRACE_EVENT("extensions", "ScriptInjectionTracker/DoWebViewScriptsMatch",
              ChromeTrackEvent::kRenderProcessHost, process,
              ChromeTrackEvent::kChromeExtensionId,
              ExtensionIdForTracing(extension.id()));

  if (process.IsPrivileged()) {
    return false;
  }

  auto* guest = WebViewGuest::FromRenderFrameHost(&frame);
  if (!guest || !guest->owner_rfh()) {
    return false;
  }

  const GURL owner_site_url = guest->GetOwnerSiteURL();
  if (!owner_site_url.SchemeIs(kExtensionScheme) ||
      owner_site_url.host() != extension.id()) {
    return false;
  }

  std::vector<const UserScript*> scripts =
      WebViewContentScriptManager::Get(frame.GetBrowserContext())
          ->GetContentScripts(
              guest->owner_rfh()->GetProcess()->GetDeprecatedID(),
              guest->view_instance_id());
  if (scripts.empty()) {
    return false;
  }
  if (!base::FeatureList::IsEnabled(kValidateWebViewContentScriptMatches)) {
    return true;
  }

  // For an uncommitted navigation, `frame` still reflects the previous
  // document, so use `navigation`'s incoming origin; otherwise use `frame`'s
  // committed origin.
  const bool is_uncommitted = navigation && !navigation->HasCommitted();
  const url::Origin origin = is_uncommitted
                                 ? navigation->GetOriginToCommit().value_or(
                                       frame.GetLastCommittedOrigin())
                                 : frame.GetLastCommittedOrigin();

  // Resolve `base_url_for_data_url` for `webview.loadDataWithBaseUrl()`: before
  // commit it is on `navigation`; after commit only the guest main frame's last
  // committed `NavigationEntry` retains it.
  const GURL base_url_for_data_url =
      is_uncommitted ? navigation->GetBaseURLForDataURL()
                     : GetCommittedBaseUrlForDataUrl(*guest, frame, url);

  return std::ranges::any_of(
      scripts, [&frame, &url, &origin,
                &base_url_for_data_url](const UserScript* script) {
        return DoesWebViewScriptMatch(*script, frame, url, origin,
                                      base_url_for_data_url);
      });
#else
  return false;
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)
}

// Returns whether an `extension` can inject JavaScript static content scripts
// into the `frame` / `url`.  The `url` might be either the last committed URL
// of `frame` or the target of a ReadyToCommit navigation in `frame`.
bool DoStaticContentScriptsMatch(const Extension& extension,
                                 content::RenderFrameHost& frame,
                                 const GURL& url) {
  content::RenderProcessHost& process = *frame.GetProcess();
  TRACE_EVENT("extensions", "ScriptInjectionTracker/DoStaticContentScriptMatch",
              ChromeTrackEvent::kRenderProcessHost, process,
              ChromeTrackEvent::kChromeExtensionId,
              ExtensionIdForTracing(extension.id()));

  if (!CanExtensionScriptsAffectFrame(frame, extension)) {
    return false;
  }

  std::vector<const UserScript*> static_content_scripts =
      GetVectorFromScriptList(
          ContentScriptsInfo::GetContentScripts(&extension));
  return DoScriptsMatch(extension, static_content_scripts, frame, url);
}

// Returns whether an `extension` can inject JavaScript dynamic content scripts
// into the `frame` / `url`.  The `url` might be either the last committed
// URL of `frame` or the target of a ReadyToCommit navigation in `frame`.
bool DoDynamicContentScriptsMatch(const Extension& extension,
                                  content::RenderFrameHost& frame,
                                  const GURL& url) {
  content::RenderProcessHost& process = *frame.GetProcess();
  TRACE_EVENT("extensions",
              "ScriptInjectionTracker/DoDynamicContentScriptsMatch",
              ChromeTrackEvent::kRenderProcessHost, process,
              ChromeTrackEvent::kChromeExtensionId,
              ExtensionIdForTracing(extension.id()));

  if (!CanExtensionScriptsAffectFrame(frame, extension)) {
    return false;
  }

  std::vector<const UserScript*> dynamic_user_scripts = GetLoadedDynamicScripts(
      extension.id(), UserScript::Source::kDynamicContentScript, process);
  return DoScriptsMatch(extension, dynamic_user_scripts, frame, url);
}

// Returns whether an `extension` can inject JavaScript dynamic user scripts
// into the `frame` / `url`.  The `url` might be either the last committed URL
// of `frame` or the target of a ReadyToCommit navigation in `frame`.
bool DoUserScriptsMatch(const Extension& extension,
                        content::RenderFrameHost& frame,
                        const GURL& url) {
  content::RenderProcessHost& process = *frame.GetProcess();
  TRACE_EVENT("extensions", "ScriptInjectionTracker/DoUserScriptsMatch",
              ChromeTrackEvent::kRenderProcessHost, process,
              ChromeTrackEvent::kChromeExtensionId,
              ExtensionIdForTracing(extension.id()));

  if (!CanExtensionScriptsAffectFrame(frame, extension)) {
    return false;
  }

  std::vector<const UserScript*> dynamic_user_scripts = GetLoadedDynamicScripts(
      extension.id(), UserScript::Source::kDynamicUserScript, process);
  return DoScriptsMatch(extension, dynamic_user_scripts, frame, url);
}

// Returns all the extensions injecting content scripts into the `frame` /
// `url`. `navigation` is non-null only during `ReadyToCommitNavigation`.
std::vector<const Extension*> GetExtensionsInjectingContentScripts(
    const ExtensionSet& extensions,
    content::RenderFrameHost& frame,
    const GURL& url,
    content::NavigationHandle* navigation = nullptr) {
  std::vector<const Extension*> extensions_injecting_scripts;
  for (const auto& it : extensions) {
    const Extension& extension = *it;
    if (DoWebViewScriptsMatch(extension, frame, url, navigation) ||
        DoStaticContentScriptsMatch(extension, frame, url) ||
        DoDynamicContentScriptsMatch(extension, frame, url)) {
      extensions_injecting_scripts.push_back(&extension);
    }
  }

  return extensions_injecting_scripts;
}

// Adds all scripts from `extension` that matches the `process` renderers to the
// process data.
void AddMatchingScriptsToProcess(base::PassKey<ScriptInjectionTracker> pass_key,
                                 const Extension& extension,
                                 content::RenderProcessHost& process) {
  if (process.IsPdf()) {
    return;
  }
  bool any_frame_matches_content_scripts = false;
  bool any_frame_matches_user_scripts = false;
  auto* existing_process_data = RenderProcessHostUserData::Get(process);
  process.ForEachRenderFrameHost([&any_frame_matches_content_scripts,
                                  &any_frame_matches_user_scripts,
                                  existing_process_data, &extension,
                                  pass_key](content::RenderFrameHost* frame) {
    const GURL& url = frame->GetLastCommittedURL();
    // Ignore error documents, which don't allow scripts to inject.
    // We need to check whether the committed URL is empty first to avoid a
    // CHECK in RenderFrameHostImpl:
    // https://source.chromium.org/chromium/chromium/src/+/main:content/browser/renderer_host/render_frame_host_impl.cc;l=3630-3637;drc=6c12109a8d828bb032f4307523753f0c9660a425.
    if (!url.is_empty() && frame->IsErrorDocument()) {
      return;
    }
    if (!any_frame_matches_content_scripts) {
      any_frame_matches_content_scripts =
          DoWebViewScriptsMatch(extension, *frame, url) ||
          DoStaticContentScriptsMatch(extension, *frame, url) ||
          DoDynamicContentScriptsMatch(extension, *frame, url);
    }
    if (!any_frame_matches_user_scripts) {
      any_frame_matches_user_scripts =
          DoUserScriptsMatch(extension, *frame, url);
    }
    if (!existing_process_data || !existing_process_data->HasPendingScripts(
                                      frame->GetGlobalId(), extension.id())) {
      return;
    }

    auto* web_contents = content::WebContents::FromRenderFrameHost(frame);
    int tab_id = sessions::SessionTabHelper::IdForTab(web_contents).id();
    GURL effective_url = GetEffectiveDocumentURL(
        frame, url, mojom::MatchOriginAsFallbackBehavior::kAlways);
    if (extension.permissions_data()->GetPageAccessForSecurityOrigin(
            effective_url, tab_id) != PermissionsData::PageAccess::kAllowed) {
      return;
    }

    for (mojom::InjectionType injection_type :
         {mojom::InjectionType::kProgrammaticScript,
          mojom::InjectionType::kDeclarativeScript}) {
      for (ScriptInjectionTracker::ScriptType pending_script_type :
           existing_process_data->TakePendingScripts(
               frame->GetGlobalId(), injection_type, extension.id())) {
        HandleProgrammaticScriptInjection(pass_key, pending_script_type, frame,
                                          extension);
      }
    }
  });

  if (any_frame_matches_content_scripts || any_frame_matches_user_scripts) {
    auto& process_data = RenderProcessHostUserData::GetOrCreate(process);
    if (any_frame_matches_content_scripts) {
      process_data.AddScript(ScriptInjectionTracker::ScriptType::kContentScript,
                             extension.id());
    }
    if (any_frame_matches_user_scripts) {
      process_data.AddScript(ScriptInjectionTracker::ScriptType::kUserScript,
                             extension.id());
    }
  }
}

// Returns all the extensions injecting user scripts into the `frame` / `url`.
std::vector<const Extension*> GetExtensionsInjectingUserScripts(
    const ExtensionSet& extensions,
    content::RenderFrameHost& frame,
    const GURL& url) {
  std::vector<const Extension*> extensions_injecting_scripts;
  for (const auto& it : extensions) {
    const Extension& extension = *it;
    if (DoUserScriptsMatch(extension, frame, url)) {
      extensions_injecting_scripts.push_back(&extension);
    }
  }

  return extensions_injecting_scripts;
}

void RecordUkm(content::NavigationHandle* navigation,
               int extensions_injecting_content_script_count) {
  using PermissionID = extensions::mojom::APIPermissionID;
  const ExtensionSet& enabled_extensions =
      ExtensionRegistry::Get(
          navigation->GetRenderFrameHost()->GetProcess()->GetBrowserContext())
          ->enabled_extensions();
  int enabled_extension_count = 0;
  int enabled_extension_count_has_host_permissions = 0;
  int web_request_permission_count = 0;
  int web_request_auth_provider_permission_count = 0;
  int web_request_blocking_permission_count = 0;
  int declarative_net_request_permission_count = 0;
  int declarative_net_request_feedback_permission_count = 0;
  int declarative_net_request_with_host_access_permission_count = 0;
  int declarative_web_request_permission_count = 0;
  for (const scoped_refptr<const Extension>& extension : enabled_extensions) {
    if (!extension->is_extension()) {
      continue;
    }
    // Ignore component extensions.
    if (Manifest::IsComponentLocation(extension->location())) {
      continue;
    }
    enabled_extension_count++;
    const PermissionsData* permissions = extension->permissions_data();
    if (!permissions) {
      continue;
    }
    if (!permissions->HasHostPermission(navigation->GetURL())) {
      continue;
    }
    enabled_extension_count_has_host_permissions++;
    if (permissions->HasAPIPermission(PermissionID::kWebRequest)) {
      web_request_permission_count++;
    }
    if (permissions->HasAPIPermission(PermissionID::kWebRequestAuthProvider)) {
      web_request_auth_provider_permission_count++;
    }
    if (permissions->HasAPIPermission(PermissionID::kWebRequestBlocking)) {
      web_request_blocking_permission_count++;
    }
    if (permissions->HasAPIPermission(PermissionID::kDeclarativeNetRequest)) {
      declarative_net_request_permission_count++;
    }
    if (permissions->HasAPIPermission(
            PermissionID::kDeclarativeNetRequestFeedback)) {
      declarative_net_request_feedback_permission_count++;
    }
    if (permissions->HasAPIPermission(
            PermissionID::kDeclarativeNetRequestWithHostAccess)) {
      declarative_net_request_with_host_access_permission_count++;
    }
    if (permissions->HasAPIPermission(PermissionID::kDeclarativeWebRequest)) {
      declarative_web_request_permission_count++;
    }
  }

  const double kBucketSpacing = 2;
  ukm::builders::Extensions_OnNavigation(navigation->GetNextPageUkmSourceId())
      .SetEnabledExtensionCount(
          ukm::GetExponentialBucketMin(enabled_extension_count, kBucketSpacing))
      .SetEnabledExtensionCount_InjectContentScript(
          ukm::GetExponentialBucketMin(
              extensions_injecting_content_script_count, kBucketSpacing))
      .SetEnabledExtensionCount_HaveHostPermissions(
          ukm::GetExponentialBucketMin(
              enabled_extension_count_has_host_permissions, kBucketSpacing))
      .SetWebRequestPermissionCount(ukm::GetExponentialBucketMin(
          web_request_permission_count, kBucketSpacing))
      .SetWebRequestAuthProviderPermissionCount(ukm::GetExponentialBucketMin(
          web_request_auth_provider_permission_count, kBucketSpacing))
      .SetWebRequestBlockingPermissionCount(ukm::GetExponentialBucketMin(
          web_request_blocking_permission_count, kBucketSpacing))
      .SetDeclarativeNetRequestPermissionCount(ukm::GetExponentialBucketMin(
          declarative_net_request_permission_count, kBucketSpacing))
      .SetDeclarativeNetRequestFeedbackPermissionCount(
          ukm::GetExponentialBucketMin(
              declarative_net_request_feedback_permission_count,
              kBucketSpacing))
      .SetDeclarativeNetRequestWithHostAccessPermissionCount(
          ukm::GetExponentialBucketMin(
              declarative_net_request_with_host_access_permission_count,
              kBucketSpacing))
      .SetDeclarativeWebRequestPermissionCount(ukm::GetExponentialBucketMin(
          declarative_web_request_permission_count, kBucketSpacing))
      .Record(ukm::UkmRecorder::Get());
}

const Extension* FindExtensionByHostId(content::BrowserContext* browser_context,
                                       const mojom::HostID& host_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  switch (host_id.type) {
    // TODO(cmp): Investigate whether Controlled Frame support is needed in
    // ScriptInjectionTracker.
    case mojom::HostID::HostType::kControlledFrameEmbedder:
    case mojom::HostID::HostType::kWebUi:
      // ScriptInjectionTracker only tracks extensions.
      return nullptr;
    case mojom::HostID::HostType::kExtensions:
      break;
  }

  const ExtensionRegistry* registry = ExtensionRegistry::Get(browser_context);
  DCHECK(registry);  // WillExecuteCode and DidUpdateScriptsInRenderer
                     // shouldn't happen during shutdown.

  const Extension* extension =
      registry->enabled_extensions().GetByID(host_id.id);

  return extension;
}

// Stores extensions injecting scripts with `script_type` in `process` data.
void StoreExtensionsInjectingScripts(
    const std::vector<const Extension*>& extensions,
    ScriptInjectionTracker::ScriptType script_type,
    content::RenderProcessHost& process) {
  // ScriptInjectionTracker never removes entries from this set - once a
  // renderer process gains an ability to talk on behalf of a content script,
  // it retains this ability forever.  Note that the `process_data` will be
  // destroyed together with the RenderProcessHost (see also a comment inside
  // RenderProcessHostUserData::GetOrCreate).
  auto& process_data = RenderProcessHostUserData::GetOrCreate(process);
  for (const Extension* extension : extensions) {
    process_data.AddScript(script_type, extension->id());
  }
}

bool DidProcessRunScriptFromExtension(
    ScriptInjectionTracker::ScriptType script_type,
    const content::RenderProcessHost& process,
    const ExtensionId& extension_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  DCHECK(!extension_id.empty());

  if (util::IsPdfProcess(process.GetID())) {
    return false;
  }

  // Check if we've been notified about the content script injection via
  // ReadyToCommitNavigation or WillExecuteCode methods.
  const auto* process_data = RenderProcessHostUserData::Get(process);
  if (!process_data) {
    return false;
  }

  return process_data->HasScript(script_type, extension_id);
}

}  // namespace

// static
void ScriptInjectionTracker::
    AddExtensionThatRanContentScriptsInProcessForTesting(
        const content::RenderProcessHost& process,
        const ExtensionId& extension_id) {
  RenderProcessHostUserData::GetOrCreate(
      const_cast<content::RenderProcessHost&>(process))
      .AddScript(ScriptType::kContentScript, extension_id);
}

// static
void ScriptInjectionTracker::AddExtensionThatRanUserScriptsInProcessForTesting(
    const content::RenderProcessHost& process,
    const ExtensionId& extension_id) {
  RenderProcessHostUserData::GetOrCreate(
      const_cast<content::RenderProcessHost&>(process))
      .AddScript(ScriptType::kUserScript, extension_id);
}

// static
ExtensionIdSet
ScriptInjectionTracker::GetExtensionsThatRanContentScriptsInProcess(
    const content::RenderProcessHost& process) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  if (util::IsPdfProcess(process.GetID())) {
    return {};
  }

  const auto* process_data = RenderProcessHostUserData::Get(process);
  if (!process_data) {
    return {};
  }

  return process_data->content_scripts();
}

// static
bool ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
    const content::RenderProcessHost& process,
    const ExtensionId& extension_id) {
  return DidProcessRunScriptFromExtension(ScriptType::kContentScript, process,
                                          extension_id);
}

// static
bool ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
    const content::RenderProcessHost& process,
    const ExtensionId& extension_id) {
  return DidProcessRunScriptFromExtension(ScriptType::kUserScript, process,
                                          extension_id);
}

// static
void ScriptInjectionTracker::ReadyToCommitNavigation(
    base::PassKey<ExtensionWebContentsObserver> pass_key,
    content::NavigationHandle* navigation) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  // Ignore error pages. They won't allow script injection.
  if (navigation->GetNetErrorCode() != net::OK) {
    return;
  }

  content::RenderFrameHost& frame = *navigation->GetRenderFrameHost();
  content::RenderProcessHost& process = *frame.GetProcess();
  if (process.IsPdf()) {
    return;
  }
  TRACE_EVENT("extensions", "ScriptInjectionTracker::ReadyToCommitNavigation",
              ChromeTrackEvent::kRenderProcessHost, process);

  const GURL& url = navigation->GetURL();
  const ExtensionRegistry* registry =
      ExtensionRegistry::Get(process.GetBrowserContext());
  DCHECK(registry);  // This method shouldn't be called during shutdown.
  const ExtensionSet& extensions = registry->enabled_extensions();

  // Need to call StoreExtensionsInjectingScripts at ReadyToCommitNavigation
  // time to deal with a (hypothetical, not confirmed by tests) race condition
  // where Browser process sends Commit IPC and then immediately disables the
  // extension.  In this scenario, the renderer may run some content scripts,
  // even though at DidCommit time the Browser will see that the extension has
  // been disabled.
  std::vector<const Extension*> extensions_injecting_content_scripts =
      GetExtensionsInjectingContentScripts(extensions, frame, url, navigation);
  std::vector<const Extension*> extensions_injecting_user_scripts =
      GetExtensionsInjectingUserScripts(extensions, frame, url);
  StoreExtensionsInjectingScripts(
      extensions_injecting_content_scripts,
      ScriptInjectionTracker::ScriptType::kContentScript, process);
  StoreExtensionsInjectingScripts(
      extensions_injecting_user_scripts,
      ScriptInjectionTracker::ScriptType::kUserScript, process);

  // Notify URLLoaderFactoryManager for both user and content scripts. This
  // needs to happen at ReadyToCommitNavigation time (i.e. before constructing a
  // URLLoaderFactory that will be sent to the Renderer in a Commit IPC).
  // TODO(crbug.com/40286422): This should only use webview scripts, since it's
  // not needed for all extensions.
  extensions_injecting_content_scripts.reserve(
      extensions_injecting_content_scripts.size() +
      extensions_injecting_user_scripts.size());
  extensions_injecting_content_scripts.insert(
      extensions_injecting_content_scripts.end(),
      extensions_injecting_user_scripts.begin(),
      extensions_injecting_user_scripts.end());
  URLLoaderFactoryManager::WillInjectContentScriptsWhenNavigationCommits(
      base::PassKey<ScriptInjectionTracker>(), navigation,
      extensions_injecting_content_scripts);
}

// static
void ScriptInjectionTracker::DidFinishNavigation(
    base::PassKey<ExtensionWebContentsObserver> pass_key,
    content::NavigationHandle* navigation) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  // Only consider cross-document navigations that actually commit.  (Documents
  // associated with same-document navigations should have already been
  // processed by an earlier DidFinishNavigation. Navigations that don't
  // commit/load won't inject content scripts. Content script injections are
  // primarily driven by URL matching and therefore failed navigations may still
  // end up injecting content scripts into the error page. Pre-rendered pages
  // already ran content scripts at the initial navigation and don't need to
  // run them again on activation. Error pages don't allow script injection.)
  if (!navigation->HasCommitted() || navigation->IsSameDocument() ||
      navigation->IsPrerenderedPageActivation() || navigation->IsErrorPage()) {
    return;
  }

  content::RenderFrameHost& frame = *navigation->GetRenderFrameHost();
  content::RenderProcessHost& process = *frame.GetProcess();
  if (process.IsPdf()) {
    return;
  }
  TRACE_EVENT("extensions", "ScriptInjectionTracker::DidFinishNavigation",
              ChromeTrackEvent::kRenderProcessHost, process);

  const GURL& url = navigation->GetURL();
  const ExtensionRegistry* registry =
      ExtensionRegistry::Get(process.GetBrowserContext());
  DCHECK(registry);  // This method shouldn't be called during shutdown.
  const ExtensionSet& extensions = registry->enabled_extensions();

  // Calling StoreExtensionsInjectingScripts in response to DidCommit IPC is
  // required for correct handling of the race condition from
  // https://crbug.com/1312125.
  std::vector<const Extension*> extensions_injecting_content_scripts =
      GetExtensionsInjectingContentScripts(extensions, frame, url);
  std::vector<const Extension*> extensions_injecting_user_scripts =
      GetExtensionsInjectingUserScripts(extensions, frame, url);
  StoreExtensionsInjectingScripts(
      extensions_injecting_content_scripts,
      ScriptInjectionTracker::ScriptType::kContentScript, process);
  StoreExtensionsInjectingScripts(
      extensions_injecting_user_scripts,
      ScriptInjectionTracker::ScriptType::kUserScript, process);

  int num_extensions_injecting_scripts =
      extensions_injecting_content_scripts.size() +
      extensions_injecting_user_scripts.size();
  RecordUkm(navigation, num_extensions_injecting_scripts);
}

// static
void ScriptInjectionTracker::WillExecuteCode(
    base::PassKey<ScriptExecutor> pass_key,
    ScriptType script_type,
    content::RenderFrameHost* frame,
    const mojom::HostID& host_id,
    bool is_withheld) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  content::RenderProcessHost& process = *frame->GetProcess();
  if (process.IsPdf()) {
    return;
  }
  TRACE_EVENT("extensions", "ScriptInjectionTracker::WillExecuteCode/1",
              ChromeTrackEvent::kRenderProcessHost, process,
              ChromeTrackEvent::kChromeExtensionId,
              ExtensionIdForTracing(host_id.id));

  const Extension* extension =
      FindExtensionByHostId(process.GetBrowserContext(), host_id);
  if (!extension) {
    return;
  }

  if (is_withheld) {
    RenderProcessHostUserData::GetOrCreate(process).AddPendingScript(
        frame->GetGlobalId(), mojom::InjectionType::kProgrammaticScript,
        script_type, extension->id());
    return;
  }

  HandleProgrammaticScriptInjection(PassKey(), script_type, frame, *extension);
}

// static
void ScriptInjectionTracker::WillExecuteCode(
    base::PassKey<RequestContentScript> pass_key,
    content::RenderFrameHost* frame,
    const Extension& extension,
    bool is_withheld) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  content::RenderProcessHost& process = *frame->GetProcess();
  if (process.IsPdf()) {
    return;
  }
  TRACE_EVENT("extensions", "ScriptInjectionTracker::WillExecuteCode/2",
              ChromeTrackEvent::kRenderProcessHost, process,
              ChromeTrackEvent::kChromeExtensionId,
              ExtensionIdForTracing(extension.id()));

  if (is_withheld) {
    RenderProcessHostUserData::GetOrCreate(process).AddPendingScript(
        frame->GetGlobalId(), mojom::InjectionType::kDeclarativeScript,
        ScriptType::kContentScript, extension.id());
    return;
  }

  // Declarative content scripts are only ever of a kContentScript type and
  // never handle user scripts.
  HandleProgrammaticScriptInjection(PassKey(), ScriptType::kContentScript,
                                    frame, extension);
}

// static
void ScriptInjectionTracker::WillExecuteCode(
    base::PassKey<ExtensionActionRunner> pass_key,
    mojom::InjectionType script_type,
    content::RenderFrameHost* frame,
    const Extension& extension) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  content::RenderProcessHost& process = *frame->GetProcess();
  TRACE_EVENT("extensions", "ScriptInjectionTracker::WillExecuteCode/3",
              ChromeTrackEvent::kRenderProcessHost, process,
              ChromeTrackEvent::kChromeExtensionId,
              ExtensionIdForTracing(extension.id()));

  switch (script_type) {
    case mojom::InjectionType::kContentScript:
      AddMatchingScriptsToProcess(PassKey(), extension, process);
      break;
    case mojom::InjectionType::kProgrammaticScript:
    case mojom::InjectionType::kDeclarativeScript: {
      auto* process_data = RenderProcessHostUserData::Get(process);
      if (!process_data) {
        return;
      }
      std::set<ScriptType> pending_scripts = process_data->TakePendingScripts(
          frame->GetGlobalId(), script_type, extension.id());
      for (ScriptType pending_script_type : pending_scripts) {
        HandleProgrammaticScriptInjection(PassKey(), pending_script_type, frame,
                                          extension);
      }
      break;
    }
  }
}

// static
void ScriptInjectionTracker::WillGrantActiveTab(
    base::PassKey<ActiveTabPermissionGranter> pass_key,
    const Extension& extension,
    content::RenderProcessHost& process) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  AddMatchingScriptsToProcess(PassKey(), extension, process);
}

// static
void ScriptInjectionTracker::DidUpdateScriptsInRenderer(
    base::PassKey<UserScriptLoader> pass_key,
    const mojom::HostID& host_id,
    content::RenderProcessHost& process) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  TRACE_EVENT(
      "extensions", "ScriptInjectionTracker::DidUpdateScriptsInRenderer",
      ChromeTrackEvent::kRenderProcessHost, process,
      ChromeTrackEvent::kChromeExtensionId, ExtensionIdForTracing(host_id.id));

  scoped_refptr<const Extension> extension =
      FindExtensionByHostId(process.GetBrowserContext(), host_id);
  if (!extension) {
    return;
  }

  AddMatchingScriptsToProcess(PassKey(), *extension, process);
}

// static
void ScriptInjectionTracker::DidUpdatePermissionsInRenderer(
    base::PassKey<PermissionsUpdater> pass_key,
    const Extension& extension,
    content::RenderProcessHost& process) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  AddMatchingScriptsToProcess(PassKey(), extension, process);
}

// static
void ScriptInjectionTracker::DidUpdatePermissionsInRenderer(
    base::PassKey<PermissionsManager> pass_key,
    const Extension& extension,
    content::RenderProcessHost& process) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  AddMatchingScriptsToProcess(PassKey(), extension, process);
}

#if BUILDFLAG(ENABLE_GUEST_VIEW)
// static
void ScriptInjectionTracker::WillAttachWebViewGuest(
    base::PassKey<WebViewGuest> pass_key,
    WebViewGuest& guest) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  if (!base::FeatureList::IsEnabled(kValidateWebViewContentScriptMatches)) {
    return;
  }
  content::RenderFrameHost* guest_main_frame = guest.GetGuestMainFrame();
  if (!guest_main_frame || !guest.owner_rfh()) {
    return;
  }
  const GURL owner_site_url = guest.GetOwnerSiteURL();
  if (!owner_site_url.SchemeIs(kExtensionScheme)) {
    return;
  }
  content::BrowserContext* context = guest_main_frame->GetBrowserContext();
  if (WebViewContentScriptManager::Get(context)
          ->GetContentScripts(
              guest.owner_rfh()->GetProcess()->GetDeprecatedID(),
              guest.view_instance_id())
          .empty()) {
    return;
  }
  const ExtensionRegistry* registry = ExtensionRegistry::Get(context);
  const Extension* extension = registry
                                   ? registry->enabled_extensions().GetByID(
                                         ExtensionId(owner_site_url.host()))
                                   : nullptr;
  if (!extension) {
    return;
  }

  // Rescan each unique process hosting frames in the attaching guest.
  base::flat_set<content::RenderProcessHost*> processes;
  guest_main_frame->ForEachRenderFrameHost(
      [&processes](content::RenderFrameHost* rfh) {
        processes.insert(rfh->GetProcess());
      });
  for (content::RenderProcessHost* process : processes) {
    AddMatchingScriptsToProcess(PassKey(), *extension, *process);
  }
}
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)

// static
bool ScriptInjectionTracker::DoStaticContentScriptsMatchForTesting(
    const Extension& extension,
    content::RenderFrameHost* frame,
    const GURL& url) {
  return DoStaticContentScriptsMatch(extension, *frame, url);
}

namespace debug {

namespace {

base::debug::CrashKeyString* GetRegistryStatusCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "extension_registry_status", base::debug::CrashKeySize::Size256);
  return crash_key;
}

std::string GetRegistryStatusValue(const ExtensionId& extension_id,
                                   content::BrowserContext& browser_context) {
  std::string result = "status=";
  ExtensionRegistry* registry = ExtensionRegistry::Get(&browser_context);
  if (registry->enabled_extensions().Contains(extension_id)) {
    result += "enabled,";
  }
  if (registry->disabled_extensions().Contains(extension_id)) {
    result += "disabled,";
  }
  if (registry->terminated_extensions().Contains(extension_id)) {
    result += "terminated,";
  }
  if (registry->blocklisted_extensions().Contains(extension_id)) {
    result += "blocklisted,";
  }
  if (registry->blocked_extensions().Contains(extension_id)) {
    result += "blocked,";
  }
  if (registry->ready_extensions().Contains(extension_id)) {
    result += "ready,";
  }
  return result;
}

base::debug::CrashKeyString* GetIsIncognitoCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "is_incognito", base::debug::CrashKeySize::Size32);
  return crash_key;
}

base::debug::CrashKeyString* GetLastCommittedOriginCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "script_frame_last_committed_origin", base::debug::CrashKeySize::Size256);
  return crash_key;
}

base::debug::CrashKeyString* GetLastCommittedUrlCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "script_frame_last_committed_url", base::debug::CrashKeySize::Size256);
  return crash_key;
}

base::debug::CrashKeyString* GetLifecycleStateCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "lifecycle_state", base::debug::CrashKeySize::Size32);
  return crash_key;
}

#if BUILDFLAG(ENABLE_GUEST_VIEW)
base::debug::CrashKeyString* GetIsGuestCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "is_guest", base::debug::CrashKeySize::Size32);
  return crash_key;
}
#endif

base::debug::CrashKeyString* GetDoWebViewScriptsMatchCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "do_web_view_scripts_match", base::debug::CrashKeySize::Size32);
  return crash_key;
}

base::debug::CrashKeyString* GetDoStaticContentScriptsMatchCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "do_static_content_scripts_match", base::debug::CrashKeySize::Size32);
  return crash_key;
}

base::debug::CrashKeyString* GetDoDynamicContentScriptsMatchCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "do_dynamic_content_scripts_match", base::debug::CrashKeySize::Size32);
  return crash_key;
}

base::debug::CrashKeyString* GetDoUserScriptsMatchCrashKey() {
  static auto* crash_key = base::debug::AllocateCrashKeyString(
      "do_user_scripts_match", base::debug::CrashKeySize::Size32);
  return crash_key;
}

const char* BoolToCrashKeyValue(bool value) {
  return value ? "yes" : "no";
}

}  // namespace

ScopedScriptInjectionTrackerFailureCrashKeys::
    ScopedScriptInjectionTrackerFailureCrashKeys(
        content::BrowserContext& browser_context,
        const ExtensionId& extension_id)
    : registry_status_crash_key_(
          GetRegistryStatusCrashKey(),
          GetRegistryStatusValue(extension_id, browser_context)),
      is_incognito_crash_key_(
          GetIsIncognitoCrashKey(),
          BoolToCrashKeyValue(browser_context.IsOffTheRecord())) {}

ScopedScriptInjectionTrackerFailureCrashKeys::
    ScopedScriptInjectionTrackerFailureCrashKeys(
        content::RenderFrameHost& frame,
        const ExtensionId& extension_id)
    : ScopedScriptInjectionTrackerFailureCrashKeys(*frame.GetBrowserContext(),
                                                   extension_id) {
  const GURL& frame_url = frame.GetLastCommittedURL();
  last_committed_origin_crash_key_.emplace(
      GetLastCommittedOriginCrashKey(),
      frame.GetLastCommittedOrigin().GetDebugString());
  last_committed_url_crash_key_.emplace(GetLastCommittedUrlCrashKey(),
                                        frame_url.possibly_invalid_spec());
  lifecycle_state_crash_key_.emplace(
      GetLifecycleStateCrashKey(),
      base::NumberToString(static_cast<int>(frame.GetLifecycleState())));

#if BUILDFLAG(ENABLE_GUEST_VIEW)
  auto* guest = guest_view::GuestViewBase::FromRenderFrameHost(&frame);
  is_guest_crash_key_.emplace(GetIsGuestCrashKey(),
                              BoolToCrashKeyValue(!!guest));
#endif

  const ExtensionRegistry* registry =
      ExtensionRegistry::Get(frame.GetBrowserContext());
  CHECK(registry);

  const Extension* extension =
      registry->enabled_extensions().GetByID(extension_id);
  if (extension) {
    do_web_view_scripts_match_crash_key_.emplace(
        GetDoWebViewScriptsMatchCrashKey(),
        BoolToCrashKeyValue(
            DoWebViewScriptsMatch(*extension, frame, frame_url)));
    do_static_content_scripts_match_crash_key_.emplace(
        GetDoStaticContentScriptsMatchCrashKey(),
        BoolToCrashKeyValue(
            DoStaticContentScriptsMatch(*extension, frame, frame_url)));
    do_dynamic_content_scripts_match_crash_key_.emplace(
        GetDoDynamicContentScriptsMatchCrashKey(),
        BoolToCrashKeyValue(
            DoDynamicContentScriptsMatch(*extension, frame, frame_url)));
    do_user_scripts_match_crash_key_.emplace(
        GetDoUserScriptsMatchCrashKey(),
        BoolToCrashKeyValue(DoUserScriptsMatch(*extension, frame, frame_url)));
  }
}

ScopedScriptInjectionTrackerFailureCrashKeys::
    ~ScopedScriptInjectionTrackerFailureCrashKeys() = default;

}  // namespace debug
}  // namespace extensions
