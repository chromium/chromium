// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/profiles/profile_picker_flow_delegate.h"

#include <memory>
#include <optional>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/not_fatal_until.h"
#include "base/test/gtest_util.h"
#include "base/test/mock_callback.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"

namespace {

class StubProfilePickerFlowDelegate : public ProfilePickerFlowDelegate {
 public:
  void PickProfile(
      const base::FilePath& profile_path,
      ProfilePicker::ProfilePickingArgs args,
      base::OnceCallback<void(bool)> pick_profile_complete_callback) override {}
};

class ProfilePickerFlowDelegateTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
};

TEST_F(ProfilePickerFlowDelegateTest, ScopedBindingLifecycle) {
  StubProfilePickerFlowDelegate delegate;

  EXPECT_EQ(ProfilePickerFlowDelegate::FromWebContents(nullptr), nullptr);

  // Detaching when `ScopedBinding` is destroyed before `WebContents`.
  std::unique_ptr<content::WebContents> contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  ASSERT_EQ(ProfilePickerFlowDelegate::FromWebContents(contents.get()),
            nullptr);
  {
    ProfilePickerFlowDelegate::ScopedBinding binding(contents.get(), &delegate);
    ASSERT_EQ(ProfilePickerFlowDelegate::FromWebContents(contents.get()),
              &delegate);
  }
  EXPECT_EQ(ProfilePickerFlowDelegate::FromWebContents(contents.get()),
            nullptr);

  // Detaching safely when `WebContents` is destroyed before `ScopedBinding`.
  std::optional<ProfilePickerFlowDelegate::ScopedBinding> binding;
  {
    std::unique_ptr<content::WebContents> short_lived =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    binding.emplace(short_lived.get(), &delegate);
    ASSERT_EQ(ProfilePickerFlowDelegate::FromWebContents(short_lived.get()),
              &delegate);
  }
  binding.reset();
}

TEST_F(ProfilePickerFlowDelegateTest, ScopedBindingEnforcesNonNullAndUnique) {
  StubProfilePickerFlowDelegate delegate;
  std::unique_ptr<content::WebContents> contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);

  EXPECT_CHECK_DEATH(
      ProfilePickerFlowDelegate::ScopedBinding(nullptr, &delegate));
  EXPECT_CHECK_DEATH(
      ProfilePickerFlowDelegate::ScopedBinding(contents.get(), nullptr));

  ProfilePickerFlowDelegate::ScopedBinding binding(contents.get(), &delegate);
  EXPECT_CHECK_DEATH(
      ProfilePickerFlowDelegate::ScopedBinding(contents.get(), &delegate));
}

TEST_F(ProfilePickerFlowDelegateTest, DefaultClassicOnlyMethodsHitNotReached) {
  StubProfilePickerFlowDelegate delegate;

  EXPECT_NOTREACHED_DEATH(
      delegate.SwitchToSignIn(SK_ColorBLUE, base::OnceCallback<void(bool)>()),
      base::NotFatalUntil::M165, UNTIL_THEN({
        base::MockCallback<base::OnceCallback<void(bool)>> callback;
        EXPECT_CALL(callback, Run(false));
        delegate.SwitchToSignIn(SK_ColorBLUE, callback.Get());

        // Null callback is also safe while non-fatal.
        delegate.SwitchToSignIn(SK_ColorBLUE, base::OnceCallback<void(bool)>());
      }));

  EXPECT_NOTREACHED_DEATH(
      delegate.SwitchToReauth(
          &profile_, base::OnceCallback<void(bool)>(),
          base::OnceCallback<void(const ForceSigninUIError&)>()),
      base::NotFatalUntil::M165, UNTIL_THEN({
        base::MockCallback<base::OnceCallback<void(bool)>> switch_callback;
        base::MockCallback<base::OnceCallback<void(const ForceSigninUIError&)>>
            error_callback;
        EXPECT_CALL(switch_callback, Run(false));
        EXPECT_CALL(error_callback, Run).Times(0);
        delegate.SwitchToReauth(&profile_, switch_callback.Get(),
                                error_callback.Get());
      }));

  EXPECT_NOTREACHED_DEATH(
      delegate.SwitchToSignedOutPostIdentityFlow(SK_ColorGREEN),
      base::NotFatalUntil::M165, UNTIL_THEN({
        delegate.SwitchToSignedOutPostIdentityFlow(SK_ColorGREEN);
      }));

  EXPECT_NOTREACHED_DEATH(delegate.CancelSignInFlow(),
                          base::NotFatalUntil::M165,
                          UNTIL_THEN({ delegate.CancelSignInFlow(); }));

  EXPECT_NOTREACHED_DEATH(delegate.ConfirmProfileSwitchToLockedProfile(
                              base::FilePath(FILE_PATH_LITERAL("ignored"))),
                          base::NotFatalUntil::M165, UNTIL_THEN({
                            delegate.ConfirmProfileSwitchToLockedProfile(
                                base::FilePath(FILE_PATH_LITERAL("ignored")));
                          }));
}

}  // namespace
