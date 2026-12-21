// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_GLIC_INVOKE_OPTIONS_H_
#define CHROME_BROWSER_GLIC_PUBLIC_GLIC_INVOKE_OPTIONS_H_

#include <concepts>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/pass_key.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_instance_id.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"

class BrowserWindowInterface;

namespace glic {
class GlicInstance;
class InvokeErrorDiagnosticsPasskeyProvider;

// Use ongoing conversation for the tab if it exists. Otherwise, fall back
// to the default behavior for opening the UI (typically a new conversation).
struct DefaultConversation {};

// Always invoke into a new conversation.
struct NewConversation {};

// Use the conversation with the given ID and optionally a specific turn ID.
struct ConversationId {
  explicit ConversationId(std::string conversation_id);
  ConversationId(std::string conversation_id,
                 std::optional<std::string> turn_id);
  ~ConversationId();
  ConversationId(const ConversationId&);
  ConversationId& operator=(const ConversationId&);

  std::string conversation_id;
  std::optional<std::string> turn_id;
};

// Use the default surface (active tab of specified window or a new window).
struct DefaultSurface {
  raw_ptr<BrowserWindowInterface> browser = nullptr;
};

// Create a new tab in the specified window, or a new window if null.
struct NewTab {
  raw_ptr<BrowserWindowInterface> window = nullptr;
  bool open_in_foreground = true;
};

// Use the last active surface for the instance. If there is no last active
// surface, falls back to creating a new tab in the specified window (or a new
// window if null).
struct LastActiveOrNew {
  // The window to open the new tab in, used only for the fallback case where a
  // new tab ends up being created.
  raw_ptr<BrowserWindowInterface> window = nullptr;
  // Whether to open the new tab in the foreground, used only for the fallback
  // case where a new tab ends up being created.
  bool open_in_foreground = true;
  // Whether to activate the resolved tab surface (bringing its tab and browser
  // window to the foreground, including when falling back to a new foreground
  // tab). Has no effect for `open_in_foreground = false` fallbacks, hidden
  // invocations (`show_panel = false`), or already-open floating panels
  // (TODO(b/594438480)). Defaults to false so background invocations do not
  // steal tab or window focus.
  bool activate_surface = false;
};

// Intended for internal use only. If you believe you need access to this
// option, please reach out to c/b/glic/API_OWNERS.
struct Floating {
 private:
  friend class GlicInstanceImpl;
  friend class GlicInstanceCoordinatorImpl;
  friend class GlicInvokeHandler;
  friend class GlicInvokePreparationTest;
  Floating() = default;
};

// Specifies what an invocation should do when it resolves to an instance that
// is already showing in live (audio) mode. Live mode runs in the floating
// panel, so an invocation that targets a tab would otherwise pull the
// conversation out of it and into that tab's side panel.
//
// This supersedes `GlicInvokeOptions::preserve_active_surface`, which only
// applies to instances that are not in live mode. Apart from `kFail`, these
// options work by choosing which surface the conversation is shown on, so they
// require a `Target::surface` they can steer; combining one with a surface it
// can't steer fails the invocation with
// `GlicInvokeError::kInvalidConfiguration`. Leaving live mode is ultimately up
// to the web client; the browser only chooses the surface and requests a mode.
enum class LiveModeBehavior {
  // Carry on in live mode: leave the conversation in the floating panel.
  kProceedInLiveMode,
  // Show the conversation in the targeted tab's side panel, even if it is
  // currently in the floating panel. The side panel doesn't host live mode, so
  // this leaves it. Requires a surface that resolves to a tab
  // (`DefaultSurface`, `NewTab` or `TabHandle`).
  kForceSidePanelTextMode,
  // Keep the conversation in the floating panel and request that it be shown
  // in text mode. Unlike `kProceedInLiveMode`, this moves a conversation that
  // is showing elsewhere into the floating panel. Requires a surface that
  // resolves to a tab or `Floating`.
  kForceFloatingTextMode,
  // Fail the invocation with `GlicInvokeError::kLiveModeActive`.
  kFail,
};

// The target for the invocation.
struct Target {
  using Surface = std::variant<DefaultSurface,
                               NewTab,
                               tabs::TabHandle,
                               Floating,
                               LastActiveOrNew>;

  Target();
  explicit Target(tabs::TabInterface& tab);
  explicit Target(BrowserWindowInterface* window);
  explicit Target(NewTab new_tab);
  explicit Target(LastActiveOrNew last_active_or_new);
  Target(tabs::TabInterface& tab,
         std::variant<DefaultConversation,
                      NewConversation,
                      ConversationId,
                      InstanceId> conversation);
  explicit Target(std::variant<DefaultConversation,
                               NewConversation,
                               ConversationId,
                               InstanceId> conversation);
  Target(Target&&);
  Target& operator=(Target&&);
  ~Target();

  // Specifies the surface where Glic should be invoked.
  // - DefaultSurface: Resolves to the active tab of the specified browser
  //   window, or creates a new window if no browser is specified.
  // - NewTab: Creates a new tab in the specified window, or a new window if
  //   null.
  // - TabHandle: Targets a specific tab.
  // - Floating: Targets the floating panel.
  // - LastActiveOrNew: Uses the last active embedder for the instance, or falls
  //   back to creating a new tab.
  Surface surface = DefaultSurface();

  // What to do if this invocation resolves to an instance that is already
  // showing in live (audio) mode. Defaults to leaving it in live mode.
  LiveModeBehavior live_mode_behavior = LiveModeBehavior::kProceedInLiveMode;

  // Specifies which conversation to use or create.
  // - DefaultConversation: Uses the conversation already bound to the target
  //   surface if available, otherwise creates a new one.
  // - NewConversation: Forces the creation of a new conversation.
  // - ConversationId: Reconnects to a specific existing conversation.
  // - InstanceId: Targets a specific existing instance.
  std::variant<DefaultConversation, NewConversation, ConversationId, InstanceId>
      conversation = DefaultConversation();

  // Specifies the target for actuation.
  // - mojom::ActuationTarget: Lets the agent decide, or forces a target, such
  //   as a new tab. kTargetSurface forces the invoked tab, if there is one.
  // - actor::ActorSurfaceHandle: Forces a specific actor surface, such as a
  //   headless surface that has no tab or window. The web client receives it
  //   as kTargetSurface with the surface ID. The handle must not be null.
  std::variant<mojom::ActuationTarget, actor::ActorSurfaceHandle>
      actuation_target = mojom::ActuationTarget::kAgentDecides;

  // Allows a `tabs::TabHandle` target without a browser window. Tabs in
  // non-normal browser windows are still rejected.
  // TODO(crbug.com/598312864): Wrap tabs::TabHandle in a Target::Surface struct
  // with an allow_windowless field so invalid surface combinations are not
  // representable at compile time.
  bool allow_windowless_tab = false;
};

// Configuration to override the default ZSS behavior for the invocation,
// only having an impact if ZSS would be shown for the invocation.
struct ZssConfig {
  ZssConfig();
  explicit ZssConfig(std::optional<std::string> additional_content);
  ~ZssConfig();
  ZssConfig(const ZssConfig&);
  ZssConfig& operator=(const ZssConfig&);

  // Additional content to inject into the body of the ZSS message.
  std::optional<std::string> additional_content;
};

// Specifies the type of policy check to perform.
enum class PolicyCheck {
  kNone,
  // Performs clipboard copy and past policy checks.
  kClipboard,
};

// Provides additional context and information about its source.
struct AdditionalTabContext {
  AdditionalTabContext(glic::mojom::AdditionalContextPtr context,
                       content::GlobalRenderFrameHostId source_rfh_id,
                       PolicyCheck policy_check);
  ~AdditionalTabContext();
  AdditionalTabContext(const AdditionalTabContext&);
  AdditionalTabContext& operator=(const AdditionalTabContext&);

  glic::mojom::AdditionalContextPtr context;

  // The RenderFrameHost ID of the source of the invocation, if applicable.
  content::GlobalRenderFrameHostId source_rfh_id;

  // Specifies the policy check to perform, if any.
  PolicyCheck policy_check = PolicyCheck::kClipboard;
};

// Policy checks to apply to `GlicInvokeOptions::prompts` when they carry page
// data (e.g. selected text pre-filled into the editable prompt input on
// Android, rather than attached as `AdditionalTabContext`) instead of
// Chrome-generated text.
struct PromptPolicy {
  // The frame the prompt text was taken from.
  content::GlobalRenderFrameHostId source_rfh_id;

  // Specifies the policy check to perform, if any.
  PolicyCheck policy_check = PolicyCheck::kClipboard;
};

// NOTE: Selected values of this enum are mapped to wire `chrome_error_code`
// strings in `ExperimentalTriggering` `TaskUpdate.metadata` (see
// `GlicInvokeErrorToChromeErrorCode`) and consumed by downstream server-side
// (non-UMA) telemetry and alerting. Avoid changing the semantics of existing
// values or splitting them without updating the downstream mapping and
// coordinating with `chrome/browser/glic/experimental_triggering/OWNERS`.
// LINT.IfChange(GlicInvokeError)
// Possible errors that can occur during a Glic invocation.
enum class GlicInvokeError {
  // 0 is reserved for success in metrics.
  kUnknown = 1,
  // The invocation timed out before completion.
  kTimeout = 2,
  // The provided conversation ID was invalid (e.g. empty).
  kInvalidConversationId = 3,
  // The provided tab was invalid (e.g. null).
  kInvalidTab = 4,
  // The tab was closed before the invocation could complete.
  kTabClosed = 5,
  // Deprecated: split by removal reason into the kInstanceDestroyed* values
  // below.
  // kInstanceDestroyed = 6,
  // The instance is already handling an invocation.
  kInvokeInProgress = 7,
  // The provided invocation configuration is invalid.
  kInvalidConfiguration = 8,
  // Observed a navigation before the policy checks completed.
  kAdditionalContextSawNavigation = 9,
  // The clipboard copy policy check failed for additional context or prompts.
  kAdditionalContextFailedCopyPolicy = 10,
  // The clipboard paste policy check failed for additional context or prompts.
  kAdditionalContextFailedPastePolicy = 11,
  // Could not find the source frame instance for the policy checks.
  kAdditionalContextNoSourceFrame = 12,
  // Could not find the web client frame instance for the policy checks.
  kAdditionalContextNoClientFrame = 13,
  // Could not create clipboard metadata for policy checks. This is likely due
  // to the context type not yet being supported.
  kAdditionalContextNoClipboardMetadata = 14,
  // The targeted Glic InstanceId could not be found or has closed.
  kInstanceNotFound = 15,
  // Profile is not enabled for Glic.
  kProfileNotEnabled = 16,
  // The invocation was cancelled.
  kCancelled = 17,
  // The invocation handler was superseded by another invocation.
  kSuperseded = 18,
  // The invocation targeted an instance that is in live mode, and
  // `Target::live_mode_behavior` asked for it to fail.
  kLiveModeActive = 19,
  // The Glic client failed to load or reach a ready state.
  kClientLoadError = 20,
  // The instance was destroyed before the invocation could complete. The
  // suffix says why the instance was removed (see InstanceRemovalReason).
  kInstanceDestroyedBlankInstanceClosed = 21,
  kInstanceDestroyedUnbound = 22,
  kInstanceDestroyedArchived = 23,
  kInstanceDestroyedSignedOut = 24,
  kInstanceDestroyedShutdown = 25,
  // The user explicitly closed the panel the invocation was showing before
  // the client became usable (see Host::client_load_state()). Invocations
  // that already have a usable client are not affected by a close.
  kPanelClosed = 26,
  // The invocation needed the client, the client stopped on the sign-in panel
  // (ClientLoadErrorReason::kSignIn), and the user had not signed in when the
  // invocation timed out. Not a failure of the client, and not a kTimeout
  // either: nothing the product did ran late. (An invocation that only shows
  // the panel succeeds at that point instead; see ClientReadyRequirement.)
  // Counted as ABANDONED, which is what CUI 1 recorded for the sign-in panel
  // before it was resolved from the invocation.
  kSignInRequired = 27,
  // A browser window is in locked fullscreen mode.
  kLockedFullscreen = 28,
  // The instance was hibernated (for example due to memory pressure or the
  // unconnected hibernation timer) before the invocation could complete.
  kInstanceHibernated = 29,
  kMaxValue = kInstanceHibernated,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicInvokeResult,//chrome/browser/glic/public/glic_invoke_options.cc:GlicInvokeErrorToString)

// Returns a human-readable, non-localized description of `error`. Intended for
// logging and developer-facing surfaces (e.g. chrome://glic-internals); not for
// display to end users.
std::string_view GlicInvokeErrorToString(GlicInvokeError error);

// Details for invoking Glic with tabs shared. See
// GlicSharingManagerInternal::PinTabs().
struct TabSharingOptions {
  TabSharingOptions();
  TabSharingOptions(std::vector<tabs::TabHandle> tabs_to_pin,
                    GlicPinTrigger pin_trigger);
  TabSharingOptions(TabSharingOptions&&);
  TabSharingOptions& operator=(TabSharingOptions&&);
  ~TabSharingOptions();

  // Tabs to pin.
  std::vector<tabs::TabHandle> tabs_to_pin;

  // Reason for pinning tabs, required to be set to something besides kUnknown
  // if `tabs_to_pin` isn't empty.
  GlicPinTrigger pin_trigger;
};

// Specifies how to wait for the First Run Experience (FRE) to complete.
enum class FreCompletionWaitMode {
  // Whether or not we wait depends on the FRE override and context.
  kDefault,
  // We do not wait for the FRE to complete, regardless of the FRE override.
  kNever,
  // Always wait for the FRE to complete before proceeding.
  kAlways,
};

// Configuration options for invoking Glic.
struct GlicInvokeOptions {
  explicit GlicInvokeOptions(glic::mojom::InvocationSource invocation_source);
  GlicInvokeOptions(Target target,
                    glic::mojom::InvocationSource invocation_source);
  explicit GlicInvokeOptions(glic::mojom::InvocationPayloadPtr payload);
  GlicInvokeOptions(Target target, glic::mojom::InvocationPayloadPtr payload);
  GlicInvokeOptions(GlicInvokeOptions&&);
  GlicInvokeOptions& operator=(GlicInvokeOptions&&);
  ~GlicInvokeOptions();

  // Helper to get the source enum, regardless of whether it's a simple source
  // or a payload.
  glic::mojom::InvocationSource GetInvocationSource() const;

  // Returns whether `additional_context` requests the clipboard policy checks.
  bool RequiresContextClipboardPolicyCheck() const;

  // Returns whether `prompts` need the clipboard policy checks requested by
  // `prompt_policy`. `prompts` must not be empty when `prompt_policy` is set.
  bool RequiresPromptClipboardPolicyCheck() const;

  // Intended for internal diagnostic pass-through only. Reach out to
  // c/b/glic/API_OWNERS before adding new callers.
  // Invoked asynchronously alongside `on_error` when the invocation fails. The
  // second parameter is an opaque, human-readable diagnostic string whose
  // format and contents reflect internal Glic implementation state and carry no
  // stability guarantee; callers must not parse or branch on it.
  void SetOnErrorWithDiagnostics(
      base::PassKey<InvokeErrorDiagnosticsPasskeyProvider>,
      base::OnceCallback<void(GlicInvokeError, std::string)> callback);
  base::OnceCallback<void(GlicInvokeError, std::string)>
      TakeOnErrorWithDiagnostics(
          base::PassKey<InvokeErrorDiagnosticsPasskeyProvider>);

  // The invocation source or a specific payload.
  std::variant<glic::mojom::InvocationSource, glic::mojom::InvocationPayloadPtr>
      source_or_payload;

  // One or more pre-determined prompts to offer or submit. Providing multiple
  // prompts can facilitate a chip-style UI on the client.
  std::vector<std::string> prompts;

  // Policy checks for `prompts` that contain page data. If a check fails, the
  // invocation fails. Requesting checks on both `prompts` and
  // `additional_context` fails the invocation with
  // `GlicInvokeError::kInvalidConfiguration`.
  std::optional<PromptPolicy> prompt_policy;

  // Additional context (e.g., image data, Annotated Page Content) to be
  // included with the invocation.
  // Warning: not fully implemented.
  // TODO(b/504627812): finish implementing.
  std::optional<AdditionalTabContext> additional_context;

  // Tabs to pin as part of invocation.
  TabSharingOptions tab_sharing;

  // Whether to automatically pin the target tab when the side panel is bound
  // to it. Defaults to true.
  bool pin_on_bind = true;

  // Defines the target for the invocation (surface and conversation).
  Target target;

  // Whether an invocation that targets a tab should leave the conversation on
  // the surface it is already showing on, rather than moving it into that
  // tab's side panel. Currently only applies to the floating panel.
  //
  // Targeting a specific conversation (`ConversationId`/`InstanceId`) also
  // binds the tab to it. `DefaultConversation` does not: an unbound tab still
  // gets its own conversation in its own side panel.
  bool preserve_active_surface = false;

  // The feature mode to use for the invocation, triggering specific client
  // behaviours like actuation or image generation.
  std::optional<glic::mojom::FeatureMode> feature_mode;

  // Whether to suppress the Zero State Suggestions (ZSS) feature for security,
  // privacy, or UX reasons.
  bool disable_zss = false;

  // Configuration to override the default ZSS behavior for the invocation,
  // only having an impact if ZSS would be shown for the invocation.
  std::optional<ZssConfig> zss_config;

  // If this invocation is used by the skill feature, this specifies its ID.
  // TODO(b/507074189): make this a source-specific payload rather than a
  // general option.
  // Deprecated: use skills_payload.skill_id instead.
  std::optional<std::string> skill_id;

  // The FRE override, if any.
  glic::mojom::FreOverride fre_override =
      glic::mojom::FreOverride::kUnspecified;

  // A custom string message to show the user if something goes wrong.
  std::optional<std::string> error_message;

  // The amount of time to wait before canceling the invocation.
  std::optional<base::TimeDelta> timeout;

  // Whether to supersede and cancel an existing in-progress invocation on the
  // target instance instead of failing with kInvokeInProgress.
  bool supersede_if_in_progress = false;

  // Whether to wait until the side panel has fully opened and the web
  // contents have stabilized before sending the invoke payload to the client.
  // Defaults to false. If the panel was already open when the invoke was
  // triggered, this flag is ignored.
  bool wait_for_panel_open = false;

  // Whether to focus the side panel when shown.
  bool focus_on_show = true;

  // Whether to open the side panel in its peeked state when the tab's side
  // panel coordinator supports peek.
  bool prefer_peek = false;

  // Specifies how to wait for the First Run Experience (FRE) to complete
  // before proceeding with the invocation.
  FreCompletionWaitMode fre_completion_wait_mode =
      FreCompletionWaitMode::kDefault;

  // Browser-specific callback for when the invocation opens a visible panel.
  // Called asynchronously. Not called for hidden invocations
  // (`show_panel = false`) or for inactive background-tab side panels that do
  // not open a visible panel.
  // - When `wait_for_panel_open` is false (or for floating targets), posted
  //   right after showing the panel, before waiting for the client to finish
  //   loading.
  // - When `wait_for_panel_open` is true for a tab target, posted after client
  //   readiness and layout stabilization once showing the instance opened the
  //   panel, even if the panel was subsequently closed or hidden.
  base::OnceClosure on_panel_opened;

  // Browser-specific callback for when the invocation successfully completes.
  // This is called asynchronously.
  base::OnceClosure on_success;

  // Browser-specific callback for when the web client connects (i.e., the
  // initialization handshake with the web client is complete).
  base::OnceCallback<void(base::WeakPtr<GlicInstance>)> on_client_connected;

  // Browser-specific callback for when the invocation fails.
  // This is called asynchronously.
  base::OnceCallback<void(GlicInvokeError)> on_error;

 private:
  friend class GlicInstanceCoordinatorImpl;
  friend class GlicInvokeHandler;

  base::OnceCallback<void(GlicInvokeError, std::string)>
      on_error_with_diagnostics_;
};

// Configuration options for invoking Glic with auto-submit.
struct GlicInvokeWithAutoSubmitOptions {
  GlicInvokeWithAutoSubmitOptions();
  ~GlicInvokeWithAutoSubmitOptions();
  GlicInvokeWithAutoSubmitOptions(GlicInvokeWithAutoSubmitOptions&&);
  GlicInvokeWithAutoSubmitOptions& operator=(GlicInvokeWithAutoSubmitOptions&&);

  // Callback for when the conversation ID is known.
  base::OnceCallback<void(std::string)> on_conversation_id_ready;

  // Whether or not to show the panel on invocation. Doesn't prevent the panel
  // from being shown later and has no impact if the panel is already showing.
  bool show_panel = true;
};

// Handle returned by `Invoke()` and `InvokeWithAutoSubmit()` representing an
// accepted invocation and allowing the caller to cancel only that specific
// invocation while it remains in flight.
class GlicInvocationHandle {
 public:
  GlicInvocationHandle();
  // NOLINTNEXTLINE(google-explicit-constructor)
  GlicInvocationHandle(std::nullptr_t);
  // Implicit conversion from `base::WeakPtr<GlicInstance>` (or derived types
  // such as `MockGlicInstance`) keeps test mocks returning
  // `mock_instance.GetWeakPtr()` ergonomic without cancel plumbing.
  // TODO(b/582416328): Replace implicit `WeakPtr` conversion with an explicit
  // `ForTesting` factory once external mock callers are updated.
  // NOLINTNEXTLINE(google-explicit-constructor)
  GlicInvocationHandle(base::WeakPtr<GlicInstance> instance);
  template <typename T>
    requires(!std::same_as<T, GlicInstance> &&
             std::convertible_to<T*, GlicInstance*>)
  // NOLINTNEXTLINE(google-explicit-constructor)
  GlicInvocationHandle(base::WeakPtr<T> instance)
      : GlicInvocationHandle(base::WeakPtr<GlicInstance>(std::move(instance))) {
  }
  GlicInvocationHandle(base::WeakPtr<GlicInstance> instance,
                       base::RepeatingClosure cancel_closure);
  // Copyable so gMock `testing::Return(mock_instance.GetWeakPtr())` satisfies
  // `WillByDefault()` / `WillRepeatedly()`. `Cancel()` consumes this handle's
  // closure and synchronously destroys the underlying `GlicInvokeHandler`,
  // making any subsequent `Cancel()` on copies a no-op as well.
  GlicInvocationHandle(const GlicInvocationHandle&);
  GlicInvocationHandle& operator=(const GlicInvocationHandle&);
  GlicInvocationHandle(GlicInvocationHandle&&) noexcept;
  GlicInvocationHandle& operator=(GlicInvocationHandle&&) noexcept;
  ~GlicInvocationHandle();

  // Returns true if the invocation was routed to a live instance; it may
  // already have finished.
  explicit operator bool() const { return static_cast<bool>(instance_); }

  base::WeakPtr<GlicInstance> instance() const { return instance_; }

  // Cancels this specific invocation with `GlicInvokeError::kCancelled` if it
  // is still in flight; no-op once the invocation has finished, been
  // superseded, or already been cancelled. Destroying the handle without
  // calling `Cancel()` leaves an in-flight invocation running.
  void Cancel();

 private:
  base::WeakPtr<GlicInstance> instance_;
  base::RepeatingClosure cancel_closure_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_PUBLIC_GLIC_INVOKE_OPTIONS_H_
