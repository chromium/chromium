// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_ANDROID_GLIC_KEYED_SERVICE_ANDROID_H_
#define CHROME_BROWSER_GLIC_ANDROID_GLIC_KEYED_SERVICE_ANDROID_H_

#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "chrome/browser/glic/android/jni_headers/GlicKeyedServiceImpl_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

class BrowserWindowInterface;
class GURL;
class Profile;
class TabAndroid;

namespace content {
class RenderFrameHost;
}  // namespace content

namespace glic {

class GlicKeyedService;

// Helper class responsible for bridging the GlicKeyedService between
// C++ and Java.
class GlicKeyedServiceAndroid : public base::SupportsUserData::Data {
 public:
  explicit GlicKeyedServiceAndroid(GlicKeyedService* service);
  ~GlicKeyedServiceAndroid() override;

  GlicKeyedServiceAndroid(const GlicKeyedServiceAndroid&) = delete;
  GlicKeyedServiceAndroid& operator=(const GlicKeyedServiceAndroid&) = delete;

  // JNI bridge to show, summon, or activate the panel, or close it if it is
  // already active.
  // `prevent_close` whether to prevent closing the UI if it's already open.
  // `profile` associated with this request.
  // `source` for the UI toggle.
  void ToggleUI(BrowserWindowInterface* browser_window,
                bool prevent_close,
                Profile* profile,
                int32_t source);

  bool InvokeWithPrompt(TabAndroid* tab,
                        content::RenderFrameHost* frame,
                        std::string text,
                        int32_t source);

  void Invoke(TabAndroid* tab, int32_t source);

  void InvokeWithConversation(TabAndroid* tab,
                              std::string glic_conversation_id,
                              int32_t source);
  void ShareContextImage(TabAndroid* tab,
                         content::RenderFrameHost* frame,
                         const GURL& src_url);

  void ShowExperimentalOptInDialogForTesting(TabAndroid* tab);

  bool IsPanelShowingForBrowser(BrowserWindowInterface* browser_window);

  bool GetUserEnabledActuationOnWeb();
  void SetUserEnabledActuationOnWeb(bool enabled);

  bool GetExperimentalTriggeringEnabled();
  void SetExperimentalTriggeringEnabled(bool enabled);

  // Shares (pins) `tabs` with a Glic conversation from the tab context menu.
  // Starts a new conversation when `new_conversation` is true, otherwise shares
  // with the existing conversation identified by `instance_id`.
  void ShareTabs(std::vector<TabAndroid*> tabs,
                 std::string instance_id,
                 bool new_conversation,
                 int32_t source);

  // Unshares (unpins) `tabs` from all Glic conversations.
  void UnshareTabs(std::vector<TabAndroid*> tabs);

  // Returns whether any of `tabs` is currently pinned to a Glic conversation.
  bool IsTabPinnedToAnyInstance(std::vector<TabAndroid*> tabs);

  // Returns up to `limit` recently active Glic conversations as a flattened
  // [id0, title0, id1, title1, ...] vector. The Java side
  // (GlicKeyedServiceImpl) reassembles consecutive (id, title) pairs into
  // ConversationInfo objects; a flattened string vector keeps the JNI
  // signature simple.
  std::vector<std::string> GetRecentlyActiveInstances(int32_t limit);

  void OnGlobalShowHide();
  void OnUserEnabledActuationOnWebChanged();
  void OnExperimentalTriggeringEnabledChanged();
  void OnAllowedStateChanged();

  // Returns the GlicKeyedServiceImpl Java object for `service`, creating the
  // bridge if needed.
  static jni_zero::ScopedJavaLocalRef<JGlicKeyedServiceImpl> GetJavaObject(
      GlicKeyedService* service);

 private:
  // Not owned.
  raw_ptr<GlicKeyedService> service_;

  // A reference to the Java counterpart of this class. See
  // GlicKeyedServiceImpl.java.
  jni_zero::ScopedJavaGlobalRef<JGlicKeyedServiceImpl> java_obj_;

  base::CallbackListSubscription global_show_hide_subscription_;
  base::CallbackListSubscription web_actuation_pref_subscription_;
  base::CallbackListSubscription experimental_triggering_pref_subscription_;
  base::CallbackListSubscription allowed_changed_subscription_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_ANDROID_GLIC_KEYED_SERVICE_ANDROID_H_
