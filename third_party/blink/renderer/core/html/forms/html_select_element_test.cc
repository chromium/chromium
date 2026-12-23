// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/forms/html_select_element.h"

#include <memory>

#include "components/viz/common/surfaces/tracked_element_rects.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/css/css_default_style_sheets.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_group_data.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/forms/form_controller.h"
#include "third_party/blink/renderer/core/html/forms/html_button_element.h"
#include "third_party/blink/renderer/core/html/forms/html_form_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_opt_group_element.h"
#include "third_party/blink/renderer/core/html/forms/html_option_element.h"
#include "third_party/blink/renderer/core/html/forms/html_options_collection.h"
#include "third_party/blink/renderer/core/html/forms/html_selected_content_element.h"
#include "third_party/blink/renderer/core/html/forms/select_type.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_hr_element.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_theme.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_compositor.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

class HTMLSelectElementTest : public PageTestBase {
 protected:
  void SetUp() override;
  void TearDown() override;

  SelectType& GetSelectType(const HTMLSelectElement& select) {
    return *select.select_type_;
  }

  HTMLOptionElement* FirstSelectableOption(const HTMLSelectElement& select) {
    return GetSelectType(select).FirstSelectableOption();
  }
  HTMLOptionElement* LastSelectableOption(const HTMLSelectElement& select) {
    return GetSelectType(select).LastSelectableOption();
  }
  HTMLOptionElement* NextSelectableOption(const HTMLSelectElement& select,
                                          HTMLOptionElement* option) {
    return GetSelectType(select).NextSelectableOption(option);
  }
  HTMLOptionElement* PreviousSelectableOption(const HTMLSelectElement& select,
                                              HTMLOptionElement* option) {
    return GetSelectType(select).PreviousSelectableOption(option);
  }

  bool FirstSelectIsConnectedAfterSelectMultiple(const Vector<int>& indices) {
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    select->Focus();
    select->SelectMultipleOptions(indices);
    return select->isConnected();
  }

  String MenuListLabel() const {
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    return select->InnerElement().textContent();
  }

  bool HasDescendantsObserver(const HTMLSelectElement& select) const {
    return select.descendants_observer_ != nullptr;
  }
};

void HTMLSelectElementTest::SetUp() {
  PageTestBase::SetUp();
  GetDocument().SetMimeType(AtomicString("text/html"));
}

void HTMLSelectElementTest::TearDown() {
  PageTestBase::TearDown();
}

// Tests that HtmlSelectElement::SetAutofillValue() doesn't change the
// `user_has_edited_the_field_` attribute of the field.
TEST_F(HTMLSelectElementTest, SetAutofillValuePreservesEditedState) {
  SetHtmlInnerHTML(
      "<!DOCTYPE HTML><select id='sel'>"
      "<option value='111' selected>111</option>"
      "<option value='222'>222</option></select>");
  HTMLSelectElement* select = To<HTMLSelectElement>(GetElementById("sel"));

  select->ClearUserHasEditedTheField();
  select->SetAutofillValue("222", WebAutofillState::kAutofilled);
  EXPECT_EQ(select->UserHasEditedTheField(), false);

  select->SetUserHasEditedTheField();
  select->SetAutofillValue("111", WebAutofillState::kAutofilled);
  EXPECT_EQ(select->UserHasEditedTheField(), true);
}

// A non-HTML element or a nested <select> that ends an <optgroup> must not
// leave the optgroup "open", or later sibling <optgroup>s are treated as
// nested and their <option>s are dropped from the list items. A nested
// <optgroup> that follows such an element must still be ignored.
TEST_F(HTMLSelectElementTest,
       ListItemsAfterOptGroupsEndingWithSvgAndNestedSelect) {
  SetHtmlInnerHTML(
      "<!DOCTYPE HTML><select id='sel'>"
      "<optgroup id='g1'><option id='a'>a</option></optgroup>"
      "<optgroup id='g2'><option id='b'>b</option></optgroup>"
      "<optgroup id='g3'><option id='c'>c</option></optgroup>"
      "<optgroup id='g4'><option id='d'>d</option></optgroup>"
      "<optgroup id='g5'><option id='e'>e</option></optgroup>"
      "</select>");
  auto* select = To<HTMLSelectElement>(GetElementById("sel"));
  auto create_svg = [&]() {
    return GetDocument().createElementNS(
        svg_names::kNamespaceURI, AtomicString("g"), ASSERT_NO_EXCEPTION);
  };
  auto create_select = [&]() {
    return GetDocument().CreateElementForBinding(AtomicString("select"));
  };
  auto create_nested_optgroup = [&]() {
    Element* optgroup =
        GetDocument().CreateElementForBinding(AtomicString("optgroup"));
    optgroup->AppendChild(
        GetDocument().CreateElementForBinding(AtomicString("option")));
    return optgroup;
  };
  // The foreign element is the last child of the <optgroup>.
  GetElementById("g1")->AppendChild(create_svg());
  GetElementById("g2")->AppendChild(create_select());
  // The foreign element is followed by a nested <optgroup>.
  GetElementById("g4")->AppendChild(create_svg());
  GetElementById("g4")->AppendChild(create_nested_optgroup());
  GetElementById("g5")->AppendChild(create_select());
  GetElementById("g5")->AppendChild(create_nested_optgroup());

  const auto& items = select->GetListItems();
  ASSERT_EQ(10u, items.size());
  EXPECT_EQ(GetElementById("g1"), items[0]);
  EXPECT_EQ(GetElementById("a"), items[1]);
  EXPECT_EQ(GetElementById("g2"), items[2]);
  EXPECT_EQ(GetElementById("b"), items[3]);
  EXPECT_EQ(GetElementById("g3"), items[4]);
  EXPECT_EQ(GetElementById("c"), items[5]);
  EXPECT_EQ(GetElementById("g4"), items[6]);
  EXPECT_EQ(GetElementById("d"), items[7]);
  EXPECT_EQ(GetElementById("g5"), items[8]);
  EXPECT_EQ(GetElementById("e"), items[9]);
}

TEST_F(HTMLSelectElementTest, ListBoxSuggestedOptionScrollTargetGroup) {
  StringBuilder html;
  html.Append(
      "<!DOCTYPE HTML>"
      "<style>nav { scroll-target-group: auto }</style>"
      "<select id='sel' size='4'>");
  for (int i = 0; i < 20; ++i) {
    FormatTo(html, "<option id='o{}' value='v{}'>o{}</option>", i, i, i);
  }
  html.Append("</select><nav id='nav'>");
  for (int i = 0; i < 20; ++i) {
    FormatTo(html, "<a id='a{}' href='#o{}'></a>", i, i);
  }
  html.Append("</nav>");
  SetHtmlInnerHTML(html.Utf8());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  auto* select = To<HTMLSelectElement>(GetElementById("sel"));
  Element* nav = GetElementById("nav");
  Element* first_anchor = GetElementById("a0");
  ScrollMarkerGroupData* group = nav->GetScrollTargetGroupData();
  ASSERT_TRUE(group);
  ASSERT_EQ(group->Selected(), first_anchor);

  // Setting the suggested option displays a popover preview overlay without
  // scrolling the listbox, so the selected scroll marker is unchanged.
  select->SetSuggestedValue("v15");
  ASSERT_TRUE(select->IsPreviewed());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(group->Selected(), first_anchor);

  // Once the suggestion is cleared and a value is committed, the selected
  // option is scrolled into view and the scroll marker tracks it.
  select->setValueForBinding("v15");
  ASSERT_FALSE(select->IsPreviewed());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NE(group->Selected(), first_anchor);
}

TEST_F(HTMLSelectElementTest,
       ListBoxAutofillPreviewDoesNotScrollOrResetScroll) {
  StringBuilder html;
  html.Append("<!DOCTYPE HTML><select id='sel' size='4'>");
  for (int i = 0; i < 20; ++i) {
    FormatTo(html, "<option id='o{}' value='v{}'>option {}</option>", i, i, i);
  }
  html.Append("</select>");
  SetHtmlInnerHTML(html.Utf8());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  auto* select = To<HTMLSelectElement>(GetElementById("sel"));

  // When enabled, listbox supports implicit anchor for autofill popover.
  EXPECT_TRUE(select->MayBeImplicitAnchor());

  // 1. Initial preview does not scroll the listbox.
  EXPECT_EQ(0.0, select->scrollTop());
  select->SetSuggestedValue("v15");
  ASSERT_TRUE(select->IsPreviewed());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(0.0, select->scrollTop());

  // 2. Clear preview.
  select->SetSuggestedValue("");
  ASSERT_FALSE(select->IsPreviewed());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(0.0, select->scrollTop());

  // 3. User scrolls the listbox.
  select->setScrollTop(50);
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  double scrolled_top = select->scrollTop();
  EXPECT_GT(scrolled_top, 0.0);

  // 4. Setting a suggested value does not alter the listbox scroll position or
  // mask scrollTop().
  select->SetSuggestedValue("v15");
  ASSERT_TRUE(select->IsPreviewed());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(scrolled_top, select->scrollTop());

  // 5. Clearing the suggested value preserves the user's scroll position.
  select->SetSuggestedValue("");
  ASSERT_FALSE(select->IsPreviewed());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(scrolled_top, select->scrollTop());
}

TEST_F(HTMLSelectElementTest,
       ListBoxAutofillPreviewPreservesGeometryAndOverflow) {
  StringBuilder html;
  html.Append("<!DOCTYPE HTML><select id='sel' size='4'>");
  for (int i = 0; i < 20; ++i) {
    FormatTo(html, "<option id='o{}' value='v{}'>option {}</option>", i, i, i);
  }
  html.Append("</select>");
  SetHtmlInnerHTML(html.Utf8());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  auto* select = To<HTMLSelectElement>(GetElementById("sel"));
  int initial_client_width = select->clientWidth();
  EXPECT_GT(initial_client_width, 0);

  auto* scrollable_area = select->GetLayoutBox()->GetScrollableArea();
  ASSERT_NE(nullptr, scrollable_area);
  EXPECT_TRUE(scrollable_area->HasVerticalScrollbar());
  EXPECT_NE(nullptr, scrollable_area->VerticalScrollbar());
  EXPECT_GT(scrollable_area->MaximumScrollOffset().y(), 0);

  select->SetSuggestedValue("v15");
  ASSERT_TRUE(select->IsPreviewed());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  // Scrollbar and clientWidth should remain invariant when autofill preview is
  // shown.
  EXPECT_TRUE(scrollable_area->HasVerticalScrollbar());
  EXPECT_NE(nullptr, scrollable_area->VerticalScrollbar());
  EXPECT_GT(scrollable_area->MaximumScrollOffset().y(), 0);
  EXPECT_EQ(initial_client_width, select->clientWidth());

  // Clearing the suggested value should preserve scrollbars and clientWidth.
  select->SetSuggestedValue("");
  ASSERT_FALSE(select->IsPreviewed());
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(scrollable_area->HasVerticalScrollbar());
  EXPECT_NE(nullptr, scrollable_area->VerticalScrollbar());
  EXPECT_EQ(initial_client_width, select->clientWidth());
}

TEST_F(HTMLSelectElementTest,
       OptionRemovalClearsSuggestedOptionUnconditionally) {
  SetHtmlInnerHTML(R"HTML(
    <!DOCTYPE HTML>
    <select id='sel' size='4'>
      <option id='o0' value='v0'>o0</option>
      <option id='o1' value='v1'>o1</option>
      <option id='o2' value='v2'>o2</option>
    </select>
  )HTML");
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  auto* select = To<HTMLSelectElement>(GetElementById("sel"));
  auto* opt0 = To<HTMLOptionElement>(GetElementById("o0"));

  select->SetSuggestedValue("v2");
  ASSERT_TRUE(select->IsPreviewed());
  EXPECT_EQ("v2", select->SuggestedValue());
  EXPECT_TRUE(select->matches(AtomicString(":autofill"), ASSERT_NO_EXCEPTION));

  // Removing a non-previewed option must still tear down the autofill preview
  // so that page scripts cannot probe which option is previewed by removing
  // options one by one and observing when :autofill stops matching.
  opt0->remove();
  EXPECT_FALSE(select->IsPreviewed());
  EXPECT_EQ("", select->SuggestedValue());
  EXPECT_FALSE(select->matches(AtomicString(":autofill"), ASSERT_NO_EXCEPTION));
}

// Tests that removing an option also ends a preview without a suggested
// option, e.g. if the previewed value matches none of the options. Otherwise,
// page scripts could learn whether the previewed value is one of the options by
// removing an option and observing whether `:autofill` stops matching.
TEST_F(HTMLSelectElementTest,
       OptionRemovalClearsPreviewWithoutSuggestedOption) {
  SetHtmlInnerHTML(R"HTML(
    <!DOCTYPE HTML>
    <select id='sel'>
      <option id='o0' value='v0' selected>o0</option>
      <option id='o1' value='v1'>o1</option>
    </select>
  )HTML");
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  auto* select = To<HTMLSelectElement>(GetElementById("sel"));
  auto* opt1 = To<HTMLOptionElement>(GetElementById("o1"));
  auto* preview = select->GetAutofillPreviewElement();
  ASSERT_TRUE(preview);

  // This is what Autofill does when the previewed value matches no option.
  select->SetSuggestedValue("not-an-option");
  select->SetAutofillState(WebAutofillState::kPreviewed);
  ASSERT_TRUE(select->IsPreviewed());
  ASSERT_TRUE(select->SuggestedValue().empty());
  ASSERT_TRUE(select->matches(AtomicString(":autofill"), ASSERT_NO_EXCEPTION));
  // No option matches, so no preview popover is shown.
  ASSERT_FALSE(preview->popoverOpen());

  // Remove an option that isn't selected, since removing the selected option
  // ends the preview anyway.
  ASSERT_FALSE(opt1->Selected());
  opt1->remove();
  EXPECT_FALSE(select->IsPreviewed());
  EXPECT_FALSE(select->matches(AtomicString(":autofill"), ASSERT_NO_EXCEPTION));
  EXPECT_FALSE(preview->popoverOpen());
}

TEST_F(HTMLSelectElementTest,
       ListBoxAutofillPreviewClearedWithoutLayoutObject) {
  ScopedSelectAutofillPreviewAlwaysHideForTest scoped_feature(true);
  SetHtmlInnerHTML(R"HTML(
    <!DOCTYPE HTML>
    <select id='sel' size='4'>
      <option value='v0' selected>Option Zero</option>
      <option value='v1'>Option One</option>
    </select>
  )HTML");
  test::RunPendingTasks();
  UpdateAllLifecyclePhasesForTest();

  auto* select = To<HTMLSelectElement>(GetElementById("sel"));
  auto* preview = select->GetAutofillPreviewElement();
  ASSERT_TRUE(preview);

  select->SetSuggestedValue("v1");
  ASSERT_TRUE(select->IsPreviewed());
  EXPECT_TRUE(preview->popoverOpen());
  EXPECT_EQ("Option One", preview->textContent());

  // Clearing the preview while the listbox has no layout object must still
  // hide the preview popover. Otherwise the popover keeps showing the
  // previewed label after the autofill state was reset.
  select->SetInlineStyleProperty(CSSPropertyID::kDisplay, CSSValueID::kNone);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(select->GetLayoutObject());

  select->setSelectedIndex(select->selectedIndex());
  EXPECT_FALSE(select->IsPreviewed());
  EXPECT_EQ("", select->SuggestedValue());
  EXPECT_FALSE(preview->popoverOpen());
  EXPECT_EQ("", preview->textContent());

  select->RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(select->GetLayoutObject());
  EXPECT_FALSE(select->IsPreviewed());
  EXPECT_FALSE(preview->popoverOpen());
  EXPECT_EQ("", preview->textContent());

  // Previewing while the listbox has no layout object keeps state and popover
  // in sync, and the preview is shown once the listbox is displayed again.
  select->SetInlineStyleProperty(CSSPropertyID::kDisplay, CSSValueID::kNone);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_FALSE(select->GetLayoutObject());

  select->SetSuggestedValue("v1");
  EXPECT_TRUE(select->IsPreviewed());
  EXPECT_TRUE(preview->popoverOpen());
  EXPECT_EQ("Option One", preview->textContent());

  select->RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(select->IsPreviewed());
  EXPECT_TRUE(preview->popoverOpen());
  EXPECT_EQ("Option One", preview->textContent());
}

TEST_F(HTMLSelectElementTest, SaveRestoreSelectSingleFormControlState) {
  SetHtmlInnerHTML(
      "<!DOCTYPE HTML><select id='sel'>"
      "<option value='111' id='0'>111</option>"
      "<option value='222'>222</option>"
      "<option value='111' selected id='2'>!666</option>"
      "<option value='999'>999</option></select>");
  Element* element = GetElementById("sel");
  auto* opt0 = To<HTMLOptionElement>(GetElementById("0"));
  auto* opt2 = To<HTMLOptionElement>(GetElementById("2"));

  // Save the select element state, and then restore again.
  // Test passes if the restored state is not changed.
  EXPECT_EQ(2, To<HTMLSelectElement>(element)->selectedIndex());
  EXPECT_FALSE(opt0->Selected());
  EXPECT_TRUE(opt2->Selected());
  HTMLFormControlElementWithState* select = To<HTMLSelectElement>(element);
  FormControlState select_state = select->SaveFormControlState();
  EXPECT_EQ(2U, select_state.ValueSize());

  // Clear the selected state, to be restored by restoreFormControlState.
  To<HTMLSelectElement>(select)->setSelectedIndex(-1);
  ASSERT_FALSE(opt2->Selected());

  // Restore
  select->RestoreFormControlState(select_state);
  EXPECT_EQ(2, To<HTMLSelectElement>(element)->selectedIndex());
  EXPECT_FALSE(opt0->Selected());
  EXPECT_TRUE(opt2->Selected());
  EXPECT_EQ("!666",
            To<HTMLSelectElement>(element)->InnerElement().textContent());
}

TEST_F(HTMLSelectElementTest, SaveRestoreSelectMultipleFormControlState) {
  SetHtmlInnerHTML(
      "<!DOCTYPE HTML><select id='sel' multiple>"
      "<option value='111' id='0'>111</option>"
      "<option value='222'>222</option>"
      "<option value='111' selected id='2'>!666</option>"
      "<option value='999' selected id='3'>999</option></select>");

  auto* opt0 = To<HTMLOptionElement>(GetElementById("0"));
  auto* opt2 = To<HTMLOptionElement>(GetElementById("2"));
  auto* opt3 = To<HTMLOptionElement>(GetElementById("3"));

  // Save the select element state, and then restore again.
  // Test passes if the selected options are not changed.
  EXPECT_FALSE(opt0->Selected());
  EXPECT_TRUE(opt2->Selected());
  EXPECT_TRUE(opt3->Selected());
  HTMLFormControlElementWithState* select =
      To<HTMLSelectElement>(GetElementById("sel"));
  FormControlState select_state = select->SaveFormControlState();
  EXPECT_EQ(4U, select_state.ValueSize());

  // Clear the selected state, to be restored by restoreFormControlState.
  opt2->SetSelected(false);
  opt3->SetSelected(false);
  ASSERT_FALSE(opt2->Selected());
  ASSERT_FALSE(opt3->Selected());

  // Restore
  select->RestoreFormControlState(select_state);
  EXPECT_FALSE(opt0->Selected());
  EXPECT_TRUE(opt2->Selected());
  EXPECT_TRUE(opt3->Selected());
}

TEST_F(HTMLSelectElementTest, RestoreUnmatchedFormControlState) {
  // We had a bug that SelectedOption() and last_on_change_option_ were
  // mismatched in OptionToBeShown(). It happened when
  // RestoreFormControlState() couldn't find matched OPTIONs.
  // crbug.com/627833.

  SetHtmlInnerHTML(R"HTML(
    <select id='sel'>
    <option id='1' selected>Default</option>
    <option id='2'>222</option>
    </select>
  )HTML");
  Element* element = GetElementById("sel");
  auto* opt2 = To<HTMLOptionElement>(GetElementById("2"));

  To<HTMLSelectElement>(element)->setSelectedIndex(1);
  // Save the current state.
  HTMLFormControlElementWithState* select = To<HTMLSelectElement>(element);
  FormControlState select_state = select->SaveFormControlState();
  EXPECT_EQ(2U, select_state.ValueSize());

  // Reset the status.
  select->Reset();
  ASSERT_FALSE(opt2->Selected());
  element->RemoveChild(opt2);

  // Restore
  select->RestoreFormControlState(select_state);
  EXPECT_EQ(0, To<HTMLSelectElement>(element)->selectedIndex());
  EXPECT_EQ(GetElementById("1"),
            To<HTMLSelectElement>(element)->OptionToBeShown());
}

TEST_F(HTMLSelectElementTest, VisibleBoundsInLocalRoot) {
  SetHtmlInnerHTML(
      "<select style='position:fixed; top:12.3px; height:24px; "
      "-webkit-appearance:none;'><option>o1</select>");
  auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
  ASSERT_NE(select, nullptr);
  gfx::Rect bounds = select->VisibleBoundsInLocalRoot();
  EXPECT_EQ(24, bounds.height());
}

TEST_F(HTMLSelectElementTest, PopupIsVisible) {
  SetHtmlInnerHTML("<select><option>o1</option></select>");
  auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
  ASSERT_NE(select, nullptr);
  EXPECT_FALSE(select->PopupIsVisible());
  select->ShowPopup();
  EXPECT_TRUE(select->PopupIsVisible());
  GetDocument().Shutdown();
  EXPECT_FALSE(select->PopupIsVisible());
}

// crbug.com/40774159: while the native popup is showing, hover updates on
// the owner document must not clear the select's :hover state. Otherwise the
// hover style flickers depending on whether the mouse re-enters the popup
// window or the owner window.
TEST_F(HTMLSelectElementTest, KeepsHoverWhileNativePopupIsVisible) {
  SetHtmlInnerHTML("<select><option>o1</option></select>");
  auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
  ASSERT_NE(select, nullptr);

  // Simulate the mouse hovering the select.
  GetDocument().UpdateHoverActiveState(/*is_active=*/false,
                                       /*update_active_chain=*/true, select);
  EXPECT_TRUE(select->IsHovered());

  select->ShowPopup();
  ASSERT_TRUE(select->PopupIsVisible());

  // The mouse moves off the select (over the owner window next to the popup).
  GetDocument().UpdateHoverActiveState(/*is_active=*/false,
                                       /*update_active_chain=*/true,
                                       GetDocument().body());
  EXPECT_TRUE(select->IsHovered());

  // Once the popup hides, the hover state re-syncs with the document's hover
  // chain, which no longer contains the select.
  select->PopupDidHide();
  EXPECT_FALSE(select->PopupIsVisible());
  EXPECT_FALSE(select->IsHovered());
}

TEST_F(HTMLSelectElementTest, FirstSelectableOption) {
  {
    SetHtmlInnerHTML("<select></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ(nullptr, FirstSelectableOption(*select));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><option id=o2></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o1", FirstSelectableOption(*select)->FastGetAttribute(
                        html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1 disabled></option><option "
        "id=o2></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o2", FirstSelectableOption(*select)->FastGetAttribute(
                        html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1 style='display:none'></option><option "
        "id=o2></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o2", FirstSelectableOption(*select)->FastGetAttribute(
                        html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><optgroup><option id=o1></option><option "
        "id=o2></option></optgroup></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o1", FirstSelectableOption(*select)->FastGetAttribute(
                        html_names::kIdAttr));
  }
}

TEST_F(HTMLSelectElementTest, LastSelectableOption) {
  {
    SetHtmlInnerHTML("<select></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ(nullptr, LastSelectableOption(*select));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><option id=o2></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o2", LastSelectableOption(*select)->FastGetAttribute(
                        html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><option id=o2 "
        "disabled></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o1", LastSelectableOption(*select)->FastGetAttribute(
                        html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><option id=o2 "
        "style='display:none'></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o1", LastSelectableOption(*select)->FastGetAttribute(
                        html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><optgroup><option id=o1></option><option "
        "id=o2></option></optgroup></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o2", LastSelectableOption(*select)->FastGetAttribute(
                        html_names::kIdAttr));
  }
}

TEST_F(HTMLSelectElementTest, NextSelectableOption) {
  {
    SetHtmlInnerHTML("<select></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ(nullptr, NextSelectableOption(*select, nullptr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><option id=o2></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o1", NextSelectableOption(*select, nullptr)
                        ->FastGetAttribute(html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1 disabled></option><option "
        "id=o2></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o2", NextSelectableOption(*select, nullptr)
                        ->FastGetAttribute(html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1 style='display:none'></option><option "
        "id=o2></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o2", NextSelectableOption(*select, nullptr)
                        ->FastGetAttribute(html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><optgroup><option id=o1></option><option "
        "id=o2></option></optgroup></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o1", NextSelectableOption(*select, nullptr)
                        ->FastGetAttribute(html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><option id=o2></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    auto* option = To<HTMLOptionElement>(GetElementById("o1"));
    EXPECT_EQ("o2", NextSelectableOption(*select, option)
                        ->FastGetAttribute(html_names::kIdAttr));

    EXPECT_EQ(nullptr,
              NextSelectableOption(
                  *select, To<HTMLOptionElement>(GetElementById("o2"))));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><optgroup><option "
        "id=o2></option></optgroup></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    auto* option = To<HTMLOptionElement>(GetElementById("o1"));
    EXPECT_EQ("o2", NextSelectableOption(*select, option)
                        ->FastGetAttribute(html_names::kIdAttr));
  }
}

TEST_F(HTMLSelectElementTest, PreviousSelectableOption) {
  {
    SetHtmlInnerHTML("<select></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ(nullptr, PreviousSelectableOption(*select, nullptr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><option id=o2></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o2", PreviousSelectableOption(*select, nullptr)
                        ->FastGetAttribute(html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><option id=o2 "
        "disabled></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o1", PreviousSelectableOption(*select, nullptr)
                        ->FastGetAttribute(html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><option id=o2 "
        "style='display:none'></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o1", PreviousSelectableOption(*select, nullptr)
                        ->FastGetAttribute(html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><optgroup><option id=o1></option><option "
        "id=o2></option></optgroup></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    EXPECT_EQ("o2", PreviousSelectableOption(*select, nullptr)
                        ->FastGetAttribute(html_names::kIdAttr));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><option id=o2></option></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    auto* option = To<HTMLOptionElement>(GetElementById("o2"));
    EXPECT_EQ("o1", PreviousSelectableOption(*select, option)
                        ->FastGetAttribute(html_names::kIdAttr));

    EXPECT_EQ(nullptr,
              PreviousSelectableOption(
                  *select, To<HTMLOptionElement>(GetElementById("o1"))));
  }
  {
    SetHtmlInnerHTML(
        "<select><option id=o1></option><optgroup><option "
        "id=o2></option></optgroup></select>");
    auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
    auto* option = To<HTMLOptionElement>(GetElementById("o2"));
    EXPECT_EQ("o1", PreviousSelectableOption(*select, option)
                        ->FastGetAttribute(html_names::kIdAttr));
  }
}

TEST_F(HTMLSelectElementTest, ActiveSelectionEndAfterOptionRemoval) {
  SetHtmlInnerHTML(
      "<select size=4>"
      "<optgroup><option selected>o1</option></optgroup></select>");
  auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
  // ActiveSelectionEnd*() work only in the listbox mode, which Android
  // doesn't have.
  if (select->UsesMenuList())
    return;
  auto* option = To<HTMLOptionElement>(select->firstChild()->firstChild());
  EXPECT_EQ(1, select->ActiveSelectionEndListIndex());
  select->firstChild()->removeChild(option);
  EXPECT_EQ(-1, select->ActiveSelectionEndListIndex());
  select->AppendChild(option);
  EXPECT_EQ(1, select->ActiveSelectionEndListIndex());
}

TEST_F(HTMLSelectElementTest, DefaultToolTip) {
  SetHtmlInnerHTML(
      "<select size=4><option value="
      ">Placeholder</option><optgroup><option>o2</option></optgroup></select>");
  auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
  auto* option = To<Element>(select->firstChild());
  auto* optgroup = To<Element>(option->nextSibling());

  EXPECT_EQ(String(), select->DefaultToolTip())
      << "defaultToolTip for SELECT without FORM and without required "
         "attribute should return null string.";
  EXPECT_EQ(select->DefaultToolTip(), option->DefaultToolTip());
  EXPECT_EQ(select->DefaultToolTip(), optgroup->DefaultToolTip());

  select->SetBooleanAttribute(html_names::kRequiredAttr, true);
  EXPECT_EQ("<<ValidationValueMissingForSelect>>", select->DefaultToolTip())
      << "defaultToolTip for SELECT without FORM and with required attribute "
         "should return a valueMissing message.";
  EXPECT_EQ(select->DefaultToolTip(), option->DefaultToolTip());
  EXPECT_EQ(select->DefaultToolTip(), optgroup->DefaultToolTip());

  auto* form = MakeGarbageCollected<HTMLFormElement>(GetDocument());
  GetDocument().body()->AppendChild(form);
  form->AppendChild(select);
  EXPECT_EQ("<<ValidationValueMissingForSelect>>", select->DefaultToolTip())
      << "defaultToolTip for SELECT with FORM and required attribute should "
         "return a valueMissing message.";
  EXPECT_EQ(select->DefaultToolTip(), option->DefaultToolTip());
  EXPECT_EQ(select->DefaultToolTip(), optgroup->DefaultToolTip());

  form->SetBooleanAttribute(html_names::kNovalidateAttr, true);
  EXPECT_EQ(String(), select->DefaultToolTip())
      << "defaultToolTip for SELECT with FORM[novalidate] and required "
         "attribute should return null string.";
  EXPECT_EQ(select->DefaultToolTip(), option->DefaultToolTip());
  EXPECT_EQ(select->DefaultToolTip(), optgroup->DefaultToolTip());

  option->remove();
  optgroup->remove();
  EXPECT_EQ(String(), option->DefaultToolTip());
  EXPECT_EQ(String(), optgroup->DefaultToolTip());
}

TEST_F(HTMLSelectElementTest, SetRecalcListItemsByOptgroupRemoval) {
  SetHtmlInnerHTML(
      "<select><optgroup><option>sub1</option><option>sub2</option></"
      "optgroup></select>");
  auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
  select->SetInnerHTMLWithoutTrustedTypes("");
  // PASS if SetInnerHTMLWithoutTrustedTypes didn't have a check failure.
}

TEST_F(HTMLSelectElementTest, ScrollToOptionAfterLayoutCrash) {
  // crbug.com/737447
  // This test passes if no crash.
  SetHtmlInnerHTML(R"HTML(
    <style>*:checked { position:fixed; }</style>
    <select multiple><<option>o1</option><option
    selected>o2</option></select>
  )HTML");
}

TEST_F(HTMLSelectElementTest, CrashOnAttachingMenuList) {
  // crbug.com/1044834
  // This test passes if no crash.
  SetHtmlInnerHTML("<select><option selected style='direction:rtl'>o1");
  GetDocument().UpdateStyleAndLayoutTree();
  auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
  ASSERT_TRUE(select->GetLayoutObject());

  // Detach LayoutMenuList.
  select->setAttribute(html_names::kStyleAttr, AtomicString("display:none;"));
  GetDocument().UpdateStyleAndLayoutTree();
  ASSERT_FALSE(select->GetLayoutObject());

  // Attach LayoutMenuList again.  It triggered null-dereference in
  // LayoutMenuList::AdjustInnerStyle().
  select->removeAttribute(html_names::kStyleAttr);
  GetDocument().UpdateStyleAndLayoutTree();
  ASSERT_TRUE(select->GetLayoutObject());
}

TEST_F(HTMLSelectElementTest, CrashOnAttachingMenuList2) {
  // crbug.com/1065125
  // This test passes if no crash.
  SetHtmlInnerHTML("<select><optgroup><option>o1</select>");
  auto* select = To<HTMLSelectElement>(GetDocument().body()->firstChild());
  select->setTextContent("foo");

  // Detach LayoutObject.
  select->setAttribute(html_names::kStyleAttr, AtomicString("display:none;"));
  GetDocument().UpdateStyleAndLayoutTree();

  // Attach LayoutObject.  It triggered a DCHECK failure in
  // MenuListSelectType::OptionToBeShown()
  select->removeAttribute(html_names::kStyleAttr);
  GetDocument().UpdateStyleAndLayoutTree();
}

TEST_F(HTMLSelectElementTest, SlotAssignmentRecalcDuringOptionRemoval) {
  // crbug.com/1056094
  // This test passes if no CHECK failure about IsSlotAssignmentRecalcForbidden.
  SetHtmlInnerHTML("<div dir=auto><select><option>option0");
  auto* select = GetDocument().body()->firstChild()->firstChild();
  auto* option = select->firstChild();
  select->appendChild(option);
  option->remove();
}

// crbug.com/1060039
TEST_F(HTMLSelectElementTest, SelectMultipleOptions) {
  GetDocument().GetSettings()->SetScriptEnabled(true);

  // Select the same set of options.
  {
    SetHtmlInnerHTML(
        "<select multiple size=1 onchange='this.remove();'>"
        "<option>o0</option><option>o1</option></select>");
    EXPECT_TRUE(FirstSelectIsConnectedAfterSelectMultiple(Vector<int>{}))
        << "Onchange handler should not be executed.";
  }
  {
    SetHtmlInnerHTML(
        "<select multiple size=1 onchange='this.remove();'>"
        "<option>o0</option><option selected>o1</option></select>");
    EXPECT_TRUE(FirstSelectIsConnectedAfterSelectMultiple(Vector<int>{1}))
        << "Onchange handler should not be executed.";
  }

  // 0 old selected options -> 1+ selected options
  {
    SetHtmlInnerHTML(
        "<select multiple size=1 onchange='this.remove();'>"
        "<option>o0</option><option>o1</option></select>");
    EXPECT_FALSE(FirstSelectIsConnectedAfterSelectMultiple(Vector<int>{0}))
        << "Onchange handler should be executed.";
  }

  // 1+ old selected options -> more selected options
  {
    SetHtmlInnerHTML(
        "<select multiple size=1 onchange='this.remove();'>"
        "<option>o0</option><option selected>o1</option></select>");
    EXPECT_FALSE(FirstSelectIsConnectedAfterSelectMultiple(Vector<int>{0, 1}))
        << "Onchange handler should be executed.";
  }

  // 1+ old selected options -> 0 selected options
  {
    SetHtmlInnerHTML(
        "<select multiple size=1 onchange='this.remove();'>"
        "<option>o0</option><option selected>o1</option></select>");
    EXPECT_FALSE(FirstSelectIsConnectedAfterSelectMultiple(Vector<int>{}))
        << "Onchange handler should be executed.";
  }

  // Multiple old selected options -> less selected options
  {
    SetHtmlInnerHTML(
        "<select multiple size=1 onchange='this.remove();'>"
        "<option selected>o0</option><option selected>o1</option></select>");
    EXPECT_FALSE(FirstSelectIsConnectedAfterSelectMultiple(Vector<int>{1}))
        << "Onchange handler should be executed.";
  }

  // Check if the label is correctly updated.
  {
    SetHtmlInnerHTML(
        "<select multiple size=1>"
        "<option selected size=1>o0</option><option "
        "selected>o1</option></select>");
    EXPECT_EQ("2 selected", MenuListLabel());
    EXPECT_TRUE(FirstSelectIsConnectedAfterSelectMultiple(Vector<int>{1}));
    EXPECT_EQ("o1", MenuListLabel());
  }

  // 0 old selected options -> 1+ selected options (size attribute != 1)
  {
    SetHtmlInnerHTML(
        "<select multiple onchange='this.remove();'>"
        "<option>o0</option><option>o1</option></select>");
    EXPECT_FALSE(FirstSelectIsConnectedAfterSelectMultiple(Vector<int>{0}))
        << "Onchange handler should be executed.";
  }
}

TEST_F(HTMLSelectElementTest, IntrinsicInlineSizeOverflow) {
  // crbug.com/1068338
  // This test passes if UBSAN doesn't complain.
  SetHtmlInnerHTML(
      "<select style='word-spacing:1073741824em;'>"
      "<option>abc def</option></select>");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
}

TEST_F(HTMLSelectElementTest, AddingNotOwnedOption) {
  // crbug.com/1077556
  auto& doc = GetDocument();
  SetHtmlInnerHTML("<select>");
  auto* select = To<HTMLSelectElement>(doc.body()->firstChild());
  // Append <div><optgroup></optgroup></div> to the SELECT.
  // We can't do it with the HTML parser.
  auto* optgroup = doc.CreateRawElement(html_names::kOptgroupTag);
  select->appendChild(doc.CreateRawElement(html_names::kDivTag))
      ->appendChild(optgroup);
  optgroup->appendChild(doc.CreateRawElement(html_names::kOptionTag));
  // This test passes if the above appendChild() doesn't cause a DCHECK failure.
}

TEST_F(HTMLSelectElementTest, ChangeRenderingCrash) {
  SetHtmlInnerHTML(R"HTML(
    <select id="sel">
      <option id="opt"></option>
    </select>
  )HTML");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  // Make the option element the style recalc root.
  GetElementById("opt")->SetInlineStyleProperty(CSSPropertyID::kColor, "green");
  // Changing the size attribute changes the rendering. This should not trigger
  // a DCHECK failure updating the style recalc root.
  GetElementById("sel")->setAttribute(html_names::kSizeAttr, AtomicString("2"));
}

TEST_F(HTMLSelectElementTest, ChangeRenderingCrash2) {
  SetHtmlInnerHTML(R"HTML(
    <select id="sel">
      <optgroup id="grp">
        <option id="opt"></option>
      </optgroup>
    </select>
  )HTML");
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  // Make the select UA slot the style recalc root.
  GetElementById("opt")->SetInlineStyleProperty(CSSPropertyID::kColor, "green");
  GetElementById("grp")->SetInlineStyleProperty(CSSPropertyID::kColor, "green");
  // Changing the multiple attribute changes the rendering. This should not
  // trigger a DCHECK failure updating the style recalc root.
  GetElementById("sel")->setAttribute(html_names::kMultipleAttr,
                                      AtomicString("true"));
}

TEST_F(HTMLSelectElementTest, ChangeRenderingCrash3) {
  SetHtmlInnerHTML(R"HTML(
    <div id="host">
      <select id="select">
        <option></option>
      </select>
    </div>
    <div id="green">Green</div>
  )HTML");

  auto* host = GetElementById("host");
  auto* select = GetElementById("select");
  auto* green = GetElementById("green");

  // Make sure the select is outside the flat tree.
  host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Changing the select rendering should not clear the style recalc root set by
  // the color change on #green.
  green->SetInlineStyleProperty(CSSPropertyID::kColor, "green");
  select->setAttribute(html_names::kMultipleAttr, AtomicString("true"));

  EXPECT_TRUE(GetDocument().GetStyleEngine().NeedsStyleRecalc());
  EXPECT_TRUE(green->NeedsStyleRecalc());
}

TEST_F(HTMLSelectElementTest, ChangeRenderingSelectRoot) {
  // This test exercises the path in StyleEngine::ChangeRenderingForHTMLSelect()
  // where the select does not have a GetStyleRecalcParent().
  SetHtmlInnerHTML(R"HTML(
    <select id="sel">
      <option></option>
    </select>
  )HTML");

  auto* select = GetElementById("sel");

  // Make the select the root element.
  select->remove();
  GetDocument().documentElement()->remove();
  GetDocument().appendChild(select);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Changing the multiple attribute changes the rendering.
  select->setAttribute(html_names::kMultipleAttr, AtomicString("true"));
  EXPECT_TRUE(GetDocument().GetStyleEngine().NeedsStyleRecalc());
  EXPECT_TRUE(select->NeedsStyleRecalc());
}

TEST_F(HTMLSelectElementTest, GetListItems) {
  // Structure:
  // <select>
  //   <option id=one></option>
  //   <div>
  //     <option id=two></option>
  //   </div>
  //   <option id=three>
  //     <option id=four></option>
  //   </option>
  //   <hr>
  //     <option id=five></option>
  //   </hr>
  //   <optgroup id=groupone>
  //     <option id=six></option>
  //     <optgroup id=grouptwo>
  //       <option id=seven></option>
  //     </optgroup>
  //   </optgroup>
  // </select>
  auto* select = MakeGarbageCollected<HTMLSelectElement>(GetDocument());
  GetDocument().body()->appendChild(select);
  auto* one = MakeGarbageCollected<HTMLOptionElement>(GetDocument());
  select->appendChild(one);
  auto* div = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  select->appendChild(div);
  auto* two = MakeGarbageCollected<HTMLOptionElement>(GetDocument());
  div->appendChild(two);
  auto* three = MakeGarbageCollected<HTMLOptionElement>(GetDocument());
  select->appendChild(three);
  auto* four = MakeGarbageCollected<HTMLOptionElement>(GetDocument());
  three->appendChild(four);
  auto* hr = MakeGarbageCollected<HTMLHRElement>(GetDocument());
  select->appendChild(hr);
  auto* five = MakeGarbageCollected<HTMLOptionElement>(GetDocument());
  hr->appendChild(five);
  auto* groupone = MakeGarbageCollected<HTMLOptGroupElement>(GetDocument());
  select->appendChild(groupone);
  auto* six = MakeGarbageCollected<HTMLOptionElement>(GetDocument());
  groupone->appendChild(six);
  auto* grouptwo = MakeGarbageCollected<HTMLOptGroupElement>(GetDocument());
  groupone->appendChild(grouptwo);
  auto* seven = MakeGarbageCollected<HTMLOptionElement>(GetDocument());
  grouptwo->appendChild(seven);

  VectorOf<HTMLElement> expected_items({one, two, three, hr, groupone, six});
  VectorOf<HTMLElement> actual_items = select->GetListItems();
  EXPECT_EQ(expected_items, actual_items);
}

TEST_F(HTMLSelectElementTest, DialogModeDefault) {
  SetHtmlInnerHTML(R"HTML(
    <select id="target"></select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_FALSE(select->IsInDialogMode());
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kCustomizableSelectBadContentModel));
}

TEST_F(HTMLSelectElementTest, DialogModeBaseSelectDefault) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target"></select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_FALSE(select->IsInDialogMode());
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kCustomizableSelectBadContentModel));
}

TEST_F(HTMLSelectElementTest, DialogModeBaseSelectAllowedDescendant) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target">
      <option>A</option>
    </select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_FALSE(select->IsInDialogMode());
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kCustomizableSelectBadContentModel));
}

TEST_F(HTMLSelectElementTest, DialogModeBaseSelectButtonDescendant) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target">
      <button>button</button>
    </select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_FALSE(select->IsInDialogMode());
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kCustomizableSelectBadContentModel));
}

TEST_F(HTMLSelectElementTest, DialogModeBaseSelectButtonAndOption) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target">
      <button>button</button>
      <option>A</option>
    </select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_FALSE(select->IsInDialogMode());
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kCustomizableSelectBadContentModel));
}

TEST_F(HTMLSelectElementTest, DialogModeBaseSelectDisallowedButton) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target">
      <option>A</option>
      <button>button</button>
    </select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_TRUE(select->IsInDialogMode());
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kCustomizableSelectBadContentModel));
}

TEST_F(HTMLSelectElementTest,
       DialogModeBaseSelectDisallowedButtonWithinOption) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target">
      <option>
        <button>button</button>
      </option>
    </select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_TRUE(select->IsInDialogMode());
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kCustomizableSelectBadContentModel));
}

TEST_F(HTMLSelectElementTest, DialogModeBaseSelectDisallowedTabIndexElement) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target">
      <option>
        <span tabindex="1">..</span>
      </option>
    </select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_TRUE(select->IsInDialogMode());
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kCustomizableSelectBadContentModel));
}

TEST_F(HTMLSelectElementTest,
       DialogModeBaseSelectDisallowedContenteditableElement) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target">
      <option>
        <span contenteditable="true">..</span>
      </option>
    </select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_TRUE(select->IsInDialogMode());
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kCustomizableSelectBadContentModel));
}

TEST_F(HTMLSelectElementTest,
       DialogModeBaseSelectDisallowedInteractiveElement) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target">
      <details>details</details>
    </select>
  )HTML");

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_TRUE(select->IsInDialogMode());
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kCustomizableSelectBadContentModel));
}

namespace {
VectorOf<HTMLOptionElement> OptionListToVector(HTMLSelectElement* select) {
  VectorOf<HTMLOptionElement> options;
  for (auto& option : select->GetOptionList()) {
    options.push_back(option);
  }
  return options;
}

VectorOf<HTMLOptionElement> OptionCollectionToVector(
    HTMLSelectElement* select) {
  VectorOf<HTMLOptionElement> options;
  for (Element* option : *select->options()) {
    options.push_back(To<HTMLOptionElement>(option));
  }
  return options;
}

template <typename T>
T* CreateElement(Document& document, const String& id) {
  T* element = MakeGarbageCollected<T>(document);
  element->SetIdAttribute(AtomicString(id));
  return element;
}
}  // namespace

// Structure:
// <select id=parent_select>
//   <select id=child_select>
//     <option id=option>
//       (ignored) option, hr, optgroup
//     <hr id=hr>
//       (ignored) option, hr, optgroup
//     <optgroup id=optgroup>
//       <option id=optgroup_option>
//       <optgroup id=nested_optgroup>
//         (ignored) option, hr, optgroup
//     <div id=div>
//       <option id=div_option>
//       <hr id=div_hr>
//       <optgroup id=div_optgroup>
TEST_F(HTMLSelectElementTest, ListItemsNesting) {
  Document& document = GetDocument();

  auto* parent_select =
      CreateElement<HTMLSelectElement>(document, "parent_select");
  document.body()->appendChild(parent_select);
  auto* child_select =
      CreateElement<HTMLSelectElement>(document, "child_select");
  parent_select->appendChild(child_select);

  VectorOf<HTMLElement> list_items;
  VectorOf<HTMLOptionElement> options;

  auto check_selects = [&parent_select, &child_select, &list_items,
                        &options]() {
    VectorOf<HTMLElement> empty_list_items;
    VectorOf<HTMLOptionElement> empty_options;
    EXPECT_EQ(OptionListToVector(parent_select), empty_options);
    EXPECT_EQ(OptionCollectionToVector(parent_select), empty_options);
    EXPECT_EQ(parent_select->GetListItems(), empty_list_items);
    EXPECT_EQ(OptionListToVector(child_select), options);
    EXPECT_EQ(OptionCollectionToVector(child_select), options);
    EXPECT_EQ(child_select->GetListItems(), list_items);
  };

  auto add_ignored_list_items = [&check_selects,
                                 &document](HTMLElement* container) {
    container->appendChild(MakeGarbageCollected<HTMLOptionElement>(document));
    check_selects();
    container->appendChild(MakeGarbageCollected<HTMLOptGroupElement>(document));
    check_selects();
    container->appendChild(MakeGarbageCollected<HTMLHRElement>(document));
    check_selects();
  };

  auto* option = CreateElement<HTMLOptionElement>(document, "option");
  child_select->appendChild(option);
  list_items.push_back(option);
  options.push_back(option);
  check_selects();
  add_ignored_list_items(option);

  auto* hr = CreateElement<HTMLHRElement>(document, "hr");
  child_select->appendChild(hr);
  list_items.push_back(hr);
  check_selects();
  add_ignored_list_items(hr);

  auto* optgroup = CreateElement<HTMLOptGroupElement>(document, "optgroup");
  child_select->appendChild(optgroup);
  list_items.push_back(optgroup);
  check_selects();

  auto* optgroup_option =
      CreateElement<HTMLOptionElement>(document, "optgroup_option");
  optgroup->appendChild(optgroup_option);
  list_items.push_back(optgroup_option);
  options.push_back(optgroup_option);
  check_selects();

  auto* nested_optgroup =
      CreateElement<HTMLOptGroupElement>(document, "nested_optgroup");
  optgroup->appendChild(nested_optgroup);
  check_selects();
  add_ignored_list_items(nested_optgroup);

  auto* div = CreateElement<HTMLDivElement>(document, "div");
  child_select->appendChild(div);
  check_selects();

  auto* div_option = CreateElement<HTMLOptionElement>(document, "div_option");
  div->appendChild(div_option);
  list_items.push_back(div_option);
  options.push_back(div_option);
  check_selects();

  auto* div_hr = CreateElement<HTMLHRElement>(document, "div_hr");
  div->appendChild(div_hr);
  list_items.push_back(div_hr);
  check_selects();

  auto* div_optgroup =
      CreateElement<HTMLOptGroupElement>(document, "div_optgroup");
  div->appendChild(div_optgroup);
  list_items.push_back(div_optgroup);
  check_selects();
}

TEST_F(HTMLSelectElementTest, InnerElementOverflow) {
  SetHtmlInnerHTML(R"HTML(
    <!DOCTYPE html>
    <select id=select>
      <option>option</option>
    </select>
  )HTML");
  HTMLSelectElement* select = To<HTMLSelectElement>(GetElementById("select"));
  Element& inner_element = select->InnerElement();

  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_EQ(inner_element.GetComputedStyle()->OverflowX(), EOverflow::kClip);
  EXPECT_EQ(inner_element.GetComputedStyle()->OverflowY(), EOverflow::kVisible);

  select->SetInlineStyleProperty(CSSPropertyID::kTextOverflow,
                                 CSSValueID::kEllipsis);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_EQ(inner_element.GetComputedStyle()->OverflowX(), EOverflow::kClip);
  EXPECT_EQ(inner_element.GetComputedStyle()->OverflowY(), EOverflow::kVisible);

  select->SetInlineStyleProperty(CSSPropertyID::kWritingMode,
                                 CSSValueID::kVerticalRl);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_EQ(inner_element.GetComputedStyle()->OverflowX(), EOverflow::kVisible);
  EXPECT_EQ(inner_element.GetComputedStyle()->OverflowY(), EOverflow::kClip);
}

TEST_F(HTMLSelectElementTest, DescendantCounters) {
  CHECK(RuntimeEnabledFeatures::FilterableSelectEnabled());
  CHECK(RuntimeEnabledFeatures::InputInSelectEnabled());
  SetHtmlInnerHTML(R"HTML(
    <select id=select>
      <!-- <input id=c1> -->
      <div id=c2>
        <input>
      </div>
      <div id=c3>
        <input id=c3i>
        <option id=c3o>option</option>
      </div>
      <div id=c4>
        <input>
      </div>
      <option id=c5>option</option>
      <div id=c6></div>
    </select>
  )HTML");

  HTMLSelectElement* select = To<HTMLSelectElement>(GetElementById("select"));
  Element* c2 = GetElementById("c2");
  Element* c3 = GetElementById("c3");
  Element* c4 = GetElementById("c4");
  Element* c5 = GetElementById("c5");
  Element* c6 = GetElementById("c6");
  HTMLInputElement* c1 = MakeGarbageCollected<HTMLInputElement>(GetDocument());
  select->insertBefore(c1, c2);

  auto input_slot = [select]() {
    return select->GetShadowRoot()->getElementById(
        shadow_element_names::kSelectInput);
  };
  auto options_slot = [select]() {
    return select->GetShadowRoot()->getElementById(
        shadow_element_names::kSelectOptions);
  };

  EXPECT_FALSE(select->ChildrenDescendantCounts().Contains(c1));
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c2).num_options, 0);
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c2).num_inputs, 1);
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c3).num_options, 1);
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c3).num_inputs, 1);
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c4).num_options, 0);
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c4).num_inputs, 1);
  EXPECT_FALSE(select->ChildrenDescendantCounts().Contains(c5));
  EXPECT_FALSE(select->ChildrenDescendantCounts().Contains(c6));
  EXPECT_EQ(select->NumDescendantInputs(), 4);
  EXPECT_TRUE(!!input_slot());

  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(c1->AssignedSlot(), input_slot());
  EXPECT_EQ(c2->AssignedSlot(), input_slot());
  EXPECT_EQ(c3->AssignedSlot(), options_slot());
  EXPECT_EQ(c4->AssignedSlot(), input_slot());
  EXPECT_EQ(c5->AssignedSlot(), options_slot());
  EXPECT_EQ(c6->AssignedSlot(), options_slot());

  c1->remove();
  EXPECT_FALSE(select->ChildrenDescendantCounts().Contains(c1));
  EXPECT_EQ(select->NumDescendantInputs(), 3);

  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(c2->AssignedSlot(), input_slot());
  EXPECT_EQ(c3->AssignedSlot(), options_slot());
  EXPECT_EQ(c4->AssignedSlot(), input_slot());
  EXPECT_EQ(c5->AssignedSlot(), options_slot());
  EXPECT_EQ(c6->AssignedSlot(), options_slot());

  select->setAttribute(html_names::kMultipleAttr, g_empty_atom);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(c2->AssignedSlot(), input_slot());
  EXPECT_EQ(c3->AssignedSlot(), options_slot());
  EXPECT_EQ(c4->AssignedSlot(), input_slot());
  EXPECT_EQ(c5->AssignedSlot(), options_slot());
  EXPECT_EQ(c6->AssignedSlot(), options_slot());
  select->removeAttribute(html_names::kMultipleAttr);

  c2->remove();
  EXPECT_FALSE(select->ChildrenDescendantCounts().Contains(c2));
  EXPECT_EQ(select->NumDescendantInputs(), 2);

  EXPECT_TRUE(!!input_slot());
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(c3->AssignedSlot(), options_slot());
  EXPECT_EQ(c4->AssignedSlot(), input_slot());
  EXPECT_EQ(c5->AssignedSlot(), options_slot());
  EXPECT_EQ(c6->AssignedSlot(), options_slot());

  // Move input from grand-child to direct child
  auto* c3i = GetElementById("c3i");
  select->appendChild(c3i);

  // The input is a direct child, so it shouldn't be in the map
  EXPECT_FALSE(select->ChildrenDescendantCounts().Contains(c3i));
  // The wrapper c3 should no longer have any inputs tracked
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c3).num_inputs, 0);
  // The wrapper c3 still has its option
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c3).num_options, 1);
  // The total number of descendant inputs should remain unchanged
  EXPECT_EQ(select->NumDescendantInputs(), 2);

  // Ensure the DOM and slots are still correct
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(c3i->AssignedSlot(), input_slot());

  // Restore state to not break the rest of the test
  c3->appendChild(c3i);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(c3i->AssignedSlot(), nullptr);
  EXPECT_FALSE(select->ChildrenDescendantCounts().Contains(c3i));
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c3).num_inputs, 1);
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c3).num_options, 1);
  EXPECT_EQ(select->NumDescendantInputs(), 2);

  GetElementById("c3o")->remove();
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c3).num_options, 0);
  EXPECT_EQ(select->ChildrenDescendantCounts().at(c3).num_inputs, 1);
  EXPECT_EQ(select->NumDescendantInputs(), 2);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(c3->AssignedSlot(), input_slot());
  EXPECT_EQ(c4->AssignedSlot(), input_slot());
  EXPECT_EQ(c5->AssignedSlot(), options_slot());
  EXPECT_EQ(c6->AssignedSlot(), options_slot());

  GetElementById("c3i")->remove();
  EXPECT_FALSE(select->ChildrenDescendantCounts().Contains(c3));
  EXPECT_EQ(select->NumDescendantInputs(), 1);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(c3->AssignedSlot(), options_slot());
  EXPECT_EQ(c4->AssignedSlot(), input_slot());
  EXPECT_EQ(c5->AssignedSlot(), options_slot());
  EXPECT_EQ(c6->AssignedSlot(), options_slot());

  c4->remove();
  EXPECT_EQ(select->NumDescendantInputs(), 0);

  EXPECT_FALSE(!!input_slot());
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(c3->AssignedSlot(), options_slot());
  EXPECT_EQ(c4->AssignedSlot(), input_slot());
  EXPECT_EQ(c5->AssignedSlot(), options_slot());
  EXPECT_EQ(c6->AssignedSlot(), options_slot());

  c5->remove();
  EXPECT_FALSE(select->ChildrenDescendantCounts().Contains(c5));
  EXPECT_EQ(select->NumDescendantInputs(), 0);

  EXPECT_FALSE(!!input_slot());
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  EXPECT_EQ(c3->AssignedSlot(), options_slot());
  EXPECT_EQ(c6->AssignedSlot(), options_slot());
}

class HTMLSelectElementSimTest : public SimTest {};

TEST_F(HTMLSelectElementSimTest, DialogModeBaseSelectAddAllowedButton) {
  SimRequest main_resource("https://example.com", "text/html");

  LoadURL("https://example.com");

  main_resource.Complete(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target">
      <option>A</option>
      <option>B</option>
      <option>C</option>
    </select>
  )HTML");

  test::RunPendingTasks();
  Compositor().BeginFrame();

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_FALSE(select->IsInDialogMode());

  auto* button = MakeGarbageCollected<HTMLButtonElement>(GetDocument());
  select->appendChild(button);

  test::RunPendingTasks();
  Compositor().BeginFrame();

  ASSERT_TRUE(select->IsInDialogMode());
}

TEST_F(HTMLSelectElementSimTest, DialogModeBaseSelectRemoveDisallowedButton) {
  SimRequest main_resource("https://example.com", "text/html");

  LoadURL("https://example.com");

  main_resource.Complete(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>

    <select id="target">
      <option>A</option>
      <option>B</option>
      <option>C</option>
      <button id="target-button">button</button>
    </select>
  )HTML");

  test::RunPendingTasks();
  Compositor().BeginFrame();

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_TRUE(select->IsInDialogMode());

  auto* button = GetElementById("target-button");
  select->removeChild(button);

  test::RunPendingTasks();
  Compositor().BeginFrame();

  ASSERT_FALSE(select->IsInDialogMode());
}

TEST_F(HTMLSelectElementSimTest, DialogModeBaseSelectNestedButton) {
  SimRequest main_resource("https://example.com", "text/html");

  LoadURL("https://example.com");

  main_resource.Complete(R"HTML(
    <style>
      select,
      select::picker(select) {
        appearance: base-select;
      }
    </style>
    <select id="target">
      <option id="option">A</option>
    </select>
  )HTML");

  test::RunPendingTasks();
  Compositor().BeginFrame();

  auto* select = To<HTMLSelectElement>(GetElementById("target"));
  ASSERT_FALSE(select->IsInDialogMode());

  auto* div = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  auto* first_button = MakeGarbageCollected<HTMLButtonElement>(GetDocument());
  auto* second_button = MakeGarbageCollected<HTMLButtonElement>(GetDocument());
  auto* option = To<HTMLOptionElement>(GetElementById("option"));

  div->appendChild(first_button);
  option->appendChild(div);

  test::RunPendingTasks();
  Compositor().BeginFrame();

  ASSERT_TRUE(select->IsInDialogMode());

  option->remove();
  select->appendChild(second_button);

  test::RunPendingTasks();
  Compositor().BeginFrame();

  ASSERT_FALSE(select->IsInDialogMode());
}

TEST_F(HTMLSelectElementTest,
       RemovedFromDocumentDisconnectsDescendantsObserver) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      select, ::picker(select) { appearance: base-select; }
    </style>
    <select id=select>
      <option>one</option>
    </select>
  )HTML");
  auto* select = To<HTMLSelectElement>(GetElementById("select"));
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  ASSERT_TRUE(HasDescendantsObserver(*select));

  select->appendChild(MakeGarbageCollected<HTMLInputElement>(GetDocument()));

  select->remove();
  EXPECT_FALSE(HasDescendantsObserver(*select));

  test::RunPendingTasks();
}

// Autofilling or suggesting an option which is not associated with the select
// must be a no-op. This mimics autofill holding on to an option element across
// script execution which removes it from the select: selecting such an option
// would mark a detached option as selected while SelectedOption() returns
// nullptr. Regression test for crbug.com/535975677.
TEST_F(HTMLSelectElementTest, AutofillingUnownedOptionIsIgnored) {
  SetHtmlInnerHTML(R"HTML(
    <select id=main>
      <option id=o1 value=first>First</option>
      <option id=o2 value=second>Second</option>
    </select>
    <select id=other>
      <option id=foreign value=foreign>Foreign</option>
    </select>
  )HTML");
  auto* select = To<HTMLSelectElement>(GetElementById("main"));
  auto* option1 = To<HTMLOptionElement>(GetElementById("o1"));
  auto* option2 = To<HTMLOptionElement>(GetElementById("o2"));
  auto* foreign_option = To<HTMLOptionElement>(GetElementById("foreign"));
  ASSERT_EQ(select->SelectedOption(), option1);

  // Autofilling an option which was removed from the select is ignored.
  option2->remove();
  select->SetAutofillOption(option2, WebAutofillState::kAutofilled);
  EXPECT_FALSE(option2->Selected());
  EXPECT_EQ(select->SelectedOption(), option1);
  EXPECT_FALSE(select->IsAutofilled());

  // Autofilling an option which belongs to another select is ignored: both
  // selects keep their selection. Note that `foreign_option` is its own
  // select's default-selected option.
  auto* other_select = To<HTMLSelectElement>(GetElementById("other"));
  ASSERT_EQ(other_select->SelectedOption(), foreign_option);
  select->SetAutofillOption(foreign_option, WebAutofillState::kAutofilled);
  EXPECT_EQ(select->SelectedOption(), option1);
  EXPECT_EQ(other_select->SelectedOption(), foreign_option);
  EXPECT_FALSE(select->IsAutofilled());

  // Suggesting (previewing) such options is ignored, too.
  select->SetSuggestedOption(option2);
  EXPECT_EQ(select->SuggestedValue(), "");
  select->SetSuggestedOption(foreign_option);
  EXPECT_EQ(select->SuggestedValue(), "");

  // Re-inserting the option makes it autofillable again.
  select->AppendChild(option2);
  select->SetAutofillOption(option2, WebAutofillState::kAutofilled);
  EXPECT_TRUE(option2->Selected());
  EXPECT_EQ(select->SelectedOption(), option2);
  EXPECT_TRUE(select->IsAutofilled());
}

// CloneContentsFromOptionElement() must tolerate an option element which has
// no owner select, e.g. an option which a caller resolved and script then
// removed from its select. Regression test for crbug.com/535975677.
TEST_F(HTMLSelectElementTest, SelectedcontentClonesFromUnownedOption) {
  SetHtmlInnerHTML(R"HTML(
    <select id=main>
      <button><selectedcontent id=sc></selectedcontent></button>
      <option id=o1>First</option>
    </select>
  )HTML");
  auto* selectedcontent = To<HTMLSelectedContentElement>(GetElementById("sc"));
  auto* option = To<HTMLOptionElement>(GetElementById("o1"));
  ASSERT_FALSE(selectedcontent->IsDisabled());

  // The contents of the default-selected option were cloned on insertion.
  EXPECT_EQ(selectedcontent->textContent(), "First");

  // Removing the option from the select clears the option's owner select.
  option->remove();
  ASSERT_EQ(option->OwnerSelectElement(), nullptr);
  option->setTextContent("Second");

  // Cloning directly from the now-unowned option must not crash.
  selectedcontent->CloneContentsFromOptionElement(option);
  EXPECT_EQ(selectedcontent->textContent(), "Second");
}

TEST_F(HTMLSelectElementTest, SetSelectedForBindingNoOpPreservesAutofillState) {
  SetHtmlInnerHTML(R"HTML(
    <select id=menulist>
      <button><selectedcontent id=sc></selectedcontent></button>
      <option id=o1 value=first>First</option>
      <option id=o2 value=second>Second</option>
    </select>
    <select id=listbox size=2>
      <option id=l1 value=first>First</option>
      <option id=l2 value=second>Second</option>
    </select>
  )HTML");
  auto* menulist = To<HTMLSelectElement>(GetElementById("menulist"));
  auto* selectedcontent = To<HTMLSelectedContentElement>(GetElementById("sc"));
  auto* option1 = To<HTMLOptionElement>(GetElementById("o1"));
  auto* option2 = To<HTMLOptionElement>(GetElementById("o2"));

  menulist->SetAutofillOption(option2, WebAutofillState::kAutofilled);
  ASSERT_EQ(menulist->SelectedOption(), option2);
  ASSERT_TRUE(menulist->IsAutofilled());
  EXPECT_EQ(selectedcontent->textContent(), "Second");

  // Setting selected=false on an already-unselected option or selected=true on
  // the already-selected option must preserve the autofilled state and not
  // update <selectedcontent>.
  option1->setSelectedForBinding(false);
  EXPECT_TRUE(menulist->IsAutofilled());
  option2->setTextContent("Second modified");
  option2->setSelectedForBinding(true);
  EXPECT_TRUE(menulist->IsAutofilled());
  EXPECT_EQ(selectedcontent->textContent(), "Second");

  auto* listbox = To<HTMLSelectElement>(GetElementById("listbox"));
  auto* listbox_option1 = To<HTMLOptionElement>(GetElementById("l1"));
  auto* listbox_option2 = To<HTMLOptionElement>(GetElementById("l2"));

  listbox->SetAutofillOption(listbox_option2, WebAutofillState::kAutofilled);
  ASSERT_EQ(listbox->SelectedOption(), listbox_option2);
  ASSERT_TRUE(listbox->IsAutofilled());

  listbox_option1->setSelectedForBinding(false);
  EXPECT_TRUE(listbox->IsAutofilled());
  listbox_option2->setSelectedForBinding(true);
  EXPECT_TRUE(listbox->IsAutofilled());
}

TEST_F(HTMLSelectElementTest, SensitiveValueFilledLifecycle) {
  SetHtmlInnerHTML(R"HTML(
    <form id=f>
      <select id=main>
        <option id=o1 value=01>01</option>
        <option id=o2 value=12>12</option>
      </select>
    </form>
    <select id=other>
      <option id=foreign value=99>99</option>
    </select>
  )HTML");
  auto* form = To<HTMLFormElement>(GetElementById("f"));
  auto* select = To<HTMLSelectElement>(GetElementById("main"));
  auto* option1 = To<HTMLOptionElement>(GetElementById("o1"));
  auto* option2 = To<HTMLOptionElement>(GetElementById("o2"));
  auto* foreign = To<HTMLOptionElement>(GetElementById("foreign"));

  EXPECT_FALSE(select->SensitiveValueFilled());

  // Unowned option must be ignored and not set SensitiveValueFilled().
  select->SetAutofillOption(foreign, WebAutofillState::kAutofilled,
                            IsSensitiveAutofillValue(true));
  EXPECT_FALSE(select->SensitiveValueFilled());

  // Sensitive SetAutofillOption sets the flag.
  select->SetAutofillOption(option2, WebAutofillState::kAutofilled,
                            IsSensitiveAutofillValue(true));
  EXPECT_TRUE(select->SensitiveValueFilled());

  // Cloning propagates the flag.
  auto& clone = To<HTMLSelectElement>(select->CloneWithoutChildren());
  EXPECT_TRUE(clone.SensitiveValueFilled());

  // Undo (is_sensitive = false) clears the flag.
  select->SetAutofillOption(option1, WebAutofillState::kNotFilled,
                            IsSensitiveAutofillValue(false));
  EXPECT_FALSE(select->SensitiveValueFilled());

  // Sensitive SetAutofillValue sets the flag; non-matching value clears it.
  select->SetAutofillValue("12", WebAutofillState::kAutofilled,
                           IsSensitiveAutofillValue(true));
  EXPECT_TRUE(select->SensitiveValueFilled());
  select->SetAutofillValue("nonexistent", WebAutofillState::kAutofilled,
                           IsSensitiveAutofillValue(true));
  EXPECT_FALSE(select->SensitiveValueFilled());

  // Form reset clears the flag.
  select->SetAutofillValue("12", WebAutofillState::kAutofilled,
                           IsSensitiveAutofillValue(true));
  EXPECT_TRUE(select->SensitiveValueFilled());
  form->reset();
  EXPECT_FALSE(select->SensitiveValueFilled());

  // Clearing selection via selectedIndex = -1 or non-matching value clears the
  // flag.
  select->SetAutofillValue("12", WebAutofillState::kAutofilled,
                           IsSensitiveAutofillValue(true));
  EXPECT_TRUE(select->SensitiveValueFilled());
  select->setSelectedIndex(-1);
  EXPECT_FALSE(select->SensitiveValueFilled());

  select->SetAutofillValue("12", WebAutofillState::kAutofilled,
                           IsSensitiveAutofillValue(true));
  EXPECT_TRUE(select->SensitiveValueFilled());
  select->setValueForBinding("nonexistent");
  EXPECT_FALSE(select->SensitiveValueFilled());

  // Removing all options clears the flag.
  select->SetAutofillValue("12", WebAutofillState::kAutofilled,
                           IsSensitiveAutofillValue(true));
  EXPECT_TRUE(select->SensitiveValueFilled());
  option1->remove();
  option2->remove();
  EXPECT_FALSE(select->SensitiveValueFilled());
}

TEST_F(HTMLSelectElementTest, TrackSensitiveValueFilledElementRect) {
  ScopedAIPageContentTrackedElementsPasswordForTest scoped_feature(true);
  viz::TrackedElementFeature tracking_feature =
      viz::TrackedElementFeature::kPasswordTracking;

  SetHtmlInnerHTML(R"HTML(
    <form id=f>
      <select id=main>
        <option id=o1 value=01>01</option>
        <option id=o2 value=12>12</option>
      </select>
    </form>
  )HTML");
  auto* form = To<HTMLFormElement>(GetElementById("f"));
  auto* select = To<HTMLSelectElement>(GetElementById("main"));
  auto* option1 = To<HTMLOptionElement>(GetElementById("o1"));
  auto* option2 = To<HTMLOptionElement>(GetElementById("o2"));

  EXPECT_FALSE(select->ShouldRedactSensitiveContent());
  EXPECT_FALSE(select->GetTrackedElementSubRect(tracking_feature));

  select->SetAutofillOption(option2, WebAutofillState::kAutofilled,
                            IsSensitiveAutofillValue(true));
  EXPECT_TRUE(select->ShouldRedactSensitiveContent());
  EXPECT_TRUE(select->GetTrackedElementSubRect(tracking_feature));

  auto& clone = To<HTMLSelectElement>(select->CloneWithoutChildren());
  EXPECT_TRUE(clone.ShouldRedactSensitiveContent());
  EXPECT_TRUE(clone.GetTrackedElementSubRect(tracking_feature));

  // Undo stops tracking.
  select->SetAutofillOption(option1, WebAutofillState::kNotFilled,
                            IsSensitiveAutofillValue(false));
  EXPECT_FALSE(select->GetTrackedElementSubRect(tracking_feature));

  // Clearing selection stops tracking.
  select->SetAutofillValue("12", WebAutofillState::kAutofilled,
                           IsSensitiveAutofillValue(true));
  EXPECT_TRUE(select->GetTrackedElementSubRect(tracking_feature));
  select->setSelectedIndex(-1);
  EXPECT_FALSE(select->GetTrackedElementSubRect(tracking_feature));

  // Form reset stops tracking.
  select->SetAutofillValue("12", WebAutofillState::kAutofilled,
                           IsSensitiveAutofillValue(true));
  EXPECT_TRUE(select->GetTrackedElementSubRect(tracking_feature));
  form->reset();
  EXPECT_FALSE(select->GetTrackedElementSubRect(tracking_feature));
}

}  // namespace blink
