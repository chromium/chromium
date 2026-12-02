// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ON_DEVICE_TRANSLATION_SERVICE_CONTROLLER_H_
#define COMPONENTS_ON_DEVICE_TRANSLATION_SERVICE_CONTROLLER_H_

#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/memory_coordinator/memory_consumer.h"
#include "base/no_destructor.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "components/on_device_translation/installer.h"
#include "components/on_device_translation/public/mojom/on_device_translation_service.mojom.h"
#include "components/on_device_translation/public/mojom/translator.mojom.h"
#include "components/on_device_translation/service/service_launcher.h"
#include "components/prefs/pref_change_registrar.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace on_device_translation {

enum class LanguagePackKey;

class OnDeviceTranslationController {
 public:
  virtual ~OnDeviceTranslationController() = default;

  enum class CreateTranslatorError {
    kInvalidBinary,
    kInvalidFunctionPointer,
    kFailedToInitialize,
    kFailedToCreateTranslator,
    kInvalidVersion,
    kServiceCrashed,
    kNotSupportedLanguage,
    kExceedsServiceCountLimitation,
    kExceedsPendingTaskCountLimitation,
    kLibraryInstallFailed,
    kLanguagePackDownloadFailed,
    kNotEnoughDiskSpace,
    kOffline,
    kDataSaverEnabled,
    kExceedsLanguagePackCountLimitation,
    kMeteredConnectionBlocked,
    kUnsupportedDevice,
  };

  enum class CanTranslateResult {
    kReadily,
    kAfterDownloadLibraryNotReady,
    kAfterDownloadLibraryAndLanguagePackNotReady,
    kAfterDownloadLanguagePackNotReady,
    kNoNotSupportedLanguage,
    kNoExceedsServiceCountLimitation,
    kNoServiceCrashed,
    kNoUnsupportedDevice,
    kNoNotEnoughDiskSpace,
    kNoDataSaverEnabled,
    kNoMeteredConnectionBlocked,
  };

  enum class TranslateError {
    kExceedsServiceCountLimitation,
    kServiceCrashed,
    kFailed,
  };

  using CreateTranslatorCallback = base::OnceCallback<void(
      base::expected<mojo::PendingRemote<mojom::OnDeviceTranslator>,
                     CreateTranslatorError>)>;
  using PrepareTranslatorCallback =
      base::OnceCallback<void(base::expected<void, CreateTranslatorError>)>;
  using TranslateCallback =
      base::OnceCallback<void(base::expected<std::string, TranslateError>)>;
  using SplitSentencesCallback = base::OnceCallback<void(
      base::expected<std::vector<std::string>, TranslateError>)>;
  using CanTranslateCallback = base::OnceCallback<void(CanTranslateResult)>;

  virtual bool IsServiceRunning() const = 0;

  // Returns whether destroying this controller loses nothing: no
  // `CreateTranslator()` request waits for a download, no call is in flight,
  // and the service is not running or has no active external translator.
  virtual bool IsIdle() const = 0;

  // Creates a translator class that implements `mojom::Translator` for the
  // given language pair.
  virtual void CreateTranslator(const std::string& source_lang,
                                const std::string& target_lang,
                                CreateTranslatorCallback callback) = 0;

  // Checks if the translate service can do translation from `source_lang` to
  // `target_lang`.
  virtual void CanTranslate(const std::string& source_lang,
                            const std::string& target_lang,
                            CanTranslateCallback callback) = 0;
};

// This class is the controller that launches the on-device translation service
// and delegates the functionalities. It is designed to be shared by multiple
// `TranslationManagerImpl` instances. A single instance of this class is
// created for each pair of browser context and origin.
class OnDeviceTranslationServiceController
    : public OnDeviceTranslationController,
      public OnDeviceTranslationInstaller::Observer,
      public base::MemoryConsumer {
 public:
  OnDeviceTranslationServiceController(
      std::unique_ptr<OnDeviceTranslationServiceLauncher> launcher,
      std::string service_display_name_suffix,
      OnDeviceTranslationInstaller* installer);
  ~OnDeviceTranslationServiceController() override;

  OnDeviceTranslationServiceController(
      const OnDeviceTranslationServiceController&) = delete;
  OnDeviceTranslationServiceController& operator=(
      const OnDeviceTranslationServiceController&) = delete;

  bool IsServiceRunning() const override;
  bool IsIdle() const override;
  // Creates a translator class that implements `mojom::Translator` for the
  // given language pair.
  // TODO(crbug.com/364795294): Migrate LiveCaption to `PrepareTranslator()`
  // and remove `CreateTranslator()` and `has_external_translators_`.
  void CreateTranslator(const std::string& source_lang,
                        const std::string& target_lang,
                        CreateTranslatorCallback callback) override;

  // Like `CreateTranslator()`, but keeps the `mojom::OnDeviceTranslator` pipe
  // cached inside this controller so idle services can shut down or be evicted
  // whenever no calls are in flight.
  void PrepareTranslator(const std::string& source_lang,
                         const std::string& target_lang,
                         PrepareTranslatorCallback callback);

  // Runs `Translate()` or `SplitSentences()` on the controller-owned pipe for
  // `(source_lang, target_lang)`, launching the service and binding the pipe on
  // demand without starting downloads.
  void Translate(const std::string& source_lang,
                 const std::string& target_lang,
                 const std::string& input,
                 TranslateCallback callback);
  void SplitSentences(const std::string& source_lang,
                      const std::string& target_lang,
                      const std::string& input,
                      SplitSentencesCallback callback);

  // Returns the best-fit language pair when TranslateKit and all required
  // language packs are installed in `installer`.
  static std::optional<std::pair<std::string, std::string>>
  ResolveInstalledLanguagePair(const OnDeviceTranslationInstaller& installer,
                               const std::string& source_lang,
                               const std::string& target_lang);

  // Checks if the translate service can do translation from `source_lang` to
  // `target_lang`.
  void CanTranslate(const std::string& source_lang,
                    const std::string& target_lang,
                    CanTranslateCallback callback) override;

  // Sets the service idle timeout for testing. This must be called before the
  // service is started.
  void SetServiceIdleTimeoutForTesting(base::TimeDelta service_idle_timeout);

  // OnDeviceTranslationInstaller::Observer
  void OnLanguagePackInstalled(const LanguagePackKey lang_pack) override;
  void OnLanguagePackInstallationChanged(
      const LanguagePackKey lang_pack) override;
  void OnInstallationChanged() override;
  void OnLibraryInstallFailed(InstallError error) override;
  void OnLanguagePackInstallFailed(LanguagePackKey language_pack,
                                   InstallError error) override;

  // base::MemoryConsumer:
  void OnReleaseMemory() override;
  void OnUpdateMemoryLimit() override;

 private:
  friend base::RefCounted<OnDeviceTranslationServiceController>;

  // The information of a pending task. This is used to keep the tasks that are
  // waiting for the language packs to be installed.
  class PendingTask {
   public:
    PendingTask(std::set<LanguagePackKey> required_packs,
                base::OnceClosure once_closure,
                base::OnceCallback<void(CreateTranslatorError)> on_failure);
    ~PendingTask();
    PendingTask(const PendingTask&) = delete;
    PendingTask& operator=(const PendingTask&) = delete;

    PendingTask(PendingTask&&);
    PendingTask& operator=(PendingTask&&);

    std::set<LanguagePackKey> required_packs;
    base::OnceClosure once_closure;
    // Rejects the task with an error when it can't complete.
    base::OnceCallback<void(CreateTranslatorError)> on_failure;
  };

  using LanguagePair = std::pair<std::string, std::string>;

  // Shared setup path for `CreateTranslator()` and `PrepareTranslator()`. When
  // `store_in_controller` is true, the bound pipe is stored in `translators_`
  // instead of being passed to `callback`.
  void CreateTranslatorInternal(const std::string& source_lang,
                                const std::string& target_lang,
                                bool store_in_controller,
                                CreateTranslatorCallback callback);

  // Continues `CreateTranslatorInternal()` once the installer's library state
  // is loaded.
  void CreateTranslatorAfterLibraryStateLoaded(
      const std::string& source_lang,
      const std::string& target_lang,
      bool store_in_controller,
      CreateTranslatorCallback callback);
  // Send the CreateTranslator IPC call to the OnDeviceTranslationService.
  void CreateTranslatorImpl(const std::string& source_lang,
                            const std::string& target_lang,
                            bool store_in_controller,
                            CreateTranslatorCallback callback);

  // Resolves `(source_lang, target_lang)` against installed packs and returns a
  // connected controller-owned translator pipe, starting the service and
  // pipelining `CreateTranslator()` on demand, or nullptr on failure.
  mojom::OnDeviceTranslator* ResolveAndEnsureTranslator(
      const std::string& source_lang,
      const std::string& target_lang);
  void StoreTranslator(
      LanguagePair key,
      mojo::PendingRemote<mojom::OnDeviceTranslator> pending_remote);

  [[nodiscard]] base::ScopedClosureRunner BeginInFlightCall();
  void EndInFlightCall();
  void MaybeStartIdleTimer();

  // Tries to start the service if it is not already running. Returns true if
  // the service is running or is started successfully.
  bool MaybeStartService();

  // Updates or resets the running service after a language pack changes.
  void UpdateRunningServiceLanguagePack(LanguagePackKey lang_pack);

  void MaybeRunPendingTasks();

  // Rejects and removes the pending tasks for which `predicate` returns true.
  void RejectPendingTasks(base::FunctionRef<bool(const PendingTask&)> predicate,
                          CreateTranslatorError error);

  // Registers or unregisters the memory consumer based on
  // `service_idle_timeout_`.
  void UpdateMemoryConsumerRegistration();
  // Called when Mojo reports that the service has no live external translator.
  void OnMojoServiceIdle();
  // Ends the running service, if any, and stops its idle timer.
  void ResetService();

  base::RepeatingCallback<bool()> can_start_service_check_;
  base::OnceClosure on_deleted_callback_;

  std::unique_ptr<OnDeviceTranslationServiceLauncher> launcher_;
  // This gets appended to the display name of the service.
  std::string service_display_name_suffix_;
  // The idle timeout for the translation service. When the service is idle for
  // this amount of time, the service will be terminated.
  base::TimeDelta service_idle_timeout_;
  mojo::Remote<mojom::OnDeviceTranslationService> service_remote_;
  // Controller-owned translator pipes keyed by resolved `(source, target)`.
  // Cleared whenever the service resets.
  base::flat_map<LanguagePair, mojo::Remote<mojom::OnDeviceTranslator>>
      translators_;
  // Active `CreateTranslator`, `Translate`, and `SplitSentences` IPCs.
  size_t in_flight_calls_ = 0;
  // True while an external caller (such as Live Caption) holds a pipe returned
  // by `CreateTranslator()`; cleared when Mojo reports the service idle.
  bool has_external_translators_ = false;
  // Runs while the service is bound and has no active calls or external
  // translators; shuts down the service after `service_idle_timeout_`.
  base::OneShotTimer service_idle_timer_;
  // Set when idle services shut down under memory pressure.
  std::optional<base::MemoryConsumerRegistration> memory_consumer_registration_;

  // The language packs that the running service has, in the order it got
  // them.
  std::vector<LanguagePackPath> service_language_packs_;

  // The pending tasks that are waiting for the language packs to be installed.
  std::vector<PendingTask> pending_tasks_;
  // Number of `CreateTranslator()` calls waiting for `LoadLibraryState()`.
  size_t pending_library_state_load_count_ = 0;

  raw_ptr<OnDeviceTranslationInstaller> installer_;

  base::WeakPtrFactory<OnDeviceTranslationServiceController> weak_ptr_factory_{
      this};
};

}  // namespace on_device_translation

#endif  // COMPONENTS_ON_DEVICE_TRANSLATION_SERVICE_CONTROLLER_H_
