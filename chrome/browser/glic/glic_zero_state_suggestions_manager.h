// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_GLIC_ZERO_STATE_SUGGESTIONS_MANAGER_H_
#define CHROME_BROWSER_GLIC_GLIC_ZERO_STATE_SUGGESTIONS_MANAGER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "url/gurl.h"

namespace glic {
class CachingZeroStateSuggestionsManager;
class ContextualCueingService;
class GlicSharingManagerInternal;
class GlicInstanceImpl;
class Host;

// A class for managing sending zero state suggestions through the mojo api.
class GlicZeroStateSuggestionsManager
    : public mojom::ZeroStateSuggestionsHandler {
 public:
  GlicZeroStateSuggestionsManager(
      GlicSharingManagerInternal* sharing_manager,
      GlicInstanceImpl* glic_instance,
      ContextualCueingService* contextual_cueing_service);
  ~GlicZeroStateSuggestionsManager() override;

  // Callback to send zero state suggestions to the web client on tab changes.
  void NotifyZeroStateSuggestionsOnFocusedTabDataChanged(
      bool is_first_run,
      const std::vector<std::string>& supported_tools,
      const mojom::TabData* focused_tab_data);

  // Callback to send zero state suggestions to the web client on pinned tab
  // changes.
  void NotifyZeroStateSuggestionsOnPinnedTabChanged(
      bool is_first_run,
      const std::vector<std::string>& supported_tools,
      const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs);

  // Callback to send zero state suggestions to the web client when pinned tab
  // data changes.
  void NotifyZeroStateSuggestionsOnPinnedTabDataChanged(
      bool is_first_run,
      const std::vector<std::string>& supported_tools,
      const TabDataChange& data);

  void Bind(mojo::PendingReceiver<mojom::ZeroStateSuggestionsHandler> receiver);

  // mojom::ZeroStateSuggestionsHandler implementation.
  void GetZeroStateSuggestionsAndSubscribe(
      mojo::PendingRemote<mojom::ZeroStateSuggestionsClient> client,
      mojom::ZeroStateSuggestionsOptionsPtr options,
      mojom::ZeroStateSuggestionsHandler::
          GetZeroStateSuggestionsAndSubscribeCallback callback) override;

  void Reset();

 private:
  struct SuggestionsRequestContext {
    uint64_t request_id = 0;
    GURL focused_url;
    bool is_new_tab_page = false;
    bool is_recent_pages_candidate = false;
  };

  void FilterTabs(std::vector<raw_ptr<content::WebContents>>& tabs);

  // Captures active tab state and starts tracking a pending impression.
  SuggestionsRequestContext BeginSuggestionsRequest(
      const std::vector<raw_ptr<content::WebContents>>& shared_tabs);

  void RecordSuggestionsShown(const SuggestionsRequestContext& request_context,
                              const std::vector<std::string>& suggestions);

  // A helper function to route GetZeroStateSuggestionsForFocusedTabCallback
  // callbacks.
  void OnZeroStateSuggestionsFetched(
      const SuggestionsRequestContext& request_context,
      GetZeroStateSuggestionsAndSubscribeCallback callback,
      std::vector<std::string> returned_suggestions);
  // A helper function to route NotifyZeroStateSuggestions callbacks.
  void OnZeroStateSuggestionsNotify(
      const SuggestionsRequestContext& request_context,
      bool is_first_run,
      const std::vector<std::string>& supported_tools,
      std::vector<std::string> returned_suggestions);

  base::WeakPtr<GlicZeroStateSuggestionsManager> GetWeakPtr();

  Host& host();

  // Owned by the glic_keyed_service.
  raw_ptr<GlicSharingManagerInternal> sharing_manager_;
  raw_ptr<GlicInstanceImpl> glic_instance_;
  raw_ptr<Host> host_;

  // A caching wrapper around `contextual_cueing_service_`. Set only when
  // kCacheZeroStateSuggestions is enabled. Should always be used if present,
  // instead of `contextual_cueing_service_`.
  std::unique_ptr<CachingZeroStateSuggestionsManager>
      caching_zero_state_manager_;

  // This passed by the glic_keyed_service.
  raw_ptr<ContextualCueingService> contextual_cueing_service_;

  mojom::ZeroStateSuggestionsOptions current_zero_state_suggestions_options_;
  base::CallbackListSubscription
      current_zero_state_suggestions_focus_change_subscription_;

  base::CallbackListSubscription
      current_zero_state_suggestions_pinned_tab_change_subscription_;

  base::CallbackListSubscription
      current_zero_state_suggestions_pinned_tab_data_change_subscription_;

  bool pause_pinned_subscription_updates_ = false;
  uint64_t current_request_id_ = 0;

  mojo::Receiver<mojom::ZeroStateSuggestionsHandler> receiver_{this};
  mojo::Remote<mojom::ZeroStateSuggestionsClient> client_remote_;

  base::WeakPtrFactory<GlicZeroStateSuggestionsManager> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_GLIC_ZERO_STATE_SUGGESTIONS_MANAGER_H_
