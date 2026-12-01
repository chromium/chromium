// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/managed_bookmark_service_factory.h"
#include "chrome/browser/profiles/batch_upload/batch_upload_service_test_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/sync/local_or_syncable_bookmark_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_test_utils.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler_desktop.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/managed/managed_bookmark_service.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/prefs/pref_service.h"
#include "components/signin/core/browser/account_preview_data_service.h"
#include "components/signin/core/browser/test_account_preview_data_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync_bookmarks/bookmark_sync_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_web_ui.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/widget/any_widget_observer.h"

class BookmarkMessageHandlerTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    ResetWithProfile(browser()->GetProfile());
    SignInAndEnableAccountBookmarkNodes(browser()->GetProfile());
  }

  void TearDownOnMainThread() override {
    if (handler_ && handler_->IsJavascriptAllowed()) {
      handler_->DisallowJavascript();
    }
    webui_contents_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  bool SendCanUploadBookmarkToAccountStorage(const std::string& id_string) {
    return handler_->CanUploadBookmarkToAccountStorage(id_string);
  }

  void SendHandleSingleUploadClicked(const std::string& id_string) {
    base::ListValue args;
    args.Append(id_string);
    handler_->HandleSingleUploadClicked(args);
  }

  void SendHandleGetPromoData(const std::string& callback_id) {
    base::ListValue args;
    args.Append(callback_id);
    handler_->HandleGetPromoData(args);
  }

  void SendHandleOnPromoShown() {
    base::ListValue args;
    handler_->HandleOnPromoShown(args);
  }

  void SendHandleOnPromoClicked() {
    base::ListValue args;
    handler_->HandleOnPromoClicked(args);
  }

  void SendHandleOnPromoDismissed() {
    base::ListValue args;
    handler_->HandleOnPromoDismissed(args);
  }

  content::TestWebUI* web_ui() { return &web_ui_; }

  void ResetWithProfile(Profile* profile) {
    if (handler_ && handler_->IsJavascriptAllowed()) {
      handler_->DisallowJavascript();
    }
    webui_contents_ = content::WebContents::Create(
        content::WebContents::CreateParams(profile));
    web_ui_.set_web_contents(webui_contents_.get());

    auto handler_owner = std::make_unique<BookmarksMessageHandlerDesktop>();
    handler_ = handler_owner.get();
    web_ui_.AddMessageHandler(std::move(handler_owner));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kSyncEnableBookmarksInTransportMode};

  content::TestWebUI web_ui_;
  std::unique_ptr<content::WebContents> webui_contents_;
  raw_ptr<BookmarksMessageHandlerDesktop> handler_;
};

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       CanUploadLocalBookmarkWithAccountNodesPresent) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  ASSERT_TRUE(model->account_other_node());

  const bookmarks::BookmarkNode* node = model->AddURL(
      model->other_node(), 0, std::u16string(), GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());

  EXPECT_TRUE(SendCanUploadBookmarkToAccountStorage(id_string));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       CanNotUploadWithEditDisabled) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      bookmarks::prefs::kEditBookmarksEnabled, false);

  const bookmarks::BookmarkNode* node = model->AddURL(
      model->other_node(), 0, std::u16string(), GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());

  EXPECT_FALSE(SendCanUploadBookmarkToAccountStorage(id_string));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       CanNotUploadWithInvalidBookmarkId) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  EXPECT_FALSE(SendCanUploadBookmarkToAccountStorage("test"));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       CanNotUploadWithMissingBookmarkId) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  const bookmarks::BookmarkNode* node = model->AddURL(
      model->other_node(), 0, std::u16string(), GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());

  // Remove the bookmark so that `id_string` will point to a non-existing
  // bookmark.
  model->Remove(model->other_node()->children()[0].get(),
                bookmarks::metrics::BookmarkEditSource::kOther, FROM_HERE);

  EXPECT_FALSE(SendCanUploadBookmarkToAccountStorage(id_string));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest, CanNotUploadPermanentNode) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  const std::string id_string = base::NumberToString(model->other_node()->id());

  EXPECT_FALSE(SendCanUploadBookmarkToAccountStorage(id_string));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       CanNotUploadWithoutAccountNodesPresent) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  model->RemoveAccountPermanentFolders();
  ASSERT_FALSE(model->account_other_node());

  const bookmarks::BookmarkNode* node = model->AddURL(
      model->other_node(), 0, std::u16string(), GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());

  EXPECT_FALSE(SendCanUploadBookmarkToAccountStorage(id_string));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest, CanNotUploadManagedNode) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  bookmarks::ManagedBookmarkService* managed_bookmark_service =
      ManagedBookmarkServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(managed_bookmark_service->managed_node());

  // Add a managed bookmark.
  const bookmarks::BookmarkNode* node =
      model->AddURL(managed_bookmark_service->managed_node(), 0,
                    std::u16string(), GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());

  ASSERT_TRUE(managed_bookmark_service->IsNodeManaged(node));
  EXPECT_FALSE(SendCanUploadBookmarkToAccountStorage(id_string));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       CanNotUploadWithSyncEnabled) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  // Pretend sync is on for bookmarks.
  LocalOrSyncableBookmarkSyncServiceFactory::GetForProfile(
      browser()->GetProfile())
      ->SetIsTrackingMetadataForTesting();

  const bookmarks::BookmarkNode* node = model->AddURL(
      model->other_node(), 0, std::u16string(), GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());

  EXPECT_FALSE(SendCanUploadBookmarkToAccountStorage(id_string));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       CanNotUploadAccountBookmark) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  const bookmarks::BookmarkNode* node =
      model->AddURL(model->account_other_node(), 0, std::u16string(),
                    GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());

  EXPECT_FALSE(SendCanUploadBookmarkToAccountStorage(id_string));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       CanNotUploadInIncognitoMode) {
  // Add a bookmark that can be uploaded.
  Profile* original_profile = browser()->GetProfile();
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(original_profile);
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  const bookmarks::BookmarkNode* node = model->AddURL(
      model->other_node(), 0, std::u16string(), GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());
  ASSERT_TRUE(SendCanUploadBookmarkToAccountStorage(id_string));

  // Simulate opening the webui in Incognito mode.
  Profile* otr_profile =
      original_profile->GetPrimaryOTRProfile(/*create_if_needed*/ true);
  ResetWithProfile(otr_profile);
  EXPECT_FALSE(SendCanUploadBookmarkToAccountStorage(id_string));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       CanNotUploadInSigninPending) {
  // Add a bookmark that can be uploaded.
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  const bookmarks::BookmarkNode* node = model->AddURL(
      model->other_node(), 0, std::u16string(), GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());
  ASSERT_TRUE(SendCanUploadBookmarkToAccountStorage(id_string));

  // Set Signin Pending state.
  signin::SetInvalidRefreshTokenForPrimaryAccount(
      IdentityManagerFactory::GetForProfile(browser()->GetProfile()));

  EXPECT_FALSE(SendCanUploadBookmarkToAccountStorage(id_string));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       SingleUploadClickedOpensDialog) {
  // Add a bookmark that can be uploaded.
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  const bookmarks::BookmarkNode* node = model->AddURL(
      model->other_node(), 0, std::u16string(), GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());
  ASSERT_TRUE(SendCanUploadBookmarkToAccountStorage(id_string));

  // Click the single upload icon. This should open the dialog.
  views::NamedWidgetShownWaiter dialog_waiter(
      views::test::AnyWidgetTestPasskey{}, "BookmarkAccountStorageMoveDialog");
  SendHandleSingleUploadClicked(id_string);
  auto* upload_dialog = dialog_waiter.WaitIfNeededAndGet();
  EXPECT_NE(upload_dialog, nullptr);
}

// TODO(crbug.com/413637312): Remove this test once the icon is no longer shown
// upon signout.
IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerTest,
                       SingleUploadClickedDoesNotCrashWithoutAccountNodes) {
  // Add a bookmark that can be uploaded, but remove the account nodes (which
  // could happen e.g. if the user signs out).
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  model->RemoveAccountPermanentFolders();
  ASSERT_FALSE(model->account_other_node());
  const bookmarks::BookmarkNode* node = model->AddURL(
      model->other_node(), 0, std::u16string(), GURL("http://test.com"));
  const std::string id_string = base::NumberToString(node->id());
  ASSERT_FALSE(SendCanUploadBookmarkToAccountStorage(id_string));

  // Click the single upload icon. This should not crash.
  SendHandleSingleUploadClicked(id_string);
}

class BookmarkMessageHandlerBatchUploadTest
    : public BookmarkMessageHandlerTest {
 public:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    BookmarkMessageHandlerTest::SetUpBrowserContextKeyedServices(context);
    batch_upload_test_helper_.SetupBatchUploadTestingFactoryInProfile(
        Profile::FromBrowserContext(context));
  }

  BatchUploadServiceTestHelper& batch_upload_test_helper() {
    return batch_upload_test_helper_;
  }

 private:
  BatchUploadServiceTestHelper batch_upload_test_helper_;
};

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerBatchUploadTest,
                       BatchUploadPromoNotShownIfSubsetUploaded) {
  Profile* profile = browser()->GetProfile();
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  const GaiaId gaia_id =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .gaia;
  ASSERT_FALSE(gaia_id.empty());

  batch_upload_test_helper().SetReturnDescriptions(syncer::BOOKMARKS, 1);

  SendHandleGetPromoData("test-callback-id-1");

  ASSERT_FALSE(web_ui()->call_data().empty());
  const content::TestWebUI::CallData& data_initial =
      *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data_initial.function_name());
  EXPECT_EQ("test-callback-id-1", data_initial.arg1()->GetString());
  EXPECT_TRUE(data_initial.arg2()->GetBool());
  const base::DictValue* response_initial = data_initial.arg3()->GetIfDict();
  ASSERT_TRUE(response_initial);
  EXPECT_TRUE(*response_initial->FindBool("canShow"));

  SigninPrefs(*profile->GetPrefs())
      .SetBatchUploadLastUploadRemainingLocalDataCount(gaia_id, 1);

  SendHandleGetPromoData("test-callback-id-2");

  ASSERT_FALSE(web_ui()->call_data().empty());
  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  EXPECT_EQ("test-callback-id-2", data.arg1()->GetString());
  EXPECT_TRUE(data.arg2()->GetBool());
  const base::DictValue* response = data.arg3()->GetIfDict();
  ASSERT_TRUE(response);
  EXPECT_FALSE(*response->FindBool("canShow"));
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
class BookmarkMessageHandlerAccountAwarePromoTest
    : public SigninBrowserTestBaseT<BookmarkMessageHandlerTest> {
 public:
  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    SigninBrowserTestBaseT<BookmarkMessageHandlerTest>::
        OnWillCreateBrowserContextServices(context);
    AccountPreviewDataServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<signin::TestAccountPreviewDataService>();
        }));
  }

  void SetUpOnMainThread() override {
    SigninBrowserTestBaseT<BookmarkMessageHandlerTest>::SetUpOnMainThread();
    // SigninBrowserTestBaseT::SetUpOnMainThread calls
    // BookmarkMessageHandlerTest::SetUpOnMainThread which signs in a primary
    // account; clear the primary account so the profile is in web-only
    // signed-in state.
    identity_test_env()->ClearPrimaryAccount();
    ResetWithProfile(browser()->GetProfile());
  }

  AccountInfo SetUpWebSignedInPreferredAccount(bool include_bookmarks) {
    Profile* profile = browser()->GetProfile();
    std::vector<AccountInfo> accounts =
        SetAccountsCookiesAndTokens({"camille.c.walsh@gmail.com"});
    AccountInfo account_info =
        signin::WithGeneratedUserInfo(accounts[0], "Camille");

    auto* preview_service = static_cast<signin::TestAccountPreviewDataService*>(
        AccountPreviewDataServiceFactory::GetForProfile(profile));
    CHECK(preview_service);
    signin::AccountPreviewDataService::AccountPreviewPreference pref;
    pref.gaia_id = account_info.GetGaiaId();
    if (include_bookmarks) {
      pref.preferred_data_types = {
          {.data_type = syncer::BOOKMARKS,
           .quartile = signin::SyncDataQuartile::kAboveQ3}};
    } else {
      pref.preferred_data_types = {
          {.data_type = syncer::PASSWORDS,
           .quartile = signin::SyncDataQuartile::kAboveQ3}};
    }
    preview_service->SetPreferredAccountForSignin(pref);
    identity_test_env()->UpdateAccountInfoForAccount(account_info);
    // Trigger `prefs::kAccountPreviewPreference` observers to mirror
    // `AccountPreviewDataServiceImpl`.
    profile->GetPrefs()->SetDict(
        prefs::kAccountPreviewPreference,
        base::DictValue().Set("include_bookmarks", include_bookmarks));
    return account_info;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kEnableAccountPreviewPreferredAccountFollowup};
};

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerAccountAwarePromoTest,
                       ShownWhenPreferredAccountHasBookmarks) {
  AccountInfo account =
      SetUpWebSignedInPreferredAccount(/*include_bookmarks=*/true);

  SendHandleGetPromoData("callback-1");
  ASSERT_FALSE(web_ui()->call_data().empty());
  const base::DictValue* response =
      web_ui()->call_data().back()->arg3()->GetIfDict();
  ASSERT_TRUE(response);
  EXPECT_TRUE(*response->FindBool("canShow"));
  EXPECT_EQ("Get your bookmarks and more on all your devices",
            *response->FindString("promoTitle"));
  EXPECT_EQ(
      "To quickly get to your favorite sites using bookmarks from across your "
      "devices, sign in as camille.c.walsh@gmail.com",
      *response->FindString("promoSubtitle"));
  EXPECT_EQ("Continue as Camille", *response->FindString("actionButtonText"));
  EXPECT_FALSE(response->FindString("promoAvatarUrl")->empty());
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerAccountAwarePromoTest,
                       NotShownWhenPreferredAccountLacksBookmarks) {
  SetUpWebSignedInPreferredAccount(/*include_bookmarks=*/false);

  SendHandleGetPromoData("callback-1");
  ASSERT_FALSE(web_ui()->call_data().empty());
  const base::DictValue* response =
      web_ui()->call_data().back()->arg3()->GetIfDict();
  ASSERT_TRUE(response);
  EXPECT_FALSE(*response->FindBool("canShow"));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerAccountAwarePromoTest,
                       MaxShownCountLimit) {
  base::HistogramTester histogram_tester;
  AccountInfo account =
      SetUpWebSignedInPreferredAccount(/*include_bookmarks=*/true);
  SigninPrefs signin_prefs(*browser()->GetProfile()->GetPrefs());

  for (int i = 0; i < 5; ++i) {
    ResetWithProfile(browser()->GetProfile());
    SendHandleGetPromoData("callback-" + base::NumberToString(i));
    const base::DictValue* response =
        web_ui()->call_data().back()->arg3()->GetIfDict();
    ASSERT_TRUE(response);
    EXPECT_TRUE(*response->FindBool("canShow"));
    SendHandleOnPromoShown();
    EXPECT_EQ(i + 1, signin_prefs.GetBookmarkManagerSigninPromoImpressionCount(
                         account.GetGaiaId()));
    histogram_tester.ExpectUniqueSample(
        "Signin.SignIn.Offered", signin_metrics::AccessPoint::kBookmarkManager,
        i + 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.SignIn.Offered.WithDefault",
        signin_metrics::AccessPoint::kBookmarkManager, i + 1);
  }

  // 6th page load should not show the promo.
  ResetWithProfile(browser()->GetProfile());
  SendHandleGetPromoData("callback-6");
  const base::DictValue* response =
      web_ui()->call_data().back()->arg3()->GetIfDict();
  ASSERT_TRUE(response);
  EXPECT_FALSE(*response->FindBool("canShow"));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerAccountAwarePromoTest,
                       MaxDismissCountLimit) {
  AccountInfo account =
      SetUpWebSignedInPreferredAccount(/*include_bookmarks=*/true);
  SigninPrefs signin_prefs(*browser()->GetProfile()->GetPrefs());

  // 1st show & dismiss.
  SendHandleGetPromoData("callback-1");
  EXPECT_TRUE(
      *web_ui()->call_data().back()->arg3()->GetIfDict()->FindBool("canShow"));
  SendHandleOnPromoDismissed();
  EXPECT_EQ(1, signin_prefs.GetBookmarkManagerSigninPromoDismissCount(
                   account.GetGaiaId()));

  // 2nd show & dismiss on a new page load.
  ResetWithProfile(browser()->GetProfile());
  SendHandleGetPromoData("callback-2");
  EXPECT_TRUE(
      *web_ui()->call_data().back()->arg3()->GetIfDict()->FindBool("canShow"));
  SendHandleOnPromoDismissed();
  EXPECT_EQ(2, signin_prefs.GetBookmarkManagerSigninPromoDismissCount(
                   account.GetGaiaId()));

  // 3rd page load should not show the promo because dismiss count reached 2.
  ResetWithProfile(browser()->GetProfile());
  SendHandleGetPromoData("callback-3");
  EXPECT_FALSE(
      *web_ui()->call_data().back()->arg3()->GetIfDict()->FindBool("canShow"));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerAccountAwarePromoTest,
                       ClickSignsInAccount) {
  AccountInfo account =
      SetUpWebSignedInPreferredAccount(/*include_bookmarks=*/true);
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  ASSERT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  SendHandleGetPromoData("callback-1");
  EXPECT_TRUE(
      *web_ui()->call_data().back()->arg3()->GetIfDict()->FindBool("canShow"));

  SendHandleOnPromoClicked();
  EXPECT_TRUE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  EXPECT_EQ(account.GetAccountId(), identity_manager->GetPrimaryAccountId(
                                        signin::ConsentLevel::kSignin));
}

IN_PROC_BROWSER_TEST_F(BookmarkMessageHandlerAccountAwarePromoTest,
                       ClickAndDismissAfterPromoBecameIneligible) {
  SetUpWebSignedInPreferredAccount(/*include_bookmarks=*/true);

  SendHandleGetPromoData("callback-1");
  const base::DictValue* response =
      web_ui()->call_data().back()->arg3()->GetIfDict();
  ASSERT_TRUE(response);
  EXPECT_TRUE(*response->FindBool("canShow"));

  // Make the promo ineligible by updating the preferred account so it has no
  // bookmark preview data. This triggers `prefs::kAccountPreviewPreference`
  // observers, firing a `"promo-data-updated"` WebUI listener event with
  // `canShow = false`.
  SetUpWebSignedInPreferredAccount(/*include_bookmarks=*/false);
  const content::TestWebUI::CallData& listener_data =
      *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", listener_data.function_name());
  EXPECT_EQ("promo-data-updated", listener_data.arg1()->GetString());
  EXPECT_FALSE(*listener_data.arg2()->GetIfDict()->FindBool("canShow"));

  // Clicking or dismissing after becoming ineligible (including a double
  // dismiss) should return early without crashing.
  SendHandleOnPromoClicked();
  SendHandleOnPromoDismissed();
  SendHandleOnPromoDismissed();
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
