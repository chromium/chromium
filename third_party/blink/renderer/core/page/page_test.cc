// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/page/page.h"

#include <memory>

#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/frame/color_scheme.mojom-shared.h"
#include "third_party/blink/public/platform/generic_font_family.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/inspector/inspector_task_runner.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/page/scoped_browsing_context_group_pauser.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/fonts/generic_font_family_settings.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/scheduler/public/dummy_schedulers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"

namespace blink {

TEST(PageTest, CreateOrdinaryBrowsingContextGroup) {
  test::TaskEnvironment task_environment;
  EmptyChromeClient* client = MakeGarbageCollected<EmptyChromeClient>();
  auto* scheduler = scheduler::CreateDummyAgentGroupScheduler();
  auto bcg_token = base::UnguessableToken::Create();

  Page* page =
      Page::CreateOrdinary(*client, /*opener=*/nullptr, *scheduler, bcg_token,
                           /*color_provider_colors=*/nullptr);

  EXPECT_EQ(page->BrowsingContextGroupToken(), bcg_token);
}

TEST(PageTest, CreateNonOrdinaryBrowsingContextGroup) {
  test::TaskEnvironment task_environment;
  EmptyChromeClient* client = MakeGarbageCollected<EmptyChromeClient>();
  auto* scheduler = scheduler::CreateDummyAgentGroupScheduler();

  Page* page = Page::CreateNonOrdinary(*client, *scheduler,
                                       /*color_provider_colors=*/nullptr);

  EXPECT_FALSE(page->BrowsingContextGroupToken().is_empty());
}

TEST(PageTest, BrowsingContextGroupUpdate) {
  test::TaskEnvironment task_environment;
  EmptyChromeClient* client = MakeGarbageCollected<EmptyChromeClient>();
  auto* scheduler = scheduler::CreateDummyAgentGroupScheduler();
  auto initial_bcg_token = base::UnguessableToken::Create();

  Page* page = Page::CreateOrdinary(*client, /*opener=*/nullptr, *scheduler,
                                    initial_bcg_token,
                                    /*color_provider_colors=*/nullptr);

  EXPECT_EQ(page->BrowsingContextGroupToken(), initial_bcg_token);

  auto updated_bcg_token = base::UnguessableToken::Create();
  page->UpdateBrowsingContextGroup(updated_bcg_token);

  EXPECT_EQ(page->BrowsingContextGroupToken(), updated_bcg_token);
}

TEST(PageTest, BrowsingContextGroupUpdateWithPauser) {
  test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPausePagesPerBrowsingContextGroup);

  EmptyChromeClient* client = MakeGarbageCollected<EmptyChromeClient>();
  auto* scheduler = scheduler::CreateDummyAgentGroupScheduler();

  auto group_a = base::UnguessableToken::Create();

  Page* page1 =
      Page::CreateOrdinary(*client, /*opener=*/nullptr, *scheduler, group_a,
                           /*color_provider_colors=*/nullptr);

  auto pauser_for_group_a =
      std::make_unique<ScopedBrowsingContextGroupPauser>(*page1);
  ASSERT_TRUE(page1->Paused());

  auto group_b = base::UnguessableToken::Create();
  page1->UpdateBrowsingContextGroup(group_b);
  ASSERT_FALSE(page1->Paused());

  Page* page2 =
      Page::CreateOrdinary(*client, /*opener=*/nullptr, *scheduler, group_b,
                           /*color_provider_colors=*/nullptr);
  ASSERT_FALSE(page2->Paused());

  page2->UpdateBrowsingContextGroup(group_a);
  ASSERT_TRUE(page2->Paused());

  pauser_for_group_a.reset();
  ASSERT_FALSE(page2->Paused());
}

TEST(PageTest, CreateOrdinaryColorProviders) {
  test::TaskEnvironment task_environment;
  EmptyChromeClient* client = MakeGarbageCollected<EmptyChromeClient>();
  auto* scheduler = scheduler::CreateDummyAgentGroupScheduler();
  auto bcg_token = base::UnguessableToken::Create();
  auto color_provider_colors = ColorProviderColorMaps::CreateDefault();

  Page* page = Page::CreateOrdinary(*client, /*opener=*/nullptr, *scheduler,
                                    bcg_token, &color_provider_colors);

  const ui::ColorProvider* light_color_provider =
      page->GetColorProviderForPainting(
          /*color_scheme=*/mojom::blink::ColorScheme::kLight,
          /*in_forced_colors=*/false);
  const ui::ColorProvider* dark_color_provider =
      page->GetColorProviderForPainting(
          /*color_scheme=*/mojom::blink::ColorScheme::kDark,
          /*in_forced_colors=*/false);
  const ui::ColorProvider* forced_colors_color_provider =
      page->GetColorProviderForPainting(
          /*color_scheme=*/mojom::blink::ColorScheme::kLight,
          /*in_forced_colors=*/true);

  // All color provider instances should be non-null.
  ASSERT_TRUE(light_color_provider);
  ASSERT_TRUE(dark_color_provider);
  ASSERT_TRUE(forced_colors_color_provider);
}

TEST(PageTest, CreateNonOrdinaryColorProviders) {
  test::TaskEnvironment task_environment;
  EmptyChromeClient* client = MakeGarbageCollected<EmptyChromeClient>();
  auto* scheduler = scheduler::CreateDummyAgentGroupScheduler();

  Page* page = Page::CreateNonOrdinary(*client, *scheduler,
                                       /*color_provider_colors=*/nullptr);

  const ui::ColorProvider* light_color_provider =
      page->GetColorProviderForPainting(
          /*color_scheme=*/mojom::blink::ColorScheme::kLight,
          /*in_forced_colors=*/false);
  const ui::ColorProvider* dark_color_provider =
      page->GetColorProviderForPainting(
          /*color_scheme=*/mojom::blink::ColorScheme::kDark,
          /*in_forced_colors=*/false);
  const ui::ColorProvider* forced_colors_color_provider =
      page->GetColorProviderForPainting(
          /*color_scheme=*/mojom::blink::ColorScheme::kLight,
          /*in_forced_colors=*/true);

  // All color provider instances should be non-null.
  ASSERT_TRUE(light_color_provider);
  ASSERT_TRUE(dark_color_provider);
  ASSERT_TRUE(forced_colors_color_provider);
}

TEST(PageTest, SettingsChangedSkipsInactiveDocument) {
  test::TaskEnvironment task_environment;
  auto holder =
      DummyPageHolder::CreateAndCommitNavigation(KURL("http://example.com/"));
  Page& page = holder->GetPage();
  Document& document = holder->GetDocument();
  ASSERT_TRUE(document.IsActive());

  page.GetSettings().SetDNSPrefetchingEnabled(true);
  ASSERT_TRUE(document.IsDNSPrefetchEnabled());

  document.Shutdown();
  ASSERT_FALSE(document.IsActive());

  page.GetSettings().GetGenericFontFamilySettings().Update(
      GenericFontFamily::kStandard, AtomicString("Ahem"));
  page.GetSettings().NotifyGenericFontFamilyChange();
  page.GetSettings().SetDNSPrefetchingEnabled(false);
  page.GetSettings().SetLoadsImagesAutomatically(false);
  page.GetSettings().SetAccessibilityFontScaleFactor(2.0f);
  page.InvalidateColorScheme();
  page.InvalidatePlatformColors();
  page.InitialStyleChanged();
  page.UAStyleChanged();

  // Page::SettingsChanged should skip the inactive document.
  EXPECT_TRUE(document.IsDNSPrefetchEnabled());

  // Calling UpdateGenericFontFamilySettings directly on an inactive document
  // should also early-out safely without hitting DCHECK(IsActive()).
  document.GetStyleEngine().UpdateGenericFontFamilySettings();
}

class PageSettingsInterruptTest : public PageTestBase {};

// Regression test for crbug.com/581395122.
TEST_F(PageSettingsInterruptTest,
       MediaQueryInvalidationDeferredDuringV8InterruptInStyleRecalc) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <style>input:invalid { color: rgb(255, 0, 0); }</style>
    <style>@media (scripting: none) { #target { color: rgb(0, 128, 0); } }</style>
    <input id="input" pattern="[a-z]+" value="12345">
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* input = To<HTMLInputElement>(GetElementById("input"));
  Element* target = GetElementById("target");
  ASSERT_TRUE(input);
  ASSERT_TRUE(target);
  ASSERT_NE(
      Color::FromRGB(0, 128, 0),
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()));

  // Dirty `#input`'s validity and style so `StyleEngine::RecalcStyle()` runs
  // `ScriptRegexp::Match()` and services the queued V8 interrupt mid-recalc.
  input->SetValue("67890");
  input->SetNeedsStyleRecalc(kLocalStyleChange,
                             StyleChangeReasonForTracing::Create("test"));

  bool interrupt_ran = false;
  GetFrame().GetInspectorTaskRunner()->AppendTask(CrossThreadBindOnce(
      [](Document* doc, bool* interrupt_ran) {
        *interrupt_ran = true;
        EXPECT_TRUE(InspectorTaskRunner::IsInterruptingOnCurrentThread());
        EXPECT_TRUE(doc->InStyleRecalc());
        Page::ScopedDeferMediaQueryInvalidation defer_scope(*doc->GetPage());
        doc->GetSettings()->SetScriptEnabled(false);
        // The setting itself flips synchronously so subsequent script execution
        // is blocked immediately, while `kMediaQuery` invalidation is deferred.
        EXPECT_FALSE(doc->GetSettings()->GetScriptEnabled());
        EXPECT_FALSE(doc->GetStyleEngine().NeedsActiveStyleUpdate());
      },
      MakeUnwrappingCrossThreadHandle(&GetDocument()),
      CrossThreadUnretained(&interrupt_ran)));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(interrupt_ran);
  EXPECT_FALSE(GetDocument().GetSettings()->GetScriptEnabled());
  EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());

  // Once the deferred main-thread task runs, `@media (scripting: none)`
  // invalidates active stylesheets and updates `#target`'s style.
  test::RunPendingTasks();
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()));
}

// Regression test for crbug.com/581395122.
TEST_F(PageSettingsInterruptTest, CoalescesMultipleDeferredMediaQueryToggles) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <style>@media (scripting: none) { #target { color: rgb(0, 128, 0); } }</style>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  ASSERT_NE(
      Color::FromRGB(0, 128, 0),
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()));

  const size_t pending_before =
      task_environment().GetPendingMainThreadTaskCount();
  {
    Page::ScopedDeferMediaQueryInvalidation defer_scope(GetPage());
    GetDocument().GetSettings()->SetScriptEnabled(false);
    GetDocument().GetSettings()->SetScriptEnabled(true);
    EXPECT_TRUE(GetDocument().GetSettings()->GetScriptEnabled());
    EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());
  }
  // Multiple toggles coalesce into a single posted task.
  EXPECT_EQ(pending_before + 1,
            task_environment().GetPendingMainThreadTaskCount());

  test::RunPendingTasks();
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NE(
      Color::FromRGB(0, 128, 0),
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()));
}

// Regression test for crbug.com/581395122.
TEST_F(PageSettingsInterruptTest,
       NormalMediaQueryChangeClearsPendingDeferredTask) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <style>@media (scripting: none) { #target { color: rgb(0, 128, 0); } }</style>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();

  {
    Page::ScopedDeferMediaQueryInvalidation defer_scope(GetPage());
    GetDocument().GetSettings()->SetScriptEnabled(false);
    EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());
  }

  // A normal (non-deferred) `kMediaQuery` settings change runs synchronously
  // and clears the pending flag so the already-posted deferred task is a no-op.
  GetDocument().GetSettings()->SetPrefersReducedMotion(true);
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()));

  test::RunPendingTasks();
  EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());
}

// Regression test for crbug.com/581395122.
TEST_F(PageSettingsInterruptTest,
       ClosingPageWithPendingDeferredMediaQueryTask) {
  auto holder = std::make_unique<DummyPageHolder>();
  holder->GetDocument().GetSettings()->SetScriptEnabled(true);
  test::RunPendingTasks();

  const size_t pending_before =
      task_environment().GetPendingMainThreadTaskCount();
  {
    Page::ScopedDeferMediaQueryInvalidation defer_scope(holder->GetPage());
    holder->GetDocument().GetSettings()->SetScriptEnabled(false);
  }
  EXPECT_EQ(pending_before + 1,
            task_environment().GetPendingMainThreadTaskCount());

  // Destroying `DummyPageHolder` invokes `Page::WillBeDestroyed()` while the
  // deferred task is still queued; running pending tasks afterwards must be a
  // safe no-op.
  holder.reset();
  test::RunPendingTasks();
}

// Regression test for crbug.com/581395122.
TEST_F(
    PageSettingsInterruptTest,
    MediaQueryInvalidationDeferredDuringV8InterruptInUpdateActiveStyleSheets) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML("<div id='trigger'></div><div id='hosts'></div>");
  Element* trigger = GetElementById("trigger");
  ShadowRoot& trigger_shadow =
      trigger->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  trigger_shadow.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>.a { color: red; }</style>
    <input id="input" pattern="[a-z]+" value="12345">
  )HTML");

  Element* hosts = GetElementById("hosts");
  ShadowRoot* first_shadow = nullptr;
  for (int i = 0; i < 12; ++i) {
    Element* host = GetDocument().CreateRawElement(html_names::kDivTag);
    hosts->AppendChild(host);
    ShadowRoot& shadow =
        host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
    shadow.SetInnerHTMLWithoutTrustedTypes(R"HTML(
      <style>@media (scripting: none) { #t { color: rgb(0, 128, 0); } }</style>
      <div id="t"></div>
    )HTML");
    if (!first_shadow) {
      first_shadow = &shadow;
    }
  }
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(first_shadow);
  Element* target = first_shadow->getElementById(AtomicString("t"));
  ASSERT_TRUE(target);
  ASSERT_NE(
      Color::FromRGB(0, 128, 0),
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()));

  // Dirty only `trigger_shadow` with an `input:invalid` rule so
  // `StyleEngine::UpdateActiveStyleSheets()` runs `ScriptRegexp::Match()` while
  // iterating `dirty_tree_scopes_`.
  Element* invalid_style =
      GetDocument().CreateRawElement(html_names::kStyleTag);
  invalid_style->setTextContent("input:invalid { color: blue; }");
  trigger_shadow.AppendChild(invalid_style);
  auto* input = To<HTMLInputElement>(
      trigger_shadow.getElementById(AtomicString("input")));
  ASSERT_TRUE(input);
  input->SetValue("67890");

  bool interrupt_ran = false;
  GetFrame().GetInspectorTaskRunner()->AppendTask(CrossThreadBindOnce(
      [](Document* doc, bool* interrupt_ran) {
        *interrupt_ran = true;
        EXPECT_TRUE(InspectorTaskRunner::IsInterruptingOnCurrentThread());
        Page::ScopedDeferMediaQueryInvalidation defer_scope(*doc->GetPage());
        doc->GetSettings()->SetScriptEnabled(false);
        EXPECT_FALSE(doc->GetSettings()->GetScriptEnabled());
      },
      MakeUnwrappingCrossThreadHandle(&GetDocument()),
      CrossThreadUnretained(&interrupt_ran)));

  // Must not hit `CHECK(!in_active_style_update_)` in
  // `StyleEngine::MarkTreeScopeDirty()`.
  GetStyleEngine().UpdateActiveStyle();
  EXPECT_TRUE(interrupt_ran);
  EXPECT_FALSE(GetDocument().GetSettings()->GetScriptEnabled());
  EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());

  // Running the deferred task invalidates shadow-tree `@media (scripting)`
  // stylesheets and updates `#t`'s computed color.
  test::RunPendingTasks();
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()));
}

}  // namespace blink
