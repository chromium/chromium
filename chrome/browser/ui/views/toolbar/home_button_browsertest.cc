// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/home_button.h"

#include <string>
#include <utility>

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_home_control.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/prefs/pref_service.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/models/menu_model.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/views/view.h"
#include "url/gurl.h"
#include "url/origin.h"

class HomeButtonUiTest : public DialogBrowserTest {
 public:
  HomeButtonUiTest() = default;
  HomeButtonUiTest(const HomeButtonUiTest&) = delete;
  HomeButtonUiTest& operator=(const HomeButtonUiTest&) = delete;
  ~HomeButtonUiTest() override = default;

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
    auto* const prefs = browser()->GetProfile()->GetPrefs();
    prefs->SetBoolean(prefs::kShowHomeButton, true);
    HomePageUndoBubbleCoordinator coordinator(prefs);
    ui::TrackedElement* home_button_element = nullptr;
    EXPECT_TRUE(base::test::RunUntil([&]() {
      home_button_element = BrowserElements::From(browser())->GetElement(
          kToolbarHomeButtonElementId);
      return home_button_element != nullptr;
    }));
    coordinator.Show(GURL(), false, views::BubbleAnchor(home_button_element));
  }
};

IN_PROC_BROWSER_TEST_F(HomeButtonUiTest, InvokeUi_default) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(HomeButtonUiTest, ShowMenu) {
  ui::MenuModel* menu_model = nullptr;
  const int pin_menu_item_index = 0;
  const int unpin_menu_item_index = 1;
  const int customize_chrome_menu_index = 2;

  if (features::IsWebUIHomeButtonEnabled()) {
    menu_model = BrowserView::GetBrowserViewForBrowser(browser())
                     ->toolbar()
                     ->GetWebUIToolbarViewForTesting()
                     ->home_control_.GetMenuModelForTesting();
  } else {
    menu_model = BrowserView::GetBrowserViewForBrowser(browser())
                     ->toolbar()
                     ->home_button()
                     ->menu_model();
  }

  // While the home button is not pinned, the pin menu item should be visible.
  PrefService* const pref_service = browser()->GetProfile()->GetPrefs();
  ASSERT_FALSE(pref_service->GetBoolean(prefs::kShowHomeButton));
  EXPECT_TRUE(menu_model->IsVisibleAt(pin_menu_item_index));
  EXPECT_FALSE(menu_model->IsVisibleAt(unpin_menu_item_index));
  EXPECT_TRUE(menu_model->IsVisibleAt(customize_chrome_menu_index));

  // Activating the pin and unpin menu item should update the home button's pref
  menu_model->ActivatedAt(pin_menu_item_index);
  ASSERT_TRUE(pref_service->GetBoolean(prefs::kShowHomeButton));
  EXPECT_FALSE(menu_model->IsVisibleAt(pin_menu_item_index));
  EXPECT_TRUE(menu_model->IsVisibleAt(unpin_menu_item_index));
  EXPECT_TRUE(menu_model->IsVisibleAt(customize_chrome_menu_index));
  menu_model->ActivatedAt(unpin_menu_item_index);
  EXPECT_FALSE(pref_service->GetBoolean(prefs::kShowHomeButton));
}

class HomeButtonDropBrowserTest : public InProcessBrowserTest {
 public:
  HomeButtonDropBrowserTest() {
    // Ensure the native Views HomeButton is created rather than WebUI.
    feature_list_.InitAndDisableFeature(features::kInitialWebUI);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    prefs()->SetBoolean(prefs::kShowHomeButton, true);
    ASSERT_TRUE(home_button());
    initial_home_page_ = prefs()->GetString(prefs::kHomePage);
    initial_home_page_is_ntp_ =
        prefs()->GetBoolean(prefs::kHomePageIsNewTabPage);
  }

 protected:
  enum class DragSource { kWebPage, kOs };

  PrefService* prefs() { return browser()->GetProfile()->GetPrefs(); }

  HomeButton* home_button() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->toolbar()
        ->home_button();
  }

  void DropUrlOnHomeButton(const GURL& url, DragSource source) {
    ui::OSExchangeData data;
    data.SetURL(url, u"title");
    if (source == DragSource::kWebPage) {
      data.MarkRendererTaintedFromOrigin(
          url::Origin::Create(GURL("https://www.initiator.test/")));
    }
    EXPECT_TRUE(home_button()->CanDrop(data));

    ui::DropTargetEvent event(data, gfx::PointF(), gfx::PointF(),
                              ui::DragDropTypes::DRAG_COPY);
    views::View::DropCallback drop_cb = home_button()->GetDropCallback(event);
    ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
    std::move(drop_cb).Run(event, output_drag_op,
                           /*drag_image_layer_owner=*/nullptr);
  }

  void ExpectHomePageSetTo(const GURL& expected) {
    EXPECT_EQ(expected.spec(), prefs()->GetString(prefs::kHomePage));
    EXPECT_FALSE(prefs()->GetBoolean(prefs::kHomePageIsNewTabPage));
  }

  void ExpectHomePageUnchanged() {
    EXPECT_EQ(initial_home_page_, prefs()->GetString(prefs::kHomePage));
    EXPECT_EQ(initial_home_page_is_ntp_,
              prefs()->GetBoolean(prefs::kHomePageIsNewTabPage));
  }

 private:
  std::string initial_home_page_;
  bool initial_home_page_is_ntp_ = false;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(HomeButtonDropBrowserTest,
                       DropFromWebPage_DisallowedSchemesIgnored) {
  const GURL kDisallowedUrls[] = {
      GURL("chrome-extension://aaaabbbbccccddddeeeeffffgggghhhh/"
           "options.html?param=value"),
      GURL("data:text/html,hello"),
      GURL("chrome://settings/"),
      GURL("javascript:void(0)"),
  };

  for (const GURL& url : kDisallowedUrls) {
    SCOPED_TRACE(url.spec());
    DropUrlOnHomeButton(url, DragSource::kWebPage);
    ExpectHomePageUnchanged();
  }
}

IN_PROC_BROWSER_TEST_F(HomeButtonDropBrowserTest,
                       DropFromWebPage_AllowedSchemesUpdateHomePage) {
  const GURL kAllowedUrls[] = {
      GURL("https://www.example.test/"),
      GURL("file:///tmp/test.html"),
  };

  for (const GURL& url : kAllowedUrls) {
    SCOPED_TRACE(url.spec());
    prefs()->SetBoolean(prefs::kHomePageIsNewTabPage, true);
    DropUrlOnHomeButton(url, DragSource::kWebPage);
    ExpectHomePageSetTo(url);
  }
}

IN_PROC_BROWSER_TEST_F(HomeButtonDropBrowserTest,
                       DropFromOs_AllowsNonWebSchemesExceptJavaScript) {
  DropUrlOnHomeButton(GURL("javascript:void(0)"), DragSource::kOs);
  ExpectHomePageUnchanged();

  const GURL chrome_url("chrome://version/");
  DropUrlOnHomeButton(chrome_url, DragSource::kOs);
  ExpectHomePageSetTo(chrome_url);
}
