// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/speech/chrome_speech_recognition_manager_delegate.h"

#include <string>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/search.h"
#include "chrome/common/pref_names.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/speech_recognition_manager.h"
#include "content/public/browser/speech_recognition_session_context.h"
#include "content/public/browser/web_contents.h"
#include "extensions/buildflags/buildflags.h"
#include "media/mojo/mojom/speech_recognition_error.mojom.h"
#include "media/mojo/mojom/speech_recognition_result.mojom.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/extension_service.h"
#include "extensions/browser/process_map.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/mojom/view_type.mojom.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/accessibility/accessibility_controller.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include <algorithm>
#include <cmath>

#include "chrome/browser/speech/speech_audio_level_observer.h"
#include "content/public/common/content_features.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/services/speech/buildflags/buildflags.h"
#if BUILDFLAG(ENABLE_SPEECH_SERVICE)
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/speech/speech_recognition_service.h"
#include "components/soda/soda_installer.h"

#if BUILDFLAG(ENABLE_BROWSER_SPEECH_SERVICE)
#include "chrome/browser/speech/speech_recognition_service_factory.h"
#elif BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/speech/cros_speech_recognition_service_factory.h"
#endif  // BUILDFLAG(ENABLE_BROWSER_SPEECH_SERVICE)

#endif  // BUILDFLAG(ENABLE_SPEECH_SERVICE)
#endif  // !BUILDFLAG(IS_ANDROID)

using content::BrowserThread;
using content::SpeechRecognitionManager;
using content::WebContents;

namespace speech {

#if BUILDFLAG(IS_ANDROID)
namespace {

// Minimum interval between sustained non-zero audio level updates posted from
// the IO thread to the UI thread (~30 Hz). Speech onset and silence transitions
// bypass this interval so visualizers respond without added latency.
constexpr base::TimeDelta kAudioLevelUpdateInterval = base::Milliseconds(33);

// Android's SpeechLevelCalculator initializes its internal noise estimate at a
// quiet studio floor (75 / 32768 PCM) and adapts upward with a ~20s time
// constant, so steady room/fan hum often reports well above `noise_volume`.
// Track a per-session ambient baseline on `volume` and require a speech margin
// above it before emitting non-zero visualizer motion.
constexpr float kSpeechSnrMargin = 0.12f;
constexpr float kMinSpeechAudioLevel = 0.08f;
constexpr float kMaxInitialNoiseBaseline = 0.55f;
constexpr float kNoiseDecreaseSmoothing = 0.2f;
constexpr float kAmbientNoiseIncreaseSmoothing = 0.08f;
constexpr float kActiveNoiseIncreaseSmoothing = 0.002f;

void NotifyAudioLevelOnUI(content::GlobalRenderFrameHostId global_id,
                          float level) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
  content::RenderFrameHost* rfh = content::RenderFrameHost::FromID(global_id);
  if (!rfh) {
    return;
  }
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    return;
  }
  if (auto* observer =
          SpeechAudioLevelObserver::FromWebContents(web_contents)) {
    observer->NotifySpeechAudioLevelChanged(level);
  }
}

}  // namespace
#endif  // BUILDFLAG(IS_ANDROID)

ChromeSpeechRecognitionManagerDelegate::
    ChromeSpeechRecognitionManagerDelegate() = default;

ChromeSpeechRecognitionManagerDelegate::
    ~ChromeSpeechRecognitionManagerDelegate() = default;

#if BUILDFLAG(IS_ANDROID)
// static
float ChromeSpeechRecognitionManagerDelegate::NormalizeSpeechAudioLevel(
    float volume,
    float noise_volume) {
  if (std::isnan(volume) || std::isnan(noise_volume)) {
    return 0.0f;
  }
  const float clamped_volume = std::clamp(volume, 0.0f, 1.0f);
  const float clamped_noise = std::clamp(noise_volume, 0.0f, 1.0f);
  if (clamped_noise >= 1.0f || clamped_volume <= clamped_noise) {
    return 0.0f;
  }
  return std::clamp((clamped_volume - clamped_noise) / (1.0f - clamped_noise),
                    0.0f, 1.0f);
}
#endif  // BUILDFLAG(IS_ANDROID)

void ChromeSpeechRecognitionManagerDelegate::OnRecognitionStart(
    int session_id) {}

void ChromeSpeechRecognitionManagerDelegate::OnAudioStart(int session_id) {}

void ChromeSpeechRecognitionManagerDelegate::OnSoundStart(int session_id) {
#if BUILDFLAG(IS_ANDROID)
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M162);
  if (!base::FeatureList::IsEnabled(
          features::kAndroidSpeechRecognitionAudioLevels)) {
    return;
  }
  audio_level_states_[session_id].is_capturing_sound = true;
#endif  // BUILDFLAG(IS_ANDROID)
}

void ChromeSpeechRecognitionManagerDelegate::OnSoundEnd(int session_id) {
#if BUILDFLAG(IS_ANDROID)
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M162);
  auto it = audio_level_states_.find(session_id);
  if (it != audio_level_states_.end()) {
    it->second.is_capturing_sound = false;
  }
#endif  // BUILDFLAG(IS_ANDROID)
}

void ChromeSpeechRecognitionManagerDelegate::OnAudioEnd(int session_id) {
#if BUILDFLAG(IS_ANDROID)
  ResetAudioLevelState(session_id, /*erase_session=*/false);
#endif  // BUILDFLAG(IS_ANDROID)
}

void ChromeSpeechRecognitionManagerDelegate::OnRecognitionResults(
    int session_id,
    const std::vector<media::mojom::WebSpeechRecognitionResultPtr>& result) {}

void ChromeSpeechRecognitionManagerDelegate::OnRecognitionError(
    int session_id,
    const media::mojom::SpeechRecognitionError& error) {}

void ChromeSpeechRecognitionManagerDelegate::OnAudioLevelsChange(
    int session_id,
    float volume,
    float noise_volume) {
#if BUILDFLAG(IS_ANDROID)
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M162);
  if (std::isnan(volume) || std::isnan(noise_volume)) {
    return;
  }
  if (!base::FeatureList::IsEnabled(
          features::kAndroidSpeechRecognitionAudioLevels)) {
    return;
  }

  const float clamped_volume = std::clamp(volume, 0.0f, 1.0f);
  const float clamped_noise = std::clamp(noise_volume, 0.0f, 1.0f);
  SessionAudioLevelState& state = audio_level_states_[session_id];

  if (state.noise_baseline < 0.0f) {
    state.noise_baseline =
        state.is_capturing_sound
            ? clamped_noise
            : std::max(clamped_noise,
                       std::min(clamped_volume, kMaxInitialNoiseBaseline));
  } else if (clamped_volume <= state.noise_baseline) {
    state.noise_baseline +=
        (clamped_volume - state.noise_baseline) * kNoiseDecreaseSmoothing;
  } else {
    const bool likely_ambient_drift =
        !state.is_capturing_sound &&
        (clamped_volume - state.noise_baseline) < kSpeechSnrMargin;
    const float up_smoothing = likely_ambient_drift
                                   ? kAmbientNoiseIncreaseSmoothing
                                   : kActiveNoiseIncreaseSmoothing;
    state.noise_baseline +=
        (clamped_volume - state.noise_baseline) * up_smoothing;
  }
  state.noise_baseline = std::max(state.noise_baseline, clamped_noise);

  const float effective_noise =
      std::clamp(state.noise_baseline + kSpeechSnrMargin, 0.0f, 1.0f);
  float level = NormalizeSpeechAudioLevel(clamped_volume, effective_noise);
  if (level < kMinSpeechAudioLevel) {
    level = 0.0f;
  }

  const base::TimeTicks now = base::TimeTicks::Now();
  if (state.last_notified_level >= 0.0f) {
    if (level == 0.0f && state.last_notified_level == 0.0f) {
      return;
    }
    if (level > 0.0f && state.last_notified_level > 0.0f &&
        now - state.last_update_time < kAudioLevelUpdateInterval) {
      return;
    }
  }

  state.last_notified_level = level;
  state.last_update_time = now;
  ForwardAudioLevelToUI(session_id, level);
#endif  // BUILDFLAG(IS_ANDROID)
}

void ChromeSpeechRecognitionManagerDelegate::OnRecognitionEnd(int session_id) {
#if BUILDFLAG(IS_ANDROID)
  ResetAudioLevelState(session_id, /*erase_session=*/true);
#endif  // BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(IS_ANDROID)
void ChromeSpeechRecognitionManagerDelegate::ForwardAudioLevelToUI(
    int session_id,
    float level) {
  auto* manager = SpeechRecognitionManager::GetInstance();
  if (!manager) {
    return;
  }
  const content::SpeechRecognitionSessionContext& context =
      manager->GetSessionContext(session_id);
  content::GlobalRenderFrameHostId global_id =
      context.embedder_global_id.child_id ? context.embedder_global_id
                                          : context.global_id;
  if (!global_id.child_id) {
    return;
  }
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&NotifyAudioLevelOnUI, global_id, level));
}

void ChromeSpeechRecognitionManagerDelegate::ResetAudioLevelState(
    int session_id,
    bool erase_session) {
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M162);
  auto it = audio_level_states_.find(session_id);
  if (it == audio_level_states_.end()) {
    return;
  }
  it->second.is_capturing_sound = false;
  it->second.noise_baseline = -1.0f;
  if (it->second.last_notified_level > 0.0f) {
    it->second.last_notified_level = 0.0f;
    it->second.last_update_time = base::TimeTicks();
    ForwardAudioLevelToUI(session_id, 0.0f);
  }
  if (erase_session) {
    audio_level_states_.erase(it);
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

void ChromeSpeechRecognitionManagerDelegate::CheckRecognitionIsAllowed(
    int session_id,
    base::OnceCallback<void(bool ask_user, bool is_allowed)> callback) {
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M162);

  const content::SpeechRecognitionSessionContext& context =
      SpeechRecognitionManager::GetInstance()->GetSessionContext(session_id);

#if !BUILDFLAG(IS_CHROMEOS)
  // Make sure that initiators (extensions/web pages) properly set the
  // |render_process_id| field, which is needed later to retrieve the profile.
  // On ChromeOS, `CheckRenderFrameType` verifies on the UI thread that a
  // missing `child_id` is only allowed when ChromeOS Dictation is active.
  CHECK(context.global_id.child_id, base::NotFatalUntil::M162);
#endif

  content::GlobalRenderFrameHostId global_id = context.global_id;
  if (context.embedder_global_id.child_id) {
    // If this is a request originated from a guest, we need to re-route the
    // permission check through the embedder (app).
    global_id = context.embedder_global_id;
  }

  // Check that the render frame type is appropriate, and whether or not we
  // need to request permission from the user.
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(&CheckRenderFrameType, std::move(callback), global_id));
}

content::SpeechRecognitionEventListener*
ChromeSpeechRecognitionManagerDelegate::GetEventListener() {
  return this;
}

#if !BUILDFLAG(IS_ANDROID)
base::flat_map<std::string, std::string>
ChromeSpeechRecognitionManagerDelegate::GetRoutingParams(
    const url::Origin& origin) {
  // The new NTP Realbox voice search UI uses continuous recognition, which
  // the speech service otherwise routes to its dictation recognizer. These
  // parameters ask it to treat the requests as voice search.
  if (base::FeatureList::IsEnabled(omnibox::kVoiceSearchCoherenceSearchbox) &&
      search::IsNewTabPageOrigin(origin)) {
    return {
        {"client", "chrome-ntp"},
        {"condition", "search"},
    };
  }
  return {};
}

void ChromeSpeechRecognitionManagerDelegate::BindSpeechRecognitionContext(
    mojo::PendingReceiver<media::mojom::SpeechRecognitionContext>
        recognition_receiver,
    const std::string& language,
    const content::GlobalRenderFrameHostId& render_frame_host_id) {
#if BUILDFLAG(ENABLE_SPEECH_SERVICE)
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M162);
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](const content::GlobalRenderFrameHostId& render_frame_host_id,
             const std::string& language,
             mojo::PendingReceiver<media::mojom::SpeechRecognitionContext>
                 receiver) {
            if (!render_frame_host_id) {
              return;
            }

            content::RenderFrameHost* rfh =
                content::RenderFrameHost::FromID(render_frame_host_id);
            if (!rfh) {
              // The frame was destroyed before we could bind. Drop the
              // request to avoid routing to an incorrect profile.
              return;
            }

            Profile* profile =
                Profile::FromBrowserContext(rfh->GetBrowserContext());
            if (!profile) {
              return;
            }

#if BUILDFLAG(ENABLE_BROWSER_SPEECH_SERVICE)
            auto* factory =
                SpeechRecognitionServiceFactory::GetForProfile(profile);
#elif BUILDFLAG(IS_CHROMEOS)
            auto* factory =
                CrosSpeechRecognitionServiceFactory::GetForProfile(profile);
#else
#error "No speech recognition service factory on this platform."
#endif  // BUILDFLAG(ENABLE_BROWSER_SPEECH_SERVICE)
            if (factory) {
              factory->BindSpeechRecognitionContext(std::move(receiver));
            }
            // Reset the SODA uninstall timer when used by the Web Speech
            // API.
            SodaInstaller::GetInstance()->SetUninstallTimer(
                g_browser_process->local_state(), language);
          },
          render_frame_host_id, language, std::move(recognition_receiver)));
#endif  // BUILDFLAG(ENABLE_SPEECH_SERVICE)
}
#endif  // !BUILDFLAG(IS_ANDROID)

// static.
void ChromeSpeechRecognitionManagerDelegate::CheckRenderFrameType(
    base::OnceCallback<void(bool ask_user, bool is_allowed)> callback,
    content::GlobalRenderFrameHostId global_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
  content::RenderFrameHost* render_frame_host =
      content::RenderFrameHost::FromID(global_id);

  bool allowed = false;
  bool check_permission = false;

  if (!render_frame_host) {
    if (!global_id.child_id) {
#if BUILDFLAG(IS_CHROMEOS)
      // Browser-initiated requests without a render process or frame are only
      // allowed when ChromeOS Dictation is active.
      allowed = ash::AccessibilityController::Get() &&
                ash::AccessibilityController::Get()->dictation_active();
#endif
    } else {
      bool is_extension = false;
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
      content::RenderProcessHost* render_process_host =
          content::RenderProcessHost::FromID(global_id.child_id);
      if (render_process_host) {
        is_extension = extensions::ProcessMap::Get(
                           render_process_host->GetBrowserContext())
                           ->Contains(global_id.child_id);
      }
#endif
      // Allow if it's a valid extension; otherwise deny (frame
      // destroyed/invalid).
      allowed = is_extension;
      if (allowed) {
        check_permission = true;
      }
    }
    content::GetIOThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), check_permission, allowed));
    return;
  }

  if (render_frame_host->GetLifecycleState() ==
      content::RenderFrameHost::LifecycleState::kPrerendering) {
    // It's unclear whether we can reach this function during prerendering.
    // The Mojo binding for blink.mojom.SpeechRecognizer is deferred until
    // activation, but it's conceivable that callsites that do not originate
    // from SpeechRecognizer can call this method.
    allowed = false;
    check_permission = false;
    content::GetIOThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), check_permission, allowed));
    return;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  extensions::mojom::ViewType view_type =
      extensions::GetViewType(render_frame_host);

  if (view_type == extensions::mojom::ViewType::kTabContents ||
      view_type == extensions::mojom::ViewType::kAppWindow ||
      view_type == extensions::mojom::ViewType::kComponent ||
      view_type == extensions::mojom::ViewType::kExtensionPopup ||
      view_type == extensions::mojom::ViewType::kExtensionBackgroundPage ||
      view_type == extensions::mojom::ViewType::kOffscreenDocument ||
      view_type == extensions::mojom::ViewType::kExtensionSidePanel ||
      view_type == extensions::mojom::ViewType::kDeveloperTools) {
    // If it is a tab, we can check for permission. For apps, this means
    // manifest would be checked for permission.
    allowed = true;
    check_permission = true;
  }
#else
  // Otherwise this should be a regular tab contents.
  allowed = true;
  check_permission = true;
#endif

  content::GetIOThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(callback), check_permission, allowed));
}

}  // namespace speech
