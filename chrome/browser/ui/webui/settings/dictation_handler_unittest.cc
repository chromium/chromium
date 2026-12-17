// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/dictation_handler.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/language/core/browser/pref_names.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/test_web_ui.h"
#include "media/base/media_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"

namespace settings {

constexpr char kSetDictationShortcutMessage[] = "setDictationShortcut";
constexpr char kGetOnDeviceModelSupportedMessage[] =
    "getOnDeviceModelSupported";

class TestDictationHandler : public DictationHandler {
 public:
  using DictationHandler::AllowJavascript;
  using DictationHandler::set_web_ui;
};

class DictationHandlerTest : public testing::Test {
 public:
  DictationHandlerTest() = default;
  ~DictationHandlerTest() override = default;

  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        OptimizationGuideKeyedServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  testing::NiceMock<MockOptimizationGuideKeyedService>>();
            }));
    profile_ = builder.Build();
    profile_->GetPrefs()->SetString(language::prefs::kAcceptLanguages,
                                    "en-US,en");
    mock_opt_guide_ = static_cast<MockOptimizationGuideKeyedService*>(
        OptimizationGuideKeyedServiceFactory::GetForProfile(profile_.get()));

    web_contents_factory_ = std::make_unique<content::TestWebContentsFactory>();
    web_contents_ = web_contents_factory_->CreateWebContents(profile_.get());

    test_web_ui_ = std::make_unique<content::TestWebUI>();
    test_web_ui_->set_web_contents(web_contents_);

    handler_ = std::make_unique<TestDictationHandler>();
    handler_->set_web_ui(test_web_ui_.get());
    handler_->RegisterMessages();
  }

  void TearDown() override {
    handler_.reset();
    mock_opt_guide_ = nullptr;
  }

  content::TestWebUI* test_web_ui() const { return test_web_ui_.get(); }
  TestDictationHandler* handler() const { return handler_.get(); }
  Profile* profile() const { return profile_.get(); }
  MockOptimizationGuideKeyedService* mock_opt_guide() const {
    return mock_opt_guide_.get();
  }

  bool QueryOnDeviceModelSupported(std::string_view callback_id) {
    const size_t call_count_before = test_web_ui()->call_data().size();
    base::ListValue args;
    args.Append(callback_id);
    test_web_ui()->ProcessWebUIMessage(
        GURL(), kGetOnDeviceModelSupportedMessage, std::move(args));
    CHECK_EQ(call_count_before + 1, test_web_ui()->call_data().size());
    const content::TestWebUI::CallData& data =
        *test_web_ui()->call_data().back();
    EXPECT_EQ("cr.webUIResponse", data.function_name());
    CHECK(data.arg1() && data.arg1()->is_string());
    EXPECT_EQ(callback_id, data.arg1()->GetString());
    CHECK(data.arg2() && data.arg2()->is_bool());
    EXPECT_TRUE(data.arg2()->GetBool());
    CHECK(data.arg3() && data.arg3()->is_bool());
    return data.arg3()->GetBool();
  }

 protected:
  content::BrowserTaskEnvironment browser_task_environment_;

  std::unique_ptr<TestDictationHandler> handler_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<MockOptimizationGuideKeyedService> mock_opt_guide_;
  std::unique_ptr<content::TestWebContentsFactory> web_contents_factory_;
  std::unique_ptr<content::TestWebUI> test_web_ui_;
  raw_ptr<content::WebContents> web_contents_;
};

TEST_F(DictationHandlerTest, SetValidShortcut) {
  // Ctrl+D is a valid shortcut (has modifier)
  ui::Accelerator accelerator(ui::VKEY_D, ui::EF_CONTROL_DOWN);
  std::string accelerator_str = ui::Command::AcceleratorToString(accelerator);

  base::ListValue args;
  args.Append("callback-id-valid");
  args.Append(accelerator_str);

  test_web_ui()->ProcessWebUIMessage(GURL(), kSetDictationShortcutMessage,
                                     std::move(args));

  EXPECT_EQ(accelerator_str,
            profile()->GetPrefs()->GetString(prefs::kVoiceTypingHotkey));

  EXPECT_EQ(1U, test_web_ui()->call_data().size());
  const content::TestWebUI::CallData& data = *test_web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  ASSERT_TRUE(data.arg1()->is_string());
  EXPECT_EQ("callback-id-valid", data.arg1()->GetString());
  ASSERT_TRUE(data.arg2()->is_bool());
  EXPECT_TRUE(data.arg2()->GetBool());
  ASSERT_TRUE(data.arg3()->is_bool());
  EXPECT_TRUE(data.arg3()->GetBool());
}

TEST_F(DictationHandlerTest, SetInvalidShortcutNoModifiers) {
  // Plain 'D' is invalid (no modifiers)
  base::ListValue args;
  args.Append("callback-id-invalid");
  args.Append("D");

  profile()->GetPrefs()->SetString(prefs::kVoiceTypingHotkey, "initial");

  test_web_ui()->ProcessWebUIMessage(GURL(), kSetDictationShortcutMessage,
                                     std::move(args));

  EXPECT_EQ("initial",
            profile()->GetPrefs()->GetString(prefs::kVoiceTypingHotkey));

  EXPECT_EQ(1U, test_web_ui()->call_data().size());
  const content::TestWebUI::CallData& data = *test_web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  ASSERT_TRUE(data.arg1()->is_string());
  EXPECT_EQ("callback-id-invalid", data.arg1()->GetString());
  ASSERT_TRUE(data.arg2()->is_bool());
  EXPECT_TRUE(data.arg2()->GetBool());
  ASSERT_TRUE(data.arg3()->is_bool());
  EXPECT_FALSE(data.arg3()->GetBool());
}

TEST_F(DictationHandlerTest, ClearShortcut) {
  // Empty string is valid (clears shortcut)
  base::ListValue args;
  args.Append("callback-id-clear");
  args.Append("");

  profile()->GetPrefs()->SetString(prefs::kVoiceTypingHotkey, "Ctrl+D");

  test_web_ui()->ProcessWebUIMessage(GURL(), kSetDictationShortcutMessage,
                                     std::move(args));

  EXPECT_EQ("", profile()->GetPrefs()->GetString(prefs::kVoiceTypingHotkey));

  EXPECT_EQ(1U, test_web_ui()->call_data().size());
  const content::TestWebUI::CallData& data = *test_web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIResponse", data.function_name());
  ASSERT_TRUE(data.arg1()->is_string());
  EXPECT_EQ("callback-id-clear", data.arg1()->GetString());
  ASSERT_TRUE(data.arg2()->is_bool());
  EXPECT_TRUE(data.arg2()->GetBool());
  ASSERT_TRUE(data.arg3()->is_bool());
  EXPECT_TRUE(data.arg3()->GetBool());
}

TEST_F(DictationHandlerTest, SetPressAndHoldShortcutAllowsSameAsToggle) {
  const ui::Accelerator shared_accelerator(ui::VKEY_D, ui::EF_CONTROL_DOWN);
  const std::string shared_str =
      ui::Command::AcceleratorToString(shared_accelerator);
  profile()->GetPrefs()->SetString(prefs::kVoiceTypingHotkey, shared_str);

  base::ListValue args;
  args.Append("callback-id-hold-shared");
  args.Append(shared_str);
  test_web_ui()->ProcessWebUIMessage(GURL(), "setDictationPressAndHoldShortcut",
                                     std::move(args));

  const content::TestWebUI::CallData& data = *test_web_ui()->call_data().back();
  ASSERT_TRUE(data.arg3()->is_bool());
  EXPECT_TRUE(data.arg3()->GetBool());
  EXPECT_EQ(shared_str, profile()->GetPrefs()->GetString(
                            prefs::kVoiceTypingPressAndHoldHotkey));
}

TEST_F(DictationHandlerTest, OnDeviceModelUnsupportedWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(media::kOnDeviceWebSpeechSmallExpertModel);

  EXPECT_FALSE(QueryOnDeviceModelSupported("callback-id-feature-off"));
}

TEST_F(DictationHandlerTest, OnDeviceModelSupportedWhenAvailable) {
  base::test::ScopedFeatureList feature_list(
      media::kOnDeviceWebSpeechSmallExpertModel);
  EXPECT_CALL(*mock_opt_guide(),
              GetOnDeviceModelEligibilityAsync(
                  optimization_guide::mojom::OnDeviceFeature::
                      kSpeechRecognitionSmallExpertModel,
                  testing::_, testing::_))
      .WillOnce(base::test::RunOnceCallback<2>(
          optimization_guide::OnDeviceModelEligibilityReason::kSuccess));

  EXPECT_TRUE(QueryOnDeviceModelSupported("callback-id-available"));
}

TEST_F(DictationHandlerTest, OnDeviceModelSupportedWhenDownloadable) {
  base::test::ScopedFeatureList feature_list(
      media::kOnDeviceWebSpeechSmallExpertModel);
  EXPECT_CALL(*mock_opt_guide(),
              GetOnDeviceModelEligibilityAsync(
                  optimization_guide::mojom::OnDeviceFeature::
                      kSpeechRecognitionSmallExpertModel,
                  testing::_, testing::_))
      .WillOnce(base::test::RunOnceCallback<2>(
          optimization_guide::OnDeviceModelEligibilityReason::
              kNoOnDeviceFeatureUsed));

  EXPECT_TRUE(QueryOnDeviceModelSupported("callback-id-downloadable"));
}

TEST_F(DictationHandlerTest, OnDeviceModelUnsupportedWhenGpuBlocked) {
  base::test::ScopedFeatureList feature_list(
      media::kOnDeviceWebSpeechSmallExpertModel);
  EXPECT_CALL(*mock_opt_guide(),
              GetOnDeviceModelEligibilityAsync(
                  optimization_guide::mojom::OnDeviceFeature::
                      kSpeechRecognitionSmallExpertModel,
                  testing::_, testing::_))
      .WillOnce(base::test::RunOnceCallback<2>(
          optimization_guide::OnDeviceModelEligibilityReason::kGpuBlocked));

  EXPECT_FALSE(QueryOnDeviceModelSupported("callback-id-gpu-blocked"));
}

TEST_F(DictationHandlerTest, OnDeviceModelUsesPrimaryAcceptLanguage) {
  base::test::ScopedFeatureList feature_list(
      media::kOnDeviceWebSpeechSmallExpertModel);

  profile()->GetPrefs()->SetString(language::prefs::kAcceptLanguages,
                                   "sv-SE,en-US");
  EXPECT_CALL(*mock_opt_guide(), GetOnDeviceModelEligibilityAsync(
                                     testing::_, testing::_, testing::_))
      .Times(0);
  EXPECT_FALSE(QueryOnDeviceModelSupported("callback-id-unsupported-lang"));

  profile()->GetPrefs()->SetString(language::prefs::kAcceptLanguages,
                                   "  en-GB , sv-SE");
  EXPECT_CALL(*mock_opt_guide(),
              GetOnDeviceModelEligibilityAsync(
                  optimization_guide::mojom::OnDeviceFeature::
                      kSpeechRecognitionSmallExpertModel,
                  testing::_, testing::_))
      .WillOnce(base::test::RunOnceCallback<2>(
          optimization_guide::OnDeviceModelEligibilityReason::kSuccess));
  EXPECT_TRUE(QueryOnDeviceModelSupported("callback-id-supported-lang"));
}

TEST_F(DictationHandlerTest,
       OnDeviceModelCallbackIgnoredAfterDisallowJavascript) {
  base::test::ScopedFeatureList feature_list(
      media::kOnDeviceWebSpeechSmallExpertModel);
  base::OnceCallback<void(optimization_guide::OnDeviceModelEligibilityReason)>
      eligibility_callback;
  EXPECT_CALL(*mock_opt_guide(),
              GetOnDeviceModelEligibilityAsync(
                  optimization_guide::mojom::OnDeviceFeature::
                      kSpeechRecognitionSmallExpertModel,
                  testing::_, testing::_))
      .WillOnce(MoveArg<2>(&eligibility_callback));

  base::ListValue args;
  args.Append("callback-id-disallowed");
  test_web_ui()->ProcessWebUIMessage(GURL(), kGetOnDeviceModelSupportedMessage,
                                     std::move(args));
  ASSERT_TRUE(eligibility_callback);
  EXPECT_TRUE(test_web_ui()->call_data().empty());

  handler()->DisallowJavascript();
  std::move(eligibility_callback)
      .Run(optimization_guide::OnDeviceModelEligibilityReason::kSuccess);

  EXPECT_TRUE(test_web_ui()->call_data().empty());
}

}  // namespace settings
