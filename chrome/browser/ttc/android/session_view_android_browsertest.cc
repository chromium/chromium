// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/android/session_view_android.h"

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "base/android/jni_android.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/browser/ttc/core/ttc_core_browser_test_base.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "components/actor/core/actor_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/view_android.h"
#include "ui/gfx/geometry/point.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ttc/android/jni_headers/TtcPointerMark_jni.h"

namespace ttc {
namespace {

// Starts to keep track of the pointer marks that are shown. The marks in a view
// cannot be listed otherwise.
void TrackPointerMarks() {
  Java_TtcPointerMark_trackRingsForTesting(
      base::android::AttachCurrentThread());
}

// Returns the centers of the pointer marks shown in the view that holds
// `contents` since TrackPointerMarks(), in that view's pixels.
std::vector<gfx::Point> GetPointerMarkCenters(content::WebContents& contents) {
  const std::vector<int32_t> xy = Java_TtcPointerMark_getRingCentersForTesting(
      base::android::AttachCurrentThread(),
      contents.GetNativeView()->GetContainerView());
  std::vector<gfx::Point> centers;
  for (size_t i = 0; i + 1 < xy.size(); i += 2) {
    centers.emplace_back(xy[i], xy[i + 1]);
  }
  return centers;
}

class SessionViewAndroidBrowserTest : public TtcCoreBrowserTestBase {
 protected:
  // Starts a session and waits for its voice to be focused on the active tab.
  testing::AssertionResult StartSession() {
    ttc_service().StartSession();
    if (!controller()) {
      return testing::AssertionFailure() << "the session did not start";
    }
    if (!base::test::RunUntil([&]() {
          return controller()->GetVoiceFocusedWebContents() == web_contents();
        })) {
      return testing::AssertionFailure()
             << "the session's voice did not focus on the active tab";
    }
    return testing::AssertionSuccess();
  }

  // The session's controller, or null if there is no session.
  SessionControllerImpl* controller() {
    return static_cast<SessionControllerImpl*>(
        ttc_service().session_controller());
  }

  // Returns where the mark for `point` belongs in the view that holds the
  // active tab's contents, in that view's pixels. This takes the scale and the
  // offsets from that view, as the session's view should. The arithmetic has a
  // unit test of its own.
  gfx::Point CenterInContainer(const gfx::Point& point) {
    ui::ViewAndroid* view = web_contents()->GetNativeView();
    return PointerMarkCenterInContainer(point, view->GetDipScale(),
                                        view->content_offset_x(),
                                        view->content_offset());
  }
};

// Where the user is taken to be pointing is not marked on the page unless that
// is turned on.
IN_PROC_BROWSER_TEST_F(SessionViewAndroidBrowserTest, NoPointerMarksByDefault) {
  ASSERT_TRUE(StartSession());
  TrackPointerMarks();

  const gfx::Point points[] = {gfx::Point(30, 18)};
  controller()->NotifyPointerLocationsReported(points);
  EXPECT_THAT(GetPointerMarkCenters(*web_contents()), testing::IsEmpty());
}

class SessionViewAndroidPointerMarkBrowserTest
    : public SessionViewAndroidBrowserTest {
 public:
  SessionViewAndroidPointerMarkBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        actor::kActorGetPointerTool, {{"show_mark", "true"}});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Each point reported gets a mark in the view that holds the session's
// contents, and so does each point of a later report.
IN_PROC_BROWSER_TEST_F(SessionViewAndroidPointerMarkBrowserTest,
                       MarksReportedPointerLocations) {
  ASSERT_TRUE(StartSession());
  TrackPointerMarks();

  const gfx::Point first[] = {gfx::Point(30, 18), gfx::Point(60, 40)};
  controller()->NotifyPointerLocationsReported(first);
  EXPECT_THAT(GetPointerMarkCenters(*web_contents()),
              testing::ElementsAre(CenterInContainer(first[0]),
                                   CenterInContainer(first[1])));

  const gfx::Point second[] = {gfx::Point(90, 60)};
  controller()->NotifyPointerLocationsReported(second);
  EXPECT_THAT(GetPointerMarkCenters(*web_contents()),
              testing::ElementsAre(CenterInContainer(first[0]),
                                   CenterInContainer(first[1]),
                                   CenterInContainer(second[0])));
}

// A session whose voice is focused on no contents marks nothing, not even in
// the active tab: the points are not relative to that tab's contents.
IN_PROC_BROWSER_TEST_F(SessionViewAndroidPointerMarkBrowserTest,
                       NoMarksWithoutVoiceFocusedContents) {
  FakeSessionViewDelegate delegate;
  delegate.set_profile(profile());
  SessionViewAndroid view(delegate);
  TrackPointerMarks();

  const gfx::Point points[] = {gfx::Point(30, 18)};
  view.OnPointerLocationsReported(points);
  EXPECT_THAT(GetPointerMarkCenters(*web_contents()), testing::IsEmpty());
}

}  // namespace
}  // namespace ttc
