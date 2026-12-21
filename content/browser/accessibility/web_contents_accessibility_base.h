// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_ACCESSIBILITY_WEB_CONTENTS_ACCESSIBILITY_BASE_H_
#define CONTENT_BROWSER_ACCESSIBILITY_WEB_CONTENTS_ACCESSIBILITY_BASE_H_

#include <optional>
#include <vector>

#include "base/android/jni_string.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "content/browser/accessibility/web_contents_accessibility.h"
#include "content/common/content_export.h"
#include "content/public/android/content_jni_headers/WebContentsAccessibilityImpl_shared_jni.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/node_hash_map.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/accessibility/platform/ax_android_constants.h"
#include "ui/accessibility/platform/ax_node_id_delegate.h"
#include "ui/accessibility/platform/ax_style_data.h"
#include "ui/accessibility/platform/ax_unique_id.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace ui {
enum class AXOffscreenResult;
class MotionEventAndroid;
struct AXTreeUpdate;
}  // namespace ui

namespace content {

namespace {
// The maximum number of TYPE_WINDOW_CONTENT_CHANGED events to fire in one
// atomic update before we give up and fire it on the root node instead.
constexpr int kMaxContentChangedEventsToFire = 5;

// The number of 'ticks' on a slider when no step value is defined. The value
// of 20 implies 20 steps, or a 5% move with each increment/decrement action.
constexpr int kDefaultNumberOfTicksForSliders = 20;

// Max dimensions for the image data of a node.
constexpr gfx::Size kMaxImageSize = gfx::Size(2000, 2000);
}  // namespace

class BrowserAccessibilityAndroid;
class BrowserAccessibilityManagerAndroid;
class WebContents;
class WebContentsImpl;
class ScopedAccessibilityMode;

// Bridges BrowserAccessibilityManagerAndroid and Java WebContentsAccessibility.
// A RenderWidgetHostConnector runs behind to manage the connection. Referenced
// by BrowserAccessibilityManagerAndroid for main frame only.
// The others for subframes should acquire this instance through the root
// manager to access Java layer.
//
// Owned by |Connector|, and destroyed together when the associated web contents
// is destroyed.
class CONTENT_EXPORT WebContentsAccessibilityBase
    : public WebContentsAccessibility,
      public WebContentsObserver,
      public ui::AXNodeIdDelegate {
 public:
  explicit WebContentsAccessibilityBase(WebContents* web_contents);
  explicit WebContentsAccessibilityBase(
      const ui::AXTreeUpdate* ax_tree_snapshot);

  WebContentsAccessibilityBase(const WebContentsAccessibilityBase&) = delete;
  WebContentsAccessibilityBase& operator=(const WebContentsAccessibilityBase&) =
      delete;

  ~WebContentsAccessibilityBase() override;

  // WebContentsObserver:
  void InnerWebContentsAttached(WebContents* inner_web_contents,
                                RenderFrameHost* render_frame_host) override;

  // ui::AXNodeIdDelegate:
  ui::AXPlatformNodeId GetOrCreateAXNodeUniqueId(
      ui::AXNodeID ax_node_id) override;
  void OnAXNodeDeleted(ui::AXNodeID ax_node_id) override;

  // Notify the root BrowserAccessibilityManager that this is the
  // `WebContentsAccessibilityBase` it should talk to.
  void UpdateBrowserAccessibilityManager();

  void OnTooltipCleared();

  // --------------------------------------------------------------------------
  // Methods called from Java via JNI
  // --------------------------------------------------------------------------

  void DeleteEarly(JNIEnv* env);

  // To communicate over the JNI bridge, a BrowserAccessibilityManager needs to
  // have a reference to |this| object. There may be multiple BAMs for a given
  // frame, but on the Java-side there will be one WebContentsAccessibilityImpl.
  // We connect only the root BAM to WCAI through a WeakPtr to |this| instance.
  // We get the root BAM from the primary frame of the RenderFrameHostImpl for
  // the webContents that is associated with this instance.
  //
  // Note: The root BAM may be null during construction, unless the BAM creation
  // precedes render view updates for the associated web contents. If the root
  // BAM is still null, this method does not connect the instances. The
  // Java-side code will make a connection request on every attempt the Android
  // Framework makes to get an AccessibilityNodeProvider, until the root manager
  // is connected to |this| (See #IsRootManagerConnected, below). This may
  // happen multiple times. See WebContentsAccessibilityImpl.java for more info.
  void ConnectInstanceToRootManager(JNIEnv* env);
  bool IsRootManagerConnected(JNIEnv* env);
  bool IsAXModeChangeAllowed(JNIEnv* env);

  // This method should only be used by the Auto-Disable accessibility feature.
  //
  // This method "turns off" the renderer-side accessibility engine. First, it
  // will reset the weak reference that the root BAM has to |this| (which will
  // disable the C++ -> Java bridge), then it will clear objects in memory.
  //
  // Note: Calling this method should be preceded by calling {SetBrowserAXMode}
  void DisableRendererAccessibility(JNIEnv* env);

  // This method should only be used by the Auto-Disable accessibility feature.
  //
  // This method "turns on" the renderer-side accessibility engine, and builds
  // the connections needed to communicate over the C++ -> Java bridge. It will
  // perform the opposite operation as the teardown method above.
  //
  // Note: Calling this method should be followed by calling {SetBrowserAXMode}
  void ReEnableRendererAccessibility(
      JNIEnv* env,
      jni_zero::JavaRef<JWebContents> jweb_contents);

  // This method turns on the renderer-side accessibility engine for this
  // web contents.
  void SetBrowserAXMode(JNIEnv* env,
                        bool is_known_screen_reader_enabled,
                        bool is_complex_accessibility_service_enabled,
                        bool is_form_controls_candidate,
                        bool is_on_screen_mode_candidate,
                        bool is_any_accessibility_service_enabled,
                        bool is_auto_disable_candidate = true);

  jni_zero::ScopedJavaLocalRef<jstring> GetSupportedHtmlElementTypes(
      JNIEnv* env);

  void SetAllowImageDescriptions(JNIEnv* env, bool allow_image_descriptions);
  void SetPasswordRules(JNIEnv* env,
                        bool should_respect_displayed_password_text,
                        bool should_expost_password_text);

  // Tree methods.
  int32_t GetRootId(JNIEnv* env);
  size_t GetAccessibilityTreeSizeForExperiment(JNIEnv* env);
  bool IsNodeValid(JNIEnv* env, int32_t id);

  void HitTest(JNIEnv* env, int32_t x, int32_t y);

  // Methods to get information about a specific node.
  bool IsEditableText(JNIEnv* env, int32_t id);
  bool IsFocused(JNIEnv* env, int32_t id);
  bool IsTextSelectable(JNIEnv* env, int32_t id);
  jni_zero::ScopedJavaLocalRef<jintArray> GetAbsolutePositionForNode(
      JNIEnv* env,
      int32_t unique_id);

  // Populate Java accessibility data structures with info about a node.
  bool UpdateCachedAccessibilityNodeInfo(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      int32_t id);
  bool PopulateAccessibilityNodeInfo(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      int32_t id);
  bool PopulateAccessibilityEvent(JNIEnv* env,
                                  jni_zero::JavaRef<JAccessibilityEvent> event,
                                  int32_t id,
                                  int32_t event_type);

  // Perform actions.

  // Request that Blink perform a click action on node `id`. Returns false and
  // does not make the request if the node does not exist, is disabled, or is a
  // child of a disabled control.
  bool Click(JNIEnv* env, int32_t id);

  // Request the Blink focus node `id`. Returns false and does not make the
  // request if the node does not exist.
  bool Focus(JNIEnv* env, int32_t id);

  // Request the Blink un-focus node `id`. Returns false and does not make the
  // request if the node does not exist.
  bool Blur(JNIEnv* env);

  int32_t GetFocus(JNIEnv* env);

  // Request the Blink expand node `id`. Returns false and does not make the
  // request if the node does not exist.
  bool Expand(JNIEnv* env, int32_t id);

  // Request the Blink collapse node `id`. Returns false and does not make the
  // request if the node does not exist.
  bool Collapse(JNIEnv* env, int32_t id);

  // Request the Blink scroll node `id` into view. Returns false and does not
  // make the request if the node does not exist.
  bool ScrollToMakeNodeVisible(JNIEnv* env, int32_t id);

  // Request the Blink set the text of node `id` to `value`. Returns false and
  // does not make the request if the node does not exist.
  bool SetTextFieldValue(JNIEnv* env,
                         int32_t id,
                         jni_zero::JavaRef<jstring> value);

  // Request the Blink select the contents of node `id` between `start` and
  // `end`. Returns false and does not make the request if the node does not
  // exist.
  bool SetSelection(JNIEnv* env, int32_t id, int32_t start, int32_t end);

  // Request that Blink set an extended selection from `start_node_offset` in
  // `start_node_id` to `end_node_offset` in `end_node_id`. Returns false and
  // does not make the request if node `id` does not exist, either of the
  // `(node_id, node_offset, offset_type)` triples is not a valid selection
  // position, or if the range they form is invalid.
  bool SetExtendedSelection(JNIEnv* env,
                            int32_t id,
                            int32_t start_node_id,
                            int32_t start_node_offset,
                            int32_t start_offset_type,
                            int32_t end_node_id,
                            int32_t end_node_offset,
                            int32_t end_offset_type);

  // Request that Blink clear an extended selection on node `id`. Returns false
  // and does not make the request if the node does not exist.
  bool ClearExtendedSelection(JNIEnv* env, int32_t id);

  // Dispatch Cut, Copy, Paste, or IME Enter (`ax::mojom::Action`) through
  // `RenderAccessibility` so it stays ordered with deferred accessibility edit
  // actions when `kAccessibilityAsyncActions` is enabled. Returns false when
  // the feature is disabled or the target frame/node is unavailable so Java
  // falls back to the legacy WebContents / ImeAdapter path.
  bool PerformEditAction(JNIEnv* env, int32_t id, int32_t action);

  // Request that Blink adjust the slider on node `id`, incrementing or
  // decrementing according to `increment`. Returns false and does not make the
  // request if the node does not exist, is disabled, or is not a slider.
  bool AdjustSlider(JNIEnv* env, int32_t id, bool increment);

  // Request the Blink show the context menu on node `id`. Returns false and
  // does not make the request if the node does not exist.
  bool ShowContextMenu(JNIEnv* env, int32_t id);

  // Programmatically show tooltip for the AXNode with the given ID; return true
  // if request is passed on to browser accessibility manager, false if node is
  // not found.
  bool ShowTooltip(JNIEnv* env, int32_t id);

  // Programmatically hide tooltip for the AXNode with the given ID; return true
  // if request is passed on to browser accessibility manager, false if node is
  // not found.
  bool HideTooltip(JNIEnv* env, int32_t id);

  // Return the id of the next node in tree order in the direction given by
  // |forwards|, starting with |start_id|, that matches |element_type|,
  // where |element_type| is a special uppercase string from TalkBack or
  // BrailleBack indicating general categories of web content like
  // "SECTION" or "CONTROL".  Return 0 if not found.
  // Use |can_wrap_to_last_element| to specify if a backwards search can wrap
  // around to the last element. This is used to expose the last HTML element
  // upon swiping backwards into a WebView.
  int32_t FindElementType(JNIEnv* env,
                          int32_t start_id,
                          jni_zero::JavaRef<jstring> element_type_str,
                          bool forwards,
                          bool can_wrap_to_last_element,
                          bool use_default_predicate,
                          bool is_known_screen_reader_enabled,
                          bool is_only_one_accessibility_service_enabled);

  // Respond to a ACTION_[NEXT/PREVIOUS]_AT_MOVEMENT_GRANULARITY action
  // and move the cursor/selection within the given node id. We keep track
  // of our own selection in BrowserAccessibilityManager.java for static
  // text, but if this is an editable text node, updates the selected text
  // in Blink, too, and either way calls
  // Java_BrowserAccessibilityManager_finishGranularityMove with the result.
  bool MoveAtGranularity(JNIEnv* env,
                         int32_t granularity,
                         bool extend_selection,
                         int32_t id,
                         int32_t cursor_index,
                         bool forwards);

  // Move accessibility focus. This sends a message to the renderer to
  // clear accessibility focus on the previous node and set accessibility
  // focus on the current node. This isn't exposed to the open web, but used
  // internally.
  //
  // In addition, when a node gets accessibility focus we asynchronously
  // load inline text boxes for this node only, enabling more accurate
  // movement by granularities on this node.
  void MoveAccessibilityFocus(JNIEnv* env,
                              int32_t old_unique_id,
                              int32_t new_unique_id);

  // Sets the sequential focus starting point. This sends a message to the
  // renderer. The sequential focus starting point sets the node on which
  // tab/shift tab should continue without actually changing input focus.
  bool SetSequentialFocusStartingPoint(JNIEnv* env, int32_t unique_id);

  // Returns true if the object is a slider.
  bool IsSlider(JNIEnv* env, int32_t id);

  // Accessibility methods to support navigation for autofill popup.
  void OnAutofillPopupDisplayed(JNIEnv* env);
  void OnAutofillPopupDismissed(JNIEnv* env);
  int32_t GetIdForElementAfterElementHostingAutofillPopup(JNIEnv* env);
  bool IsAutofillPopupNode(JNIEnv* env, int32_t id);

  // Scrolls any scrollable container by about 80% of one page in the
  // given direction, or 100% in the case of page scrolls.
  bool Scroll(JNIEnv* env, int32_t id, int direction, bool is_page_scroll);

  // Sets value for range type nodes.
  bool SetRangeValue(JNIEnv* env, int32_t id, float value);

  // Responds to a hover event without relying on the renderer for hit testing.
  bool OnHoverEventNoRenderer(JNIEnv* env, float x, float y);

  // Returns true if the given subtree has inline text box data, or if there
  // aren't any to load.
  bool AreInlineTextBoxesLoaded(JNIEnv* env, int32_t id);

  // Returns the length of the text node.
  int32_t GetTextLength(JNIEnv* env, int32_t id);

  // Add a fake spelling error for testing spelling spannables.
  void AddSpellingErrorForTesting(JNIEnv* env,
                                  int32_t id,
                                  int32_t start_offset,
                                  int32_t end_offset);

  // Request loading inline text boxes for a given node.
  void LoadInlineTextBoxes(JNIEnv* env, int32_t id);
  void RecordInlineTextBoxMetrics(bool from_focus);

  // Get the bounds of each character for a given static text node,
  // starting from index |start| with length |len|. The resulting array
  // of ints is 4 times the length |len|, with the bounds being returned
  // as (left, top, right, bottom) in that order corresponding to a
  // android.graphics.RectF.
  jni_zero::ScopedJavaLocalRef<jintArray> GetCharacterBoundingBoxes(
      JNIEnv* env,
      int32_t id,
      int32_t start,
      int32_t len);

  // Get the image data for a given node. If no image data is available, this
  // will call through to |BrowserAccessibilityManager| to populate the data
  // asynchronously so the next time the method is called the data is ready.
  bool GetImageData(JNIEnv* env,
                    jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
                    int32_t unique_id,
                    bool has_sent_previous_request);

  // Get the paint order for a given node.
  int32_t GetPaintOrder(JNIEnv* env, int32_t unique_id);

  // Request layout based actions for a given node.
  void RequestLayoutBasedActions(
      JNIEnv* env,
      int32_t unique_id,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info);

  void UpdateFrameInfo(float page_scale);

  virtual bool IsNodeLikelyKnownByAndroidFrameworkForExperiment(
      int32_t unique_id);

  // Set a new max for TYPE_WINDOW_CONTENT_CHANGED events to fire.
  void SetMaxContentChangedEventsToFireForTesting(JNIEnv* env,
                                                  int32_t maxEvents) {
    // Consider a new |maxEvents| value of -1 to mean to reset to the default.
    if (maxEvents == -1) {
      max_content_changed_events_to_fire_ = kMaxContentChangedEventsToFire;
    } else {
      max_content_changed_events_to_fire_ = maxEvents;
    }
  }

  // Get the current max for TYPE_WINDOW_CONTENT_CHANGED events to fire.
  int32_t GetMaxContentChangedEventsToFireForTesting(JNIEnv* env) {
    return max_content_changed_events_to_fire_;
  }

  // Reset count of content changed events fired this atomic update.
  void ResetContentChangedEventsCounter() { content_changed_events_ = 0; }

  // Call the BrowserAccessibilityManager to trigger an kEndOfTest event.
  void SignalEndOfTestForTesting(JNIEnv* env);

  bool HasScopedAXModeForTesting(JNIEnv* env);

  bool AreAllChildTreesLoadedForTesting(JNIEnv* env);

  // Helper methods to wrap strings with a JNI-friendly cache.
  // Note: This cache is only meant for common strings that might be shared
  //       across many nodes (e.g. role or role description), which have a
  //       finite number of possibilities. Do not use it for page content.
  jni_zero::ScopedJavaLocalRef<JWebContentsAccessibilityImpl> GetJavaObject(
      JNIEnv* env) const;

  const jni_zero::ScopedJavaGlobalRef<jstring>& GetCanonicalJNIString(
      JNIEnv* env,
      std::string_view str) {
    return GetCanonicalJNIString(env, base::UTF8ToUTF16(str));
  }

  const jni_zero::ScopedJavaGlobalRef<jstring>& GetCanonicalJNIString(
      JNIEnv* env,
      std::u16string_view str) {
    auto& slot = common_string_cache_[str];
    if (!slot) {
      // Otherwise, convert the string and add it to the cache, then return.
      slot = base::android::ConvertUTF16ToJavaString(env, str);
      // TODO(crbug.com/574734481): CHECK-exclusion: Convert to a CHECK once we
      // are confident it won't be triggered.
      DCHECK(common_string_cache_.size() < 500);
    }

    return slot;
  }

  // --------------------------------------------------------------------------
  // Methods called from the BrowserAccessibilityManager
  // --------------------------------------------------------------------------

  // State values that affect tree/node construction, so they must be called
  // from the BrowserAccessibilityManagerAndroid. The value of these depends on
  // user settings available in Java-side code, passed here through the JNI.
  bool should_allow_image_descriptions() const {
    return allow_image_descriptions_;
  }

  // Gets the accessibility focused node from Java-side code. Must be called
  // from BrowserAccessibilityManagerAndroid.
  BrowserAccessibilityAndroid* GetAccessibilityFocus() const;

  void HandlePageLoaded(int32_t unique_id);
  // If |set_subtree_changed| is true, the TYPE_WINDOW_CONTENT_CHANGED event
  // will signal that this change is affecting its underlying subtree.
  virtual void HandleContentChanged(int32_t unique_id,
                                    bool set_subtree_changed);
  virtual void HandleFocusChanged(int32_t unique_id,
                                  bool is_root_or_frame_root);
  void HandleCheckStateChanged(int32_t unique_id);
  void HandleClicked(int32_t unique_id);
  void HandleMenuOpened(int32_t unique_id);
  virtual void HandleWindowContentChange(int32_t unique_id, int32_t subType);
  void HandleScrollPositionChanged(int32_t unique_id);
  virtual void HandleSortDirectionChanged(int32_t unique_id);
  void HandleScrolledToAnchor(int32_t unique_id);
  // Fires `HandlePaneOpened()` for a dialog (`kDialog` / `kAlertDialog`) unless
  // it has already been announced as the active or most recently opened dialog.
  void HandleDialogPaneOpened(int32_t unique_id);
  // Clears `last_opened_dialog_unique_id_` if it matches `unique_id`, so a
  // dialog that reopens with the same unique ID can announce again.
  void ClearLastOpenedDialog(int32_t unique_id);
  virtual void HandlePaneOpened(int32_t unique_id);
  virtual void HandlePaneClosed(int32_t unique_id);
  // Dispatches events for atomic live region changes over the JNI Bridge.
  void HandleAtomicLiveRegionChanged(
      BrowserAccessibilityAndroid& android_root_node);
  // Dispatches LIVE_REGION_NODE_CHANGED AxGeneratedEvents over the JNI Bridge.
  void HandleLiveRegionNodeChanged(int32_t unique_id);
  void HandleDefaultActionVerbChanged(int32_t unique_id);
  virtual void HandleActiveDescendantChanged(int32_t unique_id);
  virtual void HandleTextSelectionChanged(int32_t unique_id);
  virtual void HandleEditableTextChanged(int32_t unique_id, int32_t subType);
  void HandleSliderChanged(int32_t unique_id);
  void SendDelayedWindowContentChangedEvent();
  // Handles value changes triggered by increment/decrement spinbutton
  // intents. Note: These intents are only generated for native
  // spinbuttons (e.g. via arrow up/down), forcing full text
  // announcement for them.
  void HandleSpinButtonStepIntent(int32_t unique_id);
  bool OnHoverEvent(const ui::MotionEventAndroid& event);
  void HandleHover(int32_t unique_id);
  virtual void HandleNavigate(int32_t root_id);
  void HandleInitialLoadComplete(int32_t root_id);
  void UpdateMaxNodesInCache();
  void ClearNodeInfoCacheForGivenId(int32_t unique_id);
  void ValidateA11yCacheForExperiment();
  virtual void HandleEndOfTestSignal();
  std::u16string GenerateAccessibilityNodeInfoString(int32_t unique_id);

  base::WeakPtr<WebContentsAccessibilityBase> GetWeakPtr();

  jni_zero::ScopedJavaLocalRef<jintArray> GetChildIdsForTesting(
      JNIEnv* env,
      int32_t unique_id);

  jni_zero::ScopedJavaLocalRef<jintArray> GetChildIdsForExperiment(
      JNIEnv* env,
      int32_t unique_id);

  jint GetParentIdForTesting(JNIEnv* env, int32_t unique_id);

  jni_zero::ScopedJavaLocalRef<jintArray> GetLabeledByNodeIdsForTesting(
      JNIEnv* env,
      int32_t unique_id);

  jni_zero::ScopedJavaLocalRef<jintArray> GetExtendedSelection(
      JNIEnv* env,
      int32_t unique_id);

  // Returns the selection range as text offsets for the given node.
  // Returns nullptr if neither selection start nor end is on the given node, or
  // `kAXAndroidUndefinedSelectionIndex` if either selection start or end is
  // not on it.
  jni_zero::ScopedJavaLocalRef<jintArray> GetSelectionAsTextOffsetsForNode(
      JNIEnv* env,
      int32_t unique_id);

 private:
  friend class MockWebContentsAccessibilityBase;

  WebContentsAccessibilityBase();

  BrowserAccessibilityManagerAndroid* GetRootBrowserAccessibilityManager()
      const;

  BrowserAccessibilityAndroid* GetAXFromUniqueID(int32_t unique_id) const;

  bool IsAccessibilityFocused(BrowserAccessibilityAndroid* node) const;

  void PopulateAccessibilityNodeInfoChildIds(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoBooleanAttributes(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoActionAttributes(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoBaseAttributes(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node,
      int parent_id);

  void PopulateAccessibilityNodeInfoText(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoTextWithFormatting(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoTextWithoutFormatting(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoViewIdResourceName(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoCollectionInfo(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoCollectionItemInfo(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoRangeInfo(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoPaneTitle(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoSelection(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void PopulateAccessibilityNodeInfoMathAttributes(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      BrowserAccessibilityAndroid* node);

  void UpdateAccessibilityNodeInfoBoundsRect(
      JNIEnv* env,
      jni_zero::JavaRef<JAccessibilityNodeInfoBuilder> obj,
      jni_zero::JavaRef<JAccessibilityNodeInfoCompat> info,
      int32_t id,
      BrowserAccessibilityAndroid* node);

  gfx::Rect GetAbsoluteBoundsForNode(
      BrowserAccessibilityAndroid* node,
      ui::AXOffscreenResult* offscreen_result = nullptr);

  jni_zero::ScopedJavaLocalRef<JMap<jstring, JArray<JArray<int32_t>>>>
  ToJavaCanonicalStringRangesMap(
      JNIEnv* env,
      const std::optional<
          absl::flat_hash_map<std::string, ui::AXStyleData::RangePairs>>& attrs,
      int* ranges_count);

  raw_ptr<WebContentsImpl> web_contents_;

  bool frame_info_initialized_;

  // True if this instance should allow image descriptions, false if the
  // feature should be disabled (dependent on embedder behavior). Default false.
  bool allow_image_descriptions_ = false;

  float page_scale_ = 1.f;

  // Current max number of events to fire, mockable for unit tests
  int max_content_changed_events_to_fire_ = kMaxContentChangedEventsToFire;

  // A count of the number of TYPE_WINDOW_CONTENT_CHANGED events we've
  // fired during a single atomic update.
  int content_changed_events_ = 0;

  // A map of |jstring| objects for classname, role, role description, invalid
  // error, and language strings that are a finite set of strings that need to
  // regularly be converted to Java strings and passed over the JNI.
  absl::node_hash_map<std::u16string, jni_zero::ScopedJavaGlobalRef<jstring>>
      common_string_cache_;

  // Manages the connection between web contents and the RenderFrameHost that
  // receives accessibility events.
  // Owns itself, and destroyed upon WebContentsObserver::WebContentsDestroyed.
  class Connector;
  raw_ptr<Connector> connector_ = nullptr;

  // A mapping of each AXNodeID managed by `snapshot_root_manager_`, which is
  // only unique within its renderer, to an AXUniqueId, which is unique within
  // the scope of the web contents.
  absl::flat_hash_map<ui::AXNodeID, ui::AXUniqueId> ax_unique_ids_;

  // This isn't associated with a real WebContents and is only populated when
  // this class is constructed with a ui::AXTreeUpdate.
  std::unique_ptr<BrowserAccessibilityManagerAndroid> snapshot_root_manager_;

  std::unique_ptr<ScopedAccessibilityMode> scoped_accessibility_mode_;

  // ScopedAccessibilityMode instances for attached inner WebContents (e.g.
  // GuestView / SlimWebViewGuest), which do not have their own Java
  // WebContentsAccessibilityImpl and delegate to the outer instance.
  std::vector<std::unique_ptr<ScopedAccessibilityMode>>
      inner_scoped_accessibility_modes_;

  // Tracks the unique ID of the node currently showing a tooltip so the
  // tooltip can still be hidden if the node becomes ignored or deleted.
  int32_t tooltip_showing_unique_id_ = ui::kAXAndroidInvalidViewId;

  int32_t active_dialog_unique_id_ = ui::kAXAndroidInvalidViewId;
  int32_t last_opened_dialog_unique_id_ = ui::kAXAndroidInvalidViewId;

  bool should_announce_full_text_ = false;

  base::WeakPtrFactory<WebContentsAccessibilityBase> weak_ptr_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_ACCESSIBILITY_WEB_CONTENTS_ACCESSIBILITY_BASE_H_
