// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/profile_info_handler.h"

#include <memory>
#include <string>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/values.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_ui.h"
#include "net/base/data_url.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "components/user_manager/scoped_user_manager.h"
#else
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/ui_features.h"
#endif

namespace settings {

namespace {

#if BUILDFLAG(IS_CHROMEOS)
constexpr char fake_id[] = "fake_id";
constexpr char fake_email[] = "fake_id@gmail.com";
#endif

class TestProfileInfoHandler : public ProfileInfoHandler {
 public:
  explicit TestProfileInfoHandler(Profile* profile)
      : ProfileInfoHandler(profile) {}

  using ProfileInfoHandler::AllowJavascript;
  using ProfileInfoHandler::set_web_ui;
};

}  // namespace

class ProfileInfoHandlerTest : public testing::Test {
 public:
  ProfileInfoHandlerTest()
      : ProfileInfoHandlerTest(/*enable_settings_refresh_2026=*/false) {}

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());

#if BUILDFLAG(IS_CHROMEOS)
    auto* fake_user_manager = new ash::FakeChromeUserManager;
    user_manager_enabler_ = std::make_unique<user_manager::ScopedUserManager>(
        base::WrapUnique(fake_user_manager));
    profile_ = profile_manager_.CreateTestingProfile(fake_email);
    fake_user_manager->AddUser(AccountId::FromUserEmail(fake_email));
#else
    profile_ = profile_manager_.CreateTestingProfile("Profile 1");
#endif

    handler_ = std::make_unique<TestProfileInfoHandler>(profile_);
    handler_->set_web_ui(&web_ui_);
  }

  void VerifyProfileInfo(const base::Value* call_argument,
                         [[maybe_unused]] int expected_icon_size = 40) {
    ASSERT_TRUE(call_argument->is_dict());
    const base::DictValue& dict = call_argument->GetDict();

    const std::string* name = dict.FindString("name");
    const std::string* icon_url = dict.FindString("iconUrl");
    ASSERT_TRUE(name);
    ASSERT_TRUE(icon_url);

#if BUILDFLAG(IS_CHROMEOS)
    EXPECT_EQ(fake_id, *name);
    EXPECT_FALSE(icon_url->empty());
#else
    EXPECT_EQ("Profile 1", *name);

    std::string mime, charset, data;
    EXPECT_TRUE(net::DataURL::Parse(GURL(*icon_url), &mime, &charset, &data));

    EXPECT_EQ("image/png", mime);
    SkBitmap bitmap = gfx::PNGCodec::Decode(base::as_byte_span(data));
    EXPECT_FALSE(bitmap.isNull());
    EXPECT_EQ(expected_icon_size, bitmap.width());
    EXPECT_EQ(expected_icon_size, bitmap.height());
#endif
  }

  content::TestWebUI* web_ui() { return &web_ui_; }
  Profile* profile() const { return profile_; }
  TestProfileInfoHandler* handler() const { return handler_.get(); }

  void VerifyGetProfileInfoResponse(
      [[maybe_unused]] int expected_icon_size = 40) {
    ASSERT_EQ(1U, web_ui()->call_data().size());

    const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
    EXPECT_EQ("cr.webUIResponse", data.function_name());

    ASSERT_TRUE(data.arg1()->is_string());
    EXPECT_EQ("get-profile-info-callback-id", data.arg1()->GetString());

    ASSERT_TRUE(data.arg2()->is_bool());
    EXPECT_TRUE(data.arg2()->GetBool());

    VerifyProfileInfo(data.arg3(), expected_icon_size);
  }

 protected:
  explicit ProfileInfoHandlerTest(
      [[maybe_unused]] bool enable_settings_refresh_2026)
      : profile_manager_(TestingBrowserProcess::GetGlobal()),
        profile_(nullptr) {
#if !BUILDFLAG(IS_CHROMEOS)
    if (enable_settings_refresh_2026) {
      scoped_feature_list_.InitWithFeatures(
          {features::kWebuiRefresh2026, features::kSettingsRefresh2026}, {});
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          features::kSettingsRefresh2026);
    }
#endif
    task_environment_ = std::make_unique<content::BrowserTaskEnvironment>();
  }

 private:
#if !BUILDFLAG(IS_CHROMEOS)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif
  std::unique_ptr<content::BrowserTaskEnvironment> task_environment_;
  TestingProfileManager profile_manager_;
  content::TestWebUI web_ui_;

#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<user_manager::ScopedUserManager> user_manager_enabler_;
#endif

  raw_ptr<Profile> profile_;
  std::unique_ptr<TestProfileInfoHandler> handler_;
};

#if !BUILDFLAG(IS_CHROMEOS)
class ProfileInfoHandlerSettingsRefresh2026Test
    : public ProfileInfoHandlerTest {
 public:
  ProfileInfoHandlerSettingsRefresh2026Test()
      : ProfileInfoHandlerTest(/*enable_settings_refresh_2026=*/true) {}
};
#endif

TEST_F(ProfileInfoHandlerTest, GetProfileInfo) {
  base::ListValue list_args;
  list_args.Append("get-profile-info-callback-id");
  handler()->HandleGetProfileInfo(list_args);

  VerifyGetProfileInfoResponse();
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ProfileInfoHandlerSettingsRefresh2026Test, GetProfileInfo) {
  base::ListValue list_args;
  list_args.Append("get-profile-info-callback-id");
  handler()->HandleGetProfileInfo(list_args);

  VerifyGetProfileInfoResponse(/*expected_icon_size=*/104);
}
#endif

TEST_F(ProfileInfoHandlerTest, PushProfileInfo) {
  handler()->AllowJavascript();

  handler()->OnProfileAvatarChanged(base::FilePath());

  EXPECT_EQ(1U, web_ui()->call_data().size());

  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", data.function_name());

  ASSERT_TRUE(data.arg1()->is_string());
  EXPECT_EQ(ProfileInfoHandler::kProfileInfoChangedEventName,
            data.arg1()->GetString());

  VerifyProfileInfo(data.arg2());
}

TEST_F(ProfileInfoHandlerTest, PushProfileInfoHighResAvatar) {
  handler()->AllowJavascript();

  handler()->OnProfileHighResAvatarLoaded(
      base::FilePath(FILE_PATH_LITERAL("other_profile")));
  EXPECT_TRUE(web_ui()->call_data().empty());

  handler()->OnProfileHighResAvatarLoaded(profile()->GetPath());
  ASSERT_EQ(1U, web_ui()->call_data().size());

  const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", data.function_name());
  ASSERT_TRUE(data.arg1()->is_string());
  EXPECT_EQ(ProfileInfoHandler::kProfileInfoChangedEventName,
            data.arg1()->GetString());
  VerifyProfileInfo(data.arg2());
}

}  // namespace settings
