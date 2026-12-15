// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/variations/model/ios_chrome_variations_seed_fetcher.h"

#import <string>
#import <string_view>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/containers/fixed_flat_set.h"
#import "base/containers/to_vector.h"
#import "base/logging.h"
#import "base/metrics/histogram_functions.h"
#import "base/notreached.h"
#import "base/numerics/safe_conversions.h"
#import "base/strings/escape.h"
#import "base/strings/strcat.h"
#import "base/strings/string_split.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "build/branding_buildflags.h"
#import "components/policy/core/common/policy_loader_ios_constants.h"
#import "components/policy/policy_constants.h"
#import "components/variations/seed_response.h"
#import "components/variations/variations_switches.h"
#import "components/variations/variations_url_constants.h"
#import "components/version_info/version_info.h"
#import "ios/chrome/browser/variations/model/constants.h"
#import "ios/chrome/browser/variations/model/ios_chrome_variations_seed_fetcher+testing.h"
#import "ios/chrome/browser/variations/model/ios_chrome_variations_seed_store+fetcher.h"
#import "ios/chrome/browser/variations/model/ios_chrome_variations_seed_store.h"
#import "ios/chrome/common/channel_info.h"
#import "net/http/http_status_code.h"

namespace {

// Maximum time allowed to fetch the seed before the request is cancelled.
const base::TimeDelta kRequestTimeout = base::Seconds(1.5);
// Histogram names for seed fetch time and result.
const char kSeedFetchResultHistogram[] =
    "IOS.Variations.FirstRun.SeedFetchResult";
const char kSeedFetchTimeHistogram[] = "IOS.Variations.FirstRun.SeedFetchTime";

// Returns the static serial queue used to serialize seed fetch state accesses.
// Uses GCD because first-run seed fetching runs before Chrome's task runner
// infrastructure is initialized.
dispatch_queue_t GetSeedFetcherQueue() {
  static dispatch_once_t onceToken;
  static dispatch_queue_t queue = nil;
  dispatch_once(&onceToken, ^{
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
    const char* label = "com.google.chrome.first_run_variations_seed_manager";
#else
    const char* label = "org.chromium.first_run_variations_seed_manager";
#endif
    queue = dispatch_queue_create(label, DISPATCH_QUEUE_SERIAL);
  });
  return queue;
}

// Whether a current request for variations seed is being made.
//
// This variable exists so that only one instance of the manager updates the
// global seed at one time. It is access in the static serial queue
// "*.first_run_variations_seed_manager" at the start of each task in the queue.
// If the value is NO, it's set to YES and keep executing the task; otherwise,
// it aborts the task to make sure the fetch result won't be overridden.
static BOOL g_seed_fetching_in_progress = NO;

// Returns the platform for which a variations seed should be fetched. Considers
// the --fake-variations-platform switch.
std::string GetOsName(const std::string& forced_platform) {
  if (!forced_platform.empty()) {
    static constexpr auto kPlatforms = base::MakeFixedFlatSet<std::string_view>(
        {"android", "android_desktop", "android_webview", "chromeos", "fuchsia",
         "ios", "linux", "mac", "win"});
    if (kPlatforms.contains(forced_platform)) {
      return forced_platform;
    } else {
      DVLOG(1) << "Invalid platform provided: " << forced_platform;
    }
  }
  return "ios";
}

// Returns a copy of `value` with leading and trailing ASCII whitespace
// removed.
std::string TrimWhitespace(std::string_view value) {
  return std::string(
      base::TrimWhitespaceASCII(value, base::TrimPositions::TRIM_ALL));
}

// Returns `query` with the first `name` parameter replaced by `value`, or with
// it appended if absent, mirroring `net::AppendOrReplaceQueryParameter()`.
std::string AppendOrReplaceQueryParameter(std::string_view query,
                                          std::string_view name,
                                          std::string_view value) {
  const std::string parameter = base::StrCat(
      {name, "=", base::EscapeQueryParamValue(value, /*use_plus=*/true)});
  std::vector<std::string_view> pairs = base::SplitStringPiece(
      query, "&", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  bool replaced = false;
  for (std::string_view& pair : pairs) {
    if (!replaced && pair.substr(0, pair.find('=')) == name) {
      pair = parameter;
      replaced = true;
    }
  }
  if (!replaced) {
    pairs.push_back(parameter);
  }
  return base::JoinString(pairs, "&");
}

}  // namespace

@implementation IOSChromeVariationsSeedFetcher {
  // Whether the current binary should fetch Finch seed for experiment purpose.
  // Accessed on the main thread.
  BOOL _fetchingEnabled;

  // The variations server domain name. Accessed on the main thread.
  std::string _variationsDomain;

  // The forced channel and platform strings retrieved from the command line.
  // Accessed on the main thread.
  std::string _forcedChannel;
  std::string _forcedPlatform;

  // The `VariationsRestrictParameter` MDM policy value. Initialized on the
  // main thread and read on the static serial queue
  // `*.first_run_variations_seed_manager`.
  std::string _restrictParameter;

  // The timestamp when the current seed request starts. This is used for metric
  // reporting, and will be reset to null value when the request finishes.
  // Accessed in the static serial queue "*.first_run_variations_seed_manager".
  base::Time _startTimeOfOngoingSeedRequest;
}

#pragma mark - Public

- (instancetype)initWithArguments:(NSArray<NSString*>*)arguments {
  self = [super init];
  if (self) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
    _fetchingEnabled = YES;
#else
    _fetchingEnabled = NO;
#endif
    _variationsDomain = variations::kDefaultServerUrl;
    _forcedChannel = std::string();
    _forcedPlatform = std::string();
    _restrictParameter = std::string();

    NSDictionary* managedConfig = [[NSUserDefaults standardUserDefaults]
        dictionaryForKey:kPolicyLoaderIOSConfigurationKey];
    if (managedConfig) {
      NSString* restrictParam =
          base::apple::ObjCCast<NSString>(managedConfig[base::SysUTF8ToNSString(
              policy::key::kVariationsRestrictParameter)]);
      if (restrictParam) {
        _restrictParameter =
            TrimWhitespace(base::SysNSStringToUTF8(restrictParam));
      }
    }

    std::string url_switch =
        base::StrCat({"--", variations::switches::kVariationsServerURL, "="});
    std::string channel_switch =
        base::StrCat({"--", variations::switches::kFakeVariationsChannel, "="});
    std::string platform_switch = base::StrCat(
        {"--", variations::switches::kFakeVariationsPlatform, "="});
    for (NSString* a in arguments) {
      std::string arg_string = base::SysNSStringToUTF8(a);

      // Use a view of `arg_string`to avoid unnecessary substr copies.
      std::string_view arg(arg_string);

      if (base::StartsWith(arg, url_switch)) {
        _variationsDomain = arg.substr(url_switch.size());
        if (!_fetchingEnabled && !_variationsDomain.empty()) {
          _fetchingEnabled = YES;
        }
      } else if (base::StartsWith(arg, channel_switch)) {
        _forcedChannel = TrimWhitespace(arg.substr(channel_switch.size()));
      } else if (base::StartsWith(arg, platform_switch)) {
        _forcedPlatform = TrimWhitespace(arg.substr(platform_switch.size()));
      }
    }
  }
  return self;
}

- (instancetype)init {
  return [self initWithArguments:[[NSProcessInfo processInfo] arguments]];
}

- (void)startSeedFetch {
  if (!_fetchingEnabled) {
    // Stops executing if seed fetching is disabled.
    [self completeSeedFetchWithSeed:nullptr success:NO];
    return;
  }
  // Adds the task of fetching the seed to the static serial queue and returns
  // immediately.
  __weak IOSChromeVariationsSeedFetcher* weakSelf = self;
  dispatch_async(GetSeedFetcherQueue(), ^{
    [weakSelf startSeedFetchOnSerialQueue];
  });
}

#pragma mark - Private

// The URL of the variations server, including query parameters that identifies
// the request initiator. Accessed in the static serial queue
// "*.first_run_variations_seed_manager".
- (NSURL*)variationsURL {
  // Uses Foundation URL types because this runs before web schemes are
  // registered, when the `url` library's scheme registry must not be read.
  NSURLComponents* components = [NSURLComponents
      componentsWithString:base::SysUTF8ToNSString(_variationsDomain)];
  // Malformed `--variations-server-url` values yield no request URL.
  if (!components.scheme.length || !components.host.length) {
    return nil;
  }
  // Gives hierarchical URLs a root path, matching Chrome's URL
  // canonicalization.
  if (!components.percentEncodedPath.length) {
    components.percentEncodedPath = @"/";
  }
  std::string query =
      base::SysNSStringToUTF8(components.percentEncodedQuery ?: @"");
  // Construct the variations seed request URL with `osname` and `milestone`,
  // plus optional `channel` and `restrict` (from the
  // `VariationsRestrictParameter` MDM policy) parameters.
  query = AppendOrReplaceQueryParameter(query, "osname",
                                        GetOsName(_forcedPlatform));
  query = AppendOrReplaceQueryParameter(query, "milestone",
                                        version_info::GetMajorVersionNumber());
  const std::string channel =
      _forcedChannel.empty()
          ? (GetChannel() != version_info::Channel::UNKNOWN ? GetChannelString()
                                                            : "")
          : _forcedChannel;
  if (!channel.empty()) {
    query = AppendOrReplaceQueryParameter(query, "channel", channel);
  }
  if (!_restrictParameter.empty()) {
    query =
        AppendOrReplaceQueryParameter(query, "restrict", _restrictParameter);
  }
  components.percentEncodedQuery = base::SysUTF8ToNSString(query);
  return components.URL;
}

// Starts the actual seed fetch on the static serial queue
// `*.first_run_variations_seed_manager`, asserting that no other fetch is in
// progress.
- (void)startSeedFetchOnSerialQueue {
  dispatch_assert_queue(GetSeedFetcherQueue());
  CHECK(!g_seed_fetching_in_progress)
      << "SeedFetch started while already in progress";
  [self doActualFetch];
}

// Helper method for `startSeedFetchOnSerialQueue` that initiates an HTTPS
// request to the Finch server on the thread it is invoked on.
//
// Note that if this method is invoked, the seed would be fetched regardless of
// `_fetchingEnabled`, so please use with caution.
- (void)doActualFetch {
  g_seed_fetching_in_progress = YES;
  NSMutableURLRequest* request = [NSMutableURLRequest
       requestWithURL:[self variationsURL]
          cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
      timeoutInterval:kRequestTimeout.InSecondsF()];
  // Pass only "gzip" as an accepted format. Do not pass delta compression
  // ("x-bm"), as it is not applicable on first run (since there is no
  // existing seed).
  [request setValue:@"gzip" forHTTPHeaderField:@"A-IM"];
  // Advertise the pinned verification key IDs supported by this client
  // (1, 2, 3 = hybrid ECDSA P-256 + ML-DSA-44 PQ keys; 0 = legacy ECDSA P-256
  // fallback) so the server can return a post-quantum seed signature.
  [request setValue:base::SysUTF8ToNSString(
                        variations::kSupportedSeedKeyIdsWithLegacy)
      forHTTPHeaderField:base::SysUTF8ToNSString(
                             variations::kSeedKeyIdsHeaderName)];
  // Retain `self` in the completion handler and serial-queue block so that
  // `g_seed_fetching_in_progress` is always reset, metrics are logged, and the
  // fetched seed is stored even if the caller releases the fetcher mid-flight.
  // There is no retain cycle because `self` does not hold `task` or the queue.
  NSURLSessionDataTask* task = [[NSURLSession sharedSession]
      dataTaskWithRequest:request
        completionHandler:^(NSData* data, NSURLResponse* response,
                            NSError* error) {
          // Dispatch completion handling onto the fetcher's serial queue so
          // that `g_seed_fetching_in_progress` and
          // `_startTimeOfOngoingSeedRequest` are only mutated on that queue.
          dispatch_async(GetSeedFetcherQueue(), ^{
            [self seedRequestDidCompleteWithData:data
                                        response:(NSHTTPURLResponse*)response
                                           error:error];
          });
        }];
  _startTimeOfOngoingSeedRequest = base::Time::Now();
  [task resume];
}

// Completion handler of a URL session task. It generates the seed using the
// HTTPS response sent back from the Finch server, stores them in the shared
// seed, and records relevant metrics. Invoked in the static serial queue
// "*.first_run_variations_seed_manager".
- (void)seedRequestDidCompleteWithData:(NSData*)data
                              response:(NSHTTPURLResponse*)httpResponse
                                 error:(NSError*)error {
  // Normally net::HTTP_NOT_MODIFIED should be considered as a
  // successful response, but it is not expected when the request does
  // not contain "If-None-Match" header.
  BOOL success = error == nil && httpResponse.statusCode == net::HTTP_OK;
  IOSSeedFetchException exception = IOSSeedFetchException::kNotApplicable;
  std::unique_ptr<variations::SeedResponse> seed;
  if (success) {
    DCHECK(!_startTimeOfOngoingSeedRequest.is_null());
    base::UmaHistogramTimes(kSeedFetchTimeHistogram,
                            base::Time::Now() - _startTimeOfOngoingSeedRequest);
    seed = [self seedResponseForHTTPResponse:httpResponse data:data];
    if (!seed) {
      // Currently, only the IM header is mandatory to create a first run
      // seed, and is the only possible reason that a seed is downloaded but
      // not created.
      exception = IOSSeedFetchException::kInvalidIMHeader;
      success = NO;
    }
  } else if (error.code == NSURLErrorTimedOut) {
    exception = IOSSeedFetchException::kHTTPSRequestTimeout;
  } else if (error.code == NSURLErrorBadURL ||
             error.code == NSURLErrorDNSLookupFailed ||
             error.code == NSURLErrorCannotFindHost) {
    exception = IOSSeedFetchException::kHTTPSRequestBadUrl;
  }
  _startTimeOfOngoingSeedRequest = base::Time();
  g_seed_fetching_in_progress = NO;

  // Log seed fetch result on UMA, store the seed, and notify delegate on the
  // main queue.
  int seedFetchResultValue = exception == IOSSeedFetchException::kNotApplicable
                                 ? static_cast<int>(httpResponse.statusCode)
                                 : static_cast<int>(exception);
  base::UmaHistogramSparse(kSeedFetchResultHistogram, seedFetchResultValue);
  [self completeSeedFetchWithSeed:std::move(seed) success:success];
}

// Generates and returns the SeedResponse by parsing the HTTP response returned
// by the variations server. Returns `nil` if the HTTP response is invalid.
// Invoked in the completion handler of a URL session task.
- (std::unique_ptr<variations::SeedResponse>)
    seedResponseForHTTPResponse:(NSHTTPURLResponse*)httpResponse
                           data:(NSData*)data {
  NSString* signature =
      [httpResponse valueForHTTPHeaderField:@"X-Seed-Signature"];
  NSString* country = [httpResponse valueForHTTPHeaderField:@"X-Country"];
  NSString* geoLevel1 = [httpResponse valueForHTTPHeaderField:@"X-Geo-Level-1"];
  NSString* dateString = [httpResponse valueForHTTPHeaderField:@"Date"];
  base::Time date;
  BOOL dateParsed = base::Time::FromUTCString(
      base::SysNSStringToUTF8(dateString).c_str(), &date);
  base::UmaHistogramBoolean("Variations.SeedDateMissing", !dateParsed);
  if (dateParsed) {
    base::UmaHistogramCustomCounts(
        "Variations.SeedDateClockSkew",
        base::saturated_cast<int>(
            (base::Time::Now() - date).magnitude().InSeconds()),
        1, base::checked_cast<int>(base::Days(30).InSeconds()), 50);
  }

  // Returned seed should have been gzip compressed.
  NSCharacterSet* whitespace = [NSCharacterSet whitespaceCharacterSet];
  NSPredicate* nonEmpty = [NSPredicate
      predicateWithBlock:^BOOL(NSString* im, NSDictionary* bindings) {
        return [[im stringByTrimmingCharactersInSet:whitespace] length] > 0;
      }];
  NSArray<NSString*>* instanceManipulations = [[[httpResponse
      valueForHTTPHeaderField:@"IM"] componentsSeparatedByString:@","]
      filteredArrayUsingPredicate:nonEmpty];
  // Only gzip compressed data is supported on first run seed fetching with
  // "gzip" specified in the request.
  if ([instanceManipulations count] == 1 &&
      [[instanceManipulations[0] stringByTrimmingCharactersInSet:whitespace]
          isEqualToString:@"gzip"]) {
    auto seed = std::make_unique<variations::SeedResponse>();
    if (data) {
      seed->data = base::ToVector(base::apple::NSDataToSpan(data));
    }
    if (dateParsed) {
      seed->date = date;
    }
    seed->signature = base::SysNSStringToUTF8(signature);
    seed->country = base::SysNSStringToUTF8(country);
    seed->geo_level1 = base::SysNSStringToUTF8(geoLevel1);
    seed->is_gzip_compressed = YES;
    return seed;
  }
  return nullptr;
}

// Stores `seed` (if non-null) in `IOSChromeVariationsSeedStore` and notifies
// the delegate of `success` on the main queue. `IOSChromeVariationsSeedStore`
// is main-thread-only, so seed ownership is transferred onto the main queue
// here rather than mutating the store from the fetcher's background queue.
- (void)completeSeedFetchWithSeed:
            (std::unique_ptr<variations::SeedResponse>)seed
                          success:(BOOL)success {
  __block std::unique_ptr<variations::SeedResponse> seed_to_store =
      std::move(seed);
  __weak IOSChromeVariationsSeedFetcher* weakSelf = self;
  dispatch_async(dispatch_get_main_queue(), ^{
    if (seed_to_store) {
      [IOSChromeVariationsSeedStore updateSharedSeed:std::move(seed_to_store)];
    }
    [weakSelf.delegate
        variationsSeedFetcherDidCompleteFetchWithSuccess:success];
  });
}

// Invoked by the testing code to reset the fetching status after each test. DO
// NOT INVOKE IN PRODUCTION CODE.
+ (void)resetFetchingStatusForTesting {
  dispatch_sync(GetSeedFetcherQueue(), ^{
    g_seed_fetching_in_progress = NO;
  });
}

@end
