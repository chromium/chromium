// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/os_crypt/async/browser/freedesktop_secret_key_provider.h"

#include <algorithm>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/base64.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/environment.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/nix/xdg_util.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/rand_util.h"
#include "components/dbus/thread_linux/dbus_thread_linux.h"
#include "components/dbus/utils/call_method.h"
#include "components/dbus/utils/connect_to_signal.h"
#include "components/dbus/utils/variant.h"
#include "components/os_crypt/async/common/algorithm.mojom.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "crypto/kdf.h"
#include "dbus/message.h"
#include "dbus/object_path.h"

namespace os_crypt_async {

namespace {

// These constants are duplicated from the sync backend.
constexpr char kEncryptionTag[] = "v11";
constexpr char kSalt[] = "saltysalt";
constexpr size_t kDerivedKeySizeInBits = 128;
constexpr size_t kEncryptionIterations = 1;
constexpr size_t kSecretLengthBytes = 16;

// Returns true if `error` is the error that libdbus synthesizes when a method
// call times out.
bool IsNoReply(const dbus_utils::CallMethodError& error) {
  return error.status == dbus_utils::CallMethodErrorStatus::kErrorResponse &&
         error.error_name == DBUS_ERROR_NO_REPLY;
}

// All KWallet versions read the same wallet entry, so they provide the same
// secret.
bool IsKWallet(std::string_view backend) {
  return backend == "kwallet" || backend == "kwallet5" || backend == "kwallet6";
}

// Returns the password store to use for the current desktop environment.
std::string GetDefaultBackend() {
  auto env = base::Environment::Create();
  switch (base::nix::GetDesktopEnvironment(env.get())) {
    case base::nix::DESKTOP_ENVIRONMENT_KDE3:
    case base::nix::DESKTOP_ENVIRONMENT_KDE4:
      return "kwallet";
    case base::nix::DESKTOP_ENVIRONMENT_KDE5:
      return "kwallet5";
    case base::nix::DESKTOP_ENVIRONMENT_KDE6:
      return "kwallet6";
    case base::nix::DESKTOP_ENVIRONMENT_OTHER:
    case base::nix::DESKTOP_ENVIRONMENT_CINNAMON:
    case base::nix::DESKTOP_ENVIRONMENT_DEEPIN:
    case base::nix::DESKTOP_ENVIRONMENT_GNOME:
    case base::nix::DESKTOP_ENVIRONMENT_PANTHEON:
    case base::nix::DESKTOP_ENVIRONMENT_UKUI:
    case base::nix::DESKTOP_ENVIRONMENT_UNITY:
    case base::nix::DESKTOP_ENVIRONMENT_XFCE:
    case base::nix::DESKTOP_ENVIRONMENT_LXQT:
    case base::nix::DESKTOP_ENVIRONMENT_COSMIC:
      return "gnome-libsecret";
  }
  NOTREACHED();
}

}  // namespace

// A helper class to handle a Secret Service prompt. It is templated on the
// return type expected from the prompt.
template <typename T>
class FreedesktopSecretKeyProvider::Prompter
    : public base::RefCountedThreadSafe<Prompter<T>> {
 public:
  using PromptCallback = base::OnceCallback<void(std::optional<T>)>;

  // `on_no_reply` is run instead of `callback` if the backend doesn't reply to
  // a method call within `kMethodCallTimeout`. The wait for the prompt's
  // Completed signal has no timeout, since the user may take arbitrarily long
  // to respond to the prompt.
  template <dbus_utils::SignatureLiteral ArgsSig,
            dbus_utils::SignatureLiteral RetsSig,
            typename... Args>
  static void Prompt(scoped_refptr<dbus::Bus> bus,
                     dbus::ObjectProxy* object_proxy,
                     const std::string& interface_name,
                     const std::string& method_name,
                     PromptCallback callback,
                     base::OnceClosure on_no_reply,
                     const Args&... args) {
    auto handler = base::MakeRefCounted<Prompter<T>>(
        std::move(bus), std::move(callback), std::move(on_no_reply));
    dbus_utils::CallMethod<ArgsSig, RetsSig>(
        object_proxy, interface_name, method_name,
        FreedesktopSecretKeyProvider::kMethodCallTimeout,
        base::BindOnce(&Prompter::OnReply, handler), args...);
  }

  Prompter(scoped_refptr<dbus::Bus> bus,
           PromptCallback callback,
           base::OnceClosure on_no_reply)
      : bus_(std::move(bus)),
        callback_(std::move(callback)),
        on_no_reply_(std::move(on_no_reply)) {}

  Prompter(const Prompter&) = delete;
  Prompter& operator=(const Prompter&) = delete;

 private:
  friend class base::RefCountedThreadSafe<Prompter<T>>;

  ~Prompter() { Finish(std::nullopt); }

  void OnReply(base::expected<std::tuple<T, dbus::ObjectPath>,
                              dbus_utils::CallMethodError> reply) {
    if (!reply.has_value()) {
      if (IsNoReply(reply.error())) {
        NoReply();
        return;
      }
      Finish(std::nullopt);
      return;
    }
    auto& [value, prompt] = reply.value();
    if (prompt.value() == "/") {
      Finish(std::move(value));
    } else {
      prompt_path_ = prompt;
      StartPrompt();
    }
  }

  void StartPrompt() {
    auto* prompt_proxy = bus_->GetObjectProxy(
        FreedesktopSecretKeyProvider::kSecretServiceName, prompt_path_);
    dbus_utils::ConnectToSignal<"bv">(
        prompt_proxy, FreedesktopSecretKeyProvider::kSecretPromptInterface,
        "Completed",
        base::BindRepeating(&Prompter::OnPromptCompletedSignal, this),
        base::BindOnce(&Prompter::OnSignalConnected, this));
    // Prompt() returns immediately; the result is sent in the Completed
    // signal.
    dbus_utils::CallMethod<"s", "">(
        prompt_proxy, FreedesktopSecretKeyProvider::kSecretPromptInterface,
        FreedesktopSecretKeyProvider::kMethodPrompt,
        FreedesktopSecretKeyProvider::kMethodCallTimeout,
        base::BindOnce(&Prompter::OnPromptResponse, this), "");
  }

  void OnPromptResponse(dbus_utils::CallMethodResult<> response) {
    if (!response.has_value()) {
      LOG(ERROR) << "Prompt call returned no response.";
      if (IsNoReply(response.error())) {
        NoReply();
        return;
      }
      Finish(std::nullopt);
    }
  }

  void NoReply() {
    callback_.Reset();
    if (on_no_reply_) {
      std::move(on_no_reply_).Run();
    }
    Finish(std::nullopt);
  }

  void OnSignalConnected(const std::string& interface_name,
                         const std::string& signal_name,
                         bool connected) {
    if (!connected) {
      LOG(ERROR) << "Failed to connect to Prompt.Completed signal.";
      Finish(std::nullopt);
    }
  }

  void OnPromptCompletedSignal(
      dbus_utils::ConnectToSignalResultSig<"bv"> result) {
    if (!result.has_value()) {
      LOG(ERROR) << "Failed to read Prompt.Completed signal args.";
      Finish(std::nullopt);
      return;
    }

    auto& [dismissed, variant] = result.value();

    if (dismissed) {
      Finish(std::nullopt);
      return;
    }

    auto value = std::move(variant).Take<T>();
    if (!value) {
      LOG(ERROR) << "Failed to parse prompt result.";
      Finish(std::nullopt);
      return;
    }

    Finish(std::move(*value));
  }

  void Finish(std::optional<T> result) {
    if (!prompt_path_.value().empty()) {
      bus_->RemoveObjectProxy(FreedesktopSecretKeyProvider::kSecretServiceName,
                              prompt_path_, base::DoNothing());
      prompt_path_ = dbus::ObjectPath();
    }
    if (callback_) {
      std::move(callback_).Run(std::move(result));
    }
    bus_.reset();
  }

  scoped_refptr<dbus::Bus> bus_;
  PromptCallback callback_;
  base::OnceClosure on_no_reply_;
  dbus::ObjectPath prompt_path_;
};

FreedesktopSecretKeyProvider::FreedesktopSecretKeyProvider(
    const std::string& password_store,
    const std::string& product_name,
    PrefService* local_state,
    scoped_refptr<dbus::Bus> bus)
    : password_store_(password_store),
      product_name_(product_name),
      local_state_(local_state),
      bus_(std::move(bus)) {
  if (!bus_) {
    bus_ = dbus_thread_linux::GetSharedSessionBus();
  }
}

FreedesktopSecretKeyProvider::~FreedesktopSecretKeyProvider() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
void FreedesktopSecretKeyProvider::RegisterLocalPrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterStringPref(kBackendPrefName, "");
}

template <dbus_utils::SignatureLiteral ArgsSignature,
          dbus_utils::SignatureLiteral RetsSignature>
void FreedesktopSecretKeyProvider::CallMethod(
    dbus::ObjectProxy* proxy,
    const std::string& interface,
    const std::string& method,
    base::OnceCallback<void(dbus_utils::CallMethodResultSig<RetsSignature>)>
        callback,
    const auto&... args) {
  dbus_utils::CallMethod<ArgsSignature, RetsSignature>(
      proxy, interface, method, kMethodCallTimeout,
      base::BindOnce(
          &FreedesktopSecretKeyProvider::OnMethodReply<RetsSignature>,
          weak_ptr_factory_.GetWeakPtr(), std::move(callback)),
      args...);
}

template <dbus_utils::SignatureLiteral RetsSignature>
void FreedesktopSecretKeyProvider::OnMethodReply(
    base::OnceCallback<void(dbus_utils::CallMethodResultSig<RetsSignature>)>
        callback,
    dbus_utils::CallMethodResultSig<RetsSignature> result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!result.has_value() && IsNoReply(result.error())) {
    LOG(ERROR) << "The secret service did not reply in time.";
    FinalizeFailure(KeyError::kTemporarilyUnavailable);
    return;
  }
  std::move(callback).Run(std::move(result));
}

base::OnceClosure
FreedesktopSecretKeyProvider::GetBackendUnresponsiveCallback() {
  return base::BindOnce(&FreedesktopSecretKeyProvider::FinalizeFailure,
                        weak_ptr_factory_.GetWeakPtr(),
                        KeyError::kTemporarilyUnavailable);
}

void FreedesktopSecretKeyProvider::GetKey(KeyCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(callback);
  key_callback_ = std::move(callback);

  if (!secret_for_testing_.empty()) {
    DeriveKeyFromSecret(base::as_byte_span(secret_for_testing_));
    return;
  }

  // Reset state in case GetKey is called multiple times.
  kwallet_proxy_ = nullptr;
  kwallet_handle_ = kKWalletInvalidHandle;
  kwallet_transaction_id_ = kKWalletInvalidTransactionId;
  session_opened_ = false;
  session_proxy_ = nullptr;
  default_collection_proxy_ = nullptr;
  using_saved_backend_ = false;

  if (password_store_ == "basic") {
    // Use PosixKeyProvider.
    FinalizeFailure();
    return;
  }

  // Use the password store from --password-store, if any.
  if (InitializeBackend(password_store_)) {
    return;
  }
  if (!password_store_.empty()) {
    LOG(ERROR) << "Unknown password store: " << password_store_;
  }

  // Otherwise prefer the password store that provided the key last time.
  const std::string default_backend = GetDefaultBackend();
  if (local_state_) {
    std::string saved_backend = local_state_->GetString(kBackendPrefName);
    // Use the KWallet version that matches the desktop, e.g. after upgrading
    // from Plasma 5 to 6.
    if (IsKWallet(saved_backend) && IsKWallet(default_backend)) {
      saved_backend = default_backend;
    }
    if (saved_backend != default_backend) {
      using_saved_backend_ = true;
      if (InitializeBackend(saved_backend)) {
        return;
      }
      using_saved_backend_ = false;
    }
  }

  CHECK(InitializeBackend(default_backend));
}

bool FreedesktopSecretKeyProvider::UseForEncryption() {
  return true;
}

bool FreedesktopSecretKeyProvider::InitializeBackend(
    const std::string& backend) {
  if (backend != "gnome-libsecret" && !IsKWallet(backend)) {
    return false;
  }
  backend_ = backend;
  if (backend == "gnome-libsecret") {
    InitializeFreedesktopSecretService();
  } else if (backend == "kwallet") {
    InitializeKWallet(kKWalletDService, kKWalletDPath);
  } else if (backend == "kwallet5") {
    InitializeKWallet(kKWalletD5Service, kKWalletD5Path);
  } else {
    InitializeKWallet(kKWalletD6Service, kKWalletD6Path);
  }
  return true;
}

void FreedesktopSecretKeyProvider::OnBackendUnavailable() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!using_saved_backend_) {
    FinalizeFailure();
    return;
  }
  // The remembered password store may have been uninstalled, or the profile
  // copied to another machine. Use the desktop's default instead, which is
  // then remembered on success, rather than failing on every run.
  LOG(WARNING) << backend_ << " is unavailable, using the default backend.";
  using_saved_backend_ = false;
  CHECK(InitializeBackend(GetDefaultBackend()));
}

bool FreedesktopSecretKeyProvider::CanCreateSecret() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!using_saved_backend_) {
    return true;
  }
  LOG(ERROR) << "No secret found in " << backend_
             << ", which provided the key previously.";
  FinalizeFailure(KeyError::kTemporarilyUnavailable);
  return false;
}

void FreedesktopSecretKeyProvider::InitializeFreedesktopSecretService() {
  dbus_utils::CheckForServiceAndStart(
      bus_, kSecretServiceName,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnServiceStarted,
                     weak_ptr_factory_.GetWeakPtr()));
}

void FreedesktopSecretKeyProvider::OnServiceStarted(
    std::optional<bool> service_started) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!service_started.has_value()) {
    FinalizeFailure();
    return;
  }
  if (!*service_started) {
    OnBackendUnavailable();
    return;
  }

  auto* service_proxy = bus_->GetObjectProxy(
      kSecretServiceName, dbus::ObjectPath(kSecretServicePath));
  CallMethod<"s", "o">(
      service_proxy, kSecretServiceInterface, kMethodReadAlias,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnReadAliasDefault,
                     weak_ptr_factory_.GetWeakPtr()),
      kDefaultAlias);
}

void FreedesktopSecretKeyProvider::OnReadAliasDefault(
    dbus_utils::CallMethodResultSig<"o"> collection_path_result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!collection_path_result.has_value()) {
    FinalizeFailure();
    return;
  }

  const auto& collection_path = std::get<0>(collection_path_result.value());
  if (collection_path.value() != "/") {
    default_collection_proxy_ =
        bus_->GetObjectProxy(kSecretServiceName, collection_path);
    CallMethod<"ss", "v">(
        default_collection_proxy_, kPropertiesInterface, kMethodGet,
        base::BindOnce(
            &FreedesktopSecretKeyProvider::OnGetCollectionLabelResponse,
            weak_ptr_factory_.GetWeakPtr()),
        kSecretCollectionInterface, kLabelProperty);
  } else {
    // No default collection, create it
    if (!CanCreateSecret()) {
      return;
    }
    auto* service_proxy = bus_->GetObjectProxy(
        kSecretServiceName, dbus::ObjectPath(kSecretServicePath));
    std::map<std::string, dbus_utils::Variant> props;
    props.emplace(kSecretCollectionLabelProperty,
                  dbus_utils::Variant::Wrap<"s">(kDefaultCollectionLabel));

    Prompter<dbus::ObjectPath>::Prompt<"a{sv}s", "oo">(
        bus_, service_proxy, kSecretServiceInterface, kMethodCreateCollection,
        base::BindOnce(&FreedesktopSecretKeyProvider::OnCreateCollection,
                       weak_ptr_factory_.GetWeakPtr()),
        GetBackendUnresponsiveCallback(), props, kDefaultAlias);
  }
}

void FreedesktopSecretKeyProvider::OnGetCollectionLabelResponse(
    dbus_utils::CallMethodResultSig<"v"> variant_result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!variant_result.has_value()) {
    LOG(ERROR) << "Get(Label) failed.";
    FinalizeFailure();
    return;
  }

  auto label_variant =
      std::move(std::get<0>(variant_result.value())).Take<std::string>();
  if (!label_variant) {
    LOG(ERROR) << "Label property missing or invalid.";
    FinalizeFailure();
    return;
  }

  // Label property read successfully
  UnlockDefaultCollection();
}

void FreedesktopSecretKeyProvider::OnCreateCollection(
    std::optional<dbus::ObjectPath> create_collection_reply) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!create_collection_reply.has_value() ||
      create_collection_reply->value() == "/") {
    FinalizeFailure();
    return;
  }
  default_collection_proxy_ =
      bus_->GetObjectProxy(kSecretServiceName, create_collection_reply.value());
  UnlockDefaultCollection();
}

void FreedesktopSecretKeyProvider::UnlockDefaultCollection() {
  auto* service_proxy = bus_->GetObjectProxy(
      kSecretServiceName, dbus::ObjectPath(kSecretServicePath));

  std::vector<dbus::ObjectPath> objects = {
      default_collection_proxy_->object_path()};
  Prompter<std::vector<dbus::ObjectPath>>::Prompt<"ao", "aoo">(
      bus_, service_proxy, kSecretServiceInterface, kMethodUnlock,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnUnlock,
                     weak_ptr_factory_.GetWeakPtr()),
      GetBackendUnresponsiveCallback(), objects);
}

void FreedesktopSecretKeyProvider::OnUnlock(
    std::optional<std::vector<dbus::ObjectPath>> unlocked_collection) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!unlocked_collection.has_value() || unlocked_collection->empty()) {
    FinalizeFailure();
    return;
  }
  // Unlocked now
  OpenSession();
}

void FreedesktopSecretKeyProvider::OpenSession() {
  auto* service_proxy = bus_->GetObjectProxy(
      kSecretServiceName, dbus::ObjectPath(kSecretServicePath));
  CallMethod<"sv", "vo">(
      service_proxy, kSecretServiceInterface, kMethodOpenSession,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnOpenSession,
                     weak_ptr_factory_.GetWeakPtr()),
      kAlgorithmPlain, dbus_utils::Variant::Wrap<"s">(kInputPlain));
}

void FreedesktopSecretKeyProvider::OnOpenSession(
    dbus_utils::CallMethodResultSig<"vo"> session_reply) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!session_reply.has_value()) {
    FinalizeFailure();
    return;
  }
  const auto& [_, result] = session_reply.value();
  session_proxy_ = bus_->GetObjectProxy(kSecretServiceName, result);
  session_opened_ = true;

  std::map<std::string, std::string> search_attrs{
      {kApplicationAttributeKey, kAppName}};

  CallMethod<"a{ss}", "ao">(
      default_collection_proxy_, kSecretCollectionInterface, kMethodSearchItems,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnSearchItems,
                     weak_ptr_factory_.GetWeakPtr()),
      search_attrs);
}

void FreedesktopSecretKeyProvider::OnSearchItems(
    dbus_utils::CallMethodResultSig<"ao"> results) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!results.has_value()) {
    FinalizeFailure();
    return;
  }

  const auto& result_paths = std::get<0>(results.value());
  if (!result_paths.empty()) {
    UnlockItem(result_paths.front());
    return;
  }

  // The secret may be in another collection, e.g. one that is only unlocked
  // while Chrome starts. Search all collections before creating a new secret,
  // which would make data encrypted with the existing one undecryptable.
  std::map<std::string, std::string> search_attrs{
      {kApplicationAttributeKey, kAppName}};
  auto* service_proxy = bus_->GetObjectProxy(
      kSecretServiceName, dbus::ObjectPath(kSecretServicePath));
  CallMethod<"a{ss}", "aoao">(
      service_proxy, kSecretServiceInterface, kMethodSearchItems,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnSearchAllItems,
                     weak_ptr_factory_.GetWeakPtr()),
      search_attrs);
}

void FreedesktopSecretKeyProvider::OnSearchAllItems(
    dbus_utils::CallMethodResultSig<"aoao"> results) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!results.has_value()) {
    FinalizeFailure();
    return;
  }

  // Prefer an unlocked item, which needs no prompt.
  const auto& [unlocked, locked] = results.value();
  if (!unlocked.empty()) {
    UnlockItem(unlocked.front());
    return;
  }
  if (!locked.empty()) {
    UnlockItem(locked.front());
    return;
  }

  // No items found, create a new secret.
  if (!CanCreateSecret()) {
    return;
  }
  CreateItem(base::MakeRefCounted<base::RefCountedString>(
      base::Base64Encode(base::RandBytesAsVector(kSecretLengthBytes))));
}

void FreedesktopSecretKeyProvider::UnlockItem(
    const dbus::ObjectPath& item_path) {
  auto* service_proxy = bus_->GetObjectProxy(
      kSecretServiceName, dbus::ObjectPath(kSecretServicePath));

  std::vector<dbus::ObjectPath> objects = {item_path};
  Prompter<std::vector<dbus::ObjectPath>>::Prompt<"ao", "aoo">(
      bus_, service_proxy, kSecretServiceInterface, kMethodUnlock,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnUnlockItems,
                     weak_ptr_factory_.GetWeakPtr(), item_path),
      GetBackendUnresponsiveCallback(), objects);
}

void FreedesktopSecretKeyProvider::OnUnlockItems(
    const dbus::ObjectPath& item_path,
    std::optional<std::vector<dbus::ObjectPath>> unlocked_items) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!unlocked_items.has_value() || unlocked_items->empty()) {
    FinalizeFailure();
    return;
  }

  auto* service_proxy = bus_->GetObjectProxy(
      kSecretServiceName, dbus::ObjectPath(kSecretServicePath));
  std::vector<dbus::ObjectPath> items = {item_path};
  CallMethod<"aoo", "a{o(oayays)}">(
      service_proxy, kSecretServiceInterface, kMethodGetSecrets,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnGetSecrets,
                     weak_ptr_factory_.GetWeakPtr(), item_path),
      items, session_proxy_->object_path());
}

void FreedesktopSecretKeyProvider::OnGetSecrets(
    dbus::ObjectPath expected_item_path,
    dbus_utils::CallMethodResultSig<"a{o(oayays)}"> secrets_reply) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!secrets_reply.has_value()) {
    FinalizeFailure();
    return;
  }

  const auto& secrets_map = std::get<0>(secrets_reply.value());
  auto it = secrets_map.find(expected_item_path);
  if (it == secrets_map.end()) {
    LOG(ERROR) << "GetSecrets reply did not contain the expected item.";
    FinalizeFailure();
    return;
  }

  const auto& [session_path, parameters, value, content_type] = it->second;

  if (value.empty()) {
    LOG(ERROR) << "GetSecrets returned an empty secret.";
    FinalizeFailure();
    return;
  }

  DeriveKeyFromSecret(base::span(value));
}

void FreedesktopSecretKeyProvider::InitializeKWallet(
    const char* kwallet_service,
    const char* kwallet_path) {
  kwallet_proxy_ =
      bus_->GetObjectProxy(kwallet_service, dbus::ObjectPath(kwallet_path));
  dbus_utils::CheckForServiceAndStart(
      bus_.get(), kwallet_service,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnKWalletServiceStarted,
                     weak_ptr_factory_.GetWeakPtr()));
}

void FreedesktopSecretKeyProvider::OnKWalletServiceStarted(
    std::optional<bool> service_started) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!service_started.has_value()) {
    FinalizeFailure();
    return;
  }
  if (!*service_started) {
    OnBackendUnavailable();
    return;
  }

  CallMethod<"", "b">(
      kwallet_proxy_, kKWalletInterface, kKWalletMethodIsEnabled,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnKWalletIsEnabled,
                     weak_ptr_factory_.GetWeakPtr()));
}

void FreedesktopSecretKeyProvider::OnKWalletIsEnabled(
    dbus_utils::CallMethodResultSig<"b"> is_enabled) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_enabled.has_value()) {
    FinalizeFailure();
    return;
  }
  if (!std::get<0>(is_enabled.value())) {
    OnBackendUnavailable();
    return;
  }
  CallMethod<"", "s">(
      kwallet_proxy_, kKWalletInterface, kKWalletMethodNetworkWallet,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnKWalletNetworkWallet,
                     weak_ptr_factory_.GetWeakPtr()));
}

void FreedesktopSecretKeyProvider::OnKWalletNetworkWallet(
    dbus_utils::CallMethodResultSig<"s"> wallet_name) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!wallet_name.has_value()) {
    FinalizeFailure();
    return;
  }

  dbus_utils::ConnectToSignal<"ii">(
      kwallet_proxy_, kKWalletInterface, kKWalletSignalWalletAsyncOpened,
      base::BindRepeating(
          &FreedesktopSecretKeyProvider::OnKWalletWalletAsyncOpened,
          weak_ptr_factory_.GetWeakPtr()),
      base::BindOnce(&FreedesktopSecretKeyProvider::OnSignalConnected,
                     weak_ptr_factory_.GetWeakPtr()));

  // handleSession = true means KWallet will take care of keeping the wallet
  // open as long as the application is running.
  constexpr bool kHandleSession = true;
  CallMethod<"sxsb", "i">(
      kwallet_proxy_, kKWalletInterface, kKWalletMethodOpenAsync,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnKWalletOpenAsync,
                     weak_ptr_factory_.GetWeakPtr()),
      std::get<0>(wallet_name.value()), 0, product_name_, kHandleSession);
}

void FreedesktopSecretKeyProvider::OnKWalletOpenAsync(
    dbus_utils::CallMethodResultSig<"i"> t_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!t_id.has_value()) {
    FinalizeFailure();
    return;
  }

  kwallet_transaction_id_ = std::get<0>(t_id.value());
}

void FreedesktopSecretKeyProvider::OnSignalConnected(
    const std::string& interface_name,
    const std::string& signal_name,
    bool connected) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!connected) {
    LOG(ERROR) << "Failed to connect to " << signal_name << " signal.";
    FinalizeFailure();
  }
}

void FreedesktopSecretKeyProvider::OnKWalletWalletAsyncOpened(
    dbus_utils::ConnectToSignalResultSig<"ii"> result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (kwallet_transaction_id_ == kKWalletInvalidTransactionId) {
    return;
  }

  if (!result.has_value()) {
    LOG(ERROR) << "Failed to read walletAsyncOpened signal args.";
    FinalizeFailure();
    return;
  }

  auto& [t_id, handle] = result.value();

  if (t_id != kwallet_transaction_id_) {
    return;
  }

  // Reset transaction ID to avoid processing the signal again.
  kwallet_transaction_id_ = kKWalletInvalidTransactionId;

  OnKWalletOpen(handle);
}

void FreedesktopSecretKeyProvider::OnKWalletOpen(int32_t handle) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  kwallet_handle_ = handle;
  if (kwallet_handle_ == kKWalletInvalidHandle) {
    FinalizeFailure();
    return;
  }

  CallMethod<"iss", "b">(
      kwallet_proxy_, kKWalletInterface, kKWalletMethodHasFolder,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnKWalletHasFolder,
                     weak_ptr_factory_.GetWeakPtr()),
      kwallet_handle_, kKWalletFolder, product_name_);
}

void FreedesktopSecretKeyProvider::OnKWalletHasFolder(
    dbus_utils::CallMethodResultSig<"b"> has_folder) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!has_folder.has_value()) {
    FinalizeFailure();
    return;
  }

  if (std::get<0>(has_folder.value())) {
    CallMethod<"isss", "b">(
        kwallet_proxy_, kKWalletInterface, kKWalletMethodHasEntry,
        base::BindOnce(&FreedesktopSecretKeyProvider::OnKWalletHasEntry,
                       weak_ptr_factory_.GetWeakPtr()),
        kwallet_handle_, kKWalletFolder, kKeyName, product_name_);
  } else if (CanCreateSecret()) {
    CallMethod<"iss", "b">(
        kwallet_proxy_, kKWalletInterface, kKWalletMethodCreateFolder,
        base::BindOnce(&FreedesktopSecretKeyProvider::OnKWalletCreateFolder,
                       weak_ptr_factory_.GetWeakPtr()),
        kwallet_handle_, kKWalletFolder, product_name_);
  }
}

void FreedesktopSecretKeyProvider::OnKWalletCreateFolder(
    dbus_utils::CallMethodResultSig<"b"> success) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!success.has_value() || !std::get<0>(success.value())) {
    FinalizeFailure();
    return;
  }
  GenerateAndWriteKWalletPassword();
}

void FreedesktopSecretKeyProvider::OnKWalletHasEntry(
    dbus_utils::CallMethodResultSig<"b"> has_entry) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!has_entry.has_value()) {
    FinalizeFailure();
    return;
  }

  if (std::get<0>(has_entry.value())) {
    CallMethod<"isss", "s">(
        kwallet_proxy_, kKWalletInterface, kKWalletMethodReadPassword,
        base::BindOnce(&FreedesktopSecretKeyProvider::OnKWalletReadPassword,
                       weak_ptr_factory_.GetWeakPtr()),
        kwallet_handle_, kKWalletFolder, kKeyName, product_name_);
  } else if (CanCreateSecret()) {
    GenerateAndWriteKWalletPassword();
  }
}

void FreedesktopSecretKeyProvider::OnKWalletReadPassword(
    dbus_utils::CallMethodResultSig<"s"> secret_reply) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!secret_reply.has_value()) {
    FinalizeFailure();
    return;
  }

  std::string secret = std::move(std::get<0>(secret_reply.value()));
  if (secret.empty()) {
    // The synchronous KWallet backend generates a new password if the
    // existing one is empty, so that logic is duplicated here.
    LOG(ERROR) << "Existing KWallet password is empty. Generating a new one.";
    GenerateAndWriteKWalletPassword();
    return;
  }

  DeriveKeyFromSecret(base::as_byte_span(secret));
}

void FreedesktopSecretKeyProvider::GenerateAndWriteKWalletPassword() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto secret = base::MakeRefCounted<base::RefCountedString>(
      base::Base64Encode(base::RandBytesAsVector(kSecretLengthBytes)));
  CallMethod<"issss", "i">(
      kwallet_proxy_, kKWalletInterface, kKWalletMethodWritePassword,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnKWalletWritePassword,
                     weak_ptr_factory_.GetWeakPtr(), secret),
      kwallet_handle_, kKWalletFolder, kKeyName, secret->as_string(),
      product_name_);
}

void FreedesktopSecretKeyProvider::OnKWalletWritePassword(
    scoped_refptr<base::RefCountedMemory> generated_secret,
    dbus_utils::CallMethodResultSig<"i"> return_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!return_code.has_value()) {
    FinalizeFailure();
    return;
  }

  int32_t kwallet_code = std::get<0>(return_code.value());
  if (kwallet_code != 0) {
    LOG(ERROR) << "KWallet writePassword failed with code: " << kwallet_code;
    FinalizeFailure();
    return;
  }

  DeriveKeyFromSecret(*generated_secret);
}

void FreedesktopSecretKeyProvider::CreateItem(
    scoped_refptr<base::RefCountedMemory> secret) {
  std::map<std::string, std::string> attributes{
      {kApplicationAttributeKey, kAppName},
      {kSchemaAttributeKey, kSchemaAttributeValue}};

  std::map<std::string, dbus_utils::Variant> props;
  props.emplace(kSecretItemAttributesProperty,
                dbus_utils::Variant::Wrap<"a{ss}">(std::move(attributes)));
  props.emplace(kSecretItemLabelProperty,
                dbus_utils::Variant::Wrap<"s">(kKeyName));

  std::vector<uint8_t> secret_bytes(secret->begin(), secret->end());
  auto secret_struct =
      std::make_tuple(session_proxy_->object_path(), std::vector<uint8_t>(),
                      std::move(secret_bytes), kMimePlain);

  auto* collection_proxy = bus_->GetObjectProxy(
      kSecretServiceName, default_collection_proxy_->object_path());
  Prompter<dbus::ObjectPath>::Prompt<"a{sv}(oayays)b", "oo">(
      bus_, collection_proxy, kSecretCollectionInterface, kMethodCreateItem,
      base::BindOnce(&FreedesktopSecretKeyProvider::OnCreateItem,
                     weak_ptr_factory_.GetWeakPtr(), secret),
      GetBackendUnresponsiveCallback(), props, secret_struct, false);
}

void FreedesktopSecretKeyProvider::OnCreateItem(
    scoped_refptr<base::RefCountedMemory> secret,
    std::optional<dbus::ObjectPath> created_item) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!created_item.has_value() || created_item->value().empty()) {
    FinalizeFailure();
    return;
  }
  DeriveKeyFromSecret(*secret);
}

void FreedesktopSecretKeyProvider::DeriveKeyFromSecret(
    base::span<const uint8_t> secret) {
  static_assert(kDerivedKeySizeInBits % 8 == 0);
  std::array<uint8_t, kDerivedKeySizeInBits / 8> key_bytes;
  crypto::kdf::Pbkdf2HmacSha1(
      {kEncryptionIterations}, secret,
      base::as_byte_span(base::span_from_cstring(kSalt)), key_bytes,
      crypto::SubtlePassKey{});
  Encryptor::Key key(key_bytes, mojom::Algorithm::kAES128CBC);
  FinalizeSuccess(std::move(key));
}

void FreedesktopSecretKeyProvider::FinalizeSuccess(Encryptor::Key key) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (local_state_) {
    local_state_->SetString(kBackendPrefName, backend_);
  }
  std::move(key_callback_).Run(kEncryptionTag, std::move(key));
  CloseSession();
}

void FreedesktopSecretKeyProvider::FinalizeFailure(KeyError error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!key_callback_) {
    return;
  }
  std::move(key_callback_).Run(kEncryptionTag, base::unexpected(error));
  CloseSession();
}

void FreedesktopSecretKeyProvider::CloseSession() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (session_opened_) {
    dbus_utils::CallMethod<"", "">(session_proxy_, kSecretSessionInterface,
                                   kMethodClose, kMethodCallTimeout,
                                   base::DoNothing());
  }
  if (kwallet_handle_ != kKWalletInvalidHandle) {
    dbus_utils::CallMethod<"ibs", "i">(kwallet_proxy_, kKWalletInterface,
                                       kKWalletMethodClose, kMethodCallTimeout,
                                       base::DoNothing(), kwallet_handle_,
                                       false, product_name_);
    kwallet_handle_ = kKWalletInvalidHandle;
  }
}

}  // namespace os_crypt_async
