// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/speech/speech_recognition_service_impl.h"

#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/bind_post_task.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/services/speech/audio_source_fetcher_impl.h"
#include "chrome/services/speech/soda_speech_recognizer_impl.h"
#include "chrome/services/speech/speech_recognition_recognizer_impl.h"
#include "components/soda/constants.h"
#include "media/base/media_switches.h"
#include "media/mojo/mojom/speech_recognition.mojom.h"
#include "media/mojo/mojom/speech_recognition_service.mojom.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"

namespace speech {

namespace {

constexpr char kInvalidSpeechRecogntionOptions[] =
    "Invalid SpeechRecognitionOptions provided";

bool AreValidRecognizerOptions(
    const media::mojom::SpeechRecognitionOptionsPtr& options) {
  // This is currently only used by Live Caption and TTC, and server side
  // speech recognition is not available to them.
  return !options->is_server_based &&
         (options->recognizer_client_type ==
              media::mojom::RecognizerClientType::kLiveCaption ||
          options->recognizer_client_type ==
              media::mojom::RecognizerClientType::kTtc);
}

}  // namespace

SpeechRecognitionServiceImpl::SpeechRecognitionServiceImpl(
    mojo::PendingReceiver<media::mojom::SpeechRecognitionService> receiver)
    : receiver_(this, std::move(receiver)) {
  if (base::FeatureList::IsEnabled(media::kSodaOffMainThread)) {
    off_main_thread_service_.emplace(
        base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
             base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN}),
        base::PassKey<SpeechRecognitionServiceImpl>(),
        base::BindPostTaskToCurrentDefault(
            base::BindOnce(&SpeechRecognitionServiceImpl::ResetReceivers,
                           weak_factory_.GetWeakPtr())));
  }
}

SpeechRecognitionServiceImpl::SpeechRecognitionServiceImpl(
    base::PassKey<SpeechRecognitionServiceImpl>,
    base::OnceClosure on_missing_files)
    : receiver_(this), on_missing_files_(std::move(on_missing_files)) {}

SpeechRecognitionServiceImpl::~SpeechRecognitionServiceImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void SpeechRecognitionServiceImpl::BindAudioSourceSpeechRecognitionContext(
    mojo::PendingReceiver<media::mojom::AudioSourceSpeechRecognitionContext>
        context) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (reset_on_missing_files_) {
    return;
  }
  // TODO(b/249867435): Make this function create mojo::ReportBadMessage because
  // this method shouldn't be called on platforms other than ChromeOS. ChromeOS
  // clients should use CrosSpeechRecognitionService.
  audio_source_speech_recognition_contexts_.Add(this, std::move(context));
}

void SpeechRecognitionServiceImpl::BindSpeechRecognitionContext(
    mojo::PendingReceiver<media::mojom::SpeechRecognitionContext> context) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (reset_on_missing_files_) {
    return;
  }
  speech_recognition_contexts_.Add(this, std::move(context));
}

void SpeechRecognitionServiceImpl::SetSodaPaths(
    const base::FilePath& binary_path,
    const base::flat_map<std::string, base::FilePath>& config_paths,
    const std::string& default_live_caption_language) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (off_main_thread_service_) {
    off_main_thread_service_
        .AsyncCall(&SpeechRecognitionServiceImpl::SetSodaPaths)
        .WithArgs(binary_path, config_paths, default_live_caption_language);
    return;
  }
  binary_path_ = binary_path;
  config_paths_ = config_paths;
  default_live_caption_language_ = default_live_caption_language;
}

void SpeechRecognitionServiceImpl::SetSodaParams(
    const bool mask_offensive_words) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (off_main_thread_service_) {
    off_main_thread_service_
        .AsyncCall(&SpeechRecognitionServiceImpl::SetSodaParams)
        .WithArgs(mask_offensive_words);
    return;
  }
  mask_offensive_words_ = mask_offensive_words;
}

void SpeechRecognitionServiceImpl::SetSodaConfigPaths(
    const base::flat_map<std::string, base::FilePath>& config_paths) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (off_main_thread_service_) {
    off_main_thread_service_
        .AsyncCall(&SpeechRecognitionServiceImpl::SetSodaConfigPaths)
        .WithArgs(config_paths);
    return;
  }
  config_paths_ = config_paths;
  for (Observer& observer : observers_) {
    observer.OnLanguagePackInstalled(config_paths_);
  }
}

void SpeechRecognitionServiceImpl::BindRecognizer(
    mojo::PendingReceiver<media::mojom::SpeechRecognitionRecognizer> receiver,
    mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizerClient> client,
    media::mojom::SpeechRecognitionOptionsPtr options,
    BindRecognizerCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!AreValidRecognizerOptions(options)) {
    mojo::ReportBadMessage(kInvalidSpeechRecogntionOptions);
    std::move(callback).Run(/*is_multichannel_supported=*/false);
    return;
  }
  if (off_main_thread_service_) {
    off_main_thread_service_
        .AsyncCall(&SpeechRecognitionServiceImpl::BindRecognizer)
        .WithArgs(std::move(receiver), std::move(client), std::move(options),
                  base::BindPostTaskToCurrentDefault(std::move(callback)));
    return;
  }
  if (CreateRecognizer(std::move(receiver), std::move(client),
                       std::move(options))) {
    std::move(callback).Run(
        SpeechRecognitionRecognizerImpl::IsMultichannelSupported());
    return;
  }
  std::move(callback).Run(/*is_multichannel_supported=*/false);
}

void SpeechRecognitionServiceImpl::BindWebSpeechRecognizer(
    mojo::PendingReceiver<media::mojom::SpeechRecognitionSession>
        session_receiver,
    mojo::PendingRemote<media::mojom::SpeechRecognitionSessionClient>
        session_client,
    mojo::PendingReceiver<media::mojom::SpeechRecognitionAudioForwarder>
        audio_forwarder,
    int channel_count,
    int sample_rate,
    media::mojom::SpeechRecognitionOptionsPtr options,
    bool continuous) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!AreValidRecognizerOptions(options)) {
    mojo::ReportBadMessage(kInvalidSpeechRecogntionOptions);
    return;
  }
  if (off_main_thread_service_) {
    off_main_thread_service_
        .AsyncCall(&SpeechRecognitionServiceImpl::BindWebSpeechRecognizer)
        .WithArgs(std::move(session_receiver), std::move(session_client),
                  std::move(audio_forwarder), channel_count, sample_rate,
                  std::move(options), continuous);
    return;
  }
  mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizer>
      speech_recognition_recognizer;
  mojo::PendingReceiver<media::mojom::SpeechRecognitionRecognizerClient>
      speech_recognition_recognizer_client;

  if (CreateRecognizer(
          speech_recognition_recognizer.InitWithNewPipeAndPassReceiver(),
          speech_recognition_recognizer_client.InitWithNewPipeAndPassRemote(),
          std::move(options))) {
    mojo::MakeSelfOwnedReceiver(
        std::make_unique<SodaSpeechRecognizerImpl>(
            continuous, sample_rate, std::move(speech_recognition_recognizer),
            std::move(speech_recognition_recognizer_client),
            std::move(session_client), std::move(audio_forwarder)),
        std::move(session_receiver));
  }
}

void SpeechRecognitionServiceImpl::BindAudioSourceFetcher(
    mojo::PendingReceiver<media::mojom::AudioSourceFetcher> fetcher_receiver,
    mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizerClient> client,
    media::mojom::SpeechRecognitionOptionsPtr options,
    BindAudioSourceFetcherCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool is_server_based = options->is_server_based;
  // TODO(b/249867435): Remove SpeechRecognitionServiceImpl's implementation of
  // AudioSourceSpeechRecognitionContext should be removed. AudioSourceFetcher
  // is only ever used from ChromeOS and it should be accessed
  // from CrosSpeechRecognitionService.
  if (is_server_based) {
    mojo::ReportBadMessage(kInvalidSpeechRecogntionOptions);
    return;
  }
  if (off_main_thread_service_) {
    off_main_thread_service_
        .AsyncCall(&SpeechRecognitionServiceImpl::BindAudioSourceFetcher)
        .WithArgs(std::move(fetcher_receiver), std::move(client),
                  std::move(options),
                  base::BindPostTaskToCurrentDefault(std::move(callback)));
    return;
  }

  // Destroy the speech recognition service if the SODA files haven't been
  // downloaded yet.
  if (reset_on_missing_files_ || !FilePathsExist()) {
    ResetOnMissingFiles();
    return;
  }

  auto recognizer = std::make_unique<SpeechRecognitionRecognizerImpl>(
      std::move(client), std::move(options), binary_path_, config_paths_,
      default_live_caption_language_, mask_offensive_words_,
      weak_factory_.GetWeakPtr());

// On Chrome OS, CrosSpeechRecognitionRecognizerImpl will create its own
// CrosSodaClient.
#if !BUILDFLAG(IS_CHROMEOS)
  recognizer->CreateSodaClient(binary_path_);
#endif

  const bool is_multi_channel_supported =
      SpeechRecognitionRecognizerImpl::IsMultichannelSupported();
  AudioSourceFetcherImpl::Create(std::move(fetcher_receiver),
                                 std::move(recognizer),
                                 is_multi_channel_supported, is_server_based);
  std::move(callback).Run(is_multi_channel_supported);
}

void SpeechRecognitionServiceImpl::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!off_main_thread_service_);
  observers_.AddObserver(observer);
}

void SpeechRecognitionServiceImpl::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!off_main_thread_service_);
  observers_.RemoveObserver(observer);
}

bool SpeechRecognitionServiceImpl::FilePathsExist() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!off_main_thread_service_);
  if (!base::PathExists(binary_path_)) {
    return false;
  }

  for (const auto& config : config_paths_) {
    if (!base::PathExists(config.second)) {
      return false;
    }
  }

  return true;
}

void SpeechRecognitionServiceImpl::ResetOnMissingFiles() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!off_main_thread_service_);
  if (reset_on_missing_files_) {
    return;
  }
  reset_on_missing_files_ = true;
  if (on_missing_files_) {
    std::move(on_missing_files_).Run();
    return;
  }
  ResetReceivers();
}

void SpeechRecognitionServiceImpl::ResetReceivers() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  reset_on_missing_files_ = true;
  speech_recognition_contexts_.Clear();
  audio_source_speech_recognition_contexts_.Clear();
  receiver_.reset();
}

bool SpeechRecognitionServiceImpl::CreateRecognizer(
    mojo::PendingReceiver<media::mojom::SpeechRecognitionRecognizer> receiver,
    mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizerClient> client,
    media::mojom::SpeechRecognitionOptionsPtr options) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!off_main_thread_service_);
  CHECK(AreValidRecognizerOptions(options));

  // Destroy the speech recognition service if the SODA files haven't been
  // downloaded yet.
  if (reset_on_missing_files_ || !FilePathsExist()) {
    ResetOnMissingFiles();
    return false;
  }

  std::string language = options->language.has_value()
                             ? options->language.value()
                             : default_live_caption_language_;
  std::optional<speech::SodaLanguagePackComponentConfig> language_config =
      speech::GetLanguageComponentConfigMatchingLanguageSubtag(language);
  const std::string resolved_language =
      language_config.has_value() ? std::string(language_config->language_name)
                                  : language;
  if (!config_paths_.contains(language) &&
      !config_paths_.contains(resolved_language)) {
    return false;
  }

  SpeechRecognitionRecognizerImpl::Create(
      std::move(receiver), std::move(client), std::move(options), binary_path_,
      config_paths_, language, mask_offensive_words_,
      weak_factory_.GetWeakPtr());

  return true;
}

}  // namespace speech
