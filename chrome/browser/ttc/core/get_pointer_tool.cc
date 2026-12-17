// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/get_pointer_tool.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/to_vector.h"
#include "base/json/json_writer.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_request.h"
#include "chrome/browser/ttc/core/pointer_tracker.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/session_journal_impl.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "ui/gfx/geometry/point.h"

namespace ttc {

namespace {

// The points that a response of get_pointer tells the model about.
struct ResponsePoints {
  std::vector<gfx::Point> points;
  // What the most recent point comes from: a spoken word, a press, a dwell or
  // a moving pointer. Null if there are no points. The points of a response
  // are all of one sort: where words were spoken, or where the pointer was.
  std::optional<GetPointerAnswerSource> source;
};

// Returns the answer source for the "kind" of a point in the result of the
// actor's get_pointer tool, which has no other kinds than these.
GetPointerAnswerSource ToGetPointerAnswerSource(std::string_view kind) {
  // TODO(crbug.com/592328064): Consider adding a dedicated kArea UMA bucket
  // to track area-gesture frequency separately from single-word captures.
  if (kind == "word" || kind == "area") {
    return GetPointerAnswerSource::kWord;
  }
  if (kind == "press") {
    return GetPointerAnswerSource::kPress;
  }
  if (kind == "dwell") {
    return GetPointerAnswerSource::kDwell;
  }
  if (kind == "moving") {
    return GetPointerAnswerSource::kMoving;
  }
  NOTREACHED();
}

ResponsePoints GetPointsInResponse(const ToolResponse& response) {
  ResponsePoints result;
  const base::ListValue* list = response.GetResult().FindList("points");
  if (!list) {
    return result;
  }
  for (const base::Value& value : *list) {
    const base::DictValue& point = value.GetDict();
    // The points are in the order the user pointed, so the source that is
    // left at the end is the most recent point's.
    const std::optional<std::string_view> kind = point.FindStr("kind");
    result.source = ToGetPointerAnswerSource(kind.value_or(std::string_view()));
    const std::optional<int> x = point.FindInt("x");
    const std::optional<int> y = point.FindInt("y");
    if (x && y) {
      result.points.emplace_back(*x, *y);
    }
  }
  return result;
}

GetPointerOutcome ToGetPointerOutcome(const ToolResponse& response) {
  if (response.Ok()) {
    // A response without an image says that the user is not pointing.
    return response.visual_content() ? GetPointerOutcome::kOk
                                     : GetPointerOutcome::kNoActivePointer;
  }
  // An error that is not one of the actor's has no code.
  if (!response.error().code) {
    return GetPointerOutcome::kOtherError;
  }
  switch (*response.error().code) {
    case actor::mojom::ActionResultCode::kUrlBlocked:
    case actor::mojom::ActionResultCode::kActionsBlockedForSiteRisk:
    case actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy:
    case actor::mojom::ActionResultCode::kActionsBlockedForScheme:
    case actor::mojom::ActionResultCode::kActionsBlockedOnErrorPage:
    case actor::mojom::ActionResultCode::kScreenshotCapturePageNotEligible:
      return GetPointerOutcome::kPageNotAllowed;
    case actor::mojom::ActionResultCode::kCrossOriginNavigation:
    case actor::mojom::ActionResultCode::kScreenshotCapturePageChanged:
      return GetPointerOutcome::kPageChanged;
    case actor::mojom::ActionResultCode::kToolTimeout:
      return GetPointerOutcome::kTimedOut;
    case actor::mojom::ActionResultCode::kScreenshotCaptureFailed:
      return GetPointerOutcome::kCaptureFailed;
    // The rest are not about the page: e.g. the tab is gone, or the user has
    // Safe Browsing off, which the actor requires.
    default:
      return GetPointerOutcome::kOtherError;
  }
}

}  // namespace

std::vector<actor::PointerLocation> ResolvePointerLocations(
    SessionControllerImpl& session_controller) {
  return base::ToVector(
      CHECK_DEREF(session_controller.pointer_tracker())
          .ResolveLocations(session_controller.user_turn_start(),
                            base::TimeTicks::Now()),
      [](const PointerTracker::Location& location) {
        return actor::PointerLocation{.point = location.point,
                                      .is_press = location.is_press,
                                      .is_dwell = location.is_dwell};
      });
}

void RecordGetPointerResponse(SessionControllerImpl& session_controller,
                              base::TimeDelta latency,
                              const ToolResponse& response) {
  const GetPointerOutcome outcome = ToGetPointerOutcome(response);
  base::UmaHistogramEnumeration("Ttc.GetPointer.Outcome", outcome);

  // The page is captured for the answer that the user is not pointing too, to
  // see whether they have selected something, so its latency counts as well.
  if (outcome == GetPointerOutcome::kOk ||
      outcome == GetPointerOutcome::kNoActivePointer) {
    base::UmaHistogramTimes("Ttc.GetPointer.TotalLatency", latency);
  }
  if (outcome == GetPointerOutcome::kOk) {
    const ResponsePoints response_points = GetPointsInResponse(response);
    // An answer with an image and no points shows what the user has selected.
    CHECK(response_points.source || response.GetResult().contains("selection"));
    base::UmaHistogramEnumeration(
        "Ttc.GetPointer.AnswerSource",
        response_points.source.value_or(GetPointerAnswerSource::kSelection));
    const std::vector<gfx::Point>& points = response_points.points;
    base::UmaHistogramExactLinear("Ttc.GetPointer.LocationCount", points.size(),
                                  10);
    const size_t image_bytes = response.visual_content()->image_data.size();
    // The journal has every tool call's name, arguments and success already.
    // This adds what the call answered with, less the image.
    session_controller.GetJournal().Log(
        "TtcGetPointer",
        actor::JournalDetailsBuilder()
            .Add("result",
                 base::WriteJson(response.GetResult()).value_or(std::string()))
            .Add("image_bytes", image_bytes)
            .Build());
    // The observers were told the points that come from words when the words
    // were heard.
    if (!points.empty() &&
        response_points.source != GetPointerAnswerSource::kWord) {
      session_controller.NotifyPointerLocationsReported(points);
    }
  }
}

}  // namespace ttc
