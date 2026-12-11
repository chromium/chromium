// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/interaction/element_tracker_android.h"

#include <optional>
#include <string>
#include <string_view>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/element_tracker_android_test_proxy.h"
#include "ui/base/interaction/expect_call_in_scope.h"
#include "ui/base/interaction/tracked_element_android.h"

namespace ui::test {

namespace {
constexpr ElementContext kTestContext =
    ElementContext::CreateFakeContextForTesting(1);
constexpr ElementContext kTestContext2 =
    ElementContext::CreateFakeContextForTesting(2);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestId1);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestId2);
DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kTestEvent1);
constexpr std::string_view kSecondaryId1 = "secondary:1";
constexpr std::string_view kSecondaryId2 = "secondary:2";
constexpr std::string_view kSecondaryId3 = "secondary:3";
constexpr std::string_view kSecondaryId4 = "secondary:4";
}  // namespace

class ElementTrackerAndroidTest : public testing::Test {
 public:
  void SetUp() override {
    proxy_handle_ =
        ElementTrackerAndroid::GetInstance()->SetProxyForTesting(proxy_);
  }

  void TearDown() override { proxy_handle_.RunAndReset(); }

 protected:
  ElementTrackerAndroidTestProxy proxy_;
  ElementTrackerAndroid::ScopedDelegateHandle proxy_handle_;
};

TEST_F(ElementTrackerAndroidTest, StartsWithNoElements) {
  EXPECT_TRUE(
      ElementTracker::GetElementTracker()->GetAllElementsForTesting().empty());

  // Check that other functions return values as expected.
  EXPECT_EQ(nullptr, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                         kTestId1, kTestContext, std::string(kSecondaryId1)));
  EXPECT_EQ(nullptr, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                         kTestId1, kTestContext, std::nullopt));
  EXPECT_EQ(nullptr,
            ElementTrackerAndroid::GetInstance()->GetFirstMatchingElement(
                kTestId1, kTestContext, false));
  EXPECT_EQ(nullptr,
            ElementTrackerAndroid::GetInstance()->GetFirstMatchingElement(
                kTestId1, kTestContext, true));
  EXPECT_EQ(
      nullptr,
      ElementTrackerAndroid::GetInstance()->GetFirstMatchingElementInAnyContext(
          kTestId1, false));
  EXPECT_EQ(
      nullptr,
      ElementTrackerAndroid::GetInstance()->GetFirstMatchingElementInAnyContext(
          kTestId1, true));
  EXPECT_THAT(ElementTrackerAndroid::GetInstance()->GetAllMatchingElements(
                  kTestId1, kTestContext, true),
              testing::ElementsAre());
  EXPECT_THAT(ElementTrackerAndroid::GetInstance()->GetAllMatchingElements(
                  kTestId1, kTestContext, false),
              testing::ElementsAre());
}

TEST_F(ElementTrackerAndroidTest, RegisterNonVisible) {
  proxy_.OnElementRegistered(kTestId1, kSecondaryId1, kTestContext, false);
  // Not present in the global tracker.
  EXPECT_TRUE(
      ElementTracker::GetElementTracker()->GetAllElementsForTesting().empty());
  // Is present in the android-specific tracker.
  TrackedElementAndroid* const el =
      ElementTrackerAndroid::GetInstance()->GetUniqueElement(
          kTestId1, kTestContext, std::string(kSecondaryId1));
  ASSERT_NE(nullptr, el);
  EXPECT_EQ(kTestId1, el->identifier());
  EXPECT_EQ(kSecondaryId1, el->GetSecondaryIdentifier());
  EXPECT_EQ(kTestContext, el->context());
  EXPECT_FALSE(el->visible());

  // Check that other functions return values as expected.
  EXPECT_EQ(el, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                    kTestId1, kTestContext, std::string(kSecondaryId1)));
  EXPECT_EQ(el, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                    kTestId1, kTestContext, std::nullopt));
  EXPECT_EQ(nullptr, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                         kTestId1, kTestContext2, std::nullopt));
  EXPECT_EQ(nullptr, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                         kTestId1, kTestContext, std::nullopt, true));
  EXPECT_EQ(el, ElementTrackerAndroid::GetInstance()->GetFirstMatchingElement(
                    kTestId1, kTestContext, false));
  EXPECT_EQ(nullptr,
            ElementTrackerAndroid::GetInstance()->GetFirstMatchingElement(
                kTestId1, kTestContext, true));
  EXPECT_EQ(
      el,
      ElementTrackerAndroid::GetInstance()->GetFirstMatchingElementInAnyContext(
          kTestId1, false));
  EXPECT_EQ(
      nullptr,
      ElementTrackerAndroid::GetInstance()->GetFirstMatchingElementInAnyContext(
          kTestId1, true));
  EXPECT_THAT(ElementTrackerAndroid::GetInstance()->GetAllMatchingElements(
                  kTestId1, kTestContext, true),
              testing::ElementsAre());
  EXPECT_THAT(ElementTrackerAndroid::GetInstance()->GetAllMatchingElements(
                  kTestId1, kTestContext, false),
              testing::ElementsAre(el));
  EXPECT_THAT(
      ElementTrackerAndroid::GetInstance()->GetAllMatchingElementsInAnyContext(
          kTestId1, true),
      testing::ElementsAre());
  EXPECT_THAT(
      ElementTrackerAndroid::GetInstance()->GetAllMatchingElementsInAnyContext(
          kTestId1, false),
      testing::ElementsAre(el));
}

TEST_F(ElementTrackerAndroidTest, RegisterVisible) {
  proxy_.OnElementRegistered(kTestId1, kSecondaryId1, kTestContext, true);
  // Is present in the android-specific tracker.
  TrackedElementAndroid* const el =
      ElementTrackerAndroid::GetInstance()->GetUniqueElement(
          kTestId1, kTestContext, std::string(kSecondaryId1));
  ASSERT_NE(nullptr, el);
  // Present in the global tracker.
  EXPECT_THAT(ElementTracker::GetElementTracker()->GetAllElementsForTesting(),
              testing::ElementsAre(el));
  EXPECT_EQ(kTestId1, el->identifier());
  EXPECT_EQ(kSecondaryId1, el->GetSecondaryIdentifier());
  EXPECT_EQ(kTestContext, el->context());
  EXPECT_TRUE(el->visible());

  // Check that other functions return values as expected.
  EXPECT_EQ(el, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                    kTestId1, kTestContext, std::string(kSecondaryId1)));
  EXPECT_EQ(el, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                    kTestId1, kTestContext, std::nullopt));
  EXPECT_EQ(el, ElementTrackerAndroid::GetInstance()->GetFirstMatchingElement(
                    kTestId1, kTestContext, false));
  EXPECT_EQ(el, ElementTrackerAndroid::GetInstance()->GetFirstMatchingElement(
                    kTestId1, kTestContext, true));
  EXPECT_EQ(
      el,
      ElementTrackerAndroid::GetInstance()->GetFirstMatchingElementInAnyContext(
          kTestId1, false));
  EXPECT_EQ(
      el,
      ElementTrackerAndroid::GetInstance()->GetFirstMatchingElementInAnyContext(
          kTestId1, true));
  EXPECT_THAT(ElementTrackerAndroid::GetInstance()->GetAllMatchingElements(
                  kTestId1, kTestContext, true),
              testing::ElementsAre(el));
  EXPECT_THAT(ElementTrackerAndroid::GetInstance()->GetAllMatchingElements(
                  kTestId1, kTestContext, false),
              testing::ElementsAre(el));
  EXPECT_THAT(
      ElementTrackerAndroid::GetInstance()->GetAllMatchingElementsInAnyContext(
          kTestId1, true),
      testing::ElementsAre(el));
  EXPECT_THAT(
      ElementTrackerAndroid::GetInstance()->GetAllMatchingElementsInAnyContext(
          kTestId1, false),
      testing::ElementsAre(el));
}

TEST_F(ElementTrackerAndroidTest, VisibilityChanges) {
  proxy_.OnElementRegistered(kTestId1, kSecondaryId1, kTestContext, false);
  TrackedElementAndroid* el =
      ElementTrackerAndroid::GetInstance()->GetUniqueElement(
          kTestId1, kTestContext, std::string(kSecondaryId1));
  EXPECT_EQ(nullptr, ElementTracker::GetElementTracker()->GetUniqueElement(
                         kTestId1, kTestContext));
  proxy_.OnElementVisibilityChanged(kTestId1, kSecondaryId1, true);
  EXPECT_EQ(el, ElementTracker::GetElementTracker()->GetUniqueElement(
                    kTestId1, kTestContext));
  proxy_.OnElementVisibilityChanged(kTestId1, kSecondaryId1, false);
  EXPECT_EQ(nullptr, ElementTracker::GetElementTracker()->GetUniqueElement(
                         kTestId1, kTestContext));
  proxy_.OnElementVisibilityChanged(kTestId1, kSecondaryId1, true);
  EXPECT_EQ(el, ElementTracker::GetElementTracker()->GetUniqueElement(
                    kTestId1, kTestContext));

  // If the element is unregistered while visible it should become not-visible
  // in `ElementTracker`.
  el = nullptr;
  proxy_.OnElementUnregistered(kTestId1, kSecondaryId1);
  EXPECT_EQ(nullptr, ElementTracker::GetElementTracker()->GetUniqueElement(
                         kTestId1, kTestContext));
  EXPECT_EQ(nullptr, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                         kTestId1, kTestContext, std::nullopt));
}

TEST_F(ElementTrackerAndroidTest, Activate) {
  UNCALLED_MOCK_CALLBACK(ElementTracker::Callback, activated);
  proxy_.OnElementRegistered(kTestId1, kSecondaryId1, kTestContext, true);
  TrackedElementAndroid* const el =
      ElementTrackerAndroid::GetInstance()->GetUniqueElement(
          kTestId1, kTestContext, std::string(kSecondaryId1));
  auto sub = ElementTracker::GetElementTracker()->AddElementActivatedCallback(
      kTestId1, kTestContext, activated.Get());
  EXPECT_CALL_IN_SCOPE(activated, Run(el),
                       proxy_.OnElementActivated(kTestId1, kSecondaryId1));
}

TEST_F(ElementTrackerAndroidTest, CustomEvent) {
  UNCALLED_MOCK_CALLBACK(ElementTracker::Callback, event);
  proxy_.OnElementRegistered(kTestId1, kSecondaryId1, kTestContext, true);
  TrackedElementAndroid* const el =
      ElementTrackerAndroid::GetInstance()->GetUniqueElement(
          kTestId1, kTestContext, std::string(kSecondaryId1));
  auto sub = ElementTracker::GetElementTracker()->AddCustomEventCallback(
      kTestEvent1, kTestContext, event.Get());
  EXPECT_CALL_IN_SCOPE(
      event, Run(el),
      proxy_.OnCustomEvent(kTestId1, kSecondaryId1, kTestEvent1));
}

TEST_F(ElementTrackerAndroidTest, GetBounds) {
  proxy_.OnElementRegistered(kTestId1, kSecondaryId1, kTestContext, true);
  TrackedElementAndroid* const el =
      ElementTrackerAndroid::GetInstance()->GetUniqueElement(
          kTestId1, kTestContext, std::string(kSecondaryId1));
  constexpr gfx::Rect kRect(3, 7, 11, 13);
  proxy_.set_screen_bounds(kTestId1, std::string(kSecondaryId1), kRect);
  EXPECT_EQ(kRect, el->GetScreenBounds());
}

TEST_F(ElementTrackerAndroidTest, MultiElementMultiContext) {
  proxy_.OnElementRegistered(kTestId1, kSecondaryId1, kTestContext, true);
  TrackedElementAndroid* const el1 =
      ElementTrackerAndroid::GetInstance()->GetUniqueElement(
          kTestId1, kTestContext, std::string(kSecondaryId1));

  proxy_.OnElementRegistered(kTestId2, kSecondaryId2, kTestContext, true);
  TrackedElementAndroid* const el2 =
      ElementTrackerAndroid::GetInstance()->GetUniqueElement(
          kTestId2, kTestContext, std::string(kSecondaryId2));

  proxy_.OnElementRegistered(kTestId1, kSecondaryId3, kTestContext2, true);
  TrackedElementAndroid* const el3 =
      ElementTrackerAndroid::GetInstance()->GetUniqueElement(
          kTestId1, kTestContext2, std::string(kSecondaryId3));

  proxy_.OnElementRegistered(kTestId2, kSecondaryId4, kTestContext2, true);
  TrackedElementAndroid* const el4 =
      ElementTrackerAndroid::GetInstance()->GetUniqueElement(
          kTestId2, kTestContext2, std::string(kSecondaryId4));

  ASSERT_NE(nullptr, el1);
  ASSERT_NE(nullptr, el2);
  ASSERT_NE(nullptr, el3);
  ASSERT_NE(nullptr, el4);
  EXPECT_TRUE(el1->visible());
  EXPECT_EQ(kTestId1, el1->identifier());
  EXPECT_EQ(kTestContext, el1->context());
  EXPECT_EQ(kSecondaryId1, el1->GetSecondaryIdentifier());
  EXPECT_TRUE(el2->visible());
  EXPECT_EQ(kTestId2, el2->identifier());
  EXPECT_EQ(kTestContext, el2->context());
  EXPECT_EQ(kSecondaryId2, el2->GetSecondaryIdentifier());
  EXPECT_TRUE(el3->visible());
  EXPECT_EQ(kTestId1, el3->identifier());
  EXPECT_EQ(kTestContext2, el3->context());
  EXPECT_EQ(kSecondaryId3, el3->GetSecondaryIdentifier());
  EXPECT_TRUE(el4->visible());
  EXPECT_EQ(kTestId2, el4->identifier());
  EXPECT_EQ(kTestContext2, el4->context());
  EXPECT_EQ(kSecondaryId4, el4->GetSecondaryIdentifier());

  EXPECT_EQ(el1, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                     kTestId1, kTestContext, std::string(kSecondaryId1)));
  EXPECT_EQ(el2, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                     kTestId2, kTestContext, std::string(kSecondaryId2)));
  EXPECT_EQ(el3, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                     kTestId1, kTestContext2, std::string(kSecondaryId3)));
  EXPECT_EQ(el4, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                     kTestId2, kTestContext2, std::string(kSecondaryId4)));

  EXPECT_EQ(el1, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                     kTestId1, kTestContext, std::nullopt));
  EXPECT_EQ(el2, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                     kTestId2, kTestContext, std::nullopt));
  EXPECT_EQ(el3, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                     kTestId1, kTestContext2, std::nullopt));
  EXPECT_EQ(el4, ElementTrackerAndroid::GetInstance()->GetUniqueElement(
                     kTestId2, kTestContext2, std::nullopt));

  EXPECT_EQ(el1, ElementTrackerAndroid::GetInstance()->GetFirstMatchingElement(
                     kTestId1, kTestContext));
  EXPECT_EQ(el2, ElementTrackerAndroid::GetInstance()->GetFirstMatchingElement(
                     kTestId2, kTestContext));
  EXPECT_EQ(el3, ElementTrackerAndroid::GetInstance()->GetFirstMatchingElement(
                     kTestId1, kTestContext2));
  EXPECT_EQ(el4, ElementTrackerAndroid::GetInstance()->GetFirstMatchingElement(
                     kTestId2, kTestContext2));

  EXPECT_THAT(
      ElementTrackerAndroid::GetInstance()->GetAllMatchingElementsInAnyContext(
          kTestId1),
      testing::UnorderedElementsAre(el1, el3));
  EXPECT_THAT(
      ElementTrackerAndroid::GetInstance()->GetAllMatchingElementsInAnyContext(
          kTestId2),
      testing::UnorderedElementsAre(el2, el4));
}

}  // namespace ui::test
