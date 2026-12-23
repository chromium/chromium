// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"

#include <stdint.h>

#include <algorithm>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/page/page_visibility_state.mojom-blink.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/strings/grit/blink_strings.h"
#include "third_party/blink/public/web/web_ax_object.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_input_element.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_aria_notification_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_keyboard_event_init.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_view_transition_callback.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_lifecycle.h"
#include "third_party/blink/renderer/core/dom/document_parser.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/editing/editor.h"
#include "third_party/blink/renderer/core/events/keyboard_event.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/permissions_policy/permissions_policy_parser.h"
#include "third_party/blink/renderer/core/testing/mock_function_scope.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/core/view_transition/dom_view_transition.h"
#include "third_party/blink/renderer/core/view_transition/view_transition.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_supplement.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_test_utils.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_utils.h"
#include "third_party/blink/renderer/modules/accessibility/aria_notification.h"
#include "third_party/blink/renderer/modules/accessibility/ax_node_object.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object_cache_impl.h"
#include "third_party/blink/renderer/modules/accessibility/ax_position.h"
#include "third_party/blink/renderer/modules/accessibility/ax_post_layout_callback_queue.h"
#include "third_party/blink/renderer/modules/accessibility/ax_relation_cache.h"
#include "third_party/blink/renderer/modules/accessibility/testing/accessibility_test.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/stack_util.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/gfx/geometry/rect.h"

#if BUILDFLAG(IS_WIN)
#include "third_party/blink/public/web/win/web_font_rendering.h"
#endif

namespace blink {

namespace {

class PasswordRevealLocalePlatformSupport : public TestingPlatformSupport {
 public:
  WebString QueryLocalizedString(int resource_id) override {
    switch (resource_id) {
      case IDS_FORM_PASSWORD_SHOWN:
        return WebString("Password shown");
      case IDS_FORM_PASSWORD_HIDDEN:
        return WebString("Password hidden");
      default:
        return TestingPlatformSupport::QueryLocalizedString(resource_id);
    }
  }
};

}  // namespace

TEST_F(AccessibilityTest, PasswordRevealAnnouncesVisibility) {
  ScopedTestingPlatformSupport<PasswordRevealLocalePlatformSupport>
      platform_support;
  ScopedAriaNotifyForTest scoped_aria_notify(true);
  ScopedPasswordRevealForTest scoped_password_reveal(true);
  GetFocusController().SetActive(true);
  GetFocusController().SetFocused(true);
  SetBodyInnerHTML("<input id=password type=password style='width: 300px'>");

  auto* input = To<HTMLInputElement>(GetElementById("password"));
  input->Focus();
  GetDocument().execCommand("insertText", false, "a", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  Element* button = input->UserAgentShadowRoot()->getElementById(
      shadow_element_names::kIdPasswordRevealButton);
  ASSERT_TRUE(button);
  AXObject* ax_input = GetAXObjectByElementId("password");
  ASSERT_TRUE(ax_input);
  AXObjectCacheImpl& cache = GetAXObjectCache();

  auto expect_notification = [&](const String& expected) {
    AriaNotifications notifications = cache.RetrieveAriaNotifications(ax_input);
    ASSERT_EQ(1u, notifications.Size());
    EXPECT_EQ(expected, notifications.begin()->Announcement());
  };
  auto press_alt_f8 = [&]() {
    KeyboardEventInit* init = KeyboardEventInit::Create();
    init->setKey("F8");
    init->setAltKey(true);
    auto* event =
        MakeGarbageCollected<KeyboardEvent>(event_type_names::kKeydown, init);
    input->DispatchEvent(*event);
  };

  press_alt_f8();
  EXPECT_TRUE(input->ShouldRevealPassword());
  expect_notification("Password shown");
  press_alt_f8();
  EXPECT_FALSE(input->ShouldRevealPassword());
  expect_notification("Password hidden");

  button->DispatchSimulatedClick(nullptr);
  EXPECT_TRUE(input->ShouldRevealPassword());
  expect_notification("Password shown");
  button->DispatchSimulatedClick(nullptr);
  EXPECT_FALSE(input->ShouldRevealPassword());
  expect_notification("Password hidden");

  input->SetShouldRevealPassword(false,
                                 PasswordVisibilityAnnouncement::kAnnounce);
  EXPECT_EQ(0u, cache.RetrieveAriaNotifications(ax_input).Size());

  input->SetShouldRevealPassword(true,
                                 PasswordVisibilityAnnouncement::kAnnounce);
  expect_notification("Password shown");
  input->SetShouldRevealPassword(true,
                                 PasswordVisibilityAnnouncement::kAnnounce);
  EXPECT_EQ(0u, cache.RetrieveAriaNotifications(ax_input).Size());

  input->SetShouldRevealPassword(false,
                                 PasswordVisibilityAnnouncement::kAnnounce);
  expect_notification("Password hidden");
  input->SetShouldRevealPassword(false,
                                 PasswordVisibilityAnnouncement::kAnnounce);
  EXPECT_EQ(0u, cache.RetrieveAriaNotifications(ax_input).Size());

  input->SetShouldRevealPassword(true,
                                 PasswordVisibilityAnnouncement::kAnnounce);
  expect_notification("Password shown");
  ASSERT_EQ(input, GetDocument().FocusedElement());
  input->blur();
  EXPECT_FALSE(input->ShouldRevealPassword());
  EXPECT_EQ(0u, cache.RetrieveAriaNotifications(ax_input).Size());

  input->SetShouldRevealPassword(true,
                                 PasswordVisibilityAnnouncement::kAnnounce);
  ASSERT_TRUE(input->ShouldRevealPassword());
  expect_notification("Password shown");
  input->setValueForBinding("updated password", ASSERT_NO_EXCEPTION);
  EXPECT_EQ("updated password", input->Value());
  EXPECT_FALSE(input->ShouldRevealPassword());
  EXPECT_EQ(0u, cache.RetrieveAriaNotifications(ax_input).Size());
}

TEST_F(AccessibilityTest, PasswordRevealDoesNotAnnounceProgrammaticChanges) {
  ScopedTestingPlatformSupport<PasswordRevealLocalePlatformSupport>
      platform_support;
  ScopedAriaNotifyForTest scoped_aria_notify(true);
  ScopedPasswordRevealForTest scoped_password_reveal(true);
  SetBodyInnerHTML(
      "<input id=password type=password>"
      "<input id=confirmation type=password>");

  auto* password = To<HTMLInputElement>(GetElementById("password"));
  auto* confirmation = To<HTMLInputElement>(GetElementById("confirmation"));
  AXObject* ax_password = GetAXObjectByElementId("password");
  AXObject* ax_confirmation = GetAXObjectByElementId("confirmation");
  ASSERT_TRUE(ax_password);
  ASSERT_TRUE(ax_confirmation);
  AXObjectCacheImpl& cache = GetAXObjectCache();

  for (bool reveal : {true, false}) {
    WebInputElement(password).SetShouldRevealPassword(reveal);
    WebInputElement(confirmation).SetShouldRevealPassword(reveal);
    EXPECT_EQ(reveal, password->ShouldRevealPassword());
    EXPECT_EQ(reveal, confirmation->ShouldRevealPassword());
    EXPECT_EQ(0u, cache.RetrieveAriaNotifications(ax_password).Size());
    EXPECT_EQ(0u, cache.RetrieveAriaNotifications(ax_confirmation).Size());
  }
}

TEST_F(AccessibilityTest, PasswordRevealRespectsPermissionsPolicy) {
  ScopedTestingPlatformSupport<PasswordRevealLocalePlatformSupport>
      platform_support;
  ScopedAriaNotifyForTest scoped_aria_notify(true);
  ScopedPasswordRevealForTest scoped_password_reveal(true);
  GetFocusController().SetActive(true);
  GetFocusController().SetFocused(true);
  SetBodyInnerHTML("<input id=password type=password style='width: 300px'>");

  ExecutionContext* context = GetDocument().GetExecutionContext();
  network::ParsedPermissionsPolicy policy;
  DisallowFeature(network::mojom::PermissionsPolicyFeature::kAriaNotify,
                  policy);
  context->GetSecurityContext().SetPermissionsPolicy(
      network::PermissionsPolicy::CreateFromParsedPolicy(
          policy, context->GetSecurityOrigin()->ToUrlOrigin()));
  ASSERT_FALSE(context->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kAriaNotify));

  auto* input = To<HTMLInputElement>(GetElementById("password"));
  input->Focus();
  GetDocument().execCommand("insertText", false, "a", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  Element* button = input->UserAgentShadowRoot()->getElementById(
      shadow_element_names::kIdPasswordRevealButton);
  ASSERT_TRUE(button);
  AXObject* ax_input = GetAXObjectByElementId("password");
  ASSERT_TRUE(ax_input);
  AXObjectCacheImpl& cache = GetAXObjectCache();

  for (bool reveal : {true, false}) {
    button->DispatchSimulatedClick(nullptr);
    EXPECT_EQ(reveal, input->ShouldRevealPassword());
    EXPECT_EQ(0u, cache.RetrieveAriaNotifications(ax_input).Size());
  }
}

// TODO(nektar): Break test up into multiple tests.
TEST_F(AccessibilityTest, IsARIAWidget) {
  String test_content =
      "<body>"
      "<span id=\"plain\">plain</span><br>"
      "<span id=\"button\" role=\"button\">button</span><br>"
      "<span id=\"button-parent\" "
      "role=\"button\"><span>button-parent</span></span><br>"
      "<span id=\"button-caps\" role=\"BUTTON\">button-caps</span><br>"
      "<span id=\"button-second\" role=\"another-role "
      "button\">button-second</span><br>"
      "<span id=\"aria-bogus\" aria-bogus=\"bogus\">aria-bogus</span><br>"
      "<span id=\"aria-selected\" aria-selected>aria-selected</span><br>"
      "<span id=\"haspopup\" "
      "aria-haspopup=\"true\">aria-haspopup-true</span><br>"
      "<div id=\"focusable\" tabindex=\"1\">focusable</div><br>"
      "<div tabindex=\"2\"><div "
      "id=\"focusable-parent\">focusable-parent</div></div><br>"
      "</body>";

  SetBodyInnerHTML(test_content);
  Element* root(GetDocument().documentElement());
  EXPECT_FALSE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("plain"))));
  EXPECT_TRUE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("button"))));
  EXPECT_TRUE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("button-parent"))));
  EXPECT_TRUE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("button-caps"))));
  EXPECT_TRUE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("button-second"))));
  EXPECT_FALSE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("aria-bogus"))));
  EXPECT_TRUE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("aria-selected"))));
  EXPECT_TRUE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("haspopup"))));
  EXPECT_TRUE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("focusable"))));
  EXPECT_TRUE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("focusable-parent"))));

  // A focusable <body> (e.g. via tabindex="-1") should not cause every element
  // on the page to be treated as inside a focusable element, because traversal
  // stops at <body>.
  GetDocument().body()->setAttribute(html_names::kTabindexAttr,
                                     AtomicString("-1"));
  EXPECT_FALSE(AXObjectCache::IsInsideFocusableElementOrARIAWidget(
      *root->getElementById(AtomicString("plain"))));
}

TEST_F(AccessibilityTest, HistogramTest) {
  SetBodyInnerHTML("<body><button>Press Me</button></body>");

  auto& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeBasic);

  // No logs initially.
  base::HistogramTester histogram_tester;
  histogram_tester.ExpectTotalCount(
      "Accessibility.Performance.AXObjectCacheImpl.Snapshot", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.Performance.AXObjectCacheImpl.Incremental", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.Performance.AXObjectCacheImpl.Incremental.Float", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.Performance.AXObjectCacheImpl.Incremental.Int", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.Performance.AXObjectCacheImpl.Incremental.HTML", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.Performance.AXObjectCacheImpl.Incremental.String", 0);

  {
    ui::AXTreeUpdate response;
    // Create a secondary AXObjectCache for a snapshot.
    Member<blink::AXObjectCache> snapshot_cache =
        blink::AXObjectCache::CreateSnapshotter(GetDocument(),
                                                ui::kAXModeBasic);
    ui::AXSerializationErrorFlagSet out_error;
    snapshot_cache->SerializeEntireTreeAndDispose(/* max_node_count */ 1000,
                                                  base::TimeDelta::FiniteMax(),
                                                  &response, &out_error);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Snapshot", 1);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Incremental", 0);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Incremental.Float", 0);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Incremental.Int", 0);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Incremental.HTML", 0);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Incremental.String", 0);
  }

  {
    std::vector<ui::AXTreeUpdate> updates;
    std::vector<ui::AXEvent> events;
    bool had_end_of_test_event = true;
    bool had_load_complete_messages = true;
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(
        updates, events, had_end_of_test_event, had_load_complete_messages);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Snapshot", 1);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Incremental", 1);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Incremental.Float", 1);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Incremental.Int", 1);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Incremental.HTML", 1);
    histogram_tester.ExpectTotalCount(
        "Accessibility.Performance.AXObjectCacheImpl.Incremental.String", 1);
  }
}

TEST_F(AccessibilityTest, SnapshotWithDanglingAriaOwnsInOwnedSubtree) {
  SetBodyInnerHTML(R"HTML(
    <button aria-owns="target">Owner</button>
    <div id="target">
      <button aria-owns="does-not-exist">Dangling owner</button>
    </div>
  )HTML");

  Member<AXObjectCache> snapshot_cache = AXObjectCache::CreateSnapshotter(
      GetDocument(), ui::AXMode(ui::AXMode::kPDFPrinting));
  ui::AXTreeUpdate response;
  ui::AXSerializationErrorFlagSet out_error;
  snapshot_cache->SerializeEntireTreeAndDispose(
      /*max_nodes=*/1000, base::TimeDelta::FiniteMax(), &response, &out_error);

  EXPECT_FALSE(response.nodes.empty());
  EXPECT_TRUE(out_error.empty());
}

TEST_F(AccessibilityTest, SnapshotWithValidAriaOwnsInOwnedSubtree) {
  SetBodyInnerHTML(R"HTML(
    <button aria-owns="target">Owner</button>
    <div id="target">
      <button id="inner-owner" aria-owns="inner-target">Inner owner</button>
    </div>
    <div id="inner-target">Inner target</div>
  )HTML");

  AXID inner_owner_id = GetElementById("inner-owner")->GetDomNodeId();
  AXID inner_target_id = GetElementById("inner-target")->GetDomNodeId();
  Member<AXObjectCache> snapshot_cache = AXObjectCache::CreateSnapshotter(
      GetDocument(), ui::AXMode(ui::AXMode::kPDFPrinting));
  ui::AXTreeUpdate response;
  ui::AXSerializationErrorFlagSet out_error;
  snapshot_cache->SerializeEntireTreeAndDispose(
      /*max_nodes=*/1000, base::TimeDelta::FiniteMax(), &response, &out_error);

  EXPECT_FALSE(response.nodes.empty());
  EXPECT_TRUE(out_error.empty());
  bool inner_target_is_owned = false;
  for (const ui::AXNodeData& node : response.nodes) {
    if (node.id == inner_owner_id) {
      inner_target_is_owned =
          std::ranges::find(node.child_ids, inner_target_id) !=
          node.child_ids.end();
      break;
    }
  }
  EXPECT_TRUE(inner_target_is_owned);
}

// A snapshot keeps the aria-owns relations of image map children.
TEST_F(AccessibilityTest, SnapshotWithAriaOwnsInImageMap) {
  SetBodyInnerHTML(R"HTML(
    <map name="m"><a id="owner" href="#" aria-owns="target">Link</a></map>
    <img usemap="#m">
    <div id="target">Target</div>
  )HTML");

  AXID owner_id = GetElementById("owner")->GetDomNodeId();
  AXID target_id = GetElementById("target")->GetDomNodeId();
  Member<AXObjectCache> snapshot_cache = AXObjectCache::CreateSnapshotter(
      GetDocument(), ui::AXMode(ui::AXMode::kPDFPrinting));
  ui::AXTreeUpdate response;
  ui::AXSerializationErrorFlagSet out_error;
  snapshot_cache->SerializeEntireTreeAndDispose(
      /*max_nodes=*/1000, base::TimeDelta::FiniteMax(), &response, &out_error);

  EXPECT_TRUE(out_error.empty());
  auto owner = std::ranges::find(response.nodes, owner_id, &ui::AXNodeData::id);
  ASSERT_NE(owner, response.nodes.end());
  EXPECT_NE(std::ranges::find(owner->child_ids, target_id),
            owner->child_ids.end());
}

// A snapshot serializes an <area> with aria-owns as a child of its image.
TEST_F(AccessibilityTest, SnapshotWithAriaOwnsOnImageMapArea) {
  SetBodyInnerHTML(R"HTML(
    <map name="m"><area id="area" href="#" aria-owns="target"></map>
    <img id="img" usemap="#m">
    <div id="target">Target</div>
  )HTML");

  AXID img_id = GetElementById("img")->GetDomNodeId();
  AXID area_id = GetElementById("area")->GetDomNodeId();
  Member<AXObjectCache> snapshot_cache = AXObjectCache::CreateSnapshotter(
      GetDocument(), ui::AXMode(ui::AXMode::kPDFPrinting));
  ui::AXTreeUpdate response;
  ui::AXSerializationErrorFlagSet out_error;
  snapshot_cache->SerializeEntireTreeAndDispose(
      /*max_nodes=*/1000, base::TimeDelta::FiniteMax(), &response, &out_error);

  EXPECT_TRUE(out_error.empty());
  auto img = std::ranges::find(response.nodes, img_id, &ui::AXNodeData::id);
  ASSERT_NE(img, response.nodes.end());
  EXPECT_NE(std::ranges::find(img->child_ids, area_id), img->child_ids.end());
}

TEST_F(AccessibilityTest, SnapshotAccessibilityTreeRecordsHistograms) {
  SetBodyInnerHTML(R"HTML(
    <div>
      <button>One</button>
      <button>Two</button>
      <button>Three</button>
      <button>Four</button>
    </div>
  )HTML");

  base::HistogramTester histogram_tester;

  // Normal snapshot via WebDocument (also verifies kInlineTextBoxes in
  // kAXModeComplete is stripped safely).
  {
    ui::AXTreeUpdate response;
    WebDocument(&GetDocument())
        .SnapshotAccessibilityTree(/*max_nodes=*/0, /*timeout=*/{}, &response,
                                   ui::kAXModeComplete);
    EXPECT_FALSE(response.nodes.empty());
    histogram_tester.ExpectUniqueSample(
        "Accessibility.AXTreeSnapshotter.Snapshot.Request", true, 1);
    histogram_tester.ExpectTotalCount(
        "Accessibility.AXTreeSnapshotter.Snapshot.Error", 0);
  }

  // Max-nodes limit reached records kSerializeMaxNodesReached (4).
  {
    ui::AXTreeUpdate response;
    WebDocument(&GetDocument())
        .SnapshotAccessibilityTree(/*max_nodes=*/1, /*timeout=*/{}, &response,
                                   ui::kAXModeBasic);
    histogram_tester.ExpectUniqueSample(
        "Accessibility.AXTreeSnapshotter.Snapshot.Request", true, 2);
    histogram_tester.ExpectBucketCount(
        "Accessibility.AXTreeSnapshotter.Snapshot.Error",
        /*kSerializeMaxNodesReached=*/4, 1);
  }

  // Null/inactive document records kNoActiveDocument (2).
  {
    ui::AXTreeUpdate response;
    WebDocument().SnapshotAccessibilityTree(/*max_nodes=*/0, /*timeout=*/{},
                                            &response, ui::kAXModeBasic);
    EXPECT_TRUE(response.nodes.empty());
    histogram_tester.ExpectUniqueSample(
        "Accessibility.AXTreeSnapshotter.Snapshot.Request", true, 3);
    histogram_tester.ExpectBucketCount(
        "Accessibility.AXTreeSnapshotter.Snapshot.Error",
        /*kNoActiveDocument=*/2, 1);
  }
}

TEST_F(AccessibilityTest, RemoveReferencesToAXID) {
  auto& cache = GetAXObjectCache();
  SetBodyInnerHTML(R"HTML(
      <div id="f" style="position:fixed">aaa</div>
      <h2 id="h">Heading</h2>)HTML");
  AXObject* fixed = GetAXObjectByElementId("f");
  // GetBoundsInFrameCoordinates() updates fixed_or_sticky_node_ids_.
  fixed->GetBoundsInFrameCoordinates();
  EXPECT_EQ(1u, cache.fixed_or_sticky_node_ids_.size());

  // RemoveReferencesToAXID() on node that is not fixed or sticky should not
  // affect fixed_or_sticky_node_ids_.
  cache.RemoveReferencesToAXID(GetAXObjectByElementId("h")->AXObjectID());
  EXPECT_EQ(1u, cache.fixed_or_sticky_node_ids_.size());

  // RemoveReferencesToAXID() on node that fixed should affect
  // fixed_or_sticky_node_ids_.
  cache.RemoveReferencesToAXID(GetAXObjectByElementId("f")->AXObjectID());
  EXPECT_EQ(0u, cache.fixed_or_sticky_node_ids_.size());
}

TEST_F(AccessibilityTest, RegisteredIdAttributesAreRemovedOnDisconnection) {
  SetBodyInnerHTML(R"HTML(<div id="persistent"></div>)HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  AXRelationCache* relation_cache = cache.RelationCache();
  ASSERT_NE(nullptr, relation_cache);
  const wtf_size_t initial_count =
      relation_cache->registered_id_attributes_.size();

  // HTML ids are registered before AXObject creation, so removing an element
  // must clear its registration even when no AXObject exists.
  Element* element_without_ax_object =
      GetDocument().CreateRawElement(html_names::kDivTag);
  element_without_ax_object->setAttribute(html_names::kIdAttr,
                                          AtomicString("without-ax-object"));
  GetDocument().body()->AppendChild(element_without_ax_object);

  ASSERT_EQ(nullptr, cache.Get(element_without_ax_object));
  ASSERT_EQ(initial_count + 1,
            relation_cache->registered_id_attributes_.size());

  element_without_ax_object->remove();

  EXPECT_EQ(initial_count, relation_cache->registered_id_attributes_.size());

  // Cleanup must also work after lifecycle processing creates an AXObject.
  Element* element_with_ax_object =
      GetDocument().CreateRawElement(html_names::kDivTag);
  element_with_ax_object->setAttribute(html_names::kIdAttr,
                                       AtomicString("with-ax-object"));
  GetDocument().body()->AppendChild(element_with_ax_object);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  ASSERT_NE(nullptr, cache.Get(element_with_ax_object));
  ASSERT_EQ(initial_count + 1,
            relation_cache->registered_id_attributes_.size());

  element_with_ax_object->remove();

  EXPECT_EQ(initial_count, relation_cache->registered_id_attributes_.size());

  // Removing `id` and then removing the last element child recomputes the
  // element's subtree attribute Bloom filter (`CouldHaveAttribute(kIdAttr)`
  // becomes false). Deferred `kIdChanged` processing must still erase the
  // previously registered id.
  Element* parent_with_id_removed =
      GetDocument().CreateRawElement(html_names::kDivTag);
  parent_with_id_removed->setAttribute(html_names::kIdAttr,
                                       AtomicString("bloom-cleared-update"));
  Element* child1 = GetDocument().CreateRawElement(html_names::kSpanTag);
  parent_with_id_removed->AppendChild(child1);
  GetDocument().body()->AppendChild(parent_with_id_removed);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(relation_cache->registered_id_attributes_.Contains(
      parent_with_id_removed->GetDomNodeId()));

  parent_with_id_removed->removeAttribute(html_names::kIdAttr);
  child1->remove();
  ASSERT_FALSE(parent_with_id_removed->CouldHaveAttribute(html_names::kIdAttr));
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(relation_cache->registered_id_attributes_.Contains(
      parent_with_id_removed->GetDomNodeId()));
  parent_with_id_removed->remove();

  // Similarly, if the element is disconnected after `removeAttribute("id")`
  // and child removal cleared its Bloom filter before deferred updates run,
  // `AXObjectCacheImpl::Remove(Node*)` must still erase its registered id.
  Element* parent_disconnected =
      GetDocument().CreateRawElement(html_names::kDivTag);
  parent_disconnected->setAttribute(html_names::kIdAttr,
                                    AtomicString("bloom-cleared-disconnect"));
  Element* child2 = GetDocument().CreateRawElement(html_names::kSpanTag);
  parent_disconnected->AppendChild(child2);
  GetDocument().body()->AppendChild(parent_disconnected);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  const DOMNodeId disconnected_id = parent_disconnected->GetDomNodeId();
  ASSERT_TRUE(
      relation_cache->registered_id_attributes_.Contains(disconnected_id));

  parent_disconnected->removeAttribute(html_names::kIdAttr);
  child2->remove();
  ASSERT_FALSE(parent_disconnected->CouldHaveAttribute(html_names::kIdAttr));
  parent_disconnected->remove();
  EXPECT_FALSE(
      relation_cache->registered_id_attributes_.Contains(disconnected_id));
}

TEST_F(AccessibilityTest, DetachedElementsDoNotRegisterIdAttributes) {
  SetBodyInnerHTML(R"HTML(<div id="label">Accessible label</div>)HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  AXRelationCache* relation_cache = cache.RelationCache();
  ASSERT_NE(nullptr, relation_cache);
  const wtf_size_t initial_count =
      relation_cache->registered_id_attributes_.size();

  Element* label = GetElementById("label");
  ASSERT_NE(nullptr, label);
  ASSERT_FALSE(cache.IsLabelOrDescription(*label));

  // Detached elements must not register HTML ids, but their reverse relations
  // to connected elements must still be cached.
  Element* detached_parent =
      GetDocument().CreateRawElement(html_names::kDivTag);
  Element* detached_button =
      GetDocument().CreateRawElement(html_names::kButtonTag);
  detached_button->setAttribute(html_names::kIdAttr,
                                AtomicString("detached-button"));
  auto* labels = MakeGarbageCollected<GCedHeapVector<Member<Element>>>();
  labels->push_back(label);
  detached_button->setAriaLabelledByElements(labels);
  detached_parent->AppendChild(detached_button);

  EXPECT_FALSE(detached_button->isConnected());
  EXPECT_TRUE(cache.IsLabelOrDescription(*label));
  EXPECT_EQ(initial_count, relation_cache->registered_id_attributes_.size());

  GetDocument().body()->AppendChild(detached_parent);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  AXObject* button = cache.Get(detached_button);
  ASSERT_NE(nullptr, button);
  EXPECT_EQ("Accessible label", button->ComputedName());
}

TEST_F(AccessibilityTest,
       RegisteredIdAttributesSurviveConnectedAXObjectRecreation) {
  SetBodyInnerHTML(R"HTML(
      <div id="owner" aria-owns="target"></div>
      <div id="target"></div>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  AXRelationCache* relation_cache = cache.RelationCache();
  ASSERT_NE(nullptr, relation_cache);

  Element* owner = GetElementById("owner");
  ASSERT_NE(nullptr, owner);
  ASSERT_NE(nullptr, cache.Get(owner));
  AXObject* target = GetAXObjectByElementId("target");
  ASSERT_NE(nullptr, target);
  ASSERT_TRUE(cache.IsAriaOwned(target));
  ASSERT_TRUE(relation_cache->registered_id_attributes_.Contains(
      owner->GetDomNodeId()));

  cache.Remove(owner, /*notify_parent=*/false);

  EXPECT_TRUE(owner->isConnected());
  EXPECT_EQ(nullptr, cache.Get(owner));
  EXPECT_TRUE(relation_cache->registered_id_attributes_.Contains(
      owner->GetDomNodeId()));

  cache.ChildrenChanged(owner->parentNode());
  cache.UpdateAXForAllDocuments();

  AXObject* recreated_owner = cache.Get(owner);
  ASSERT_NE(nullptr, recreated_owner);
  AXObject* recreated_target = GetAXObjectByElementId("target");
  ASSERT_NE(nullptr, recreated_target);
  EXPECT_TRUE(cache.IsAriaOwned(recreated_target));
  EXPECT_EQ(recreated_owner, recreated_target->ParentObject());
}

TEST_F(AccessibilityTest, ImageMapsNotDirtyOnInitialLoad) {
  SetBodyInnerHTML(R"HTML(
      <map id="m" name="m"><area href="#"></map>
      <img usemap="#m" alt="mapped">
      <img alt="plain">
  )HTML");
  // Initial tree construction attaches <area> children via
  // AXNodeObject::AddImageMapChildren(), so the initial scan does not mark
  // image maps dirty.
  EXPECT_FALSE(GetAXObjectCache().RelationCache()->has_dirty_image_maps_);
}

TEST_F(AccessibilityTest, ImageMapsNotDirtyWhenPlainImageInsertedOrRemoved) {
  SetBodyInnerHTML(R"HTML(<img id="img" alt="plain">)HTML");
  AXRelationCache* relation_cache = GetAXObjectCache().RelationCache();

  Element* added = GetDocument().CreateRawElement(html_names::kImgTag);
  GetDocument().body()->AppendChild(added);
  EXPECT_FALSE(relation_cache->has_dirty_image_maps_);

  // Remove both an <img> without an AXObject and one that already has one.
  added->remove();
  GetElementById("img")->remove();
  EXPECT_FALSE(relation_cache->has_dirty_image_maps_);
}

TEST_F(AccessibilityTest, ImageMapsNotDirtyOnOtherAttributeChanges) {
  SetBodyInnerHTML(R"HTML(
      <map id="m" name="m"><area id="area" href="#"></map>
      <img id="img" usemap="#m" alt="mapped">
      <div id="div"></div>
  )HTML");
  AXRelationCache* relation_cache = GetAXObjectCache().RelationCache();

  // Attributes other than usemap on <img> do not affect which map it uses.
  Element* img = GetElementById("img");
  img->setAttribute(html_names::kSrcAttr, AtomicString("about:blank"));
  img->setAttribute(html_names::kAltAttr, AtomicString("new-alt"));
  img->setAttribute(html_names::kIdAttr, AtomicString("new-id"));
  img->setAttribute(html_names::kNameAttr, AtomicString("new-name"));
  EXPECT_FALSE(relation_cache->has_dirty_image_maps_);

  // Attributes other than id and name on <map> do not affect which image uses
  // it.
  GetElementById("m")->setAttribute(html_names::kPopoverAttr, keywords::kAuto);
  EXPECT_FALSE(relation_cache->has_dirty_image_maps_);

  // id, name, and usemap on elements other than <map> and <img> are ignored.
  for (const char* id : {"div", "area"}) {
    Element* el = GetElementById(id);
    el->setAttribute(html_names::kIdAttr, AtomicString("other-id"));
    el->setAttribute(html_names::kNameAttr, AtomicString("other-name"));
    el->setAttribute(html_names::kUsemapAttr, AtomicString("#m"));
    EXPECT_FALSE(relation_cache->has_dirty_image_maps_);
  }
}

// Only <img usemap> and <map> mutations mark image maps dirty, and the next
// AX update clears the dirty bit.
TEST_F(AccessibilityTest, ImageMapsDirtyOnMapOrUsemapChanges) {
  SetBodyInnerHTML(R"HTML(
      <map id="map" name="m"><area href="#"></map>
      <img id="img" alt="img">
  )HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  AXRelationCache* relation_cache = cache.RelationCache();
  auto expect_dirty_then_clean = [&]() {
    EXPECT_TRUE(relation_cache->has_dirty_image_maps_);
    cache.UpdateAXForAllDocuments();
    EXPECT_FALSE(relation_cache->has_dirty_image_maps_);
  };

  Element* img = GetElementById("img");
  img->setAttribute(html_names::kUsemapAttr, AtomicString("#m"));
  expect_dirty_then_clean();
  img->remove();
  expect_dirty_then_clean();
  GetDocument().body()->AppendChild(img);
  expect_dirty_then_clean();

  Element* map = GetElementById("map");
  map->setAttribute(html_names::kNameAttr, AtomicString("m2"));
  expect_dirty_then_clean();
  map->setAttribute(html_names::kIdAttr, AtomicString("m2"));
  expect_dirty_then_clean();
  map->remove();
  expect_dirty_then_clean();
  GetDocument().body()->AppendChild(map);
  expect_dirty_then_clean();
}

TEST_F(AccessibilityTest, CacheRelationsSkipsElementsWithoutIdOrRelations) {
  SetBodyInnerHTML(R"HTML(
      <button id="button" aria-labelledby="target"></button>
      <div id="owner" aria-owns="target"></div>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  AXRelationCache* relation_cache = cache.RelationCache();
  ASSERT_NE(nullptr, relation_cache);
  const wtf_size_t initial_registered_ids =
      relation_cache->registered_id_attributes_.size();

  // Connecting elements without attributes or with only non-ID, non-ARIA
  // attributes does not register IDs or allocate a `DOMNodeId` (when
  // `AX_FAIL_FAST_BUILD()` is false; when `AX_FAIL_FAST_BUILD()` is true,
  // `processed_elements_` tracks all connected elements via `DOMNodeId`).
  Element* plain_div = GetDocument().CreateRawElement(html_names::kDivTag);
  Element* classed_div = GetDocument().CreateRawElement(html_names::kDivTag);
  classed_div->setAttribute(html_names::kClassAttr, AtomicString("item"));

  EXPECT_FALSE(relation_cache->IsARIALabelOrDescription(*plain_div));
  EXPECT_FALSE(relation_cache->IsARIALabelOrDescription(*classed_div));
  EXPECT_EQ(kInvalidDOMNodeId, DOMNodeIds::ExistingIdForNode(plain_div));
  EXPECT_EQ(kInvalidDOMNodeId, DOMNodeIds::ExistingIdForNode(classed_div));

  GetDocument().body()->AppendChild(plain_div);
  GetDocument().body()->AppendChild(classed_div);
#if !AX_FAIL_FAST_BUILD()
  EXPECT_EQ(kInvalidDOMNodeId, DOMNodeIds::ExistingIdForNode(plain_div));
  EXPECT_EQ(kInvalidDOMNodeId, DOMNodeIds::ExistingIdForNode(classed_div));
#endif
  EXPECT_EQ(initial_registered_ids,
            relation_cache->registered_id_attributes_.size());

  // Connecting an element with `id="target"` allocates a `DOMNodeId`,
  // registers its ID, and resolves `aria-labelledby` and `aria-owns`.
  Element* target = GetDocument().CreateRawElement(html_names::kDivTag);
  target->setAttribute(html_names::kIdAttr, AtomicString("target"));
  target->setTextContent("Target label");
  GetDocument().body()->AppendChild(target);

  const DOMNodeId target_node_id = DOMNodeIds::ExistingIdForNode(target);
  EXPECT_NE(kInvalidDOMNodeId, target_node_id);
  EXPECT_TRUE(
      relation_cache->registered_id_attributes_.Contains(target_node_id));
  EXPECT_EQ(initial_registered_ids + 1,
            relation_cache->registered_id_attributes_.size());

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  AXObject* ax_button = GetAXObjectByElementId("button");
  AXObject* ax_owner = GetAXObjectByElementId("owner");
  AXObject* ax_target = cache.Get(target);
  ASSERT_NE(nullptr, ax_button);
  ASSERT_NE(nullptr, ax_owner);
  ASSERT_NE(nullptr, ax_target);
  EXPECT_EQ("Target label", ax_button->ComputedName());
  EXPECT_TRUE(cache.IsAriaOwned(ax_target));
  EXPECT_EQ(ax_owner, ax_target->ParentObject());

  // Removing the `id` attribute unregisters it from `AXRelationCache` and
  // updates the related objects.
  target->removeAttribute(html_names::kIdAttr);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(
      relation_cache->registered_id_attributes_.Contains(target_node_id));
  EXPECT_EQ(initial_registered_ids,
            relation_cache->registered_id_attributes_.size());
  EXPECT_EQ("", ax_button->ComputedName());
}

class MockAXObject : public AXObject {
 public:
  explicit MockAXObject(AXObjectCacheImpl& ax_object_cache)
      : AXObject(ax_object_cache) {}
  static unsigned num_children_changed_calls_;

  void ChildrenChangedWithCleanLayout() final { num_children_changed_calls_++; }
  Document* GetDocument() const final { return &AXObjectCache().GetDocument(); }
  void AddChildren() final {}
  ax::mojom::blink::Role NativeRoleIgnoringAria() const override {
    return ax::mojom::blink::Role::kUnknown;
  }

  String ToString(bool verbose) const override { return "mock"; }
};

unsigned MockAXObject::num_children_changed_calls_ = 0;

TEST_F(AccessibilityTest, PauseUpdatesAfterMaxNumberQueued) {
  auto& document = GetDocument();
  auto* ax_object_cache =
      To<AXObjectCacheImpl>(document.ExistingAXObjectCache());
  DCHECK(ax_object_cache);

  wtf_size_t max_updates = 10;
  ax_object_cache->SetMaxPendingUpdatesForTesting(max_updates);

  MockAXObject* ax_obj = MakeGarbageCollected<MockAXObject>(*ax_object_cache);
  ax_object_cache->AssociateAXID(ax_obj);
  for (unsigned i = 0; i < max_updates + 1; i++) {
    ax_object_cache->DeferTreeUpdate(TreeUpdateReason::kChildrenChanged,
                                     ax_obj);
  }
  ax_object_cache->ProcessCleanLayoutCallbacks(document);

  ASSERT_EQ(0u, MockAXObject::num_children_changed_calls_);
}

TEST_F(AccessibilityTest, UpdateAXForAllDocumentsAfterPausedUpdates) {
  auto& document = GetDocument();
  auto* ax_object_cache =
      To<AXObjectCacheImpl>(document.ExistingAXObjectCache());
  DCHECK(ax_object_cache);

  wtf_size_t max_updates = 1;
  ax_object_cache->SetMaxPendingUpdatesForTesting(max_updates);

  UpdateAllLifecyclePhasesForTest();
  AXObject* root = ax_object_cache->Root();
  // Queue one update too many.
  ax_object_cache->DeferTreeUpdate(TreeUpdateReason::kChildrenChanged, root);
  ax_object_cache->DeferTreeUpdate(TreeUpdateReason::kChildrenChanged, root);

  ax_object_cache->UpdateAXForAllDocuments();
  ScopedFreezeAXCache freeze(*ax_object_cache);
  CHECK(!root->NeedsToUpdateCachedValues());
}

namespace {

class SerializationTestWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  void SetAccessibilityEnabled(bool enabled) {
    accessibility_enabled_ = enabled;
  }

  bool IsAccessibilityEnabled() const override;

  bool SendAccessibilitySerialization(
      std::vector<ui::AXTreeUpdate> updates,
      std::vector<ui::AXEvent> events,
      ui::AXLocationAndScrollUpdates location_and_scroll_updates,
      bool had_load_complete_messages) override;

  int SerializationCount() const { return serialization_count_; }

  std::vector<ui::AXTreeUpdate> updates_;

 private:
  bool accessibility_enabled_ = true;
  int serialization_count_ = 0;
};

bool SerializationTestWebFrameClient::IsAccessibilityEnabled() const {
  return accessibility_enabled_;
}

bool SerializationTestWebFrameClient::SendAccessibilitySerialization(
    std::vector<ui::AXTreeUpdate> updates,
    std::vector<ui::AXEvent> events,
    ui::AXLocationAndScrollUpdates location_and_scroll_updates,
    bool had_load_complete_messages) {
  ++serialization_count_;
  updates_ = std::move(updates);
  return true;
}

}  // namespace

class AXObjectCacheSerializationTest : public SimTest {
 protected:
  // Mock time prevents the batching delay from expiring, so an ordinary
  // commit will always wait.
  AXObjectCacheSerializationTest()
      : SimTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  std::unique_ptr<frame_test_helpers::TestWebFrameClient>
  CreateWebFrameClientForMainFrame() override;

  static bool HasPendingSerializationTimer(const AXObjectCacheImpl& cache) {
    return cache.weak_factory_for_serialization_pipeline_.HasWeakCells();
  }
  static bool HasPendingPostLayoutDrain(const AXObjectCacheImpl& cache) {
    return cache.HasPendingPostLayoutDrainForTesting();
  }
  static void ScheduleImmediateSerialization(AXObjectCacheImpl& cache) {
    cache.ScheduleImmediateSerialization();
  }
  static wtf_size_t PendingEventsToSerializeCount(
      const AXObjectCacheImpl& cache) {
    return cache.pending_events_to_serialize_.size();
  }
  static wtf_size_t PendingObjectsToSerializeCount(
      const AXObjectCacheImpl& cache) {
    return cache.pending_objects_to_serialize_.size();
  }
};

std::unique_ptr<frame_test_helpers::TestWebFrameClient>
AXObjectCacheSerializationTest::CreateWebFrameClientForMainFrame() {
  return std::make_unique<SerializationTestWebFrameClient>();
}

// Serializing with dirty layout used to fail the CHECK in MayHaveHTMLLabel()
// (https://crbug.com/551990098). Serialization must wait for clean layout and
// retry in the next frame.
TEST_F(AXObjectCacheSerializationTest, SerializeRequiresCleanLayout) {
  // A natively labeled input: its name is computed from the label during
  // serialization, which is where the crash happened.
  SimRequest request("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  request.Complete(R"HTML(
    <label for="input">Name</label><input id="input">
  )HTML");
  Compositor().BeginFrame();

  // Serialize for real: the frame client accepts accessibility updates and
  // records what it receives.
  Document& document = GetDocument();
  document.GetFrame()->SetEmbeddingToken(
      ui::AXTreeID::CreateNewAXTreeID().token().value());
  auto& frame_client =
      static_cast<SerializationTestWebFrameClient&>(WebFrameClient());
  AXContext ax_context(document, ui::kAXModeDefaultForTests);
  auto& cache = *To<AXObjectCacheImpl>(document.ExistingAXObjectCache());

  // Pretend a serialization was just acknowledged, so that an ordinary commit
  // would wait for the batching delay.
  cache.OnSerializationReceived();

  // Queue the whole tree for serialization and register a ready callback.
  cache.MarkDocumentDirty();
  Element* input = document.getElementById(AtomicString("input"));
  bool ax_ready = false;
  cache.ScheduleAXUpdateWithCallback(BindOnce(
      [](bool* ax_ready) { *ax_ready = true; }, Unretained(&ax_ready)));

  // Commit the tree with clean layout, as the frame's accessibility steps do.
  document.View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kTest);
  ASSERT_TRUE(cache.CommitAXUpdates(document, /*force=*/true));
  ASSERT_TRUE(cache.HasObjectsPendingSerialization());
  const AXID input_id = cache.Get(input)->AXObjectID();

  // Dirty the layout before serializing, as in the crash. Serialization must
  // be deferred, with the objects and the callback still pending.
  input->SetNeedsStyleRecalc(kLocalStyleChange,
                             StyleChangeReasonForTracing::Create("test"));
  ASSERT_LT(document.Lifecycle().GetState(), DocumentLifecycle::kLayoutClean);
  cache.SerializeAXUpdatesIfNeeded(document);
  EXPECT_TRUE(frame_client.updates_.empty());
  EXPECT_FALSE(ax_ready);
  EXPECT_TRUE(cache.HasObjectsPendingSerialization());

  // The next frame cleans layout, then commits and serializes at once, without
  // waiting for the batching delay.
  ASSERT_TRUE(Compositor().NeedsBeginFrame());
  Compositor().BeginFrame();
  EXPECT_TRUE(ax_ready);
  EXPECT_FALSE(cache.HasObjectsPendingSerialization());

  // The input's name was computed from its label, with clean layout.
  bool found_input = false;
  for (const auto& update : frame_client.updates_) {
    for (const auto& node : update.nodes) {
      if (node.id == input_id) {
        found_input = true;
        EXPECT_EQ("Name",
                  node.GetStringAttribute(ax::mojom::StringAttribute::kName));
        EXPECT_EQ(ax::mojom::NameFrom::kRelatedElement, node.GetNameFrom());
      }
    }
  }
  EXPECT_TRUE(found_input);
}

TEST_F(AXObjectCacheSerializationTest,
       ClearsPendingSerializationQueuesWhenAccessibilityDisabled) {
  SimRequest request("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  request.Complete(R"HTML(
    <div id="steady"><button id="keep">Keep</button></div>
    <div id="container"></div>
  )HTML");
  Compositor().BeginFrame();

  Document& document = GetDocument();
  document.GetFrame()->SetEmbeddingToken(
      ui::AXTreeID::CreateNewAXTreeID().token().value());
  auto& frame_client =
      static_cast<SerializationTestWebFrameClient&>(WebFrameClient());
  frame_client.SetAccessibilityEnabled(false);

  AXContext ax_context(document, ui::kAXModeInspector);
  auto& cache = *To<AXObjectCacheImpl>(document.ExistingAXObjectCache());

  document.View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kTest);
  cache.CommitAndSerializeAXUpdates(document, /*force=*/true);
  ThreadState::Current()->CollectAllGarbageForTesting();
  const unsigned baseline_live_objects = AXObject::NumberOfLiveAXObjects();

  Element* keep = document.getElementById(AtomicString("keep"));
  Element* container = document.getElementById(AtomicString("container"));
  ASSERT_TRUE(keep);
  ASSERT_TRUE(container);

  // Repeatedly replace DOM subtrees and fire events while the frame client has
  // accessibility disabled. Pending serialization queues must not grow, and
  // detached AXObjects must not stay strongly retained.
  for (int round = 0; round < 10; ++round) {
    StringBuilder html;
    for (int i = 0; i < 20; ++i) {
      html.Append("<button>Item ");
      html.AppendNumber(round);
      html.Append("-");
      html.AppendNumber(i);
      html.Append("</button>");
    }
    container->SetInnerHTMLWithoutTrustedTypes(html.ToString());
    cache.PostNotification(keep, ax::mojom::blink::Event::kFocus);
    document.View()->UpdateAllLifecyclePhasesExceptPaint(
        DocumentUpdateReason::kTest);
    cache.CommitAndSerializeAXUpdates(document, /*force=*/true);
  }

  EXPECT_TRUE(frame_client.updates_.empty());
  EXPECT_TRUE(cache.pending_objects_to_serialize_.empty());
  EXPECT_TRUE(cache.pending_events_to_serialize_.empty());
  EXPECT_FALSE(cache.HasObjectsPendingSerialization());

  container->SetInnerHTMLWithoutTrustedTypes("");
  document.View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kTest);
  cache.CommitAndSerializeAXUpdates(document, /*force=*/true);
  ThreadState::Current()->CollectAllGarbageForTesting();
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_EQ(AXObject::NumberOfLiveAXObjects(), baseline_live_objects);

  // Enabling accessibility later must serialize the full tree from the root,
  // including elements that were not dirtied after the transition.
  const AXID root_id = cache.Root()->AXObjectID();
  const AXID keep_id = cache.Get(keep)->AXObjectID();
  frame_client.SetAccessibilityEnabled(true);
  document.DispatchHandleLoadComplete();
  document.View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kTest);
  cache.CommitAndSerializeAXUpdates(document, /*force=*/true);

  ASSERT_FALSE(frame_client.updates_.empty());
  bool found_root = false;
  bool found_keep = false;
  for (const auto& update : frame_client.updates_) {
    if (update.root_id == root_id) {
      found_root = true;
    }
    for (const auto& node : update.nodes) {
      if (node.id == keep_id) {
        found_keep = true;
      }
    }
  }
  EXPECT_TRUE(found_root);
  EXPECT_TRUE(found_keep);
}

TEST_F(AXObjectCacheSerializationTest,
       ClearsAuxiliarySerializationBuffersWhenAccessibilityDisabled) {
  ScopedAriaNotifyForTest scoped_aria_notify(true);
  SimRequest request("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  request.Complete(R"HTML(
    <button id="btn">Notify</button>
    <input id="edit" value="a">
  )HTML");
  Compositor().BeginFrame();

  Document& document = GetDocument();
  document.GetFrame()->SetEmbeddingToken(
      ui::AXTreeID::CreateNewAXTreeID().token().value());
  auto& frame_client =
      static_cast<SerializationTestWebFrameClient&>(WebFrameClient());
  AXContext ax_context(document, ui::kAXModeDefaultForTests);
  auto& cache = *To<AXObjectCacheImpl>(document.ExistingAXObjectCache());

  // Run one enabled serialization so `AXObject::Serialize()` populates
  // `cached_bounding_boxes_` through the real serialization path.
  cache.MarkDocumentDirty();
  document.View()->UpdateAllLifecyclePhasesForTest();
  cache.CommitAndSerializeAXUpdates(document, /*force=*/true);
  cache.OnSerializationReceived();
  ASSERT_FALSE(cache.cached_bounding_boxes_.empty());

  // Disable renderer accessibility and populate every remaining
  // per-serialization buffer via real Blink entry points before committing.
  // Run through PrePaint (not post-lifecycle tasks) so `PaintInvalidator`
  // populates `changed_bounds_ids_` before the commit drains the buffers.
  frame_client.SetAccessibilityEnabled(false);
  frame_client.updates_.clear();

  Element* btn = document.getElementById(AtomicString("btn"));
  auto* edit =
      To<HTMLInputElement>(document.getElementById(AtomicString("edit")));
  ASSERT_TRUE(btn);
  ASSERT_TRUE(edit);

  btn->setAttribute(html_names::kStyleAttr, AtomicString("margin-left: 20px"));
  btn->ariaNotify("stale announcement", AriaNotificationOptions::Create());
  edit->Focus();
  ASSERT_TRUE(document.GetFrame()->GetEditor().InsertText("b", nullptr));
  document.View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kTest);

  ASSERT_FALSE(cache.changed_bounds_ids_.empty());
  ASSERT_FALSE(cache.cached_bounding_boxes_.empty());
  ASSERT_FALSE(cache.text_operation_in_node_ids_.empty());
  ASSERT_FALSE(cache.aria_notifications_.empty());

  cache.CommitAndSerializeAXUpdates(document, /*force=*/true);

  EXPECT_TRUE(frame_client.updates_.empty());
  EXPECT_TRUE(cache.pending_objects_to_serialize_.empty());
  EXPECT_TRUE(cache.pending_events_to_serialize_.empty());
  EXPECT_TRUE(cache.changed_bounds_ids_.empty());
  EXPECT_TRUE(cache.cached_bounding_boxes_.empty());
  EXPECT_TRUE(cache.text_operation_in_node_ids_.empty());
  EXPECT_TRUE(cache.aria_notifications_.empty());

  // Re-enabling accessibility later must not replay stale pre-attach
  // `ariaNotify()` announcements.
  frame_client.SetAccessibilityEnabled(true);
  document.DispatchHandleLoadComplete();
  document.View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kTest);
  cache.CommitAndSerializeAXUpdates(document, /*force=*/true);

  ASSERT_FALSE(frame_client.updates_.empty());
  for (const auto& update : frame_client.updates_) {
    for (const auto& node : update.nodes) {
      EXPECT_FALSE(node.HasStringListAttribute(
          ax::mojom::StringListAttribute::kAriaNotificationAnnouncements));
    }
  }
}

TEST_F(AXObjectCacheSerializationTest,
       PreservesPendingSerializationQueuesWithoutEmbeddingToken) {
  SimRequest request("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  request.Complete(R"HTML(<button id="btn">Label</button>)HTML");
  Compositor().BeginFrame();

  Document& document = GetDocument();
  ASSERT_FALSE(document.GetFrame()->GetEmbeddingToken().has_value());
  auto& frame_client =
      static_cast<SerializationTestWebFrameClient&>(WebFrameClient());
  frame_client.SetAccessibilityEnabled(false);

  AXContext ax_context(document, ui::kAXModeDefaultForTests);
  auto& cache = *To<AXObjectCacheImpl>(document.ExistingAXObjectCache());
  cache.MarkDocumentDirty();
  document.View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kTest);
  cache.CommitAndSerializeAXUpdates(document, /*force=*/true);

  // A transient missing embedding token must not drop queued serialization work
  // before the client is checked.
  EXPECT_TRUE(frame_client.updates_.empty());
  EXPECT_FALSE(cache.pending_objects_to_serialize_.empty());
  EXPECT_TRUE(cache.HasObjectsPendingSerialization());

  // Once the embedding token arrives with accessibility enabled, the queued
  // work serializes cleanly.
  frame_client.SetAccessibilityEnabled(true);
  document.GetFrame()->SetEmbeddingToken(
      ui::AXTreeID::CreateNewAXTreeID().token().value());
  document.View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kTest);
  cache.CommitAndSerializeAXUpdates(document, /*force=*/true);

  EXPECT_FALSE(frame_client.updates_.empty());
  EXPECT_TRUE(cache.pending_objects_to_serialize_.empty());
}

namespace {

// Records the detached AXObjects in order, and the stack position of each one.
class DetachStackPositionWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  void HandleAXObjectDetachedForTest(unsigned axid) override;

  Vector<unsigned> detached_axids_;
  HashMap<unsigned, uintptr_t> stack_positions_;
};

void DetachStackPositionWebFrameClient::HandleAXObjectDetachedForTest(
    unsigned axid) {
  detached_axids_.push_back(axid);
  stack_positions_.Set(axid, GetCurrentStackPosition());
}

class AXObjectCacheRemoveSubtreeTest : public SimTest {
 protected:
  std::unique_ptr<frame_test_helpers::TestWebFrameClient>
  CreateWebFrameClientForMainFrame() override;
};

std::unique_ptr<frame_test_helpers::TestWebFrameClient>
AXObjectCacheRemoveSubtreeTest::CreateWebFrameClientForMainFrame() {
  return std::make_unique<DetachStackPositionWebFrameClient>();
}

}  // namespace

// Removing a subtree uses the same stack for a deeply nested node as for a
// shallow one, also below an owned child, and goes on to the next owned child.
TEST_F(AXObjectCacheRemoveSubtreeTest,
       RemoveSubtreeUsesConstantStackForDOMDepth) {
  constexpr int kNestingDepth = 50;
  StringBuilder html;
  html.Append(
      "<div id='container' aria-owns='owned owned2'>"
      "<button id='shallow'></button>"
      "</div><div id='owned'>");
  for (int i = 0; i < kNestingDepth; ++i) {
    html.Append("<div>");
  }
  html.Append("<button id='deep'></button>");
  for (int i = 0; i < kNestingDepth; ++i) {
    html.Append("</div>");
  }
  html.Append("</div><button id='owned2'></button>");

  SimRequest request("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  request.Complete(html.ToString());
  Compositor().BeginFrame();

  Document& document = GetDocument();
  AXContext ax_context(document, ui::kAXModeDefaultForTests);
  auto& cache = *To<AXObjectCacheImpl>(document.ExistingAXObjectCache());
  cache.UpdateAXForAllDocuments();
  AXObject* container = cache.Get(GetElementById("container"));
  AXObject* owned = cache.Get(GetElementById("owned"));
  AXObject* shallow = cache.Get(GetElementById("shallow"));
  AXObject* deep = cache.Get(GetElementById("deep"));
  AXObject* owned2 = cache.Get(GetElementById("owned2"));
  ASSERT_NE(nullptr, container);
  ASSERT_NE(nullptr, owned);
  ASSERT_EQ(container, owned->ParentObjectIfPresent());
  ASSERT_NE(nullptr, owned2);
  ASSERT_EQ(container, owned2->ParentObjectIfPresent());
  ASSERT_NE(nullptr, shallow);
  ASSERT_NE(nullptr, deep);
  const AXID shallow_id = shallow->AXObjectID();
  const AXID deep_id = deep->AXObjectID();

  auto& frame_client =
      static_cast<DetachStackPositionWebFrameClient&>(WebFrameClient());
  frame_client.stack_positions_.clear();
  cache.RemoveSubtree(GetElementById("container"));

  ASSERT_TRUE(frame_client.stack_positions_.Contains(shallow_id));
  ASSERT_TRUE(frame_client.stack_positions_.Contains(deep_id));
  EXPECT_EQ(frame_client.stack_positions_.at(shallow_id),
            frame_client.stack_positions_.at(deep_id));
  EXPECT_TRUE(owned2->IsDetached());
}

// Owned children are detached in `aria-owns` order and before their owner, even
// when one of them has owned children of its own.
TEST_F(AXObjectCacheRemoveSubtreeTest,
       RemoveSubtreeDetachesNestedOwnedChildrenInOrder) {
  SimRequest request("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  request.Complete(R"HTML(
    <div id="outer" role="group" aria-owns="inner b c"></div>
    <div id="inner" role="group" aria-owns="a1 a2 a3"></div>
    <button id="a1"></button>
    <button id="a2"></button>
    <button id="a3"></button>
    <button id="b"></button>
    <button id="c"></button>
  )HTML");
  Compositor().BeginFrame();

  Document& document = GetDocument();
  AXContext ax_context(document, ui::kAXModeDefaultForTests);
  auto& cache = *To<AXObjectCacheImpl>(document.ExistingAXObjectCache());
  cache.UpdateAXForAllDocuments();
  Vector<unsigned> expected_axids;
  for (const char* id : {"a1", "a2", "a3", "inner", "b", "c", "outer"}) {
    AXObject* object = cache.Get(GetElementById(id));
    ASSERT_NE(nullptr, object);
    expected_axids.push_back(object->AXObjectID());
  }

  auto& frame_client =
      static_cast<DetachStackPositionWebFrameClient&>(WebFrameClient());
  frame_client.detached_axids_.clear();
  cache.RemoveSubtree(GetElementById("outer"));

  EXPECT_EQ(expected_axids, frame_client.detached_axids_);
}

// An `AXObject` whose DOM children are being removed is skipped when it is
// reached again through an owned child.
TEST_F(AXObjectCacheRemoveSubtreeTest,
       RemoveSubtreeDetachesAriaOwnsCyclesInOrder) {
  SimRequest request("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  request.Complete(R"HTML(
    <div id="outer" role="group" aria-owns="child1 child2"></div>
    <div id="owned1" role="group"></div>
    <div id="owned2" role="group"></div>
    <div id="container" role="group">
      <div id="parent1" role="group">
        <div id="child1" role="group" aria-owns="owned1"></div>
      </div>
      <div id="parent2" role="group">
        <div id="child2" role="group" aria-owns="owned2"></div>
      </div>
    </div>
  )HTML");
  Compositor().BeginFrame();

  Document& document = GetDocument();
  AXContext ax_context(document, ui::kAXModeDefaultForTests);
  auto& cache = *To<AXObjectCacheImpl>(document.ExistingAXObjectCache());
  cache.UpdateAXForAllDocuments();
  // A parent can only be owned by `owned1` or `owned2` once its DOM child is
  // owned by `outer`.
  GetElementById("owned1")->setAttribute(html_names::kAriaOwnsAttr,
                                         AtomicString("parent1"));
  GetElementById("owned2")->setAttribute(html_names::kAriaOwnsAttr,
                                         AtomicString("parent2"));
  cache.UpdateAXForAllDocuments();
  Vector<unsigned> expected_axids;
  for (const char* id : {"owned1", "child1", "parent1", "owned2", "child2",
                         "parent2", "container"}) {
    AXObject* object = cache.Get(GetElementById(id));
    ASSERT_NE(nullptr, object);
    expected_axids.push_back(object->AXObjectID());
  }
  ASSERT_EQ(cache.Get(GetElementById("owned1")),
            cache.Get(GetElementById("parent1"))->ParentObjectIfPresent());
  ASSERT_EQ(cache.Get(GetElementById("owned2")),
            cache.Get(GetElementById("parent2"))->ParentObjectIfPresent());

  auto& frame_client =
      static_cast<DetachStackPositionWebFrameClient&>(WebFrameClient());
  frame_client.detached_axids_.clear();
  cache.RemoveSubtree(GetElementById("container"));

  EXPECT_EQ(expected_axids, frame_client.detached_axids_);
}

// A node-less AXObject, like a validation message, with hooks for controlling
// notifications and removals during queued dispatch.
class QueuedDispatchTestAXObject final : public AXObject {
 public:
  QueuedDispatchTestAXObject(AXObjectCacheImpl& ax_object_cache, String name)
      : AXObject(ax_object_cache), name_(std::move(name)) {}

  static Vector<String>* log_;

  void SetNotifyTargetOnComputeIsIgnored(AXObject* obj) {
    notify_target_on_compute_is_ignored_ = obj;
  }
  void SetNotifyTargetOnDispatch(AXObject* obj) {
    notify_target_on_dispatch_ = obj;
  }
  void SetRemoveTargetOnDispatch(AXObject* obj) {
    remove_target_on_dispatch_ = obj;
  }

  // AXObject:
  void ChildrenChangedWithCleanLayout() final {
    if (log_) {
      log_->push_back(name_ + "-begin");
    }
    if (AXObject* target = notify_target_on_dispatch_) {
      notify_target_on_dispatch_ = nullptr;
      AXObjectCache().ChildrenChangedOnAncestorOf(target);
    }
    if (AXObject* target = remove_target_on_dispatch_) {
      remove_target_on_dispatch_ = nullptr;
      AXObjectCache().Remove(target, /*notify_parent=*/false);
    }
    if (log_) {
      log_->push_back(name_ + "-end");
    }
  }
  bool ComputeIsIgnored(IgnoredReasons*) const final {
    if (AXObject* target = notify_target_on_compute_is_ignored_) {
      notify_target_on_compute_is_ignored_ = nullptr;
      AXObjectCache().ChildrenChangedOnAncestorOf(target);
    }
    return false;
  }
  Document* GetDocument() const final { return &AXObjectCache().GetDocument(); }
  void AddChildren() final {}
  ax::mojom::blink::Role NativeRoleIgnoringAria() const final {
    return ax::mojom::blink::Role::kUnknown;
  }
  String ToString(bool verbose) const final { return name_; }

  void Trace(Visitor* visitor) const final {
    visitor->Trace(notify_target_on_compute_is_ignored_);
    visitor->Trace(notify_target_on_dispatch_);
    visitor->Trace(remove_target_on_dispatch_);
    AXObject::Trace(visitor);
  }

 private:
  String name_;
  mutable Member<AXObject> notify_target_on_compute_is_ignored_;
  Member<AXObject> notify_target_on_dispatch_;
  Member<AXObject> remove_target_on_dispatch_;
};

Vector<String>* QueuedDispatchTestAXObject::log_ = nullptr;

// A and B are included ancestors. During kProcessDeferredUpdates, a
// children-changed notification raised inside a
// ScopedCachedAttributeValuesUpdate queues A instead of dispatching it. When
// the scope exits and A is dispatched, its handler raises another
// notification, which must append B to the queue and run it after A's
// handler returns, not nested inside it.
TEST_F(AccessibilityTest, QueuedChildrenChangedFlattensReentrantDispatch) {
  SetBodyInnerHTML(R"HTML(<p>text</p>)HTML");
  auto& cache = GetAXObjectCache();
  UpdateAllLifecyclePhasesForTest();
  AXObject* root = cache.Root();
  ASSERT_NE(nullptr, root);

  Vector<String> log;
  base::AutoReset<Vector<String>*> scoped_log(&QueuedDispatchTestAXObject::log_,
                                              &log);
  auto* parent_a = MakeGarbageCollected<QueuedDispatchTestAXObject>(cache, "A");
  auto* child_a =
      MakeGarbageCollected<QueuedDispatchTestAXObject>(cache, "child-a");
  auto* parent_b = MakeGarbageCollected<QueuedDispatchTestAXObject>(cache, "B");
  auto* child_b =
      MakeGarbageCollected<QueuedDispatchTestAXObject>(cache, "child-b");
  cache.AssociateAXID(parent_a);
  cache.AssociateAXID(child_a);
  cache.AssociateAXID(parent_b);
  cache.AssociateAXID(child_b);
  parent_a->SetParent(root);
  parent_b->SetParent(root);
  child_a->SetParent(parent_a);
  child_b->SetParent(parent_b);
  // A and B are clean, included ancestors.
  for (QueuedDispatchTestAXObject* included : {parent_a, parent_b}) {
    included->cached_is_ignored_ = false;
    included->cached_is_ignored_but_included_in_tree_ = false;
    included->cached_values_need_update_ = false;
  }

  // While A is being dispatched, raise a notification that queues B.
  parent_a->SetNotifyTargetOnDispatch(child_b);

  ASSERT_EQ(AXObjectCacheLifecycle::kDeferTreeUpdates,
            cache.lifecycle().GetState());
  cache.lifecycle_.AdvanceTo(AXObjectCacheLifecycle::kProcessDeferredUpdates);
  {
    AXObjectCacheImpl::ScopedCachedAttributeValuesUpdate guard(cache);
    cache.ChildrenChangedOnAncestorOf(child_a);
    // Not dispatched while the scope is alive.
    EXPECT_TRUE(log.empty());
  }
  cache.lifecycle_.EnsureStateAtMost(AXObjectCacheLifecycle::kDeferTreeUpdates);

  EXPECT_EQ((Vector<String>{"A-begin", "A-end", "B-begin", "B-end"}), log);
  EXPECT_TRUE(cache.queued_children_changed_ancestors_.empty());
  EXPECT_FALSE(cache.in_cached_attribute_values_update_);
}

// The child has dirty children and stale cached values. Recomputing them
// from UpdateChildrenIfNecessary() raises a children-changed notification
// that queues the parent; when the outermost scope dispatches it, the parent
// removes the child, like a RemoveSubtree() cascade. On return,
// UpdateChildrenIfNecessary() must notice the removal instead of reaching
// the CHECK in ClearChildren().
TEST_F(AccessibilityTest,
       UpdateChildrenIfNecessaryToleratesDetachDuringCachedValueUpdate) {
  SetBodyInnerHTML(R"HTML(<p>text</p>)HTML");
  auto& cache = GetAXObjectCache();
  UpdateAllLifecyclePhasesForTest();
  AXObject* root = cache.Root();
  ASSERT_NE(nullptr, root);

  auto* parent =
      MakeGarbageCollected<QueuedDispatchTestAXObject>(cache, "parent");
  auto* child =
      MakeGarbageCollected<QueuedDispatchTestAXObject>(cache, "child");
  cache.AssociateAXID(parent);
  cache.AssociateAXID(child);
  parent->SetParent(root);
  child->SetParent(parent);
  parent->cached_is_ignored_ = false;
  parent->cached_is_ignored_but_included_in_tree_ = false;
  parent->cached_values_need_update_ = false;
  // Like an object invalidated while updates are being processed: the child
  // needs both a children update and a cached-value update.
  child->cached_is_ignored_ = false;
  child->cached_is_ignored_but_included_in_tree_ = false;
  child->children_dirty_ = true;

  // The child's update raises a notification on its parent; dispatching it
  // removes the child, like a RemoveSubtree() cascade.
  child->SetNotifyTargetOnComputeIsIgnored(child);
  parent->SetRemoveTargetOnDispatch(child);

  ASSERT_EQ(AXObjectCacheLifecycle::kDeferTreeUpdates,
            cache.lifecycle().GetState());
  cache.lifecycle_.AdvanceTo(AXObjectCacheLifecycle::kProcessDeferredUpdates);
  child->UpdateChildrenIfNecessary();
  cache.lifecycle_.EnsureStateAtMost(AXObjectCacheLifecycle::kDeferTreeUpdates);

  EXPECT_TRUE(child->IsDetached());
  EXPECT_TRUE(parent->NeedsToUpdateChildren());
  EXPECT_TRUE(cache.queued_children_changed_ancestors_.empty());
  EXPECT_FALSE(cache.in_cached_attribute_values_update_);
}

TEST_F(AccessibilityTest,
       FinalizeTreeClearsDirtyDescendantsBelowCleanIgnoredObject) {
  SetBodyInnerHTML(R"HTML(
      <p id="before">before</p>
      <div>
        <p id="paragraph">paragraph</p>
      </div>
      <p id="after">after</p>)HTML");

  auto& cache = GetAXObjectCache();
  AXObject* body = GetAXBodyObject();
  ASSERT_NE(nullptr, body);
  ASSERT_EQ(3, body->ChildCountIncludingIgnored());
  AXObject* ignored_div = body->ChildAtIncludingIgnored(1);
  ASSERT_NE(nullptr, ignored_div);
  ASSERT_TRUE(ignored_div->IsIgnored());
  AXObject* paragraph = GetAXObjectByElementId("paragraph");
  ASSERT_NE(nullptr, paragraph);
  ASSERT_EQ(ignored_div, paragraph->ParentObjectIncludedInTree());
  AXObject* text = paragraph->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, text);
  ASSERT_EQ(ax::mojom::Role::kStaticText, text->RoleValue());

  text->SetNeedsToUpdateChildren();
  ASSERT_TRUE(paragraph->HasDirtyDescendants());
  ASSERT_TRUE(ignored_div->HasDirtyDescendants());

  // Simulate a state that can occur mid-finalization: the ignored ancestor was
  // already processed and had its dirty-descendant bit cleared, but a
  // descendant below it was dirtied later in the same tree update.
  ignored_div->SetHasDirtyDescendants(false);
  cache.UpdateAXForAllDocuments();
  EXPECT_FALSE(paragraph->HasDirtyDescendants());
}

TEST_F(AccessibilityTest, FormRoleUpdatesWhenAriaLabelIsAdded) {
  SetBodyInnerHTML("<div id=\"form\" role=\"form\">Contents</div>");

  // Ensure the initial, unnamed role is cached before adding the label.
  AXObject* form = GetAXObjectByElementId("form");
  ASSERT_NE(nullptr, form);
  EXPECT_EQ(ax::mojom::Role::kGenericContainer, form->RoleValue());

  Element* form_element = GetElementById("form");
  ASSERT_NE(nullptr, form_element);
  form_element->setAttribute(html_names::kAriaLabelAttr,
                             AtomicString("Search form"));

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  GetAXObjectCache().UpdateAXForAllDocuments();

  // A role change recreates the AXObject.
  form = GetAXObjectByElementId("form");
  ASSERT_NE(nullptr, form);
  EXPECT_EQ(ax::mojom::Role::kForm, form->RoleValue());
}

// Test to make sure that inserting a cell updates the roles of all of the cells
// after it in the row, not only the next one.
TEST_F(AccessibilityTest, TableHeaderRolesUpdateWhenCellIsInsertedBefore) {
  SetBodyInnerHTML(R"HTML(
    <table>
      <tr id="row"><th>A</th><th>B</th><th>C</th><th id="last">D</th></tr>
      <tr><td>1</td><td>2</td><td>3</td><td>4</td></tr>
    </table>
  )HTML");

  AXObject* last = GetAXObjectByElementId("last");
  ASSERT_NE(nullptr, last);
  EXPECT_EQ(ax::mojom::Role::kColumnHeader, last->RoleValue());

  // A non-empty data cell at the start of the row makes the last header cell a
  // row header.
  Element* cell = GetDocument().CreateRawElement(html_names::kTdTag);
  cell->setTextContent("x");
  Element* row = GetElementById("row");
  ASSERT_NE(nullptr, row);
  row->insertBefore(cell, row->firstChild());

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  GetAXObjectCache().UpdateAXForAllDocuments();

  last = GetAXObjectByElementId("last");
  ASSERT_NE(nullptr, last);
  EXPECT_EQ(ax::mojom::Role::kRowHeader, last->RoleValue());
}

TEST_F(AccessibilityTest, AccessibilityFocus) {
  String test_content =
      "<body>"
      "<button id=button></button>"
      "<ul id=ul></ul>"
      "</body>";

  SetBodyInnerHTML(test_content);
  Element* root(GetDocument().documentElement());
  Element* button = root->getElementById(AtomicString("button"));
  ASSERT_NE(nullptr, button);
  Element* ul = root->getElementById(AtomicString("ul"));
  ASSERT_NE(nullptr, ul);

  auto& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeBasic);
  EXPECT_EQ(nullptr, cache.GetAccessibilityFocus());
  auto* ax_button = cache.FirstObjectWithRole(ax::mojom::Role::kButton);
  ASSERT_NE(nullptr, ax_button);
  ui::AXActionData action;
  action.action = ax::mojom::Action::kSetAccessibilityFocus;
  ax_button->PerformAction(action);
  EXPECT_EQ(button, cache.GetAccessibilityFocus());

  auto* ax_ul = cache.FirstObjectWithRole(ax::mojom::Role::kList);
  ASSERT_NE(nullptr, ax_ul);
  ax_ul->PerformAction(action);
  EXPECT_EQ(ul, cache.GetAccessibilityFocus());
}

TEST_F(AccessibilityTest, LocationSerializationDelayForAccessibilityFocus) {
  SetBodyInnerHTML(R"HTML(
      <button id="button">Click</button>
  )HTML");

  Element* button = GetElementById("button");
  ASSERT_NE(nullptr, button);

  auto& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeBasic);

  auto* ax_button = cache.FirstObjectWithRole(ax::mojom::Role::kButton);
  ASSERT_NE(nullptr, ax_button);

  // Without any changes, delay defaults to non-focused delay (500ms).
  EXPECT_EQ(500, cache.GetLocationSerializationDelay());

  // Invalidate bounds on button when it does not have focus.
  cache.InvalidateBoundingBox(ax_button->AXObjectID());
  EXPECT_EQ(500, cache.GetLocationSerializationDelay());

  // Set accessibility focus on the button.
  ui::AXActionData action;
  action.action = ax::mojom::Action::kSetAccessibilityFocus;
  ax_button->PerformAction(action);
  EXPECT_EQ(button, cache.GetAccessibilityFocus());

  // With accessibility focus set, location updates are scheduled with
  // the focused delay (75ms) instead of the non-focused delay (500ms).
  EXPECT_EQ(75, cache.GetLocationSerializationDelay());

  // Clear accessibility focus and verify it reverts to 500ms.
  action.action = ax::mojom::Action::kClearAccessibilityFocus;
  ax_button->PerformAction(action);
  EXPECT_EQ(nullptr, cache.GetAccessibilityFocus());
  EXPECT_EQ(500, cache.GetLocationSerializationDelay());
}

TEST_F(AccessibilityTest, SetMenuListOptionsBoundsBasePickerClearsState) {
  SetBodyInnerHTML(R"HTML(
      <style>
        #sel, #sel::picker(select) {
          appearance: base-select;
        }
      </style>
      <select id="sel" autofocus>
        <option>one</option>
        <option>two</option>
      </select>)HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("sel"));
  ASSERT_NE(select, nullptr);
  select->ShowPopup();
  EXPECT_TRUE(select->PopupIsVisible());

  auto& cache = GetAXObjectCache();
  cache.current_menu_list_axid_ = 123;
  Vector<gfx::Rect> stale_bounds;
  stale_bounds.push_back(gfx::Rect(1, 2, 3, 4));
  cache.options_bounds_ = stale_bounds;

  Vector<gfx::Rect> new_bounds;
  new_bounds.push_back(gfx::Rect(5, 6, 7, 8));
  cache.SetMenuListOptionsBounds(select, new_bounds);

  EXPECT_EQ(cache.current_menu_list_axid_, 0);
  EXPECT_TRUE(cache.options_bounds_.empty());

  AXObject* ax_select = GetAXObjectByElementId("sel");
  ASSERT_NE(ax_select, nullptr);
  EXPECT_EQ(cache.GetOptionsBounds(*ax_select), nullptr);
}

#if AX_FAIL_FAST_BUILD()
TEST_F(AccessibilityTest, NodesRequiringCacheUpdate) {
  String test_content =
      "<body>"
      "<div id=foo></div>"
      "<div id=bar></div>"
      "<div id=baz></div>"
      "</body>";
  SetBodyInnerHTML(test_content);

  auto& cache = GetAXObjectCache();
  auto& nodes_requiring_cache_update = cache.GetNodesRequiringCacheUpdate();
  ASSERT_TRUE(nodes_requiring_cache_update.empty());

  AXObject* foo = GetAXObjectByElementId("foo");
  AXID foo_id = foo->AXObjectID();
  CHECK(foo);

  AXObject* bar = GetAXObjectByElementId("bar");
  AXID bar_id = bar->AXObjectID();
  CHECK(bar);

  AXObject* baz = GetAXObjectByElementId("baz");
  AXID baz_id = baz->AXObjectID();
  CHECK(baz);

  // DeferTreeUpdate() should require the node's cached attribute values be
  // updated. Make sure we are tracking these nodes in
  // GetNodesRequiringCacheUpdate() mapped to the correct update reason.
  cache.DeferTreeUpdate(TreeUpdateReason::kChildrenChanged, foo);
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(foo_id));
  ASSERT_EQ(nodes_requiring_cache_update.size(), 1U);

  auto entry = nodes_requiring_cache_update.find(foo_id);
  ASSERT_EQ(entry->value, TreeUpdateReason::kChildrenChanged);

  // Calling DeferTreeUpdate() on a second node should result in two entries in
  // GetNodesRequiringCacheUpdate().
  cache.DeferTreeUpdate(TreeUpdateReason::kUpdateAriaOwns, bar);
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(bar_id));
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(foo_id));
  ASSERT_EQ(nodes_requiring_cache_update.size(), 2U);

  entry = nodes_requiring_cache_update.find(bar_id);
  ASSERT_EQ(entry->value, TreeUpdateReason::kUpdateAriaOwns);

  // Calling DeferTreeUpdate() on a node already in
  // GetNodesRequiringCacheUpdate() should replace the existing entry.
  cache.DeferTreeUpdate(TreeUpdateReason::kMarkDocumentDirty, bar);
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(bar_id));
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(foo_id));
  ASSERT_EQ(nodes_requiring_cache_update.size(), 2U);

  entry = nodes_requiring_cache_update.find(bar_id);
  ASSERT_EQ(entry->value, TreeUpdateReason::kMarkDocumentDirty);

  // Calling SetCachedValuesNeedUpdate() on a third node should result in three
  // entries in GetNodesRequiringCacheUpdate().
  baz->SetCachedValuesNeedUpdate(true, TreeUpdateReason::kFocusableChanged);
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(baz_id));
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(bar_id));
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(foo_id));
  ASSERT_EQ(nodes_requiring_cache_update.size(), 3U);

  entry = nodes_requiring_cache_update.find(baz_id);
  ASSERT_EQ(entry->value, TreeUpdateReason::kFocusableChanged);

  // Detaching an object should remove it from GetNodesRequiringCacheUpdate().
  foo->Detach();
  ASSERT_EQ(nodes_requiring_cache_update.size(), 2U);
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(bar_id));
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(baz_id));

  // Reset foo's AXObjectCacheImpl to avoid failure on completion of test.
  foo->SetAXObjectCacheForTest(cache);

  // Removing an object from the AXCache should remove if from
  // GetNodesRequiringCacheUpdate(), as well.
  cache.Remove(bar_id, false);
  ASSERT_EQ(nodes_requiring_cache_update.size(), 1U);
  ASSERT_TRUE(nodes_requiring_cache_update.Contains(baz_id));

  // Calling SetCachedValuesNeedUpdate() to false will remove the last object
  // from GetNodesRequiringCacheUpdate().
  baz->SetCachedValuesNeedUpdate(false);
  ASSERT_TRUE(nodes_requiring_cache_update.empty());
}
#endif

class AXViewTransitionTest : public testing::Test {
 public:
  AXViewTransitionTest() {}

  void SetUp() override {
    web_view_helper_ = std::make_unique<frame_test_helpers::WebViewHelper>();
    web_view_helper_->Initialize();
    web_view_helper_->Resize(gfx::Size(200, 200));
  }

  void TearDown() override { web_view_helper_.reset(); }

  Document& GetDocument() {
    return *web_view_helper_->GetWebView()
                ->MainFrameImpl()
                ->GetFrame()
                ->GetDocument();
  }

  void UpdateAllLifecyclePhasesAndFinishDirectives() {
    UpdateAllLifecyclePhasesForTest();
    ViewTransitionTestUtils::ProcessPendingDirectives(GetDocument(),
                                                      LayerTreeHost());
  }

  cc::LayerTreeHost* LayerTreeHost() {
    return web_view_helper_->LocalMainFrame()
        ->FrameWidgetImpl()
        ->LayerTreeHostForTesting();
  }

  void SetHtmlInnerHTML(const String& content) {
    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(content);
    UpdateAllLifecyclePhasesForTest();
  }

  void UpdateAllLifecyclePhasesForTest() {
    web_view_helper_->GetWebView()->MainFrameWidget()->UpdateAllLifecyclePhases(
        DocumentUpdateReason::kTest);
  }

  using State = ViewTransition::State;

  State GetState(DOMViewTransition* transition) const {
    return transition->GetViewTransitionForTest()->state_;
  }

 protected:
  test::TaskEnvironment task_environment_;
  std::unique_ptr<frame_test_helpers::WebViewHelper> web_view_helper_;
};

TEST_F(AXViewTransitionTest, TransitionPseudoNotRelevant) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      .shared {
        width: 100px;
        height: 100px;
        view-transition-name: shared;
        contain: layout;
        background: green;
      }
    </style>
    <div id=target class=shared></div>
  )HTML");

  auto* script_state = ToScriptStateForMainWorld(GetDocument().GetFrame());
  ScriptState::Scope scope(script_state);

  MockFunctionScope funcs(script_state);
  auto* view_transition_callback = V8ViewTransitionCallback::Create(
      funcs.ExpectCall()->ToV8Function(script_state));

  auto* transition = ViewTransitionSupplement::startViewTransition(
      script_state, GetDocument(), view_transition_callback,
      ASSERT_NO_EXCEPTION);

  ScriptPromiseTester finish_tester(script_state,
                                    transition->finished(script_state));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(GetState(transition), State::kCapturing);

  UpdateAllLifecyclePhasesAndFinishDirectives();
  EXPECT_EQ(GetState(transition), State::kDOMCallbackRunning);

  // We should have a start request from the async callback passed to start()
  // resolving.
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesAndFinishDirectives();

  // We should have a transition pseudo
  auto* transition_pseudo = GetDocument().documentElement()->GetPseudoElement(
      kPseudoIdViewTransition);
  ASSERT_TRUE(transition_pseudo);
  auto* container_pseudo = transition_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionGroup, AtomicString("shared"));
  ASSERT_TRUE(container_pseudo);
  auto* image_wrapper_pseudo = container_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionImagePair, AtomicString("shared"));
  ASSERT_TRUE(image_wrapper_pseudo);
  auto* nested_groups_pseudo = container_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionGroupChildren, AtomicString("shared"));
  ASSERT_FALSE(nested_groups_pseudo);
  auto* incoming_image_pseudo = image_wrapper_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionNew, AtomicString("shared"));
  ASSERT_TRUE(incoming_image_pseudo);
  auto* outgoing_image_pseudo = image_wrapper_pseudo->GetPseudoElement(
      kPseudoIdViewTransitionOld, AtomicString("shared"));
  ASSERT_TRUE(outgoing_image_pseudo);

  ASSERT_TRUE(transition_pseudo->GetLayoutObject());
  ASSERT_TRUE(container_pseudo->GetLayoutObject());
  ASSERT_TRUE(image_wrapper_pseudo->GetLayoutObject());
  ASSERT_TRUE(incoming_image_pseudo->GetLayoutObject());
  ASSERT_TRUE(outgoing_image_pseudo->GetLayoutObject());

  EXPECT_FALSE(AXObjectCacheImpl::IsRelevantPseudoElement(*transition_pseudo));
  EXPECT_FALSE(AXObjectCacheImpl::IsRelevantPseudoElement(*container_pseudo));
  EXPECT_FALSE(
      AXObjectCacheImpl::IsRelevantPseudoElement(*image_wrapper_pseudo));
  EXPECT_FALSE(
      AXObjectCacheImpl::IsRelevantPseudoElement(*incoming_image_pseudo));
  EXPECT_FALSE(
      AXObjectCacheImpl::IsRelevantPseudoElement(*outgoing_image_pseudo));
}

class AccessibilityEnabledLaterTest : public AccessibilityTest {
  USING_FAST_MALLOC(AccessibilityEnabledLaterTest);

 public:
  AccessibilityEnabledLaterTest(LocalFrameClient* local_frame_client = nullptr)
      : AccessibilityTest(local_frame_client) {}

  void SetUp() override { RenderingTest::SetUp(); }

  void EnableAccessibility() {
    ax_context_ =
        std::make_unique<AXContext>(GetDocument(), ui::kAXModeComplete);
  }
};

TEST_F(AccessibilityTest, CanvasWithContentVisibilityAutoShouldNotCrash) {
  // Test that canvas fallback content with content-visibility: auto
  // doesn't cause display lock crashes when accessibility is enabled.
  SetBodyInnerHTML(R"HTML(
    <canvas style="content-visibility: auto;">
      <div>Canvas fallback content</div>
    </canvas>
  )HTML");
}

TEST_F(AccessibilityTest, ValidationMessageIncludedInRootChildren) {
#if BUILDFLAG(IS_WIN)
  blink::WebFontRendering::SetMenuFontMetrics(
      blink::WebString::FromAscii("Arial"), 12);
#endif
  SetBodyInnerHTML(R"HTML(<input id="input">)HTML");

  AXObject* root = GetAXRootObject();
  ASSERT_TRUE(root);

  auto* input = To<HTMLInputElement>(GetElementById("input"));
  ASSERT_TRUE(input);
  input->setCustomValidity("Error");
  input->reportValidity();
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  AXObject* message = GetAXObjectCache().ValidationMessageObjectIfInvalid();
  ASSERT_TRUE(message);
  EXPECT_TRUE(root->CachedChildrenIncludingIgnored().Contains(message));
}

TEST_F(AccessibilityTest, RestoreAriaOwnsAfterAriaHiddenRemoved) {
  SetBodyInnerHTML(R"HTML(
      <div id="container">
        <ul id="list" aria-owns="item1 item2"></ul>
      </div>
      <li id="item1">Item 1</li>
      <li id="item2">Item 2</li>
  )HTML");

  AXObject* list = GetAXObjectByElementId("list");
  ASSERT_NE(nullptr, list);

  AXObject* item1 = GetAXObjectByElementId("item1");
  ASSERT_NE(nullptr, item1);

  AXObject* item2 = GetAXObjectByElementId("item2");
  ASSERT_NE(nullptr, item2);

  // Initial state: list owns item1 and item2.
  EXPECT_EQ(2u, list->ChildrenIncludingIgnored().size());
  EXPECT_EQ(list, item1->ParentObject());
  EXPECT_EQ(list, item2->ParentObject());

  // Set aria-hidden on container.
  Element* container = GetElementById("container");
  ASSERT_NE(nullptr, container);
  container->setAttribute(html_names::kAriaHiddenAttr, AtomicString("true"));
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  // list should now be hidden/ignored, and the items should not be owned by it.
  list = GetAXObjectByElementId("list");
  if (list) {
    EXPECT_TRUE(list->IsIgnored());
    EXPECT_EQ(0u, list->ChildrenIncludingIgnored().size());
  }

  // item1 and item2 should have their parent restored.
  item1 = GetAXObjectByElementId("item1");
  ASSERT_NE(nullptr, item1);
  EXPECT_NE(list, item1->ParentObject());

  item2 = GetAXObjectByElementId("item2");
  ASSERT_NE(nullptr, item2);
  EXPECT_NE(list, item2->ParentObject());

  // Remove aria-hidden from container.
  container->removeAttribute(html_names::kAriaHiddenAttr);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  // list should be restored and own the items again.
  list = GetAXObjectByElementId("list");
  ASSERT_NE(nullptr, list);
  EXPECT_FALSE(list->IsIgnored());

  item1 = GetAXObjectByElementId("item1");
  ASSERT_NE(nullptr, item1);

  item2 = GetAXObjectByElementId("item2");
  ASSERT_NE(nullptr, item2);

  EXPECT_EQ(2u, list->ChildrenIncludingIgnored().size());
  EXPECT_EQ(list, item1->ParentObject());
  EXPECT_EQ(list, item2->ParentObject());
}

// Regression test for crbug.com/503872382.
TEST_F(AccessibilityTest, ReleaseAriaOwnedChildWhenOwnerBecomesEditable) {
  SetBodyInnerHTML(R"HTML(
      <ul id="list" aria-owns="item"></ul>
      <li id="item">Item</li>
  )HTML");

  AXObject* item = GetAXObjectByElementId("item");
  ASSERT_NE(nullptr, item);
  EXPECT_EQ(GetAXObjectByElementId("list"), item->ParentObject());

  // The element with aria-owns stops being a valid owner.
  Element* list_element = GetElementById("list");
  list_element->setAttribute(html_names::kContenteditableAttr, g_empty_atom);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  AXObject* list = GetAXObjectByElementId("list");
  item = GetAXObjectByElementId("item");
  ASSERT_NE(nullptr, list);
  ASSERT_NE(nullptr, item);
  EXPECT_EQ(0u, list->ChildrenIncludingIgnored().size());
  EXPECT_EQ(GetAXBodyObject(), item->ParentObject());

  // The element with aria-owns becomes a valid owner again.
  list_element->removeAttribute(html_names::kContenteditableAttr);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  list = GetAXObjectByElementId("list");
  item = GetAXObjectByElementId("item");
  ASSERT_NE(nullptr, list);
  ASSERT_NE(nullptr, item);
  EXPECT_EQ(list, item->ParentObject());
  EXPECT_TRUE(list->ChildrenIncludingIgnored().Contains(item));
}

// Regression test for crbug.com/503872382.
TEST_F(AccessibilityTest, LazyRemovalOfInvalidAriaOwnsRestoresParent) {
  SetBodyInnerHTML(R"HTML(
      <ul id="list" aria-owns="item"></ul>
      <li id="item">Item</li>
  )HTML");

  // Hold a cache reference, as each GetAXObjectCache() runs a lifecycle update.
  AXObjectCacheImpl& cache = GetAXObjectCache();
  AXObject* item = GetAXObjectByElementId("item");
  ASSERT_NE(nullptr, item);
  EXPECT_EQ(GetAXObjectByElementId("list"), item->ParentObject());

  // The element with aria-owns stops being a valid owner.
  GetElementById("list")->setAttribute(html_names::kContenteditableAttr,
                                       g_empty_atom);

  // Lazy revalidation (which requires clean layout) detaches the child from
  // its invalid owner; its natural parent will be restored by the next update.
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  ASSERT_TRUE(cache.IsAriaOwned(item));
  EXPECT_EQ(nullptr, cache.ValidatedAriaOwner(item));
  EXPECT_EQ(nullptr, item->ParentObjectIfPresent());

  cache.UpdateAXForAllDocuments();

  item = GetAXObjectByElementId("item");
  ASSERT_NE(nullptr, item);
  EXPECT_EQ(GetAXBodyObject(), item->ParentObject());
}

#if AX_FAIL_FAST_BUILD()
// Regression test for crbug.com/511730260: the cache's included node count and
// the serializer's client tree count may diverge when an included node is left
// unreachable from the root during loading; this must not crash the browser.
//
// The last update of a serialization pass carries AXTreeChecks::node_count.
// The browser applies those updates, and AXTree::CheckTreeConsistency() checks
// that node_count matches the size of the resulting tree (id_map_.size()) and
// crashes (NOTREACHED) if it does not. That size also equals the serializer's
// client tree count (ClientTreeNodeCount()), which is the number of nodes in
// its current client tree.
//
// The cache also keeps a separate included node count (GetIncludedNodeCount())
// that can diverge from the client tree count (crbug.com/456786676). Sending
// that value as node_count could cause a crash because of "tree inconsistency".
//
// This test creates that divergence: |owner| aria-owns |target|, then leaves
// |target| included but unreachable from the root during loading, so the
// serializer never reaches it. The test then verifies node_count tracks the
// client tree count, not the cache's included count.
TEST_F(AccessibilityTest,
       TreeChecksNodeCountMatchesSerializerClientTreeWhenIncludedCountDrifts) {
  // |owner| aria-owns |target|, so |target| is an aria-owned child of |owner|
  // in the accessibility tree without being its DOM child.
  StringBuilder body;
  body.Append(R"HTML(
      <div id="owner" aria-owns="target"></div>
      <div id="target" role="button" aria-label="Target"></div>
  )HTML");
  // Having more than 100 included nodes skips the expensive DCHECK that the
  // renderer-side CheckTreeConsistency() runs only for small trees, comparing
  // the cache's included count against a recursive count from the root.
  for (int i = 0; i < 150; ++i) {
    body.Append("<p>x</p>");
  }
  SetBodyInnerHTML(body.ReleaseString());

  auto& cache = GetAXObjectCache();
  AXObject* owner = GetAXObjectByElementId("owner");
  AXObject* target = GetAXObjectByElementId("target");
  ASSERT_TRUE(owner);
  ASSERT_TRUE(target);
  ASSERT_EQ(owner, target->ParentObject());
  ASSERT_TRUE(owner->CachedChildrenIncludingIgnored().Contains(target));
  ASSERT_GT(cache.GetIncludedNodeCount(), 100u);

  // Reset the serializer so the next pass re-serializes the whole tree.
  cache.ResetSerializer();
  ASSERT_FALSE(cache.HasObjectsPendingSerialization());

  const AXID target_id = target->AXObjectID();

  // Make |target| unreachable from the root. ClearChildren() drops it from
  // |owner|'s child list, and SetParent() then restores its parent pointer but
  // not its place in the child list. Therefore |target| stays included and
  // parented yet no ancestor lists it, so the serializer will never reach it.
  owner->ClearChildren();
  ASSERT_TRUE(target->IsMissingParent());
  target->SetParent(owner);
  ASSERT_EQ(owner, target->ParentObjectIfPresent());
  ASSERT_FALSE(target->IsMissingParent());
  ASSERT_TRUE(target->IsIncludedInTree());
  ASSERT_FALSE(owner->CachedChildrenIncludingIgnored().Contains(target));

  // Set the state of the document to "loading" so the consistency checks in
  // CheckTreeIsFinalized() (every included node must be listed by its parent)
  // are skipped, leaving |target| in place instead of crashing the renderer.
  // SerializeAXUpdatesIfNeeded() does not serialize anything here but
  // resets the cache lifecycle state so the next pass can advance it again.
  GetDocument().SetReadyState(Document::kLoading);
  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  cache.SerializeAXUpdatesIfNeeded(GetDocument());
  ASSERT_FALSE(cache.IsDirty());
  ASSERT_FALSE(cache.HasObjectsPendingSerialization());

  // Confirm that |target| is still included and parented to |owner|, while
  // absent from its child list. It is the one unreachable included node, so the
  // included count exceeds the client tree count by one.
  owner = GetAXObjectByElementId("owner");
  target = GetAXObjectByElementId("target");
  ASSERT_TRUE(owner);
  ASSERT_TRUE(target);
  ASSERT_EQ(target_id, target->AXObjectID());
  ASSERT_TRUE(target->IsIncludedInTree());
  ASSERT_FALSE(target->IsMissingParent());
  ASSERT_EQ(owner, target->ParentObjectIfPresent());
  ASSERT_FALSE(owner->CachedChildrenIncludingIgnored().Contains(target));

  // Serialize, calling GetUpdatesAndEventsForSerialization directly to capture
  // the list of updates.
  cache.AddDirtyObjectToSerializationQueue(cache.Root());
  std::vector<ui::AXTreeUpdate> updates;
  std::vector<ui::AXEvent> events;
  bool had_end_of_test_event = false;
  bool had_load_complete_messages = false;
  {
    ScopedFreezeAXCache freeze(cache);
    ASSERT_TRUE(cache.HasObjectsPendingSerialization());
    cache.GetUpdatesAndEventsForSerialization(
        updates, events, had_end_of_test_event, had_load_complete_messages);
  }

  // |target| is counted as included but never serialized, so node_count is
  // exactly one below the cache's included count.
  ASSERT_FALSE(updates.empty());
  ASSERT_TRUE(updates.back().tree_checks.has_value());
  ASSERT_EQ(updates.back().tree_checks->node_count + 1,
            cache.GetIncludedNodeCount());

  // This serialization pass serialized the entire reachable tree, so its
  // distinct node ids are exactly what the browser maps into id_map_. Verify
  // that node_count equals the number of serialized nodes, and that |target|
  // is not among them.
  HashSet<AXID> serialized_node_ids;
  for (const auto& update : updates) {
    for (const auto& node : update.nodes) {
      serialized_node_ids.insert(node.id);
    }
  }
  EXPECT_EQ(updates.back().tree_checks->node_count,
            static_cast<size_t>(serialized_node_ids.size()));
  EXPECT_FALSE(serialized_node_ids.Contains(target_id));
}
#endif  // AX_FAIL_FAST_BUILD()

// Test that `PreviousLayoutObjectTextOnLine` handles `LayoutText` objects where
// `IsInLayoutNGInlineFormattingContext()` is false without crashing on DCHECK.
TEST_F(AccessibilityTest, ComputeNodesOnLineWithNonIfcText) {
  SetBodyInnerHTML(R"HTML(
    <div id="container">
      <span id="target">Visible text</span>
    </div>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);

  Element* container = GetElementById("container");
  Text* new_text = GetDocument().createTextNode("Unlaid out text ");
  container->insertBefore(new_text, GetElementById("target"));
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  new_text->GetLayoutObject()->SetIsInLayoutNGInlineFormattingContext(false);

  AXObject* target = GetAXObjectByElementId("target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->GetLayoutObject());

  cache.ComputeNodesOnLine(target->GetLayoutObject());
}

// Test to make sure that we don't reprocess a text object on every line it
// spans, walking all of its remaining fragments and the rest of its last line
// each time, which will cause quadratic growth in `ComputeNodesOnLine()`. The
// repeated work counts toward the traversal limit, so it would also leave the
// objects on the lines after the text unlinked.
TEST_F(AccessibilityTest, ComputeNodesOnLineAfterLongMultilineText) {
  constexpr int kLineCount = 2500;
  constexpr int kTrailingSpanCount = 200;
  StringBuilder html;
  html.Append("<div style='white-space:pre'><span>");
  for (int i = 0; i < kLineCount; ++i) {
    html.Append("line\n");
  }
  html.Append("last</span>");
  for (int i = 0; i < kTrailingSpanCount; ++i) {
    html.Append("<span>x</span>");
  }
  html.Append("\n<span id='first'>first</span><span id='second'>second</span>");
  html.Append("</div>");
  SetBodyInnerHTML(html.ReleaseString());

  const LayoutObject* first =
      GetElementById("first")->firstChild()->GetLayoutObject();
  const LayoutObject* second =
      GetElementById("second")->firstChild()->GetLayoutObject();
  ASSERT_TRUE(first);
  ASSERT_TRUE(second);

  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.ClearCachedNodesOnLine();
  cache.ComputeNodesOnLine(first);
  EXPECT_EQ(second, cache.CachedNextOnLine(first));
  EXPECT_EQ(first, cache.CachedPreviousOnLine(second));
}

// Test that a text object spanning several lines is linked to the objects
// before its first fragment and after its last fragment.
TEST_F(AccessibilityTest, ComputeNodesOnLineWithMultilineText) {
  SetBodyInnerHTML(R"HTML(
    <div style="white-space:pre"><span id="before">before</span><span
        id="text">first
second
last</span><span id="after">after</span></div>
  )HTML");

  const LayoutObject* before =
      GetElementById("before")->firstChild()->GetLayoutObject();
  const LayoutObject* text =
      GetElementById("text")->firstChild()->GetLayoutObject();
  const LayoutObject* after =
      GetElementById("after")->firstChild()->GetLayoutObject();
  ASSERT_TRUE(before);
  ASSERT_TRUE(text);
  ASSERT_TRUE(after);

  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.ClearCachedNodesOnLine();
  cache.ComputeNodesOnLine(text);
  EXPECT_EQ(nullptr, cache.CachedPreviousOnLine(before));
  EXPECT_EQ(text, cache.CachedNextOnLine(before));
  EXPECT_EQ(before, cache.CachedPreviousOnLine(text));
  EXPECT_EQ(after, cache.CachedNextOnLine(text));
  EXPECT_EQ(text, cache.CachedPreviousOnLine(after));
  EXPECT_EQ(nullptr, cache.CachedNextOnLine(after));
}

TEST_F(AccessibilityTest, IsRelevantSlotElement) {
  SetBodyInnerHTML(R"HTML(
    <select id="sel"><option>one</option></select>
    <select id="empty_sel"></select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("sel"));
  ASSERT_NE(select, nullptr);
  ShadowRoot* shadow_root = select->UserAgentShadowRoot();
  ASSERT_NE(shadow_root, nullptr);
  auto* slot = To<HTMLSlotElement>(
      shadow_root->getElementById(shadow_element_names::kSelectOptions));
  ASSERT_NE(slot, nullptr);
  EXPECT_TRUE(AXObjectCacheImpl::IsRelevantSlotElement(*slot));

  auto* empty_select = To<HTMLSelectElement>(GetElementById("empty_sel"));
  ASSERT_NE(empty_select, nullptr);
  ShadowRoot* empty_shadow_root = empty_select->UserAgentShadowRoot();
  ASSERT_NE(empty_shadow_root, nullptr);
  auto* empty_slot = To<HTMLSlotElement>(
      empty_shadow_root->getElementById(shadow_element_names::kSelectOptions));
  ASSERT_NE(empty_slot, nullptr);
  EXPECT_TRUE(AXObjectCacheImpl::IsRelevantSlotElement(*empty_slot));
}

TEST_F(AccessibilityTest, AriaModalRetainsActiveStateWhenFocusMovesToBody) {
  GetDocument().GetSettings()->SetAriaModalPrunesAXTree(true);

  SetBodyInnerHTML(R"HTML(
    <button id="bg_button">Background Button</button>
    <div id="dialog" role="dialog" aria-modal="true">
      <button id="modal_button">Modal Button</button>
    </div>
  )HTML");

  AXObjectCacheImpl* cache =
      To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_NE(cache, nullptr);

  Element* modal_button = GetElementById("modal_button");
  ASSERT_NE(modal_button, nullptr);

  // Focus node inside the modal dialog.
  cache->HandleFocusedUIElementChanged(nullptr, modal_button);
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), GetElementById("dialog"));

  // Move focus to document body (ancestor of dialog).
  cache->HandleFocusedUIElementChanged(modal_button, GetDocument().body());

  // Verify active_aria_modal_dialog_ remains set when focus moves to an
  // ancestor.
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), GetElementById("dialog"));
}

TEST_F(AccessibilityTest, AriaModalClearsWhenFocusMovesToBackgroundButton) {
  GetDocument().GetSettings()->SetAriaModalPrunesAXTree(true);

  SetBodyInnerHTML(R"HTML(
    <button id="bg_button">Background Button</button>
    <div id="dialog" role="dialog" aria-modal="true">
      <button id="modal_button">Modal Button</button>
    </div>
  )HTML");

  AXObjectCacheImpl* cache =
      To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_NE(cache, nullptr);

  Element* bg_button = GetElementById("bg_button");
  Element* modal_button = GetElementById("modal_button");
  ASSERT_NE(bg_button, nullptr);
  ASSERT_NE(modal_button, nullptr);

  // Focus node inside the modal dialog.
  cache->HandleFocusedUIElementChanged(nullptr, modal_button);
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), GetElementById("dialog"));

  // Move focus outside the modal dialog to the background button.
  cache->HandleFocusedUIElementChanged(modal_button, bg_button);

  // Verify active_aria_modal_dialog_ is cleared when focus moves to background.
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), nullptr);
}

TEST_F(AccessibilityTest, AriaModalClearsWhenModalBecomesDisplayNone) {
  GetDocument().GetSettings()->SetAriaModalPrunesAXTree(true);

  SetBodyInnerHTML(R"HTML(
    <div id="dialog" role="dialog" aria-modal="true">
      <button id="modal_button">Modal Button</button>
    </div>
  )HTML");

  AXObjectCacheImpl* cache =
      To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_NE(cache, nullptr);

  Element* dialog = GetElementById("dialog");
  Element* modal_button = GetElementById("modal_button");
  ASSERT_NE(dialog, nullptr);
  ASSERT_NE(modal_button, nullptr);

  cache->HandleFocusedUIElementChanged(nullptr, modal_button);
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), dialog);

  // Hide the dialog via display: none.
  dialog->setAttribute(html_names::kStyleAttr, AtomicString("display: none;"));
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Trigger update.
  cache->HandleFocusedUIElementChanged(modal_button, GetDocument().body());

  // Verify active_aria_modal_dialog_ is cleared when dialog is display: none.
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), nullptr);
}

TEST_F(AccessibilityTest, AriaModalClearsWhenAttributeChangesToFalse) {
  GetDocument().GetSettings()->SetAriaModalPrunesAXTree(true);

  SetBodyInnerHTML(R"HTML(
    <div id="dialog" role="dialog" aria-modal="true">
      <button id="modal_button">Modal Button</button>
    </div>
  )HTML");

  AXObjectCacheImpl* cache =
      To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_NE(cache, nullptr);

  Element* dialog = GetElementById("dialog");
  Element* modal_button = GetElementById("modal_button");
  ASSERT_NE(dialog, nullptr);
  ASSERT_NE(modal_button, nullptr);

  cache->HandleFocusedUIElementChanged(nullptr, modal_button);
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), dialog);

  // Change aria-modal attribute to false.
  dialog->setAttribute(html_names::kAriaModalAttr, AtomicString("false"));

  // Trigger update.
  cache->HandleFocusedUIElementChanged(modal_button, GetDocument().body());

  // Verify active_aria_modal_dialog_ is cleared when aria-modal="false".
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), nullptr);
}

TEST_F(AccessibilityTest, AriaModalClearsWhenAriaHiddenSetToTrue) {
  GetDocument().GetSettings()->SetAriaModalPrunesAXTree(true);

  SetBodyInnerHTML(R"HTML(
    <div id="dialog" role="dialog" aria-modal="true">
      <button id="modal_button">Modal Button</button>
    </div>
  )HTML");

  AXObjectCacheImpl* cache =
      To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_NE(cache, nullptr);

  Element* dialog = GetElementById("dialog");
  Element* modal_button = GetElementById("modal_button");
  ASSERT_NE(dialog, nullptr);
  ASSERT_NE(modal_button, nullptr);

  cache->HandleFocusedUIElementChanged(nullptr, modal_button);
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), dialog);

  // Set aria-hidden="true" on the dialog.
  dialog->setAttribute(html_names::kAriaHiddenAttr, AtomicString("true"));

  // Trigger update.
  cache->HandleFocusedUIElementChanged(modal_button, GetDocument().body());

  // Verify active_aria_modal_dialog_ is cleared when dialog is
  // aria-hidden="true".
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), nullptr);
}

TEST_F(AccessibilityTest, AriaModalRetainsActiveStateWhenFocusBecomesNull) {
  GetDocument().GetSettings()->SetAriaModalPrunesAXTree(true);

  SetBodyInnerHTML(R"HTML(
    <button id="bg_button">Background Button</button>
    <div id="dialog" role="dialog" aria-modal="true">
      <button id="modal_button">Modal Button</button>
    </div>
  )HTML");

  AXObjectCacheImpl* cache =
      To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_NE(cache, nullptr);

  Element* modal_button = GetElementById("modal_button");
  ASSERT_NE(modal_button, nullptr);

  // Focus node inside the modal dialog.
  cache->HandleFocusedUIElementChanged(nullptr, modal_button);
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), GetElementById("dialog"));

  // Move focus to nullptr (e.g. focus cleared / lost / window blurred).
  cache->HandleFocusedUIElementChanged(modal_button, nullptr);

  // Verify active_aria_modal_dialog_ remains set when focus is null.
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), GetElementById("dialog"));
}

TEST_F(AccessibilityTest,
       AriaModalRetainsActiveStateWhenFocusMovesToDialogContainer) {
  GetDocument().GetSettings()->SetAriaModalPrunesAXTree(true);

  SetBodyInnerHTML(R"HTML(
    <button id="bg_button">Background Button</button>
    <div id="dialog" role="dialog" aria-modal="true" tabindex="-1">
      <button id="modal_button">Modal Button</button>
    </div>
  )HTML");

  AXObjectCacheImpl* cache =
      To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_NE(cache, nullptr);

  Element* dialog = GetElementById("dialog");
  Element* modal_button = GetElementById("modal_button");
  ASSERT_NE(dialog, nullptr);
  ASSERT_NE(modal_button, nullptr);

  // 1. Initial focus directly on dialog container before any descendant focus
  // -> no pruning.
  cache->HandleFocusedUIElementChanged(nullptr, dialog);
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), nullptr);

  // 2. Focus descendant inside dialog -> pruning activated.
  cache->HandleFocusedUIElementChanged(dialog, modal_button);
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), dialog);

  // 3. Move focus back to dialog container itself -> pruning remains active.
  cache->HandleFocusedUIElementChanged(modal_button, dialog);
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), dialog);
}

// Regression test for crbug.com/591294372.
TEST_F(AccessibilityTest,
       AriaModalRemovedWhileFocusedInDirtyShadowHostDoesNotCrash) {
  GetDocument().GetSettings()->SetAriaModalPrunesAXTree(true);

  SetBodyInnerHTML(R"HTML(
    <div id="outer_dialog" role="dialog" aria-modal="true">
      <div id="host">
        <div id="dialog" role="dialog" aria-modal="true">
          <button id="modal_button">Modal Button</button>
        </div>
        <button id="outer_button">Outer Button</button>
      </div>
    </div>
  )HTML");

  Element* host = GetElementById("host");
  ShadowRoot& sr = host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  sr.SetInnerHTMLWithoutTrustedTypes("<slot></slot>");
  UpdateAllLifecyclePhasesForTest();

  AXObjectCacheImpl* cache =
      To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_NE(cache, nullptr);
  cache->UpdateAXForAllDocuments();

  Element* outer_dialog = GetElementById("outer_dialog");
  Element* dialog = GetElementById("dialog");
  Element* modal_button = GetElementById("modal_button");
  Element* outer_button = GetElementById("outer_button");

  // Move focus to outer_button without updating the AX tree, dirty #host's
  // shadow root, and remove #dialog while SlotAssignmentRecalcForbiddenScope
  // is active during DetachLayoutTree / RemovedFrom.
  cache->Remove(outer_button);
  GetDocument().SetFocusedElement(
      outer_button, FocusParams(SelectionBehaviorOnFocus::kNone,
                                mojom::blink::FocusType::kNone, nullptr));
  // Keep #dialog as active_aria_modal_dialog_ as if focus stayed on an
  // ancestor or deferred focus update hadn't cleared it yet.
  cache->HandleFocusedUIElementChanged(nullptr, modal_button);
  ASSERT_EQ(cache->GetActiveAriaModalDialog(), dialog);

  host->AppendChild(GetDocument().CreateRawElement(html_names::kSpanTag));
  ASSERT_TRUE(GetDocument().IsSlotAssignmentDirty());
  ASSERT_EQ(cache->Get(outer_button), nullptr);

  dialog->remove();
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), nullptr);

  UpdateAllLifecyclePhasesForTest();
  cache->UpdateAXForAllDocuments();
  EXPECT_EQ(cache->GetActiveAriaModalDialog(), outer_dialog);
}

TEST_F(AccessibilityTest, AriaModalMoveBeforeAncestorDoesNotCrash) {
  GetDocument().GetSettings()->SetAriaModalPrunesAXTree(true);

  SetBodyInnerHTML(R"HTML(
    <div class="row" id="row">
      <p>Parent of the dialog (this is what gets moved)</p>
      <div role="dialog" aria-modal="true" aria-labelledby="dlg-title" id="dlg">
        <h2 id="dlg-title">Dialog</h2>
        <button id="btn_a">A: moveBefore</button>
        <button id="btn_c">C: moveBefore, focus kept</button>
      </div>
    </div>
    <div id="log"></div>
  )HTML");

  // Insert hidden pantry right after <body>, matching
  // aria-modal-move-before-crash.html.
  Element* pantry = GetDocument().CreateRawElement(html_names::kDivTag);
  pantry->setAttribute(html_names::kHiddenAttr, g_empty_atom);
  GetDocument().documentElement()->appendChild(pantry);

  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.UpdateAXForAllDocuments();

  Element* row = GetElementById("row");
  Element* dlg = GetElementById("dlg");
  Element* btn_a = GetElementById("btn_a");
  Element* btn_c = GetElementById("btn_c");
  Element* log = GetElementById("log");
  ASSERT_NE(row, nullptr);
  ASSERT_NE(dlg, nullptr);
  ASSERT_NE(btn_a, nullptr);
  ASSERT_NE(btn_c, nullptr);
  ASSERT_NE(log, nullptr);

  // Case A: Focus button inside dialog, disable it so focus falls back to
  // <body> (keeping #dlg as the active aria-modal dialog), then moveBefore()
  // #row into the hidden pantry after <body>.
  btn_a->Focus();
  cache.HandleFocusedUIElementChanged(nullptr, btn_a);
  btn_a->setAttribute(html_names::kDisabledAttr, g_empty_atom);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  cache.HandleFocusedUIElementChanged(btn_a, GetDocument().body());
  cache.UpdateAXForAllDocuments();
  EXPECT_EQ(cache.GetActiveAriaModalDialog(), dlg);

  pantry->moveBefore(row, nullptr, ASSERT_NO_EXCEPTION);
  cache.UpdateAXForAllDocuments();

  // Move row back into body and re-enable button, matching
  // aria-modal-move-before-crash.html.
  GetDocument().body()->insertBefore(row, log, ASSERT_NO_EXCEPTION);
  btn_a->removeAttribute(html_names::kDisabledAttr);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  cache.UpdateAXForAllDocuments();

  // Case C: Focus kept inside the dialog during moveBefore().
  btn_c->Focus();
  cache.HandleFocusedUIElementChanged(GetDocument().body(), btn_c);
  cache.UpdateAXForAllDocuments();
  EXPECT_EQ(cache.GetActiveAriaModalDialog(), dlg);

  pantry->moveBefore(row, nullptr, ASSERT_NO_EXCEPTION);
  cache.UpdateAXForAllDocuments();
}

TEST_F(AccessibilityTest, AriaOwnsWithUnmappedOrDetachedChildDoesNotCrash) {
  // Test case based on ClusterFuzz issue 521081377 reproducer.
  SetBodyInnerHTML(R"HTML(
    <select></textarea><div aria-owns="z1 z2">
      <select><<drow id="z1"><applet>>
      <div id="z2"><
  )HTML");
  // Simply accessing AXObjectCache to process clean layout/aria-owns should not
  // crash.
  GetAXObjectCache().UpdateAXForAllDocuments();
}

TEST_F(AccessibilityTest, ZoomCausesLocationChangesWithoutTreeUpdates) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #target {
        font-size: 16px;
        width: 100px;
        height: 50px;
      }
    </style>
    <div id="target" role="region" aria-label="Target">Hello World</div>
  )HTML");

  auto& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);

  AXObject* target = GetAXObjectByElementId("target");
  ASSERT_NE(target, nullptr);
  AXID target_id = target->AXObjectID();

  // Initial commit and serialization to establish the clean baseline tree.
  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  std::vector<ui::AXTreeUpdate> initial_updates;
  std::vector<ui::AXEvent> initial_events;
  bool had_end_of_test_event = false;
  bool had_load_complete_messages = false;
  {
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(initial_updates, initial_events,
                                              had_end_of_test_event,
                                              had_load_complete_messages);
  }
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();
  ASSERT_FALSE(initial_updates.empty());
  ASSERT_FALSE(cache.IsDirty());
  ASSERT_FALSE(cache.HasObjectsPendingSerialization());
  EXPECT_FALSE(cache.HasPendingLocationChanges());

  // Trigger page zoom by changing `layout_zoom_factor_`.
  GetDocument().GetFrame()->SetLayoutZoomFactor(2.0f);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  // Check whether zoom marked the cache dirty or added location changes.
  EXPECT_TRUE(cache.HasPendingLocationChanges());
  EXPECT_TRUE(cache.HasPendingLocationChange(target_id));
  EXPECT_FALSE(cache.IsDirty());

  // Take location changes and verify target is present with updated bounds.
  ui::AXLocationAndScrollUpdates loc_updates =
      cache.TakeLocationChangsForSerialization();
  EXPECT_FALSE(loc_updates.location_changes.empty());
  bool found_target_in_loc_changes = false;
  for (const auto& change : loc_updates.location_changes) {
    if (change.id == target_id) {
      found_target_in_loc_changes = true;
      break;
    }
  }
  EXPECT_TRUE(found_target_in_loc_changes);

  // After taking location changes, pending location changes are cleared.
  EXPECT_FALSE(cache.HasPendingLocationChanges());
}

// AXObjectCacheImpl's ARIA role=radio/radiogroup group membership cache is
// only populated while the tree is serialized, and is cleared in Thaw().
// When the list of radios is later updated, the cache should be cleared and
// then recalculated.
TEST_F(AccessibilityTest, AriaRadioGroupCacheClearedOnThaw) {
  SetBodyInnerHTML(R"HTML(
      <div id="group" role="radiogroup">
        <div role="radio" id="r1"></div>
        <div role="radio" id="r2"></div>
      </div>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  AXObject* r1 = GetAXObjectByElementId("r1");
  ASSERT_NE(nullptr, r1);
  ASSERT_EQ(ax::mojom::Role::kRadioButton, r1->RoleValue());
  {
    ScopedFreezeAXCache freeze(cache);
    EXPECT_EQ(2u, To<AXNodeObject>(r1)->RadioButtonsInGroup().size());
  }

  Element* group = GetElementById("group");
  ASSERT_NE(nullptr, group);
  Element* r3 = GetDocument().CreateRawElement(html_names::kDivTag);
  r3->setAttribute(html_names::kRoleAttr, AtomicString("radio"));
  r3->setAttribute(html_names::kIdAttr, AtomicString("r3"));
  group->AppendChild(r3);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  r1 = GetAXObjectByElementId("r1");
  ASSERT_NE(nullptr, r1);
  {
    ScopedFreezeAXCache freeze(cache);
    EXPECT_EQ(3u, To<AXNodeObject>(r1)->RadioButtonsInGroup().size());
  }
}

namespace {

// Commits and serializes all pending updates. Returns the AXNodeData
// serialized for `target_id`, or nullopt if that object was not part of the
// serialized updates. If `serialize_root` is true, the root is queued for
// serialization, which guarantees a serializer exists afterwards so that later
// calls only serialize objects that were marked dirty.
std::optional<ui::AXNodeData> SerializeAndGetNodeData(
    AXObjectCacheImpl& cache,
    Document& document,
    AXID target_id,
    bool serialize_root = false) {
  cache.CommitAXUpdates(document, /*force=*/true);
  if (serialize_root) {
    cache.AddDirtyObjectToSerializationQueue(cache.Root());
  }
  std::vector<ui::AXTreeUpdate> updates;
  if (cache.HasObjectsPendingSerialization()) {
    std::vector<ui::AXEvent> events;
    bool had_end_of_test_event = false;
    bool had_load_complete_messages = false;
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(
        updates, events, had_end_of_test_event, had_load_complete_messages);
  }
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  std::optional<ui::AXNodeData> result;
  for (const ui::AXTreeUpdate& update : updates) {
    for (const ui::AXNodeData& node : update.nodes) {
      if (node.id == target_id) {
        result = node;
      }
    }
  }
  return result;
}

std::optional<size_t> SerializeAndGetRadioGroupSize(
    AXObjectCacheImpl& cache,
    Document& document,
    AXID radio_id,
    bool serialize_root = false) {
  std::optional<ui::AXNodeData> node =
      SerializeAndGetNodeData(cache, document, radio_id, serialize_root);
  if (!node) {
    return std::nullopt;
  }
  return node->GetIntListAttribute(ax::mojom::IntListAttribute::kRadioGroupIds)
      .size();
}

std::optional<std::string> SerializeAndGetName(AXObjectCacheImpl& cache,
                                               Document& document,
                                               AXID target_id,
                                               bool serialize_root = false) {
  std::optional<ui::AXNodeData> node =
      SerializeAndGetNodeData(cache, document, target_id, serialize_root);
  if (!node) {
    return std::nullopt;
  }
  return node->GetStringAttribute(ax::mojom::StringAttribute::kName);
}

}  // namespace

// When an ARIA radiogroup's membership changes, every radio in the group must
// be re-serialized, since each one's radioGroupIds lists all of its peers.
// Each test below serializes a baseline, changes the membership without
// touching r1, and checks that r1 is re-serialized with its new group size.
// The baseline result is not checked, since r1 may already have been
// serialized before the test gets a chance to.
TEST_F(AccessibilityTest, AriaRadioPeersSerializedOnInsertion) {
  SetBodyInnerHTML(R"HTML(
      <div id="group" role="radiogroup">
        <div role="radio" id="r1"></div>
        <div role="radio" id="r2"></div>
      </div>
  )HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);
  AXID r1_id = GetAXObjectByElementId("r1")->AXObjectID();
  SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id,
                                /*serialize_root=*/true);

  Element* r3 = GetDocument().CreateRawElement(html_names::kDivTag);
  r3->setAttribute(html_names::kRoleAttr, AtomicString("radio"));
  GetElementById("group")->AppendChild(r3);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(3u, SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id));
}

TEST_F(AccessibilityTest, AriaRadioPeersSerializedOnRemoval) {
  SetBodyInnerHTML(R"HTML(
      <div id="group" role="radiogroup">
        <div role="radio" id="r1"></div>
        <div id="wrapper">
          <div role="radio" id="r2"></div>
        </div>
        <div role="radio" id="r3"></div>
      </div>
  )HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);
  AXID r1_id = GetAXObjectByElementId("r1")->AXObjectID();
  SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id,
                                /*serialize_root=*/true);

  GetElementById("r3")->remove();
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2u, SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id));

  // Removing an ancestor of a radio, rather than the radio itself.
  GetElementById("wrapper")->remove();
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id));
}

TEST_F(AccessibilityTest, AriaRadioPeersSerializedWhenRadioBecomesIgnored) {
  SetBodyInnerHTML(R"HTML(
      <div id="group" role="radiogroup">
        <div role="radio" id="r1"></div>
        <div role="radio" id="r2"></div>
      </div>
  )HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);
  AXID r1_id = GetAXObjectByElementId("r1")->AXObjectID();
  SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id,
                                /*serialize_root=*/true);

  GetElementById("r2")->setAttribute(html_names::kAriaHiddenAttr,
                                     AtomicString("true"));
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(1u, SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id));
}

TEST_F(AccessibilityTest, AriaRadioPeersSerializedOnAriaOwns) {
  SetBodyInnerHTML(R"HTML(
      <div id="group" role="radiogroup">
        <div role="radio" id="r1"></div>
      </div>
      <div role="radio" id="r2"></div>
  )HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);
  AXID r1_id = GetAXObjectByElementId("r1")->AXObjectID();
  SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id,
                                /*serialize_root=*/true);

  GetElementById("group")->setAttribute(html_names::kAriaOwnsAttr,
                                        AtomicString("r2"));
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(2u, SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id));
}

TEST_F(AccessibilityTest,
       AriaRadioPeersSerializedOnNestedRadiogroupRoleChange) {
  SetBodyInnerHTML(R"HTML(
      <div id="outer" role="radiogroup">
        <div role="radio" id="r1"></div>
        <div id="wrapper">
          <div role="radio" id="r2"></div>
        </div>
      </div>
  )HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);
  AXID r1_id = GetAXObjectByElementId("r1")->AXObjectID();
  SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id,
                                /*serialize_root=*/true);

  // r2 moves into its own nested group, leaving r1 alone in the outer group.
  GetElementById("wrapper")->setAttribute(html_names::kRoleAttr,
                                          AtomicString("radiogroup"));
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(1u, SerializeAndGetRadioGroupSize(cache, GetDocument(), r1_id));
}

TEST_F(AccessibilityTest,
       AriaLabelledBySerializedWhenTargetTextEmptiedAndRestored) {
  SetBodyInnerHTML(R"HTML(
      <div id="label" aria-hidden="true">Access point name</div>
      <div id="subLabel" aria-hidden="true">ATT Broadband</div>
      <button id="icon" aria-labelledby="label subLabel"></button>
  )HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);
  AXObject* ax_icon = GetAXObjectByElementId("icon");
  ASSERT_NE(nullptr, ax_icon);
  AXID icon_id = ax_icon->AXObjectID();
  ASSERT_EQ(std::optional<std::string>("Access point name ATT Broadband"),
            SerializeAndGetName(cache, GetDocument(), icon_id,
                                /*serialize_root=*/true));

  Element* sub_label = GetElementById("subLabel");
  ASSERT_NE(nullptr, sub_label);
  ASSERT_NE(nullptr, sub_label->firstChild());
  To<Text>(sub_label->firstChild())->setData("");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(std::optional<std::string>("Access point name"),
            SerializeAndGetName(cache, GetDocument(), icon_id));

  To<Text>(sub_label->firstChild())->setData("Verizon");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(std::optional<std::string>("Access point name Verizon"),
            SerializeAndGetName(cache, GetDocument(), icon_id));
}

TEST_F(AccessibilityTest, LabelForTargetSerializedWhenLabelTextEmptied) {
  SetBodyInnerHTML(R"HTML(
      <label id="label" for="input">Username</label>
      <input id="input">
  )HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);
  AXObject* ax_input = GetAXObjectByElementId("input");
  ASSERT_NE(nullptr, ax_input);
  AXID input_id = ax_input->AXObjectID();
  ASSERT_EQ(std::optional<std::string>("Username"),
            SerializeAndGetName(cache, GetDocument(), input_id,
                                /*serialize_root=*/true));

  Element* label = GetElementById("label");
  ASSERT_NE(nullptr, label);
  label->setTextContent("");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(std::optional<std::string>(""),
            SerializeAndGetName(cache, GetDocument(), input_id));
}

TEST_F(AccessibilityTest,
       SelectionSerializedBeforeNextActionWhileDocumentLoading) {
  SetBodyInnerHTML(R"HTML(<p id="p">Hello</p>)HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);

  AXObject* paragraph = GetAXObjectByElementId("p");
  ASSERT_NE(nullptr, paragraph);
  AXObject* text = paragraph->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, text->RoleValue());

  // Establish a clean baseline tree.
  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  // Simulate a document whose subresources or subframes are still loading.
  GetDocument().SetReadyState(Document::kLoading);
  ASSERT_FALSE(GetDocument().IsLoadCompleted());

  // Non-action updates (even with serialize_immediately_ set) should not
  // schedule a visual update while loading.
  cache.serialize_immediately_ = true;
  cache.serialize_immediately_for_action_ = false;
  GetChromeClient().UnsetAnimationScheduled();
  cache.ScheduleAXUpdate();
  EXPECT_FALSE(GetChromeClient().AnimationScheduled());
  cache.serialize_immediately_ = false;

  // Simulate PerformAction(kSetSelection) when a pre-action dirty object
  // causes UpdateAXForAllDocuments() to send an in-flight serialization
  // before the selection action runs.
  cache.MarkAXObjectDirty(paragraph);
  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();
  cache.OnSerializationStartSend();
  ASSERT_TRUE(cache.IsSerializationInFlight());

  cache.ScheduleImmediateSerialization();
  EXPECT_FALSE(cache.serialize_immediately_);
  EXPECT_TRUE(cache.serialize_immediately_after_current_serialization_);

  WebAXObject web_text(text);
  EXPECT_TRUE(
      web_text.SetSelection(web_text, 0, ax::mojom::blink::OffsetType::kText,
                            web_text, 1, ax::mojom::blink::OffsetType::kText));
  EXPECT_TRUE(cache.serialize_immediately_for_action_);

  // When the visual frame for painting the selection runs while the
  // pre-action serialization is still in flight, CommitAXUpdates defers.
  EXPECT_FALSE(cache.CommitAXUpdates(GetDocument(), /*force=*/false));

  // When the in-flight serialization ACK arrives while the document is still
  // loading, OnSerializationReceived() must schedule a visual update so the
  // new selection is serialized without waiting for the next action.
  GetChromeClient().UnsetAnimationScheduled();
  cache.OnSerializationReceived();
  EXPECT_FALSE(cache.IsSerializationInFlight());
  EXPECT_TRUE(cache.serialize_immediately_);
  EXPECT_TRUE(cache.serialize_immediately_for_action_);
  EXPECT_TRUE(GetChromeClient().AnimationScheduled());

  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/false));
  EXPECT_FALSE(cache.serialize_immediately_for_action_);
  std::vector<ui::AXTreeUpdate> updates;
  std::vector<ui::AXEvent> events;
  bool had_end_of_test_event = false;
  bool had_load_complete_messages = false;
  {
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(
        updates, events, had_end_of_test_event, had_load_complete_messages);
  }
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  ASSERT_FALSE(updates.empty());
  EXPECT_TRUE(updates.back().has_tree_data);
  EXPECT_EQ(text->AXObjectID(), updates.back().tree_data.sel_anchor_object_id);
  EXPECT_EQ(0, updates.back().tree_data.sel_anchor_offset);
  EXPECT_EQ(text->AXObjectID(), updates.back().tree_data.sel_focus_object_id);
  EXPECT_EQ(1, updates.back().tree_data.sel_focus_offset);
}

TEST_F(
    AccessibilityTest,
    CommitAXUpdatesPreservesSerializeImmediatelyAcrossParserPauseAndInFlight) {
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);

  DocumentParser* parser = GetDocument().ImplicitOpen(kForceSynchronousParsing);
  ASSERT_NE(nullptr, parser);
  parser->Append("<p id=\"p\">Hallo</p>");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(cache.IsParsingMainDocument());

  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  // While the main document is parsing and tree update pauses remain,
  // non-forced commits are deferred without clearing serialize_immediately_.
  cache.allowed_tree_update_pauses_remaining_ = 1;
  cache.ScheduleImmediateSerialization();
  ASSERT_TRUE(cache.serialize_immediately_);
  EXPECT_FALSE(cache.CommitAXUpdates(GetDocument(), /*force=*/false));
  EXPECT_TRUE(cache.serialize_immediately_);

  cache.allowed_tree_update_pauses_remaining_ = 0;
  EXPECT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/false));
  EXPECT_FALSE(cache.serialize_immediately_);
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();
  parser->Finish();

  // If CommitAXUpdates consumes serialize_immediately_ while a serialization
  // is already in flight, it must preserve the immediate follow-up flag for
  // OnSerializationReceived().
  cache.serialize_immediately_ = true;
  cache.serialize_immediately_for_action_ = true;
  cache.serialize_immediately_after_current_serialization_ = false;
  cache.OnSerializationStartSend();
  EXPECT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/false));
  EXPECT_FALSE(cache.serialize_immediately_);
  EXPECT_TRUE(cache.serialize_immediately_for_action_);
  EXPECT_TRUE(cache.serialize_immediately_after_current_serialization_);
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  GetDocument().SetReadyState(Document::kLoading);
  GetChromeClient().UnsetAnimationScheduled();
  cache.OnSerializationReceived();
  EXPECT_TRUE(cache.serialize_immediately_);
  EXPECT_TRUE(cache.serialize_immediately_for_action_);
  EXPECT_TRUE(GetChromeClient().AnimationScheduled());
}

TEST_F(AccessibilityTest, WebAXObjectClearSelectionAnnotatesAction) {
  SetBodyInnerHTML(R"HTML(<p id="p">Hello</p>)HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);

  AXObject* paragraph = GetAXObjectByElementId("p");
  ASSERT_NE(nullptr, paragraph);
  AXObject* text = paragraph->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, text);

  WebAXObject web_text(text);
  ASSERT_TRUE(
      web_text.SetSelection(web_text, 0, ax::mojom::blink::OffsetType::kText,
                            web_text, 2, ax::mojom::blink::OffsetType::kText));

  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  {
    std::vector<ui::AXTreeUpdate> initial_updates;
    std::vector<ui::AXEvent> initial_events;
    bool had_end_of_test_event = false;
    bool had_load_complete_messages = false;
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(initial_updates, initial_events,
                                              had_end_of_test_event,
                                              had_load_complete_messages);
  }
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  WebAXObject web_root(cache.Root());
  EXPECT_TRUE(web_root.SetSelection(
      web_root, ax::mojom::kNoSelectionOffset, std::nullopt, web_root,
      ax::mojom::kNoSelectionOffset, std::nullopt));

  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  std::vector<ui::AXTreeUpdate> updates;
  std::vector<ui::AXEvent> events;
  bool had_end_of_test_event = false;
  bool had_load_complete_messages = false;
  {
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(
        updates, events, had_end_of_test_event, had_load_complete_messages);
  }
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  bool found_selection_event = false;
  for (const ui::AXEvent& event : events) {
    if (event.event_type ==
        ax::mojom::blink::Event::kDocumentSelectionChanged) {
      found_selection_event = true;
      EXPECT_EQ(ax::mojom::blink::EventFrom::kAction, event.event_from);
      EXPECT_EQ(ax::mojom::blink::Action::kSetSelection,
                event.event_from_action);
    }
  }
  EXPECT_TRUE(found_selection_event);
}

TEST_F(AccessibilityTest, PopoverInvokerUpdatedWhenTargetConnectedOrModified) {
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);

  DocumentParser* parser = GetDocument().ImplicitOpen(kForceSynchronousParsing);
  ASSERT_NE(nullptr, parser);
  parser->Append(
      R"HTML(<button id="btn" popovertarget="pop">Toggle</button>)HTML");
  UpdateAllLifecyclePhasesForTest();

  AXObject* button = GetAXObjectByElementId("btn");
  ASSERT_NE(nullptr, button);
  EXPECT_EQ(kExpandedUndefined, button->IsExpanded());

  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  {
    std::vector<ui::AXTreeUpdate> initial_updates;
    std::vector<ui::AXEvent> initial_events;
    bool had_end_of_test_event = false;
    bool had_load_complete_messages = false;
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(initial_updates, initial_events,
                                              had_end_of_test_event,
                                              had_load_complete_messages);
  }
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  // Now parse the closed (display:none) target popover after the invoker was
  // already serialized.
  parser->Append(
      R"HTML(<div id="pop" popover="invalid_value">Popover</div>)HTML");
  parser->Finish();
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  EXPECT_EQ(kExpandedCollapsed, button->IsExpanded());

  std::vector<ui::AXTreeUpdate> updates;
  std::vector<ui::AXEvent> events;
  bool had_end_of_test_event = false;
  bool had_load_complete_messages = false;
  {
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(
        updates, events, had_end_of_test_event, had_load_complete_messages);
  }
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  bool found_collapsed_button = false;
  for (const ui::AXTreeUpdate& update : updates) {
    for (const ui::AXNodeData& node : update.nodes) {
      if (node.id == button->AXObjectID()) {
        found_collapsed_button =
            node.HasState(ax::mojom::blink::State::kCollapsed);
      }
    }
  }
  EXPECT_TRUE(found_collapsed_button);

  // Removing the popover attribute on the connected target should also dirty
  // the invoker and clear its expanded/collapsed state.
  Element* pop = GetElementById("pop");
  ASSERT_NE(nullptr, pop);
  pop->removeAttribute(html_names::kPopoverAttr);
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  EXPECT_EQ(kExpandedUndefined, button->IsExpanded());

  updates.clear();
  events.clear();
  {
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(
        updates, events, had_end_of_test_event, had_load_complete_messages);
  }
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  bool found_uncollapsed_button = false;
  for (const ui::AXTreeUpdate& update : updates) {
    for (const ui::AXNodeData& node : update.nodes) {
      if (node.id == button->AXObjectID()) {
        found_uncollapsed_button =
            !node.HasState(ax::mojom::blink::State::kCollapsed) &&
            !node.HasState(ax::mojom::blink::State::kExpanded);
      }
    }
  }
  EXPECT_TRUE(found_uncollapsed_button);

  // Re-adding the popover attribute should mark the invoker dirty and restore
  // its collapsed state.
  pop->setAttribute(html_names::kPopoverAttr, keywords::kAuto);
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  EXPECT_EQ(kExpandedCollapsed, button->IsExpanded());

  updates.clear();
  events.clear();
  {
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(
        updates, events, had_end_of_test_event, had_load_complete_messages);
  }
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  found_collapsed_button = false;
  for (const ui::AXTreeUpdate& update : updates) {
    for (const ui::AXNodeData& node : update.nodes) {
      if (node.id == button->AXObjectID()) {
        found_collapsed_button =
            node.HasState(ax::mojom::blink::State::kCollapsed);
      }
    }
  }
  EXPECT_TRUE(found_collapsed_button);

  // Removing the closed popover element from the DOM should also mark the
  // invoker dirty and clear its expanded/collapsed state.
  pop->remove();
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(cache.CommitAXUpdates(GetDocument(), /*force=*/true));
  EXPECT_EQ(kExpandedUndefined, button->IsExpanded());

  updates.clear();
  events.clear();
  {
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(
        updates, events, had_end_of_test_event, had_load_complete_messages);
  }
  cache.ClearObjectsPendingSerializationForTesting();
  cache.ResetLifecycleForTesting();

  found_uncollapsed_button = false;
  for (const ui::AXTreeUpdate& update : updates) {
    for (const ui::AXNodeData& node : update.nodes) {
      if (node.id == button->AXObjectID()) {
        found_uncollapsed_button =
            !node.HasState(ax::mojom::blink::State::kCollapsed) &&
            !node.HasState(ax::mojom::blink::State::kExpanded);
      }
    }
  }
  EXPECT_TRUE(found_uncollapsed_button);
}

TEST_F(AccessibilityTest, RemoveSubtreeWithNestedAriaOwnsParentRestoration) {
  SetBodyInnerHTML(R"HTML(
    <div id="c0" aria-owns="target1 target2"></div>
    <div id="subtree_root" aria-owns="c0 c2"></div>
    <div id="c2">
      <div id="target1">Item 1</div>
      <div id="target2">Item 2</div>
    </div>
    <div id="outer_owner" aria-live="polite"></div>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  UpdateAllLifecyclePhasesForTest();
  cache.UpdateAXForAllDocuments();

  AXObject* subtree_root = GetAXObjectByElementId("subtree_root");
  AXObject* c0 = GetAXObjectByElementId("c0");
  AXObject* c2 = GetAXObjectByElementId("c2");
  AXObject* target1 = GetAXObjectByElementId("target1");
  AXObject* target2 = GetAXObjectByElementId("target2");
  ASSERT_NE(nullptr, subtree_root);
  ASSERT_NE(nullptr, c0);
  ASSERT_NE(nullptr, c2);
  ASSERT_NE(nullptr, target1);
  ASSERT_NE(nullptr, target2);
  ASSERT_EQ(2u, subtree_root->CachedChildrenIncludingIgnored().size());
  ASSERT_EQ(c0, target1->ParentObjectIfPresent());
  ASSERT_EQ(c0, target2->ParentObjectIfPresent());

  c0->ClearChildren();
  target1->SetParent(c0);
  target2->SetParent(c0);
  GetElementById("outer_owner")
      ->setAttribute(html_names::kAriaOwnsAttr,
                     AtomicString("target1 subtree_root"));

  UpdateAllLifecyclePhasesForTest();
  cache.UpdateAXForAllDocuments();

  EXPECT_NE(nullptr, GetAXObjectByElementId("subtree_root"));
  EXPECT_NE(nullptr, GetAXObjectByElementId("c2"));
  EXPECT_NE(nullptr, GetAXObjectByElementId("target1"));
  EXPECT_NE(nullptr, GetAXObjectByElementId("target2"));
}

TEST_F(AccessibilityTest, SnapshotWithNestedAriaOwnsRestoringParent) {
  SetBodyInnerHTML(R"HTML(
    <div id="outer" role="group" aria-disabled="true"
         aria-owns="owner1 leaf parent_of_leaf"></div>
    <div id="owner1" role="group" aria-live="polite" aria-owns="target"></div>
    <div id="target" role="group" aria-owns="child1 child2"></div>
    <div id="child1" role="group" aria-owns="leaf"></div>
    <div id="child2" role="group">2</div>
    <div id="parent_of_leaf" role="group">
      <div id="leaf" role="group">Leaf</div>
    </div>
  )HTML");

  Member<AXObjectCache> snapshot_cache = AXObjectCache::CreateSnapshotter(
      GetDocument(), ui::AXMode(ui::AXMode::kPDFPrinting));
  ui::AXTreeUpdate response;
  ui::AXSerializationErrorFlagSet out_error;
  snapshot_cache->SerializeEntireTreeAndDispose(
      /*max_nodes=*/1000, base::TimeDelta::FiniteMax(), &response, &out_error);

  EXPECT_FALSE(response.nodes.empty());
  EXPECT_TRUE(out_error.empty());
}

TEST_F(AccessibilityTest,
       UntrackedNodeRemovalAndTextChangeDoNotAllocateDOMNodeId) {
  SetBodyInnerHTML(R"HTML(<div id="tracked">Tracked</div>)HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();

  Element* tracked = GetElementById("tracked");
  ASSERT_NE(nullptr, tracked);
  ASSERT_NE(nullptr, cache.Get(tracked));
  EXPECT_NE(kInvalidDOMNodeId, DOMNodeIds::ExistingIdForNode(tracked));

  // Appending a text node, mutating its text, and removing it before an
  // AXObject is created for it should not allocate a `DOMNodeId`.
  Text* untracked_text = GetDocument().createTextNode("Hello");
  GetDocument().body()->AppendChild(untracked_text);
  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);
  ASSERT_NE(nullptr, untracked_text->GetLayoutObject());
  ASSERT_EQ(nullptr, cache.Get(untracked_text));
  EXPECT_EQ(kInvalidDOMNodeId, DOMNodeIds::ExistingIdForNode(untracked_text));

  cache.TextChanged(untracked_text->GetLayoutObject());
  EXPECT_EQ(kInvalidDOMNodeId, DOMNodeIds::ExistingIdForNode(untracked_text));

  untracked_text->remove();
  EXPECT_EQ(kInvalidDOMNodeId, DOMNodeIds::ExistingIdForNode(untracked_text));

  // Updating text-related attributes or removing an untracked element should
  // also avoid allocating a `DOMNodeId`.
  Element* untracked_element =
      GetDocument().CreateRawElement(html_names::kDivTag);
  EXPECT_EQ(kInvalidDOMNodeId,
            DOMNodeIds::ExistingIdForNode(untracked_element));

  cache.HandleAttributeChanged(html_names::kAriaLabelAttr, untracked_element);
  EXPECT_EQ(kInvalidDOMNodeId,
            DOMNodeIds::ExistingIdForNode(untracked_element));

  cache.Remove(untracked_element);
  EXPECT_EQ(kInvalidDOMNodeId,
            DOMNodeIds::ExistingIdForNode(untracked_element));

  // Removing the tracked element must still clean up its cached `AXObject`.
  tracked->remove();
  EXPECT_EQ(nullptr, cache.Get(tracked));
}

TEST_F(AccessibilityTest, DetachLayoutSubtreeRemovesCachedAXObjects) {
  SetBodyInnerHTML(R"HTML(
    <div id="container">
      <button id="visible_btn">Visible</button>
      <div id="hidden_branch" style="display: none">
        <span id="hidden_label">Hidden Label</span>
      </div>
      <input type="radio" name="grp" id="r1">
    </div>
    <button id="labelled_btn" aria-labelledby="hidden_label">Target</button>
    <input type="radio" name="grp" id="r2">
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  Element* container = GetElementById("container");
  Element* visible_btn = GetElementById("visible_btn");
  Element* hidden_branch = GetElementById("hidden_branch");
  Element* hidden_label = GetElementById("hidden_label");
  Element* r1 = GetElementById("r1");
  ASSERT_NE(nullptr, container);
  ASSERT_NE(nullptr, visible_btn);
  ASSERT_NE(nullptr, hidden_branch);
  ASSERT_NE(nullptr, hidden_label);
  ASSERT_NE(nullptr, r1);

  ASSERT_NE(nullptr, GetAXObjectByElementId("container"));
  ASSERT_NE(nullptr, GetAXObjectByElementId("visible_btn"));
  ASSERT_NE(nullptr, GetAXObjectByElementId("hidden_label"));
  ASSERT_NE(nullptr, GetAXObjectByElementId("r1"));
  ASSERT_NE(nullptr, GetAXObjectByElementId("labelled_btn"));

  // Detaching the layout subtree of `container` via `display: none` detaches
  // light-DOM children in post-order (`dom_children_already_removed = true` for
  // `container` itself, while `hidden_branch` has no ComputedStyle so it falls
  // back to `dom_children_already_removed = false` to clean up `hidden_label`).
  container->setAttribute(html_names::kStyleAttr,
                          AtomicString("display: none"));
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  EXPECT_EQ(nullptr, cache.Get(container));
  EXPECT_EQ(nullptr, cache.Get(visible_btn));
  EXPECT_EQ(nullptr, cache.Get(hidden_branch));
  EXPECT_EQ(nullptr, cache.Get(hidden_label));
  EXPECT_EQ(nullptr, cache.Get(r1));

  // Subsequent AX tree finalization recreates any still-needed objects (such
  // as `hidden_label` referenced by `aria-labelledby`) cleanly.
  cache.UpdateAXForAllDocuments();
  AXObject* labelled_btn = GetAXObjectByElementId("labelled_btn");
  ASSERT_NE(nullptr, labelled_btn);
  EXPECT_EQ("Hidden Label", labelled_btn->ComputedName());
}

// Regression test for crbug.com/589615175: hiding a focused descendant with
// `display: none` while setting `aria-hidden="true"` on an ancestor must fall
// back `FocusedObject()` to the document root (not the `<ol>` wrapper) and must
// not spuriously discard `aria-hidden` before Blink's async focus fixup runs.
TEST_F(AccessibilityTest,
       FocusedObjectFallsBackToRootWhenDisplayNoneAndAriaHidden) {
  SetBodyInnerHTML(R"HTML(
    <div id="wrapper">
      <ol id="list">
        <li id="item"><button id="btn">Suggestion</button></li>
      </ol>
    </div>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  Element* wrapper = GetElementById("wrapper");
  Element* item = GetElementById("item");
  Element* btn = GetElementById("btn");
  ASSERT_NE(nullptr, wrapper);
  ASSERT_NE(nullptr, item);
  ASSERT_NE(nullptr, btn);

  btn->Focus();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(btn, GetDocument().FocusedElement());
  ASSERT_EQ(GetAXObjectByElementId("btn"), cache.FocusedObject());

  item->setAttribute(html_names::kStyleAttr, AtomicString("display: none"));
  wrapper->setAttribute(html_names::kAriaHiddenAttr, AtomicString("true"));
  UpdateAllLifecyclePhasesForTest();

  // DOM focus is still on `btn` until `ClearFocusedElementTimerFired()` runs.
  ASSERT_EQ(btn, GetDocument().FocusedElement());
  EXPECT_EQ(GetAXRootObject(), cache.FocusedObject());

  AXObject* wrapper_ax = cache.Get(wrapper);
  ASSERT_NE(nullptr, wrapper_ax);
  EXPECT_FALSE(cache.HasBadAriaHidden(*wrapper_ax));
  EXPECT_TRUE(wrapper_ax->IsAriaHidden());
}

TEST_F(AccessibilityTest,
       FocusedObjectFallsBackToRootWhenDisplayNoneWithoutAriaHidden) {
  SetBodyInnerHTML(R"HTML(
    <ol id="list">
      <li id="item"><button id="btn">Suggestion</button></li>
    </ol>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  Element* item = GetElementById("item");
  Element* btn = GetElementById("btn");
  ASSERT_NE(nullptr, item);
  ASSERT_NE(nullptr, btn);

  btn->Focus();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(btn, GetDocument().FocusedElement());

  item->setAttribute(html_names::kStyleAttr, AtomicString("display: none"));
  UpdateAllLifecyclePhasesForTest();

  ASSERT_EQ(btn, GetDocument().FocusedElement());
  EXPECT_EQ(GetAXRootObject(), cache.FocusedObject());
}

TEST_F(AccessibilityTest, FocusedObjectFallsBackToRootWhenVisibilityHidden) {
  SetBodyInnerHTML(R"HTML(
    <ol id="list">
      <li id="item"><button id="btn">Suggestion</button></li>
    </ol>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  Element* item = GetElementById("item");
  Element* btn = GetElementById("btn");
  ASSERT_NE(nullptr, item);
  ASSERT_NE(nullptr, btn);

  btn->Focus();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(btn, GetDocument().FocusedElement());

  item->setAttribute(html_names::kStyleAttr,
                     AtomicString("visibility: hidden"));
  UpdateAllLifecyclePhasesForTest();

  ASSERT_EQ(btn, GetDocument().FocusedElement());
  EXPECT_EQ(GetAXRootObject(), cache.FocusedObject());
}

TEST_F(AccessibilityTest, VisibleFocusedElementStillDiscardsBadAriaHidden) {
  SetBodyInnerHTML(R"HTML(
    <div id="wrapper">
      <button id="btn">Visible</button>
    </div>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  Element* wrapper = GetElementById("wrapper");
  Element* btn = GetElementById("btn");
  ASSERT_NE(nullptr, wrapper);
  ASSERT_NE(nullptr, btn);

  btn->Focus();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(btn, GetDocument().FocusedElement());

  wrapper->setAttribute(html_names::kAriaHiddenAttr, AtomicString("true"));
  UpdateAllLifecyclePhasesForTest();

  AXObject* wrapper_ax = GetAXObjectByElementId("wrapper");
  ASSERT_NE(nullptr, wrapper_ax);
  EXPECT_TRUE(cache.HasBadAriaHidden(*wrapper_ax));
  EXPECT_FALSE(wrapper_ax->IsAriaHidden());
  EXPECT_EQ(GetAXObjectByElementId("btn"), cache.FocusedObject());
}

TEST_F(AccessibilityTest, DisabledFocusedButtonRetainsFocusedObject) {
  SetBodyInnerHTML(R"HTML(
    <button id="btn">Submit</button>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  Element* btn = GetElementById("btn");
  ASSERT_NE(nullptr, btn);

  btn->Focus();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(btn, GetDocument().FocusedElement());

  btn->setAttribute(html_names::kDisabledAttr, g_empty_atom);
  UpdateAllLifecyclePhasesForTest();

  ASSERT_EQ(btn, GetDocument().FocusedElement());
  AXObject* btn_ax = GetAXObjectByElementId("btn");
  ASSERT_NE(nullptr, btn_ax);
  EXPECT_TRUE(btn_ax->IsIncludedInTree());
  EXPECT_EQ(btn_ax, cache.FocusedObject());
}

// Hiding a focused element that stays included in the tree while ignored (such
// as `<video>`) must fall back `FocusedObject()` to the document root instead
// of returning the ignored node, and must not discard `aria-hidden` on an
// ancestor before Blink's async focus fixup runs.
TEST_F(AccessibilityTest,
       FocusedObjectFallsBackToRootWhenIgnoredIncludedVideoIsHidden) {
  SetBodyInnerHTML(R"HTML(
    <div id="wrapper">
      <div id="player">
        <video id="vid" tabindex="0"></video>
      </div>
    </div>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  Element* wrapper = GetElementById("wrapper");
  Element* player = GetElementById("player");
  Element* vid = GetElementById("vid");
  ASSERT_NE(nullptr, wrapper);
  ASSERT_NE(nullptr, player);
  ASSERT_NE(nullptr, vid);

  vid->Focus();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(vid, GetDocument().FocusedElement());
  ASSERT_EQ(GetAXObjectByElementId("vid"), cache.FocusedObject());

  player->setAttribute(html_names::kStyleAttr,
                       AtomicString("visibility: hidden"));
  wrapper->setAttribute(html_names::kAriaHiddenAttr, AtomicString("true"));
  UpdateAllLifecyclePhasesForTest();

  // DOM focus is still on `vid` until `ClearFocusedElementTimerFired()` runs.
  ASSERT_EQ(vid, GetDocument().FocusedElement());
  AXObject* vid_ax = cache.Get(vid);
  ASSERT_NE(nullptr, vid_ax);
  EXPECT_TRUE(vid_ax->IsIgnored());
  EXPECT_TRUE(vid_ax->IsIncludedInTree());
  EXPECT_EQ(GetAXRootObject(), cache.FocusedObject());

  AXObject* wrapper_ax = cache.Get(wrapper);
  ASSERT_NE(nullptr, wrapper_ax);
  EXPECT_FALSE(cache.HasBadAriaHidden(*wrapper_ax));
  EXPECT_TRUE(wrapper_ax->IsAriaHidden());
}

namespace {

std::tuple<WebAXObject, int, WebAXObject, int> ReadWebAXSelection(
    const WebAXObject& web_root) {
  bool is_backward = false;
  WebAXObject anchor;
  int anchor_offset = -1;
  ax::mojom::blink::TextAffinity anchor_affinity;
  WebAXObject focus;
  int focus_offset = -1;
  ax::mojom::blink::TextAffinity focus_affinity;
  web_root.Selection(is_backward, anchor, anchor_offset, anchor_affinity, focus,
                     focus_offset, focus_affinity);
  return std::make_tuple(anchor, anchor_offset, focus, focus_offset);
}

}  // namespace

TEST_F(AccessibilityTest, WebAXObjectSetSelectionOnLineBreak) {
  // Start without `kInlineTextBoxes` (matching Android's on-demand inline text
  // box loading) so `<br>` initially has 0 children.
  ax_context_->SetAXMode(ui::kAXModeBasic);
  SetBodyInnerHTML(R"HTML(
    <p id="p">Line 1<br id="br">Line 2</p>
  )HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  UpdateAllLifecyclePhasesForTest();

  AXObject* p = GetAXObjectByElementId("p");
  AXObject* br = GetAXObjectByElementId("br");
  ASSERT_NE(nullptr, p);
  ASSERT_NE(nullptr, br);

  AXObject* line_1_text = p->FirstChildIncludingIgnored();
  AXObject* line_2_text = p->LastChildIncludingIgnored();
  ASSERT_NE(nullptr, line_1_text);
  ASSERT_NE(nullptr, line_2_text);

  WebAXObject web_root(cache.Root());
  WebAXObject web_line_1(line_1_text);
  WebAXObject web_br(br);
  ASSERT_EQ(0u, web_br.ChildCount());

  // Without `offset_type` (`std::nullopt`, when the feature flag is disabled),
  // offset 1 on `<br>` before inline text boxes are loaded keeps legacy
  // behavior (`CreateLastPositionInObject` -> `(br, 0)`, snapping before `<br>`
  // instead of advancing to "Line 2").
  {
#if BUILDFLAG(IS_ANDROID)
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(
        ::features::kAccessibilitySelectionOffsetTypes);
#endif  // BUILDFLAG(IS_ANDROID)
    ASSERT_TRUE(web_root.SetSelection(web_line_1, 0, std::nullopt, web_br, 1,
                                      std::nullopt));
    auto [legacy_anchor, legacy_anchor_off, legacy_focus, legacy_focus_off] =
        ReadWebAXSelection(web_root);
    EXPECT_EQ(WebAXObject(line_1_text), legacy_anchor);
    EXPECT_EQ(0, legacy_anchor_off);
    EXPECT_EQ(web_br, legacy_focus);
    EXPECT_EQ(0, legacy_focus_off);
  }

#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList enabled_feature_list{
      ::features::kAccessibilitySelectionOffsetTypes};
#endif  // BUILDFLAG(IS_ANDROID)

  // Offset 0 on `<br>` places the focus before `<br>` (child index 1 in `<p>`),
  // while offset 1 places the focus after `<br>` (at the start of "Line 2")
  // rather than snapping back before `<br>`.
  ASSERT_TRUE(web_root.SetSelection(web_line_1, 0,
                                    ax::mojom::blink::OffsetType::kText, web_br,
                                    0, ax::mojom::blink::OffsetType::kText));
  auto [anchor_before_br, anchor_off_before_br, focus_before_br,
        focus_off_before_br] = ReadWebAXSelection(web_root);
  EXPECT_EQ(WebAXObject(line_1_text), anchor_before_br);
  EXPECT_EQ(0, anchor_off_before_br);
  EXPECT_EQ(WebAXObject(p), focus_before_br);
  EXPECT_EQ(1, focus_off_before_br);

  ASSERT_TRUE(web_root.SetSelection(web_line_1, 0,
                                    ax::mojom::blink::OffsetType::kText, web_br,
                                    1, ax::mojom::blink::OffsetType::kText));
  auto [anchor_after_br, anchor_off_after_br, focus_after_br,
        focus_off_after_br] = ReadWebAXSelection(web_root);
  EXPECT_EQ(WebAXObject(line_1_text), anchor_after_br);
  EXPECT_EQ(0, anchor_off_after_br);
  EXPECT_EQ(WebAXObject(line_2_text), focus_after_br);
  EXPECT_EQ(0, focus_off_after_br);

  // Loading inline text boxes gives `<br>` a child `AXInlineTextBox`; setting
  // selection at offset 0 / 1 on `<br>` must still place focus before / after
  // `<br>` (exercising the `Role::kLineBreak` check in
  // `AXPosition::CreatePosition`).
  ax_context_->SetAXMode(ui::kAXModeComplete);
  br->LoadInlineTextBoxes();
  ASSERT_EQ(1u, web_br.ChildCount());
  ASSERT_TRUE(web_root.SetSelection(web_line_1, 0,
                                    ax::mojom::blink::OffsetType::kText, web_br,
                                    0, ax::mojom::blink::OffsetType::kText));
  auto [anchor_inline_before_br, anchor_off_inline_before_br,
        focus_inline_before_br, focus_off_inline_before_br] =
      ReadWebAXSelection(web_root);
  EXPECT_EQ(WebAXObject(line_1_text), anchor_inline_before_br);
  EXPECT_EQ(0, anchor_off_inline_before_br);
  EXPECT_EQ(WebAXObject(p), focus_inline_before_br);
  EXPECT_EQ(1, focus_off_inline_before_br);

  ASSERT_TRUE(web_root.SetSelection(web_line_1, 0,
                                    ax::mojom::blink::OffsetType::kText, web_br,
                                    1, ax::mojom::blink::OffsetType::kText));
  auto [anchor_inline, anchor_off_inline, focus_inline, focus_off_inline] =
      ReadWebAXSelection(web_root);
  EXPECT_EQ(WebAXObject(line_1_text), anchor_inline);
  EXPECT_EQ(0, anchor_off_inline);
  EXPECT_EQ(WebAXObject(line_2_text), focus_inline);
  EXPECT_EQ(0, focus_off_inline);
}

TEST_F(AccessibilityTest, WebAXObjectSetSelectionOnVoidLeafAndEmptyContainer) {
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList enabled_feature_list{
      ::features::kAccessibilitySelectionOffsetTypes};
#endif  // BUILDFLAG(IS_ANDROID)

  SetBodyInnerHTML(R"HTML(
    <div id="box"><img id="img" alt="pic"></div>
    <p id="empty" tabindex="0"></p>
    <p id="p">After</p>
    <div id="ta_box"><input id="heading_input" role="heading" value=""></div>
    <select id="listbox" size="2"><option id="opt0">A</option></select>
  )HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);
  UpdateAllLifecyclePhasesForTest();

  AXObject* box = GetAXObjectByElementId("box");
  AXObject* img = GetAXObjectByElementId("img");
  AXObject* empty_p = GetAXObjectByElementId("empty");
  AXObject* p = GetAXObjectByElementId("p");
  AXObject* ta_box = GetAXObjectByElementId("ta_box");
  AXObject* heading_input = GetAXObjectByElementId("heading_input");
  AXObject* listbox = GetAXObjectByElementId("listbox");
  ASSERT_NE(nullptr, box);
  ASSERT_NE(nullptr, img);
  ASSERT_NE(nullptr, empty_p);
  ASSERT_NE(nullptr, p);
  ASSERT_NE(nullptr, ta_box);
  ASSERT_NE(nullptr, heading_input);
  ASSERT_NE(nullptr, listbox);
  AXObject* after_text = p->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, after_text);

  WebAXObject web_root(cache.Root());
  WebAXObject web_img(img);
  WebAXObject web_empty_p(empty_p);
  WebAXObject web_after_text(after_text);
  WebAXObject web_heading_input(heading_input);

  // Void non-text leaves (such as `<img>` and `<hr>`) with `OffsetType::kChild`
  // map `offset < 0` (`BEFORE_TEXT = -1`) to before the element and
  // `offset >= 0` (`AnchorChildCount() = 0`) to after it, matching
  // `ui::AXPosition`.
  ASSERT_TRUE(
      web_root.SetSelection(web_img, -1, ax::mojom::blink::OffsetType::kChild,
                            web_img, 0, ax::mojom::blink::OffsetType::kChild));
  auto [img_anchor, img_anchor_off, img_focus, img_focus_off] =
      ReadWebAXSelection(web_root);
  EXPECT_EQ(WebAXObject(box), img_anchor);
  EXPECT_EQ(0, img_anchor_off);
  EXPECT_EQ(WebAXObject(box), img_focus);
  EXPECT_EQ(1, img_focus_off);

  // Void leaves also accept `OffsetType::kText` (e.g. from legacy Android
  // `ACTION_SET_SELECTION` on a `contenteditable` starting with `<img>` or
  // `<img role="textbox">`), mapping `offset <= 0` to before and `offset > 0`
  // to after.
  ASSERT_TRUE(
      web_root.SetSelection(web_img, 0, ax::mojom::blink::OffsetType::kText,
                            web_img, 1, ax::mojom::blink::OffsetType::kText));
  auto [img_text_anchor, img_text_anchor_off, img_text_focus,
        img_text_focus_off] = ReadWebAXSelection(web_root);
  EXPECT_EQ(WebAXObject(box), img_text_anchor);
  EXPECT_EQ(0, img_text_anchor_off);
  EXPECT_EQ(WebAXObject(box), img_text_focus);
  EXPECT_EQ(1, img_text_focus_off);

  // An empty container (`<p id="empty" tabindex="0"></p>`) can contain a Range
  // endpoint, so `BEFORE_TEXT = -1` stays anchored inside `empty_p` rather than
  // moving onto its parent.
  ASSERT_TRUE(web_root.SetSelection(
      web_empty_p, -1, ax::mojom::blink::OffsetType::kChild, web_after_text, 2,
      ax::mojom::blink::OffsetType::kText));
  auto [empty_anchor, empty_anchor_off, empty_focus, empty_focus_off] =
      ReadWebAXSelection(web_root);
  EXPECT_EQ(web_empty_p, empty_anchor);
  EXPECT_EQ(0, empty_anchor_off);
  EXPECT_EQ(web_after_text, empty_focus);
  EXPECT_EQ(2, empty_focus_off);

  // An atomic text field receiving `OffsetType::kChild` (e.g. `<input
  // role="heading" value="">`) maps `offset < 0` to before and `offset >= 0`
  // to after on its parent without hitting `AXPosition::IsValid()`'s text
  // offset `DCHECK` on its internal shadow children.
  ASSERT_TRUE(web_root.SetSelection(
      web_heading_input, -1, ax::mojom::blink::OffsetType::kChild,
      web_heading_input, 1, ax::mojom::blink::OffsetType::kChild));
  auto [ta_anchor, ta_anchor_off, ta_focus, ta_focus_off] =
      ReadWebAXSelection(web_root);
  EXPECT_EQ(WebAXObject(ta_box), ta_anchor);
  EXPECT_EQ(0, ta_anchor_off);
  EXPECT_EQ(WebAXObject(ta_box), ta_focus);
  EXPECT_EQ(1, ta_focus_off);

  // Containers with AX children whose `CanContainRangeEndPoint()` is `false`
  // (such as `<select size="2">`) fall through to child-index lookup instead of
  // jumping after the container when `offset == 0`.
  AXPosition listbox_pos = AXPosition::CreatePosition(
      *listbox, 0, ax::mojom::blink::OffsetType::kChild);
  ASSERT_TRUE(listbox_pos.IsValid());
  EXPECT_EQ(listbox, listbox_pos.ContainerObject());
  EXPECT_EQ(0, listbox_pos.ChildIndex());
}

TEST_F(AccessibilityTest, WebAXObjectClearSelectionOnAtomicTextField) {
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList enabled_feature_list{
      ::features::kAccessibilitySelectionOffsetTypes};
#endif  // BUILDFLAG(IS_ANDROID)

  SetBodyInnerHTML(R"HTML(<input id="input" value="Hello">)HTML");
  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);
  UpdateAllLifecyclePhasesForTest();

  HTMLInputElement* input = To<HTMLInputElement>(GetElementById("input"));
  ASSERT_NE(nullptr, input);
  input->Focus();
  input->SetSelectionRange(1, 4);
  UpdateAllLifecyclePhasesForTest();

  AXObject* ax_input = GetAXObjectByElementId("input");
  ASSERT_NE(nullptr, ax_input);
  WebAXObject web_root(cache.Root());
  WebAXObject web_input(ax_input);

  // Clearing selection (`kNoSelectionOffset` with `std::nullopt` offset types)
  // on an atomic text field collapses the selection to `(0, 0)` with
  // `OffsetType::kText` on both endpoints.
  ASSERT_TRUE(web_input.SetSelection(
      web_input, ax::mojom::kNoSelectionOffset, std::nullopt, web_input,
      ax::mojom::kNoSelectionOffset, std::nullopt));
  auto [anchor, anchor_off, focus, focus_off] = ReadWebAXSelection(web_root);
  EXPECT_EQ(web_input, anchor);
  EXPECT_EQ(0, anchor_off);
  EXPECT_EQ(web_input, focus);
  EXPECT_EQ(0, focus_off);
  EXPECT_EQ(0u, input->selectionStart());
  EXPECT_EQ(0u, input->selectionEnd());
}

namespace {

class StubPluginAXTreeSource : public ui::AXTreeSource<const ui::AXNode*,
                                                       ui::AXTreeData*,
                                                       ui::AXNodeData> {
  using N = const ui::AXNode*;

 public:
  bool GetTreeData(ui::AXTreeData*) const override { return false; }
  N GetRoot() const override { return nullptr; }
  N GetFromId(ui::AXNodeID) const override { return nullptr; }
  ui::AXNodeID GetId(N) const override { return ui::kInvalidAXNodeID; }
  void CacheChildrenIfNeeded(N) override {}
  size_t GetChildCount(N) const override { return 0; }
  N ChildAt(N, size_t) const override { return nullptr; }
  void ClearChildCache(N) override {}
  N GetParent(N) const override { return nullptr; }
  bool IsIgnored(N) const override { return false; }
  bool IsEqual(N a, N b) const override { return a == b; }
  N GetNull() const override { return nullptr; }
  void SerializeNode(N, ui::AXNodeData*) const override {}
};

}  // namespace

class PostLayoutCallbackTest : public AXObjectCacheSerializationTest {
 protected:
  void LoadPage(const char* html, bool enable_ax = true) {
    SimRequest req("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    req.Complete(html);
    Compositor().BeginFrame();
    GetDocument().GetFrame()->SetEmbeddingToken(
        ui::AXTreeID::CreateNewAXTreeID().token().value());
    if (enable_ax) {
      ax_context_ = std::make_unique<AXContext>(GetDocument(),
                                                ui::kAXModeDefaultForTests);
      AckAndFlush();
    }
  }
  AXObjectCacheImpl& Cache(Document* d = nullptr) {
    return To<AXObjectCacheImpl>(
        *(d ? d : &GetDocument())->ExistingAXObjectCache());
  }
  auto& Client() {
    return static_cast<SerializationTestWebFrameClient&>(WebFrameClient());
  }
  Element* ById(const char* id, Document* d = nullptr) {
    return (d ? d : &GetDocument())->getElementById(AtomicString(id));
  }
  Document* FrameDoc(const char* id) {
    return To<HTMLFrameOwnerElement>(ById(id))->contentDocument();
  }
  void Dirty(Element* el, const char* px) {
    el->SetInlineStyleProperty(CSSPropertyID::kMarginTop, px);
  }
  WebAXObject FromNodeNoLayout(Node* n) {
    return WebAXObject::FromWebNode(WebNode(n), false);
  }
  template <typename Fn>
  void Run(Fn&& fn, bool unthrottle = false, Document* d = nullptr) {
    Cache(d).RunAfterLayoutClean(
        base::BindLambdaForTesting(std::forward<Fn>(fn)), unthrottle);
  }
  template <typename Fn>
  void RunU(Fn&& fn, Document* d = nullptr) {
    Run(std::forward<Fn>(fn), true, d);
  }
  template <typename Fn>
  void RunDoc(Document* d, Fn&& fn, bool unthrottle = false) {
    WebAXObject::RunAfterLayoutClean(
        WebDocument(d), base::BindLambdaForTesting(std::forward<Fn>(fn)),
        unthrottle);
  }
  void RunFlag(bool& f, bool unthrottle = false, Document* d = nullptr) {
    f = false;
    Run([&] { f = true; }, unthrottle, d);
  }
  void Step() {
    Compositor().BeginFrame();
    test::RunPendingTasks();
  }
  void Flush() {
    for (int i = 0; i < 4 && Compositor().NeedsBeginFrame(); ++i) {
      Step();
    }
  }
  void AckAndAdvance() {
    Cache().OnSerializationReceived();
    task_environment().FastForwardBy(base::Milliseconds(500));
  }
  void AckAndFlush() {
    for (int i = 0; i < 4; ++i) {
      task_environment().FastForwardBy(base::Milliseconds(500));
      Flush();
      if (!Cache().IsSerializationInFlight()) {
        break;
      }
      Cache().OnSerializationReceived();
    }
    EXPECT_FALSE(Cache().IsSerializationInFlight() ||
                 Compositor().NeedsBeginFrame());
    Client().updates_.clear();
  }
  void ExpectSafeScope() {
    Document& d = GetDocument();
    EXPECT_FALSE(d.InvalidationDisallowed() ||
                 d.View()->IsUpdatingLifecycle() || d.NeedsLayoutTreeUpdate() ||
                 d.View()->NeedsLayout() || Cache().IsFrozen() ||
                 Cache().IsDirty());
    EXPECT_GE(d.Lifecycle().GetState(), DocumentLifecycle::kPrePaintClean);
    EXPECT_EQ(AXObjectCacheLifecycle::kProcessPostLayoutCallbacks,
              Cache().lifecycle().GetState());
    EXPECT_TRUE(Cache().lifecycle().StateAllowsDeferTreeUpdates());
  }
  void SetHidden(bool hidden) {
    GetDocument().GetPage()->SetVisibilityState(
        hidden ? mojom::blink::PageVisibilityState::kHidden
               : mojom::blink::PageVisibilityState::kVisible,
        false);
  }
  AXID LatestFocusId() {
    AXID id = ui::kInvalidAXNodeID;
    for (const auto& u : Client().updates_) {
      id = u.has_tree_data ? u.tree_data.focus_id : id;
    }
    return id;
  }

  std::unique_ptr<AXContext> ax_context_;
};

TEST_F(PostLayoutCallbackTest, SequenceOrderReentrancyAndSafeScope) {
  LoadPage(R"HTML(<div id="d">Hi</div><button id="b">Go</button>)HTML");
  Element *div = ById("d"), *btn = ById("b");
  Vector<int> order;

  // FIFO across frames + clean layout/AX scope.
  Dirty(div, "12px");
  Run([&] {
    ExpectSafeScope();
    order.push_back(1);
    Dirty(btn, "8px");
    Cache().MarkElementDirty(btn);
  });
  Run([&] {
    ExpectSafeScope();
    order.push_back(2);
    Run([&] {
      ExpectSafeScope();
      order.push_back(3);
    });
  });
  EXPECT_TRUE(order.empty());
  Step();
  EXPECT_EQ(Vector<int>({1}), order);
  AckAndAdvance();
  Step();
  EXPECT_EQ(Vector<int>({1, 2, 3}), order);

  // Re-entrant dirtying during drain defers to next frame (no task-loop spin).
  order.clear();
  Dirty(div, "16px");
  RunU([&] {
    order.push_back(1);
    Dirty(btn, "4px");
    RunU([&] { order.push_back(2); });
  });
  Step();
  EXPECT_EQ(Vector<int>({1}), order);
  EXPECT_TRUE(!HasPendingPostLayoutDrain(Cache()) &&
              Compositor().NeedsBeginFrame());
  Step();
  EXPECT_EQ(Vector<int>({1, 2}), order);

  // Re-entrant call inside drain runs AFTER a_1 (FIFO, never LIFO) and never
  // runs synchronously during Enqueue().
  order.clear();
  RunDoc(
      &GetDocument(),
      [&] {
        order.push_back(1);
        RunU([&] { order.push_back(2); });
        order.push_back(3);
      },
      true);
  EXPECT_TRUE(order.empty());
  test::RunPendingTasks();
  EXPECT_EQ(Vector<int>({1, 3, 2}), order);

  // Calling UpdateAXForAllDocuments() inside kProcessPostLayoutCallbacks
  // transitions cleanly into kProcessDeferredUpdates and rewinds back to
  // kDeferTreeUpdates.
  AckAndFlush();
  bool flushed_inside_callback = false;
  RunU([&] {
    EXPECT_EQ(AXObjectCacheLifecycle::kProcessPostLayoutCallbacks,
              Cache().lifecycle().GetState());
    Cache().MarkElementDirty(btn);
    Cache().UpdateAXForAllDocuments();
    EXPECT_EQ(AXObjectCacheLifecycle::kDeferTreeUpdates,
              Cache().lifecycle().GetState());
    flushed_inside_callback = true;
  });
  test::RunPendingTasks();
  EXPECT_TRUE(flushed_inside_callback);
  EXPECT_EQ(AXObjectCacheLifecycle::kDeferTreeUpdates,
            Cache().lifecycle().GetState());
}

TEST_F(PostLayoutCallbackTest, ActionBurstThrottlingAndInFlight) {
  LoadPage(R"HTML(<input id="inp"><button id="btn">Go</button>)HTML");
  Element *input = ById("inp"), *button = ById("btn");
  const AXID input_id = Cache().Get(input)->AXObjectID();
  const AXID button_id = Cache().Get(button)->AXObjectID();

  // Clean & dirty bursts both serialize button focus before input focus.
  for (bool dirty : {false, true}) {
    AckAndFlush();
    if (dirty) {
      button->SetNeedsStyleRecalc(kLocalStyleChange,
                                  StyleChangeReasonForTracing::Create("test"));
    }
    RunU([&] { button->Focus(); });
    RunU([&] { input->Focus(); });
    if (dirty) {
      Compositor().BeginFrame();
    }
    test::RunPendingTasks();
    EXPECT_EQ(button_id, LatestFocusId());
    EXPECT_EQ(input, GetDocument().FocusedElement());
    Client().updates_.clear();
    Cache().OnSerializationReceived();
    Step();
    EXPECT_EQ(input_id, LatestFocusId());
  }

  // In-flight serialization does not block clean or dirty unthrottled drain.
  Cache().OnSerializationStartSend();
  ASSERT_TRUE(Cache().IsSerializationInFlight());
  bool ran = false;
  RunFlag(ran);
  EXPECT_FALSE(ran || Compositor().NeedsBeginFrame());
  test::RunPendingTasks();
  EXPECT_TRUE(ran && !Compositor().NeedsBeginFrame());
  Dirty(input, "6px");
  ran = false;
  RunU([&] {
    ExpectSafeScope();
    ran = true;
  });
  EXPECT_TRUE(!ran && Compositor().NeedsBeginFrame());
  Step();
  EXPECT_TRUE(ran);

  // Mid-load: observer parks; unthrottled behind it promotes both in FIFO.
  AckAndFlush();
  Vector<int> order;
  GetDocument().SetReadyState(Document::kLoading);
  Cache().MarkElementDirty(input);
  Run([&] { order.push_back(1); });
  EXPECT_TRUE(order.empty() && !Compositor().NeedsBeginFrame());
  RunU([&] { order.push_back(2); });
  EXPECT_TRUE(Compositor().NeedsBeginFrame());
  Step();
  EXPECT_EQ(Vector<int>({1, 2}), order);
  GetDocument().SetReadyState(Document::kComplete);

  // Rate-limit: throttled observer waits on timer without spinning frames.
  AckAndFlush();
  Cache().MarkElementDirty(button);
  Step();
  Cache().OnSerializationReceived();
  Cache().MarkElementDirty(input);
  RunFlag(ran);
  Step();
  EXPECT_FALSE(ran);
  EXPECT_TRUE(HasPendingSerializationTimer(Cache()));
  EXPECT_FALSE(Compositor().NeedsBeginFrame());
}

TEST_F(PostLayoutCallbackTest, FrameStatesThrottledLockedDetachedAndHidden) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(640, 480));
  SimRequest main_req("https://example.com/", "text/html");
  SimRequest off_req("https://sub.example.com/i.html", "text/html");
  SimRequest child_req("https://example.com/c.html", "text/html");
  LoadURL("https://example.com/");
  main_req.Complete(R"HTML(
    <div id="box">M</div>
    <iframe id="off" src="https://sub.example.com/i.html" style="margin-top:2000px"></iframe>
    <div id="wrap"><iframe id="child" src="https://example.com/c.html" style="display:none"></iframe></div>
  )HTML");
  off_req.Complete(R"HTML(<p id="sub_p">O</p>)HTML");
  child_req.Complete(R"HTML(<p id="child_p">C</p>)HTML");
  Compositor().BeginFrame();
  Document& main_doc = GetDocument();
  main_doc.GetFrame()->SetEmbeddingToken(
      ui::AXTreeID::CreateNewAXTreeID().token().value());
  ax_context_ =
      std::make_unique<AXContext>(main_doc, ui::kAXModeDefaultForTests);
  Flush();
  bool ran = false;

  // Offscreen OOPIF: dirty unthrottled wakes; clean observer drains via task.
  Document* off_doc = FrameDoc("off");
  ASSERT_TRUE(off_doc->View()->CanThrottleRendering());
  AXContext off_ax(*off_doc, ui::kAXModeDefaultForTests);
  Dirty(ById("sub_p", off_doc), "8px");
  RunFlag(ran, true, off_doc);
  EXPECT_TRUE(!ran && Compositor().NeedsBeginFrame());
  Flush();
  EXPECT_TRUE(ran);
  RunFlag(ran, false, off_doc);
  EXPECT_FALSE(ran);
  test::RunPendingTasks();
  EXPECT_TRUE(ran);

  // display:none iframe (!IsAttached): no spin; wakes when displayed.
  Document* child_doc = FrameDoc("child");
  ASSERT_FALSE(child_doc->View()->IsAttached());
  AXContext child_ax(*child_doc, ui::kAXModeDefaultForTests);
  Flush();
  RunFlag(ran, true, child_doc);
  EXPECT_FALSE(ran || Compositor().NeedsBeginFrame());
  ById("child")->SetInlineStyleProperty(CSSPropertyID::kDisplay, "block");
  Flush();
  EXPECT_TRUE(ran);

  // Display-lock: clean observer+action FIFO, dirty lock suppresses.
  Element *wrap = ById("wrap"), *box = ById("box");
  wrap->SetInlineStyleProperty(CSSPropertyID::kContentVisibility, "hidden");
  Flush();
  ASSERT_TRUE(child_doc->View()->IsDisplayLockThrottled());
  Vector<int> order;
  Run([&] { order.push_back(1); }, false, child_doc);
  test::RunPendingTasks();
  EXPECT_TRUE(order.empty());
  RunU([&] { order.push_back(2); }, child_doc);
  test::RunPendingTasks();
  EXPECT_EQ(Vector<int>({1, 2}), order);
  EXPECT_EQ(0u, Cache(child_doc).PendingPostLayoutCallbacksCountForTesting());
  Dirty(ById("child_p", child_doc), "16px");
  RunFlag(ran, true, child_doc);
  EXPECT_FALSE(ran || Compositor().NeedsBeginFrame());
  Dirty(box, "2px");
  Step();
  EXPECT_FALSE(ran);
  wrap->RemoveInlineStyleProperty(CSSPropertyID::kContentVisibility);
  Flush();
  EXPECT_TRUE(ran);

  // Dirty parent LocalFrame defers clean child iframe until parent cleans.
  Dirty(box, "10px");
  ran = false;
  RunU([&] { ran = !main_doc.NeedsLayoutTreeUpdate(); }, child_doc);
  test::RunPendingTasks();
  EXPECT_FALSE(ran);
  Flush();
  EXPECT_TRUE(ran);

  // Hidden page: one-shot action, legacy ScheduleImmediateSerialization
  // isolation, post-action in-flight ACK, non-convergence park, observer park.
  AckAndFlush();
  SetHidden(true);
  auto run_label = [&](const char* label) {
    ran = false;
    RunU([&, label] {
      ran = true;
      box->setAttribute(html_names::kAriaLabelAttr, AtomicString(label));
    });
  };
  run_label("H");
  EXPECT_TRUE(!Compositor().NeedsBeginFrame() &&
              HasPendingPostLayoutDrain(Cache()));
  test::RunPendingTasks();
  EXPECT_TRUE(ran && !Client().updates_.empty() &&
              !Compositor().NeedsBeginFrame());

  using ax::mojom::blink::Action;
  using ax::mojom::blink::EventFrom;
  Cache().OnSerializationReceived();
  Cache().OnSerializationStartSend();
  Cache().set_active_event_from_data(EventFrom::kAction, Action::kDoDefault);
  ScheduleImmediateSerialization(Cache());
  Cache().set_active_event_from_data(EventFrom::kNone, Action::kNone);
  Cache().OnSerializationReceived();
  EXPECT_FALSE(HasPendingPostLayoutDrain(Cache()));

  Cache().OnSerializationStartSend();
  const int before_serializations = Client().SerializationCount();
  run_label("Updated");
  test::RunPendingTasks();
  EXPECT_TRUE(ran && !Cache().IsDirty() &&
              Cache().HasObjectsPendingSerialization());
  EXPECT_EQ(before_serializations, Client().SerializationCount());
  Cache().OnSerializationReceived();
  EXPECT_TRUE(HasPendingPostLayoutDrain(Cache()));
  test::RunPendingTasks();
  EXPECT_GT(Client().SerializationCount(), before_serializations);

  Cache().OnSerializationReceived();
  RunFlag(ran, true);
  EXPECT_TRUE(HasPendingPostLayoutDrain(Cache()));
  {
    ScopedFreezeAXCache freeze(Cache());
    test::RunPendingTasks();
    EXPECT_FALSE(ran || HasPendingPostLayoutDrain(Cache()));
  }
  EXPECT_EQ(1u, Cache().PendingPostLayoutCallbacksCountForTesting());
  SetHidden(false);
  Dirty(box, "12px");
  Flush();
  EXPECT_TRUE(ran);

  SetHidden(true);
  main_doc.View()->SetLifecycleUpdatesThrottledForTesting(true);
  Cache().OnSerializationReceived();
  Dirty(box, "18px");
  RunFlag(ran);
  EXPECT_FALSE(ran || HasPendingPostLayoutDrain(Cache()) ||
               Compositor().NeedsBeginFrame());
  main_doc.View()->SetLifecycleUpdatesThrottledForTesting(false);
  SetHidden(false);
  AckAndAdvance();
  Flush();
  EXPECT_TRUE(ran);

  // Mid-frame input dirtying before drain does not starve unthrottled work.
  Dirty(box, "20px");
  RunFlag(ran, true);
  Compositor().BeginFrame();
  Dirty(box, "24px");
  test::RunPendingTasks();
  EXPECT_TRUE(ran && !main_doc.NeedsLayoutTreeUpdate());
}

TEST_F(PostLayoutCallbackTest,
       CleanDropOnDisposeMidDrainAndNonFlushingLookups) {
  // FromWebNode(node, false) never forces layout.
  LoadPage(
      R"HTML(<button id="btn">G</button><embed id="e1"></embed><embed id="e2"></embed>)HTML",
      /*enable_ax=*/false);
  Element* btn = ById("btn");
  ax_context_ = std::make_unique<AXContext>(GetDocument(), ui::kAXModeComplete);
  Flush();
  EXPECT_FALSE(FromNodeNoLayout(btn).IsDetached());
  Element* late = GetDocument().CreateRawElement(html_names::kDivTag);
  GetDocument().body()->AppendChild(late);
  EXPECT_TRUE(FromNodeNoLayout(late).IsDetached() &&
              GetDocument().NeedsLayoutTreeUpdate());
  Flush();

  // Owner-scoped SetPluginTreeSource preserves the source across transient
  // layout rebuilds (resetting only the serializer) and
  // ClearPluginTreeSourceIfMatches clears it safely even after the owner
  // AXObject is detached.
  Element* e1 = ById("e1");
  WebAXObject e1_ax = FromNodeNoLayout(e1),
              e2_ax = FromNodeNoLayout(ById("e2"));
  ASSERT_FALSE(e1_ax.IsDetached() || e2_ax.IsDetached());
  StubPluginAXTreeSource src1;
  StubPluginAXTreeSource src2;
  e1_ax.SetPluginTreeSource(&src1);
  EXPECT_EQ(&src1, Cache().GetPluginTreeSource());
  e2_ax.SetPluginTreeSource(nullptr);
  EXPECT_EQ(&src1, Cache().GetPluginTreeSource());
  e1->SetInlineStyleProperty(CSSPropertyID::kDisplay, "none");
  Flush();
  EXPECT_EQ(&src1, Cache().GetPluginTreeSource());
  e1->RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
  Flush();
  EXPECT_EQ(&src1, Cache().GetPluginTreeSource());
  e1->remove();
  EXPECT_EQ(&src1, Cache().GetPluginTreeSource());
  WebAXObject::ClearPluginTreeSourceIfMatches(WebDocument(&GetDocument()),
                                              &src2);
  EXPECT_EQ(&src1, Cache().GetPluginTreeSource());
  WebAXObject::ClearPluginTreeSourceIfMatches(WebDocument(&GetDocument()),
                                              &src1);
  EXPECT_EQ(nullptr, Cache().GetPluginTreeSource());

  // Pending (a_1, a_2) dropped on Dispose(); mid-drain teardown drops a_2.
  Dirty(btn, "8px");
  bool ran1 = false, ran2 = false;
  RunFlag(ran1, true);
  RunFlag(ran2, true);
  EXPECT_EQ(2u, Cache().PendingPostLayoutCallbacksCountForTesting());
  ax_context_.reset();
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();
  EXPECT_FALSE(ran1 || ran2);

  ax_context_ =
      std::make_unique<AXContext>(GetDocument(), ui::kAXModeDefaultForTests);
  Flush();
  Dirty(btn, "12px");
  RunU([&] {
    ran1 = true;
    ax_context_.reset();
  });
  RunFlag(ran2, true);
  Step();
  EXPECT_TRUE(ran1 && !ran2);
}

TEST_F(PostLayoutCallbackTest,
       CleanOffscreenObserverWakesAfterThrottleTransition) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(640, 480));
  SimRequest main_req("https://example.com/", "text/html");
  SimRequest off_req("https://sub.example.com/o.html", "text/html");
  LoadURL("https://example.com/");
  main_req.Complete(R"HTML(
    <div id="box">M</div>
    <iframe id="off" src="https://sub.example.com/o.html"></iframe>
  )HTML");
  off_req.Complete(R"HTML(<p id="o_p">Off</p>)HTML");
  Compositor().BeginFrame();
  Document& main_doc = GetDocument();
  main_doc.GetFrame()->SetEmbeddingToken(
      ui::AXTreeID::CreateNewAXTreeID().token().value());
  Document* off_doc = FrameDoc("off");
  ASSERT_TRUE(off_doc);
  ax_context_ =
      std::make_unique<AXContext>(main_doc, ui::kAXModeDefaultForTests);
  AXContext off_ax(*off_doc, ui::kAXModeDefaultForTests);
  Flush();

  // Move the cross-origin iframe offscreen and dirty it, then enqueue an
  // observer (`allow_unthrottle=false`). In the next frame, `off_doc` cleans
  // layout and AX and transitions to `ShouldThrottleRendering() == true` before
  // `NotifyPostLifecycleSteps()`. Because the queue arms a `kFireWhenThrottled`
  // one-shot observer for non-locked/non-detached frames, the clean callback
  // still wakes and drains instead of stranding while the iframe stays
  // offscreen.
  ById("off", &main_doc)
      ->SetInlineStyleProperty(CSSPropertyID::kMarginTop, "2000px");
  Dirty(ById("o_p", off_doc), "12px");
  bool ran = false;
  Run([&] { ran = true; }, /*unthrottle=*/false, off_doc);

  Flush();
  task_environment().FastForwardBy(base::Seconds(1));
  test::RunPendingTasks();
  EXPECT_TRUE(AXPostLayoutCallbackQueue::IsDocumentLayoutClean(main_doc));
  EXPECT_TRUE(AXPostLayoutCallbackQueue::IsDocumentLayoutClean(*off_doc));
  EXPECT_FALSE(Cache(off_doc).IsDirty());
  EXPECT_TRUE(off_doc->View()->CanThrottleRendering());
  EXPECT_TRUE(ran) << "pending="
                   << Cache(off_doc).PendingPostLayoutCallbacksCountForTesting()
                   << " drain=" << HasPendingPostLayoutDrain(Cache(off_doc))
                   << " should_throttle="
                   << off_doc->View()->ShouldThrottleRendering();
}

TEST_F(PostLayoutCallbackTest,
       ConsecutiveObserversWaitForCleanAXAfterDirtying) {
  LoadPage(R"HTML(<button id="btn">Initial</button>)HTML");
  Element* btn = ById("btn");
  ASSERT_TRUE(btn);

  bool ran1 = false;
  bool ran2 = false;
  WebString observed_name;

  // Queue two throttled (allow_unthrottle=false) callbacks; callback #1 dirties
  // the AX tree, and callback #2 reads AX state via WebAXObject::GetName()
  // (which calls ScopedFreezeAXCache -> Freeze() -> DCHECK(!IsDirty())).
  RunDoc(
      &GetDocument(),
      [&] {
        ExpectSafeScope();
        ran1 = true;
        btn->setAttribute(html_names::kAriaLabelAttr,
                          AtomicString("Updated Label"));
        Cache().MarkElementDirty(btn);
      },
      /*unthrottle=*/false);
  RunDoc(
      &GetDocument(),
      [&] {
        ExpectSafeScope();
        ran2 = true;
        WebAXObject btn_ax = FromNodeNoLayout(btn);
        ASSERT_FALSE(btn_ax.IsDetached());
        observed_name = btn_ax.GetName();
      },
      /*unthrottle=*/false);

  // First drain runs callback #1, which dirties AX; callback #2 must remain
  // queued while AX is dirty rather than hitting Freeze()'s DCHECK(!IsDirty()).
  test::RunPendingTasks();
  EXPECT_TRUE(ran1);
  EXPECT_FALSE(ran2);
  EXPECT_TRUE(Cache().IsDirty());
  EXPECT_EQ(1u, Cache().PendingPostLayoutCallbacksCountForTesting());

  // Once AX is updated and clean, callback #2 drains safely and sees the
  // updated accessible name.
  AckAndAdvance();
  Step();
  EXPECT_TRUE(ran2);
  EXPECT_EQ("Updated Label", observed_name.Utf8());
  EXPECT_EQ(0u, Cache().PendingPostLayoutCallbacksCountForTesting());
}

TEST_F(PostLayoutCallbackTest,
       HiddenPagePostLoopFlushWakesQueuedCallbacksWithoutVisualUpdate) {
  LoadPage(R"HTML(<div id="box">M</div>)HTML");
  Element* box = ById("box");
  ASSERT_TRUE(box);
  AckAndFlush();
  SetHidden(true);
  ASSERT_FALSE(Compositor().NeedsBeginFrame());

  // Case 1: Calling UpdateAXForAllDocuments() inside a hidden-page callback
  // rewinds lifecycle to kDeferTreeUpdates while Drain() is still active; a
  // subsequent MarkElementDirty() must not request a visual update on a hidden
  // page.
  bool ran_flush = false;
  RunU([&] {
    Cache().MarkElementDirty(box);
    Cache().UpdateAXForAllDocuments();
    Cache().MarkElementDirty(box);
    ran_flush = true;
  });
  test::RunPendingTasks();
  EXPECT_TRUE(ran_flush);
  EXPECT_FALSE(Compositor().NeedsBeginFrame());

  // Case 2: Hidden page action dirties AX while an observer is queued behind
  // it. Post-loop FlushUnthrottled() cleans AX and must wake the observer
  // without requesting a visual update.
  SetHidden(false);
  AckAndFlush();
  SetHidden(true);
  ASSERT_FALSE(Compositor().NeedsBeginFrame());
  Vector<int> order;
  RunU([&] {
    order.push_back(1);
    Cache().MarkElementDirty(box);
  });
  Run([&] { order.push_back(2); });
  test::RunPendingTasks();
  EXPECT_EQ(Vector<int>({1, 2}), order);
  EXPECT_FALSE(Compositor().NeedsBeginFrame());

  // Case 3: Hidden page action dirties layout and enqueues another action.
  // Post-loop FlushUnthrottled() cleans layout/AX and must wake the queued
  // action without waiting for the page to become visible.
  SetHidden(false);
  AckAndFlush();
  SetHidden(true);
  order.clear();
  RunU([&] {
    order.push_back(1);
    Dirty(box, "10px");
    RunU([&] { order.push_back(2); });
  });
  test::RunPendingTasks();
  EXPECT_EQ(Vector<int>({1, 2}), order);
}

TEST_F(PostLayoutCallbackTest,
       FlushOnDrainParksOnDisplayLockedIframeWithoutSpinning) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(640, 480));
  SimRequest main_req("https://example.com/", "text/html");
  SimRequest child_req("https://example.com/c.html", "text/html");
  LoadURL("https://example.com/");
  main_req.Complete(R"HTML(
    <div id="wrap"><iframe id="child" src="https://example.com/c.html"></iframe></div>
  )HTML");
  child_req.Complete(R"HTML(<p id="child_p">C</p>)HTML");
  Compositor().BeginFrame();
  Document& main_doc = GetDocument();
  main_doc.GetFrame()->SetEmbeddingToken(
      ui::AXTreeID::CreateNewAXTreeID().token().value());
  Document* child_doc = FrameDoc("child");
  ASSERT_TRUE(child_doc);
  child_doc->GetFrame()->SetEmbeddingToken(
      ui::AXTreeID::CreateNewAXTreeID().token().value());
  ax_context_ =
      std::make_unique<AXContext>(main_doc, ui::kAXModeDefaultForTests);
  AXContext child_ax(*child_doc, ui::kAXModeDefaultForTests);
  Flush();

  // Run an unthrottled action while a serialization is in flight on the child
  // iframe so FlushUnthrottled() arms pending_action_serialization_.
  Cache(child_doc).OnSerializationStartSend();
  ASSERT_TRUE(Cache(child_doc).IsSerializationInFlight());
  bool ran = false;
  RunU(
      [&] {
        ran = true;
        ById("child_p", child_doc)
            ->setAttribute(html_names::kAriaLabelAttr, AtomicString("Updated"));
      },
      child_doc);
  test::RunPendingTasks();
  ASSERT_TRUE(ran);
  ASSERT_FALSE(Cache(child_doc).IsDirty());
  ASSERT_TRUE(Cache(child_doc).HasObjectsPendingSerialization());

  // Display-lock the iframe while clean, before the in-flight ACK arrives.
  ById("wrap")->SetInlineStyleProperty(CSSPropertyID::kContentVisibility,
                                       "hidden");
  Flush();
  ASSERT_TRUE(child_doc->View()->IsDisplayLockThrottled());
  ASSERT_TRUE(child_doc->View()->CanThrottleRendering());
  ASSERT_FALSE(Cache(child_doc).IsDirty());
  ASSERT_TRUE(AXPostLayoutCallbackQueue::IsDocumentLayoutClean(*child_doc));

  // ACK arrival sets flush_on_drain_ = true and schedules Drain().
  Cache(child_doc).OnSerializationReceived();
  EXPECT_TRUE(HasPendingPostLayoutDrain(Cache(child_doc)));

  // Execute a single Drain() task turn. FlushUnthrottled() rejects the
  // display-locked view, so Drain() must park on the one-shot post-lifecycle
  // observer instead of re-posting Drain() in an endless loop.
  {
    base::RunLoop loop;
    child_doc->GetTaskRunner(TaskType::kInternalDefault)
        ->PostTask(FROM_HERE, loop.QuitClosure());
    loop.Run();
  }
  EXPECT_FALSE(HasPendingPostLayoutDrain(Cache(child_doc)));
  EXPECT_FALSE(Compositor().NeedsBeginFrame());
  EXPECT_TRUE(Cache(child_doc).HasObjectsPendingSerialization());

  // Unlocking the wrapper fires the one-shot observer and drains the deferred
  // flush cleanly.
  ById("wrap")->RemoveInlineStyleProperty(CSSPropertyID::kContentVisibility);
  Flush();
  EXPECT_FALSE(child_doc->View()->IsDisplayLockThrottled());
  EXPECT_FALSE(HasPendingPostLayoutDrain(Cache(child_doc)));
  EXPECT_FALSE(Cache(child_doc).HasObjectsPendingSerialization());
}

TEST_F(PostLayoutCallbackTest,
       PageVisibilityChangeReschedulesPendingCallbacks) {
  LoadPage(R"HTML(<div id="box">M</div>)HTML");
  Element* box = ById("box");
  ASSERT_TRUE(box);

  // Queue an unthrottled action while visible and dirty, then hide the page
  // before the next BeginFrame runs. PageVisibilityChanged() must reschedule
  // and drain via FlushUnthrottled() without waiting for the page to show.
  Dirty(box, "14px");
  bool ran = false;
  RunFlag(ran, /*unthrottle=*/true);
  EXPECT_FALSE(ran);
  EXPECT_FALSE(HasPendingPostLayoutDrain(Cache()));
  EXPECT_TRUE(Compositor().NeedsBeginFrame());

  SetHidden(true);
  EXPECT_TRUE(HasPendingPostLayoutDrain(Cache()));
  test::RunPendingTasks();
  EXPECT_TRUE(ran);
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());

  // A throttled observer queued while visible and dirty stays parked when the
  // page hides before the frame, and drains once the page becomes visible.
  SetHidden(false);
  AckAndFlush();
  Dirty(box, "18px");
  RunFlag(ran, /*unthrottle=*/false);
  SetHidden(true);
  test::RunPendingTasks();
  EXPECT_FALSE(ran);
  EXPECT_FALSE(HasPendingPostLayoutDrain(Cache()));

  SetHidden(false);
  AckAndAdvance();
  Flush();
  EXPECT_TRUE(ran);
}

struct WithAsyncActionsEnabled {
  WithAsyncActionsEnabled() {
    feature_list.InitAndEnableFeature(::features::kAccessibilityAsyncActions);
  }
  base::test::ScopedFeatureList feature_list;
};

class PostLayoutCallbackAsyncActionsTest : private WithAsyncActionsEnabled,
                                           public PostLayoutCallbackTest {};

TEST_F(PostLayoutCallbackAsyncActionsTest,
       DirectPerformActionCleansDirtyParentFrameLayout) {
  SimRequest main_req("https://example.com/", "text/html");
  SimRequest child_req("https://example.com/c.html", "text/html");
  LoadURL("https://example.com/");
  main_req.Complete(R"HTML(
    <div id="spacer" style="height:10px"></div>
    <iframe id="child" src="https://example.com/c.html"></iframe>
  )HTML");
  child_req.Complete(R"HTML(<button id="btn">ChildBtn</button>)HTML");
  Compositor().BeginFrame();
  Document& main_doc = GetDocument();
  main_doc.GetFrame()->SetEmbeddingToken(
      ui::AXTreeID::CreateNewAXTreeID().token().value());
  Document* child_doc = FrameDoc("child");
  ASSERT_TRUE(child_doc);
  ax_context_ =
      std::make_unique<AXContext>(main_doc, ui::kAXModeDefaultForTests);
  AXContext child_ax(*child_doc, ui::kAXModeDefaultForTests);
  Step();
  Flush();

  WebAXObject child_btn = FromNodeNoLayout(ById("btn", child_doc));
  ASSERT_FALSE(child_btn.IsDetached());
  ASSERT_TRUE(AXPostLayoutCallbackQueue::IsDocumentLayoutClean(*child_doc));

  // Dirty parent layout (with parent style clean so child's own
  // NeedsLayoutTreeUpdate() does not notice the parent's dirty layout).
  Dirty(ById("spacer", &main_doc), "80px");
  main_doc.UpdateStyleAndLayoutTree();
  ASSERT_FALSE(main_doc.NeedsLayoutTreeUpdate());
  ASSERT_TRUE(main_doc.View()->NeedsLayout());
  ASSERT_TRUE(AXPostLayoutCallbackQueue::IsDocumentLayoutClean(*child_doc));

  ui::AXActionData action;
  action.action = ax::mojom::Action::kBlur;
  EXPECT_TRUE(child_btn.PerformAction(action));
  EXPECT_FALSE(main_doc.View()->NeedsLayout());
}

TEST_F(PostLayoutCallbackTest,
       LoadInlineTextBoxesOnUnincludedObjectDoesNotQueueOrphanEvent) {
  LoadPage(
      R"HTML(<button id="btn">Ok</button>
             <div id="hidden" aria-hidden="true">Hidden text</div>)HTML");
  Element* hidden = ById("hidden");
  ASSERT_TRUE(hidden && hidden->firstChild());
  AXObject* text_obj = Cache().Get(hidden->firstChild());
  ASSERT_TRUE(text_obj);
  ASSERT_FALSE(text_obj->IsIncludedInTree());

  ui::AXActionData action;
  action.action = ax::mojom::Action::kLoadInlineTextBoxes;
  EXPECT_TRUE(text_obj->PerformAction(action));
  EXPECT_TRUE(text_obj->PerformAction(action));
  EXPECT_EQ(0u, PendingEventsToSerializeCount(Cache()));
  EXPECT_EQ(0u, PendingObjectsToSerializeCount(Cache()));
  // Mark one included node dirty so serialization actually runs and checks
  // DCHECK_GE(pending_objects_to_serialize_.size(),
  //           pending_events_to_serialize_.size()).
  Cache().MarkElementDirty(ById("btn"));
  AckAndFlush();
  EXPECT_EQ(0u, PendingEventsToSerializeCount(Cache()));
  EXPECT_EQ(0u, PendingObjectsToSerializeCount(Cache()));
}

// `RemoveSubtree()` removes the AXObjects below a root without an `AXObject`,
// unless `remove_root` is false.
TEST_F(AccessibilityTest, RemoveSubtreeWithoutRootObjectRemovesDescendants) {
  SetBodyInnerHTML(R"HTML(
      <div id="root"><div id="wrapper"><button id="child"></button></div></div>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  Element* root = GetElementById("root");
  Element* wrapper = GetElementById("wrapper");
  AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  cache.Remove(root, /*notify_parent=*/false);
  cache.Remove(wrapper, /*notify_parent=*/false);
  ASSERT_EQ(nullptr, cache.Get(root));
  ASSERT_EQ(nullptr, cache.Get(wrapper));
  ASSERT_FALSE(child->IsDetached());

  cache.RemoveSubtree(root, /*remove_root=*/false);
  EXPECT_FALSE(child->IsDetached());

  cache.RemoveSubtree(root);
  EXPECT_TRUE(child->IsDetached());
}

}  // namespace blink
