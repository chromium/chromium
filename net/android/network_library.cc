// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/android/network_library.h"

#include <android/multinetwork.h>
#include <dlfcn.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/android/android_info.h"
#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/native_library.h"
#include "base/notreached.h"
#include "base/scoped_clear_last_error.h"
#include "base/strings/string_split.h"
#include "base/strings/utf_string_conversions.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "net/base/cronet_buildflags.h"
#include "net/base/features.h"
#include "net/base/net_errors.h"
#include "net/base/network_handle.h"
#include "net/dns/public/dns_protocol.h"

#if BUILDFLAG(CRONET_FOR_AOSP_BUILD)
#include <android/net/address_sorter.h>

#include "base/containers/to_vector.h"
#include "base/metrics/histogram_macros.h"
#endif  // BUILDFLAG(CRONET_FOR_AOSP_BUILD)

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "net/net_jni_headers/AndroidNetworkLibrary_jni.h"
#include "net/net_jni_headers/DnsStatus_jni.h"

using base::android::AttachCurrentThread;
using base::android::ConvertJavaStringToUTF8;
using base::android::ConvertUTF8ToJavaString;
using base::android::ScopedJavaLocalRef;
using base::android::ToJavaByteArray;

namespace net::android {

BASE_FEATURE(kPropagateStrictEchMode,
#if BUILDFLAG(CRONET_BUILD)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

std::vector<std::string> GetUserAddedRoots() {
  JNIEnv* env = AttachCurrentThread();
  return Java_AndroidNetworkLibrary_getUserAddedRoots(env);
}

void VerifyX509CertChain(const std::vector<std::string>& cert_chain,
                         std::string_view auth_type,
                         std::string_view host,
                         std::string_view ocsp_response,
                         std::string_view sct_list,
                         CertVerifyStatusAndroid* status,
                         bool* is_issued_by_known_root,
                         std::vector<std::string>* verified_chain) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<jstring> auth_string =
      ConvertUTF8ToJavaString(env, auth_type);
  DCHECK(!auth_string.is_null());

  ScopedJavaLocalRef<jstring> host_string =
      ConvertUTF8ToJavaString(env, host);
  DCHECK(!host_string.is_null());

  ScopedJavaLocalRef<jbyteArray> ocsp_response_byte;
  ScopedJavaLocalRef<jbyteArray> sct_list_byte;
  if (base::FeatureList::IsEnabled(
          features::kUseCertTransparencyAwareApiForOsCertVerify)) {
    // We also don't want to pass down an empty OCSP response or SCT list array
    // because the platform cert verifier expects null when there's no OCSP
    // response or SCT list.
    if (!ocsp_response.empty()) {
      ocsp_response_byte = ToJavaByteArray(env, ocsp_response);
    }
    if (!sct_list.empty()) {
      sct_list_byte = ToJavaByteArray(env, sct_list);
    }
  }

  ScopedJavaLocalRef<jobject> result =
      Java_AndroidNetworkLibrary_verifyServerCertificates(
          env, cert_chain, auth_string, host_string, ocsp_response_byte,
          sct_list_byte);

  ExtractCertVerifyResult(result, status, is_issued_by_known_root,
                          verified_chain);
}

std::optional<std::vector<uint8_t>> GetRequestedTrustAnchorIds(
    std::string_view host) {
  TRACE_EVENT0("net", "AndroidNetworkLibrary::GetRequestedTrustAnchorIds");
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jbyteArray> java_ids =
      Java_AndroidNetworkLibrary_getRequestedTrustAnchorIds(env,
                                                            std::string(host));
  std::optional<std::vector<uint8_t>> ids;
  if (!java_ids.is_null()) {
    ids.emplace();
    base::android::JavaByteArrayToByteVector(env, java_ids, &*ids);
  }
  return ids;
}

void AddTestRootCertificate(base::span<const uint8_t> cert) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jbyteArray> cert_array = ToJavaByteArray(env, cert);
  DCHECK(!cert_array.is_null());
  Java_AndroidNetworkLibrary_addTestRootCertificate(env, cert_array);
}

void ClearTestRootCertificates() {
  JNIEnv* env = AttachCurrentThread();
  Java_AndroidNetworkLibrary_clearTestRootCertificates(env);
}

bool IsCleartextPermitted(std::string_view host) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jstring> host_string = ConvertUTF8ToJavaString(env, host);
  return Java_AndroidNetworkLibrary_isCleartextPermitted(env, host_string);
}

EchMode GetEchMode(std::string_view host) {
  // DomainEncryptionMode was introduced in Android CINNAMON_BUN.
  // Return default value early to avoid JNI overhead.
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_CINNAMON_BUN) {
    return EchMode::kOpportunistic;
  }

  JNIEnv* env = AttachCurrentThread();
  EchMode mode = static_cast<EchMode>(
      Java_AndroidNetworkLibrary_getEchMode(env, std::string(host)));
  if (!base::FeatureList::IsEnabled(kPropagateStrictEchMode) &&
      mode == EchMode::kStrict) {
    return EchMode::kOpportunistic;
  }
  return mode;
}

bool HaveOnlyLoopbackAddresses() {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  JNIEnv* env = AttachCurrentThread();
  return Java_AndroidNetworkLibrary_haveOnlyLoopbackAddresses(env);
}

bool GetMimeTypeFromExtension(std::string_view extension, std::string* result) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<jstring> extension_string =
      ConvertUTF8ToJavaString(env, extension);
  ScopedJavaLocalRef<jstring> ret =
      Java_AndroidNetworkLibrary_getMimeTypeFromExtension(env,
                                                          extension_string);

  if (!ret.obj())
    return false;
  *result = ConvertJavaStringToUTF8(ret);
  return true;
}

std::string GetTelephonyNetworkOperator() {
  return base::android::ConvertJavaStringToUTF8(
      Java_AndroidNetworkLibrary_getNetworkOperator(
          base::android::AttachCurrentThread()));
}

bool GetIsRoaming() {
  return Java_AndroidNetworkLibrary_getIsRoaming(
      base::android::AttachCurrentThread());
}

bool GetIsCaptivePortal() {
  return Java_AndroidNetworkLibrary_getIsCaptivePortal(
      base::android::AttachCurrentThread());
}

std::string GetWifiSSID() {
  return base::android::ConvertJavaStringToUTF8(
      Java_AndroidNetworkLibrary_getWifiSSID(
          base::android::AttachCurrentThread()));
}

void SetWifiEnabledForTesting(bool enabled) {
  Java_AndroidNetworkLibrary_setWifiEnabledForTesting(
      base::android::AttachCurrentThread(), enabled);
}

std::optional<int32_t> GetWifiSignalLevel() {
  const int count_buckets = 5;
  int signal_strength = Java_AndroidNetworkLibrary_getWifiSignalLevel(
      base::android::AttachCurrentThread(), count_buckets);
  if (signal_strength < 0)
    return std::nullopt;
  DCHECK_LE(0, signal_strength);
  DCHECK_GE(count_buckets - 1, signal_strength);

  return signal_strength;
}

namespace {

bool GetDnsServersInternal(JNIEnv* env,
                           const base::android::JavaRef<jobject>& dns_status,
                           std::vector<IPEndPoint>* dns_servers,
                           bool* dns_over_tls_active,
                           std::string* dns_over_tls_hostname,
                           std::vector<std::string>* search_suffixes) {
  // Parse the DNS servers.
  std::vector<std::vector<uint8_t>> dns_servers_data =
      Java_DnsStatus_getDnsServers(env, dns_status);
  for (const std::vector<uint8_t>& dns_address_data : dns_servers_data) {
    IPAddress dns_address(dns_address_data);
    IPEndPoint dns_server(dns_address, dns_protocol::kDefaultPort);
    dns_servers->push_back(dns_server);
  }

  *dns_over_tls_active = Java_DnsStatus_getPrivateDnsActive(env, dns_status);
  *dns_over_tls_hostname = base::android::ConvertJavaStringToUTF8(
      Java_DnsStatus_getPrivateDnsServerName(env, dns_status));

  std::string search_suffixes_str = base::android::ConvertJavaStringToUTF8(
      Java_DnsStatus_getSearchDomains(env, dns_status));
  *search_suffixes =
      base::SplitString(search_suffixes_str, ",", base::TRIM_WHITESPACE,
                        base::SPLIT_WANT_NONEMPTY);

  return !dns_servers->empty();
}

}  // namespace

bool GetCurrentDnsServers(std::vector<IPEndPoint>* dns_servers,
                          bool* dns_over_tls_active,
                          std::string* dns_over_tls_hostname,
                          std::vector<std::string>* search_suffixes) {
  if (!base::android::IsJavaAvailable()) {
    return false;
  }
  JNIEnv* env = AttachCurrentThread();
  // Get the DNS status for the current default network.
  ScopedJavaLocalRef<jobject> result =
      Java_AndroidNetworkLibrary_getCurrentDnsStatus(env);
  if (result.is_null())
    return false;
  return GetDnsServersInternal(env, result, dns_servers, dns_over_tls_active,
                               dns_over_tls_hostname, search_suffixes);
}

bool GetDnsServersForNetwork(std::vector<IPEndPoint>* dns_servers,
                             bool* dns_over_tls_active,
                             std::string* dns_over_tls_hostname,
                             std::vector<std::string>* search_suffixes,
                             handles::NetworkHandle network) {
  DCHECK_GE(base::android::android_info::sdk_int(),
            base::android::android_info::SDK_VERSION_P);

  if (!base::android::IsJavaAvailable()) {
    return false;
  }
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobject> result =
      Java_AndroidNetworkLibrary_getDnsStatusForNetwork(env, network);
  if (result.is_null())
    return false;
  return GetDnsServersInternal(env, result, dns_servers, dns_over_tls_active,
                               dns_over_tls_hostname, search_suffixes);
}

bool ReportBadDefaultNetwork() {
  if (!base::android::IsJavaAvailable()) {
    return false;
  }
  return Java_AndroidNetworkLibrary_reportBadDefaultNetwork(
      AttachCurrentThread());
}

void TagSocket(SocketDescriptor socket, uid_t uid, int32_t tag) {
  Java_AndroidNetworkLibrary_tagSocket(AttachCurrentThread(), socket, uid, tag);
}

namespace {

using MarshmallowSetNetworkForSocket = int (*)(int64_t net_id, int socket_fd);

MarshmallowSetNetworkForSocket GetMarshmallowSetNetworkForSocket() {
  // On Android M and newer releases use supported NDK API.
  base::FilePath file(base::GetNativeLibraryName("android"));
  // See declaration of android_setsocknetwork() here:
  // http://androidxref.com/6.0.0_r1/xref/development/ndk/platforms/android-M/include/android/multinetwork.h#65
  // Function cannot be called directly as it will cause app to fail to load on
  // pre-marshmallow devices.
  void* dl = dlopen(file.value().c_str(), RTLD_NOW);
  return reinterpret_cast<MarshmallowSetNetworkForSocket>(
      dlsym(dl, "android_setsocknetwork"));
}

}  // namespace

int BindToNetwork(SocketDescriptor socket, handles::NetworkHandle network) {
  DCHECK_NE(socket, kInvalidSocket);
  if (network == handles::kInvalidNetworkHandle)
    return ERR_INVALID_ARGUMENT;

  if (handles::GetEmulateNetworkBindingForTesting()) {
    return OK;
  }

  int rv;
  static MarshmallowSetNetworkForSocket marshmallow_set_network_for_socket =
      GetMarshmallowSetNetworkForSocket();
  if (!marshmallow_set_network_for_socket) {
    return ERR_NOT_IMPLEMENTED;
  }
  const base::ElapsedTimer timer;
  rv = marshmallow_set_network_for_socket(network, socket);
  if (rv) {
    rv = errno;
  }
  base::UmaHistogramCustomMicrosecondsTimes(
      "Net.Android.BindToNetworkDuration", timer.Elapsed(),
      base::Microseconds(1), base::Seconds(1), 50);
  // If |network| has since disconnected, |rv| will be ENONET.  Surface this as
  // ERR_NETWORK_CHANGED, rather than MapSystemError(ENONET) which gives back
  // the less descriptive ERR_FAILED.
  if (rv == ENONET)
    return ERR_NETWORK_CHANGED;
  return MapSystemError(rv);
}

namespace {

using MarshmallowGetAddrInfoForNetwork = int (*)(int64_t network,
                                                 const char* node,
                                                 const char* service,
                                                 const struct addrinfo* hints,
                                                 struct addrinfo** res);

MarshmallowGetAddrInfoForNetwork GetMarshmallowGetAddrInfoForNetwork() {
  // On Android M and newer releases use supported NDK API.
  base::FilePath file(base::GetNativeLibraryName("android"));
  // See declaration of android_getaddrinfofornetwork() here:
  // https://developer.android.com/ndk/reference/group/networking#android_getaddrinfofornetwork
  // Function cannot be called directly as it will cause app to fail to load on
  // pre-marshmallow devices.
  void* dl = dlopen(file.value().c_str(), RTLD_NOW);
  return reinterpret_cast<MarshmallowGetAddrInfoForNetwork>(
      dlsym(dl, "android_getaddrinfofornetwork"));
}

}  // namespace

NET_EXPORT_PRIVATE int GetAddrInfoForNetwork(handles::NetworkHandle network,
                                             const char* node,
                                             const char* service,
                                             const struct addrinfo* hints,
                                             struct addrinfo** res) {
  if (network == handles::kInvalidNetworkHandle) {
    errno = EINVAL;
    return EAI_SYSTEM;
  }

  static MarshmallowGetAddrInfoForNetwork get_addrinfo_for_network =
      GetMarshmallowGetAddrInfoForNetwork();
  if (!get_addrinfo_for_network) {
    errno = ENOSYS;
    return EAI_SYSTEM;
  }

  return get_addrinfo_for_network(network, node, service, hints, res);
}

void RegisterQuicConnectionClosePayload(int fd, base::span<uint8_t> payload) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jbyteArray> payload_array = ToJavaByteArray(env, payload);
  DCHECK(!payload_array.is_null());
  Java_AndroidNetworkLibrary_registerQuicConnectionClosePayload(env, fd,
                                                                payload_array);
}

void UnregisterQuicConnectionClosePayload(int fd) {
  JNIEnv* env = AttachCurrentThread();
  Java_AndroidNetworkLibrary_unregisterQuicConnectionClosePayload(env, fd);
}

#if BUILDFLAG(CRONET_FOR_AOSP_BUILD)
namespace {

net_handle_t MapNetworkHandle(handles::NetworkHandle network) {
  if (network == handles::kInvalidNetworkHandle) {
    return NETWORK_UNSPECIFIED;
  }
  return static_cast<net_handle_t>(network);
}

}  // namespace
#endif  // BUILDFLAG(CRONET_FOR_AOSP_BUILD)

base::expected<std::vector<IPAddress>, Error> SortAddresses(
    handles::NetworkHandle network,
    const std::vector<IPAddress>& addresses) {
#if BUILDFLAG(CRONET_FOR_AOSP_BUILD)
  std::vector<std::string> str_addresses =
      base::ToVector(addresses, &IPAddress::ToString);

  auto sorted_str_addresses = [&] {
    SCOPED_UMA_HISTOGRAM_TIMER_MICROS("Net.Android.SortAddressesDuration");
    return ::android::net::sortAddresses(MapNetworkHandle(network),
                                         str_addresses);
  }();
  if (!sorted_str_addresses.has_value()) {
    return base::unexpected(MapSystemError(sorted_str_addresses.error()));
  }

  std::vector<IPAddress> result;
  result.reserve(sorted_str_addresses->size());
  for (const auto& str_addr : *sorted_str_addresses) {
    auto parsed_addr = IPAddress::FromIPLiteral(str_addr);
    if (!parsed_addr) {
      return base::unexpected(ERR_FAILED);
    }
    result.push_back(std::move(*parsed_addr));
  }
  return result;
#else
  NOTREACHED() << "SortAddresses is only supported in Cronet for AOSP builds.";
#endif  // BUILDFLAG(CRONET_FOR_AOSP_BUILD)
}

namespace {

using AndroidGetNetworkBlockedReason = int (*)(int fd);

AndroidGetNetworkBlockedReason GetAndroidGetNetworkBlockedReason() {
  base::FilePath file(base::GetNativeLibraryName("android"));
  void* dl = dlopen(file.value().c_str(), RTLD_NOW);
  if (!dl) {
    return nullptr;
  }
  return reinterpret_cast<AndroidGetNetworkBlockedReason>(
      dlsym(dl, "android_getnetworkblockedreason"));
}

NetworkBlockedReason GetNetworkBlockedReasonWithWeakSymbol(int fd) {
  if (__builtin_available(android 37, *)) {
    if (!base::FeatureList::IsEnabled(features::kLocalNetworkPermissionCheck)) {
      return NetworkBlockedReason::kNone;
    }
#if __ANDROID_API__ < 37
    // Preview/canary OS images (`codename != "REL"`) make
    // `__builtin_available()` return true even before `libandroid.so` exports
    // this symbol. Guarded by `__ANDROID_API__ < 37` because on API 37+
    // (e.g., `riscv64`) the symbol is strongly linked and a null check fails
    // `-Waddress`.
    if (&android_getnetworkblockedreason == nullptr) {
      return NetworkBlockedReason::kNone;
    }
#endif
    if (android_getnetworkblockedreason(fd) ==
        ANDROID_NETWORK_BLOCKED_REASON_LNP) {
      return NetworkBlockedReason::kLnp;
    }
  }
  return NetworkBlockedReason::kNone;
}

}  // namespace

NetworkBlockedReason GetNetworkBlockedReason(int fd) {
  // Callers (such as `TCPSocketPosix`) inspect `errno` after
  // `MapConnectError()` returns, so preserve `errno` across
  // `base::FeatureList::IsEnabled()` (which may invoke trial observers),
  // `__builtin_available()`, and the NDK / `dlopen()` calls.
  base::ScopedClearLastError scoped_clear_last_error;
  if (base::FeatureList::IsEnabled(
          features::kAvoidDlopenForNetworkBlockedReason)) {
    return GetNetworkBlockedReasonWithWeakSymbol(fd);
  }
  static AndroidGetNetworkBlockedReason get_network_blocked_reason =
      GetAndroidGetNetworkBlockedReason();
  if (!base::FeatureList::IsEnabled(features::kLocalNetworkPermissionCheck)) {
    return NetworkBlockedReason::kNone;
  }
  if (!get_network_blocked_reason) {
    return NetworkBlockedReason::kNone;
  }
  int reason = get_network_blocked_reason(fd);
  if (reason == static_cast<int>(NetworkBlockedReason::kLnp)) {
    return NetworkBlockedReason::kLnp;
  }
  return NetworkBlockedReason::kNone;
}

}  // namespace net::android

DEFINE_JNI(AndroidNetworkLibrary)
DEFINE_JNI(DnsStatus)
