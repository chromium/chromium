// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/manifest/application_context.mojom-shared.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom-shared.h"
#include "third_party/blink/renderer/core/css/kleene_value.h"
#include "third_party/blink/renderer/core/css/media_list.h"
#include "third_party/blink/renderer/core/css/media_query.h"
#include "third_party/blink/renderer/core/css/media_query_evaluator.h"
#include "third_party/blink/renderer/core/css/media_values_cached.h"
#include "third_party/blink/renderer/core/css/media_values_dynamic.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_frame_widget_impl.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {
namespace {

using ApplicationContext = mojom::blink::ApplicationContext;
using DisplayMode = mojom::blink::DisplayMode;

constexpr struct {
  DisplayMode mode;
  const char* query;
} kDisplayModeQueries[] = {
    {DisplayMode::kBrowser, "(display-mode: browser)"},
    {DisplayMode::kStandalone, "(display-mode: standalone)"},
    {DisplayMode::kMinimalUi, "(display-mode: minimal-ui)"},
    {DisplayMode::kWindowControlsOverlay,
     "(display-mode: window-controls-overlay)"},
    {DisplayMode::kTabbed, "(display-mode: tabbed)"},
    {DisplayMode::kUnframed, "(display-mode: unframed)"},
    {DisplayMode::kFullscreen, "(display-mode: fullscreen)"},
    {DisplayMode::kPictureInPicture, "(display-mode: picture-in-picture)"},
};

void ExpectQueryMatches(MediaQueryEvaluator& evaluator,
                        const char* query,
                        bool expected_match) {
  EXPECT_EQ(expected_match,
            evaluator.Eval(*MediaQuerySet::Create(query, nullptr)))
      << query;
}

void ExpectValuesAndQueries(MediaValues& values,
                            DisplayMode expected_mode,
                            ApplicationContext expected_context) {
  EXPECT_EQ(expected_mode, values.DisplayMode());
  EXPECT_EQ(expected_context, values.ApplicationContext());

  auto* evaluator = MakeGarbageCollected<MediaQueryEvaluator>(&values);
  ExpectQueryMatches(*evaluator, "(display-mode: application)",
                     expected_context == ApplicationContext::kApplication);
  for (const auto& test_case : kDisplayModeQueries) {
    ExpectQueryMatches(*evaluator, test_case.query,
                       expected_mode == test_case.mode);
  }
}

class DisplayModeMediaQueryNoWidgetTest : public PageTestBase {};

TEST_F(DisplayModeMediaQueryNoWidgetTest, DefaultValues) {
  ASSERT_FALSE(GetFrame().GetWidgetForLocalRoot());
  auto* values = MakeGarbageCollected<MediaValuesDynamic>(&GetFrame());
  EXPECT_EQ(DisplayMode::kBrowser, values->DisplayMode());
  EXPECT_EQ(ApplicationContext::kNone, values->ApplicationContext());
}

class DisplayModeMediaQueryTest : public SimTest {
 protected:
  void SetUp() override {
    SimTest::SetUp();
    GetWebFrameWidget().SetDisplayMode(DisplayMode::kBrowser);
  }

  void LoadPage() {
    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete("<!doctype html>");
  }

  void ExpectMediaValues(LocalFrame& frame,
                         DisplayMode expected_mode,
                         ApplicationContext expected_context) {
    SCOPED_TRACE(frame.GetDocument()->Url().GetString());
    {
      SCOPED_TRACE("dynamic");
      auto* values = MakeGarbageCollected<MediaValuesDynamic>(&frame);
      ExpectValuesAndQueries(*values, expected_mode, expected_context);
    }
    {
      SCOPED_TRACE("cached");
      auto* values =
          MakeGarbageCollected<MediaValuesCached>(*frame.GetDocument());
      ExpectValuesAndQueries(*values, expected_mode, expected_context);
    }
  }

 private:
  ScopedDisplayModeApplicationForTest scoped_feature_{true};
};

TEST_F(DisplayModeMediaQueryTest, NonApplicationContextMatchesBrowser) {
  LoadPage();
  ExpectMediaValues(*GetDocument().GetFrame(), DisplayMode::kBrowser,
                    ApplicationContext::kNone);
}

TEST_F(DisplayModeMediaQueryTest, ApplicationMatchesAlongsideDisplayMode) {
  LoadPage();
  GetWebFrameWidget().SetApplicationContext(ApplicationContext::kApplication);

  for (DisplayMode mode :
       {DisplayMode::kBrowser, DisplayMode::kStandalone,
        DisplayMode::kFullscreen, DisplayMode::kPictureInPicture}) {
    SCOPED_TRACE(testing::PrintToString(mode));
    GetWebFrameWidget().SetDisplayMode(mode);
    ExpectMediaValues(*GetDocument().GetFrame(), mode,
                      ApplicationContext::kApplication);
  }
}

TEST_F(DisplayModeMediaQueryTest, ApplicationIsUnknownWhenFeatureDisabled) {
  ScopedDisplayModeApplicationForTest scoped_feature(false);
  LoadPage();
  GetWebFrameWidget().SetApplicationContext(ApplicationContext::kApplication);

  auto* evaluator =
      MakeGarbageCollected<MediaQueryEvaluator>(GetDocument().GetFrame());
  auto* queries = MediaQuerySet::Create("(display-mode: application)", nullptr);
  ASSERT_EQ(1u, queries->QueryVector().size());
  EXPECT_EQ(KleeneValue::kUnknown,
            evaluator->Eval(*queries->QueryVector().front()));
  EXPECT_FALSE(evaluator->Eval(*queries));
  ExpectQueryMatches(*evaluator, "not (display-mode: application)", false);
  ExpectQueryMatches(*evaluator, "(display-mode: browser)", true);
}

TEST_F(DisplayModeMediaQueryTest,
       DisplayModeOverridePreservesApplicationContext) {
  LoadPage();
  GetWebFrameWidget().SetApplicationContext(ApplicationContext::kApplication);
  GetWebFrameWidget().SetDisplayMode(DisplayMode::kPictureInPicture);
  LocalFrame& frame = *GetDocument().GetFrame();
  ExpectMediaValues(frame, DisplayMode::kPictureInPicture,
                    ApplicationContext::kApplication);

  frame.GetSettings()->SetDisplayModeOverride(DisplayMode::kMinimalUi);
  ExpectMediaValues(frame, DisplayMode::kMinimalUi,
                    ApplicationContext::kApplication);
}

TEST_F(DisplayModeMediaQueryTest,
       CrossOriginFramesHideApplicationContextAndMode) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest same_origin_resource("https://example.com/frame.html",
                                  "text/html");
  SimRequest cross_origin_resource("https://other.example/frame.html",
                                   "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <iframe id="same" src="https://example.com/frame.html"></iframe>
    <iframe id="cross" src="https://other.example/frame.html"></iframe>
  )HTML");
  same_origin_resource.Complete("<!doctype html>");
  cross_origin_resource.Complete("<!doctype html>");

  auto* same_origin = To<LocalFrame>(
      To<HTMLIFrameElement>(GetElementById("same"))->ContentFrame());
  auto* cross_origin = To<LocalFrame>(
      To<HTMLIFrameElement>(GetElementById("cross"))->ContentFrame());
  ASSERT_TRUE(same_origin);
  ASSERT_TRUE(cross_origin);
  ASSERT_FALSE(same_origin->IsCrossOriginToOutermostMainFrame());
  ASSERT_TRUE(cross_origin->IsCrossOriginToOutermostMainFrame());
  GetWebFrameWidget().SetApplicationContext(ApplicationContext::kApplication);

  for (DisplayMode mode : {
           DisplayMode::kStandalone,
           DisplayMode::kMinimalUi,
           DisplayMode::kWindowControlsOverlay,
           DisplayMode::kTabbed,
           DisplayMode::kUnframed,
           DisplayMode::kFullscreen,
           DisplayMode::kPictureInPicture,
       }) {
    SCOPED_TRACE(testing::PrintToString(mode));
    GetWebFrameWidget().SetDisplayMode(mode);
    ExpectMediaValues(*GetDocument().GetFrame(), mode,
                      ApplicationContext::kApplication);
    ExpectMediaValues(*same_origin, mode, ApplicationContext::kApplication);
    const auto cross_origin_mode =
        mode == DisplayMode::kFullscreen ||
                mode == DisplayMode::kPictureInPicture
            ? mode
            : DisplayMode::kBrowser;
    ExpectMediaValues(*cross_origin, cross_origin_mode,
                      ApplicationContext::kNone);
  }
}

TEST_F(DisplayModeMediaQueryTest,
       CrossOriginFramesPreserveDisplayModeWhenFeatureDisabled) {
  ScopedDisplayModeApplicationForTest scoped_feature(false);
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest cross_origin_resource("https://other.example/frame.html",
                                   "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <iframe id="cross" src="https://other.example/frame.html"></iframe>
  )HTML");
  cross_origin_resource.Complete("<!doctype html>");

  auto* cross_origin = To<LocalFrame>(
      To<HTMLIFrameElement>(GetElementById("cross"))->ContentFrame());
  ASSERT_TRUE(cross_origin);
  ASSERT_TRUE(cross_origin->IsCrossOriginToOutermostMainFrame());
  GetWebFrameWidget().SetApplicationContext(ApplicationContext::kApplication);

  for (const auto& test_case : kDisplayModeQueries) {
    SCOPED_TRACE(test_case.query);
    GetWebFrameWidget().SetDisplayMode(test_case.mode);
    ExpectMediaValues(*cross_origin, test_case.mode, ApplicationContext::kNone);
  }
}

}  // namespace
}  // namespace blink
