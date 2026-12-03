// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/content/renderer/a11y_util.h"

#include "base/test/scoped_feature_list.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "content/public/test/render_view_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/metrics/document_update_reason.h"
#include "third_party/blink/public/web/web_ax_context.h"
#include "third_party/blink/public/web/web_ax_object.h"
#include "third_party/blink/public/web/web_form_control_element.h"
#include "third_party/blink/public/web/web_frame_widget.h"
#include "third_party/blink/public/web/web_input_element.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/gfx/geometry/size.h"

namespace autofill {

using A11yUtilsTest = content::RenderViewTest;

TEST_F(A11yUtilsTest, SetAutofillSuggestionAvailability) {
  LoadHTML("<input id='input_id'>");
  blink::WebDocument document = GetMainFrame()->GetDocument();

  // Creating context imitates a screen reader enabled, so that all ax nodes
  // are created and attributes/state are updatable.
  auto ax_context = std::make_unique<blink::WebAXContext>(
      document, ui::kAXModeDefaultForTests);
  ax_context->UpdateAXForAllDocuments();

  blink::WebInputElement element =
      document.GetElementById("input_id").To<blink::WebInputElement>();
  blink::WebAXObject element_ax_object =
      blink::WebAXObject::FromWebNode(element);

  // kNoSuggestions by default.
  ui::AXNodeData node_data;
  element_ax_object.Serialize(&node_data, ui::AXMode::kExtendedProperties);
  EXPECT_FALSE(node_data.HasState(ax::mojom::State::kAutofillAvailable));
  EXPECT_FALSE(
      node_data.HasStringAttribute(ax::mojom::StringAttribute::kAutoComplete));

  // kAutofillAvailable.
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kAutofillAvailable);
  ax_context->UpdateAXForAllDocuments();

  node_data = ui::AXNodeData();
  element_ax_object.Serialize(&node_data, ui::AXMode::kExtendedProperties);
  EXPECT_TRUE(node_data.HasState(ax::mojom::State::kAutofillAvailable));
  EXPECT_FALSE(
      node_data.HasStringAttribute(ax::mojom::StringAttribute::kAutoComplete));

  // kAutocompleteAvailable.
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kAutocompleteAvailable);
  ax_context->UpdateAXForAllDocuments();

  node_data = ui::AXNodeData();
  element_ax_object.Serialize(&node_data, ui::AXMode::kExtendedProperties);
  EXPECT_FALSE(node_data.HasState(ax::mojom::State::kAutofillAvailable));
  EXPECT_TRUE(
      node_data.HasStringAttribute(ax::mojom::StringAttribute::kAutoComplete));

  // kNoSuggestions.
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kNoSuggestions);
  ax_context->UpdateAXForAllDocuments();

  node_data = ui::AXNodeData();
  element_ax_object.Serialize(&node_data, ui::AXMode::kExtendedProperties);
  EXPECT_FALSE(node_data.HasState(ax::mojom::State::kAutofillAvailable));
  EXPECT_FALSE(
      node_data.HasStringAttribute(ax::mojom::StringAttribute::kAutoComplete));
}

TEST_F(A11yUtilsTest, SetAutofillSuggestionAvailability_Select) {
  LoadHTML("<select id='select_id'><option>option</option></select>");
  blink::WebDocument document = GetMainFrame()->GetDocument();

  // Creating context imitates a screen reader enabled, so that all ax nodes
  // are created and attributes/state are updatable.
  auto ax_context = std::make_unique<blink::WebAXContext>(
      document, ui::kAXModeDefaultForTests);
  ax_context->UpdateAXForAllDocuments();

  blink::WebFormControlElement element =
      document.GetElementById("select_id").To<blink::WebFormControlElement>();
  blink::WebAXObject element_ax_object =
      blink::WebAXObject::FromWebNode(element);

  // kNoSuggestions by default.
  ui::AXNodeData node_data;
  element_ax_object.Serialize(&node_data, ui::AXMode::kExtendedProperties);
  EXPECT_FALSE(node_data.HasState(ax::mojom::State::kAutofillAvailable));
  EXPECT_FALSE(
      node_data.HasStringAttribute(ax::mojom::StringAttribute::kAutoComplete));

  // kAutofillAvailable.
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kAutofillAvailable);
  ax_context->UpdateAXForAllDocuments();

  node_data = ui::AXNodeData();
  element_ax_object.Serialize(&node_data, ui::AXMode::kExtendedProperties);
  EXPECT_TRUE(node_data.HasState(ax::mojom::State::kAutofillAvailable));
  EXPECT_FALSE(
      node_data.HasStringAttribute(ax::mojom::StringAttribute::kAutoComplete));

  // kNoSuggestions.
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kNoSuggestions);
  ax_context->UpdateAXForAllDocuments();

  node_data = ui::AXNodeData();
  element_ax_object.Serialize(&node_data, ui::AXMode::kExtendedProperties);
  EXPECT_FALSE(node_data.HasState(ax::mojom::State::kAutofillAvailable));
  EXPECT_FALSE(
      node_data.HasStringAttribute(ax::mojom::StringAttribute::kAutoComplete));
}

namespace {

void FlushLayoutAndAX(blink::WebFrameWidget* widget,
                      blink::WebAXContext& ax_context) {
  widget->UpdateAllLifecyclePhases(blink::DocumentUpdateReason::kTest);
  ax_context.UpdateAXForAllDocuments();
}

ui::AXNodeData SerializeNode(const blink::WebAXObject& obj) {
  ui::AXNodeData node_data;
  obj.Serialize(&node_data, ui::AXMode::kExtendedProperties);
  return node_data;
}

}  // namespace

class A11yUtilsAsyncActionsTest : public content::RenderViewTest {
 public:
  A11yUtilsAsyncActionsTest() {
    feature_list_.InitAndEnableFeature(features::kAccessibilityAsyncActions);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(A11yUtilsAsyncActionsTest,
       SetAutofillSuggestionAvailability_DefersWhenLayoutIsDirty) {
  Resize(gfx::Size(800, 600), /*is_fullscreen=*/false);
  LoadHTML(
      "<div id='spacer' style='height: 5000px'></div><input id='input_id'>");
  blink::WebDocument document = GetMainFrame()->GetDocument();
  blink::WebAXContext ax_context(document, ui::kAXModeDefaultForTests);
  ExecuteJavaScriptForTests("window.scrollTo(0, 3000);");
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);
  ASSERT_EQ(3000, GetMainFrame()->GetScrollOffset().y());

  blink::WebInputElement element =
      document.GetElementById("input_id").To<blink::WebInputElement>();
  blink::WebAXObject ax_obj =
      blink::WebAXObject::FromWebNode(element, /*update_layout=*/false);
  ASSERT_FALSE(ax_obj.IsDetached());

  // Dirty layout: must defer without synchronously flushing layout (which would
  // clamp the scroll offset), and apply in the same CommitAXUpdates() pass once
  // layout cleans.
  ExecuteJavaScriptForTests(
      "document.getElementById('spacer').style.height = '10px';");
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kAutofillAvailable);

  EXPECT_EQ(3000, GetMainFrame()->GetScrollOffset().y());
  EXPECT_TRUE(blink::WebAXObject::IsDirty(document));

  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);
  EXPECT_EQ(0, GetMainFrame()->GetScrollOffset().y());
  EXPECT_TRUE(
      SerializeNode(ax_obj).HasState(ax::mojom::State::kAutofillAvailable));

  // Verify last-write-wins coalescing for rapid updates queued while layout is
  // dirty: kAutofillAvailable -> kAutocompleteAvailable -> kNoSuggestions.
  ExecuteJavaScriptForTests(
      "document.getElementById('spacer').style.height = '20px';");
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kAutofillAvailable);
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kAutocompleteAvailable);
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kNoSuggestions);
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);

  const ui::AXNodeData final_data = SerializeNode(ax_obj);
  EXPECT_FALSE(final_data.HasState(ax::mojom::State::kAutofillAvailable));
  EXPECT_FALSE(
      final_data.HasStringAttribute(ax::mojom::StringAttribute::kAutoComplete));
}

TEST_F(A11yUtilsAsyncActionsTest,
       SetAutofillSuggestionAvailability_RemovedOrHiddenBeforeLayoutClean) {
  LoadHTML(
      "<div id='spacer' style='height: 10px'></div>"
      "<input id='input_id'><input id='hidden_input'>");
  blink::WebDocument document = GetMainFrame()->GetDocument();
  blink::WebAXContext ax_context(document, ui::kAXModeDefaultForTests);
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);

  // Case 1: Input removed while update is queued, then re-inserted later.
  blink::WebInputElement element =
      document.GetElementById("input_id").To<blink::WebInputElement>();
  ExecuteJavaScriptForTests(
      "document.getElementById('spacer').style.height = '40px';");
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kAutofillAvailable);
  ExecuteJavaScriptForTests(
      "window.__saved = document.getElementById('input_id');"
      "window.__saved.remove();");
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);
  EXPECT_TRUE(blink::WebAXObject::FromWebNode(element, /*update_layout=*/false)
                  .IsDetached());

  ExecuteJavaScriptForTests("document.body.appendChild(window.__saved);");
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);
  blink::WebAXObject reinserted_ax =
      blink::WebAXObject::FromWebNode(element, /*update_layout=*/false);
  ASSERT_FALSE(reinserted_ax.IsDetached());
  EXPECT_FALSE(SerializeNode(reinserted_ax)
                   .HasState(ax::mojom::State::kAutofillAvailable));

  // Case 2: Input becomes display:none before update processes, then is shown
  // again later.
  blink::WebInputElement hidden_element =
      document.GetElementById("hidden_input").To<blink::WebInputElement>();
  ExecuteJavaScriptForTests(
      "document.getElementById('spacer').style.height = '60px';");
  SetAutofillSuggestionAvailability(
      hidden_element,
      mojom::AutofillSuggestionAvailability::kAutofillAvailable);
  ExecuteJavaScriptForTests(
      "document.getElementById('hidden_input').style.display = 'none';");
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);

  ExecuteJavaScriptForTests(
      "document.getElementById('hidden_input').style.display = 'block';");
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);
  blink::WebAXObject shown_ax =
      blink::WebAXObject::FromWebNode(hidden_element, /*update_layout=*/false);
  ASSERT_FALSE(shown_ax.IsDetached());
  EXPECT_FALSE(
      SerializeNode(shown_ax).HasState(ax::mojom::State::kAutofillAvailable));

  // Case 3: Availability is already applied cleanly, then the input is removed
  // and re-inserted (exercising the erase in Remove() with no pending update).
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kAutofillAvailable);
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);
  ASSERT_TRUE(SerializeNode(reinserted_ax)
                  .HasState(ax::mojom::State::kAutofillAvailable));
  ExecuteJavaScriptForTests(
      "window.__saved = document.getElementById('input_id');"
      "window.__saved.remove();");
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);
  ExecuteJavaScriptForTests("document.body.appendChild(window.__saved);");
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);
  blink::WebAXObject final_ax =
      blink::WebAXObject::FromWebNode(element, /*update_layout=*/false);
  ASSERT_FALSE(final_ax.IsDetached());
  EXPECT_FALSE(
      SerializeNode(final_ax).HasState(ax::mojom::State::kAutofillAvailable));
}

class A11yUtilsAsyncActionsDisabledTest : public content::RenderViewTest {
 public:
  A11yUtilsAsyncActionsDisabledTest() {
    feature_list_.InitAndDisableFeature(features::kAccessibilityAsyncActions);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(A11yUtilsAsyncActionsDisabledTest,
       SetAutofillSuggestionAvailability_KillSwitchFallsBackSynchronously) {
  Resize(gfx::Size(800, 600), /*is_fullscreen=*/false);
  LoadHTML(
      "<div id='spacer' style='height: 5000px'></div><input id='input_id'>");
  blink::WebDocument document = GetMainFrame()->GetDocument();
  blink::WebAXContext ax_context(document, ui::kAXModeDefaultForTests);
  ExecuteJavaScriptForTests("window.scrollTo(0, 3000);");
  FlushLayoutAndAX(GetWebFrameWidget(), ax_context);
  ASSERT_EQ(3000, GetMainFrame()->GetScrollOffset().y());

  blink::WebInputElement element =
      document.GetElementById("input_id").To<blink::WebInputElement>();
  blink::WebAXObject ax_obj =
      blink::WebAXObject::FromWebNode(element, /*update_layout=*/false);
  ASSERT_FALSE(ax_obj.IsDetached());

  ExecuteJavaScriptForTests(
      "document.getElementById('spacer').style.height = '10px';");
  SetAutofillSuggestionAvailability(
      element, mojom::AutofillSuggestionAvailability::kAutofillAvailable);
  // Synchronous fallback immediately flushes layout (clamping scroll offset),
  // unlike the deferred async path where scroll offset stays 3000.
  EXPECT_EQ(0, GetMainFrame()->GetScrollOffset().y());
  ax_context.UpdateAXForAllDocuments();
  EXPECT_TRUE(
      SerializeNode(ax_obj).HasState(ax::mojom::State::kAutofillAvailable));
}

}  // namespace autofill
