// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_window/internal/android/android_browser_window.h"

#include "base/files/scoped_temp_dir.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/internal/android/android_base_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/native_unit_test_support_jni/AndroidBrowserWindowNativeUnitTestSupport_jni.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/fake_profile_manager.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/core/session_id.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/base_window.h"

namespace {
using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;
}  // namespace

class AndroidBrowserWindowUnitTest : public testing::Test {
 public:
  AndroidBrowserWindowUnitTest() = default;
  ~AndroidBrowserWindowUnitTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    SetProfileManager();
    java_test_support_ = AndroidBrowserWindowNativeUnitTestSupportJni::New(
        AttachCurrentThread(), GetLastUsedProfile()->GetJavaObject());
  }

  void TearDown() override {
    // Destroy the native AndroidBrowserWindow before resetting the
    // ProfileManager. This matches the production destruction order, where
    // AndroidBrowserWindow is destroyed before its associated Profile.
    InvokeJavaResetAndDestroy();
    SetProfileManager(nullptr);
  }

  AndroidBrowserWindow* InvokeJavaGetOrCreateNativePtr() const {
    return static_cast<AndroidBrowserWindow*>(
        java_test_support_->invokeGetOrCreateNativePtr(AttachCurrentThread()));
  }

  AndroidBrowserWindow* InvokeJavaGetNativePtr() const {
    return static_cast<AndroidBrowserWindow*>(
        java_test_support_->invokeGetNativePtr(AttachCurrentThread()));
  }

  BrowserWindowInterface* InvokeJavaGetOrCreateLegacyNativePtr() const {
    return reinterpret_cast<BrowserWindowInterface*>(
        java_test_support_->invokeGetOrCreateLegacyNativePtr(
            AttachCurrentThread()));
  }

  BrowserWindowInterface* InvokeJavaGetLegacyNativePtr() const {
    return reinterpret_cast<BrowserWindowInterface*>(
        java_test_support_->invokeGetLegacyNativePtr(AttachCurrentThread()));
  }

  AndroidBaseWindow* InvokeJavaGetOrCreateNativeBaseWindowPtr() const {
    return reinterpret_cast<AndroidBaseWindow*>(
        java_test_support_->invokeGetOrCreateNativeBaseWindowPtr(
            AttachCurrentThread()));
  }

  AndroidBaseWindow* InvokeJavaGetNativeBaseWindowPtrForTesting() const {
    return reinterpret_cast<AndroidBaseWindow*>(
        java_test_support_->invokeGetNativeBaseWindowPtrForTesting(
            AttachCurrentThread()));
  }

  bool InvokeJavaIsDeleteScheduled() const {
    return java_test_support_->invokeIsDeleteScheduled(AttachCurrentThread());
  }

  void InvokeJavaResetAndDestroy() {
    java_test_support_->invokeResetAndDestroy(AttachCurrentThread());
  }

 protected:
  Profile* GetLastUsedProfile() {
    return profile_manager()->GetProfile(
        profile_manager()->GetLastUsedProfileDir());
  }

  void SetProfileManager() {
    SetProfileManager(
        std::make_unique<FakeProfileManager>(temp_dir_.GetPath()));
  }

  void SetProfileManager(std::unique_ptr<ProfileManager> profile_manager) {
    TestingBrowserProcess::GetGlobal()->SetProfileManager(
        std::move(profile_manager));
  }

 private:
  inline FakeProfileManager* profile_manager() const {
    return static_cast<FakeProfileManager*>(
        g_browser_process->profile_manager());
  }
  base::ScopedTempDir temp_dir_;
  // Necessary to use Profile and FakeProfileManager. See
  // docs/threading_and_tasks_testing.md.
  content::BrowserTaskEnvironment task_environment_;
  ScopedJavaGlobalRef<JAndroidBrowserWindowNativeUnitTestSupport>
      java_test_support_;
};

TEST_F(AndroidBrowserWindowUnitTest,
       JavaGetOrCreateNativePtrMethodReturnsSamePtr) {
  // Arrange & Act: call Java GetOrCreateNativePtr() twice.
  AndroidBrowserWindow* ptr1 = InvokeJavaGetOrCreateNativePtr();
  AndroidBrowserWindow* ptr2 = InvokeJavaGetOrCreateNativePtr();

  // Assert: the two calls should return the same non-null pointer.
  EXPECT_NE(nullptr, ptr1);
  EXPECT_NE(nullptr, ptr2);
  EXPECT_EQ(ptr1, ptr2);
}

TEST_F(AndroidBrowserWindowUnitTest, JavaGetNativePtrMethodReturnsCreatedPtr) {
  // Arrange: ensure the native pointer is created first.
  AndroidBrowserWindow* created_ptr = InvokeJavaGetOrCreateNativePtr();

  // Act: call Java getNativePtr().
  AndroidBrowserWindow* actual_ptr = InvokeJavaGetNativePtr();

  // Assert: the two pointers should be the same.
  EXPECT_EQ(created_ptr, actual_ptr);
}

TEST_F(AndroidBrowserWindowUnitTest,
       JavaLegacyNativePtrMethodsReturnAddressOfNativePtr) {
  // Arrange & Act.
  BrowserWindowInterface* legacy_ptr = InvokeJavaGetOrCreateLegacyNativePtr();

  // Assert.
  AndroidBrowserWindow* ptr = InvokeJavaGetNativePtr();
  EXPECT_NE(nullptr, ptr);
  EXPECT_EQ(ptr, legacy_ptr);
  EXPECT_EQ(ptr, InvokeJavaGetLegacyNativePtr());
}

TEST_F(AndroidBrowserWindowUnitTest,
       JavaGetLegacyNativePtrMethodReturnsNullBeforeCreation) {
  EXPECT_EQ(nullptr, InvokeJavaGetLegacyNativePtr());
}

TEST_F(AndroidBrowserWindowUnitTest,
       JavaDestroyMethodMarksWindowAsScheduledForDeletion) {
  // Arrange.
  InvokeJavaGetOrCreateNativePtr();
  EXPECT_FALSE(InvokeJavaIsDeleteScheduled());

  // Act: call Java destroy().
  InvokeJavaResetAndDestroy();
  EXPECT_TRUE(InvokeJavaIsDeleteScheduled());
}

TEST_F(AndroidBrowserWindowUnitTest,
       JavaDestroyMethodClearsBrowserWindowAndBaseWindowPtrValuesInJava) {
  // Arrange.
  InvokeJavaGetOrCreateNativePtr();
  InvokeJavaGetOrCreateNativeBaseWindowPtr();

  // Act: call Java destroy().
  InvokeJavaResetAndDestroy();

  // Assert: the native pointers on the Java side should be set to null.
  AndroidBrowserWindow* android_browser_window = InvokeJavaGetNativePtr();
  AndroidBaseWindow* android_base_window =
      InvokeJavaGetNativeBaseWindowPtrForTesting();
  EXPECT_EQ(nullptr, android_browser_window);
  EXPECT_EQ(nullptr, android_base_window);
}

TEST_F(AndroidBrowserWindowUnitTest, GetWindowReturnsAndroidBaseWindow) {
  // Arrange.
  AndroidBrowserWindow* android_browser_window =
      InvokeJavaGetOrCreateNativePtr();

  // Act.
  ui::BaseWindow* base_window = android_browser_window->GetWindow();

  // Assert.
  AndroidBaseWindow* expected_base_window =
      InvokeJavaGetNativeBaseWindowPtrForTesting();
  EXPECT_EQ(expected_base_window, base_window);
}

TEST_F(AndroidBrowserWindowUnitTest, GetSessionIDReturnsUniqueID) {
  // Arrange: create two AndroidBrowserWindow objects.
  //
  // As each Java AndroidBrowserWindowNativeUnitTestSupport owns one native
  // AndroidBrowserWindow object, we need to create two Java test support
  // objects to get two instances of AndroidBrowserWindow.
  //
  // For clarity, we don't use the test fixture's java_test_support_ field.
  Profile* profile = GetLastUsedProfile();
  ScopedJavaLocalRef<JAndroidBrowserWindowNativeUnitTestSupport>
      java_test_support1 = AndroidBrowserWindowNativeUnitTestSupportJni::New(
          AttachCurrentThread(), profile->GetJavaObject());
  ScopedJavaLocalRef<JAndroidBrowserWindowNativeUnitTestSupport>
      java_test_support2 = AndroidBrowserWindowNativeUnitTestSupportJni::New(
          AttachCurrentThread(), profile->GetJavaObject());

  BrowserWindowInterface* android_browser_window1 =
      java_test_support1->invokeGetOrCreateNativePtr(AttachCurrentThread());
  BrowserWindowInterface* android_browser_window2 =
      java_test_support2->invokeGetOrCreateNativePtr(AttachCurrentThread());

  const SessionID& session_id1 = android_browser_window1->GetSessionID();
  const SessionID& session_id2 = android_browser_window2->GetSessionID();

  EXPECT_NE(session_id1, session_id2);

  // Clean up.
  java_test_support1->invokeResetAndDestroy(AttachCurrentThread());
  java_test_support2->invokeResetAndDestroy(AttachCurrentThread());
}

TEST_F(AndroidBrowserWindowUnitTest, GetTypeReturnsBrowserWindowInterfaceType) {
  // Arrange.
  Profile* profile = GetLastUsedProfile();
  ScopedJavaLocalRef<JAndroidBrowserWindowNativeUnitTestSupport>
      java_test_support = AndroidBrowserWindowNativeUnitTestSupportJni::New(
          AttachCurrentThread(), BrowserWindowInterface::TYPE_POPUP,
          profile->GetJavaObject());
  BrowserWindowInterface* android_browser_window =
      java_test_support->invokeGetOrCreateNativePtr(AttachCurrentThread());

  // Assert.
  EXPECT_EQ(BrowserWindowInterface::TYPE_POPUP,
            android_browser_window->GetType());

  // Clean up.
  java_test_support->invokeResetAndDestroy(AttachCurrentThread());
}

TEST_F(AndroidBrowserWindowUnitTest, GetProfileReturnsCorrectProfile) {
  // Arrange.
  AndroidBrowserWindow* android_browser_window =
      InvokeJavaGetOrCreateNativePtr();
  Profile* expected_profile = GetLastUsedProfile();

  // Act.
  const Profile* actual_profile = android_browser_window->GetProfile();

  // Assert.
  EXPECT_EQ(expected_profile, actual_profile);
}

TEST_F(AndroidBrowserWindowUnitTest, NotifiesBrowserDidClose) {
  // Arrange: Ensure the native pointer is created.
  AndroidBrowserWindow* android_browser_window =
      InvokeJavaGetOrCreateNativePtr();

  bool callback_run = false;
  // Register a callback to be notified when the window closes.
  base::CallbackListSubscription subscription =
      android_browser_window->RegisterBrowserDidClose(base::BindRepeating(
          [](bool* run_flag, BrowserWindowInterface* window) {
            *run_flag = true;
          },
          base::Unretained(&callback_run)));

  EXPECT_FALSE(callback_run);

  // Act: Trigger destruction via the Java-facing API.
  InvokeJavaResetAndDestroy();

  // Assert: Verify the notification was sent.
  EXPECT_TRUE(callback_run);
}

DEFINE_JNI(AndroidBrowserWindowNativeUnitTestSupport)
