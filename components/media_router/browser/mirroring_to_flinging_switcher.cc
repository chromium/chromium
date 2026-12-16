// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/media_router/browser/mirroring_to_flinging_switcher.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "components/media_router/browser/media_router.h"
#include "components/media_router/browser/media_router_factory.h"
#include "components/media_router/browser/presentation/web_contents_presentation_manager.h"
#include "components/media_router/common/media_source.h"
#include "components/media_router/common/providers/cast/cast_media_source.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/presentation_request.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace media_router {

namespace {

// Returns the default presentation request for `web_contents` if
// `frame_tree_node_id` is its primary main frame and the request is from the
// main frame's last committed, non-opaque origin. Otherwise, returns nullptr.
// The returned pointer is only valid until the default presentation request
// changes.
const content::PresentationRequest* GetDefaultPresentationRequest(
    content::WebContents* web_contents,
    content::FrameTreeNodeId frame_tree_node_id) {
  content::RenderFrameHost* primary_main_frame =
      web_contents->GetPrimaryMainFrame();
  if (!primary_main_frame ||
      primary_main_frame->GetFrameTreeNodeId() != frame_tree_node_id) {
    return nullptr;
  }
  const url::Origin& main_frame_origin =
      primary_main_frame->GetLastCommittedOrigin();
  if (main_frame_origin.opaque()) {
    return nullptr;
  }

  base::WeakPtr<WebContentsPresentationManager> presentation_manager =
      WebContentsPresentationManager::Get(web_contents);
  if (!presentation_manager ||
      !presentation_manager->HasDefaultPresentationRequest()) {
    return nullptr;
  }
  const content::PresentationRequest& default_request =
      presentation_manager->GetDefaultPresentationRequest();
  if (default_request.frame_origin != main_frame_origin) {
    return nullptr;
  }
  return &default_request;
}

// Parses `source` as a non-streaming Cast presentation URL with at least one
// Cast app ID. Returns nullptr for any other source.
std::unique_ptr<CastMediaSource> ParseFlingableCastSource(
    const MediaSource& source) {
  if (!source.IsCastPresentationUrl()) {
    return nullptr;
  }
  std::unique_ptr<CastMediaSource> cast_source =
      CastMediaSource::FromMediaSource(source);
  if (!cast_source || cast_source->ContainsStreamingApp() ||
      cast_source->GetAppIds().empty()) {
    return nullptr;
  }
  return cast_source;
}

// Returns true if `source_id` is a non-streaming Cast presentation URL whose
// Cast app IDs all appear in the non-streaming Cast presentation URLs of
// `default_request`.
bool IsSourceAllowedByDefaultRequest(
    const MediaSource::Id& source_id,
    const content::PresentationRequest& default_request) {
  std::unique_ptr<CastMediaSource> cast_source =
      ParseFlingableCastSource(MediaSource(source_id));
  if (!cast_source) {
    return false;
  }

  base::flat_set<std::string> default_app_ids;
  for (const GURL& default_url : default_request.presentation_urls) {
    if (std::unique_ptr<CastMediaSource> default_cast_source =
            ParseFlingableCastSource(
                MediaSource::ForPresentationUrl(default_url))) {
      for (const std::string& app_id : default_cast_source->GetAppIds()) {
        default_app_ids.insert(app_id);
      }
    }
  }

  return std::ranges::all_of(cast_source->GetAppIds(),
                             [&default_app_ids](const std::string& app_id) {
                               return default_app_ids.contains(app_id);
                             });
}

}  // namespace

bool CanSwitchMirroringToFlinging(const MediaSource::Id& source_id,
                                  const url::Origin& origin,
                                  content::FrameTreeNodeId frame_tree_node_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  if (!frame_tree_node_id || origin.opaque()) {
    return false;
  }

  content::WebContents* web_contents =
      content::WebContents::FromFrameTreeNodeId(frame_tree_node_id);
  if (!web_contents) {
    return false;
  }

  const content::PresentationRequest* default_request =
      GetDefaultPresentationRequest(web_contents, frame_tree_node_id);
  return default_request && default_request->frame_origin == origin &&
         IsSourceAllowedByDefaultRequest(source_id, *default_request);
}

void SwitchToFlingingIfPossible(content::FrameTreeNodeId frame_tree_node_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  auto* web_contents =
      content::WebContents::FromFrameTreeNodeId(frame_tree_node_id);
  if (!web_contents) {
    return;
  }

  const content::PresentationRequest* presentation_request =
      GetDefaultPresentationRequest(web_contents, frame_tree_node_id);
  if (!presentation_request) {
    return;
  }

  // Every flingable Cast URL in the default request is trivially allowed by
  // that same request, so pick the first one.
  MediaSource::Id source_id;
  for (const GURL& url : presentation_request->presentation_urls) {
    const MediaSource candidate = MediaSource::ForPresentationUrl(url);
    if (ParseFlingableCastSource(candidate)) {
      source_id = candidate.id();
      break;
    }
  }
  if (source_id.empty()) {
    return;
  }

  auto* media_router = MediaRouterFactory::GetApiForBrowserContextIfExists(
      web_contents->GetBrowserContext());
  if (!media_router) {
    return;
  }

  media_router->JoinRoute(
      source_id, kAutoJoinPresentationId, presentation_request->frame_origin,
      web_contents,
      base::BindOnce(&WebContentsPresentationManager::OnPresentationResponse,
                     WebContentsPresentationManager::Get(web_contents),
                     *presentation_request),
      base::TimeDelta());
}

}  // namespace media_router
