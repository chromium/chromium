// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/extensions/extension_post_install_dialog.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/common/api/extension_action/action_info.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"

class ExtensionPostInstallDialogViewUtilsBrowserTest
    : public SupportsTestDialog<extensions::ExtensionBrowserTest> {
 public:
  ExtensionPostInstallDialogViewUtilsBrowserTest() = default;
  ~ExtensionPostInstallDialogViewUtilsBrowserTest() override = default;

  void ShowUi(const std::string& name) override;
  bool VerifyUi() override;
  void WaitForUserDismissal() override;

 private:
  scoped_refptr<const extensions::Extension> MakeExtensionOfType(
      const std::string& type) {
    extensions::ExtensionBuilder builder(type);

    if (type == "SignInPromo" || type == "NoAction") {
      builder.SetLocation(extensions::mojom::ManifestLocation::kInternal);
    } else {
      builder.SetLocation(extensions::mojom::ManifestLocation::kComponent);
    }

    return builder.Build();
  }

  base::WeakPtr<views::Widget> bubble_widget_;
};

void ExtensionPostInstallDialogViewUtilsBrowserTest::ShowUi(
    const std::string& name) {
  scoped_refptr<const extensions::Extension> extension =
      MakeExtensionOfType(name);

  views::Widget::Widgets old_widgets = views::test::WidgetTest::GetAllWidgets();
  extensions::TriggerPostInstallDialog(
      profile(), extension, SkBitmap(),
      base::BindOnce(
          [](BrowserWindowInterface* b) {
            return b->GetActiveTabInterface()->GetContents();
          },
          browser()));

  // In the real world, the extension would be installed now, triggering the
  // watcher. Simulate that by adding the extension to the registrar.
  extension_registrar()->AddExtension(extension);

  // Wait for the ExtensionInstalledWatcher to fire and the dialog to be
  // created.
  (void)base::test::RunUntil([&]() {
    return views::test::WidgetTest::GetAllWidgets().size() > old_widgets.size();
  });

  views::Widget::Widgets new_widgets = views::test::WidgetTest::GetAllWidgets();
  views::Widget::Widgets added_widgets;
  std::set_difference(new_widgets.begin(), new_widgets.end(),
                      old_widgets.begin(), old_widgets.end(),
                      std::inserter(added_widgets, added_widgets.begin()));
  ASSERT_EQ(added_widgets.size(), 1u);
  bubble_widget_ = (*added_widgets.begin())->GetWeakPtr();

  // The extension slides out of the extensions menu before the bubble shows.
  // Wait for the bubble to become visible.
  views::test::WidgetVisibleWaiter(bubble_widget_.get()).Wait();
}

bool ExtensionPostInstallDialogViewUtilsBrowserTest::VerifyUi() {
  return bubble_widget_ && bubble_widget_->IsVisible();
}

void ExtensionPostInstallDialogViewUtilsBrowserTest::WaitForUserDismissal() {
  if (!bubble_widget_) {
    return;
  }
  views::test::WidgetDestroyedWaiter observer(bubble_widget_.get());
  observer.Wait();
}

#if BUILDFLAG(IS_CHROMEOS)
// None of these tests work when run under Ash, because they need an
// AuraTestHelper constructed at an inconvenient time in test setup, which
// InProcessBrowserTest is not equipped to handle.
// TODO(ellyjones): Fix that, or figure out an alternate way to test this UI.
#define MAYBE_InvokeUi_default DISABLED_InvokeUi_default
#define MAYBE_InvokeUi_SignInPromo DISABLED_InvokeUi_SignInPromo
#else
#define MAYBE_InvokeUi_default InvokeUi_default
#define MAYBE_InvokeUi_SignInPromo InvokeUi_SignInPromo
#endif

IN_PROC_BROWSER_TEST_F(ExtensionPostInstallDialogViewUtilsBrowserTest,
                       MAYBE_InvokeUi_default) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(ExtensionPostInstallDialogViewUtilsBrowserTest,
                       MAYBE_InvokeUi_SignInPromo) {
  ShowAndVerifyUi();
}

namespace {

void CollectLabelTexts(const views::View* view,
                       std::vector<std::u16string>& out_texts) {
  if (const auto* label = views::AsViewClass<views::Label>(view)) {
    out_texts.emplace_back(label->GetText());
  }
  for (const views::View* child : view->children()) {
    CollectLabelTexts(child, out_texts);
  }
}

}  // namespace

class ExtensionPostInstallDialogSiteAccessBrowserTest
    : public extensions::ExtensionBrowserTest {
 public:
  ExtensionPostInstallDialogSiteAccessBrowserTest() {
    feature_list_.InitWithFeatures(
        {extensions_features::kExtensionInstallSiteAccessOptions,
         features::kExtensionsPinnedByDefault},
        {});
  }

  views::Widget* TriggerDialogForInstalledExtension(
      scoped_refptr<const extensions::Extension> extension) {
    views::AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
    views::Widget* bubble_widget = nullptr;
    base::RunLoop run_loop;
    observer.set_shown_callback(
        base::BindLambdaForTesting([&](views::Widget* widget) {
          bubble_widget = widget;
          run_loop.Quit();
        }));

    extensions::TriggerPostInstallDialog(
        profile(), extension, SkBitmap(),
        base::BindOnce(
            [](BrowserWindowInterface* b) {
              return b->GetActiveTabInterface()->GetContents();
            },
            browser()));

    extension_registrar()->OnExtensionInstalled(extension.get(),
                                                syncer::StringOrdinal());

    run_loop.Run();
    if (bubble_widget) {
      views::test::WidgetVisibleWaiter(bubble_widget).Wait();
    }
    return bubble_widget;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ExtensionPostInstallDialogSiteAccessBrowserTest,
                       WithheldPermissionsOnInstall_Pinned) {
  profile()->GetPrefs()->SetBoolean(prefs::kExtensionsPinnedByDefault, true);
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test Extension")
          .SetAction(extensions::ActionInfo::Type::kAction)
          .AddHostPermission("<all_urls>")
          .AddFlags(extensions::Extension::WITHHOLD_PERMISSIONS)
          .Build();

  views::Widget* bubble_widget = TriggerDialogForInstalledExtension(extension);
  ASSERT_TRUE(bubble_widget);
  ASSERT_TRUE(
      ToolbarActionsModel::Get(profile())->IsActionPinned(extension->id()));

  std::vector<std::u16string> labels;
  CollectLabelTexts(bubble_widget->GetContentsView(), labels);
  EXPECT_THAT(labels, testing::Contains(l10n_util::GetStringUTF16(
                          IDS_EXTENSION_INSTALLED_ON_CLICK_PINNED_INFO)));
  EXPECT_THAT(labels, testing::Not(testing::Contains(l10n_util::GetStringUTF16(
                          IDS_EXTENSION_INSTALLED_MANAGE_INFO))));

  bubble_widget->CloseNow();
}

IN_PROC_BROWSER_TEST_F(ExtensionPostInstallDialogSiteAccessBrowserTest,
                       WithheldPermissionsOnInstall_Unpinned) {
  profile()->GetPrefs()->SetBoolean(prefs::kExtensionsPinnedByDefault, false);
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test Extension")
          .SetAction(extensions::ActionInfo::Type::kAction)
          .AddHostPermission("<all_urls>")
          .AddFlags(extensions::Extension::WITHHOLD_PERMISSIONS)
          .Build();

  views::Widget* bubble_widget = TriggerDialogForInstalledExtension(extension);
  ASSERT_TRUE(bubble_widget);
  ASSERT_FALSE(
      ToolbarActionsModel::Get(profile())->IsActionPinned(extension->id()));

  std::vector<std::u16string> labels;
  CollectLabelTexts(bubble_widget->GetContentsView(), labels);
  EXPECT_THAT(labels, testing::Contains(l10n_util::GetStringUTF16(
                          IDS_EXTENSION_INSTALLED_ON_CLICK_UNPINNED_INFO)));
  EXPECT_THAT(labels, testing::Not(testing::Contains(l10n_util::GetStringUTF16(
                          IDS_EXTENSION_INSTALLED_MANAGE_INFO))));

  bubble_widget->CloseNow();
}

IN_PROC_BROWSER_TEST_F(ExtensionPostInstallDialogSiteAccessBrowserTest,
                       GrantedPermissionsOnInstall) {
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test Extension")
          .SetAction(extensions::ActionInfo::Type::kAction)
          .AddHostPermission("<all_urls>")
          .Build();

  views::Widget* bubble_widget = TriggerDialogForInstalledExtension(extension);
  ASSERT_TRUE(bubble_widget);

  std::vector<std::u16string> labels;
  CollectLabelTexts(bubble_widget->GetContentsView(), labels);
  EXPECT_THAT(labels, testing::Contains(l10n_util::GetStringUTF16(
                          IDS_EXTENSION_INSTALLED_MANAGE_INFO)));
  EXPECT_THAT(labels, testing::Not(testing::Contains(l10n_util::GetStringUTF16(
                          IDS_EXTENSION_INSTALLED_ON_CLICK_PINNED_INFO))));
  EXPECT_THAT(labels, testing::Not(testing::Contains(l10n_util::GetStringUTF16(
                          IDS_EXTENSION_INSTALLED_ON_CLICK_UNPINNED_INFO))));

  bubble_widget->CloseNow();
}
