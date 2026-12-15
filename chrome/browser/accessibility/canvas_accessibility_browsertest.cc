// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/logging.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/screen_ai/screen_ai_install_state.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "net/dns/mock_host_resolver.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "services/screen_ai/public/cpp/utilities.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_features.mojom-features.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_tree_update.h"

// TODO(crbug.com/498093320): Update this build guard when canvas annotation
// tests support backends beyond `ENABLE_SCREEN_AI_BROWSERTESTS` /
// `USE_FAKE_SCREEN_AI`.
//
// `ENABLE_SCREEN_AI_BROWSERTESTS` ensures the annotation library is available
// for this test configuration. `USE_FAKE_SCREEN_AI` indicates that the library
// is a stub without an actual implementation (used for sanitizer tests) and
// does not produce annotation results.
#if BUILDFLAG(ENABLE_SCREEN_AI_BROWSERTESTS) && !BUILDFLAG(USE_FAKE_SCREEN_AI)
#define ANNOTATION_LIBRARY_AVAILABLE_FOR_TESTS 1
#else
#define ANNOTATION_LIBRARY_AVAILABLE_FOR_TESTS 0
#endif

namespace {

const ui::AXNodeData* FindFirstNodeWithRole(const ui::AXTreeUpdate& tree_update,
                                            ax::mojom::Role role) {
  for (const auto& node : tree_update.nodes) {
    if (node.role == role) {
      return &node;
    }
  }
  return nullptr;
}

std::string GetCanvasAnnotation(content::WebContents* web_contents) {
  ui::AXTreeUpdate tree_update =
      content::GetAccessibilityTreeSnapshot(web_contents);
  const ui::AXNodeData* canvas_node =
      FindFirstNodeWithRole(tree_update, ax::mojom::Role::kCanvas);
  if (!canvas_node) {
    return std::string();
  }
  return canvas_node->GetStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation);
}

void WaitForCanvasNode(content::WebContents* web_contents) {
  ASSERT_TRUE(base::test::RunUntil([&]() {
    ui::AXTreeUpdate tree_update =
        content::GetAccessibilityTreeSnapshot(web_contents);
    return FindFirstNodeWithRole(tree_update, ax::mojom::Role::kCanvas) !=
           nullptr;
  }));
}

#if ANNOTATION_LIBRARY_AVAILABLE_FOR_TESTS
const ui::AXNodeData* FindNodeByHtmlId(const ui::AXTreeUpdate& tree_update,
                                       const std::string& html_id) {
  for (const auto& node : tree_update.nodes) {
    if (node.GetStringAttribute(ax::mojom::StringAttribute::kHtmlId) ==
        html_id) {
      return &node;
    }
  }
  return nullptr;
}

std::string WaitForCanvasAnnotation(content::WebContents* web_contents) {
  std::string annotation;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    annotation = GetCanvasAnnotation(web_contents);
    return !annotation.empty();
  }));
  return annotation;
}

std::optional<std::string> GetCanvasAnnotationByHtmlId(
    content::WebContents* web_contents,
    const std::string& html_id) {
  ui::AXTreeUpdate tree_update =
      content::GetAccessibilityTreeSnapshot(web_contents);
  const ui::AXNodeData* node = FindNodeByHtmlId(tree_update, html_id);
  if (!node) {
    return std::nullopt;
  }
  return node->GetStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation);
}
#endif  // ANNOTATION_LIBRARY_AVAILABLE_FOR_TESTS

class CanvasAccessibilityBrowserTestBase : public InProcessBrowserTest {
 public:
  explicit CanvasAccessibilityBrowserTestBase(bool is_feature_enabled) {
    std::vector<base::test::FeatureRef> enabled_features = {
        features::kScreenAITestMode, ax::mojom::features::kScreenAIOCREnabled};
    std::vector<base::test::FeatureRef> disabled_features;

    if (is_feature_enabled) {
      enabled_features.push_back(features::kAccessibilityCanvas);
    } else {
      disabled_features.push_back(features::kAccessibilityCanvas);
    }

    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }
  ~CanvasAccessibilityBrowserTestBase() override = default;

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());

    content::BrowserAccessibilityState::GetInstance()
        ->SetActivationFromPlatformEnabled(true);

    SetUpAnnotationComponent();

    ui::AXMode mode = ui::kAXModeComplete;
    mode.set_mode(ui::AXMode::kScreenReader, true);
    scoped_accessibility_mode_ =
        std::make_unique<content::ScopedAccessibilityModeOverride>(
            web_contents(), mode);
  }

  void TearDownOnMainThread() override {
    scoped_accessibility_mode_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  virtual void SetUpAnnotationComponent() {}

  content::WebContents* web_contents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  void NavigateAndWaitForLoaded(const GURL& url) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
    content::TitleWatcher title_watcher(web_contents(), u"loaded");
    ASSERT_EQ(title_watcher.WaitAndGetTitle(), u"loaded");
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<content::ScopedAccessibilityModeOverride>
      scoped_accessibility_mode_;
};

// Runs on all builds with `kAccessibilityCanvas` enabled and without installing
// the annotation component.
class CanvasAccessibilityBrowserTest
    : public CanvasAccessibilityBrowserTestBase {
 public:
  CanvasAccessibilityBrowserTest()
      : CanvasAccessibilityBrowserTestBase(/*is_feature_enabled=*/true) {}
};

class CanvasAccessibilityDisabledBrowserTest
    : public CanvasAccessibilityBrowserTestBase {
 public:
  CanvasAccessibilityDisabledBrowserTest()
      : CanvasAccessibilityBrowserTestBase(/*is_feature_enabled=*/false) {}
};

IN_PROC_BROWSER_TEST_F(CanvasAccessibilityBrowserTest,
                       FillTextCanvasAnnotation) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("/accessibility/canvas_filltext.html")));

  content::WaitForAccessibilityTreeToContainNodeWithName(web_contents(),
                                                         "Hello Canvas");
}

// Smoke test: ensures loading a bitmap canvas with `kAccessibilityCanvas`
// enabled and no annotation component installed does not crash or emit an
// immediate annotation. Does not wait past the 1s annotation delay; disabled
// backend behavior is covered deterministically in
// `ax_canvas_annotator_browsertest.cc`.
IN_PROC_BROWSER_TEST_F(CanvasAccessibilityBrowserTest,
                       BitmapCanvasAnnotation_Unavailable) {
  NavigateAndWaitForLoaded(
      embedded_test_server()->GetURL("/accessibility/canvas_bitmap.html"));
  WaitForCanvasNode(web_contents());

  EXPECT_TRUE(GetCanvasAnnotation(web_contents()).empty());
}

IN_PROC_BROWSER_TEST_F(CanvasAccessibilityDisabledBrowserTest,
                       FillTextCanvasAnnotation_FeatureDisabled) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("/accessibility/canvas_filltext.html")));
  // Append a DOM sentinel after `window.onload` runs `fillText()` so the
  // checks below wait for a post-draw accessibility tree update.
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const s = document.createElement('div');"
                              "s.textContent = 'done';"
                              "document.body.appendChild(s);"));
  content::WaitForAccessibilityTreeToContainNodeWithName(web_contents(),
                                                         "done");

  EXPECT_TRUE(GetCanvasAnnotation(web_contents()).empty());
  ui::AXTreeUpdate tree_update =
      content::GetAccessibilityTreeSnapshot(web_contents());
  for (const auto& node : tree_update.nodes) {
    EXPECT_NE(node.GetStringAttribute(ax::mojom::StringAttribute::kName),
              "Hello Canvas");
  }
}

#if ANNOTATION_LIBRARY_AVAILABLE_FOR_TESTS

// Runs with `kAccessibilityCanvas` enabled and the real annotation library
// available.
class CanvasAccessibilityAnnotationBrowserTest
    : public CanvasAccessibilityBrowserTestBase {
 public:
  CanvasAccessibilityAnnotationBrowserTest()
      : CanvasAccessibilityBrowserTestBase(/*is_feature_enabled=*/true) {}

 protected:
  void SetUpAnnotationComponent() override {
    screen_ai::ScreenAIInstallState::GetInstance()->SetComponentFolder(
        screen_ai::GetComponentBinaryPathForTests().DirName());
  }
};

IN_PROC_BROWSER_TEST_F(CanvasAccessibilityAnnotationBrowserTest,
                       BitmapCanvasAnnotation) {
  NavigateAndWaitForLoaded(
      embedded_test_server()->GetURL("/accessibility/canvas_bitmap.html"));

  EXPECT_EQ(WaitForCanvasAnnotation(web_contents()), "ABC\nDEF\nGHI\nJKL");
}

IN_PROC_BROWSER_TEST_F(CanvasAccessibilityAnnotationBrowserTest,
                       BitmapCanvasAnnotation_ImageUpdate) {
  NavigateAndWaitForLoaded(embedded_test_server()->GetURL(
      "/accessibility/canvas_bitmap_update.html"));

  EXPECT_EQ(WaitForCanvasAnnotation(web_contents()), "ABC\nDEF\nGHI\nJKL");

  content::TitleWatcher update_title_watcher(web_contents(), u"updated");
  ASSERT_TRUE(content::ExecJs(web_contents(), "changeImage();"));
  ASSERT_EQ(update_title_watcher.WaitAndGetTitle(), u"updated");

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetCanvasAnnotation(web_contents()) == "A"; }));
}

IN_PROC_BROWSER_TEST_F(CanvasAccessibilityAnnotationBrowserTest,
                       BitmapCanvasAnnotation_NonN32) {
  NavigateAndWaitForLoaded(
      embedded_test_server()->GetURL("/accessibility/canvas_float16.html"));

  EXPECT_EQ(WaitForCanvasAnnotation(web_contents()), "ABC\nDEF\nGHI\nJKL");
}

IN_PROC_BROWSER_TEST_F(CanvasAccessibilityAnnotationBrowserTest,
                       BitmapCanvasAnnotation_Large) {
  NavigateAndWaitForLoaded(
      embedded_test_server()->GetURL("/accessibility/canvas_large.html"));

  EXPECT_EQ(WaitForCanvasAnnotation(web_contents()), "ABC\nDEF\nGHI\nJKL");
}

IN_PROC_BROWSER_TEST_F(CanvasAccessibilityAnnotationBrowserTest,
                       BitmapCanvasAnnotation_CrossOrigin) {
  NavigateAndWaitForLoaded(embedded_test_server()->GetURL(
      "a.com", "/accessibility/canvas_cross_origin.html"));

  // Wait for the same-origin sentinel canvas drawn after `cross_origin_canvas`
  // to finish annotation, then verify `cross_origin_canvas` was not annotated.
  std::string same_origin_annotation;
  std::string cross_origin_annotation;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    ui::AXTreeUpdate tree_update =
        content::GetAccessibilityTreeSnapshot(web_contents());
    const ui::AXNodeData* same_node =
        FindNodeByHtmlId(tree_update, "same_origin_canvas");
    const ui::AXNodeData* cross_node =
        FindNodeByHtmlId(tree_update, "cross_origin_canvas");
    if (!same_node || !cross_node) {
      return false;
    }
    same_origin_annotation = same_node->GetStringAttribute(
        ax::mojom::StringAttribute::kCanvasAnnotation);
    cross_origin_annotation = cross_node->GetStringAttribute(
        ax::mojom::StringAttribute::kCanvasAnnotation);
    return !same_origin_annotation.empty();
  }));
  EXPECT_EQ(same_origin_annotation, "ABC\nDEF\nGHI\nJKL");
  EXPECT_TRUE(cross_origin_annotation.empty());

  // Tainting the annotated same-origin canvas must immediately purge the
  // cached annotation from the accessibility tree.
  ASSERT_TRUE(content::ExecJs(web_contents(), "taintSameOriginCanvas();"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetCanvasAnnotationByHtmlId(web_contents(), "same_origin_canvas") ==
           "";
  }));

  // Same-origin text drawn via `fillText()` onto the tainted canvas is still
  // surfaced from rendered text without reviving stale annotation text.
  ASSERT_TRUE(
      content::ExecJs(web_contents(), "drawRenderedTextOnTaintedCanvas();"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetCanvasAnnotationByHtmlId(web_contents(), "same_origin_canvas") ==
           "SameOriginLabel";
  }));
}

#endif  // ANNOTATION_LIBRARY_AVAILABLE_FOR_TESTS

}  // namespace
