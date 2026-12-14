// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/extensions/extension_install_dialog_view.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/message_formatter.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_install_prompt.h"
#include "chrome/browser/extensions/extension_install_prompt_show_params.h"
#include "chrome/browser/extensions/extension_install_prompt_test_helper.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/webstore_installer_test.h"
#include "chrome/browser/extensions/webstore_reinstaller.h"
#include "chrome/browser/picture_in_picture/document_picture_in_picture_mixin_test_base.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_occlusion_tracker.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/extensions/expandable_container_view.h"
#include "chrome/browser/ui/views/extensions/expandable_site_list_view.h"
#include "chrome/browser/ui/views/extensions/extension_permissions_view.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/extensions/extension_test_util.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/constrained_window/constrained_window_views.h"
#include "content/public/browser/document_picture_in_picture_window_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_icon_manager.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/browser/webstore_data_fetcher.h"
#include "extensions/browser/webstore_install_result.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_urls.h"
#include "extensions/common/permissions/permission_message_provider.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/strings/grit/extensions_strings.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/controls/link.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/scrollbar/scroll_bar.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/metrics.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/dialog_delegate.h"
#include "ui/views/window/non_client_view.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

using extensions::InstallPromptData;
using extensions::PermissionIDSet;
using extensions::PermissionMessage;
using extensions::PermissionMessages;
using extensions::PermissionSet;

namespace {
// The following values are used to mock a protobuf response to the item
// snippets API and should match the values for the test extension stored in
// "chrome/test/data/extensions/api_test/webstore_inline_install/extension".
constexpr char kMockTitle[] = "Inline Install Test Extension";
constexpr char kMockUserCountString[] = "371,674";
constexpr double kMockAverageRating = 4.36;
constexpr int kMockRatingCount = 788;
constexpr char kMockRatingCountString[] = "788";
constexpr char kMockLogoUri[] = "webstore_inline_install/extension/icon.png";
constexpr char kMockManifest[] = R"({
  "name": "Inline Install Test Extension",
  "version": "0.1",
  "manifest_version": 2,
  "icons": {"128": "icon.png"},
  "permissions":["tabs"]
})";

std::unique_ptr<extensions::FetchItemSnippetResponse> CreateMockResponse(
    const extensions::ExtensionId& id) {
  auto mock_response = std::make_unique<extensions::FetchItemSnippetResponse>();
  mock_response->set_item_id(id);
  mock_response->set_title(kMockTitle);
  mock_response->set_manifest(kMockManifest);
  mock_response->set_logo_uri(kMockLogoUri);
  mock_response->set_user_count_string(kMockUserCountString);
  mock_response->set_rating_count_string(kMockRatingCountString);
  mock_response->set_rating_count(kMockRatingCount);
  mock_response->set_average_rating(kMockAverageRating);

  return mock_response;
}

void CloseAndWait(views::Widget* widget) {
  views::test::WidgetDestroyedWaiter waiter(widget);
  widget->Close();
  waiter.Wait();
}

class WidgetBoundsEqualWaiter : public views::WidgetObserver {
 public:
  explicit WidgetBoundsEqualWaiter(views::Widget* widget,
                                   gfx::Rect target_bounds)
      : target_bounds_(target_bounds) {
    observation_.Observe(widget);
  }

  void Wait() { run_loop_.Run(); }

  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& bounds) override {
    if (bounds == target_bounds_) {
      run_loop_.Quit();
    }
  }

 private:
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
  gfx::Rect target_bounds_;
  base::RunLoop run_loop_;
};

}  // namespace

class ExtensionInstallDialogViewTestBase
    : public extensions::ExtensionBrowserTest {
 public:
  ExtensionInstallDialogViewTestBase(
      const ExtensionInstallDialogViewTestBase&) = delete;
  ExtensionInstallDialogViewTestBase& operator=(
      const ExtensionInstallDialogViewTestBase&) = delete;

 protected:
  ExtensionInstallDialogViewTestBase();

  void SetUpOnMainThread() override;
  void TearDownOnMainThread() override;

  // Creates and returns an install prompt of |prompt_type|.
  std::unique_ptr<InstallPromptData> CreatePrompt(
      InstallPromptData::PromptType prompt_type);
  std::unique_ptr<InstallPromptData> CreatePrompt(
      InstallPromptData::PromptType prompt_type,
      const extensions::Extension* extension);

  content::WebContents* web_contents() { return web_contents_.get(); }

 private:
  raw_ptr<const extensions::Extension> extension_;
  base::WeakPtr<content::WebContents> web_contents_;
};

ExtensionInstallDialogViewTestBase::ExtensionInstallDialogViewTestBase()
    : extension_(nullptr) {}

void ExtensionInstallDialogViewTestBase::SetUpOnMainThread() {
  extensions::ExtensionBrowserTest::SetUpOnMainThread();

  extension_ = LoadExtension(test_data_dir_.AppendASCII(
      "install_prompt/permissions_scrollbar_regression"));

  web_contents_ =
      browser()->GetTabStripModel()->GetWebContentsAt(0)->GetWeakPtr();
}

void ExtensionInstallDialogViewTestBase::TearDownOnMainThread() {
  extension_ = nullptr;
  web_contents_.reset();
  extensions::ExtensionBrowserTest::TearDownOnMainThread();
}

std::unique_ptr<InstallPromptData>
ExtensionInstallDialogViewTestBase::CreatePrompt(
    InstallPromptData::PromptType prompt_type) {
  return CreatePrompt(prompt_type, extension_);
}

std::unique_ptr<InstallPromptData>
ExtensionInstallDialogViewTestBase::CreatePrompt(
    InstallPromptData::PromptType prompt_type,
    const extensions::Extension* extension) {
  std::unique_ptr<InstallPromptData> prompt =
      std::make_unique<InstallPromptData>(prompt_type);
  prompt->set_extension(extension);

  std::unique_ptr<extensions::ExtensionIconManager> icon_manager(
      new extensions::ExtensionIconManager());
  prompt->set_icon(icon_manager->GetIcon(extension->id()));

  return prompt;
}

class ScrollbarTest : public ExtensionInstallDialogViewTestBase {
 public:
  ScrollbarTest(const ScrollbarTest&) = delete;
  ScrollbarTest& operator=(const ScrollbarTest&) = delete;

 protected:
  ScrollbarTest() = default;

  ExtensionInstallDialogView* ShowDialog(
      std::unique_ptr<InstallPromptData> prompt);
  bool IsScrollbarVisible(std::unique_ptr<InstallPromptData> prompt);
  std::unique_ptr<InstallPromptData> CreatePromptWithDetails(
      size_t detail_count);
  ExpandableContainerView* FindExpandableContainerView(views::View* root);
  [[nodiscard]] bool ToggleDetailsAndWaitForLayout(
      ExtensionInstallDialogView* dialog,
      ExpandableContainerView* expandable);
};

ExtensionInstallDialogView* ScrollbarTest::ShowDialog(
    std::unique_ptr<InstallPromptData> prompt) {
  auto dialog = std::make_unique<ExtensionInstallDialogView>(
      std::make_unique<ExtensionInstallPromptShowParams>(web_contents()),
      base::DoNothing(), std::move(prompt));
  ExtensionInstallDialogView* dialog_ptr = dialog.get();

  // Create the modal view around the install dialog view.
  views::Widget* modal = constrained_window::CreateBrowserModalDialogViews(
      std::move(dialog), web_contents()->GetTopLevelNativeWindow());
  modal->Show();
  content::RunAllTasksUntilIdle();
  views::test::RunScheduledLayout(modal);

  return dialog_ptr;
}

bool ScrollbarTest::IsScrollbarVisible(
    std::unique_ptr<InstallPromptData> prompt) {
  ExtensionInstallDialogView* dialog = ShowDialog(std::move(prompt));
  const bool is_visible =
      dialog->scroll_view()->vertical_scroll_bar()->GetVisible();
  CloseAndWait(dialog->GetWidget());
  return is_visible;
}

std::unique_ptr<InstallPromptData> ScrollbarTest::CreatePromptWithDetails(
    size_t detail_count) {
  std::vector<std::u16string> details;
  details.reserve(detail_count);
  for (size_t i = 0; i < detail_count; ++i) {
    details.push_back(u"Detailed permission " + base::NumberToString16(i));
  }
  PermissionMessages permissions;
  permissions.emplace_back(u"Permission with details", PermissionIDSet(),
                           std::move(details));
  std::unique_ptr<InstallPromptData> prompt =
      CreatePrompt(InstallPromptData::PERMISSIONS_PROMPT);
  prompt->AddPermissionMessages(permissions);
  return prompt;
}

ExpandableContainerView* ScrollbarTest::FindExpandableContainerView(
    views::View* root) {
  if (auto* expandable = views::AsViewClass<ExpandableContainerView>(root)) {
    return expandable;
  }
  for (views::View* child : root->children()) {
    if (auto* expandable = FindExpandableContainerView(child)) {
      return expandable;
    }
  }
  return nullptr;
}

bool ScrollbarTest::ToggleDetailsAndWaitForLayout(
    ExtensionInstallDialogView* dialog,
    ExpandableContainerView* expandable) {
  views::Widget* widget = dialog->GetWidget();
  expandable->ToggleDetailLevelForTest();
  const gfx::Size expected_size = widget->non_client_view()->GetPreferredSize();
  if (!base::test::RunUntil([&]() {
        return widget->GetWindowBoundsInScreen().size() == expected_size;
      })) {
    return false;
  }
  views::test::RunScheduledLayout(widget);
  return true;
}

// Tests that a scrollbar _is_ shown for an excessively long extension
// install prompt.
IN_PROC_BROWSER_TEST_F(ScrollbarTest, LongPromptScrollbar) {
  std::u16string permission_string(u"Test");
  PermissionMessages permissions;
  for (int i = 0; i < 20; i++) {
    permissions.emplace_back(permission_string, PermissionIDSet());
  }
  std::unique_ptr<InstallPromptData> prompt =
      CreatePrompt(InstallPromptData::PERMISSIONS_PROMPT);
  prompt->AddPermissionMessages(permissions);
  ASSERT_TRUE(IsScrollbarVisible(std::move(prompt)))
      << "Scrollbar is not visible";
}

// Tests that a scrollbar isn't shown for this regression case.
// See crbug.com/40370895 for details.
// TODO(http://crbug.com/41473520): Flaky on some Mac release bots.
#if BUILDFLAG(IS_MAC) && defined(NDEBUG)
#define MAYBE_ScrollbarRegression DISABLED_ScrollbarRegression
#else
#define MAYBE_ScrollbarRegression ScrollbarRegression
#endif
IN_PROC_BROWSER_TEST_F(ScrollbarTest, MAYBE_ScrollbarRegression) {
  std::u16string permission_string(
      u"Read and modify your data on *.facebook.com");
  PermissionMessages permissions;
  permissions.emplace_back(permission_string, PermissionIDSet());
  std::unique_ptr<InstallPromptData> prompt =
      CreatePrompt(InstallPromptData::PERMISSIONS_PROMPT);
  prompt->AddPermissionMessages(permissions);
  ASSERT_FALSE(IsScrollbarVisible(std::move(prompt))) << "Scrollbar is visible";
}

// Tests that permissions taller than the legacy 192dp dialog scroll height but
// within the 448dp modal dialog maximum scroll height expand the dialog without
// showing a vertical scrollbar.
IN_PROC_BROWSER_TEST_F(ScrollbarTest,
                       PromptWithinModalMaxHeightHasNoScrollbar) {
  PermissionMessages permissions;
  for (int i = 0; i < 10; ++i) {
    permissions.emplace_back(u"Test", PermissionIDSet());
  }
  std::unique_ptr<InstallPromptData> prompt =
      CreatePrompt(InstallPromptData::PERMISSIONS_PROMPT);
  prompt->AddPermissionMessages(permissions);

  ExtensionInstallDialogView* dialog = ShowDialog(std::move(prompt));
  const views::LayoutProvider* provider = views::LayoutProvider::Get();
  const int legacy_max_height = provider->GetDistanceMetric(
      views::DISTANCE_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT);
  const int modal_max_height = provider->GetDistanceMetric(
      views::DISTANCE_MODAL_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT);

  EXPECT_GT(dialog->scroll_view()->height(), legacy_max_height);
  EXPECT_LE(dialog->scroll_view()->height(), modal_max_height);
  EXPECT_EQ(dialog->scroll_view()->height(),
            dialog->scroll_view()->contents()->height());
  EXPECT_FALSE(dialog->scroll_view()->vertical_scroll_bar()->GetVisible());

  CloseAndWait(dialog->GetWidget());
}

// Tests that expanding and collapsing permission details dynamically grows and
// shrinks the outer dialog widget without showing a scrollbar while within the
// 448dp modal maximum scroll height.
IN_PROC_BROWSER_TEST_F(ScrollbarTest,
                       ExpandAndCollapseDetailsResizesDialogWithoutScrollbar) {
  ExtensionInstallDialogView* dialog = ShowDialog(CreatePromptWithDetails(10));
  ExpandableContainerView* expandable = FindExpandableContainerView(dialog);
  ASSERT_TRUE(expandable);

  const views::LayoutProvider* provider = views::LayoutProvider::Get();
  const int legacy_max_height = provider->GetDistanceMetric(
      views::DISTANCE_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT);
  const int modal_max_height = provider->GetDistanceMetric(
      views::DISTANCE_MODAL_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT);

  const int initial_widget_height =
      dialog->GetWidget()->GetWindowBoundsInScreen().height();
  const int initial_scroll_height = dialog->scroll_view()->height();
  ASSERT_LT(initial_scroll_height, modal_max_height);
  EXPECT_FALSE(dialog->scroll_view()->vertical_scroll_bar()->GetVisible());

  // Expand "Show all": both the scroll view and outer widget should grow by the
  // same delta without showing a scrollbar.
  ASSERT_TRUE(ToggleDetailsAndWaitForLayout(dialog, expandable));
  const int expanded_widget_height =
      dialog->GetWidget()->GetWindowBoundsInScreen().height();
  const int expanded_scroll_height = dialog->scroll_view()->height();
  EXPECT_GT(expanded_scroll_height, initial_scroll_height);
  EXPECT_GT(expanded_scroll_height, legacy_max_height);
  EXPECT_LE(expanded_scroll_height, modal_max_height);
  EXPECT_EQ(expanded_widget_height - initial_widget_height,
            expanded_scroll_height - initial_scroll_height);
  EXPECT_FALSE(dialog->scroll_view()->vertical_scroll_bar()->GetVisible());

  // Collapse "Show less": both should shrink back to their initial heights.
  ASSERT_TRUE(ToggleDetailsAndWaitForLayout(dialog, expandable));
  EXPECT_EQ(dialog->GetWidget()->GetWindowBoundsInScreen().height(),
            initial_widget_height);
  EXPECT_EQ(dialog->scroll_view()->height(), initial_scroll_height);
  EXPECT_FALSE(dialog->scroll_view()->vertical_scroll_bar()->GetVisible());

  CloseAndWait(dialog->GetWidget());
}

// Tests that expanding permission details past the modal maximum scroll height
// caps the scroll view and outer widget height and shows a vertical scrollbar,
// then shrinks back down when collapsed.
IN_PROC_BROWSER_TEST_F(
    ScrollbarTest,
    ExpandDetailsBeyondModalMaxHeightCapsHeightAndShowsScrollbar) {
  ExtensionInstallDialogView* dialog = ShowDialog(CreatePromptWithDetails(30));
  ExpandableContainerView* expandable = FindExpandableContainerView(dialog);
  ASSERT_TRUE(expandable);

  const views::LayoutProvider* provider = views::LayoutProvider::Get();
  const int legacy_max_height = provider->GetDistanceMetric(
      views::DISTANCE_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT);
  const int modal_max_height = provider->GetDistanceMetric(
      views::DISTANCE_MODAL_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT);
  const int max_scroll_height = dialog->scroll_view()->GetMaxHeight();
  EXPECT_GE(max_scroll_height, legacy_max_height);
  EXPECT_LE(max_scroll_height, modal_max_height);

  const int initial_widget_height =
      dialog->GetWidget()->GetWindowBoundsInScreen().height();
  const int initial_scroll_height = dialog->scroll_view()->height();
  ASSERT_LT(initial_scroll_height, max_scroll_height);
  EXPECT_FALSE(dialog->scroll_view()->vertical_scroll_bar()->GetVisible());

  // Expand "Show all" past `max_scroll_height`: scroll view caps at
  // `max_scroll_height` with a visible vertical scrollbar, and outer widget
  // grows only up to the cap.
  ASSERT_TRUE(ToggleDetailsAndWaitForLayout(dialog, expandable));
  const int expanded_widget_height =
      dialog->GetWidget()->GetWindowBoundsInScreen().height();
  EXPECT_EQ(dialog->scroll_view()->height(), max_scroll_height);
  EXPECT_GT(dialog->scroll_view()->contents()->height(), max_scroll_height);
  EXPECT_EQ(expanded_widget_height - initial_widget_height,
            max_scroll_height - initial_scroll_height);
  EXPECT_TRUE(dialog->scroll_view()->vertical_scroll_bar()->GetVisible());

  // Collapse "Show less": outer widget shrinks back and scrollbar hides.
  ASSERT_TRUE(ToggleDetailsAndWaitForLayout(dialog, expandable));
  EXPECT_EQ(dialog->GetWidget()->GetWindowBoundsInScreen().height(),
            initial_widget_height);
  EXPECT_EQ(dialog->scroll_view()->height(), initial_scroll_height);
  EXPECT_FALSE(dialog->scroll_view()->vertical_scroll_bar()->GetVisible());

  CloseAndWait(dialog->GetWidget());
}

class ExtensionInstallDialogViewTest
    : public ExtensionInstallDialogViewTestBase {
 public:
  ExtensionInstallDialogViewTest() = default;
  ExtensionInstallDialogViewTest(const ExtensionInstallDialogViewTest&) =
      delete;
  ExtensionInstallDialogViewTest& operator=(
      const ExtensionInstallDialogViewTest&) = delete;

 protected:
  ExtensionInstallDialogView* CreateAndShowPrompt(
      ExtensionInstallPromptTestHelper* helper) {
    auto dialog = std::make_unique<ExtensionInstallDialogView>(
        std::make_unique<ExtensionInstallPromptShowParams>(web_contents()),
        helper->GetCallback(), CreatePrompt(InstallPromptData::INSTALL_PROMPT));
    ExtensionInstallDialogView* delegate_view = dialog.get();

    views::Widget* modal_dialog = views::DialogDelegate::CreateDialogWidget(
        dialog.release(), gfx::NativeWindow(),
        platform_util::GetViewForWindow(
            browser()->GetWindow()->GetNativeWindow()));
    modal_dialog->Show();

    return delegate_view;
  }
};

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewTest, NotifyDelegate) {
  {
    // User presses install. Note that we have to wait for the 0ms delay for the
    // install button to become enabled, hence the RunLoop later.
    ExtensionInstallDialogView::SetInstallButtonDelayForTesting(0);
    ExtensionInstallPromptTestHelper helper;
    ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);
    base::RunLoop().RunUntilIdle();
    delegate_view->AcceptDialog();
    EXPECT_EQ(ExtensionInstallPrompt::Result::ACCEPTED, helper.result());
  }
  {
    // User presses cancel.
    ExtensionInstallPromptTestHelper helper;
    ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);
    delegate_view->CancelDialog();
    EXPECT_EQ(ExtensionInstallPrompt::Result::USER_CANCELED, helper.result());
  }
  {
    // Dialog is closed without the user explicitly choosing to proceed or
    // cancel.
    ExtensionInstallPromptTestHelper helper;
    ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);
    // Note that the close button isn't present, but the dialog can still be
    // closed this way via Esc.
    EXPECT_FALSE(delegate_view->ShouldShowCloseButton());
    CloseAndWait(delegate_view->GetWidget());
    // TODO(devlin): Should this be ABORTED?
    EXPECT_EQ(ExtensionInstallPrompt::Result::USER_CANCELED, helper.result());
  }
}

// Regression test for crbug.com/40059470. Tests that the originating web
// contents are activated and the installation prompt is shown there, if the
// user switches the tab after starting the installation.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewTest,
                       ActivateWebContentsOnTabChange) {
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  content::WebContents* originating_web_contents =
      tab_strip_model->GetActiveWebContents();

  AddBlankTabAndShow(browser());
  ASSERT_NE(tab_strip_model->GetActiveWebContents(), originating_web_contents);

  base::RunLoop run_loop;
  auto show_dialog_callback =
      [&](std::unique_ptr<ExtensionInstallPromptShowParams> show_params,
          ExtensionInstallPrompt::DoneCallback done_callback,
          std::unique_ptr<InstallPromptData> prompt) {
        // show_params_weak won't be dangling till the dialog is closed.
        ExtensionInstallPromptShowParams* show_params_weak = show_params.get();
        std::move(ExtensionInstallPrompt::GetDefaultShowDialogCallback())
            .Run(std::move(show_params), /*done_callback=*/base::DoNothing(),
                 std::move(prompt));

        // Ensure that show_params has the correct parent window and the
        // originating web contents are activated.
        EXPECT_TRUE(show_params_weak->GetParentWindow());
        EXPECT_EQ(show_params_weak->GetParentWindow(),
                  browser()->GetWindow()->GetNativeWindow());
        EXPECT_EQ(tab_strip_model->GetActiveWebContents(),
                  originating_web_contents);
        run_loop.Quit();
      };

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test extension").Build();
  ExtensionInstallPrompt prompt(
      originating_web_contents,
      std::make_unique<InstallPromptData>(InstallPromptData::INSTALL_PROMPT));
  prompt.ShowDialog(/*install_callback=*/base::DoNothing(), extension.get(),
                    /*icon=*/nullptr,
                    base::BindLambdaForTesting(show_dialog_callback));
  run_loop.Run();
}

// Verifies that the "Add extension" button is disabled initially, but
// re-enabled after a short time delay.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewTest, InstallButtonDelay) {
  ExtensionInstallDialogView::SetInstallButtonDelayForTesting(0);
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);

  // Check that dialog is visible.
  EXPECT_TRUE(delegate_view->GetVisible());

  // Check initial button states.
  EXPECT_FALSE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  EXPECT_TRUE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kCancel));
  EXPECT_TRUE(delegate_view->GetInitiallyFocusedView()->HasFocus());

  // Check OK button state after timeout to verify that it is re-enabled.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  // Ensure default button (cancel) has focus.
  EXPECT_TRUE(delegate_view->GetInitiallyFocusedView()->HasFocus());
  CloseAndWait(delegate_view->GetWidget());
}

// Regression test for https://crbug.com/40055612: Ensures that while an
// ExtensionInstallDialogView is visible, it does not (and cannot) refer to its
// originator tab/WebContents after the tab's closure.
//
// Note that the tab's closure is not typically possible by user interaction.
// However, it can occur by other means:
//   a) chrome.tabs.remove() or
//   b) window.close() from devtools (See repro in crbug).
// This test uses CloseWebContentsAt to mimic that behavior.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewTest,
                       TabClosureClearsWebContentsFromDialogView) {
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  content::WebContents* originator_contents =
      tab_strip_model->GetActiveWebContents();
  ASSERT_TRUE(delegate_view->GetShowParamsForTesting());
  EXPECT_EQ(originator_contents,
            delegate_view->GetShowParamsForTesting()->GetParentWebContents());

  // Add a second tab.
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1, true);
  {
    // Close the first tab that results in install dialog moving to the second
    // tab.
    content::WebContentsDestroyedWatcher tab_destroyed_watcher(
        originator_contents);
    int previous_tab_count = tab_strip_model->count();
    tab_strip_model->CloseWebContents(originator_contents,
                                      TabCloseTypes::CLOSE_NONE);
    EXPECT_EQ(previous_tab_count - 1, tab_strip_model->count());
    tab_destroyed_watcher.Wait();
  }

  class TabAddedObserver : public TabStripModelObserver {
   public:
    explicit TabAddedObserver(TabStripModel* tab_strip_model) {
      tab_strip_model->AddObserver(this);
    }

    void WaitForWebstoreTabAdded() { run_loop_.Run(); }

    // TabStripModelObserver:
    void OnTabStripModelChanged(
        TabStripModel* tab_strip_model,
        const TabStripModelChange& change,
        const TabStripSelectionChange& selection) override {
      if (change.type() != TabStripModelChange::kInserted) {
        return;
      }

      for (const auto& contents : change.GetInsert()->contents) {
        // Note: GetVisibleURL() is used instead of GetLastCommittedURL() for
        // simplicity's sake as this test doesn't serve webstore url and
        // the url doesn't commit.
        const GURL& url = contents.contents->GetVisibleURL();
        if (url.GetHost() ==
            extension_urls::GetNewWebstoreLaunchURL().GetHost()) {
          run_loop_.Quit();
          return;
        }
      }
    }

   private:
    base::RunLoop run_loop_;
  };

  // The dialog remains visible even though |originator_contents| is gone. Note
  // that this doesn't seem quite intuitive, but this is how things are at the
  // moment. See crbug.com/40055612 for details.
  EXPECT_TRUE(delegate_view->GetVisible());

  EXPECT_EQ(nullptr,
            delegate_view->GetShowParamsForTesting()->GetParentWebContents());

  // Click webstore link.
  {
    TabAddedObserver observer(tab_strip_model);
    delegate_view->ClickLinkForTesting();
    observer.WaitForWebstoreTabAdded();
  }

  CloseAndWait(delegate_view->GetWidget());
}

class ExtensionInstallDialogViewInteractiveBrowserTest
    : public DialogBrowserTest {
 public:
  ExtensionInstallDialogViewInteractiveBrowserTest() {
    feature_list_.InitAndEnableFeature(
        extensions_features::kExtensionInstallSiteAccessOptions);
  }

  ExtensionInstallDialogViewInteractiveBrowserTest(
      const ExtensionInstallDialogViewInteractiveBrowserTest&) = delete;
  ExtensionInstallDialogViewInteractiveBrowserTest& operator=(
      const ExtensionInstallDialogViewInteractiveBrowserTest&) = delete;

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
    extensions::ChromeTestExtensionLoader loader(browser()->GetProfile());
    base::FilePath test_data_dir;
    base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir);
    scoped_refptr<const extensions::Extension> extension = loader.LoadExtension(
        test_data_dir.AppendASCII("extensions/uitest/long_name"));

    SkBitmap icon;
    // The dialog will downscale large images.
    icon.allocN32Pixels(800, 800);
    icon.eraseARGB(255, 128, 255, 128);

    auto prompt = std::make_unique<InstallPromptData>(type_);
    // The invoke UI tests can either directly set permission messages to easily
    // test different potential edge cases, or use a proper permission set which
    // goes through the standard flow to generate the messages.
    if (permission_set_) {
      prompt->AddPermissionSet(*permission_set_);
    } else {
      prompt->AddPermissionMessages(permission_messages_);
    }

    if (from_webstore_) {
      prompt->SetWebstoreData("69,420", true, 2.5, 37, "37");
    }

    ExtensionInstallDialogView::SetInstallButtonDelayForTesting(0);
    auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
    auto install_prompt = std::make_unique<ExtensionInstallPrompt>(
        web_contents, std::move(prompt));
    install_prompt->ShowDialog(base::DoNothing(), extension.get(), &icon,
                               ExtensionInstallPrompt::ShowDialogCallback());
    base::RunLoop().RunUntilIdle();
  }

  void set_from_webstore() { from_webstore_ = true; }

  void set_type(InstallPromptData::PromptType type) { type_ = type; }

  void SetPermissionSet(std::unique_ptr<PermissionSet> permissions) {
    permission_set_ = std::move(permissions);
  }

  void AddPermission(std::string permission) {
    permission_messages_.emplace_back(base::ASCIIToUTF16(permission),
                                      PermissionIDSet());
  }

  void AddPermissionWithDetails(
      std::string main_permission,
      std::vector<std::u16string> detailed_permissions) {
    permission_messages_.emplace_back(base::ASCIIToUTF16(main_permission),
                                      PermissionIDSet(),
                                      std::move(detailed_permissions));
  }

 private:
  InstallPromptData::PromptType type_ = InstallPromptData::INSTALL_PROMPT;
  bool from_webstore_ = false;
  std::unique_ptr<PermissionSet> permission_set_;
  PermissionMessages permission_messages_;

  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewInteractiveBrowserTest,
                       InvokeUi_Simple) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewInteractiveBrowserTest,
                       InvokeUi_External) {
  set_type(InstallPromptData::EXTERNAL_INSTALL_PROMPT);
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewInteractiveBrowserTest,
                       InvokeUi_ExternalWithPermission) {
  set_type(InstallPromptData::EXTERNAL_INSTALL_PROMPT);
  AddPermission("Example permission");
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewInteractiveBrowserTest,
                       InvokeUi_ReEnable) {
  set_type(InstallPromptData::RE_ENABLE_PROMPT);
  AddPermission("Example permission");
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewInteractiveBrowserTest,
                       InvokeUi_MultilinePermission) {
  AddPermission(
      "In the shade of the house, in the sunshine of the riverbank "
      "near the boats, in the shade of the Sal-wood forest, in the "
      "shade of the fig tree is where Siddhartha grew up");
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewInteractiveBrowserTest,
                       InvokeUi_ManyPermissions) {
  for (int i = 0; i < 20; i++) {
    AddPermission("Example permission");
  }
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewInteractiveBrowserTest,
                       InvokeUi_DetailedPermission) {
  AddPermissionWithDetails("Example header permission",
                           {u"Detailed permission 1", u"Detailed permission 2",
                            u"Very very very very very very long detailed "
                            u"permission that wraps to a new line",
                            u"Detailed permission 4"});
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewInteractiveBrowserTest,
                       InvokeUi_WithWithholdingOption) {
  // The permissions withholding UI requires a proper permission set to be used,
  // as it checks for host permissions to determine if it should be shown.
  auto permissions = std::make_unique<PermissionSet>(
      extensions::APIPermissionSet(), extensions::ManifestPermissionSet(),
      extensions::URLPatternSet(
          {URLPattern(extensions::Extension::kValidHostPermissionSchemes,
                      "http://example.com/*")}),
      extensions::URLPatternSet());
  SetPermissionSet(std::move(permissions));
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewInteractiveBrowserTest,
                       InvokeUi_AllInfoTypes) {
  AddPermission("Example permission");
  AddPermissionWithDetails(
      "This permission has details",
      {u"Detailed permission 1", u"Detailed permission 2"});
  ShowAndVerifyUi();
}

class ExtensionInstallDialogViewOnUninstallationTest
    : public ExtensionInstallDialogViewTest {
 public:
  ExtensionInstallDialogViewOnUninstallationTest() = default;
  ExtensionInstallDialogViewOnUninstallationTest(
      const ExtensionInstallDialogViewOnUninstallationTest&) = delete;
  ExtensionInstallDialogViewOnUninstallationTest& operator=(
      const ExtensionInstallDialogViewOnUninstallationTest&) = delete;

 protected:
  void UninstallExtension(const std::string& extension_id);
};

void ExtensionInstallDialogViewOnUninstallationTest::UninstallExtension(
    const std::string& extension_id) {
  extensions::TestExtensionRegistryObserver observer(
      extensions::ExtensionRegistry::Get(browser()->GetProfile()),
      extension_id);
  extensions::ExtensionRegistrar::Get(browser()->GetProfile())
      ->UninstallExtension(
          extension_id,
          extensions::UninstallReason::UNINSTALL_REASON_FOR_TESTING, nullptr);
  observer.WaitForExtensionUninstalled();
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewOnUninstallationTest,
                       UninstallingExtensionClosesDialog) {
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII(
          "install_prompt/dialog_on_uninstall/same_extension"));
  ASSERT_TRUE(extension);
  std::unique_ptr<InstallPromptData> prompt =
      CreatePrompt(InstallPromptData::REPAIR_PROMPT, extension);
  ExtensionInstallDialogView* dialog = new ExtensionInstallDialogView(
      std::make_unique<ExtensionInstallPromptShowParams>(web_contents()),
      base::DoNothing(), std::move(prompt));

  views::Widget* modal_dialog = views::DialogDelegate::CreateDialogWidget(
      dialog, gfx::NativeWindow(),
      platform_util::GetViewForWindow(
          browser()->GetWindow()->GetNativeWindow()));
  ASSERT_TRUE(modal_dialog);
  views::test::WidgetDestroyedWaiter dialog_observer(modal_dialog);
  modal_dialog->Show();
  EXPECT_FALSE(modal_dialog->IsClosed());
  UninstallExtension(extension->id());
  dialog_observer.Wait();
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewOnUninstallationTest,
                       UninstallingOtherExtensionDoesNotCloseDialog) {
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII(
          "install_prompt/dialog_on_uninstall/same_extension"));
  const extensions::Extension* other_extension =
      LoadExtension(test_data_dir_.AppendASCII(
          "install_prompt/dialog_on_uninstall/other_extension"));
  ASSERT_TRUE(extension);
  ASSERT_TRUE(other_extension);
  std::unique_ptr<InstallPromptData> prompt =
      CreatePrompt(InstallPromptData::REPAIR_PROMPT, extension);
  ExtensionInstallDialogView* dialog = new ExtensionInstallDialogView(
      std::make_unique<ExtensionInstallPromptShowParams>(web_contents()),
      base::DoNothing(), std::move(prompt));

  views::Widget* modal_dialog = views::DialogDelegate::CreateDialogWidget(
      dialog, gfx::NativeWindow(),
      platform_util::GetViewForWindow(
          browser()->GetWindow()->GetNativeWindow()));
  ASSERT_TRUE(modal_dialog);
  views::test::WidgetDestroyedWaiter dialog_observer(modal_dialog);
  modal_dialog->Show();
  EXPECT_FALSE(modal_dialog->IsClosed());
  UninstallExtension(other_extension->id());
  ASSERT_TRUE(modal_dialog);
  modal_dialog->Close();
  dialog_observer.Wait();
}

class ExtensionInstallDialogRatingsSectionTest
    : public ExtensionInstallDialogViewTest {
 public:
  ExtensionInstallDialogRatingsSectionTest() = default;

  ExtensionInstallDialogRatingsSectionTest(
      const ExtensionInstallDialogRatingsSectionTest&) = delete;
  ExtensionInstallDialogRatingsSectionTest& operator=(
      const ExtensionInstallDialogRatingsSectionTest&) = delete;

  void TestRatingsSectionA11y(int num_ratings,
                              double average_rating,
                              const std::string& expected_text);
};

void ExtensionInstallDialogRatingsSectionTest::TestRatingsSectionA11y(
    int num_ratings,
    double average_rating,
    const std::string& expected_text) {
  SCOPED_TRACE(base::StringPrintf(
      "Testing with %d ratings, %f average rating. Expected text: '%s'.",
      num_ratings, average_rating, expected_text.c_str()));
  std::unique_ptr<InstallPromptData> prompt =
      CreatePrompt(InstallPromptData::REPAIR_PROMPT);
  prompt->SetWebstoreData("1,234", true, average_rating, num_ratings,
                          base::NumberToString(num_ratings));

  ExtensionInstallDialogView* dialog = new ExtensionInstallDialogView(
      std::make_unique<ExtensionInstallPromptShowParams>(web_contents()),
      base::DoNothing(), std::move(prompt));

  views::Widget* modal_dialog = views::DialogDelegate::CreateDialogWidget(
      dialog, gfx::NativeWindow(),
      platform_util::GetViewForWindow(
          browser()->GetWindow()->GetNativeWindow()));
  modal_dialog->Show();

  views::View* rating_view = modal_dialog->non_client_view()->GetViewByID(
      ExtensionInstallDialogView::kRatingsViewId);
  ASSERT_TRUE(rating_view);
  {
    ui::AXNodeData node_data;
    rating_view->GetViewAccessibility().GetAccessibleNodeData(&node_data);
    EXPECT_EQ(ax::mojom::Role::kStaticText, node_data.role);
    EXPECT_EQ(expected_text,
              node_data.GetStringAttribute(ax::mojom::StringAttribute::kName));

    if (num_ratings == 0) {
      EXPECT_EQ(rating_view->GetViewAccessibility().GetCachedName(),
                l10n_util::GetStringUTF16(
                    IDS_EXTENSION_PROMPT_NO_RATINGS_ACCESSIBLE_TEXT));
    } else {
      EXPECT_EQ(rating_view->GetViewAccessibility().GetCachedName(),
                base::i18n::MessageFormatter::FormatWithNumberedArgs(
                    l10n_util::GetStringUTF16(
                        IDS_EXTENSION_PROMPT_RATING_ACCESSIBLE_TEXT),
                    average_rating, num_ratings));
    }
  }

  for (views::View* child : rating_view->children()) {
    ui::AXNodeData node_data;
    child->GetViewAccessibility().GetAccessibleNodeData(&node_data);
    EXPECT_EQ(ax::mojom::Role::kNone, node_data.role);
  }

  CloseAndWait(modal_dialog);
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogRatingsSectionTest,
                       RatingsSectionA11y) {
  TestRatingsSectionA11y(400, 3.297, "Rated 3.3 by 400 users.");
  TestRatingsSectionA11y(1, 1.0, "Rated 1.0 by one user.");
  TestRatingsSectionA11y(0, 0.0, "Not yet rated by any users.");
}

class ExtensionInstallDialogSiteAccessTestBase
    : public ExtensionInstallDialogViewTestBase {
 public:
  ExtensionInstallDialogSiteAccessTestBase() = default;
  ExtensionInstallDialogSiteAccessTestBase(
      const ExtensionInstallDialogSiteAccessTestBase&) = delete;
  ExtensionInstallDialogSiteAccessTestBase& operator=(
      const ExtensionInstallDialogSiteAccessTestBase&) = delete;

 protected:
  ExtensionInstallDialogView* CreateAndShowPromptWithHosts(
      ExtensionInstallPromptTestHelper* helper,
      const std::vector<std::string>& host_patterns,
      extensions::APIPermissionSet api_permissions =
          extensions::APIPermissionSet()) {
    std::unique_ptr<InstallPromptData> prompt =
        CreatePrompt(InstallPromptData::INSTALL_PROMPT);
    extensions::URLPatternSet explicit_hosts;
    for (const std::string& pattern : host_patterns) {
      explicit_hosts.AddPattern(URLPattern(
          extensions::Extension::kValidHostPermissionSchemes, pattern));
    }
    if (!explicit_hosts.is_empty() || !api_permissions.empty()) {
      PermissionSet permissions(
          std::move(api_permissions), extensions::ManifestPermissionSet(),
          std::move(explicit_hosts), extensions::URLPatternSet());
      prompt->AddPermissionSet(permissions);
    }
    auto dialog = std::make_unique<ExtensionInstallDialogView>(
        std::make_unique<ExtensionInstallPromptShowParams>(web_contents()),
        helper->GetCallback(), std::move(prompt));
    ExtensionInstallDialogView* delegate_view = dialog.get();

    views::Widget* modal_dialog = views::DialogDelegate::CreateDialogWidget(
        dialog.release(), gfx::NativeWindow(),
        platform_util::GetViewForWindow(
            browser()->GetWindow()->GetNativeWindow()));
    modal_dialog->Show();
    return delegate_view;
  }

  ExtensionInstallDialogView* CreateAndShowPrompt(
      ExtensionInstallPromptTestHelper* helper,
      bool with_host_permissions = true) {
    return CreateAndShowPromptWithHosts(
        helper, with_host_permissions
                    ? std::vector<std::string>{"http://example.com/*"}
                    : std::vector<std::string>{});
  }
};

class ExtensionInstallDialogWithWithholdPermissionsUI
    : public ExtensionInstallDialogSiteAccessTestBase {
 public:
  ExtensionInstallDialogWithWithholdPermissionsUI() {
    scoped_feature_list_.InitAndEnableFeature(
        extensions_features::kExtensionInstallSiteAccessOptions);
  }

  ExtensionInstallDialogWithWithholdPermissionsUI(
      const ExtensionInstallDialogWithWithholdPermissionsUI&) = delete;
  ExtensionInstallDialogWithWithholdPermissionsUI& operator=(
      const ExtensionInstallDialogWithWithholdPermissionsUI&) = delete;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that site access radio buttons and accessibility properties are
// displayed when withholding permissions on installation.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogWithWithholdPermissionsUI,
                       ShowsWithholdUI) {
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);

  views::RadioButton* on_click_radio =
      delegate_view->on_click_radio_button_for_testing();
  views::RadioButton* always_radio =
      delegate_view->always_on_sites_radio_button_for_testing();
  ASSERT_TRUE(on_click_radio);
  ASSERT_TRUE(always_radio);
  EXPECT_TRUE(on_click_radio->GetChecked());
  EXPECT_FALSE(always_radio->GetChecked());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_EXTENSION_PROMPT_SITE_ACCESS_ON_CLICK),
      on_click_radio->GetText());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_EXTENSION_PROMPT_SITE_ACCESS_ON_CLICK_SUBTEXT),
            on_click_radio->GetViewAccessibility().GetCachedDescription());

  views::View* radio_group = on_click_radio->parent();
  ASSERT_TRUE(radio_group);
  ui::AXNodeData group_node_data;
  radio_group->GetViewAccessibility().GetAccessibleNodeData(&group_node_data);
  EXPECT_EQ(ax::mojom::Role::kRadioGroup, group_node_data.role);
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_EXTENSION_PROMPT_SITE_ACCESS_HEADER),
      group_node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));

  CloseAndWait(delegate_view->GetWidget());
}

// Verifies that requesting all sites shows "Always on all sites" with no site
// list.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogWithWithholdPermissionsUI,
                       ShowsAllSitesOptionWithoutSiteList) {
  ExtensionInstallPromptTestHelper helper;
  extensions::APIPermissionSet apis;
  apis.insert(extensions::mojom::APIPermissionID::kNotifications);
  ExtensionInstallDialogView* delegate_view =
      CreateAndShowPromptWithHosts(&helper, {"<all_urls>"}, std::move(apis));

  views::RadioButton* always_radio =
      delegate_view->always_on_sites_radio_button_for_testing();
  ASSERT_TRUE(always_radio);
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_EXTENSION_PROMPT_SITE_ACCESS_ALWAYS_ON_ALL_SITES),
            always_radio->GetText());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_EXTENSION_PROMPT_SITE_ACCESS_ALWAYS_ON_ALL_SITES_SUBTEXT),
            always_radio->GetViewAccessibility().GetCachedDescription());
  EXPECT_EQ(nullptr, delegate_view->site_list_view_for_testing());

  CloseAndWait(delegate_view->GetWidget());
}

// Verifies that requesting 1-3 specific sites shows "Always on the listed
// sites" with the bulleted sites and no "Show all" button.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogWithWithholdPermissionsUI,
                       ShowsListedSitesWithoutShowAllForThreeOrFewerSites) {
  ExtensionInstallPromptTestHelper helper;
  extensions::APIPermissionSet apis;
  apis.insert(extensions::mojom::APIPermissionID::kNotifications);
  ExtensionInstallDialogView* delegate_view = CreateAndShowPromptWithHosts(
      &helper, {"https://calendar.google.com/*", "https://figma.com/*"},
      std::move(apis));

  views::RadioButton* always_radio =
      delegate_view->always_on_sites_radio_button_for_testing();
  ASSERT_TRUE(always_radio);
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_EXTENSION_PROMPT_SITE_ACCESS_ALWAYS_ON_LISTED_SITES),
            always_radio->GetText());
  EXPECT_EQ(
      base::StrCat(
          {l10n_util::GetStringUTF16(
               IDS_EXTENSION_PROMPT_SITE_ACCESS_ALWAYS_ON_LISTED_SITES_SUBTEXT),
           u"\ncalendar.google.com\nfigma.com"}),
      always_radio->GetViewAccessibility().GetCachedDescription());

  ExpandableSiteListView* site_list =
      delegate_view->site_list_view_for_testing();
  ASSERT_NE(nullptr, site_list);
  EXPECT_EQ(nullptr, site_list->details_link_for_testing());
  EXPECT_EQ(u"calendar.google.com\nfigma.com", site_list->GetSitesText());

  // Verify top-level "It can:" items are exposed as a list without literal
  // bullet characters in their accessible names.
  views::View* site_access_section = always_radio->parent()->parent();
  ASSERT_NE(nullptr, site_access_section);
  ui::AXNodeData section_node_data;
  site_access_section->GetViewAccessibility().GetAccessibleNodeData(
      &section_node_data);
  EXPECT_EQ(ax::mojom::Role::kListItem, section_node_data.role);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_EXTENSION_PROMPT_SITE_ACCESS_HEADER),
            section_node_data.GetString16Attribute(
                ax::mojom::StringAttribute::kName));

  views::View* permissions_list = site_access_section->parent();
  ASSERT_NE(nullptr, permissions_list);
  ui::AXNodeData list_node_data;
  permissions_list->GetViewAccessibility().GetAccessibleNodeData(
      &list_node_data);
  EXPECT_EQ(ax::mojom::Role::kList, list_node_data.role);

  CloseAndWait(delegate_view->GetWidget());
}

// Verifies that requesting >3 specific sites shows 3 sites collapsed + "Show
// all", and expands into 2 columns + "Show less" without changing radio
// selection.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogWithWithholdPermissionsUI,
                       ShowsExpandableTwoColumnSiteListForMoreThanThreeSites) {
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view = CreateAndShowPromptWithHosts(
      &helper, {"https://a.com/*", "https://b.com/*", "https://c.com/*",
                "https://d.com/*", "https://e.com/*"});

  ExpandableSiteListView* site_list =
      delegate_view->site_list_view_for_testing();
  ASSERT_NE(nullptr, site_list);
  views::Link* toggle_link = site_list->details_link_for_testing();
  ASSERT_NE(nullptr, toggle_link);
  EXPECT_FALSE(site_list->IsExpandedForTesting());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_EXTENSIONS_SHOW_ALL),
            toggle_link->GetText());
  EXPECT_EQ(1u, site_list->details_view_for_testing()->children().size());

  // Expanding switches to 2 columns, updates the toggle text to "Show less",
  // and preserves radio selection.
  site_list->ToggleDetailLevelForTest();
  EXPECT_TRUE(site_list->IsExpandedForTesting());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_EXTENSIONS_SHOW_LESS),
            toggle_link->GetText());
  EXPECT_EQ(2u, site_list->details_view_for_testing()->children().size());
  EXPECT_TRUE(delegate_view->on_click_radio_button_for_testing()->GetChecked());
  EXPECT_FALSE(
      delegate_view->always_on_sites_radio_button_for_testing()->GetChecked());

  CloseAndWait(delegate_view->GetWidget());
}

// Verifies that accepting the dialog with the "on click" radio button selected
// withholds permissions.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogWithWithholdPermissionsUI,
                       AcceptWithOnClickSelectedWithholdsPermissions) {
  ExtensionInstallDialogView::SetInstallButtonDelayForTesting(0);
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk);
  }));

  ASSERT_TRUE(delegate_view->on_click_radio_button_for_testing());
  EXPECT_TRUE(delegate_view->on_click_radio_button_for_testing()->GetChecked());

  delegate_view->AcceptDialog();
  EXPECT_EQ(ExtensionInstallPrompt::Result::ACCEPTED_WITH_WITHHELD_PERMISSIONS,
            helper.result());
}

// Verifies that accepting the dialog with the "always" radio button selected
// grants permissions.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogWithWithholdPermissionsUI,
                       AcceptWithAlwaysSelectedGrantsPermissions) {
  ExtensionInstallDialogView::SetInstallButtonDelayForTesting(0);
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk);
  }));

  ASSERT_TRUE(delegate_view->always_on_sites_radio_button_for_testing());
  delegate_view->always_on_sites_radio_button_for_testing()->SetChecked(true);

  delegate_view->AcceptDialog();
  EXPECT_EQ(ExtensionInstallPrompt::Result::ACCEPTED, helper.result());
}

// Verifies that site access radio buttons are not shown when no host
// permissions are requested, even if the feature is enabled.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogWithWithholdPermissionsUI,
                       DoesNotShowWhenNoHostPermissions) {
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view =
      CreateAndShowPrompt(&helper, /*with_host_permissions=*/false);

  EXPECT_EQ(nullptr, delegate_view->on_click_radio_button_for_testing());
  EXPECT_EQ(nullptr, delegate_view->always_on_sites_radio_button_for_testing());

  CloseAndWait(delegate_view->GetWidget());
}

// Verifies that site access radio buttons and top-level permission bullet
// points are not shown when no site access section is present (e.g. re-enable
// prompts), even if the feature is enabled.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogWithWithholdPermissionsUI,
                       DoesNotShowBulletsOrRadiosWithoutSiteAccessSection) {
  ExtensionInstallPromptTestHelper helper;
  std::unique_ptr<InstallPromptData> prompt =
      CreatePrompt(InstallPromptData::RE_ENABLE_PROMPT);
  PermissionMessages permissions;
  permissions.emplace_back(u"Example permission", PermissionIDSet());
  prompt->AddPermissionMessages(permissions);

  auto dialog = std::make_unique<ExtensionInstallDialogView>(
      std::make_unique<ExtensionInstallPromptShowParams>(web_contents()),
      helper.GetCallback(), std::move(prompt));
  ExtensionInstallDialogView* delegate_view = dialog.get();

  views::Widget* modal_dialog = views::DialogDelegate::CreateDialogWidget(
      dialog.release(), gfx::NativeWindow(),
      platform_util::GetViewForWindow(
          browser()->GetWindow()->GetNativeWindow()));
  modal_dialog->Show();

  EXPECT_EQ(nullptr, delegate_view->on_click_radio_button_for_testing());
  EXPECT_EQ(nullptr, delegate_view->always_on_sites_radio_button_for_testing());

  // Locate ExtensionPermissionsView and verify the permission is rendered as a
  // plain label without a leading bullet point.
  const views::View* contents = delegate_view->scroll_view()->contents();
  ASSERT_NE(nullptr, contents);
  ASSERT_FALSE(contents->children().empty());
  const views::View* permissions_section = contents->children()[0];
  ASSERT_EQ(2u, permissions_section->children().size());
  const auto* permissions_view = views::AsViewClass<ExtensionPermissionsView>(
      permissions_section->children()[1]);
  ASSERT_NE(nullptr, permissions_view);
  ASSERT_EQ(1u, permissions_view->children().size());
  const auto* permission_label =
      views::AsViewClass<views::Label>(permissions_view->children()[0]);
  ASSERT_NE(nullptr, permission_label);
  EXPECT_EQ(u"Example permission", permission_label->GetText());

  CloseAndWait(delegate_view->GetWidget());
}

class ExtensionInstallDialogWithoutWithholdPermissionsUI
    : public ExtensionInstallDialogSiteAccessTestBase {
 public:
  ExtensionInstallDialogWithoutWithholdPermissionsUI() {
    scoped_feature_list_.InitAndDisableFeature(
        extensions_features::kExtensionInstallSiteAccessOptions);
  }

  ExtensionInstallDialogWithoutWithholdPermissionsUI(
      const ExtensionInstallDialogWithoutWithholdPermissionsUI&) = delete;
  ExtensionInstallDialogWithoutWithholdPermissionsUI& operator=(
      const ExtensionInstallDialogWithoutWithholdPermissionsUI&) = delete;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that site access radio buttons are not shown when the feature is
// disabled.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogWithoutWithholdPermissionsUI,
                       DoesNotShowWithholdUI) {
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);

  EXPECT_EQ(nullptr, delegate_view->on_click_radio_button_for_testing());
  EXPECT_EQ(nullptr, delegate_view->always_on_sites_radio_button_for_testing());

  CloseAndWait(delegate_view->GetWidget());
}

class ExtensionInstallDialogViewRequestTest
    : public ExtensionInstallDialogViewTestBase {
 public:
  ExtensionInstallDialogViewRequestTest() = default;
  ExtensionInstallDialogViewRequestTest(
      const ExtensionInstallDialogViewRequestTest&) = delete;
  ExtensionInstallDialogViewRequestTest& operator=(
      const ExtensionInstallDialogViewRequestTest&) = delete;

 protected:
  ExtensionInstallDialogView* CreateAndShowRequestPrompt(
      ExtensionInstallPromptTestHelper* helper) {
    PermissionMessages permissions;
    permissions.emplace_back(u"Permission message", PermissionIDSet());
    std::unique_ptr<InstallPromptData> prompt =
        CreatePrompt(InstallPromptData::EXTENSION_REQUEST_PROMPT);
    prompt->AddPermissionMessages(permissions);

    auto dialog = std::make_unique<ExtensionInstallDialogView>(
        std::make_unique<ExtensionInstallPromptShowParams>(web_contents()),
        helper->GetCallback(), std::move(prompt));
    ExtensionInstallDialogView* delegate_view = dialog.get();

    views::Widget* modal_dialog = views::DialogDelegate::CreateDialogWidget(
        dialog.release(), gfx::NativeWindow(),
        platform_util::GetViewForWindow(
            browser()->GetWindow()->GetNativeWindow()));
    modal_dialog->Show();

    return delegate_view;
  }
};

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewRequestTest, NotifyDelegate) {
  base::HistogramTester histogram_tester;
  {
    // User presses "Send". Note that we have to wait for the 0ms delay for the
    // "Send" button to become enabled, hence the RunLoop later.
    ExtensionInstallDialogView::SetInstallButtonDelayForTesting(0);
    ExtensionInstallPromptTestHelper helper;
    ExtensionInstallDialogView* delegate_view =
        CreateAndShowRequestPrompt(&helper);
    EXPECT_TRUE(delegate_view->IsJustificationFieldVisibleForTesting());

    base::RunLoop().RunUntilIdle();
    delegate_view->AcceptDialog();
    EXPECT_EQ(ExtensionInstallPrompt::Result::ACCEPTED, helper.result());
    EXPECT_EQ(std::string(), helper.justification());
  }
  {
    // User presses cancel.
    ExtensionInstallPromptTestHelper helper;
    ExtensionInstallDialogView* delegate_view =
        CreateAndShowRequestPrompt(&helper);
    EXPECT_TRUE(delegate_view->IsJustificationFieldVisibleForTesting());
    delegate_view->CancelDialog();
    EXPECT_EQ(ExtensionInstallPrompt::Result::USER_CANCELED, helper.result());
    EXPECT_EQ(std::string(), helper.justification());
  }
  {
    // Dialog is closed without the user explicitly choosing to proceed or
    // cancel.
    ExtensionInstallPromptTestHelper helper;
    ExtensionInstallDialogView* delegate_view =
        CreateAndShowRequestPrompt(&helper);
    EXPECT_TRUE(delegate_view->IsJustificationFieldVisibleForTesting());
    // Note that the close button isn't present, but the dialog can still be
    // closed this way using Esc.
    EXPECT_FALSE(delegate_view->ShouldShowCloseButton());
    CloseAndWait(delegate_view->GetWidget());
    // TODO(devlin): Should this be ABORTED?
    EXPECT_EQ(ExtensionInstallPrompt::Result::USER_CANCELED, helper.result());
    EXPECT_EQ(std::string(), helper.justification());
  }
}

// Verifies that the "Send" button is disabled initially, but re-enabled after a
// short time delay.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewRequestTest,
                       RequestButtonDelay) {
  ExtensionInstallDialogView::SetInstallButtonDelayForTesting(0);
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view =
      CreateAndShowRequestPrompt(&helper);

  // Check that dialog and justification textfield are visible.
  EXPECT_TRUE(delegate_view->GetVisible());
  EXPECT_TRUE(delegate_view->IsJustificationFieldVisibleForTesting());

  // Check initial button states.
  EXPECT_FALSE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  EXPECT_TRUE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kCancel));

  // Check OK button state after timeout to verify that it is re-enabled.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  CloseAndWait(delegate_view->GetWidget());
}

// Verifies that the "Send" button is disabled when the justification text
// exceeds the limit.
IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogViewRequestTest,
                       SendButtonDisabledWhenJustificationExceedsLimit) {
  ExtensionInstallDialogView::SetInstallButtonDelayForTesting(0);
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view =
      CreateAndShowRequestPrompt(&helper);

  // Check that dialog and justification textfield are visible.
  EXPECT_TRUE(delegate_view->GetVisible());
  ASSERT_TRUE(delegate_view->IsJustificationFieldVisibleForTesting());

  // Check OK button state after timeout to verify that it is re-enabled.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  // Add long justification and verify that OK button is disabled.
  delegate_view->SetJustificationTextForTesting(
      u"I really, really, really, really, really, really, really, really, "
      u"really, really, really, really, really, really, really, really, "
      u"really, really, really, really, really, really, really, really, "
      u"really, really, really, really, really, really, really, really, "
      u"really, really, really, really, really need this extension. Pretty "
      u"please!");
  EXPECT_FALSE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  // Add short justificastion and verify that OK button is enabled.
  delegate_view->SetJustificationTextForTesting(u"I need it now.");
  EXPECT_TRUE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));

  CloseAndWait(delegate_view->GetWidget());
}

using ExtensionInstallDialogPictureInPictureInputProtectorTestBase =
    InProcessBrowserTestMixinHostSupport<ExtensionInstallDialogViewTest>;

class ExtensionInstallDialogPictureInPictureInputProtectorTest
    : public ExtensionInstallDialogPictureInPictureInputProtectorTestBase {
 protected:
  bool WidgetsOverlap(views::Widget* first_widget,
                      views::Widget* second_widget) {
    return first_widget->GetWindowBoundsInScreen().Intersects(
        second_widget->GetWindowBoundsInScreen());
  }

  // Returns false on platforms (e.g. Wayland) that don't expose the position
  // of top-level windows. There, the occlusion tracker can't tell whether
  // separate top-level windows overlap, so it never reports them as occluding.
  static bool PlatformSupportsGlobalScreenCoordinates() {
#if BUILDFLAG(IS_OZONE)
    return ui::OzonePlatform::GetInstance()
        ->GetPlatformProperties()
        .supports_global_screen_coordinates;
#else
    return true;
#endif
  }

  void ResizeWidgetAndWaitIfNeeded(
      views::Widget* widget,
      const gfx::Rect& target_bounds,
      PictureInPictureWindowManager* pip_window_manager) {
    const gfx::Rect current_bounds = widget->GetWindowBoundsInScreen();
    if (current_bounds == target_bounds) {
      return;
    }

    {
      WidgetBoundsEqualWaiter waiter(widget, target_bounds);
      widget->SetBounds(target_bounds);
      waiter.Wait();
    }

    pip_window_manager->GetOcclusionTracker()
        ->FireBoundsChangedThrottleTimerForTesting();
  }

  DocumentPictureInPictureMixinTestBase picture_in_picture_test_base_{
      &mixin_host_};
};

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogPictureInPictureInputProtectorTest,
                       ShouldIgnoreButtonEventsWhenOccluded) {
  ExtensionInstallDialogView::SetInstallButtonDelayForTesting(0);
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);
  base::RunLoop().RunUntilIdle();

  // Check that dialog is visible.
  EXPECT_TRUE(delegate_view->GetVisible());

  // Check buttons state after timeout.
  EXPECT_TRUE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  EXPECT_TRUE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kCancel));
  EXPECT_TRUE(delegate_view->GetInitiallyFocusedView()->HasFocus());

  // Open picture-in-picture window
  picture_in_picture_test_base_.NavigateToURLAndEnterPictureInPicture(
      browser());
  auto* pip_web_contents =
      picture_in_picture_test_base_.window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  picture_in_picture_test_base_.WaitForPageLoad(pip_web_contents);

  views::Widget* pip_widget = views::Widget::GetWidgetForNativeWindow(
      pip_web_contents->GetTopLevelNativeWindow());
  ASSERT_NE(nullptr, pip_widget);
  auto* pip_window_manager = PictureInPictureWindowManager::GetInstance();
  ASSERT_NE(nullptr, pip_window_manager);

  // Ensure that the extension install dialog and picture-in-picture widgets do
  // not overlap. Achieved by setting the picture-in-picture window origin equal
  // to the extension install dialog, with an offset of 100 on the y coordinate.
  // The y offset is added to the bottom of the extension install dialog, to
  // ensure the windows do not overlap.
  const gfx::Rect dialog_bounds =
      delegate_view->GetWidget()->GetWindowBoundsInScreen();
  const gfx::Size pip_window_size(pip_widget->GetWindowBoundsInScreen().size());
  ResizeWidgetAndWaitIfNeeded(
      pip_widget,
      gfx::Rect(dialog_bounds.x(), dialog_bounds.bottom() + 100,
                pip_window_size.width(), pip_window_size.height()),
      pip_window_manager);
  ASSERT_FALSE(WidgetsOverlap(delegate_view->GetWidget(), pip_widget));

  // Verify that button pressed events are not ignored, since the extension
  // install dialog is not occluded.
  ui::MouseEvent mouse_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  EXPECT_FALSE(delegate_view->ShouldIgnoreButtonPressedEventHandlingForTesting(
      nullptr, mouse_event));

  // Ensure that the extension install dialog and picture-in-picture widgets
  // overlap.
  ResizeWidgetAndWaitIfNeeded(pip_widget, dialog_bounds, pip_window_manager);
  ASSERT_TRUE(WidgetsOverlap(delegate_view->GetWidget(), pip_widget));

  // Verify that button pressed events are ignored, since the extension install
  // dialog is occluded. Without global screen coordinates, the dialog and the
  // picture-in-picture window are separate top-level windows whose relative
  // position is unknown, so the dialog is not considered occluded.
  EXPECT_EQ(PlatformSupportsGlobalScreenCoordinates(),
            delegate_view->ShouldIgnoreButtonPressedEventHandlingForTesting(
                nullptr, mouse_event));
  CloseAndWait(delegate_view->GetWidget());
}

IN_PROC_BROWSER_TEST_F(ExtensionInstallDialogPictureInPictureInputProtectorTest,
                       KeyEventsAreProtected) {
  ExtensionInstallDialogView::SetInstallButtonDelayForTesting(0);
  ExtensionInstallPromptTestHelper helper;
  ExtensionInstallDialogView* delegate_view = CreateAndShowPrompt(&helper);
  base::RunLoop().RunUntilIdle();

  // Check that dialog is visible.
  EXPECT_TRUE(delegate_view->GetVisible());

  // Check buttons state after timeout.
  EXPECT_TRUE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
  EXPECT_TRUE(
      delegate_view->IsDialogButtonEnabled(ui::mojom::DialogButton::kCancel));
  EXPECT_TRUE(delegate_view->GetInitiallyFocusedView()->HasFocus());

  // Verify that key events are not allowed during input protection.
  EXPECT_FALSE(
      delegate_view->ShouldAllowKeyEventsDuringInputProtectionForTesting());

  // Open picture-in-picture window
  picture_in_picture_test_base_.NavigateToURLAndEnterPictureInPicture(
      browser());
  auto* pip_web_contents =
      picture_in_picture_test_base_.window_controller()->GetChildWebContents();
  ASSERT_NE(nullptr, pip_web_contents);
  picture_in_picture_test_base_.WaitForPageLoad(pip_web_contents);

  views::Widget* pip_widget = views::Widget::GetWidgetForNativeWindow(
      pip_web_contents->GetTopLevelNativeWindow());
  ASSERT_NE(nullptr, pip_widget);
  auto* pip_window_manager = PictureInPictureWindowManager::GetInstance();
  ASSERT_NE(nullptr, pip_window_manager);

  // Occlude, and immediately un-occlude, the extension install dialog with a
  // picture-in-picture window.
  const gfx::Rect dialog_bounds =
      delegate_view->GetWidget()->GetWindowBoundsInScreen();
  ResizeWidgetAndWaitIfNeeded(pip_widget, dialog_bounds, pip_window_manager);
  ASSERT_TRUE(WidgetsOverlap(delegate_view->GetWidget(), pip_widget));

  // Ensure that the extension install dialog and picture-in-picture widgets do
  // not overlap. Achieved by setting the picture-in-picture window origin equal
  // to the extension install dialog, with an offset of 100 on the y coordinate.
  // The y offset is added to the bottom of the extension install dialog, to
  // ensure the windows do not overlap.
  const gfx::Size pip_window_size(pip_widget->GetWindowBoundsInScreen().size());
  ResizeWidgetAndWaitIfNeeded(
      pip_widget,
      gfx::Rect(dialog_bounds.x(), dialog_bounds.bottom() + 100,
                pip_window_size.width(), pip_window_size.height()),
      pip_window_manager);
  ASSERT_FALSE(WidgetsOverlap(delegate_view->GetWidget(), pip_widget));

  // Verify that the Ok button can not be interacted with during input
  // protection.
  ui::KeyEvent press_enter(ui::EventType::kKeyPressed, ui::VKEY_RETURN,
                           ui::EF_NONE, ui::EventTimeForNow());
  views::test::ButtonTestApi(delegate_view->GetOkButton())
      .NotifyClick(press_enter);
  EXPECT_FALSE(delegate_view->GetWidget()->IsClosed());

  // Verify that the Ok button can be interacted with after input protection.
  ui::KeyEvent press_enter_delayed(
      ui::EventType::kKeyPressed, ui::VKEY_RETURN, ui::EF_NONE,
      ui::EventTimeForNow() + views::GetDoubleClickInterval());
  views::test::ButtonTestApi(delegate_view->GetOkButton())
      .NotifyClick(press_enter_delayed);
  EXPECT_TRUE(delegate_view->GetWidget()->IsClosed());
  CloseAndWait(delegate_view->GetWidget());
}

class WebstoreReinstallerDialogViewTest : public WebstoreInstallerTest {
 public:
  WebstoreReinstallerDialogViewTest()
      : WebstoreInstallerTest("cws.com",
                              "extensions/api_test/webstore_inline_install",
                              "extension.crx",
                              "app.com",
                              "nonapp.com") {}
  ~WebstoreReinstallerDialogViewTest() override = default;
};

// Tests that destroying the WebContents after reinstall prompt is shown
// properly handles dialog cleanup when prompt is cancelled.
// The test will crash without the fix.
IN_PROC_BROWSER_TEST_F(WebstoreReinstallerDialogViewTest,
                       TestWebContentsDestroyedDuringReinstall) {
  // Build an extension with the same id as our test extension and add it.
  constexpr char kTestExtensionId[] = "ecglahbcnmdpdciemllbhojghbkagdje";
  const std::string kExtensionName("ReinstallerExtension");
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder(kExtensionName)
          .SetLocation(extensions::mojom::ManifestLocation::kInternal)
          .SetID(kTestExtensionId)
          .SetManifestKey("update_url",
                          "https://clients2.google.com/service/update2/crx")
          .Build();

  extension_registrar()->AddExtension(extension.get());

  auto mock_response = CreateMockResponse(kTestExtensionId);
  extensions::WebstoreDataFetcher::SetMockItemSnippetReponseForTesting(
      mock_response.get());

  extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(profile());
  ASSERT_TRUE(registry->enabled_extensions().GetByID(kTestExtensionId));

  // WebstoreReinstaller expects corrupted extension.
  extension_registrar()->DisableExtension(
      kTestExtensionId, {extensions::disable_reason::DISABLE_CORRUPTED});

  content::WebContents* active_web_contents = GetActiveWebContents();
  ASSERT_TRUE(active_web_contents);

  // Create a WebstoreReinstaller with the first WebContents
  // We do not anticipate a callback in this test.
  auto reinstaller = base::MakeRefCounted<extensions::WebstoreReinstaller>(
      active_web_contents, kTestExtensionId,
      base::BindOnce([](bool success, const std::string& error,
                        extensions::webstore_install::Result result) {}));

  // open a new tab in order to keep the browser alive when we close the first
  // tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("https://www.google.com/"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  base::RunLoop run_loop;
  views::AnyWidgetObserver install_dialog_observer(
      views::test::AnyWidgetTestPasskey{});
  views::Widget* dialog_widget = nullptr;
  install_dialog_observer.set_initialized_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (widget->GetName() == "ExtensionInstallDialogView") {
          dialog_widget = widget;
          run_loop.Quit();
        }
      }));

  // Begin the reinstall process - this will show the prompt
  reinstaller->BeginReinstall();
  // release the ref held outside of installer as BeginReinstall() synchronously
  // adds a ref.
  reinstaller = nullptr;
  run_loop.Run();

  // Destroy the first WebContents (the one associated with the reinstaller)
  CloseTabForWebContents(active_web_contents);

  // Dialog does not close automatically as WebContents is destroyed.
  ASSERT_TRUE(dialog_widget);
  ASSERT_FALSE(dialog_widget->IsClosed());

  // Now close/cancel the dialog
  views::test::WidgetDestroyedWaiter dialog_observer(dialog_widget);
  dialog_widget->Close();
  dialog_observer.Wait();
}
