// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/historical_tab_saver.h"

#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/not_fatal_until.h"
#include "base/timer/elapsed_timer.h"
#include "base/trace_event/trace_event.h"
#include "base/uuid.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/tab/web_contents_state.h"
#include "chrome/browser/ui/android/tab_model/android_live_tab_context_wrapper.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_jni_bridge.h"
#include "chrome/common/url_constants.h"
#include "components/sessions/content/content_live_tab.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/tab_groups/android/tab_group_id_jni_conversion.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/HistoricalTabSaverImpl_jni.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace historical_tab_saver {

namespace {

int32_t ToJavaSessionId(std::optional<SessionID> id) {
  return id.value_or(SessionID::InvalidValue()).id();
}

std::vector<WebContentsStateByteBuffer> AllTabsWebContentsStateByteBuffer(
    const std::vector<ScopedJavaLocalRef<JByteBuffer>>& byte_buffers,
    const std::vector<int32_t>& saved_state_versions) {
  return base::ToVector(std::views::zip_transform(
      [](const ScopedJavaLocalRef<JByteBuffer>& buffer, int32_t version) {
        return WebContentsStateByteBuffer(buffer, version);
      },
      byte_buffers, saved_state_versions));
}

std::optional<base::Uuid> StringToUuid(
    std::u16string_view serialized_saved_tab_group_id) {
  if (serialized_saved_tab_group_id.empty()) {
    return std::nullopt;
  }
  base::Uuid uuid =
      base::Uuid::ParseCaseInsensitive(serialized_saved_tab_group_id);
  if (!uuid.is_valid()) {
    return std::nullopt;
  }
  return uuid;
}

std::vector<std::optional<base::Uuid>> StringsToUuids(
    base::span<const std::u16string> serialized_saved_tab_group_ids) {
  std::vector<std::optional<base::Uuid>> saved_tab_group_ids;
  saved_tab_group_ids.reserve(serialized_saved_tab_group_ids.size());
  for (const auto& serialized_saved_tab_group_id :
       serialized_saved_tab_group_ids) {
    saved_tab_group_ids.push_back(StringToUuid(serialized_saved_tab_group_id));
  }
  return saved_tab_group_ids;
}

std::optional<SessionID> CreateHistoricalTab(
    TabAndroid* tab_android,
    int index,
    WebContentsStateByteBuffer web_contents_state_byte_buffer) {
  if (!tab_android) {
    return std::nullopt;
  }

  auto scoped_web_contents = ScopedWebContents::CreateForTab(
      tab_android, &web_contents_state_byte_buffer);
  content::WebContents* web_contents = scoped_web_contents->web_contents();
  if (!web_contents) {
    return std::nullopt;
  }

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(
          Profile::FromBrowserContext(web_contents->GetBrowserContext()));
  if (!service) {
    return std::nullopt;
  }

  // Attach TabLookupFromWebContents when `web_contents` is a temporary restored
  // instance under kUndoableTabClosureRework so
  // `TabRestoreServiceHelper::CreateHistoricalTab()` can resolve
  // `AndroidLiveTabContext` and preserve `browser_id`, `pinned`, and
  // `extra_data` (such as `kUndoOldTabIdKey` and `glic.*`).
  bool attached_tab_lookup = false;
  if (base::FeatureList::IsEnabled(
          chrome::android::kUndoableTabClosureRework) &&
      !tabs::TabLookupFromWebContents::FromWebContents(web_contents)) {
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents,
                                                         tab_android);
    attached_tab_lookup = true;
  }

  // TODO(crbug/41496693): We should update AndroidLiveTabContext to return
  // group data for single tabs when not closing an entire group to align with
  // desktop. Right now any individual tab closure is treated as not being in a
  // group.
  std::optional<SessionID> id = service->CreateHistoricalTab(
      sessions::ContentLiveTab::GetOrCreateForWebContents(web_contents), index);
  if (attached_tab_lookup) {
    web_contents->RemoveUserData(tabs::TabLookupFromWebContents::UserDataKey());
  }
  return id;
}

std::optional<SessionID> CreateHistoricalGroup(
    TabModel* model,
    const tab_groups::TabGroupId& tab_group_id,
    const std::optional<base::Uuid> saved_tab_group_id,
    const std::u16string& group_title,
    int group_color,
    std::vector<TabAndroid*> tabs,
    std::vector<WebContentsStateByteBuffer> web_contents_state) {
  CHECK(model, base::NotFatalUntil::M161);
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(model->GetProfile());
  if (!service) {
    return std::nullopt;
  }

  base::flat_map<int, tab_groups::TabGroupId> tab_id_to_group_id;
  for (const TabAndroid* tab : tabs) {
    CHECK(tab, base::NotFatalUntil::M161);
    tab_id_to_group_id.insert(
        std::make_pair(tab->GetAndroidId(), tab_group_id));
  }

  // TODO(crbug/41496693): If we update AndroidLiveTabContext to return group
  // data for tabs it should be possible to eliminate the need for this wrapper
  // when closing an entire tab group.
  base::flat_map<tab_groups::TabGroupId, tab_groups::TabGroupVisualData>
      tab_group_visual_data = {
          {tab_group_id,
           tab_groups::TabGroupVisualData(
               group_title,
               static_cast<tab_groups::TabGroupColorId>(group_color))}};
  base::flat_map<tab_groups::TabGroupId, std::optional<base::Uuid>>
      saved_tab_group_ids = {{tab_group_id, saved_tab_group_id}};

  std::vector<raw_ptr<TabAndroid>> closed_tabs =
      base::ToVector<raw_ptr<TabAndroid>>(tabs);

  AndroidLiveTabContextCloseWrapper context(
      model, std::move(closed_tabs), std::move(tab_id_to_group_id),
      std::move(tab_group_visual_data), std::move(saved_tab_group_ids),
      std::move(web_contents_state));

  std::optional<SessionID> id =
      service->CreateHistoricalGroup(&context, tab_group_id);
  service->GroupClosed(tab_group_id);
  return id;
}

std::optional<SessionID> CreateHistoricalBulkClosure(
    TabModel* model,
    const std::vector<tab_groups::TabGroupId>& tab_group_ids,
    std::vector<std::optional<base::Uuid>> saved_tab_group_ids,
    std::vector<std::u16string> group_titles,
    std::vector<int> group_colors,
    const std::vector<std::optional<tab_groups::TabGroupId>>&
        per_tab_optional_tab_group_ids,
    std::vector<TabAndroid*> tabs,
    std::vector<WebContentsStateByteBuffer> web_contents_state) {
  CHECK(model, base::NotFatalUntil::M161);
  CHECK_EQ(tab_group_ids.size(), group_titles.size(),
           base::NotFatalUntil::M161);
  CHECK_EQ(tab_group_ids.size(), group_colors.size(),
           base::NotFatalUntil::M161);
  CHECK_EQ(tab_group_ids.size(), saved_tab_group_ids.size(),
           base::NotFatalUntil::M161);
  CHECK_EQ(per_tab_optional_tab_group_ids.size(), tabs.size(),
           base::NotFatalUntil::M161);

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(model->GetProfile());
  if (!service) {
    return std::nullopt;
  }

  // Map each tab_group::TabGroupId to corresponding data for consumption
  // downstream.
  base::flat_map<tab_groups::TabGroupId, tab_groups::TabGroupVisualData>
      tab_group_visual_data;
  base::flat_map<tab_groups::TabGroupId, std::optional<base::Uuid>>
      saved_tab_group_ids_map;

  for (size_t i = 0; i < tab_group_ids.size(); ++i) {
    const tab_groups::TabGroupId& group_id = tab_group_ids[i];

    auto saved_tab_group_id = saved_tab_group_ids[i];
    if (saved_tab_group_id) {
      saved_tab_group_ids_map.insert({group_id, saved_tab_group_id});
    }

    int color = group_colors[i];
    tab_group_visual_data[group_id] = tab_groups::TabGroupVisualData(
        std::move(group_titles[i]),
        static_cast<tab_groups::TabGroupColorId>(color));
  }

  // Map Android Tabs by ID to their new or existing native
  // tab_group::TabGroupId.
  base::flat_map<int, tab_groups::TabGroupId> tab_id_to_group_id;
  for (size_t i = 0; i < tabs.size(); ++i) {
    TabAndroid* tab = tabs[i];
    if (auto optional_tab_group_id = per_tab_optional_tab_group_ids[i]) {
      tab_id_to_group_id.insert(
          std::make_pair(tab->GetAndroidId(), *optional_tab_group_id));
    }
  }

  // This wrapper is necessary for bulk closures that don't close all tabs via
  // the bulk tab editor.
  std::vector<raw_ptr<TabAndroid>> closed_tabs =
      base::ToVector<raw_ptr<TabAndroid>>(tabs);

  AndroidLiveTabContextCloseWrapper context(
      model, std::move(closed_tabs), std::move(tab_id_to_group_id),
      std::move(tab_group_visual_data), std::move(saved_tab_group_ids_map),
      std::move(web_contents_state));
  std::optional<SessionID> id = service->BrowserClosing(&context);
  service->BrowserClosed(&context);
  return id;
}

}  // namespace

ScopedWebContents::ScopedWebContents(content::WebContents* unowned_web_contents)
    : unowned_web_contents_(unowned_web_contents),
      owned_web_contents_(nullptr) {}
ScopedWebContents::ScopedWebContents(
    std::unique_ptr<content::WebContents> owned_web_contents)
    : unowned_web_contents_(nullptr),
      owned_web_contents_(std::move(owned_web_contents)) {
  if (owned_web_contents_) {
    owned_web_contents_->SetOwnerLocationForDebug(FROM_HERE);
  }
}

ScopedWebContents::~ScopedWebContents() = default;

content::WebContents* ScopedWebContents::web_contents() const {
  return unowned_web_contents_ ? unowned_web_contents_.get()
                               : owned_web_contents_.get();
}

// static
std::unique_ptr<ScopedWebContents> ScopedWebContents::CreateForTab(
    TabAndroid* tab,
    const WebContentsStateByteBuffer* web_contents_state) {
  // Prefer an explicit valid `web_contents_state` over `tab->web_contents()` so
  // tabs with an unnavigated or discarded `WebContents` plus
  // `pendingLoadParams` restore the synthesized or appended navigation state.
  if (web_contents_state->state_version() !=
      WebContentsState::kInvalidBufferVersion) {
    auto native_contents = WebContentsState::RestoreContentsFromByteBuffer(
        tab->GetProfile(), web_contents_state, /*initially_hidden=*/true,
        /*no_renderer=*/true);
    if (native_contents) {
      return std::make_unique<ScopedWebContents>(std::move(native_contents));
    }
  }
  if (tab->web_contents()) {
    return std::make_unique<ScopedWebContents>(tab->web_contents());
  }
  // Fallback to an empty web contents in the event state restoration
  // fails. This will just not be added to the TabRestoreService.
  // This is only called on non-incognito pathways.
  CHECK(!tab->IsIncognito());

  content::WebContents::CreateParams params(tab->GetProfile());
  params.initially_hidden = true;
  params.desired_renderer_state =
      content::WebContents::CreateParams::kNoRendererProcess;
  return std::make_unique<ScopedWebContents>(
      content::WebContents::Create(params));
}

std::optional<SessionID> CreateHistoricalTabForTesting(
    TabAndroid* tab_android,
    int index,
    WebContentsStateByteBuffer web_contents_state_byte_buffer) {
  return CreateHistoricalTab(tab_android, index,
                             std::move(web_contents_state_byte_buffer));
}

// Static JNI methods.

static int32_t JNI_HistoricalTabSaverImpl_CreateHistoricalTab(
    TabAndroid* tab_android,
    int32_t index,
    JavaRef<JByteBuffer> state,
    int32_t saved_state_version) {
  TRACE_EVENT("browser", "HistoricalTabSaver::CreateHistoricalTab");
  base::ElapsedTimer timer;
  WebContentsStateByteBuffer web_contents_state =
      WebContentsStateByteBuffer(ScopedJavaLocalRef<JByteBuffer>(state),
                                 static_cast<int>(saved_state_version));
  int32_t session_id = ToJavaSessionId(CreateHistoricalTab(
      tab_android, static_cast<int>(index), std::move(web_contents_state)));
  base::UmaHistogramMicrosecondsTimes(
      "Tabs.HistoricalTabSaver.SaveDuration.Tab", timer.Elapsed());
  return session_id;
}

static int32_t JNI_HistoricalTabSaverImpl_CreateHistoricalGroup(
    TabModel* model,
    const tab_groups::TabGroupId& tab_group_id,
    const std::u16string& serialized_saved_tab_group_id,
    const std::u16string& title,
    int32_t jcolor,
    const std::vector<TabAndroid*>& tabs_android,
    const std::vector<ScopedJavaLocalRef<JByteBuffer>>& byte_buffers,
    const std::vector<int32_t>& saved_state_versions) {
  TRACE_EVENT("browser", "HistoricalTabSaver::CreateHistoricalGroup");
  base::ElapsedTimer timer;
  std::optional<base::Uuid> saved_tab_group_id =
      StringToUuid(serialized_saved_tab_group_id);
  size_t tabs_android_count = tabs_android.size();
  CHECK_EQ(tabs_android_count, byte_buffers.size(), base::NotFatalUntil::M161);
  CHECK_EQ(tabs_android_count, saved_state_versions.size(),
           base::NotFatalUntil::M161);

  std::vector<WebContentsStateByteBuffer> web_contents_states =
      AllTabsWebContentsStateByteBuffer(byte_buffers, saved_state_versions);
  int32_t session_id = ToJavaSessionId(CreateHistoricalGroup(
      model, tab_group_id, saved_tab_group_id, title, static_cast<int>(jcolor),
      tabs_android, std::move(web_contents_states)));
  base::UmaHistogramMicrosecondsTimes(
      "Tabs.HistoricalTabSaver.SaveDuration.Group", timer.Elapsed());
  return session_id;
}

static int32_t JNI_HistoricalTabSaverImpl_CreateHistoricalBulkClosure(
    TabModel* model,
    const std::vector<tab_groups::TabGroupId>& tab_group_ids,
    const std::vector<std::u16string>& serialized_saved_tab_group_ids,
    const std::vector<std::u16string>& group_titles,
    const std::vector<int>& group_colors,
    const std::vector<std::optional<tab_groups::TabGroupId>>&
        per_tab_optional_tab_group_ids,
    const std::vector<TabAndroid*>& tabs,
    const std::vector<ScopedJavaLocalRef<JByteBuffer>>& byte_buffers,
    const std::vector<int32_t>& saved_state_versions) {
  TRACE_EVENT("browser", "HistoricalTabSaver::CreateHistoricalBulkClosure");
  base::ElapsedTimer timer;
  std::vector<std::optional<base::Uuid>> saved_tab_group_ids =
      StringsToUuids(serialized_saved_tab_group_ids);
  size_t tabs_android_count = tabs.size();
  CHECK_EQ(tabs_android_count, byte_buffers.size(), base::NotFatalUntil::M161);
  CHECK_EQ(tabs_android_count, saved_state_versions.size(),
           base::NotFatalUntil::M161);

  std::vector<WebContentsStateByteBuffer> web_contents_states =
      AllTabsWebContentsStateByteBuffer(byte_buffers, saved_state_versions);
  int32_t session_id = ToJavaSessionId(CreateHistoricalBulkClosure(
      model, tab_group_ids, std::move(saved_tab_group_ids), group_titles,
      group_colors, per_tab_optional_tab_group_ids, tabs,
      std::move(web_contents_states)));
  base::UmaHistogramMicrosecondsTimes(
      "Tabs.HistoricalTabSaver.SaveDuration.Bulk", timer.Elapsed());
  return session_id;
}

}  // namespace historical_tab_saver

DEFINE_JNI(HistoricalTabSaverImpl)
