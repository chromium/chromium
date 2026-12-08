// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/webid/fedcm_account_selection_view_desktop.h"

#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <variant>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_occlusion_observer.h"
#include "chrome/browser/ui/tabs/inactive_window_mouse_event_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/chrome_constrained_window_views_client.h"
#include "chrome/browser/ui/views/webid/account_selection_bubble_view.h"
#include "chrome/browser/ui/views/webid/account_selection_view_base.h"
#include "chrome/browser/ui/views/webid/account_selection_view_test_base.h"
#include "chrome/browser/ui/webauthn/ambient/ambient_login_permission_controller.h"
#include "chrome/browser/ui/webauthn/ambient/ambient_login_permission_request.h"
#include "chrome/browser/ui/webid/account_selection_view.h"
#include "chrome/browser/ui/webid/identity_ui_utils.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/mock_permission_prompt_factory.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/webid/identity_request_dialog_controller.h"
#include "content/public/common/content_features.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/input_event_activation_protector.h"
#include "ui/views/metrics.h"
#include "ui/views/test/mock_input_event_activation_protector.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"

namespace webid {

using LoginState = content::IdentityRequestAccount::LoginState;
using SignInMode = content::IdentityRequestAccount::SignInMode;
using TokenError = content::IdentityCredentialTokenError;
using DismissReason = content::IdentityRequestDialogController::DismissReason;
class FedCmAccountSelectionViewDesktopTest;
class TestAccountSelectionView;

// Mock AccountSelectionViewBase which tracks state.
class TestAccountSelectionView : public AccountSelectionViewBase,
                                 public views::View {
  METADATA_HEADER(TestAccountSelectionView, views::View)

 public:
  explicit TestAccountSelectionView(FedCmAccountSelectionView* owner)
      : AccountSelectionViewBase(
            owner,
            /*url_loader_factory=*/nullptr,
            content::RelyingPartyData(/*rp_for_display=*/u"",
                                      /*iframe_for_display=*/u""),
            /*device_scale_factor=*/1.f) {}

  enum class SheetType {
    kAccountPicker,
    kConfirmAccount,
    kVerifying,
    kFailure,
    kError,
    kRequestPermission,
    kLoading,
    kIdpPicker,
  };

  ~TestAccountSelectionView() override = default;

  TestAccountSelectionView(const TestAccountSelectionView&) = delete;
  TestAccountSelectionView& operator=(const TestAccountSelectionView&) = delete;

  void ShowMultiAccountPicker(
      const std::vector<IdentityRequestAccountPtr>& accounts,
      const std::vector<IdentityProviderDataPtr>& idp_list,
      const gfx::Image& rp_icon,
      bool show_back_button) override {
    show_back_button_ = show_back_button;
    sheet_type_ = SheetType::kAccountPicker;

    account_ids_.clear();
    for (const auto& account : accounts) {
      account_ids_.push_back(account->id);
    }
  }

  void ShowVerifyingSheet(const IdentityRequestAccountPtr& account,
                          const std::u16string& title) override {
    sheet_type_before_verifying_ = sheet_type_;
    sheet_type_ = SheetType::kVerifying;
    account_ids_ = {account->id};
    show_back_button_ = false;
  }

  void ShowSingleAccountConfirmDialog(const IdentityRequestAccountPtr& account,
                                      bool show_back_button) override {
    show_back_button_ = show_back_button;
    sheet_type_ = SheetType::kConfirmAccount;
    account_ids_ = {account->id};
  }

  void ShowFailureDialog(
      const std::u16string& idp_for_display,
      const content::IdentityProviderMetadata& idp_metadata) override {
    sheet_type_ = SheetType::kFailure;
    account_ids_ = {};
    show_back_button_ = false;
  }

  void ShowErrorDialog(const std::u16string& idp_for_display,
                       const content::IdentityProviderMetadata& idp_metadata,
                       const std::optional<TokenError>& error) override {
    sheet_type_ = SheetType::kError;
    account_ids_ = {};
    show_back_button_ = false;
  }

  void ShowRequestPermissionDialog(
      const IdentityRequestAccountPtr& account) override {
    show_back_button_ = true;
    sheet_type_ = SheetType::kRequestPermission;
    account_ids_ = {account->id};
  }

  void ShowIdpPicker(const std::vector<IdentityProviderDataPtr>& idp_list,
                     const gfx::Image& rp_icon,
                     bool show_back_button) override {
    sheet_type_ = SheetType::kIdpPicker;
    account_ids_ = {};
    show_back_button_ = show_back_button;
    idp_config_urls_ = {};
    for (const auto& idp : idp_list) {
      idp_config_urls_.push_back(idp->idp_metadata.config_url);
    }
  }

  void UpdateTitleAndSubtitle(
      const content::RelyingPartyData& rp_data) override {
    AccountSelectionViewBase::UpdateTitleAndSubtitle(rp_data);
    if (on_update_title_and_subtitle_) {
      std::move(on_update_title_and_subtitle_).Run();
    }
  }

  std::string GetDialogTitle() const override { return std::string(); }
  std::optional<std::string> GetDialogSubtitle() const override {
    return std::nullopt;
  }

  // Run once while the title and subtitle are being updated.
  base::OnceClosure on_update_title_and_subtitle_;
  bool show_back_button_{false};
  std::optional<SheetType> sheet_type_{SheetType::kLoading};
  // The sheet that the verifying sheet was shown over.
  std::optional<SheetType> sheet_type_before_verifying_;
  std::vector<std::string> account_ids_;
  std::vector<GURL> idp_config_urls_;
};
BEGIN_METADATA(TestAccountSelectionView)
END_METADATA

class TestAccountWidgetDelegate : public views::WidgetDelegate {
 public:
  explicit TestAccountWidgetDelegate(
      std::unique_ptr<TestAccountSelectionView> account_selection_view) {
    SetContentsView(std::move(account_selection_view));
  }
  ~TestAccountWidgetDelegate() override = default;
  TestAccountWidgetDelegate(const TestAccountWidgetDelegate&) = delete;
  TestAccountWidgetDelegate& operator=(const TestAccountWidgetDelegate&) =
      delete;
};

namespace {

constexpr char16_t kTopFrameEtldPlusOne[] = u"top-frame-example.com";
constexpr char kIdpEtldPlusOne[] = "idp-example.com";
constexpr char kConfigUrl[] = "https://idp-example.com/fedcm.json";
constexpr char kLoginUrl[] = "https://idp-example.com/login";
constexpr char kConfigUrl2[] = "https://idp2-example.com/fedcm.json";

constexpr char kAccountId1[] = "account_id1";
constexpr char kAccountId2[] = "account_id2";

// Mock version of FedCmModalDialogView for injection during tests.
class MockFedCmModalDialogView : public FedCmModalDialogView {
 public:
  explicit MockFedCmModalDialogView(content::WebContents* web_contents,
                                    FedCmModalDialogView::Observer* observer)
      : FedCmModalDialogView(web_contents, observer) {}
  ~MockFedCmModalDialogView() override = default;

  MockFedCmModalDialogView(const MockFedCmModalDialogView&) = delete;
  MockFedCmModalDialogView& operator=(const MockFedCmModalDialogView&) = delete;

  content::WebContents* ShowPopupWindow(const GURL& url,
                                        bool user_close_cancels_flow) override {
    user_close_cancels_flow_ = user_close_cancels_flow;
    ++show_popup_window_count_;
    return nullptr;
  }
  bool UserCloseCancelsFlow() override { return user_close_cancels_flow_; }

  void SetCustomYPosition(int y) override { ++set_custom_y_position_count_; }

  void SetActiveModeSheetType(webid::SheetType) override {
    ++set_active_mode_sheet_type_count_;
  }

  MOCK_METHOD(void, ClosePopupWindow, (), (override));
  MOCK_METHOD(void, ResizeAndFocusPopupWindow, (), (override));

  bool user_close_cancels_flow_ = false;
  int show_popup_window_count_ = 0;
  int set_custom_y_position_count_ = 0;
  int set_active_mode_sheet_type_count_ = 0;
};

class FakeTabInterface : public tabs::MockTabInterface {
 public:
  explicit FakeTabInterface(content::WebContents* contents)
      : contents_(contents) {}
  content::WebContents* GetContents() const override { return contents_; }

  base::CallbackListSubscription RegisterDidActivate(
      DidActivateCallback callback) override;
  base::CallbackListSubscription RegisterWillDeactivate(
      WillDeactivateCallback callback) override;
  void SetIsActivated(bool active);
  bool IsActivated() const override { return is_activated_; }
  bool CanShowModalUI() const override { return true; }
  ui::UnownedUserDataHost& GetUnownedUserDataHost() override { return host_; }

 private:
  using DidActivateCallbackList =
      base::RepeatingCallbackList<void(TabInterface*)>;
  DidActivateCallbackList did_enter_foreground_callback_list_;

  using WillDeactivateCallbackList =
      base::RepeatingCallbackList<void(TabInterface*)>;
  WillDeactivateCallbackList will_enter_background_callback_list_;

  raw_ptr<content::WebContents> contents_;
  bool is_activated_ = true;
  ui::UnownedUserDataHost host_;
};

void FakeTabInterface::SetIsActivated(bool active) {
  if (is_activated_ != active) {
    if (!active) {
      will_enter_background_callback_list_.Notify(this);
    }
    is_activated_ = active;
    if (active) {
      did_enter_foreground_callback_list_.Notify(this);
    }
  }
}

base::CallbackListSubscription FakeTabInterface::RegisterDidActivate(
    DidActivateCallback callback) {
  return did_enter_foreground_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription FakeTabInterface::RegisterWillDeactivate(
    WillDeactivateCallback callback) {
  return will_enter_background_callback_list_.Add(std::move(callback));
}

// Test FedCmAccountSelectionView which uses TestAccountSelectionView.
class TestFedCmAccountSelectionView : public FedCmAccountSelectionView {
 public:
  TestFedCmAccountSelectionView(Delegate* delegate,
                                tabs::TabInterface* tab,
                                FedCmAccountSelectionViewDesktopTest* test)
      : FedCmAccountSelectionView(delegate, tab), test_(test) {
    auto input_protector =
        std::make_unique<views::MockInputEventActivationProtector>();
    ON_CALL(*input_protector, IsPossiblyUnintendedInteraction)
        .WillByDefault(testing::Return(false));
    SetInputEventActivationProtectorForTesting(std::move(input_protector));
    // Hook some tab interface events to simulate some TabDialogManager
    // behaviors.
    tab_subscriptions_.push_back(
        tab->RegisterWillDeactivate(base::BindRepeating(
            &TestFedCmAccountSelectionView::TabWillEnterBackground,
            base::Unretained(this))));
    tab_subscriptions_.push_back(tab->RegisterDidActivate(
        base::BindRepeating(&TestFedCmAccountSelectionView::TabForegrounded,
                            base::Unretained(this))));
  }
  ~TestFedCmAccountSelectionView() override {
    // Ensure the dialog is closed before the widget delegate is destroyed.
    Close(/*notify_delegate=*/false, /*hide_widget=*/false);
  }

  TestFedCmAccountSelectionView(const TestFedCmAccountSelectionView&) = delete;
  TestFedCmAccountSelectionView& operator=(
      const TestFedCmAccountSelectionView&) = delete;

  blink::mojom::RpContext GetRpContext() { return rp_context_; }
  size_t num_dialogs_{0u};
  // The type of the most recently created dialog, if any.
  std::optional<DialogType> created_dialog_type_;

  bool can_fit_in_web_contents_{true};
  bool dialog_position_updated_{false};
  TestAccountSelectionView* GetTestView() {
    return static_cast<TestAccountSelectionView*>(account_selection_view());
  }
  MockFedCmModalDialogView* GetPopupWindow() {
    return static_cast<MockFedCmModalDialogView*>(GetPopupWindowForTesting());
  }

  // Returns the params passed to the most recent `ShowDialog()` call, if any.
  const tabs::TabDialogManager::Params* dialog_params() const {
    return params_.get();
  }

 protected:
  AccountSelectionViewBase* CreateDialogView(
      bool has_modal_support,
      const content::RelyingPartyData& rp_data,
      const std::optional<std::u16string>& idp_title,
      blink::mojom::RpContext rp_context,
      blink::mojom::RpMode rp_mode,
      DialogType* out_dialog_type) override {
    ++num_dialogs_;
    rp_context_ = rp_context;
    if (rp_mode == blink::mojom::RpMode::kActive && has_modal_support) {
      *out_dialog_type = FedCmAccountSelectionView::DialogType::MODAL;
    } else {
      *out_dialog_type = FedCmAccountSelectionView::DialogType::BUBBLE;
    }
    created_dialog_type_ = *out_dialog_type;
    parked_dialog_view_ = std::make_unique<TestAccountSelectionView>(this);
    return static_cast<AccountSelectionViewBase*>(
        views::AsViewClass<TestAccountSelectionView>(
            parked_dialog_view_.get()));
  }

  bool CanFitInWebContents() override { return can_fit_in_web_contents_; }
  void UpdateDialogPosition() override { dialog_position_updated_ = true; }
  std::unique_ptr<views::Widget> CreateDialogWidget() override;
  std::unique_ptr<views::View> ExtractDialogContentsView() override;
  std::unique_ptr<FedCmModalDialogView> CreatePopupWindow() override;

 protected:
  // Let's stub-out the ShowDialog operation for testing.
  void ShowDialog(
      views::Widget* widget,
      std::unique_ptr<tabs::TabDialogManager::Params> params) override {
    params_ = std::move(params);
    widget->Show();
    widget->SetVisible(true);
    managed_widget_ = widget->GetWeakPtr();
  }

  void UpdateDialogVisibility(bool requested_visibility) override {
    if (views::Widget* widget = GetDialogWidget(); IsDialogManaged(widget)) {
      widget->SetVisible(requested_visibility);
    }
  }

  // Like `TabDialogManager`, only manages the widget passed to `ShowDialog()`,
  // not a widget that replaced it.
  bool IsDialogManaged(views::Widget* widget) override {
    return widget && managed_widget_.get() == widget;
  }

  // We also need to simulate some of the TabDialogManager behaviors.
  void TabWillEnterBackground(tabs::TabInterface* tab) {
    if (auto* widget = GetDialogWidget()) {
      widget->Hide();
    }
  }

  void TabForegrounded(tabs::TabInterface* tab) {
    if (auto* widget = GetDialogWidget()) {
      bool should_show = true;
      if (params_ && params_->should_show_callback) {
        params_->should_show_callback.Run(should_show);
      }
      if (tab->IsActivated() && should_show) {
        widget->SetVisible(true);
      }
    }
  }

 private:
  std::vector<base::CallbackListSubscription> tab_subscriptions_;
  std::unique_ptr<tabs::TabDialogManager::Params> params_;
  std::unique_ptr<TestAccountWidgetDelegate> account_widget_delegate_;
  blink::mojom::RpContext rp_context_;
  raw_ptr<FedCmAccountSelectionViewDesktopTest> test_;
  // The widget passed to `ShowDialog()`, if it still exists.
  base::WeakPtr<views::Widget> managed_widget_;
};

// Stub AccountSelectionView::Delegate.
class StubAccountSelectionViewDelegate : public AccountSelectionView::Delegate {
 public:
  explicit StubAccountSelectionViewDelegate(content::WebContents* web_contents)
      : web_contents_(web_contents) {}
  ~StubAccountSelectionViewDelegate() override = default;

  StubAccountSelectionViewDelegate(const StubAccountSelectionViewDelegate&) =
      delete;
  StubAccountSelectionViewDelegate& operator=(
      const StubAccountSelectionViewDelegate&) = delete;

  void OnAccountSelected(
      const GURL& idp_config_url,
      const std::string& account_id,
      const content::IdentityRequestAccount::LoginState&) override {
    selected_idp_config_url_ = idp_config_url;
    selected_account_id_ = account_id;
  }
  void OnDismiss(DismissReason dismiss_reason) override {
    dismiss_reason_ = dismiss_reason;
    if (on_dismiss_) {
      std::move(on_dismiss_).Run();
    }
  }
  void OnLoginToIdP(const GURL& idp_config_url,
                    const GURL& idp_login_url) override {
    ++login_to_idp_count_;
  }
  void OnMoreDetails() override {}
  void OnAccountsDisplayed() override {
    ++accounts_displayed_count_;
    if (on_accounts_displayed_) {
      std::move(on_accounts_displayed_).Run();
    }
  }
  void OnNativeAppResult(const std::string& token) override {}
  void OnNativeAppError(
      const content::IdentityCredentialTokenError& error) override {}
  void OnNativeAppLoginFinished() override {}
  gfx::NativeView GetNativeView() override { return gfx::NativeView(); }

  content::WebContents* GetWebContents() override { return web_contents_; }
  content::IdentityRequestDialogController::PassiveDialogVolume
  GetPassiveDialogVolume() const override {
    return content::IdentityRequestDialogController::PassiveDialogVolume::
        kDefault;
  }
  std::optional<DismissReason> GetDismissReason() { return dismiss_reason_; }
  std::optional<std::string> GetSelectedAccountId() {
    return selected_account_id_;
  }
  std::optional<GURL> GetSelectedIdpConfigUrl() const {
    return selected_idp_config_url_;
  }
  int GetAccountsDisplayedCount() const { return accounts_displayed_count_; }
  int GetLoginToIdpCount() const { return login_to_idp_count_; }

  void SetOnDismissClosure(base::OnceClosure on_dismiss) {
    on_dismiss_ = std::move(on_dismiss);
  }

  void SetOnAccountsDisplayedClosure(base::OnceClosure on_accounts_displayed) {
    on_accounts_displayed_ = std::move(on_accounts_displayed);
  }

 private:
  raw_ptr<content::WebContents> web_contents_;
  std::optional<DismissReason> dismiss_reason_;
  std::optional<std::string> selected_account_id_;
  std::optional<GURL> selected_idp_config_url_;
  int accounts_displayed_count_ = 0;
  int login_to_idp_count_ = 0;
  base::OnceClosure on_dismiss_;
  base::OnceClosure on_accounts_displayed_;
};

content::RelyingPartyData GetRpData() {
  return content::RelyingPartyData(kTopFrameEtldPlusOne,
                                   /*iframe_for_display=*/u"");
}

// Counts the calls to `HideSuggestions()`.
class HideCountingAutofillClient : public autofill::TestContentAutofillClient {
 public:
  using autofill::TestContentAutofillClient::TestContentAutofillClient;

  void HideSuggestions(
      autofill::SuggestionHidingReason reason,
      std::optional<autofill::FillingProduct> product) override {
    ++hide_count_;
    autofill::TestContentAutofillClient::HideSuggestions(reason, product);
  }

  int hide_count() const { return hide_count_; }

 private:
  int hide_count_ = 0;
};

}  // namespace

class FedCmAccountSelectionViewDesktopTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    test_web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    tab_interface_ =
        std::make_unique<FakeTabInterface>(test_web_contents_.get());
    delegate_ = std::make_unique<StubAccountSelectionViewDelegate>(
        test_web_contents_.get());

    histogram_tester_ = std::make_unique<base::HistogramTester>();

    idp_data_ = CreateIdentityProviderData();
    accounts_ = {CreateAccount(idp_data_)};
    new_accounts_ = {CreateAccount(idp_data_)};
  }

  IdentityProviderDataPtr CreateIdentityProviderData(
      bool has_login_status_mismatch = false,
      const std::vector<content::IdentityRequestDialogDisclosureField>&
          disclosure_fields = kDefaultDisclosureFields) {
    return base::MakeRefCounted<content::IdentityProviderData>(
        /*idp_for_display=*/"", content::IdentityProviderMetadata(),
        content::ClientMetadata(GURL(), GURL(), GURL(), gfx::Image()),
        blink::mojom::RpContext::kSignIn, /*format=*/std::nullopt,
        disclosure_fields, has_login_status_mismatch);
  }

  IdentityRequestAccountPtr CreateAccount(
      IdentityProviderDataPtr idp,
      LoginState idp_claimed_login_state = LoginState::kSignUp,
      LoginState browser_trusted_login_state = LoginState::kSignUp,
      std::string account_id = kAccountId1) {
    IdentityRequestAccountPtr account = base::MakeRefCounted<Account>(
        account_id, "", "", "", "", "", GURL(), "", "",
        /*potentially_approved_origin_hashes=*/std::vector<std::string>(),
        /*login_hints=*/std::vector<std::string>(),
        /*domain_hints=*/std::vector<std::string>(),
        /*labels=*/std::vector<std::string>(),
        /*idp_claimed_login_state=*/idp_claimed_login_state,
        /*browser_trusted_login_state=*/browser_trusted_login_state);
    if (idp_claimed_login_state == LoginState::kSignUp) {
      account->fields = idp->disclosure_fields;
    }
    account->identity_provider = std::move(idp);
    return account;
  }

  std::vector<IdentityRequestAccountPtr> CreateAccounts(
      const std::vector<std::pair<std::string, LoginState>>& account_infos,
      IdentityProviderDataPtr idp_data) {
    std::vector<IdentityRequestAccountPtr> accounts;
    for (const auto& account_info : account_infos) {
      accounts.emplace_back(base::MakeRefCounted<Account>(
          account_info.first, "", "", "", "", "", GURL(), "", "",
          /*potentially_approved_origin_hashes=*/std::vector<std::string>(),
          /*login_hints=*/std::vector<std::string>(),
          /*domain_hints=*/std::vector<std::string>(),
          /*labels=*/std::vector<std::string>(),
          /*idp_claimed_login_state=*/account_info.second,
          /*browser_trusted_login_state=*/account_info.second));
      if (account_info.second == LoginState::kSignUp) {
        accounts.back()->fields = idp_data->disclosure_fields;
      }
      accounts.back()->identity_provider = idp_data;
    }
    return accounts;
  }

  // Runs the tasks that have already been posted to the current sequence, such
  // as the task that handles an ambient bubble decision, or the task that
  // closes the dialog after `OnCloseButtonClicked()`.
  void RunPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  std::unique_ptr<TestFedCmAccountSelectionView> CreateAndShow(
      const std::vector<IdentityRequestAccountPtr>& accounts,
      blink::mojom::RpMode rp_mode = blink::mojom::RpMode::kPassive) {
    auto controller = std::make_unique<TestFedCmAccountSelectionView>(
        delegate_.get(), tab_interface_.get(), this);
    Show(*controller, accounts, rp_mode);
    return controller;
  }

  void Show(TestFedCmAccountSelectionView& controller,
            const std::vector<IdentityRequestAccountPtr>& accounts,
            blink::mojom::RpMode rp_mode,
            const std::vector<IdentityRequestAccountPtr>& new_accounts =
                std::vector<IdentityRequestAccountPtr>()) {
    controller.Show(content::RelyingPartyData(kTopFrameEtldPlusOne,
                                              /*iframe_for_display=*/u""),
                    {idp_data_}, accounts, rp_mode, new_accounts);
  }

  std::unique_ptr<TestFedCmAccountSelectionView> CreateAndShowMismatchDialog(
      blink::mojom::RpContext rp_context = blink::mojom::RpContext::kSignIn,
      blink::mojom::RpMode rp_mode = blink::mojom::RpMode::kPassive) {
    auto controller = std::make_unique<TestFedCmAccountSelectionView>(
        delegate_.get(), tab_interface_.get(), this);
    controller->ShowFailureDialog(GetRpData(), kIdpEtldPlusOne, rp_context,
                                  rp_mode, content::IdentityProviderMetadata());
    EXPECT_EQ(TestAccountSelectionView::SheetType::kFailure,
              controller->GetTestView()->sheet_type_);
    return controller;
  }

  std::unique_ptr<TestFedCmAccountSelectionView> CreateAndShowErrorDialog(
      blink::mojom::RpContext rp_context = blink::mojom::RpContext::kSignIn,
      blink::mojom::RpMode rp_mode = blink::mojom::RpMode::kPassive) {
    auto controller = std::make_unique<TestFedCmAccountSelectionView>(
        delegate_.get(), tab_interface_.get(), this);
    controller->ShowErrorDialog(GetRpData(), kIdpEtldPlusOne, rp_context,
                                rp_mode, content::IdentityProviderMetadata(),
                                /*error=*/std::nullopt);
    EXPECT_EQ(TestAccountSelectionView::SheetType::kError,
              controller->GetTestView()->sheet_type_);
    return controller;
  }

  std::unique_ptr<TestFedCmAccountSelectionView> CreateAndShowLoadingDialog(
      blink::mojom::RpContext rp_context = blink::mojom::RpContext::kSignIn,
      blink::mojom::RpMode rp_mode = blink::mojom::RpMode::kActive) {
    auto controller = std::make_unique<TestFedCmAccountSelectionView>(
        delegate_.get(), tab_interface_.get(), this);
    controller->ShowLoadingDialog(GetRpData(), kIdpEtldPlusOne, rp_context,
                                  rp_mode);
    EXPECT_EQ(TestAccountSelectionView::SheetType::kLoading,
              controller->GetTestView()->sheet_type_);
    return controller;
  }

  std::unique_ptr<TestFedCmAccountSelectionView> CreateAndShowVerifyingDialog(
      const IdentityRequestAccountPtr& account,
      Account::SignInMode sign_in_mode,
      blink::mojom::RpMode rp_mode) {
    auto controller = std::make_unique<TestFedCmAccountSelectionView>(
        delegate_.get(), tab_interface_.get(), this);
    controller->ShowVerifyingDialog(GetRpData(), {idp_data_}, account,
                                    sign_in_mode, rp_mode);
    return controller;
  }

  void CreateAndShowPopupWindow(TestFedCmAccountSelectionView& controller) {
    int show_count = controller.GetPopupWindow()
                         ? controller.GetPopupWindow()->show_popup_window_count_
                         : 0;
    controller.ShowModalDialog(GURL(u"https://example.com"),
                               blink::mojom::RpMode::kPassive,
                               base::DoNothing());
    EXPECT_EQ(controller.GetPopupWindow()->show_popup_window_count_,
              show_count + 1);
  }

  std::unique_ptr<TestFedCmAccountSelectionView> CreateAndShowMultiIdp(
      const std::vector<IdentityProviderDataPtr>& idp_list,
      const std::vector<IdentityRequestAccountPtr>& accounts,
      blink::mojom::RpMode rp_mode) {
    auto controller = std::make_unique<TestFedCmAccountSelectionView>(
        delegate_.get(), tab_interface_.get(), this);
    controller->Show(content::RelyingPartyData(kTopFrameEtldPlusOne,
                                               /*iframe_for_display=*/u""),
                     idp_list, accounts, rp_mode,
                     /*new_accounts=*/std::vector<IdentityRequestAccountPtr>());
    return controller;
  }

  void OpenLoginToIdpPopup(TestFedCmAccountSelectionView* controller) {
    controller->OnLoginToIdP(GURL(kConfigUrl), GURL(kLoginUrl),
                             CreateMouseEvent());
    CreateAndShowPopupWindow(*controller);
  }

  std::unique_ptr<TestFedCmAccountSelectionView>
  CreateAndShowAccountsModalThroughPopupWindow(
      const std::vector<IdentityRequestAccountPtr>& all_accounts,
      const std::vector<IdentityRequestAccountPtr>& new_accounts) {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowLoadingDialog();

    // Emulate the login to IdP flow.
    OpenLoginToIdpPopup(controller.get());

    // Emulate user completing the sign-in flow and IdP prompts closing the
    // pop-up window and sending new accounts.
    controller->CloseModalDialog();

    Show(*controller, all_accounts, blink::mojom::RpMode::kActive,
         new_accounts);

    return controller;
  }

  std::unique_ptr<TestFedCmAccountSelectionView>
  CreateAndShowAccountsThroughUseAnotherAccount(
      const std::vector<std::pair<std::string, LoginState>>& old_account_infos,
      const std::vector<std::pair<std::string, LoginState>>& new_account_infos,
      blink::mojom::RpMode rp_mode = blink::mojom::RpMode::kPassive) {
    accounts_ = CreateAccounts(old_account_infos, idp_data_);
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, rp_mode);

    // Emulate the user clicking "use another account button".
    OpenLoginToIdpPopup(controller.get());

    // Emulate user completing the sign-in flow and IdP prompts closing the
    // pop-up window and sending new accounts.
    controller->CloseModalDialog();

    new_accounts_ = CreateAccounts(new_account_infos, idp_data_);

    std::vector<std::pair<std::string, LoginState>> combined_account_infos =
        old_account_infos;
    for (const auto& account_info : new_account_infos) {
      if (std::find(combined_account_infos.begin(),
                    combined_account_infos.end(),
                    account_info) != combined_account_infos.end()) {
        continue;
      }

      combined_account_infos.emplace_back(account_info);
    }

    const std::vector<IdentityRequestAccountPtr> combined_accounts =
        CreateAccounts(combined_account_infos, idp_data_);

    Show(*controller, combined_accounts, rp_mode, new_accounts_);

    return controller;
  }

  ui::MouseEvent CreateMouseEvent(
      base::TimeTicks timestamp = base::TimeTicks()) {
    return ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                          gfx::Point(), timestamp, ui::EF_LEFT_MOUSE_BUTTON, 0);
  }

  void TabWillEnterBackground(TestFedCmAccountSelectionView* view) {
    tab_interface_->SetIsActivated(false);
  }

  void TabForegrounded(TestFedCmAccountSelectionView* view) {
    tab_interface_->SetIsActivated(true);
  }

  content::WebContents* test_web_contents() { return test_web_contents_.get(); }

  HideCountingAutofillClient* autofill_client() {
    return autofill_client_injector_[test_web_contents()];
  }

 protected:
  TestingProfile profile_;

  // This enables uses of TestWebContents.
  content::RenderViewHostTestEnabler test_render_host_factories_;

  // Installs an Autofill client in `test_web_contents_`.
  autofill::TestAutofillClientInjector<HideCountingAutofillClient>
      autofill_client_injector_;

  std::unique_ptr<content::WebContents> test_web_contents_;
  std::unique_ptr<FakeTabInterface> tab_interface_;
  std::unique_ptr<views::Widget> dialog_widget_;
  std::unique_ptr<StubAccountSelectionViewDelegate> delegate_;
  std::unique_ptr<base::HistogramTester> histogram_tester_;

  IdentityProviderDataPtr idp_data_;
  std::vector<IdentityRequestAccountPtr> accounts_;
  std::vector<IdentityRequestAccountPtr> new_accounts_;
};

namespace {

std::unique_ptr<views::Widget>
TestFedCmAccountSelectionView::CreateDialogWidget() {
  views::Widget::InitParams params =
      test_->CreateParams(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                          views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  account_widget_delegate_ = std::make_unique<TestAccountWidgetDelegate>(
      base::WrapUnique(views::AsViewClass<TestAccountSelectionView>(
          parked_dialog_view_.release())));
  params.delegate = account_widget_delegate_.get();
  return test_->CreateTestWidget(std::move(params));
}

std::unique_ptr<views::View>
TestFedCmAccountSelectionView::ExtractDialogContentsView() {
  return GetDialogWidget()
      ->RemoveClientContentsView<TestAccountSelectionView>();
}

std::unique_ptr<FedCmModalDialogView>
TestFedCmAccountSelectionView::CreatePopupWindow() {
  return std::make_unique<MockFedCmModalDialogView>(test_->test_web_contents(),
                                                    this);
}

}  // namespace

TEST_F(FedCmAccountSelectionViewDesktopTest, SingleAccountFlow) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that the passive mode bubble is shown without taking focus, and that it
// tells screen reader users how to focus it.
TEST_F(FedCmAccountSelectionViewDesktopTest, BubbleIsShownInactive) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kPassive);
  ASSERT_EQ(FedCmAccountSelectionView::DialogType::BUBBLE,
            controller->created_dialog_type_);

  ASSERT_TRUE(controller->dialog_params());
  EXPECT_TRUE(controller->dialog_params()->should_show_inactive);
  EXPECT_EQ(controller->GetDialogWidget()
                ->GetRootView()
                ->GetViewAccessibility()
                .GetCachedDescription(),
            l10n_util::GetStringUTF16(IDS_SHOW_BUBBLE_INACTIVE_DESCRIPTION));
}

// Tests that the active mode modal still takes focus when it is shown.
TEST_F(FedCmAccountSelectionViewDesktopTest, ModalIsShownActive) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
  ASSERT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);

  ASSERT_TRUE(controller->dialog_params());
  EXPECT_FALSE(controller->dialog_params()->should_show_inactive);
  EXPECT_TRUE(controller->GetDialogWidget()
                  ->GetRootView()
                  ->GetViewAccessibility()
                  .GetCachedDescription()
                  .empty());
}

// Tests that the bubble hides Autofill suggestions whenever it is shown, since
// they render above it.
TEST_F(FedCmAccountSelectionViewDesktopTest, BubbleHidesAutofillSuggestions) {
  ASSERT_TRUE(autofill_client());
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kPassive);
  ASSERT_EQ(FedCmAccountSelectionView::DialogType::BUBBLE,
            controller->created_dialog_type_);
  EXPECT_EQ(1, autofill_client()->hide_count());
  EXPECT_EQ(autofill::SuggestionHidingReason::kOverlappingWithAnotherPrompt,
            autofill_client()->popup_hiding_reason());

  // Hide the bubble because it no longer fits, and show it again.
  controller->can_fit_in_web_contents_ = false;
  controller->PrimaryMainFrameWasResized(/*width_changed=*/true);
  ASSERT_FALSE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(1, autofill_client()->hide_count());

  controller->can_fit_in_web_contents_ = true;
  controller->PrimaryMainFrameWasResized(/*width_changed=*/true);
  ASSERT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(2, autofill_client()->hide_count());
}

// Tests that the modal doesn't hide Autofill suggestions itself. It takes
// focus, which hides them.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ModalDoesNotHideAutofillSuggestions) {
  ASSERT_TRUE(autofill_client());
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
  ASSERT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);
  EXPECT_EQ(0, autofill_client()->hide_count());
}

TEST_F(FedCmAccountSelectionViewDesktopTest, MultipleAccountFlowReturning) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignIn}, {kAccountId2, LoginState::kSignIn}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

TEST_F(FedCmAccountSelectionViewDesktopTest, MultipleAccountFlowBack) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignUp}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  controller->OnBackButtonClicked();
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[1], CreateMouseEvent()));
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[1], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
}

// Test transitioning from IdP sign-in status mismatch failure dialog to regular
// sign-in dialog.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusMismatchDialogToSigninFlow) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();

  EXPECT_EQ(TestAccountSelectionView::SheetType::kFailure,
            controller->GetTestView()->sheet_type_);

  Show(*controller, accounts_, blink::mojom::RpMode::kPassive, new_accounts_);

  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_TRUE(
      controller->OnAccountSelected(new_accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);

  EXPECT_EQ(1u, controller->num_dialogs_);
}

// Test transitioning from IdP sign-in status mismatch failure dialog to regular
// sign-in dialog while the dialog is hidden. This emulates a user signing
// into the IdP in a different tab.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusMismatchDialogToSigninFlowHidden) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();

  EXPECT_EQ(TestAccountSelectionView::SheetType::kFailure,
            controller->GetTestView()->sheet_type_);

  // If the user switched tabs to sign-into the IdP, Show() may be called while
  // the associated FedCM tab is inactive. Show() should not show the
  // views::Widget in this case.
  TabWillEnterBackground(controller.get());
  Show(*controller, accounts_, blink::mojom::RpMode::kPassive, new_accounts_);
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  TabForegrounded(controller.get());
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);

  EXPECT_EQ(1u, controller->num_dialogs_);
}

TEST_F(FedCmAccountSelectionViewDesktopTest, AutoReauthnSingleAccountFlow) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowVerifyingDialog(accounts_[0], Account::SignInMode::kAuto,
                                   blink::mojom::RpMode::kPassive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

namespace {

// AccountSelectionViewDelegate which deletes the FedCmAccountSelectionView in
// OnAccountSelected().
class ViewDeletingAccountSelectionViewDelegate
    : public StubAccountSelectionViewDelegate {
 public:
  explicit ViewDeletingAccountSelectionViewDelegate(
      content::WebContents* web_contents)
      : StubAccountSelectionViewDelegate(web_contents) {}
  ~ViewDeletingAccountSelectionViewDelegate() override = default;

  ViewDeletingAccountSelectionViewDelegate(
      const ViewDeletingAccountSelectionViewDelegate&) = delete;
  ViewDeletingAccountSelectionViewDelegate& operator=(
      const ViewDeletingAccountSelectionViewDelegate&) = delete;

  void SetView(std::unique_ptr<FedCmAccountSelectionView> view) {
    view_ = std::move(view);
  }

  void OnAccountSelected(
      const GURL&,
      const std::string&,
      const content::IdentityRequestAccount::LoginState&) override {
    view_.reset();
  }

 private:
  std::unique_ptr<FedCmAccountSelectionView> view_;
};

}  // namespace

TEST_F(FedCmAccountSelectionViewDesktopTest, AccountSelectedDeletesView) {
  delegate_ = std::make_unique<ViewDeletingAccountSelectionViewDelegate>(
      test_web_contents_.get());
  ViewDeletingAccountSelectionViewDelegate* view_deleting_delegate =
      static_cast<ViewDeletingAccountSelectionViewDelegate*>(delegate_.get());

  accounts_ = {
      CreateAccount(idp_data_, LoginState::kSignIn, LoginState::kSignIn)};

  TestFedCmAccountSelectionView* view = nullptr;
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_);
    view = controller.get();
    view_deleting_delegate->SetView(std::move(controller));
  }

  // Destroys FedCmAccountSelectionView. Should not cause crash.
  EXPECT_FALSE(view->OnAccountSelected(accounts_[0], CreateMouseEvent()));
}

TEST_F(FedCmAccountSelectionViewDesktopTest, ShowNativeAppUiReturnsFalse) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  EXPECT_FALSE(controller->ShowNativeAppUi(content::NativeAppRequestOptions()));
}

TEST_F(FedCmAccountSelectionViewDesktopTest, ClickProtection) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // Use a mock input protector to more easily test. The protector rejects the
  // first input and accepts any subsequent input.
  auto input_protector =
      std::make_unique<views::MockInputEventActivationProtector>();
  EXPECT_CALL(*input_protector, IsPossiblyUnintendedInteraction)
      .WillOnce(testing::Return(true))
      .WillRepeatedly(testing::Return(false));
  controller->SetInputEventActivationProtectorForTesting(
      std::move(input_protector));

  EXPECT_FALSE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  // Nothing should change after first account selected.
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  // Should show verifying sheet after first account selected.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that when the auth re-authn dialog is closed, the relevant metric is
// recorded.
TEST_F(FedCmAccountSelectionViewDesktopTest, CloseAutoReauthnSheetMetric) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowVerifyingDialog(accounts_[0], Account::SignInMode::kAuto,
                                   blink::mojom::RpMode::kPassive);
  histogram_tester_->ExpectTotalCount("Blink.FedCm.ClosedSheetType.Desktop", 0);

  controller->OnCloseButtonClicked(CreateMouseEvent());
  RunPostedTasks();
  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.ClosedSheetType.Desktop",
      static_cast<int>(webid::SheetType::kAutoReauthn), 1);
}

// Tests that when the mismatch dialog is closed through the close icon, the
// relevant metric is recorded.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       MismatchDialogDismissedByCloseIconMetric) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();
  histogram_tester_->ExpectTotalCount(
      "Blink.FedCm.IdpSigninStatus.MismatchDialogResult", 0);

  // Emulate user clicking the close icon.
  controller->GetDialogWidget()->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);

  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.IdpSigninStatus.MismatchDialogResult",
      static_cast<int>(MismatchDialogResult::kDismissedByCloseIcon), 1);
}

// Tests that when the mismatch dialog is closed through means other than the
// close icon, the relevant metric is recorded.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       MismatchDialogDismissedForOtherReasonsMetric) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();
  histogram_tester_->ExpectTotalCount(
      "Blink.FedCm.IdpSigninStatus.MismatchDialogResult", 0);

  // Emulate user closing the mismatch dialog for an unspecified reason.
  controller->GetDialogWidget()->CloseWithReason(
      views::Widget::ClosedReason::kUnspecified);

  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.IdpSigninStatus.MismatchDialogResult",
      static_cast<int>(MismatchDialogResult::kDismissedForOtherReasons), 1);
}

// Tests that when FedCmAccountSelectionView is destroyed while the mismatch
// dialog is open, the relevant metric is recorded.
TEST_F(FedCmAccountSelectionViewDesktopTest, MismatchDialogDestroyedMetric) {
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog();
    histogram_tester_->ExpectTotalCount(
        "Blink.FedCm.IdpSigninStatus.MismatchDialogResult", 0);
  }

  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.IdpSigninStatus.MismatchDialogResult",
      static_cast<int>(MismatchDialogResult::kDismissedForOtherReasons), 1);
}

// Tests that when the continue button on the mismatch dialog is clicked, the
// relevant metric is recorded.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       MismatchDialogContinueClickedMetric) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();
  histogram_tester_->ExpectTotalCount(
      "Blink.FedCm.IdpSigninStatus.MismatchDialogResult", 0);

  // Emulate user clicking on "Continue" button in the mismatch dialog.
  OpenLoginToIdpPopup(controller.get());

  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.IdpSigninStatus.MismatchDialogResult",
      static_cast<int>(MismatchDialogResult::kContinued), 1);
}

// Tests that when the continue button on the mismatch dialog is clicked and
// then FedCmAccountSelectionView is destroyed, we record only the metric for
// the continue button being clicked.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       MismatchDialogContinueClickedThenDestroyedMetric) {
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog();
    histogram_tester_->ExpectTotalCount(
        "Blink.FedCm.IdpSigninStatus.MismatchDialogResult", 0);

    // Emulate user clicking on "Continue" button in the mismatch dialog.
    OpenLoginToIdpPopup(controller.get());
  }

  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.IdpSigninStatus.MismatchDialogResult",
      static_cast<int>(MismatchDialogResult::kContinued), 1);
}

// Test transitioning from IdP sign-in status mismatch dialog to regular sign-in
// dialog. This emulates a user signing into the IdP in a pop-up window and the
// pop-up window closes PRIOR to the mismatch dialog being updated to a regular
// sign-in dialog.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusPopupClosedBeforeAccountsPopulated) {
  {
    // Trigger IdP sign-in status mismatch dialog.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog();

    // Emulate user clicking on "Continue" button in the mismatch dialog.
    OpenLoginToIdpPopup(controller.get());

    // When pop-up window is shown, mismatch dialog should be hidden.
    EXPECT_FALSE(controller->IsDialogWidgetVisible());

    // Emulate user completing the sign-in flow and IdP prompts closing the
    // pop-up window.
    controller->CloseModalDialog();

    // Mismatch dialog should remain hidden because it has not been updated to
    // an accounts dialog yet.
    EXPECT_FALSE(controller->IsDialogWidgetVisible());

    histogram_tester_->ExpectTotalCount(
        "Blink.FedCm.IdpSigninStatus."
        "IdpClosePopupToBrowserShowAccountsDuration",
        0);
    histogram_tester_->ExpectTotalCount(
        "Blink.FedCm.IdpSigninStatus.PopupWindowResult", 0);

    // Emulate IdP sending the IdP sign-in status header which updates the
    // mismatch dialog to an accounts dialog.
    Show(*controller, accounts_, blink::mojom::RpMode::kPassive, new_accounts_);

    // Accounts dialog should now be visible. One account is logged in, so no
    // back button is shown.
    EXPECT_TRUE(controller->IsDialogWidgetVisible());
    EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  }

  histogram_tester_->ExpectTotalCount(
      "Blink.FedCm.IdpSigninStatus.IdpClosePopupToBrowserShowAccountsDuration",
      1);
  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.IdpSigninStatus.PopupWindowResult",
      static_cast<int>(FedCmAccountSelectionView::PopupWindowResult::
                           kAccountsReceivedAndPopupClosedByIdp),
      1);
}

// Test transitioning from IdP sign-in status mismatch dialog to regular sign-in
// dialog. This emulates a user signing into the IdP in a pop-up window and the
// pop-up window closes AFTER the mismatch dialog has been updated to a regular
// sign-in dialog.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusPopupClosedAfterAccountsPopulated) {
  {
    // Trigger IdP sign-in status mismatch dialog.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog();

    // Emulate user clicking on "Continue" button in the mismatch dialog.
    OpenLoginToIdpPopup(controller.get());

    // When pop-up window is shown, mismatch dialog should be hidden.
    EXPECT_FALSE(controller->IsDialogWidgetVisible());

    // Emulate IdP sending the IdP sign-in status header which updates the
    // mismatch dialog to an accounts dialog.
    Show(*controller, accounts_, blink::mojom::RpMode::kPassive, new_accounts_);

    // Accounts dialog should remain hidden because the pop-up window has not
    // been closed yet.
    EXPECT_FALSE(controller->IsDialogWidgetVisible());

    histogram_tester_->ExpectTotalCount(
        "Blink.FedCm.IdpSigninStatus."
        "IdpClosePopupToBrowserShowAccountsDuration",
        0);
    histogram_tester_->ExpectTotalCount(
        "Blink.FedCm.IdpSigninStatus.PopupWindowResult", 0);

    // Emulate IdP closing the pop-up window.
    controller->CloseModalDialog();

    // Accounts dialog should now be visible.
    EXPECT_TRUE(controller->IsDialogWidgetVisible());
  }

  histogram_tester_->ExpectTotalCount(
      "Blink.FedCm.IdpSigninStatus."
      "IdpClosePopupToBrowserShowAccountsDuration",
      1);
  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.IdpSigninStatus.PopupWindowResult",
      static_cast<int>(FedCmAccountSelectionView::PopupWindowResult::
                           kAccountsReceivedAndPopupClosedByIdp),
      1);
}

// Test that when user opens a pop-up window to complete the IDP sign-in flow,
// we record the appropriate metric when accounts are received but
// IdentityProvider.close() is not called.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusAccountsReceivedAndNoPopupClosedByIdpMetric) {
  {
    // Trigger IdP sign-in status mismatch dialog.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog();

    // Emulate user clicking on "Continue" button in the mismatch dialog.
    OpenLoginToIdpPopup(controller.get());

    // Emulate IdP sending the IdP sign-in status header which updates the
    // failure dialog to an accounts dialog.
    Show(*controller, accounts_, blink::mojom::RpMode::kPassive, new_accounts_);

    histogram_tester_->ExpectTotalCount(
        "Blink.FedCm.IdpSigninStatus.PopupWindowResult", 0);
  }

  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.IdpSigninStatus.PopupWindowResult",
      static_cast<int>(FedCmAccountSelectionView::PopupWindowResult::
                           kAccountsReceivedAndPopupNotClosedByIdp),
      1);
}

// Test that when user opens a pop-up window to complete the IDP sign-in flow,
// we record the appropriate metric when accounts are not received but
// IdentityProvider.close() is called.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusAccountsNotReceivedAndPopupClosedByIdpMetric) {
  {
    // Trigger IdP sign-in status mismatch dialog.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog();

    // Emulate user clicking on "Continue" button in the mismatch dialog.
    OpenLoginToIdpPopup(controller.get());

    // Emulate IdentityProvider.close() being called in the pop-up window.
    controller->CloseModalDialog();

    histogram_tester_->ExpectTotalCount(
        "Blink.FedCm.IdpSigninStatus.PopupWindowResult", 0);
  }

  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.IdpSigninStatus.PopupWindowResult",
      static_cast<int>(FedCmAccountSelectionView::PopupWindowResult::
                           kAccountsNotReceivedAndPopupClosedByIdp),
      1);
}

// Test that when user opens a pop-up window to complete the IDP sign-in flow,
// we record the appropriate metric when accounts are not received and
// IdentityProvider.close() is not called.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusAccountsNotReceivedAndNoPopupClosedByIdpMetric) {
  {
    // Trigger IdP sign-in status mismatch dialog.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog();

    // Emulate user clicking on "Continue" button in the mismatch dialog.
    OpenLoginToIdpPopup(controller.get());

    histogram_tester_->ExpectTotalCount(
        "Blink.FedCm.IdpSigninStatus.PopupWindowResult", 0);
  }

  histogram_tester_->ExpectUniqueSample(
      "Blink.FedCm.IdpSigninStatus.PopupWindowResult",
      static_cast<int>(FedCmAccountSelectionView::PopupWindowResult::
                           kAccountsNotReceivedAndPopupNotClosedByIdp),
      1);
}

// Test closing the IdP sign-in pop-up window through IdentityProvider.close()
// should not close the widget.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusPopupClosedViaIdentityProviderClose) {
  // Trigger IdP sign-in status mismatch dialog.
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();

  // Emulate user clicking on "Continue" button in the mismatch dialog.
  CreateAndShowPopupWindow(*controller);

  // Emulate IdentityProvider.close() being called in the pop-up window.
  controller->CloseModalDialog();

  // Widget should not be visible here.
  EXPECT_FALSE(controller->IsDialogWidgetVisible());
}

// Test closing the IdP sign-in pop-up window through means other than
// IdentityProvider.close() should also close the widget.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusPopupClosedViaPopupDestroyed) {
  // Trigger IdP sign-in status mismatch dialog.
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();

  // Emulate user clicking on "Continue" button in the mismatch dialog.
  CreateAndShowPopupWindow(*controller);

  // Emulate user closing the pop-up window.
  controller->GetPopupWindowForTesting()->WebContentsDestroyed();

  // Widget should be closed.
  EXPECT_FALSE(controller->GetDialogWidget());
}

// Test that the mismatch dialog can be shown again after the pop-up window is
// closed.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusMismatchDialogReshown) {
  // Trigger IdP sign-in status mismatch dialog.
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();

  // Emulate user clicking on "Continue" button in the mismatch dialog.
  CreateAndShowPopupWindow(*controller);

  // Mismatch dialog should be hidden because pop-up window is open.
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate IdentityProvider.close() being called in the pop-up window.
  controller->CloseModalDialog();

  // Mismatch dialog should remain hidden because it has not been updated to an
  // accounts dialog yet.
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate another mismatch so we need to show the mismatch dialog again.
  controller->ShowFailureDialog(
      GetRpData(), kIdpEtldPlusOne, blink::mojom::RpContext::kSignIn,
      blink::mojom::RpMode::kPassive, content::IdentityProviderMetadata());

  // Mismatch dialog is visible again.
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
}

// Tests that RP context is properly set for the mismatch UI.
TEST_F(FedCmAccountSelectionViewDesktopTest, MismatchDialogWithRpContext) {
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog();
    EXPECT_EQ(controller->GetRpContext(), blink::mojom::RpContext::kSignIn);
  }
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog(blink::mojom::RpContext::kSignUp);
    EXPECT_EQ(controller->GetRpContext(), blink::mojom::RpContext::kSignUp);
  }
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog(blink::mojom::RpContext::kContinue);
    EXPECT_EQ(controller->GetRpContext(), blink::mojom::RpContext::kContinue);
  }
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowMismatchDialog(blink::mojom::RpContext::kUse);
    EXPECT_EQ(controller->GetRpContext(), blink::mojom::RpContext::kUse);
  }
}

// Tests the following
// 1. pop-up window is closed
// 2. visibility changes to hidden e.g. user navigates to different tab
// 3. Show() is invoked
// 4. widget should remain hidden
// 5. visibility changes to visible e.g. user navigates back to same tab
// 6. widget should now be visible
TEST_F(FedCmAccountSelectionViewDesktopTest,
       BubbleWidgetAfterPopupRemainsHiddenAfterAccountsFetched) {
  // Trigger IdP sign-in status mismatch dialog.
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();
  // Emulate user clicking on "Continue" button in the mismatch dialog.
  OpenLoginToIdpPopup(controller.get());

  // Emulate IdP closing the pop-up window.
  controller->CloseModalDialog();

  TabWillEnterBackground(controller.get());

  // Emulate IdP sending the IdP sign-in status header which updates the
  // mismatch dialog to an accounts dialog.
  Show(*controller, accounts_, blink::mojom::RpMode::kPassive, new_accounts_);
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  TabForegrounded(controller.get());
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
}

// Tests the following
// 1. pop-up window is closed
// 2. visibility changes to hidden e.g. user navigates to different tab
// 3. visibility changes to visible e.g. user navigates back to same tab
// 4. widget should remain hidden
// 5. Show() is invoked
// 6. widget should now be visible
TEST_F(FedCmAccountSelectionViewDesktopTest,
       BubbleWidgetAfterPopupRemainsHiddenBeforeAccountsFetched) {
  // Trigger IdP sign-in status mismatch dialog.
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();
  // Emulate user clicking on "Continue" button in the mismatch dialog.
  OpenLoginToIdpPopup(controller.get());

  // Emulate IdP closing the pop-up window.
  controller->CloseModalDialog();

  // Switch to a different tab and then switch back to the same tab. The widget
  // should remain hidden because the mismatch dialog has not been updated into
  // an accounts dialog yet.
  TabWillEnterBackground(controller.get());
  EXPECT_FALSE(controller->IsDialogWidgetVisible());
  TabForegrounded(controller.get());
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate IdP sending the IdP sign-in status header which updates the
  // mismatch dialog to an accounts dialog.
  Show(*controller, accounts_, blink::mojom::RpMode::kPassive, new_accounts_);

  // The widget should now be visible.
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
}

// Test transitioning from IdP sign-in status mismatch failure dialog to regular
// sign-in dialog where two accounts are logged in at once.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpSigninStatusMismatchMultiAccount) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMismatchDialog();

  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignUp}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  new_accounts_ = accounts_;

  Show(*controller, accounts_, blink::mojom::RpMode::kPassive, new_accounts_);

  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  // Should have only shown both accounts.
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));
  // There are no other accounts, so back button should not be present.
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);

  EXPECT_TRUE(
      controller->OnAccountSelected(new_accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
  EXPECT_TRUE(
      controller->OnAccountSelected(new_accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_EQ(1u, controller->num_dialogs_);
}

// Test the use another account flow, resulting in the new account being shown
// after logging in.
TEST_F(FedCmAccountSelectionViewDesktopTest, UseAnotherAccount) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowAccountsThroughUseAnotherAccount(
          /*old_account_infos=*/{{kAccountId1, LoginState::kSignUp}},
          /*new_account_infos=*/{{kAccountId2, LoginState::kSignUp}});

  // Only the newly logged in account is shown in the latest dialog.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));

  // Back button must be showing since there are multiple accounts.
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);

  // Clicking the back button shows all the accounts.
  controller->OnBackButtonClicked();
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));
}

// Test the use another account flow when signing into the same account that the
// user started with.
TEST_F(FedCmAccountSelectionViewDesktopTest, UseAnotherAccountForSameAccount) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowAccountsThroughUseAnotherAccount(
          /*old_account_infos=*/{{kAccountId1, LoginState::kSignUp}},
          /*new_account_infos=*/{{kAccountId1, LoginState::kSignUp}});

  // Only the newly logged in account is shown in the latest dialog.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  // Back button must NOT be showing since there is only one account.
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
}

// Test the use another account flow, resulting in account chooser UI if it's a
// returning account.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       UseAnotherAccountForReturningAccount) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowAccountsThroughUseAnotherAccount(
          /*old_account_infos=*/{{kAccountId1, LoginState::kSignUp}},
          /*new_account_infos=*/{{kAccountId2, LoginState::kSignIn}});

  // The account chooser UI is NOT skipped.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
}

// Test the use another account flow in a modal, resulting in the new account
// being shown after logging in.
TEST_F(FedCmAccountSelectionViewDesktopTest, UseAnotherAccountModal) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowAccountsThroughUseAnotherAccount(
          /*old_account_infos=*/{{kAccountId1, LoginState::kSignUp}},
          /*new_account_infos=*/{{kAccountId2, LoginState::kSignUp}},
          /*rp_mode=*/blink::mojom::RpMode::kActive);

  // The permission UI is NOT skipped.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
}

// Test the use another account flow in a modal when signing into the same
// account that the user started with.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       UseAnotherAccountModalForSameAccount) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowAccountsThroughUseAnotherAccount(
          /*old_account_infos=*/{{kAccountId1, LoginState::kSignUp}},
          /*new_account_infos=*/{{kAccountId1, LoginState::kSignUp}},
          /*rp_mode=*/blink::mojom::RpMode::kActive);

  // The permission UI is NOT skipped.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Test the use another account flow in a modal, resulting in no account chooser
// UI if it's a returning account.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       UseAnotherAccountModalForReturningAccount) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowAccountsThroughUseAnotherAccount(
          /*old_account_infos=*/{{kAccountId1, LoginState::kSignUp}},
          /*new_account_infos=*/{{kAccountId2, LoginState::kSignIn}},
          /*rp_mode=*/blink::mojom::RpMode::kActive);

  // The account chooser UI is skipped.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
}

// Test the logged-out LoginStatus flow in a modal, resulting in account
// chooser UI if it's a returning account.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       LoginStatusLoggedOutModalForReturningAccount) {
  accounts_ = {
      CreateAccount(idp_data_, LoginState::kSignIn, LoginState::kSignIn)};
  new_accounts_ = accounts_;

  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowAccountsModalThroughPopupWindow(accounts_, new_accounts_);

  // The account chooser UI is NOT skipped if user signed in from LOADING state.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
}

// Test the logged-out LoginStatus flow in a modal, resulting in showing account
// chooser UI if it's a non-returning account.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       LoginStatusLoggedOutModalForNonReturningAccount) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowAccountsModalThroughPopupWindow(accounts_, new_accounts_);

  // The permission UI is NOT skipped.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Test the browser trusted login state controls whether to skip the account
// chooser UI when in conflict with login state.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       BrowserTrustedLoginStateTakesPrecedenceOverLoginState) {
  accounts_ = {
      CreateAccount(idp_data_, /*idp_claimed_login_state=*/LoginState::kSignIn,
                    /*browser_trusted_login_state=*/LoginState::kSignUp)};
  new_accounts_ = accounts_;

  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowAccountsModalThroughPopupWindow(accounts_, new_accounts_);

  // The account chooser UI is NOT skipped. Normally, this is permission UI but
  // because we do not want to show disclosure UI without disclosure text, we
  // show the account chooser UI instead.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
}

// Test user triggering the use another account flow twice in a modal, without
// closing the pop-up from the first use another account flow.
TEST_F(FedCmAccountSelectionViewDesktopTest, UseAnotherAccountTwiceModal) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  // Emulate the user clicking "use another account button".
  OpenLoginToIdpPopup(controller.get());

  // Modal remains visible.
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  // Emulate the user clicking "use another account button" again. This should
  // not crash.
  OpenLoginToIdpPopup(controller.get());
}

// Test user triggering the use another account flow twice in a modal, with
// closing the pop-up from the first use another account flow.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       UseAnotherAccountCloseThenReopenModal) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  // Emulate the user clicking "use another account button".
  OpenLoginToIdpPopup(controller.get());

  // Modal remains visible.
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  // Emulate user closing the pop-up window.
  controller->GetPopupWindowForTesting()->WebContentsDestroyed();

  // Modal remains visible.
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  // Emulate the user clicking "use another account button" again. This should
  // not crash.
  OpenLoginToIdpPopup(controller.get());
}

// Test user triggering the use another account flow then clicking on the cancel
// button in the modal without completing the use other account flow.
TEST_F(FedCmAccountSelectionViewDesktopTest, UseAnotherAccountThenCancel) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  // Emulate the user clicking "use another account button".
  OpenLoginToIdpPopup(controller.get());

  // Modal remains visible.
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  // Emulate the user clicking "cancel" button. This should close the widget.
  controller->OnCloseButtonClicked(CreateMouseEvent());
  RunPostedTasks();
  EXPECT_FALSE(controller->GetDialogWidget());
}

// Tests that the error dialog can be shown.
TEST_F(FedCmAccountSelectionViewDesktopTest, ErrorDialogShown) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowErrorDialog();
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
}

// Tests that RP context is properly set for the error dialog.
TEST_F(FedCmAccountSelectionViewDesktopTest, ErrorDialogWithRpContext) {
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowErrorDialog();
    EXPECT_EQ(controller->GetRpContext(), blink::mojom::RpContext::kSignIn);
  }
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowErrorDialog(blink::mojom::RpContext::kSignUp);
    EXPECT_EQ(controller->GetRpContext(), blink::mojom::RpContext::kSignUp);
  }
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowErrorDialog(blink::mojom::RpContext::kContinue);
    EXPECT_EQ(controller->GetRpContext(), blink::mojom::RpContext::kContinue);
  }
  {
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowErrorDialog(blink::mojom::RpContext::kUse);
    EXPECT_EQ(controller->GetRpContext(), blink::mojom::RpContext::kUse);
  }
}

// Tests the flow for when the "got it" button on the error dialog is clicked.
TEST_F(FedCmAccountSelectionViewDesktopTest, ErrorDialogGotItClicked) {
  // Trigger error dialog.
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowErrorDialog();
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  // Emulate user clicking on "got it" button in the error dialog.
  controller->OnGotIt(CreateMouseEvent());

  // Widget should be dismissed.
  StubAccountSelectionViewDelegate* delegate =
      static_cast<StubAccountSelectionViewDelegate*>(delegate_.get());
  EXPECT_EQ(delegate->GetDismissReason(), DismissReason::kGotItButton);
}

// Tests the flow for when the "more details" button on the error dialog is
// clicked.
TEST_F(FedCmAccountSelectionViewDesktopTest, ErrorDialogMoreDetailsClicked) {
  // Trigger error dialog.
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowErrorDialog();
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  // Emulate user clicking on "more details" button in the error dialog.
  controller->OnMoreDetails(CreateMouseEvent());
  CreateAndShowPopupWindow(*controller);

  // Widget should be dismissed.
  StubAccountSelectionViewDelegate* delegate =
      static_cast<StubAccountSelectionViewDelegate*>(delegate_.get());
  EXPECT_EQ(delegate->GetDismissReason(), DismissReason::kMoreDetailsButton);
}

TEST_F(FedCmAccountSelectionViewDesktopTest, MultiIdpWithOneIdpMismatch) {
  std::vector<IdentityProviderDataPtr> idp_list = {
      CreateIdentityProviderData(),
      CreateIdentityProviderData(/*has_login_status_mismatch*/ true)};
  std::vector<IdentityRequestAccountPtr> accounts = {
      CreateAccount(idp_list[0])};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp(idp_list, accounts, blink::mojom::RpMode::kPassive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

TEST_F(FedCmAccountSelectionViewDesktopTest,
       MultiIdpWithSingleReturningAccount) {
  std::vector<IdentityProviderDataPtr> idp_list = {
      CreateIdentityProviderData(), CreateIdentityProviderData(),
      CreateIdentityProviderData(/*has_login_status_mismatch=*/true)};
  std::vector<IdentityRequestAccountPtr> accounts = {
      CreateAccount(idp_list[0], LoginState::kSignIn, LoginState::kSignIn),
      CreateAccount(idp_list[1], LoginState::kSignUp, LoginState::kSignUp,
                    kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp(idp_list, accounts, blink::mojom::RpMode::kPassive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  // Simulate second account picked.
  EXPECT_TRUE(controller->OnAccountSelected(accounts[1], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));

  // Simulate 'back' clicked: now in multi account picker.
  controller->OnBackButtonClicked();
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  // Simulate account picked
  EXPECT_TRUE(controller->OnAccountSelected(accounts[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that closing the dialog when a single returning account is shown does
// not cause a crash.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       MultiIdpWithSingleReturningAccountClose) {
  std::vector<IdentityProviderDataPtr> idp_list = {
      CreateIdentityProviderData(), CreateIdentityProviderData(),
      CreateIdentityProviderData(/*has_login_status_mismatch=*/true)};
  std::vector<IdentityRequestAccountPtr> accounts = {
      CreateAccount(idp_list[0], LoginState::kSignIn, LoginState::kSignIn),
      CreateAccount(idp_list[1], LoginState::kSignUp, LoginState::kSignUp,
                    kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp(idp_list, accounts, blink::mojom::RpMode::kPassive);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);

  // Simulate the dialog being closed.
  controller->OnCloseButtonClicked(CreateMouseEvent());
  RunPostedTasks();
}

// Tests that if a pop-up window is opened in active mode, closing the
// pop-up window triggers the dismiss callback.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ActiveModePopupCloseTriggersDismissCallback) {
  // Show modal mismatch dialog.
  auto controller = CreateAndShowMismatchDialog(
      blink::mojom::RpContext::kSignIn, blink::mojom::RpMode::kActive);

  // Emulate user clicking on a button to sign in with an IDP via active mode.
  controller->ShowModalDialog(GURL(u"https://example.com"),
                              blink::mojom::RpMode::kActive, base::DoNothing());
  EXPECT_EQ(controller->GetPopupWindow()->show_popup_window_count_, 1);

  // Emulate user closing the pop-up window.
  controller->GetPopupWindowForTesting()->WebContentsDestroyed();

  // Widget should be dismissed.
  StubAccountSelectionViewDelegate* delegate =
      static_cast<StubAccountSelectionViewDelegate*>(delegate_.get());
  EXPECT_EQ(delegate->GetDismissReason(), DismissReason::kOther);

  // Reset the widget explicitly since no widget was shown. Otherwise, the test
  // will complain that a widget is still open.
  dialog_widget_.reset();
}

TEST_F(FedCmAccountSelectionViewDesktopTest, MultiIdpMismatchAndShow) {
  std::vector<IdentityProviderDataPtr> idp_list = {
      CreateIdentityProviderData(),
      CreateIdentityProviderData(/*has_login_status_mismatch=*/true)};
  std::vector<IdentityRequestAccountPtr> accounts = {
      CreateAccount(idp_list[0])};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp(idp_list, accounts, blink::mojom::RpMode::kPassive);

  // Emulate user clicking on "Continue" button in the mismatch dialog.
  OpenLoginToIdpPopup(controller.get());
  controller->CloseModalDialog();

  // The backend will pass the accounts reordered.
  std::vector<IdentityRequestAccountPtr> new_accounts = {CreateAccount(
      idp_list[1], LoginState::kSignUp, LoginState::kSignUp, kAccountId2)};
  std::vector<IdentityRequestAccountPtr> all_accounts = new_accounts;
  all_accounts.emplace_back(accounts[0]);

  Show(*controller, all_accounts, blink::mojom::RpMode::kActive, new_accounts);

  // Should show only the new account, with a back button for other account.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
  ASSERT_TRUE(controller->GetTestView()->show_back_button_);

  controller->OnBackButtonClicked();
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2, kAccountId1));
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);

  EXPECT_EQ(1u, controller->num_dialogs_);
}

// Tests that if a single account chooser is opened in active mode mode,
// selecting an account shows the request permission sheet. Then, confirming the
// account on the request permission sheet shows the verifying sheet.
TEST_F(FedCmAccountSelectionViewDesktopTest, SingleAccountFlowModal) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that if a multiple account chooser is opened in active mode mode,
// selecting an account shows the request permission sheet. Then, confirming the
// account on the request permission sheet shows the verifying sheet.
TEST_F(FedCmAccountSelectionViewDesktopTest, MultipleAccountFlowModal) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignUp}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that if a single account chooser is opened in active mode mode,
// selecting a returning account shows the verifying sheet.
TEST_F(FedCmAccountSelectionViewDesktopTest, SingleAccountFlowReturningModal) {
  accounts_ = {
      CreateAccount(idp_data_, LoginState::kSignIn, LoginState::kSignIn)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that if a multiple account chooser is opened in active mode mode,
// selecting a returning account shows the verifying sheet.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       MultipleAccountFlowReturningModal) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignIn}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that if a single account chooser is opened in active mode mode,
// clicking the back button in the request permission dialog returns the user to
// the single account chooser.
TEST_F(FedCmAccountSelectionViewDesktopTest, SingleAccountFlowBackModal) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  controller->OnBackButtonClicked();
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that if a multiple account chooser is opened in active mode mode,
// clicking the back button in the request permission dialog returns the user to
// the multiple account chooser.
TEST_F(FedCmAccountSelectionViewDesktopTest, MultipleAccountFlowBackModal) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignUp}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  controller->OnBackButtonClicked();
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[1], CreateMouseEvent()));
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[1], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
}

// Tests that if multiple IDPs are opened in active mode, selecting an account
// transitions to permission request and then to verifying.
TEST_F(FedCmAccountSelectionViewDesktopTest, MultipleIdpFlowModal) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId1),
               CreateAccount(idp_data2, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that if multiple IDPs are opened in active mode, clicking the back
// button in the request permission dialog returns to the multi IDP account
// picker.
TEST_F(FedCmAccountSelectionViewDesktopTest, MultipleIdpFlowBackModal) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId1),
               CreateAccount(idp_data2, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kActive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  controller->OnBackButtonClicked();
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));
}

// Tests that clicking the "Use a different account" button on the multi IDP
// account chooser shows the IDP picker with every IDP.
TEST_F(FedCmAccountSelectionViewDesktopTest, ShowIdpPickerModal) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  idp_data_->idp_metadata.config_url = GURL(kConfigUrl);
  idp_data2->idp_metadata.config_url = GURL(kConfigUrl2);
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId1),
               CreateAccount(idp_data2, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kActive);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);

  controller->OnShowIdpPickerClicked(CreateMouseEvent());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kIdpPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_TRUE(controller->GetTestView()->show_back_button_);
  EXPECT_THAT(controller->GetTestView()->idp_config_urls_,
              testing::ElementsAre(GURL(kConfigUrl), GURL(kConfigUrl2)));
}

// Tests that clicking the back button on the IDP picker returns to the multi
// IDP account chooser.
TEST_F(FedCmAccountSelectionViewDesktopTest, IdpPickerBackButtonModal) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId1),
               CreateAccount(idp_data2, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kActive);
  controller->OnShowIdpPickerClicked(CreateMouseEvent());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kIdpPicker,
            controller->GetTestView()->sheet_type_);

  controller->OnBackButtonClicked();
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));
}

// Tests that the "Use a different account" button on the multi IDP account
// chooser honours the input event activation protector.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ShowIdpPickerRespectsInputProtector) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId1),
               CreateAccount(idp_data2, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kActive);

  auto input_protector =
      std::make_unique<views::MockInputEventActivationProtector>();
  EXPECT_CALL(*input_protector, IsPossiblyUnintendedInteraction)
      .WillOnce(testing::Return(true))
      .WillRepeatedly(testing::Return(false));
  controller->SetInputEventActivationProtectorForTesting(
      std::move(input_protector));

  // The first click is ignored.
  controller->OnShowIdpPickerClicked(CreateMouseEvent());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);

  controller->OnShowIdpPickerClicked(CreateMouseEvent());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kIdpPicker,
            controller->GetTestView()->sheet_type_);
}

// Tests that with multiple IDPs and no accounts, the IDP picker is shown
// directly, without a back button.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpPickerShownWhenNoAccountsModal) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  idp_data_->idp_metadata.config_url = GURL(kConfigUrl);
  idp_data2->idp_metadata.config_url = GURL(kConfigUrl2);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, /*accounts=*/{},
                            blink::mojom::RpMode::kActive);

  EXPECT_EQ(TestAccountSelectionView::SheetType::kIdpPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_THAT(controller->GetTestView()->idp_config_urls_,
              testing::ElementsAre(GURL(kConfigUrl), GURL(kConfigUrl2)));
}

// Tests that with multiple IDPs and only filtered out accounts, the IDP picker
// is shown directly, since none of the accounts can be chosen.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpPickerShownWhenAllAccountsFilteredOutModal) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  IdentityRequestAccountPtr account = CreateAccount(
      idp_data_, LoginState::kSignUp, LoginState::kSignUp, kAccountId1);
  account->is_filtered_out = true;
  accounts_ = {account};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kActive);

  EXPECT_EQ(TestAccountSelectionView::SheetType::kIdpPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
}

// Tests that with multiple IDPs, filtered out accounts are shown in the account
// chooser alongside the accounts that can be chosen.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       FilteredOutAccountsShownInAccountChooserModal) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  IdentityRequestAccountPtr filtered_account = CreateAccount(
      idp_data_, LoginState::kSignUp, LoginState::kSignUp, kAccountId1);
  filtered_account->is_filtered_out = true;
  accounts_ = {CreateAccount(idp_data2, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId2),
               filtered_account};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kActive);

  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2, kAccountId1));
}

// Tests that closing the IDP login pop-up opened from the IDP picker does not
// cancel the flow.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpPickerPopupClosedDoesNotCancelFlow) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId1),
               CreateAccount(idp_data2, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kActive);
  controller->OnShowIdpPickerClicked(CreateMouseEvent());

  // Emulate the user clicking an IDP row.
  OpenLoginToIdpPopup(controller.get());
  EXPECT_FALSE(controller->GetPopupWindow()->user_close_cancels_flow_);

  // Emulate the user closing the pop-up window.
  controller->GetPopupWindowForTesting()->WebContentsDestroyed();
  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kIdpPicker,
            controller->GetTestView()->sheet_type_);
}

// Tests that logging in to a returning account from the IDP picker, opened from
// the account chooser, shows the verifying sheet over the account chooser
// rather than over the IDP picker.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpPickerReturningAccountLoginVerifiesOverAccountChooser) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId1)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kActive);
  controller->OnShowIdpPickerClicked(CreateMouseEvent());
  OpenLoginToIdpPopup(controller.get());

  // Emulate the user logging in to a returning account and the IDP closing the
  // pop-up window.
  IdentityRequestAccountPtr returning_account = CreateAccount(
      idp_data2, LoginState::kSignIn, LoginState::kSignIn, kAccountId2);
  controller->CloseModalDialog();
  controller->Show(GetRpData(), {idp_data_, idp_data2},
                   {accounts_[0], returning_account},
                   blink::mojom::RpMode::kActive, {returning_account});

  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_before_verifying_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
  EXPECT_EQ(delegate_->GetSelectedAccountId(), kAccountId2);
}

// Tests that logging in to a returning account from the IDP picker, shown
// directly because there were no accounts, shows the verifying sheet over the
// account chooser rather than over the IDP picker.
TEST_F(
    FedCmAccountSelectionViewDesktopTest,
    IdpPickerWithoutAccountsReturningAccountLoginVerifiesOverAccountChooser) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data2->idp_for_display = "idp2.com";
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, /*accounts=*/{},
                            blink::mojom::RpMode::kActive);
  ASSERT_EQ(TestAccountSelectionView::SheetType::kIdpPicker,
            controller->GetTestView()->sheet_type_);
  OpenLoginToIdpPopup(controller.get());

  // Emulate the user logging in to a returning account and the IDP closing the
  // pop-up window.
  IdentityRequestAccountPtr returning_account = CreateAccount(
      idp_data2, LoginState::kSignIn, LoginState::kSignIn, kAccountId2);
  controller->CloseModalDialog();
  controller->Show(GetRpData(), {idp_data_, idp_data2}, {returning_account},
                   blink::mojom::RpMode::kActive, {returning_account});

  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_before_verifying_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
  EXPECT_EQ(delegate_->GetSelectedAccountId(), kAccountId2);
}

// Tests that auto re-authn works in active mode.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       AutoReauthnSingleAccountFlowModal) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowLoadingDialog();

  controller->ShowVerifyingDialog(GetRpData(), {idp_data_}, accounts_[0],
                                  Account::SignInMode::kAuto,
                                  blink::mojom::RpMode::kActive);
  // Did not recreate the dialog.
  EXPECT_EQ(1u, controller->num_dialogs_);

  // Verifying UI is not shown.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kLoading,
            controller->GetTestView()->sheet_type_);
  EXPECT_TRUE(controller->GetTestView()->account_ids_.empty());
}

// Tests that the user can dismiss the loading modal.
TEST_F(FedCmAccountSelectionViewDesktopTest, DismissLoadingModal) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowLoadingDialog();
  controller->OnCloseButtonClicked(CreateMouseEvent());
  RunPostedTasks();
}

// Tests that clicking the close button closes the dialog in a separate task,
// so that the dialog is not destroyed while a dialog view may still be running.
TEST_F(FedCmAccountSelectionViewDesktopTest, CloseButtonClosesDialogAsync) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
  ASSERT_TRUE(controller->GetDialogWidget());

  controller->OnCloseButtonClicked(CreateMouseEvent());
  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(delegate_->GetDismissReason());

  RunPostedTasks();
  EXPECT_FALSE(controller->GetDialogWidget());
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kCloseButton);
}

// Tests that clicking the close button while a dialog view is still running
// does not destroy the dialog or `this` until that view returns.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       CloseButtonClickedWhileDialogViewRunning) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowLoadingDialog();
  TestFedCmAccountSelectionView* controller_ptr = controller.get();

  // Destroy the controller on dismissal, as RequestService does.
  delegate_->SetOnDismissClosure(
      base::BindLambdaForTesting([&controller]() { controller.reset(); }));

  // Showing the accounts updates the title of the existing dialog view, which
  // clicks the close button while it is running.
  controller->GetTestView()->on_update_title_and_subtitle_ =
      base::BindLambdaForTesting([this, controller_ptr]() {
        controller_ptr->OnCloseButtonClicked(CreateMouseEvent());
      });
  Show(*controller, accounts_, blink::mojom::RpMode::kActive);
  ASSERT_TRUE(controller);
  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(delegate_->GetDismissReason());

  RunPostedTasks();
  EXPECT_FALSE(controller);
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kCloseButton);
}

// Tests that clicking the close button does nothing more if the dialog is
// closed in another way before the posted close runs.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       CloseButtonClickedThenDialogClosedOtherwise) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  controller->OnCloseButtonClicked(CreateMouseEvent());
  controller->GetDialogWidget()->CloseWithReason(
      views::Widget::ClosedReason::kEscKeyPressed);
  EXPECT_FALSE(controller->GetDialogWidget());
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kOther);

  RunPostedTasks();
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kOther);
}

// Tests that the posted close does nothing if the view is destroyed before it
// runs.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       CloseButtonClickedThenViewDestroyed) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  controller->OnCloseButtonClicked(CreateMouseEvent());
  controller.reset();
  RunPostedTasks();
  EXPECT_FALSE(delegate_->GetDismissReason());
}

// Tests that the loading modal is not hidden when a pop-up window is displayed.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ActiveModeLoadingModalNotHiddenDuringLoginToIdP) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowLoadingDialog();
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  // Emulate user clicking on a button to sign in with an IDP via active mode.
  controller->ShowModalDialog(GURL(u"https://example.com"),
                              blink::mojom::RpMode::kActive, base::DoNothing());
  EXPECT_EQ(controller->GetPopupWindow()->show_popup_window_count_, 1);

  EXPECT_TRUE(controller->IsDialogWidgetVisible());
}

// Tests that opening an IDP sign-in pop-up during the loading modal, then
// closing the pop-up, does not crash. (This simulates the user triggering a
// active mode, then an IDP sign-in pop-up shows up because the user is logged
// out)
TEST_F(FedCmAccountSelectionViewDesktopTest,
       CloseIdpSigninPopupDuringLoadingState) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowLoadingDialog();
  delegate_->SetOnDismissClosure(
      base::BindOnce(&std::unique_ptr<TestFedCmAccountSelectionView>::reset,
                     base::Unretained(&controller), nullptr));

  CreateAndShowPopupWindow(*controller);
  // This should not crash.
  controller->CloseModalDialog();
}

// Tests that closing the pop-up window does not use the view if that destroys
// it, e.g. if closing the pop-up activates another tab. Regression test for
// crbug.com/574762567.
TEST_F(FedCmAccountSelectionViewDesktopTest, ClosePopupWindowDestroysView) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  CreateAndShowPopupWindow(*controller);
  EXPECT_CALL(*controller->GetPopupWindow(), ClosePopupWindow)
      .WillOnce([&controller]() { controller.reset(); });

  // This should not crash.
  controller->CloseModalDialog();
}

// Tests that showing a pop-up window while one is open does not use the view if
// resizing and focusing the open pop-up window destroys it.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ResizeAndFocusPopupWindowDestroysView) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  CreateAndShowPopupWindow(*controller);
  EXPECT_CALL(*controller->GetPopupWindow(), ResizeAndFocusPopupWindow)
      .WillOnce([&controller]() { controller.reset(); });

  // This should not crash.
  EXPECT_FALSE(controller->ShowModalDialog(GURL(u"https://example.com"),
                                           blink::mojom::RpMode::kActive,
                                           base::DoNothing()));
  EXPECT_FALSE(controller);
}

// Tests that showing a pop-up window while one is open returns early if
// resizing and focusing the open pop-up window closes it without closing the
// view, e.g. for the "use other account" pop-up. This is defensive: resizing
// and focusing are not known to close the pop-up today.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ResizeAndFocusPopupWindowClosesPopupWindow) {
  for (blink::mojom::RpMode rp_mode :
       {blink::mojom::RpMode::kActive, blink::mojom::RpMode::kPassive}) {
    SCOPED_TRACE(rp_mode == blink::mojom::RpMode::kActive ? "Active"
                                                          : "Passive");
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_);
    CreateAndShowPopupWindow(*controller);
    ASSERT_FALSE(controller->GetPopupWindow()->UserCloseCancelsFlow());
    EXPECT_CALL(*controller->GetPopupWindow(), ResizeAndFocusPopupWindow)
        .WillOnce([&controller]() {
          // Emulate the pop-up window being closed, which notifies the
          // observer.
          controller->OnPopupWindowDestroyed();
        });

    // This should not crash.
    EXPECT_FALSE(controller->ShowModalDialog(GURL(u"https://example.com"),
                                             rp_mode, base::DoNothing()));
    ASSERT_TRUE(controller);
    EXPECT_FALSE(controller->GetPopupWindowForTesting());
  }
}

// Tests that `Show()` does not use the view, and does not report the dialog as
// shown, if notifying the delegate that the accounts were displayed destroys
// the view.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       AccountsDisplayedDestroysViewDuringShow) {
  auto controller = std::make_unique<TestFedCmAccountSelectionView>(
      delegate_.get(), tab_interface_.get(), this);
  delegate_->SetOnAccountsDisplayedClosure(
      base::BindOnce(&std::unique_ptr<TestFedCmAccountSelectionView>::reset,
                     base::Unretained(&controller), nullptr));

  // This should not crash.
  EXPECT_FALSE(controller->Show(GetRpData(), {idp_data_}, accounts_,
                                blink::mojom::RpMode::kPassive,
                                /*new_accounts=*/{}));
  EXPECT_FALSE(controller);
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);
}

// Tests that `CloseModalDialog()` does not use the view if showing the dialog
// again after the pop-up is closed notifies the delegate that the accounts
// were displayed, and that destroys the view.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       AccountsDisplayedDestroysViewDuringCloseModalDialog) {
  auto controller = std::make_unique<TestFedCmAccountSelectionView>(
      delegate_.get(), tab_interface_.get(), this);
  // The bubble does not fit, so it is not shown yet.
  controller->can_fit_in_web_contents_ = false;
  controller->ShowVerifyingDialog(GetRpData(), idp_data_, accounts_[0],
                                  Account::SignInMode::kAuto,
                                  blink::mojom::RpMode::kPassive);
  ASSERT_FALSE(controller->IsDialogWidgetVisible());
  controller->can_fit_in_web_contents_ = true;

  // The bubble stays hidden while the pop-up is open.
  CreateAndShowPopupWindow(*controller);
  ASSERT_FALSE(controller->IsDialogWidgetVisible());
  ASSERT_EQ(delegate_->GetAccountsDisplayedCount(), 0);

  EXPECT_CALL(*controller->GetPopupWindow(), ClosePopupWindow);
  delegate_->SetOnAccountsDisplayedClosure(
      base::BindOnce(&std::unique_ptr<TestFedCmAccountSelectionView>::reset,
                     base::Unretained(&controller), nullptr));

  // Closing the pop-up shows the bubble. This should not crash.
  controller->CloseModalDialog();
  EXPECT_FALSE(controller);
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);
}

// Tests that opening a popup after a verifying sheet, then closing the popup,
// notifies the observer.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       UserClosingPopupAfterVerifyingSheetShouldNotify) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);

  CreateAndShowPopupWindow(*controller);
  controller->GetPopupWindowForTesting()->WebContentsDestroyed();
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kOther);
}

// Tests that opening a popup after a verifying sheet, then closing the popup
// programmatically, does not notify the observer.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       CodeClosingPopupAfterVerifyingSheetShouldNotNotify) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);

  CreateAndShowPopupWindow(*controller);
  controller->CloseModalDialog();
  EXPECT_FALSE(delegate_->GetDismissReason().has_value());
}

// Tests that if the dialog skips requesting permission, the verifying sheet is
// shown.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       SkipRequestPermissionShowsVerifying) {
  idp_data_->disclosure_fields = {};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kPassive);

  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that if IDP supports add account, the correct sheet type is shown
// depending on the number of accounts and the rp mode.
TEST_F(FedCmAccountSelectionViewDesktopTest, SupportAddAccount) {
  idp_data_->idp_metadata.supports_add_account = true;
  std::vector<IdentityRequestAccountPtr> multiple_accounts = CreateAccounts(
      {{kAccountId1, LoginState::kSignIn}, {kAccountId2, LoginState::kSignIn}},
      idp_data_);
  {
    // Single account passive mode.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kPassive);
    // We do not support add account on passive mode, so should show single
    // account dialog.
    EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
              controller->GetTestView()->sheet_type_);
  }
  {
    // Multiple account passive mode.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(multiple_accounts, blink::mojom::RpMode::kPassive);
    EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
              controller->GetTestView()->sheet_type_);
  }
  {
    // Single account active mode.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
    EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
              controller->GetTestView()->sheet_type_);
  }
  {
    // Multiple account active mode.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(multiple_accounts, blink::mojom::RpMode::kActive);
    EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
              controller->GetTestView()->sheet_type_);
  }
}

// Tests that the correct account chooser result metrics are recorded.
TEST_F(FedCmAccountSelectionViewDesktopTest, AccountChooserResultMetric) {
  auto CheckForSampleAndReset([&](webid::AccountChooserResult result) {
    histogram_tester_->ExpectUniqueSample(
        "Blink.FedCm.Button.AccountChooserResult", static_cast<int>(result), 1);
    histogram_tester_ = std::make_unique<base::HistogramTester>();
  });

  // The AccountChooserResult metric is recorded in OnDismiss, therefore, we
  // check for the histogram after the TestFedCmAccountSelectionView goes out
  // of scope.
  {
    // User clicks on account row.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
    EXPECT_TRUE(
        controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  }
  CheckForSampleAndReset(webid::AccountChooserResult::kAccountRow);

  {
    // User clicks on cancel button.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
    controller->OnCloseButtonClicked(CreateMouseEvent());
    RunPostedTasks();
  }
  CheckForSampleAndReset(webid::AccountChooserResult::kCancelButton);

  {
    // User clicks on use other account button.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
    controller->OnLoginToIdP(GURL(kConfigUrl), GURL(kLoginUrl),
                             CreateMouseEvent());
  }
  CheckForSampleAndReset(webid::AccountChooserResult::kUseOtherAccountButton);

  {
    // User closes the tab or window.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
  }
  CheckForSampleAndReset(webid::AccountChooserResult::kTabClosed);

  {
    // Returning user signing in via IDP sign-in pop-up when signed-out should
    // record a sample.
    std::vector<IdentityRequestAccountPtr> accounts = {
        CreateAccount(idp_data_, LoginState::kSignIn, LoginState::kSignIn)};
    std::vector<IdentityRequestAccountPtr> new_accounts = accounts;
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowAccountsModalThroughPopupWindow(accounts, new_accounts);
    // User is shown the account chooser.
    EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
              controller->GetTestView()->sheet_type_);
    EXPECT_TRUE(
        controller->OnAccountSelected(new_accounts[0], CreateMouseEvent()));
  }
  CheckForSampleAndReset(webid::AccountChooserResult::kAccountRow);

  {
    // Non-returning user signing in via IDP sign-in pop-up should not record a
    // sample.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowAccountsModalThroughPopupWindow(accounts_, new_accounts_);

    // User is shown the request permission dialog, skipping the account
    // chooser.
    EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
              controller->GetTestView()->sheet_type_);
  }
  histogram_tester_->ExpectTotalCount("Blink.FedCm.Button.AccountChooserResult",
                                      0);
  {
    // passive mode should not record a sample.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kPassive);
  }
  histogram_tester_->ExpectTotalCount("Blink.FedCm.Button.AccountChooserResult",
                                      0);
}

// Tests that clicking an IDP row on the IDP picker while a login pop-up is
// already open is ignored: it neither starts another login nor brings the open
// pop-up back, since that pop-up may show a different IDP's login page. Other
// ways of logging in to an IDP are not affected.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       IdpPickerRowClickWhilePopupIsOpenIsIgnored) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
  OpenLoginToIdpPopup(controller.get());
  EXPECT_EQ(delegate_->GetLoginToIdpCount(), 1);

  EXPECT_CALL(*controller->GetPopupWindow(), ResizeAndFocusPopupWindow())
      .Times(0);
  controller->OnIdpPickerRowClicked(GURL(kConfigUrl), GURL(kLoginUrl),
                                    CreateMouseEvent());
  EXPECT_EQ(delegate_->GetLoginToIdpCount(), 1);

  // OnLoginToIdP(), used by the existing login flows, still notifies the
  // delegate.
  controller->OnLoginToIdP(GURL(kConfigUrl), GURL(kLoginUrl),
                           CreateMouseEvent());
  EXPECT_EQ(delegate_->GetLoginToIdpCount(), 2);
}

// Tests that clicking an IDP row on the IDP picker logs in to that IDP when no
// pop-up is open.
TEST_F(FedCmAccountSelectionViewDesktopTest, IdpPickerRowClickLogsInToIdp) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
  controller->OnIdpPickerRowClicked(GURL(kConfigUrl), GURL(kLoginUrl),
                                    CreateMouseEvent());
  EXPECT_EQ(delegate_->GetLoginToIdpCount(), 1);
}

// Tests that for active modes, going from an accounts dialog to an error dialog
// does not reset the account selection view since the error UI has a modal.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       AccountsToErrorActiveModeDoesNotResetView) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  controller->ShowErrorDialog(
      GetRpData(), kIdpEtldPlusOne, blink::mojom::RpContext::kSignIn,
      blink::mojom::RpMode::kActive, content::IdentityProviderMetadata(),
      /*error=*/std::nullopt);

  // Did not recreate the dialog.
  EXPECT_EQ(1u, controller->num_dialogs_);
}

// Tests that for active modes, going from a loading dialog to an accounts
// dialog does not reset the account selection view. This is important because
// the accounts dialog reuses the header from the loading dialog.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       LoadingToAccountsActiveModeReusesView) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowLoadingDialog();

  Show(*controller, accounts_, blink::mojom::RpMode::kActive);
  // Did not recreate the dialog.
  EXPECT_EQ(1u, controller->num_dialogs_);
}

// Tests that resizing web contents would update the dialog visibility depending
// on whether the dialog can fit within the web contents.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ResizeWebContentsChangesDialogVisibility) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  // Emulate that the web contents is too small to fit the dialog, hiding the
  // dialog.
  controller->can_fit_in_web_contents_ = false;
  controller->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate that the web contents is big enough to fit the dialog, showing the
  // dialog.
  controller->can_fit_in_web_contents_ = true;
  controller->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
}

// Tests that resizing web contents in different web contents visibility
// scenarios would update the dialog visibility correctly depending on whether
// the dialog can fit within the web contents or whether the web contents where
// the dialog is contained is visible.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ResizeWebContentsWithWindowVisibilityChanges) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // Emulate user changing tabs, hiding the dialog.
  TabWillEnterBackground(controller.get());
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate user resizing the window, making the web contents too small to fit
  // the dialog. The dialog should remain hidden.
  controller->can_fit_in_web_contents_ = false;
  controller->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate user changing back to the tab containing the dialog. The dialog
  // should remain hidden because the web contents is still too small to fit the
  // dialog.
  TabForegrounded(controller.get());
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate user resizing the window, making the web contents is big enough to
  // fit the dialog. The dialog should now be visible.
  controller->can_fit_in_web_contents_ = true;
  controller->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  // Emulate user resizing the window, making the web contents too small to fit
  // the dialog. The dialog should be hidden.
  controller->can_fit_in_web_contents_ = false;
  controller->PrimaryMainFrameWasResized(/*width_changed=*/false);
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate user changing tabs, the dialog should remain hidden.
  TabWillEnterBackground(controller.get());
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate user resizing the window, making the web contents big enough to fit
  // the dialog. The dialog should remain hidden because the user is on a
  // different tab.
  controller->can_fit_in_web_contents_ = true;
  controller->PrimaryMainFrameWasResized(/*width_changed=*/false);
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate user changing back to the tab containing the dialog. The dialog
  // should now be visible.
  TabForegrounded(controller.get());
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
}

// Tests that transitioning tab visibility updates the dialog position and
// restores dialog visibility on `FedCmAccountSelectionView`.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       VisibilityChangesUpdatesDialogPosition) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  controller->dialog_position_updated_ = false;

  // Emulate user changing tabs, hiding the dialog.
  TabWillEnterBackground(controller.get());
  EXPECT_FALSE(controller->dialog_position_updated_);
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate user changing back to the tab containing the dialog, updating the
  // dialog position.
  TabForegrounded(controller.get());
  EXPECT_TRUE(controller->dialog_position_updated_);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
}

// Test that the fields API (request_permission={}) correctly hides the
// disclosure UI after logging in through the popup when logged out.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       RequestPermissionFalseAndNewIdpDataDisclosureText) {
  idp_data_->disclosure_fields = {};
  for (auto& account : accounts_) {
    account->fields = {};
  }
  for (auto& account : new_accounts_) {
    account->fields = {};
  }
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowAccountsModalThroughPopupWindow(accounts_, new_accounts_);

  // The account chooser UI is NOT skipped if user signed in from LOADING state.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  // This should use the multi account picker, which does not show the
  // disclosure text.
  EXPECT_EQ(FedCmAccountSelectionView::State::MULTI_ACCOUNT_PICKER,
            controller->state_);
}

// Tests that a loading state pop-up opened during a active mode sets a custom Y
// position. This is so that the pop-up covers the loading modal dialog to
// direct user attention towards the pop-up.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ActiveModeLoadingStatePopupSetsCustomYPosition) {
  auto controller = CreateAndShowLoadingDialog();

  // Open loading state pop-up and expect it to call `SetCustomYPosition`.
  controller->ShowModalDialog(GURL(u"https://example.com"),
                              blink::mojom::RpMode::kActive, base::DoNothing());
  EXPECT_EQ(controller->GetPopupWindow()->show_popup_window_count_, 1);
  EXPECT_EQ(controller->GetPopupWindow()->set_custom_y_position_count_, 1);

  // Reset the widget explicitly since no widget was shown. Otherwise, the test
  // will complain that a widget is still open.
  dialog_widget_.reset();
}

// Tests that a use other account pop-up opened during a active mode does not
// set a custom Y position.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ActiveModeUseOtherAccountPopupDoesNotSetCustomYPosition) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // Open use other account pop-up and expect it to not call
  // `SetCustomYPosition`.
  controller->ShowModalDialog(GURL(u"https://example.com"),
                              blink::mojom::RpMode::kActive, base::DoNothing());
  EXPECT_EQ(controller->GetPopupWindow()->show_popup_window_count_, 1);
  EXPECT_EQ(controller->GetPopupWindow()->set_custom_y_position_count_, 0);

  // Reset the widget explicitly since no widget was shown. Otherwise, the test
  // will complain that a widget is still open.
  dialog_widget_.reset();
}

// Tests that a loading state pop-up opened during a active mode should call
// `SetActiveModeSheetType`.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ActiveModeLoadingStatePopupSetsActiveModeSheetType) {
  auto controller = CreateAndShowLoadingDialog();

  // Open loading state pop-up and expect it to call `SetActiveModeSheetType`.
  controller->ShowModalDialog(GURL(u"https://example.com"),
                              blink::mojom::RpMode::kActive, base::DoNothing());
  EXPECT_EQ(controller->GetPopupWindow()->show_popup_window_count_, 1);
  EXPECT_EQ(controller->GetPopupWindow()->set_active_mode_sheet_type_count_, 1);

  // Reset the widget explicitly since no widget was shown. Otherwise, the test
  // will complain that a widget is still open.
  dialog_widget_.reset();
}

// Tests that a use other account pop-up opened during a active mode should call
// `SetActiveModeSheetType`.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ActiveModeUseOtherAccountPopupSetsActiveModeSheetType) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // Open use other account pop-up and expect it to call
  // `SetActiveModeSheetType`.
  controller->ShowModalDialog(GURL(u"https://example.com"),
                              blink::mojom::RpMode::kActive, base::DoNothing());
  EXPECT_EQ(controller->GetPopupWindow()->show_popup_window_count_, 1);
  EXPECT_EQ(controller->GetPopupWindow()->set_active_mode_sheet_type_count_, 1);

  // Reset the widget explicitly since no widget was shown. Otherwise, the test
  // will complain that a widget is still open.
  dialog_widget_.reset();
}

// Tests that resizing the window updates the modal dialog position.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       ResizingWindowUpdatesModalDialogPosition) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  controller->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_TRUE(controller->dialog_position_updated_);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
}

// Tests that closing the use other account button does not close a FedCM
// passive mode dialog.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       PassiveModeCloseUseOtherAccountDoesNotCloseDialog) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  // This is choose another account since there are accounts being shown.
  OpenLoginToIdpPopup(controller.get());
  // The dialog widget is hidden but not destroyed.
  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Emulate user closing the pop-up window.
  controller->GetPopupWindowForTesting()->WebContentsDestroyed();

  // Dialog should reappear once the popup window is destroyed.
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
}

TEST_F(FedCmAccountSelectionViewDesktopTest, ClickProtectionNoModalSpinner) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  // Use a mock input protector to more easily test. The protector rejects the
  // first input and accepts any subsequent input.
  auto input_protector =
      std::make_unique<views::MockInputEventActivationProtector>();
  EXPECT_CALL(*input_protector, IsPossiblyUnintendedInteraction)
      .WillOnce(testing::Return(true))
      .WillRepeatedly(testing::Return(false));
  controller->SetInputEventActivationProtectorForTesting(
      std::move(input_protector));

  EXPECT_FALSE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  // Nothing should change after first account selected.
  EXPECT_FALSE(controller->GetTestView()->show_back_button_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  // Should show verifying sheet after first account selected.
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that the correct loading dialog result metrics are recorded.
TEST_F(FedCmAccountSelectionViewDesktopTest, LoadingDialogResultMetric) {
  auto CheckForSampleAndReset([&](webid::LoadingDialogResult result) {
    histogram_tester_->ExpectUniqueSample(
        "Blink.FedCm.Button.LoadingDialogResult", static_cast<int>(result), 1);
    histogram_tester_ = std::make_unique<base::HistogramTester>();
  });

  // The LoadingDialogResult metric is recorded in OnDismiss, therefore, we
  // check for the histogram after the TestFedCmAccountSelectionView goes out
  // of scope.
  {
    // User proceeds with existing accounts.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowLoadingDialog();
    Show(*controller, accounts_, blink::mojom::RpMode::kActive);
  }
  CheckForSampleAndReset(webid::LoadingDialogResult::kProceed);

  {
    // User proceeds with auto re-authn.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowLoadingDialog();
    accounts_ = {
        CreateAccount(idp_data_, LoginState::kSignIn, LoginState::kSignIn)};
    Show(*controller, accounts_, blink::mojom::RpMode::kActive);
  }
  CheckForSampleAndReset(webid::LoadingDialogResult::kProceed);

  {
    // User proceeds by completing login to IDP flow.
    CreateAndShowAccountsModalThroughPopupWindow(accounts_, new_accounts_);
  }
  CheckForSampleAndReset(webid::LoadingDialogResult::kProceedThroughPopup);

  {
    // User clicks on cancel button.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShowLoadingDialog();
    controller->OnCloseButtonClicked(CreateMouseEvent());
    RunPostedTasks();
  }
  CheckForSampleAndReset(webid::LoadingDialogResult::kCancel);

  {
    // Tab or window is destroyed.
    CreateAndShowLoadingDialog();
  }
  CheckForSampleAndReset(webid::LoadingDialogResult::kDestroy);
}

// Tests that the correct disclosure dialog result metrics are recorded.
TEST_F(FedCmAccountSelectionViewDesktopTest, DisclosureDialogResultMetric) {
  auto CheckForSampleAndReset([&](webid::DisclosureDialogResult result) {
    histogram_tester_->ExpectUniqueSample(
        "Blink.FedCm.Button.DisclosureDialogResult", static_cast<int>(result),
        1);
    histogram_tester_ = std::make_unique<base::HistogramTester>();
  });

  {
    // User proceeds with an account.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
    EXPECT_TRUE(
        controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
    EXPECT_TRUE(
        controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  }
  CheckForSampleAndReset(webid::DisclosureDialogResult::kContinue);

  {
    // User clicks on cancel button.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
    EXPECT_TRUE(
        controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
    controller->OnCloseButtonClicked(CreateMouseEvent());
    RunPostedTasks();
  }
  CheckForSampleAndReset(webid::DisclosureDialogResult::kCancel);

  {
    // User clicks on back button.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
    EXPECT_TRUE(
        controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
    controller->OnBackButtonClicked();
  }
  CheckForSampleAndReset(webid::DisclosureDialogResult::kBack);

  {
    // Tab or window is destroyed.
    std::unique_ptr<TestFedCmAccountSelectionView> controller =
        CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
    EXPECT_TRUE(
        controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  }
  CheckForSampleAndReset(webid::DisclosureDialogResult::kDestroy);
}

TEST_F(FedCmAccountSelectionViewDesktopTest, CanShowUi) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  controller->SetCanShowUi(false);
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Resizing should not show it.
  controller->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  controller->SetCanShowUi(true);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
}

class FedCmAccountSelectionViewDesktopClickProtectionTest
    : public FedCmAccountSelectionViewDesktopTest,
      public testing::WithParamInterface<blink::mojom::RpMode> {};

INSTANTIATE_TEST_SUITE_P(All,
                         FedCmAccountSelectionViewDesktopClickProtectionTest,
                         testing::Values(blink::mojom::RpMode::kPassive,
                                         blink::mojom::RpMode::kActive));

// Tests that switching to another tab and back re-arms the input event
// activation protector for both bubble (passive mode) and modal (active mode)
// dialogs, so that immediate clicks on the re-shown dialog are rejected while
// delayed clicks after the cooldown period are accepted.
TEST_P(FedCmAccountSelectionViewDesktopClickProtectionTest,
       ClickProtectionAfterTabSwitch) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, GetParam());

  // Use a real InputEventActivationProtector.
  controller->SetInputEventActivationProtectorForTesting(
      std::make_unique<views::InputEventActivationProtector>());

  // Advance time past the initial 500ms protection window.
  task_environment()->FastForwardBy(base::Milliseconds(600));

  // Simulate tab entering background and returning to foreground.
  TabWillEnterBackground(controller.get());
  TabForegrounded(controller.get());

  ui::MouseEvent immediate_event(ui::EventType::kMousePressed, gfx::Point(),
                                 gfx::Point(), base::TimeTicks::Now(),
                                 ui::EF_LEFT_MOUSE_BUTTON, 0);

  // Immediate click after re-show should be rejected by the protector.
  EXPECT_FALSE(controller->OnAccountSelected(accounts_[0], immediate_event));

  // Advance past the 500ms protection window.
  task_environment()->FastForwardBy(base::Milliseconds(600));

  ui::MouseEvent delayed_event(ui::EventType::kMousePressed, gfx::Point(),
                               gfx::Point(), base::TimeTicks::Now(),
                               ui::EF_LEFT_MOUSE_BUTTON, 0);

  // Click after delay should be accepted.
  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], delayed_event));
}

// Tests that a picture-in-picture window that stops occluding the dialog
// re-arms the input event activation protector for both bubble (passive mode)
// and modal (active mode) dialogs, so that immediate clicks on the uncovered
// dialog are rejected while delayed clicks after the cooldown period are
// accepted.
TEST_P(FedCmAccountSelectionViewDesktopClickProtectionTest,
       ClickProtectionAfterPictureInPictureUnocclusion) {
  auto controller = std::make_unique<TestFedCmAccountSelectionView>(
      delegate_.get(), tab_interface_.get(), this);
  // Use a real `InputEventActivationProtector`. Set it before showing the
  // dialog, so that showing the dialog starts the protection as in
  // production.
  controller->SetInputEventActivationProtectorForTesting(
      std::make_unique<views::InputEventActivationProtector>());
  Show(*controller, accounts_, GetParam());

  // Advance time past the initial 500ms protection window.
  task_environment()->FastForwardBy(base::Milliseconds(600));

  // A picture-in-picture window occludes the dialog, so clicks are ignored.
  PictureInPictureOcclusionObserver* occlusion_observer = controller.get();
  occlusion_observer->OnOcclusionStateChanged(/*occluded=*/true);
  EXPECT_FALSE(controller->OnAccountSelected(
      accounts_[0], CreateMouseEvent(base::TimeTicks::Now())));

  // Advance time so that the next click does not count as a repeated click.
  task_environment()->FastForwardBy(base::Milliseconds(600));

  // The picture-in-picture window stops occluding the dialog.
  occlusion_observer->OnOcclusionStateChanged(/*occluded=*/false);

  // Immediate click after the dialog is uncovered should be rejected.
  EXPECT_FALSE(controller->OnAccountSelected(
      accounts_[0], CreateMouseEvent(base::TimeTicks::Now())));

  // Advance past the 500ms protection window.
  task_environment()->FastForwardBy(base::Milliseconds(600));

  // Click after delay should be accepted.
  EXPECT_TRUE(controller->OnAccountSelected(
      accounts_[0], CreateMouseEvent(base::TimeTicks::Now())));
}

// Tests that when a bubble dialog is hidden because it cannot fit in the web
// contents during a window resize, re-showing it upon resizing back re-arms the
// input event activation protector. (Note: Modal dialogs are tab-modal and
// centered, so they are not hidden when resized).
TEST_F(FedCmAccountSelectionViewDesktopTest, ClickProtectionAfterResize) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // Use a real InputEventActivationProtector.
  controller->SetInputEventActivationProtectorForTesting(
      std::make_unique<views::InputEventActivationProtector>());

  // Advance time past the initial 500ms protection window.
  task_environment()->FastForwardBy(base::Milliseconds(600));

  // Resize so bubble dialog cannot fit, which hides it.
  controller->can_fit_in_web_contents_ = false;
  controller->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_FALSE(controller->IsDialogWidgetVisible());

  // Resize back so dialog can fit again, which re-shows it.
  controller->can_fit_in_web_contents_ = true;
  controller->PrimaryMainFrameWasResized(/*width_changed=*/true);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());

  ui::MouseEvent immediate_event(ui::EventType::kMousePressed, gfx::Point(),
                                 gfx::Point(), base::TimeTicks::Now(),
                                 ui::EF_LEFT_MOUSE_BUTTON, 0);

  // Immediate click after re-show should be rejected.
  EXPECT_FALSE(controller->OnAccountSelected(accounts_[0], immediate_event));

  // Advance past the 500ms protection window.
  task_environment()->FastForwardBy(base::Milliseconds(600));

  ui::MouseEvent delayed_event(ui::EventType::kMousePressed, gfx::Point(),
                               gfx::Point(), base::TimeTicks::Now(),
                               ui::EF_LEFT_MOUSE_BUTTON, 0);

  // Click after delay should be accepted.
  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], delayed_event));
}

// Tests that closing the bubble stops the tab from accepting mouse events while
// the window is inactive, also when the flow continues, e.g. when the user
// closes the bubble while verifying.
TEST_F(FedCmAccountSelectionViewDesktopTest,
       CloseBubbleStopsAcceptingMouseEventsWhileWindowInactive) {
  tabs::InactiveWindowMouseEventController inactive_window_controller(
      *tab_interface_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  ASSERT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_TRUE(
      inactive_window_controller.ShouldAcceptMouseEventsWhileWindowInactive());

  controller->OnCloseButtonClicked(CreateMouseEvent());
  RunPostedTasks();
  EXPECT_FALSE(controller->GetDialogWidget());
  EXPECT_FALSE(delegate_->GetDismissReason().has_value());
  EXPECT_FALSE(
      inactive_window_controller.ShouldAcceptMouseEventsWhileWindowInactive());
}

// Tests for showing FedCM accounts in the ambient bubble, which is controlled
// by the fedcm-ambient-bubble flag.
class FedCmAccountSelectionViewAmbientBubbleTest
    : public FedCmAccountSelectionViewDesktopTest {
 public:
  FedCmAccountSelectionViewAmbientBubbleTest() {
    feature_list_.InitAndEnableFeature(features::kFedCmAmbientBubble);
  }

  void SetUp() override {
    FedCmAccountSelectionViewDesktopTest::SetUp();

    permissions::PermissionRequestManager::CreateForWebContents(
        test_web_contents());
    prompt_factory_ =
        std::make_unique<permissions::MockPermissionPromptFactory>(
            permission_request_manager());
    content::WebContentsTester::For(test_web_contents())
        ->NavigateAndCommit(GURL("https://rp.example"));

    idp_data_->idp_for_display = "idp.example";
    // A returning account, which does not require disclosure text and is
    // selected right away when the ambient bubble is accepted.
    accounts_ = {
        CreateAccount(idp_data_, LoginState::kSignIn, LoginState::kSignIn)};
  }

  void TearDown() override {
    prompt_factory_.reset();
    FedCmAccountSelectionViewDesktopTest::TearDown();
  }

  permissions::PermissionRequestManager* permission_request_manager() {
    return permissions::PermissionRequestManager::FromWebContents(
        test_web_contents());
  }

  // Returns whether an ambient login request was added and has not finished.
  bool HasAmbientRequest() {
    auto* ambient_controller =
        ambient_signin::AmbientLoginPermissionController::GetForPage(
            test_web_contents()->GetPrimaryPage());
    return ambient_controller &&
           ambient_controller->state() !=
               ambient_signin::AmbientLoginPermissionController::State::kIdle;
  }

  // Returns the ambient login request whose bubble is currently shown, or
  // nullptr.
  ambient_signin::AmbientLoginPermissionRequest* GetShownAmbientRequest() {
    if (!prompt_factory_->is_visible() ||
        !permission_request_manager()->IsRequestInProgress()) {
      return nullptr;
    }
    permissions::PermissionRequest* request =
        permission_request_manager()->Requests().front().get();
    if (request->request_type() != permissions::RequestType::kAmbientLogin) {
      return nullptr;
    }
    return static_cast<ambient_signin::AmbientLoginPermissionRequest*>(request);
  }

  // Waits until the ambient bubble is shown and returns its request.
  ambient_signin::AmbientLoginPermissionRequest* WaitForAmbientBubble() {
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return GetShownAmbientRequest() != nullptr; }));
    return GetShownAmbientRequest();
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<permissions::MockPermissionPromptFactory> prompt_factory_;
};

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       ReturningAccountShowsAmbientBubble) {
  accounts_[0]->display_name = "John Doe";
  accounts_[0]->display_identifier = "user@example.com";
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // No FedCM widget is created; the account is shown in the ambient bubble.
  EXPECT_FALSE(controller->GetDialogWidget());
  EXPECT_FALSE(controller->account_selection_view());
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);
  // DevTools queries the dialog title and subtitle when the accounts are shown.
  EXPECT_EQ(controller->GetTitle(), "");
  EXPECT_FALSE(controller->GetSubtitle());

  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  EXPECT_TRUE(request->credentials().empty());
  ASSERT_EQ(request->federated_credentials().size(), 1u);
  const ambient_signin::FederatedCredential& credential =
      request->federated_credentials()[0];
  EXPECT_EQ(credential.account_name, u"John Doe");
  EXPECT_EQ(credential.email, u"user@example.com");
  EXPECT_EQ(credential.idp_name, u"idp.example");
  // The picture is cropped at the size shown in the bubble, so it isn't
  // scaled. The IdP has no icon, so the picture has no badge.
  EXPECT_EQ(credential.icon.Size(),
            gfx::Size(ambient_signin::kAccountPictureSize,
                      ambient_signin::kAccountPictureSize));
  EXPECT_TRUE(credential.badge.IsEmpty());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AmbientBubbleBadgesPictureWithIdpIcon) {
  idp_data_->idp_metadata.brand_decoded_icon =
      gfx::test::CreateImage(/*size=*/32, SK_ColorBLUE);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  ASSERT_EQ(request->federated_credentials().size(), 1u);
  const ambient_signin::FederatedCredential& credential =
      request->federated_credentials()[0];
  // The picture is unchanged, since the bubble draws the badge.
  EXPECT_EQ(credential.icon.Size(),
            gfx::Size(ambient_signin::kAccountPictureSize,
                      ambient_signin::kAccountPictureSize));
  // The IdP's icon is cropped into a circle at the size of the badge's image,
  // so it isn't scaled.
  ASSERT_EQ(credential.badge.Size(),
            gfx::Size(ambient_signin::kBadgeImageSize,
                      ambient_signin::kBadgeImageSize));
  const SkBitmap* badge =
      credential.badge.Rasterize(/*color_provider=*/nullptr).bitmap();
  ASSERT_TRUE(badge);
  EXPECT_EQ(badge->getColor(ambient_signin::kBadgeImageSize / 2,
                            ambient_signin::kBadgeImageSize / 2),
            SK_ColorBLUE);
  EXPECT_EQ(SkColorGetA(badge->getColor(0, 0)), SK_AlphaTRANSPARENT);
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AmbientBubbleDoesNotBadgePictureWithSmallIdpIcon) {
  // The badge needs an icon of at least 20 pixels, so that the icon's safe
  // zone isn't scaled up to fill the 16 DIP badge.
  idp_data_->idp_metadata.brand_decoded_icon =
      gfx::test::CreateImage(/*size=*/16);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  ASSERT_EQ(request->federated_credentials().size(), 1u);
  EXPECT_TRUE(request->federated_credentials()[0].badge.IsEmpty());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AmbientBubbleDoesNotBadgePictureWithNonSquareIdpIcon) {
  // Like in the regular FedCM UI, the badge needs a square icon.
  idp_data_->idp_metadata.brand_decoded_icon =
      gfx::test::CreateImage(/*width=*/32, /*height=*/24);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  ASSERT_EQ(request->federated_credentials().size(), 1u);
  EXPECT_TRUE(request->federated_credentials()[0].badge.IsEmpty());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AmbientBubbleShowsIframeOriginThatFedCmUiShows) {
  auto controller = std::make_unique<TestFedCmAccountSelectionView>(
      delegate_.get(), tab_interface_.get(), this);
  controller->Show(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u"iframe.example"),
      {idp_data_}, accounts_, blink::mojom::RpMode::kPassive,
      /*new_accounts=*/{});

  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  // The bubble's title asks the user to sign in to the iframe's origin.
  EXPECT_EQ(request->title_origin_for_display(), u"iframe.example");
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AmbientBubbleDoesNotShowIframeOriginThatFedCmUiDoesNotShow) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  EXPECT_FALSE(request->title_origin_for_display().has_value());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AcceptingAmbientBubbleSelectsAccount) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());

  permission_request_manager()->Accept(std::monostate());

  // The decision is handled asynchronously.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate_->GetSelectedAccountId().has_value(); }));
  EXPECT_EQ(delegate_->GetSelectedAccountId(), kAccountId1);
  EXPECT_FALSE(delegate_->GetDismissReason());
  EXPECT_FALSE(controller->GetDialogWidget());
  EXPECT_FALSE(HasAmbientRequest());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       ErrorAfterAcceptingAmbientBubbleShowsErrorDialog) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());
  permission_request_manager()->Accept(std::monostate());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate_->GetSelectedAccountId().has_value(); }));

  // Signing in with the account selected in the bubble fails, so the error is
  // shown in the regular FedCM dialog.
  controller->ShowErrorDialog(
      GetRpData(), kIdpEtldPlusOne, blink::mojom::RpContext::kSignIn,
      blink::mojom::RpMode::kPassive, content::IdentityProviderMetadata(),
      /*error=*/std::nullopt);
  EXPECT_EQ(controller->GetTestView()->sheet_type_,
            TestAccountSelectionView::SheetType::kError);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_FALSE(delegate_->GetDismissReason());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       ClosingFedCmAfterAcceptingAmbientBubbleDismissesFedCm) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());
  permission_request_manager()->Accept(std::monostate());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate_->GetSelectedAccountId().has_value(); }));

  // The FedCM UI is closed while signing in, e.g. because the user navigates
  // away. There is no FedCM widget, so the delegate is notified directly.
  controller->Close(/*notify_delegate=*/true, /*hide_widget=*/false);
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kOther);
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       DismissingAmbientBubbleDismissesFedCm) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());

  permission_request_manager()->Dismiss(std::monostate());

  // The decision is handled asynchronously.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate_->GetDismissReason().has_value(); }));
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kOther);
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
  EXPECT_FALSE(HasAmbientRequest());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       ClosingFedCmCancelsAmbientBubble) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());

  // There is no FedCM widget, so the delegate is notified directly.
  controller->Close(/*notify_delegate=*/true, /*hide_widget=*/false);
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kOther);
  EXPECT_FALSE(GetShownAmbientRequest());
  EXPECT_FALSE(HasAmbientRequest());

  // The delegate is not notified again for the cancelled request.
  delegate_->SetOnDismissClosure(
      base::BindOnce([]() { ADD_FAILURE() << "Dismissed more than once"; }));
  RunPostedTasks();
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       ClosingFedCmCancelsQueuedAmbientBubble) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  // PermissionRequestManager shows the bubble asynchronously, so the request is
  // still queued.
  ASSERT_TRUE(permission_request_manager()->has_pending_requests());
  ASSERT_FALSE(GetShownAmbientRequest());

  controller->Close(/*notify_delegate=*/true, /*hide_widget=*/false);
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kOther);
  EXPECT_FALSE(permission_request_manager()->has_pending_requests());
  EXPECT_FALSE(HasAmbientRequest());

  // The bubble is never shown for the cancelled request.
  RunPostedTasks();
  EXPECT_FALSE(GetShownAmbientRequest());
  EXPECT_EQ(prompt_factory_->show_count(), 0);
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       ClosingFedCmDropsUnhandledAmbientBubbleDecision) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());

  // The FedCM UI is closed after the bubble is accepted, but before the
  // decision, which is handled asynchronously, is handled.
  permission_request_manager()->Accept(std::monostate());
  controller->Close(/*notify_delegate=*/true, /*hide_widget=*/false);
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kOther);

  // The account is not selected after the FedCM UI was closed.
  RunPostedTasks();
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       DestroyingFedCmCancelsAmbientBubble) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());

  controller.reset();
  EXPECT_FALSE(GetShownAmbientRequest());
  EXPECT_FALSE(HasAmbientRequest());
  EXPECT_FALSE(delegate_->GetDismissReason());
}

// Tests that `Show()` does not report the ambient bubble as shown if notifying
// the delegate that the accounts were displayed destroys the view.
TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AccountsDisplayedDestroysViewWhenShowingAmbientBubble) {
  auto controller = std::make_unique<TestFedCmAccountSelectionView>(
      delegate_.get(), tab_interface_.get(), this);
  delegate_->SetOnAccountsDisplayedClosure(
      base::BindOnce(&std::unique_ptr<TestFedCmAccountSelectionView>::reset,
                     base::Unretained(&controller), nullptr));

  // This should not crash.
  EXPECT_FALSE(controller->Show(GetRpData(), {idp_data_}, accounts_,
                                blink::mojom::RpMode::kPassive,
                                /*new_accounts=*/{}));
  EXPECT_FALSE(controller);
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);
  // Destroying the view cancelled the ambient bubble request.
  EXPECT_FALSE(HasAmbientRequest());
}

// Tests that replacing the ambient bubble with the regular UI does not use the
// view if cancelling the ambient bubble request destroys it.
TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       CannotShowUiDestroysViewWhileCancellingAmbientBubble) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(HasAmbientRequest());
  ambient_signin::AmbientLoginPermissionController::GetForPage(
      test_web_contents()->GetPrimaryPage())
      ->SetFinishedNotificationForTesting(
          base::BindOnce(&std::unique_ptr<TestFedCmAccountSelectionView>::reset,
                         base::Unretained(&controller), nullptr));

  // This should not crash.
  controller->SetCanShowUi(false);
  EXPECT_FALSE(controller);
  EXPECT_FALSE(HasAmbientRequest());
  EXPECT_FALSE(delegate_->GetDismissReason());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       ShowingAnotherAccountReplacesAmbientBubble) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());

  IdentityRequestAccountPtr new_account = CreateAccount(
      idp_data_, LoginState::kSignIn, LoginState::kSignIn, kAccountId2);
  new_account->display_name = "Jane Doe";
  Show(*controller, {new_account}, blink::mojom::RpMode::kPassive);
  EXPECT_FALSE(controller->GetDialogWidget());
  EXPECT_TRUE(controller->IsAmbientBubbleUsed());

  // The bubble is shown again for the new account.
  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  ASSERT_EQ(request->federated_credentials().size(), 1u);
  EXPECT_EQ(request->federated_credentials()[0].account_name, u"Jane Doe");

  permission_request_manager()->Accept(std::monostate());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate_->GetSelectedAccountId().has_value(); }));
  EXPECT_EQ(delegate_->GetSelectedAccountId(), kAccountId2);
  EXPECT_FALSE(delegate_->GetDismissReason());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       ShowingAccountPickerCancelsAmbientBubble) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());

  // An account that is filtered out, e.g. by a login hint, is shown in the
  // regular UI, which replaces the bubble.
  std::vector<IdentityRequestAccountPtr> accounts = CreateAccounts(
      {{kAccountId1, LoginState::kSignIn}, {kAccountId2, LoginState::kSignIn}},
      idp_data_);
  accounts[1]->is_filtered_out = true;
  Show(*controller, accounts, blink::mojom::RpMode::kPassive);
  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(GetShownAmbientRequest());
  EXPECT_FALSE(HasAmbientRequest());

  // The decision on the cancelled request does not affect the regular UI.
  RunPostedTasks();
  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(delegate_->GetDismissReason());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AcceptingAmbientBubbleForNewAccountShowsRequestPermissionDialog) {
  // A new account requires disclosure text, which the ambient bubble does not
  // show.
  accounts_ = {CreateAccount(idp_data_)};
  ASSERT_FALSE(accounts_[0]->fields.empty());
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  EXPECT_FALSE(controller->GetDialogWidget());
  ASSERT_TRUE(WaitForAmbientBubble());

  permission_request_manager()->Accept(std::monostate());

  // The disclosure text is shown in the modal dialog.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->GetDialogWidget() != nullptr; }));
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  TestAccountSelectionView* view = controller->GetTestView();
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            view->sheet_type_);
  EXPECT_THAT(view->account_ids_, testing::ElementsAre(kAccountId1));
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
  EXPECT_FALSE(delegate_->GetDismissReason());
  EXPECT_FALSE(HasAmbientRequest());

  // Continuing in the modal dialog selects the account.
  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(delegate_->GetSelectedAccountId(), kAccountId1);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying, view->sheet_type_);
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       BackFromAmbientRequestPermissionDialogShowsSingleAccount) {
  accounts_ = {CreateAccount(idp_data_)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());
  permission_request_manager()->Accept(std::monostate());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->GetDialogWidget() != nullptr; }));

  // The regular modal dialog logic handles the rest of the flow, e.g. going
  // back shows the account in the modal dialog.
  controller->OnBackButtonClicked();
  TestAccountSelectionView* view = controller->GetTestView();
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            view->sheet_type_);
  EXPECT_THAT(view->account_ids_, testing::ElementsAre(kAccountId1));
  EXPECT_FALSE(view->show_back_button_);
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
  EXPECT_FALSE(delegate_->GetDismissReason());

  // Continuing from there shows the disclosure text again instead of selecting
  // the account right away.
  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            view->sheet_type_);
  EXPECT_THAT(view->account_ids_, testing::ElementsAre(kAccountId1));
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
  EXPECT_FALSE(delegate_->GetDismissReason());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       FailureDialogReplacesAmbientRequestPermissionModal) {
  accounts_ = {CreateAccount(idp_data_)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());
  permission_request_manager()->Accept(std::monostate());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->GetDialogWidget() != nullptr; }));
  ASSERT_EQ(1u, controller->num_dialogs_);

  // E.g. the user went back, used another account and the IdP login status
  // mismatched afterwards. The modal dialog does not support the failure
  // dialog, so a bubble dialog is created for it instead.
  controller->ShowFailureDialog(
      GetRpData(), kIdpEtldPlusOne, blink::mojom::RpContext::kSignIn,
      blink::mojom::RpMode::kPassive, content::IdentityProviderMetadata());
  EXPECT_EQ(2u, controller->num_dialogs_);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kFailure,
            controller->GetTestView()->sheet_type_);
  EXPECT_FALSE(delegate_->GetDismissReason());
  // The user accepted the bubble, so closing the failure dialog doesn't
  // embargo the RP either.
  EXPECT_TRUE(controller->IsAmbientBubbleUsed());
}

// Tests that the view reports that it used the ambient bubble for the rest of
// the request, so that closing any of its UI doesn't embargo the RP.
TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AmbientBubbleStaysUsedAfterRequestPermissionModal) {
  accounts_ = {CreateAccount(idp_data_)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());
  EXPECT_TRUE(controller->IsAmbientBubbleUsed());

  permission_request_manager()->Accept(std::monostate());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->GetDialogWidget() != nullptr; }));
  EXPECT_TRUE(controller->IsAmbientBubbleUsed());

  // Cancelling the modal dialog still reports the close button, e.g. for
  // metrics.
  controller->OnCloseButtonClicked(CreateMouseEvent());
  RunPostedTasks();
  EXPECT_EQ(delegate_->GetDismissReason(), DismissReason::kCloseButton);
  EXPECT_TRUE(controller->IsAmbientBubbleUsed());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       MultipleAccountsShowAmbientBubble) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignIn}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  accounts_[0]->display_name = "John Doe";
  accounts_[1]->display_name = "Jane Doe";
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // No FedCM widget is created; the accounts are shown in the ambient bubble,
  // in the same order.
  EXPECT_FALSE(controller->GetDialogWidget());
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);
  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  ASSERT_EQ(request->federated_credentials().size(), 2u);
  EXPECT_EQ(request->federated_credentials()[0].account_name, u"John Doe");
  EXPECT_EQ(request->federated_credentials()[1].account_name, u"Jane Doe");
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       SignUpAccountsStartWithOnlyChip) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignUp}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // Only the chip is shown, and the bubble opens when the user clicks it. Its
  // button says "Continue".
  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  EXPECT_FALSE(request->ShouldBubbleStartOpen());
  EXPECT_EQ(
      request->button_label(),
      ambient_signin::AmbientLoginPermissionRequest::ButtonLabel::kContinue);
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       BubbleStartsOpenIfAnyAccountSignsIn) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignUp}, {kAccountId2, LoginState::kSignIn}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // The bubble opens along with the chip, and its button says "Sign in".
  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  EXPECT_TRUE(request->ShouldBubbleStartOpen());
  EXPECT_EQ(
      request->button_label(),
      ambient_signin::AmbientLoginPermissionRequest::ButtonLabel::kSignIn);
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       SignUpAccountWithoutDisclosureShowsContinue) {
  accounts_ = CreateAccounts({{kAccountId1, LoginState::kSignUp}}, idp_data_);
  // No fields are shared, so choosing the account signs up right away.
  accounts_[0]->fields.clear();
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // The button still says "Continue", since the account signs up.
  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  ASSERT_EQ(request->federated_credentials().size(), 1u);
  EXPECT_TRUE(request->federated_credentials()[0].signs_in_directly);
  EXPECT_EQ(
      request->button_label(),
      ambient_signin::AmbientLoginPermissionRequest::ButtonLabel::kContinue);
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AccountsWithoutDisclosureSignInDirectly) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignIn}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  ASSERT_TRUE(accounts_[0]->fields.empty());
  ASSERT_FALSE(accounts_[1]->fields.empty());
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // Choosing the returning account signs the user in right away, which the
  // chip shows. The new account shows the disclosure text in the modal dialog
  // first.
  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  ASSERT_EQ(request->federated_credentials().size(), 2u);
  EXPECT_TRUE(request->federated_credentials()[0].signs_in_directly);
  EXPECT_FALSE(request->federated_credentials()[1].signs_in_directly);
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       AcceptingAmbientBubbleSelectsChosenAccount) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignIn}, {kAccountId2, LoginState::kSignIn}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);

  // The user expands the bubble and chooses the second account.
  request->SelectFederatedCredential(1);
  permission_request_manager()->Accept(std::monostate());

  // The decision is handled asynchronously.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate_->GetSelectedAccountId().has_value(); }));
  EXPECT_EQ(delegate_->GetSelectedAccountId(), kAccountId2);
  EXPECT_FALSE(delegate_->GetDismissReason());
  EXPECT_FALSE(controller->GetDialogWidget());
  EXPECT_FALSE(HasAmbientRequest());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       BackFromAmbientRequestPermissionDialogShowsAccountPicker) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignIn}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);

  // Choosing the new account in the bubble shows its disclosure text in the
  // modal dialog.
  request->SelectFederatedCredential(1);
  permission_request_manager()->Accept(std::monostate());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->GetDialogWidget() != nullptr; }));
  TestAccountSelectionView* view = controller->GetTestView();
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            view->sheet_type_);
  EXPECT_THAT(view->account_ids_, testing::ElementsAre(kAccountId2));

  // Going back shows all the accounts in the modal dialog.
  controller->OnBackButtonClicked();
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            view->sheet_type_);
  EXPECT_THAT(view->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
  EXPECT_FALSE(delegate_->GetDismissReason());
}

// Tests that the ambient bubble shows the accounts of multiple identity
// providers, each with the name of its identity provider, and that choosing an
// account selects it at its identity provider.
TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       MultipleIdpsShowAmbientBubble) {
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data_->idp_for_display = kIdpEtldPlusOne;
  idp_data2->idp_for_display = "idp2.com";
  idp_data_->idp_metadata.config_url = GURL(kConfigUrl);
  idp_data2->idp_metadata.config_url = GURL(kConfigUrl2);
  // The same account ID at both identity providers, so that only the identity
  // provider tells the accounts apart.
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignIn,
                             LoginState::kSignIn, kAccountId1),
               CreateAccount(idp_data2, LoginState::kSignIn,
                             LoginState::kSignIn, kAccountId1)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kPassive);

  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  EXPECT_FALSE(controller->GetDialogWidget());
  ASSERT_EQ(request->federated_credentials().size(), 2u);
  EXPECT_EQ(request->federated_credentials()[0].idp_name, u"idp-example.com");
  EXPECT_EQ(request->federated_credentials()[1].idp_name, u"idp2.com");

  request->SelectFederatedCredential(1);
  permission_request_manager()->Accept(std::monostate());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate_->GetSelectedAccountId().has_value(); }));
  EXPECT_EQ(delegate_->GetSelectedAccountId(), kAccountId1);
  EXPECT_EQ(delegate_->GetSelectedIdpConfigUrl(), GURL(kConfigUrl2));
}

// Tests that with multiple identity providers, an account that shows the
// disclosure text in the modal dialog falls back to the regular UI without
// `kFedCmActiveModeMultipleIdentityProviders`, since Back on the modal dialog
// then shows its account chooser for multiple identity providers.
TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       MultipleIdpsWithDisclosureNeedMultipleIdpFlag) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kFedCmActiveModeMultipleIdentityProviders);
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignIn,
                             LoginState::kSignIn, kAccountId1),
               CreateAccount(idp_data2, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId2)};
  ASSERT_FALSE(accounts_[1]->fields.empty());
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kPassive);

  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_FALSE(HasAmbientRequest());
}

// Tests that with multiple identity providers and
// `kFedCmActiveModeMultipleIdentityProviders`, choosing an account in the
// ambient bubble that needs the disclosure text shows it in the modal dialog,
// titled with the account's identity provider, that Back then shows the modal
// dialog's account chooser with the accounts of all identity providers, and
// that continuing selects the account at its identity provider.
TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       MultipleIdpsSignUpShowsModalAfterAmbientBubble) {
  base::test::ScopedFeatureList feature_list(
      features::kFedCmActiveModeMultipleIdentityProviders);
  IdentityProviderDataPtr idp_data2 = CreateIdentityProviderData();
  idp_data_->idp_metadata.config_url = GURL(kConfigUrl);
  idp_data2->idp_metadata.config_url = GURL(kConfigUrl2);
  // Use a different context than the first identity provider's, to check that
  // the modal dialog is titled with the identity provider of the account.
  idp_data2->rp_context = blink::mojom::RpContext::kSignUp;
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignIn,
                             LoginState::kSignIn, kAccountId1),
               CreateAccount(idp_data2, LoginState::kSignUp,
                             LoginState::kSignUp, kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kPassive);

  EXPECT_FALSE(controller->GetDialogWidget());
  ambient_signin::AmbientLoginPermissionRequest* request =
      WaitForAmbientBubble();
  ASSERT_TRUE(request);
  ASSERT_EQ(request->federated_credentials().size(), 2u);

  // Choosing the new account of the second identity provider shows its
  // disclosure text in the modal dialog.
  request->SelectFederatedCredential(1);
  permission_request_manager()->Accept(std::monostate());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return controller->GetDialogWidget() != nullptr; }));
  TestAccountSelectionView* view = controller->GetTestView();
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            view->sheet_type_);
  EXPECT_THAT(view->account_ids_, testing::ElementsAre(kAccountId2));
  EXPECT_EQ(controller->GetRpContext(), blink::mojom::RpContext::kSignUp);

  // Going back shows the accounts of both identity providers.
  controller->OnBackButtonClicked();
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            view->sheet_type_);
  EXPECT_THAT(view->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));

  // Choosing the account again and continuing selects it at its identity
  // provider.
  EXPECT_TRUE(controller->OnAccountSelected(accounts_[1], CreateMouseEvent()));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            view->sheet_type_);
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
  EXPECT_TRUE(controller->OnAccountSelected(accounts_[1], CreateMouseEvent()));
  EXPECT_EQ(delegate_->GetSelectedAccountId(), kAccountId2);
  EXPECT_EQ(delegate_->GetSelectedIdpConfigUrl(), GURL(kConfigUrl2));
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       FilteredOutAccountDoesNotUseAmbientBubble) {
  // E.g. the second account does not match the login hint. The regular UI
  // offers to use another account in that case.
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignIn}, {kAccountId2, LoginState::kSignIn}},
      idp_data_);
  accounts_[1]->is_filtered_out = true;
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_FALSE(HasAmbientRequest());
  // So closing the regular UI may embargo the RP.
  EXPECT_FALSE(controller->IsAmbientBubbleUsed());
}

// Tests that the regular UI is used if an identity provider has a login status
// mismatch, since only the regular UI offers to log in to it.
TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       IdpLoginStatusMismatchDoesNotUseAmbientBubble) {
  IdentityProviderDataPtr idp_data2 =
      CreateIdentityProviderData(/*has_login_status_mismatch=*/true);
  accounts_ = {CreateAccount(idp_data_, LoginState::kSignIn,
                             LoginState::kSignIn, kAccountId1)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp({idp_data_, idp_data2}, accounts_,
                            blink::mojom::RpMode::kPassive);

  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_FALSE(HasAmbientRequest());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       ActiveModeDoesNotUseAmbientBubble) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);

  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(HasAmbientRequest());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       FlagDisabledDoesNotUseAmbientBubble) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kFedCmAmbientBubble);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(HasAmbientRequest());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       CannotShowUiDoesNotUseAmbientBubble) {
  auto controller = std::make_unique<TestFedCmAccountSelectionView>(
      delegate_.get(), tab_interface_.get(), this);
  // FedCM UI can't be shown, e.g. because an actor task is acting on the tab.
  controller->SetCanShowUi(false);
  Show(*controller, accounts_, blink::mojom::RpMode::kPassive);

  // The regular UI is used, and stays hidden until FedCM UI can be shown.
  EXPECT_FALSE(HasAmbientRequest());
  ASSERT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 0);

  controller->SetCanShowUi(true);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);
  EXPECT_FALSE(HasAmbientRequest());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       CannotShowUiReplacesAmbientBubble) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  ASSERT_TRUE(WaitForAmbientBubble());
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);
  EXPECT_TRUE(controller->IsAmbientBubbleUsed());

  // FedCM UI can no longer be shown, e.g. because an actor task starts acting
  // on the tab. The bubble is replaced by the regular UI, which stays hidden
  // until FedCM UI can be shown again.
  controller->SetCanShowUi(false);
  EXPECT_FALSE(GetShownAmbientRequest());
  EXPECT_FALSE(HasAmbientRequest());
  ASSERT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(controller->IsDialogWidgetVisible());
  // The user didn't accept the bubble, so closing the regular UI may embargo
  // the RP as usual.
  EXPECT_FALSE(controller->IsAmbientBubbleUsed());

  // The decision on the cancelled request does not affect the regular UI.
  RunPostedTasks();
  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(delegate_->GetDismissReason());

  controller->SetCanShowUi(true);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(controller->GetTestView()->sheet_type_,
            TestAccountSelectionView::SheetType::kConfirmAccount);
  // The delegate was notified when the bubble was shown, and is not notified
  // again.
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       OutstandingAmbientRequestFallsBackToRegularUi) {
  // Simulate another ambient login request on the page.
  content::RenderFrameHost* main_frame =
      test_web_contents()->GetPrimaryMainFrame();
  ambient_signin::AmbientLoginPermissionController::GetOrCreateForPage(
      main_frame->GetPage())
      ->RequestPermission(
          main_frame,
          std::make_unique<ambient_signin::AmbientLoginPermissionRequest>(
              GURL("https://rp.example"),
              std::vector<ambient_signin::PasskeyOrPasswordCredential>(),
              /*credential_selected_callback=*/base::DoNothing(),
              ambient_signin::AmbientLoginPermissionRequest::Options{}));
  ASSERT_TRUE(WaitForAmbientBubble());

  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // FedCM falls back to the regular UI rather than being dismissed.
  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(delegate_->GetDismissReason());
}

TEST_F(FedCmAccountSelectionViewAmbientBubbleTest,
       RejectedAmbientRequestFallsBackToRegularUi) {
  // PermissionRequestManager rejects all requests when the WebContents does not
  // support permission requests.
  permission_request_manager()->set_web_contents_supports_permission_requests(
      false);

  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  // FedCM falls back to the regular UI rather than being dismissed.
  EXPECT_TRUE(controller->GetDialogWidget());
  // So closing the regular UI may embargo the RP.
  EXPECT_FALSE(controller->IsAmbientBubbleUsed());
  // The decision posted for the rejected request is ignored.
  RunPostedTasks();
  EXPECT_TRUE(controller->GetDialogWidget());
  EXPECT_FALSE(delegate_->GetDismissReason());
  EXPECT_FALSE(HasAmbientRequest());
}

// Tests flows with `kFedCmIdpLinks` enabled. In passive mode with a single
// identity provider, an account that needs permission then requests it through
// the modal dialog instead of the bubble. When the modal replaces the bubble,
// it gets a real input protector instead of the test's mock one. The real one
// always rejects events with a null time stamp, so clicks on the modal use the
// current time.
class FedCmAccountSelectionViewDesktopIdpLinksTest
    : public FedCmAccountSelectionViewDesktopTest {
 protected:
  // Advances past the protection window of the modal's input protector.
  void FastForwardPastInputProtection() {
    task_environment()->FastForwardBy(views::GetDoubleClickInterval());
  }

 private:
  base::test::ScopedFeatureList feature_list_{features::kFedCmIdpLinks};
};

// Tests that continuing with a new account on the single account bubble
// replaces it with a modal showing the request permission dialog, that the
// modal ignores a click right after it is shown, and that continuing on the
// modal shows the verifying sheet.
TEST_F(FedCmAccountSelectionViewDesktopIdpLinksTest,
       SingleAccountSignUpShowsModal) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  EXPECT_EQ(FedCmAccountSelectionView::DialogType::BUBBLE,
            controller->created_dialog_type_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(2u, controller->num_dialogs_);
  EXPECT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
  // The flow continues in the modal, so the account isn't selected yet, the
  // request isn't dismissed, and the delegate isn't notified again that the
  // accounts were displayed.
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
  EXPECT_FALSE(delegate_->GetDismissReason().has_value());
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);

  // The modal has its own input protector, so a click right after it is shown,
  // e.g. the second click of a double click on the bubble, is ignored.
  EXPECT_FALSE(controller->OnAccountSelected(
      accounts_[0], CreateMouseEvent(base::TimeTicks::Now())));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_FALSE(delegate_->GetSelectedAccountId());

  FastForwardPastInputProtection();
  EXPECT_TRUE(controller->OnAccountSelected(
      accounts_[0], CreateMouseEvent(base::TimeTicks::Now())));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
  EXPECT_EQ(delegate_->GetSelectedAccountId(), kAccountId1);
}

// Tests that selecting a new account on the multiple account bubble shows the
// modal request permission dialog directly, that clicking back shows the modal
// account chooser, and that selecting an account there shows the request
// permission dialog in the same modal.
TEST_F(FedCmAccountSelectionViewDesktopIdpLinksTest,
       MultipleAccountsSignUpShowsModal) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignUp}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[1], CreateMouseEvent()));
  EXPECT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
  EXPECT_FALSE(delegate_->GetDismissReason().has_value());
  EXPECT_EQ(delegate_->GetAccountsDisplayedCount(), 1);

  controller->OnBackButtonClicked();
  EXPECT_EQ(2u, controller->num_dialogs_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
  EXPECT_FALSE(delegate_->GetDismissReason().has_value());

  FastForwardPastInputProtection();
  EXPECT_TRUE(controller->OnAccountSelected(
      accounts_[0], CreateMouseEvent(base::TimeTicks::Now())));
  EXPECT_EQ(2u, controller->num_dialogs_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
}

// Tests that selecting a returning account on the bubble still shows the
// verifying sheet in the bubble.
TEST_F(FedCmAccountSelectionViewDesktopIdpLinksTest,
       ReturningAccountDoesNotShowModal) {
  accounts_ = {CreateAccount(idp_data_,
                             /*idp_claimed_login_state=*/LoginState::kSignIn,
                             /*browser_trusted_login_state=*/
                             LoginState::kSignIn)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(1u, controller->num_dialogs_);
  EXPECT_EQ(FedCmAccountSelectionView::DialogType::BUBBLE,
            controller->created_dialog_type_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
}

// Tests that with multiple identity providers and
// `kFedCmActiveModeMultipleIdentityProviders`, selecting a new account on the
// bubble shows the modal request permission dialog for that account, titled
// with its identity provider, and that clicking back shows the modal account
// chooser with the accounts of all identity providers.
TEST_F(FedCmAccountSelectionViewDesktopIdpLinksTest,
       MultipleIdpsSignUpShowsModal) {
  base::test::ScopedFeatureList feature_list(
      features::kFedCmActiveModeMultipleIdentityProviders);
  std::vector<IdentityProviderDataPtr> idp_list = {
      CreateIdentityProviderData(), CreateIdentityProviderData()};
  // Use a different context than the first identity provider's, to check that
  // the modal is titled with the identity provider of the selected account.
  idp_list[1]->rp_context = blink::mojom::RpContext::kSignUp;
  std::vector<IdentityRequestAccountPtr> accounts = {
      CreateAccount(idp_list[0]),
      CreateAccount(idp_list[1],
                    /*idp_claimed_login_state=*/LoginState::kSignUp,
                    /*browser_trusted_login_state=*/LoginState::kSignUp,
                    kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp(idp_list, accounts, blink::mojom::RpMode::kPassive);
  ASSERT_EQ(FedCmAccountSelectionView::DialogType::BUBBLE,
            controller->created_dialog_type_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);

  EXPECT_TRUE(controller->OnAccountSelected(accounts[1], CreateMouseEvent()));
  EXPECT_EQ(2u, controller->num_dialogs_);
  EXPECT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);
  EXPECT_EQ(blink::mojom::RpContext::kSignUp, controller->GetRpContext());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
  EXPECT_FALSE(delegate_->GetSelectedAccountId());
  EXPECT_FALSE(delegate_->GetDismissReason().has_value());

  controller->OnBackButtonClicked();
  EXPECT_EQ(2u, controller->num_dialogs_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1, kAccountId2));
}

// Tests that after switching to the modal with multiple identity providers,
// showing an error dialog after continuing reuses the modal instead of
// recreating a bubble.
TEST_F(FedCmAccountSelectionViewDesktopIdpLinksTest,
       MultipleIdpsErrorAfterModalStaysInModal) {
  base::test::ScopedFeatureList feature_list(
      features::kFedCmActiveModeMultipleIdentityProviders);
  std::vector<IdentityProviderDataPtr> idp_list = {
      CreateIdentityProviderData(), CreateIdentityProviderData()};
  std::vector<IdentityRequestAccountPtr> accounts = {
      CreateAccount(idp_list[0]),
      CreateAccount(idp_list[1],
                    /*idp_claimed_login_state=*/LoginState::kSignUp,
                    /*browser_trusted_login_state=*/LoginState::kSignUp,
                    kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp(idp_list, accounts, blink::mojom::RpMode::kPassive);
  EXPECT_TRUE(controller->OnAccountSelected(accounts[1], CreateMouseEvent()));
  ASSERT_EQ(2u, controller->num_dialogs_);
  ASSERT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);

  FastForwardPastInputProtection();
  EXPECT_TRUE(controller->OnAccountSelected(
      accounts[1], CreateMouseEvent(base::TimeTicks::Now())));
  ASSERT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);

  controller->ShowErrorDialog(
      GetRpData(), kIdpEtldPlusOne, blink::mojom::RpContext::kSignIn,
      blink::mojom::RpMode::kPassive, content::IdentityProviderMetadata(),
      /*error=*/std::nullopt);
  EXPECT_EQ(2u, controller->num_dialogs_);
  EXPECT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kError,
            controller->GetTestView()->sheet_type_);
  EXPECT_FALSE(delegate_->GetDismissReason().has_value());
}

// Tests that after switching to the modal with multiple identity providers,
// logging in to an identity provider from the modal's IDP picker shows the new
// account's request permission sheet in the same modal, rather than recreating
// a bubble.
TEST_F(FedCmAccountSelectionViewDesktopIdpLinksTest,
       MultipleIdpsLoginThroughIdpPickerStaysInModal) {
  base::test::ScopedFeatureList feature_list(
      features::kFedCmActiveModeMultipleIdentityProviders);
  std::vector<IdentityProviderDataPtr> idp_list = {
      CreateIdentityProviderData(), CreateIdentityProviderData()};
  std::vector<IdentityRequestAccountPtr> accounts = {
      CreateAccount(idp_list[0])};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp(idp_list, accounts, blink::mojom::RpMode::kPassive);
  EXPECT_TRUE(controller->OnAccountSelected(accounts[0], CreateMouseEvent()));
  ASSERT_EQ(2u, controller->num_dialogs_);
  ASSERT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);

  controller->OnBackButtonClicked();
  ASSERT_EQ(TestAccountSelectionView::SheetType::kAccountPicker,
            controller->GetTestView()->sheet_type_);

  FastForwardPastInputProtection();
  controller->OnShowIdpPickerClicked(CreateMouseEvent(base::TimeTicks::Now()));
  ASSERT_EQ(TestAccountSelectionView::SheetType::kIdpPicker,
            controller->GetTestView()->sheet_type_);

  FastForwardPastInputProtection();
  controller->OnIdpPickerRowClicked(GURL(kConfigUrl2), GURL(kLoginUrl),
                                    CreateMouseEvent(base::TimeTicks::Now()));
  EXPECT_EQ(delegate_->GetLoginToIdpCount(), 1);
  CreateAndShowPopupWindow(*controller);
  controller->CloseModalDialog();

  std::vector<IdentityRequestAccountPtr> new_accounts = {CreateAccount(
      idp_list[1],
      /*idp_claimed_login_state=*/LoginState::kSignUp,
      /*browser_trusted_login_state=*/LoginState::kSignUp, kAccountId2)};
  std::vector<IdentityRequestAccountPtr> all_accounts = {new_accounts[0],
                                                         accounts[0]};
  controller->Show(GetRpData(), idp_list, all_accounts,
                   blink::mojom::RpMode::kPassive, new_accounts);
  EXPECT_EQ(2u, controller->num_dialogs_);
  EXPECT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));

  FastForwardPastInputProtection();
  EXPECT_TRUE(controller->OnAccountSelected(
      new_accounts[0], CreateMouseEvent(base::TimeTicks::Now())));
  EXPECT_EQ(TestAccountSelectionView::SheetType::kVerifying,
            controller->GetTestView()->sheet_type_);
  EXPECT_EQ(delegate_->GetSelectedAccountId(), kAccountId2);
}

// Tests that without `kFedCmActiveModeMultipleIdentityProviders`, selecting a
// new account on the bubble with multiple identity providers keeps the existing
// flow: the bubble asks for permission itself.
TEST_F(FedCmAccountSelectionViewDesktopIdpLinksTest,
       MultipleIdpsSignUpStaysInBubble) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kFedCmActiveModeMultipleIdentityProviders);
  std::vector<IdentityProviderDataPtr> idp_list = {
      CreateIdentityProviderData(), CreateIdentityProviderData()};
  std::vector<IdentityRequestAccountPtr> accounts = {
      CreateAccount(idp_list[0]),
      CreateAccount(idp_list[1],
                    /*idp_claimed_login_state=*/LoginState::kSignUp,
                    /*browser_trusted_login_state=*/LoginState::kSignUp,
                    kAccountId2)};
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShowMultiIdp(idp_list, accounts, blink::mojom::RpMode::kPassive);
  EXPECT_FALSE(controller->ShouldSwitchToModalForPermission(*accounts[1]));

  EXPECT_TRUE(controller->OnAccountSelected(accounts[1], CreateMouseEvent()));
  EXPECT_EQ(1u, controller->num_dialogs_);
  EXPECT_EQ(FedCmAccountSelectionView::DialogType::BUBBLE,
            controller->created_dialog_type_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kConfirmAccount,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId2));
}

// Tests that in active mode, selecting a new account shows the request
// permission dialog in the same modal.
TEST_F(FedCmAccountSelectionViewDesktopIdpLinksTest,
       ActiveModeSignUpStaysInModal) {
  accounts_ = CreateAccounts(
      {{kAccountId1, LoginState::kSignUp}, {kAccountId2, LoginState::kSignUp}},
      idp_data_);
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_, blink::mojom::RpMode::kActive);
  ASSERT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);

  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  EXPECT_EQ(1u, controller->num_dialogs_);
  EXPECT_EQ(TestAccountSelectionView::SheetType::kRequestPermission,
            controller->GetTestView()->sheet_type_);
  EXPECT_THAT(controller->GetTestView()->account_ids_,
              testing::ElementsAre(kAccountId1));
}

// Tests that showing the failure dialog after the bubble was replaced with a
// modal recreates a bubble, since the modal doesn't support the failure dialog.
TEST_F(FedCmAccountSelectionViewDesktopIdpLinksTest,
       FailureDialogAfterModalShowsBubble) {
  std::unique_ptr<TestFedCmAccountSelectionView> controller =
      CreateAndShow(accounts_);
  EXPECT_TRUE(controller->OnAccountSelected(accounts_[0], CreateMouseEvent()));
  ASSERT_EQ(FedCmAccountSelectionView::DialogType::MODAL,
            controller->created_dialog_type_);

  controller->ShowFailureDialog(
      GetRpData(), kIdpEtldPlusOne, blink::mojom::RpContext::kSignIn,
      blink::mojom::RpMode::kPassive, content::IdentityProviderMetadata());
  EXPECT_EQ(3u, controller->num_dialogs_);
  EXPECT_EQ(FedCmAccountSelectionView::DialogType::BUBBLE,
            controller->created_dialog_type_);
  EXPECT_TRUE(controller->IsDialogWidgetVisible());
  EXPECT_EQ(TestAccountSelectionView::SheetType::kFailure,
            controller->GetTestView()->sheet_type_);
  EXPECT_FALSE(delegate_->GetDismissReason().has_value());
}

}  // namespace webid
