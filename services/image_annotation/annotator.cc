// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/image_annotation/annotator.h"

#include <algorithm>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/containers/fixed_flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/to_string.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/google/core/common/google_util.h"
#include "components/manta/anchovy/anchovy_requests.h"
#include "components/manta/manta_status.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/image_annotation/image_annotation_metrics.h"
#include "services/image_annotation/public/mojom/image_annotation.mojom-forward.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "ui/accessibility/accessibility_features.h"
#include "url/gurl.h"

namespace image_annotation {

namespace {

constexpr size_t kImageAnnotationMaxResponseSize = 1024 * 1024;  // 1MB.
constexpr size_t kServerLangsMaxResponseSize = 1024;             // 1KB.

constexpr auto kAnnotationTypes =
    base::MakeFixedFlatMap<std::string_view, mojom::AnnotationType>({
        {manta::anchovy::kTypeOcr, mojom::AnnotationType::kOcr},
        {manta::anchovy::kTypeCaption, mojom::AnnotationType::kCaption},
        {manta::anchovy::kTypePrimaryCaption, mojom::AnnotationType::kCaption},
        {manta::anchovy::kTypeLabel, mojom::AnnotationType::kLabel},
    });

// Traffic annotation for legacy image annotation requests when
// `features::kImageDescriptionsAlternateRouting` is disabled.
net::NetworkTrafficAnnotationTag GetTrafficAnnotation() {
  return net::DefineNetworkTrafficAnnotation("image_annotation", R"(
        semantics {
          sender: "Get Image Descriptions from Google"
          description:
            "Chrome can provide image labels (which include detected objects, "
            "extracted text and generated captions) to screen readers (for "
            "visually-impaired users) by sending images to Google's servers. "
            "If image labeling is enabled for a page, Chrome will send the "
            "URLs and pixels of all images on the page to Google's servers, "
            "which will return labels for content identified inside the "
            "images. This content is made accessible to screen reading "
            "software. Chrome fetches the list of supported languages from "
            "the servers and uses that to determine what language to request "
            "descriptions in."
          trigger: "A page containing images is loaded for a user who has "
                   "automatic image labeling enabled. At most once per day, "
                   "Chrome fetches the list of supported languages as a "
                   "separate network request."
          data: "Image pixels and URLs. No user identifier is sent along with "
                "the data."
          destination: GOOGLE_OWNED_SERVICE
          api_service_name: "ckintersect-pa.googleapis.com"
          internal {
            contacts {
              email: "chrome-a11y-core@google.com"
            }
            contacts {
              owners: "//services/image_annotation/OWNERS"
            }
            contacts {
              owners: "//ui/accessibility/OWNERS"
            }
          }
          user_data {
            type: IMAGE
            type: SENSITIVE_URL
            type: WEB_CONTENT
          }
          last_reviewed: "2026-11-18"
        }
        policy {
          cookies_allowed: NO
          setting:
            "You can enable or disable this feature via the context menu "
            "for images, or via 'Get Image Descriptions' in Chrome's "
            "settings under Accessibility. This feature is disabled by default."
          chrome_policy {
            AccessibilityImageLabelsEnabled {
              AccessibilityImageLabelsEnabled: false
            }
          }
        })");
}

// Traffic annotation for Manta image description requests when
// `features::kImageDescriptionsAlternateRouting` is enabled.
net::NetworkTrafficAnnotationTag GetMantaTrafficAnnotation() {
  return net::DefineNetworkTrafficAnnotation("image_annotation_manta", R"(
        semantics {
          sender: "Get Image Descriptions from Google"
          description:
            "Chrome can provide image descriptions (including generated "
            "captions, detected objects, and extracted text) to screen "
            "readers for visually-impaired users by sending images to "
            "Google's servers. When image labeling is enabled for a page, "
            "Chrome sends the pixels of eligible images on the page along "
            "with the requested description language to Google's servers, "
            "and makes the returned descriptions accessible to screen "
            "reading software."
          trigger:
            "A page containing unlabeled images is loaded for a user who has "
            "image descriptions enabled (automatically via Accessibility "
            "settings or once via the context menu)."
          data:
            "Image pixels, the requested description language code, and "
            "Chrome client metadata (version, channel, and application "
            "locale). Image URLs, page URLs, cookies, and user identifiers "
            "are not sent."
          destination: GOOGLE_OWNED_SERVICE
          api_service_name: "aratea-pa.googleapis.com"
          internal {
            contacts {
              email: "chrome-a11y-core@google.com"
            }
            contacts {
              owners: "//services/image_annotation/OWNERS"
            }
            contacts {
              owners: "//components/manta/anchovy/OWNERS"
            }
            contacts {
              owners: "//ui/accessibility/OWNERS"
            }
          }
          user_data {
            type: IMAGE
            type: WEB_CONTENT
          }
          last_reviewed: "2026-11-18"
        }
        policy {
          cookies_allowed: NO
          setting:
            "You can enable or disable this feature via the context menu "
            "for images, or via 'Get Image Descriptions' in Chrome's "
            "settings under Accessibility. This feature is disabled by default."
          chrome_policy {
            AccessibilityImageLabelsEnabled {
              AccessibilityImageLabelsEnabled: false
            }
          }
        })");
}

std::string NormalizeLanguageCode(std::string_view language) {
  // Remove anything after a comma, in case we got more than one language
  // like "de,de-DE".
  language = language.substr(0, language.find(','));

  // Split based on underscore or dash so that we catch both
  // "zh_CN" and "zh-CN".
  const std::vector<std::string_view> tokens = base::SplitStringPiece(
      language, "-_", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY);

  if (tokens.empty()) {
    return "";
  }

  // Normalize the language portion to lowercase.
  const std::string language_only = base::ToLowerASCII(tokens[0]);

  // For every language other than "zh" (Chinese), return only the language
  // and strip the locale. Image descriptions don't changed based on locale,
  // but zh-CN and zh-TW use different character sets.
  if (tokens.size() == 1 || language_only != "zh") {
    // For the case of Hebrew, Chrome uses "he" but vss uses "iw" internally.
    // For Norwegian, vss uses "no" for all variants.
    if (language_only == "he") {
      return "iw";
    } else if (language_only == "nb" || language_only == "nn") {
      return "no";
    }
    return language_only;
  }

  // Normalize the locale to uppercase.
  std::string locale_only = base::ToUpperASCII(tokens[1]);

  // Map several Chinese locales to the two most common ones used for
  // Simplified and Traditional.
  if (locale_only == "CN" || locale_only == "HANS" || locale_only == "SG") {
    return "zh-CN";
  } else if (locale_only == "TW" || locale_only == "HANT" ||
             locale_only == "MO" || locale_only == "HK") {
    return "zh-TW";
  }

  return "zh";
}

// The server returns separate OCR results for each region of the image; we
// naively concatenate these into one response string.
//
// Returns a null pointer if there is any unexpected structure to the
// annotations message.
mojom::AnnotationPtr ParseJsonOcrAnnotation(const base::Value& ocr_engine,
                                            const double min_ocr_confidence) {
  const base::DictValue* const ocr_engine_dict = ocr_engine.GetIfDict();
  if (!ocr_engine_dict) {
    return mojom::AnnotationPtr(nullptr);
  }

  // No OCR regions is valid - it just means there is no text.
  const base::Value* const ocr_regions = ocr_engine_dict->Find("ocrRegions");
  if (!ocr_regions) {
    ReportOcrAnnotation(1.0 /* confidence */, true /* empty */);
    return mojom::Annotation::New(mojom::AnnotationType::kOcr, 1.0 /* score */,
                                  std::string() /* text */);
  }

  if (!ocr_regions->is_list()) {
    return mojom::AnnotationPtr(nullptr);
  }

  std::string all_ocr_text;
  int word_count = 0;
  double word_confidence_sum = 0.0;
  for (const base::Value& ocr_region : ocr_regions->GetList()) {
    if (!ocr_region.is_dict()) {
      continue;
    }

    const base::ListValue* const words = ocr_region.GetDict().FindList("words");
    if (!words) {
      continue;
    }

    std::string region_ocr_text;
    for (const base::Value& word : *words) {
      const base::DictValue* word_dict = word.GetIfDict();
      if (!word_dict) {
        continue;
      }

      const std::string* const detected_text =
          word_dict->FindString("detectedText");
      if (!detected_text) {
        continue;
      }

      // A confidence value of 0 or 1 is interpreted as an int and not a double.
      std::optional<double> confidence =
          word_dict->FindDouble("confidenceScore");
      if (!confidence.has_value() || *confidence < 0.0 || *confidence > 1.0) {
        continue;
      }

      if (*confidence < min_ocr_confidence) {
        continue;
      }

      if (detected_text->empty()) {
        continue;
      }

      if (!region_ocr_text.empty()) {
        region_ocr_text += " ";
      }

      region_ocr_text += *detected_text;
      ++word_count;
      word_confidence_sum += *confidence;
    }

    if (!all_ocr_text.empty() && !region_ocr_text.empty()) {
      all_ocr_text += "\n";
    }
    all_ocr_text += region_ocr_text;
  }

  const double all_ocr_confidence =
      word_count == 0 ? 1.0 : word_confidence_sum / word_count;
  ReportOcrAnnotation(all_ocr_confidence, all_ocr_text.empty());
  return mojom::Annotation::New(mojom::AnnotationType::kOcr, all_ocr_confidence,
                                all_ocr_text);
}

// Extracts annotations from the given description engine result into the second
// element of the return tuple.
//
// The first element of the return tuple will be true if the image was
// classified as containing adult content.
std::tuple<bool, std::vector<mojom::AnnotationPtr>> ParseJsonDescAnnotations(
    const base::Value& desc_engine) {
  bool adult = false;
  std::vector<mojom::AnnotationPtr> results;

  const base::DictValue* desc_engine_dict = desc_engine.GetIfDict();
  if (!desc_engine_dict) {
    return {adult, std::move(results)};
  }

  // If there is a failure reason, log it and track whether it is due to adult
  // content.
  const std::string* const failure_reason_value =
      desc_engine_dict->FindString("failureReason");
  if (failure_reason_value) {
    const DescFailureReason failure_reason =
        ParseDescFailureReason(*failure_reason_value);
    ReportDescFailure(failure_reason);
    adult = failure_reason == DescFailureReason::kAdult;
  }

  const base::DictValue* const desc_list_dict =
      desc_engine_dict->FindDict("descriptionList");
  if (!desc_list_dict) {
    return {adult, std::move(results)};
  }

  const base::ListValue* const desc_list =
      desc_list_dict->FindList("descriptions");
  if (!desc_list) {
    return {adult, std::move(results)};
  }

  for (const base::Value& desc : *desc_list) {
    const base::DictValue* const desc_dict = desc.GetIfDict();
    if (!desc_dict) {
      continue;
    }

    const std::string* const type = desc_dict->FindString("type");
    if (!type) {
      continue;
    }

    const auto type_lookup = kAnnotationTypes.find(*type);
    if (type_lookup == kAnnotationTypes.end()) {
      continue;
    }

    const std::optional<double> score = desc_dict->FindDouble("score");
    if (!score.has_value()) {
      continue;
    }

    const std::string* const text = desc_dict->FindString("text");
    if (!text) {
      continue;
    }

    ReportDescAnnotation(type_lookup->second, *score, text->empty());

    // For OCR, we allow empty text and unusual scores; at the time of writing,
    // a score of -1 is always returned for OCR.
    //
    // For other annotation types, we do not allow these cases.
    if (type_lookup->second != mojom::AnnotationType::kOcr &&
        (text->empty() || *score < 0.0 || *score > 1.0)) {
      continue;
    }

    results.push_back(
        mojom::Annotation::New(type_lookup->second, *score, *text));
  }

  return {adult, std::move(results)};
}

// Extracts annotations from the given icon engine result.
mojom::AnnotationPtr ParseJsonIconAnnotations(const base::Value& icon_engine) {
  mojom::AnnotationPtr result;
  const base::DictValue* icon_engine_dict = icon_engine.GetIfDict();
  if (!icon_engine_dict) {
    return {};
  }

  const base::ListValue* const icon_list = icon_engine_dict->FindList("icon");
  if (!icon_list) {
    return {};
  }

  for (const base::Value& icon : *icon_list) {
    const base::DictValue* icon_dict = icon.GetIfDict();
    if (!icon_dict) {
      continue;
    }

    const std::string* const icon_type = icon_dict->FindString("iconType");
    if (!icon_type) {
      continue;
    }

    std::string icon_type_value = *icon_type;

    const std::optional<double> score = icon_dict->FindDouble("score");
    if (!score.has_value()) {
      continue;
    }

    // Only return the first matching icon.
    auto type = mojom::AnnotationType::kIcon;
    return mojom::Annotation::New(type, *score, icon_type_value);
  }

  return {};
}

// Returns the integer status code for this engine, or -1 if no status can be
// extracted.
int ExtractStatusCode(const base::DictValue* const status_dict) {
  if (!status_dict) {
    return -1;
  }

  const base::Value* const code_value = status_dict->Find("code");

  // A missing code is the same as a default (i.e. OK) code.
  if (!code_value) {
    return 0;
  }

  if (!code_value->is_int()) {
    return -1;
  }
  const int code = code_value->GetInt();

#ifndef NDEBUG
  // Also log error status messages (which are helpful for debugging).
  const std::string* const message = status_dict->FindString("message");
  if (code != 0 && message) {
    DVLOG(1) << "Engine failed with status " << code << " and message '"
             << *message << "'";
  }
#endif

  return code;
}

// Attempts to extract annotation results from the server response, returning a
// map from each image ID to its annotations (if successfully extracted).
std::map<std::string, mojom::AnnotateImageResultPtr> UnpackJsonResponse(
    const base::Value& json_data,
    const double min_ocr_confidence) {
  const base::DictValue* json_dict = json_data.GetIfDict();
  if (!json_dict) {
    return {};
  }

  const base::ListValue* const results = json_dict->FindList("results");
  if (!results) {
    return {};
  }

  std::map<std::string, mojom::AnnotateImageResultPtr> out;
  for (const base::Value& result : *results) {
    const base::DictValue* result_dict = result.GetIfDict();
    if (!result_dict) {
      continue;
    }

    const std::string* const image_id = result_dict->FindString("imageId");
    if (!image_id) {
      continue;
    }

    const base::ListValue* const engine_results =
        result_dict->FindList("engineResults");
    if (!engine_results) {
      continue;
    }

    // We expect the engine result list to have exactly two results: one for OCR
    // and one for image descriptions. However, we "robustly" handle missing
    // engines, unknown engines (by skipping them) and repetitions (by
    // overwriting data).
    bool adult = false;
    std::vector<mojom::AnnotationPtr> annotations;
    mojom::AnnotationPtr ocr_annotation;
    mojom::AnnotationPtr icon_annotation;
    for (const base::Value& engine_result : *engine_results) {
      const base::DictValue* engine_result_dict = engine_result.GetIfDict();
      if (!engine_result_dict) {
        continue;
      }

      // A non-zero status code means the following:
      //  -1:                       The status dict could not be parsed. We
      //                            still try to parse an engine result in this
      //                            case to be robust.
      //  any other non-zero value: The status dict was parsed and contains a
      //                            known failure. We always report an error
      //                            in this case.
      const int status_code =
          ExtractStatusCode(engine_result_dict->FindDict("status"));

      const base::Value* const desc_engine =
          engine_result_dict->Find("descriptionEngine");
      const base::Value* const ocr_engine =
          engine_result_dict->Find("ocrEngine");
      const base::Value* const icon_engine =
          engine_result_dict->Find("iconEngine");

      if (desc_engine) {
        // Add description annotations and update the adult image flag.
        ReportDescStatus(status_code);

        if (status_code <= 0) {
          std::tie(adult, annotations) = ParseJsonDescAnnotations(*desc_engine);
        }
      } else if (ocr_engine) {
        // Update the specialized OCR annotations.
        ReportOcrStatus(status_code);

        if (status_code <= 0) {
          ocr_annotation =
              ParseJsonOcrAnnotation(*ocr_engine, min_ocr_confidence);
        }
      } else if (icon_engine) {
        if (status_code <= 0) {
          icon_annotation = ParseJsonIconAnnotations(*icon_engine);
        }
      }

      ReportEngineKnown(ocr_engine || desc_engine || icon_engine);
    }

    // Remove any description OCR data (which is lower quality) if we have
    // specialized OCR results.
    if (!ocr_annotation.is_null()) {
      std::erase_if(annotations, [](const mojom::AnnotationPtr& a) {
        return a->type == mojom::AnnotationType::kOcr;
      });
      annotations.push_back(std::move(ocr_annotation));
    }

    // Remove labels and captions if the image is detected
    // as an icon. Don't remove OCR as any text in the icon might
    // be useful.
    // TODO(accessibility): consider filtering some icon types here e.g.
    // information.
    if (!icon_annotation.is_null()) {
      std::erase_if(annotations, [](const mojom::AnnotationPtr& a) {
        return a->type == mojom::AnnotationType::kLabel ||
               a->type == mojom::AnnotationType::kCaption;
      });
      annotations.push_back(std::move(icon_annotation));
    }

    if (adult) {
      out[*image_id] = mojom::AnnotateImageResult::NewErrorCode(
          mojom::AnnotateImageError::kAdult);
    } else if (!annotations.empty()) {
      out[*image_id] =
          mojom::AnnotateImageResult::NewAnnotations(std::move(annotations));
    }
  }

  return out;
}

mojom::AnnotationPtr CreateAnnotationFromMantaResponse(
    const base::DictValue& result_data) {
  // The caller validates that `text`, `type` (in `kAnnotationTypes`), and a
  // non-negative `score` are present before calling this helper.
  // Uncalibrated model scores > 1.0 are clamped to [0.0, 1.0].
  const auto* text = result_data.FindString("text");
  CHECK(text);
  const auto* type = result_data.FindString("type");
  CHECK(type);
  const auto score = result_data.FindDouble("score");
  CHECK(score.has_value());

  auto itr = kAnnotationTypes.find(*type);
  CHECK(itr != kAnnotationTypes.end());

  return mojom::Annotation::New(itr->second, std::min(*score, 1.0), *text);
}

}  // namespace

constexpr char Annotator::kGoogApiKeyHeader[];

static_assert(Annotator::kDescMinDimension > 0,
              "Description engine must accept images of some sizes.");
static_assert(Annotator::kDescMaxAspectRatio > 0.0,
              "Description engine must accept images of some aspect ratios.");
static_assert(Annotator::kIconMinDimension > 0,
              "Icon engine must accept images of some sizes.");
static_assert(Annotator::kOcrMinDimension > 0,
              "OCR engine must accept images of some sizes.");
static_assert(Annotator::kOcrMaxAspectRatio > 0.0,
              "OCR engine must accept images of some aspect ratios.");
static_assert(Annotator::kDescMinDimension >= Annotator::kOcrMinDimension &&
                  Annotator::kIconMinDimension >= Annotator::kOcrMinDimension &&
                  Annotator::kDescMaxAspectRatio <=
                      Annotator::kOcrMaxAspectRatio &&
                  Annotator::kIconMaxAspectRatio <=
                      Annotator::kOcrMaxAspectRatio,
              "Description and icon policies must stay within the OCR size and "
              "aspect-ratio floor.");

Annotator::ClientRequestInfo::ClientRequestInfo(
    mojo::PendingRemote<mojom::ImageProcessor> in_image_processor,
    AnnotateImageCallback in_callback)
    : image_processor(std::move(in_image_processor)),
      callback(std::move(in_callback)) {}

Annotator::ClientRequestInfo::~ClientRequestInfo() = default;

Annotator::RequestKey::RequestKey(uint64_t in_origin_id,
                                  std::string in_source_id,
                                  std::string in_desc_lang_tag)
    : origin_id(in_origin_id),
      source_id(std::move(in_source_id)),
      desc_lang_tag(std::move(in_desc_lang_tag)) {}

Annotator::RequestKey::RequestKey(const RequestKey& other) = default;
Annotator::RequestKey::RequestKey(RequestKey&& other) = default;
Annotator::RequestKey& Annotator::RequestKey::operator=(
    const RequestKey& other) = default;
Annotator::RequestKey& Annotator::RequestKey::operator=(RequestKey&& other) =
    default;
Annotator::RequestKey::~RequestKey() = default;

std::string Annotator::RequestKey::MakeImageId() const {
  return base::NumberToString(origin_id) + " " + desc_lang_tag + " " +
         source_id;
}

Annotator::ServerRequestInfo::ServerRequestInfo(
    RequestKey in_request_key,
    const bool in_desc_requested,
    const bool in_icon_requested,
    const std::vector<uint8_t>& in_image_bytes)
    : request_key(std::move(in_request_key)),
      desc_requested(in_desc_requested),
      icon_requested(in_icon_requested),
      image_bytes(in_image_bytes) {}

Annotator::ServerRequestInfo::ServerRequestInfo(ServerRequestInfo&& other) =
    default;

Annotator::ServerRequestInfo& Annotator::ServerRequestInfo::operator=(
    ServerRequestInfo&& other) = default;

Annotator::ServerRequestInfo::~ServerRequestInfo() = default;

Annotator::Annotator(
    GURL pixels_server_url,
    GURL langs_server_url,
    std::string api_key,
    const base::TimeDelta throttle,
    const int batch_size,
    const double min_ocr_confidence,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    std::unique_ptr<manta::AnchovyProvider> anchovy_provider,
    std::unique_ptr<Client> client)
    : anchovy_provider_(std::move(anchovy_provider)),
      client_(std::move(client)),
      url_loader_factory_(std::move(url_loader_factory)),
      pixels_server_url_(std::move(pixels_server_url)),
      langs_server_url_(std::move(langs_server_url)),
      api_key_(std::move(api_key)),
      batch_size_(batch_size),
      min_ocr_confidence_(min_ocr_confidence),
      server_languages_({"cs", "de", "en", "es", "fi", "fr", "hi", "hr", "id",
                         "it", "iw", "nl", "no", "pt", "ru", "sv", "tr"}) {
  CHECK_GE(batch_size_, 1);
  server_request_timer_ = std::make_unique<base::RepeatingTimer>(
      FROM_HERE, throttle,
      base::BindRepeating(&Annotator::SendRequestBatchToServer,
                          weak_factory_.GetWeakPtr()));
  // Do not query the legacy languages endpoint when using Manta.
  if (!features::IsImageDescriptionsAlternateRoutingEnabled()) {
    FetchServerLanguages();
  }
}

Annotator::~Annotator() {
  // Report any clients still connected at service shutdown.
  const bool use_manta = features::IsImageDescriptionsAlternateRoutingEnabled();
  for (const auto& request_info_kv : request_infos_) {
    for ([[maybe_unused]] const auto& unused : request_info_kv.second) {
      ReportClientResult(ClientResult::kShutdown);
      if (use_manta) {
        ReportMantaImageResult(MantaImageResult::kShutdown);
      }
    }
  }
}

void Annotator::BindReceiver(mojo::PendingReceiver<mojom::Annotator> receiver,
                             const url::Origin& parent_origin) {
  const uint64_t origin_id =
      origin_ids_.try_emplace(parent_origin, origin_ids_.size()).first->second;
  receivers_.Add(this, std::move(receiver), origin_id);
}

void Annotator::BindReceiverForTesting(
    mojo::PendingReceiver<mojom::Annotator> receiver) {
  CHECK_IS_TEST();
  BindReceiver(std::move(receiver), url::Origin());
}

void Annotator::AnnotateImage(
    const std::string& source_id,
    const std::string& page_language,
    mojo::PendingRemote<mojom::ImageProcessor> image_processor,
    AnnotateImageCallback callback) {
  // Compute the desired language for the description result, based on the
  // page language, the accept languages, the top languages, and the
  // server languages.
  const std::string preferred_language =
      ComputePreferredLanguage(page_language);
  client_->RecordLanguageMetrics(page_language, preferred_language);

  const RequestKey request_key(receivers_.current_context(), source_id,
                               preferred_language);

  // Return cached results if they exist.
  const auto cache_lookup = cached_results_.find(request_key);
  ReportCacheHit(cache_lookup != cached_results_.end());
  if (cache_lookup != cached_results_.end()) {
    std::move(callback).Run(cache_lookup->second.Clone());
    return;
  }

  // Register the ImageProcessor and callback to be used for this request.
  std::list<ClientRequestInfo>& request_info_list = request_infos_[request_key];
  request_info_list.emplace_back(std::move(image_processor),
                                 std::move(callback));

  // If the image processor dies: automatically delete the request info and
  // reassign local processing (for other interested clients) if the dead image
  // processor was responsible for some ongoing work.
  request_info_list.back().image_processor.set_disconnect_handler(
      base::BindOnce(&Annotator::RemoveRequestInfo, weak_factory_.GetWeakPtr(),
                     request_key, --request_info_list.end(),
                     true /* canceled */));

  // Don't start local work if it would duplicate some already-ongoing work.
  if (local_processors_.contains(request_key) ||
      pending_requests_.contains(request_key)) {
    return;
  }

  local_processors_.insert(
      {request_key, &request_info_list.back().image_processor});

  // Note: We could query the public result cache by URL first to improve
  // latency.

  request_info_list.back().image_processor->GetJpgImageData(base::BindOnce(
      &Annotator::OnJpgImageDataReceived, weak_factory_.GetWeakPtr(),
      request_key, --request_info_list.end()));
}

// static
bool Annotator::IsWithinDescPolicy(const int32_t width, const int32_t height) {
  if (width < kDescMinDimension || height < kDescMinDimension) {
    return false;
  }

  // Can't be 0 or inf because |kDescMinDimension| is guaranteed positive (via a
  // static_assert).
  const double aspect_ratio = static_cast<double>(width) / height;
  if (aspect_ratio < 1.0 / kDescMaxAspectRatio ||
      aspect_ratio > kDescMaxAspectRatio) {
    return false;
  }

  return true;
}

// static
bool Annotator::IsWithinIconPolicy(const int32_t width, const int32_t height) {
  if (width < kIconMinDimension || height < kIconMinDimension ||
      width > kIconMaxDimension || height > kIconMaxDimension) {
    return false;
  }

  // Can't be 0 or inf because |kIconMinDimension| is guaranteed positive (via a
  // static_assert).
  const double aspect_ratio = static_cast<double>(width) / height;
  if (aspect_ratio < 1.0 / kIconMaxAspectRatio ||
      aspect_ratio > kIconMaxAspectRatio) {
    return false;
  }

  return true;
}

// static
bool Annotator::IsWithinOcrPolicy(const int32_t width, const int32_t height) {
  if (width < kOcrMinDimension || height < kOcrMinDimension) {
    return false;
  }

  // Can't be 0 or inf because `kOcrMinDimension` is guaranteed positive (via a
  // static_assert).
  const double aspect_ratio = static_cast<double>(width) / height;
  if (aspect_ratio < 1.0 / kOcrMaxAspectRatio ||
      aspect_ratio > kOcrMaxAspectRatio) {
    return false;
  }

  return true;
}

// static
std::string Annotator::FormatJsonRequest(
    const std::deque<ServerRequestInfo>::iterator begin,
    const std::deque<ServerRequestInfo>::iterator end) {
  base::ListValue image_request_list;
  for (std::deque<ServerRequestInfo>::iterator it = begin; it != end; ++it) {
    // Re-encode image bytes into base64, which can be represented in JSON.
    std::string base64_data = base::Base64Encode(
        std::string_view(reinterpret_cast<const char*>(it->image_bytes.data()),
                         it->image_bytes.size()));

    base::DictValue ocr_engine_params;
    ocr_engine_params.Set("ocrParameters", base::DictValue());

    base::ListValue engine_params_list;
    engine_params_list.Append(std::move(ocr_engine_params));

    // Also add a description annotations request if the image is within model
    // policy.
    if (it->desc_requested) {
      base::DictValue desc_params;

      // Add preferred description language if it has been specified.
      if (!it->request_key.desc_lang_tag.empty()) {
        base::ListValue desc_lang_list;
        desc_lang_list.Append(it->request_key.desc_lang_tag);

        desc_params.Set("preferredLanguages", std::move(desc_lang_list));
      }

      base::DictValue engine_params;
      engine_params.Set("descriptionParameters", std::move(desc_params));

      engine_params_list.Append(std::move(engine_params));
    }
    ReportImageRequestIncludesDesc(it->desc_requested);

    // Request icon classification.
    // TODO(accessibility): Maybe only do this for certain
    // file sizes?
    if (it->icon_requested) {
      base::DictValue icon_params;
      base::DictValue engine_params;
      engine_params.Set("iconParameters", std::move(icon_params));
      engine_params_list.Append(std::move(engine_params));
    }
    ReportImageRequestIncludesIcon(it->icon_requested);

    base::DictValue image_request;
    image_request.Set("imageId", it->request_key.MakeImageId());
    image_request.Set("imageBytes", std::move(base64_data));
    image_request.Set("engineParameters", std::move(engine_params_list));

    image_request_list.Append(std::move(image_request));
  }

  base::DictValue request;
  request.Set("imageRequests", std::move(image_request_list));

  std::string json_request = base::WriteJson(request).value_or("");

  ReportServerRequestSizeKB(json_request.size() / 1024);

  return json_request;
}

// static
std::unique_ptr<network::SimpleURLLoader> Annotator::MakeRequestLoader(
    const GURL& server_url,
    const std::string& api_key) {
  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->method = "POST";

  resource_request->url = server_url;

  resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;

  // Put API key in request's header if a key exists, and the endpoint is
  // trusted by Google.
  if (!api_key.empty() && server_url.SchemeIs(url::kHttpsScheme) &&
      google_util::IsGoogleAssociatedDomainUrl(server_url)) {
    resource_request->headers.SetHeader(kGoogApiKeyHeader, api_key);
  }

  return network::SimpleURLLoader::Create(std::move(resource_request),
                                          GetTrafficAnnotation());
}

void Annotator::OnJpgImageDataReceived(
    const RequestKey& request_key,
    const std::list<ClientRequestInfo>::iterator request_info_it,
    const std::vector<uint8_t>& image_bytes,
    const int32_t width,
    const int32_t height) {
  ReportPixelFetchSuccess(!image_bytes.empty());

  // Failed to retrieve bytes from local processor; remove dead processor and
  // reschedule processing.
  if (image_bytes.empty()) {
    RemoveRequestInfo(request_key, request_info_it, false /* canceled */);
    return;
  }

  // Local processing is no longer ongoing.
  local_processors_.erase(request_key);

  const bool desc_requested = IsWithinDescPolicy(width, height);
  const bool icon_requested = IsWithinIconPolicy(width, height);
  const bool ocr_requested = IsWithinOcrPolicy(width, height);
  if (features::IsImageDescriptionsAlternateRoutingEnabled() &&
      !desc_requested && !icon_requested && !ocr_requested) {
    // The Manta server skips all signals for images outside the description,
    // icon, and OCR size/aspect-ratio policies (< 16x16 px or > 200:1 aspect
    // ratio). Fail ineligible images immediately without buffering
    // `image_bytes` or occupying a batch throttle slot.
    ReportImageRequestIncludesDesc(false);
    ReportImageRequestIncludesIcon(false);
    ProcessResult(request_key, {}, MantaImageResult::kSkippedByPolicy);
    return;
  }

  // Schedule a server request for this image.
  server_request_queue_.emplace_front(request_key, desc_requested,
                                      icon_requested, image_bytes);
  pending_requests_.insert(request_key);

  // Start sending batches to the server.
  if (!server_request_timer_->IsRunning()) {
    server_request_timer_->Reset();
  }
}

void Annotator::SendRequestBatchToServer() {
  if (server_request_queue_.empty()) {
    server_request_timer_->Stop();
    return;
  }

  // Use anchovy if the flag is enabled.
  if (features::IsImageDescriptionsAlternateRoutingEnabled()) {
    CHECK(anchovy_provider_);

    // Cap each popped slice at both the configured `batch_size_` and the
    // server's 100-image per-request ceiling; any remaining entries stay in
    // `server_request_queue_` for subsequent timer ticks.
    const size_t batch_count = std::min({server_request_queue_.size(),
                                         static_cast<size_t>(batch_size_),
                                         manta::anchovy::kMaxBatchSize});
    // `OnJpgImageDataReceived` pushes via `emplace_front`, so `back()` is the
    // oldest queued request. Pop in FIFO order into a local vector upfront
    // before invoking any provider or client callbacks.
    std::vector<ServerRequestInfo> batch;
    batch.reserve(batch_count);
    for (size_t i = 0; i < batch_count; ++i) {
      batch.push_back(std::move(server_request_queue_.back()));
      server_request_queue_.pop_back();
    }

    using LanguageGroup =
        std::pair<std::string, std::vector<const ServerRequestInfo*>>;
    std::vector<LanguageGroup> language_groups;
    for (const auto& request_info : batch) {
      // Manta requests forward images eligible for captions, icons, or OCR so
      // the server can select signals from the encoded image dimensions.
      ReportImageRequestIncludesDesc(request_info.desc_requested);
      ReportImageRequestIncludesIcon(request_info.icon_requested);

      // Group eligible requests by exact `desc_lang_tag` in chronological
      // arrival order because each Manta request carries a single shared
      // language context.
      auto group_it = std::ranges::find(language_groups,
                                        request_info.request_key.desc_lang_tag,
                                        &LanguageGroup::first);
      if (group_it == language_groups.end()) {
        language_groups.emplace_back(
            request_info.request_key.desc_lang_tag,
            std::vector<const ServerRequestInfo*>{&request_info});
      } else {
        group_it->second.push_back(&request_info);
      }
    }

    for (const auto& [lang_tag, group_items] : language_groups) {
      manta::anchovy::ImageDescriptionBatchRequest batch_request(lang_tag);
      batch_request.images.reserve(group_items.size());
      std::vector<RequestKey> group_keys;
      group_keys.reserve(group_items.size());

      for (size_t i = 0; i < group_items.size(); ++i) {
        // Populate per-request decimal indices ("0".."K-1") rather than sending
        // visited image URLs (`source_id`) in `tag`.
        batch_request.images.emplace_back(base::NumberToString(i),
                                          group_items[i]->image_bytes);
        group_keys.push_back(group_items[i]->request_key);
      }

      const base::Time now = base::Time::Now();
      anchovy_provider_->GetImageDescriptions(
          batch_request, GetMantaTrafficAnnotation(),
          base::BindOnce(&Annotator::OnMantaBatchResponseReceived,
                         weak_factory_.GetWeakPtr(), std::move(group_keys),
                         now));
    }
    return;
  }

  // Take last n elements (or all elements if there are less than n).
  const auto begin =
      server_request_queue_.end() -
      std::min<size_t>(server_request_queue_.size(), batch_size_);
  const auto end = server_request_queue_.end();

  // The set of request keys relevant for this request.
  std::set<RequestKey> request_keys;
  for (std::deque<ServerRequestInfo>::iterator it = begin; it != end; it++) {
    request_keys.insert(it->request_key);
  }

  // Kick off server communication.
  std::unique_ptr<network::SimpleURLLoader> url_loader =
      MakeRequestLoader(pixels_server_url_, api_key_);
  url_loader->AttachStringForUpload(FormatJsonRequest(begin, end),
                                    "application/json");
  ongoing_server_requests_.push_back(std::move(url_loader));
  ongoing_server_requests_.back()->DownloadToString(
      url_loader_factory_.get(),
      base::BindOnce(&Annotator::OnServerResponseReceived,
                     weak_factory_.GetWeakPtr(), request_keys,
                     --ongoing_server_requests_.end()),
      kImageAnnotationMaxResponseSize);

  server_request_queue_.erase(begin, end);
}

std::vector<mojom::AnnotationPtr> Annotator::ExtractMantaAnnotations(
    const base::ListValue& results_list) const {
  // Candidate selection and scoring overview:
  // 1. Each response entry is bucketed into one of five categories: ICON (UI
  //    icon enum identifier), PRIMARY_CAPTION (full conceptual sentence),
  //    SECONDARY_CAPTION (noun-phrase appendix), LABEL (single-word
  //    object/entity tag), or OCR (extracted text). Within each bucket, only
  //    the entry with the highest non-negative score is retained (first entry
  //    wins ties; scores > 1.0 are clamped to 1.0 for averaging, histograms,
  //    and Mojo output; OCR entries must meet `min_ocr_confidence_`).
  // 2. If an ICON candidate is present, it takes precedence over captions and
  //    labels (suppressing PRIMARY_CAPTION, SECONDARY_CAPTION, and LABEL, and
  //    skipping `ReportDescAnnotation`, matching legacy icon handling).
  // 3. Otherwise, PRIMARY_CAPTION takes priority over LABEL even if a LABEL
  //    has a higher raw confidence score:
  //    - If both PRIMARY_CAPTION and SECONDARY_CAPTION are present, their texts
  //      are joined with a newline and their clamped scores are averaged.
  //    - If only PRIMARY_CAPTION is present, it is used directly.
  //    - If no PRIMARY_CAPTION is present, any orphan SECONDARY_CAPTION is
  //      ignored and the highest-scoring LABEL is used as a fallback.
  // 4. The highest-scoring OCR annotation (if any) is emitted after any icon
  //    or description annotation, and UMA metrics are reported once for each
  //    emitted description or OCR annotation.
  const base::DictValue* best_icon = nullptr;
  std::optional<double> best_icon_score;
  const base::DictValue* best_primary_caption = nullptr;
  std::optional<double> best_primary_caption_score;
  const base::DictValue* best_secondary_caption = nullptr;
  std::optional<double> best_secondary_caption_score;
  const base::DictValue* best_label = nullptr;
  std::optional<double> best_label_score;
  const base::DictValue* best_ocr = nullptr;
  std::optional<double> best_ocr_score;

  for (const auto& result : results_list) {
    const auto* result_dict = result.GetIfDict();
    if (!result_dict) {
      continue;
    }
    const auto* text = result_dict->FindString("text");
    const auto* type = result_dict->FindString("type");
    const auto score = result_dict->FindDouble("score");
    if (!text || text->empty() || !type || !score.has_value() || *score < 0.0) {
      continue;
    }

    if (*type == manta::anchovy::kTypeOcr) {
      // Enforce the minimum OCR confidence threshold before accepting OCR text
      // (comparing as float because `OutputData::score` is a wire float).
      if (static_cast<float>(*score) <
          static_cast<float>(min_ocr_confidence_)) {
        continue;
      }
      if (!best_ocr_score.has_value() || *score > *best_ocr_score) {
        best_ocr_score = score;
        best_ocr = result_dict;
      }
    } else if (*type == manta::anchovy::kTypeIcon) {
      // Keep the highest-scoring icon candidate (first entry wins ties).
      if (!best_icon_score.has_value() || *score > *best_icon_score) {
        best_icon_score = score;
        best_icon = result_dict;
      }
    } else if (*type == manta::anchovy::kTypePrimaryCaption ||
               *type == manta::anchovy::kTypeCaption) {
      if (!best_primary_caption_score.has_value() ||
          *score > *best_primary_caption_score) {
        best_primary_caption_score = score;
        best_primary_caption = result_dict;
      }
    } else if (*type == manta::anchovy::kTypeSecondaryCaption) {
      if (!best_secondary_caption_score.has_value() ||
          *score > *best_secondary_caption_score) {
        best_secondary_caption_score = score;
        best_secondary_caption = result_dict;
      }
    } else if (*type == manta::anchovy::kTypeLabel) {
      if (!best_label_score.has_value() || *score > *best_label_score) {
        best_label_score = score;
        best_label = result_dict;
      }
    }
  }

  std::vector<mojom::AnnotationPtr> annotations;
  if (best_icon) {
    // Suppress captions and labels (matching legacy icon precedence), and
    // intentionally emit the icon before OCR for consistency with
    // caption-before-OCR (legacy `UnpackJsonResponse` appended the icon after
    // OCR). Construct the icon directly rather than adding `kIcon` to
    // legacy-shared `kAnnotationTypes`, and skip `ReportDescAnnotation`, which
    // only supports OCR, Label, and Caption.
    const std::string* icon_text = best_icon->FindString("text");
    CHECK(icon_text);
    annotations.push_back(
        mojom::Annotation::New(mojom::AnnotationType::kIcon,
                               std::min(*best_icon_score, 1.0), *icon_text));
  } else if (best_primary_caption) {
    if (best_secondary_caption) {
      // Join the primary conceptual caption and secondary noun-phrase appendix
      // with a newline and average their clamped scores, matching the legacy
      // server.
      const std::string* primary_text =
          best_primary_caption->FindString("text");
      const std::string* secondary_text =
          best_secondary_caption->FindString("text");
      const double avg_score = (std::min(*best_primary_caption_score, 1.0) +
                                std::min(*best_secondary_caption_score, 1.0)) /
                               2.0;
      ReportDescAnnotation(mojom::AnnotationType::kCaption, avg_score, false);
      annotations.push_back(
          mojom::Annotation::New(mojom::AnnotationType::kCaption, avg_score,
                                 *primary_text + "\n" + *secondary_text));
    } else {
      // Emit the primary caption directly when no secondary caption is present.
      mojom::AnnotationPtr annotation =
          CreateAnnotationFromMantaResponse(*best_primary_caption);
      ReportDescAnnotation(annotation->type, annotation->score, false);
      annotations.push_back(std::move(annotation));
    }
  } else if (best_label) {
    // Fall back to the highest-scoring label only when no primary caption is
    // available (ignoring any orphan secondary caption).
    mojom::AnnotationPtr annotation =
        CreateAnnotationFromMantaResponse(*best_label);
    ReportDescAnnotation(annotation->type, annotation->score, false);
    annotations.push_back(std::move(annotation));
  }

  if (best_ocr) {
    // Emit the highest-scoring OCR annotation after any icon or description.
    mojom::AnnotationPtr annotation =
        CreateAnnotationFromMantaResponse(*best_ocr);
    ReportOcrAnnotation(annotation->score, false);
    annotations.push_back(std::move(annotation));
  }

  return annotations;
}

void Annotator::OnMantaBatchResponseReceived(
    std::vector<RequestKey> request_keys,
    const base::Time request_time,
    base::DictValue dict,
    manta::MantaStatus status) {
  // Record latency once per HTTP batch response rather than per image.
  ReportServerLatency(base::Time::Now() - request_time);

  const std::set<RequestKey> all_keys(request_keys.begin(), request_keys.end());

  // Check for a non-OK Manta status first so failed batch requests are logged
  // and every queued image in the batch resolves cleanly in ProcessResults().
  if (status.status_code != manta::MantaStatusCode::kOk) {
    DVLOG(1) << "Manta image annotation batch request failed with status: "
             << base::ToString(status.status_code);
    ProcessResults(all_keys, {}, MantaImageResult::kRequestFailed);
    return;
  }

  const base::DictValue* results_by_tag =
      dict.FindDict(manta::anchovy::kResultsByTagKey);
  if (!results_by_tag || results_by_tag->empty()) {
    ProcessResults(all_keys, {}, MantaImageResult::kEmptyResponse);
    return;
  }

  std::map<std::string, mojom::AnnotateImageResultPtr> results;
  std::set<RequestKey> filtered_keys;
  for (size_t i = 0; i < request_keys.size(); ++i) {
    // `SendRequestBatchToServer` sent `request_keys[i]` with tag `"i"`, and
    // `AnchovyProtoHelper` groups all candidates echoed with tag `"i"` under
    // `results_by_tag["i"]`. Look up only expected indices ("0".."K-1"),
    // ignoring any extraneous or untagged entries returned by the server.
    const base::ListValue* tag_results =
        results_by_tag->FindList(base::NumberToString(i));
    if (!tag_results || tag_results->empty()) {
      continue;
    }

    std::vector<mojom::AnnotationPtr> annotations =
        ExtractMantaAnnotations(*tag_results);
    // Only populate and cache results for images that yielded at least one
    // valid annotation; omitted or fully filtered tags remain absent from
    // `results` so ProcessResult() resolves them with kFailure without caching.
    if (!annotations.empty()) {
      results[request_keys[i].MakeImageId()] =
          mojom::AnnotateImageResult::NewAnnotations(std::move(annotations));
    } else {
      filtered_keys.insert(request_keys[i]);
    }
  }

  for (const auto& request_key : all_keys) {
    ProcessResult(request_key, results,
                  filtered_keys.contains(request_key)
                      ? MantaImageResult::kAllCandidatesFiltered
                      : MantaImageResult::kEmptyResponse);
  }
}

void Annotator::OnServerResponseReceived(
    const std::set<RequestKey>& request_keys,
    const UrlLoaderList::iterator server_request_it,
    std::optional<std::string> json_response) {
  ReportServerNetError(server_request_it->get()->NetError());

  if (const network::mojom::URLResponseHead* const response_info =
          server_request_it->get()->ResponseInfo()) {
    ReportServerResponseCode(response_info->headers->response_code());
    ReportServerLatency(response_info->response_time -
                        response_info->request_time);
  }

  ongoing_server_requests_.erase(server_request_it);

  if (!json_response.has_value()) {
    DVLOG(1) << "HTTP request to image annotation server failed.";
    ProcessResults(request_keys, {});
    return;
  }

  ReportServerResponseSizeBytes(json_response->size());

  base::JSONReader::Result result =
      base::JSONReader::ReadAndReturnValueWithError(*json_response,
                                                    base::JSON_PARSE_RFC);

  const bool success = result.has_value();
  ReportJsonParseSuccess(success);

  // Extract annotation results for each request key with valid results.
  if (success) {
    ProcessResults(request_keys,
                   UnpackJsonResponse(*result, min_ocr_confidence_));
  } else {
    DVLOG(1) << "Parsing server response JSON failed with error: "
             << result.error().message;
    ProcessResults(request_keys, {});
  }
}

void Annotator::ProcessResult(
    const RequestKey& request_key,
    const std::map<std::string, mojom::AnnotateImageResultPtr>& results,
    const std::optional<MantaImageResult> manta_failure_result) {
  pending_requests_.erase(request_key);

  // The lookup will be successful if there is a valid result (i.e. not an
  // error and not a malformed result) for this request key.
  const auto result_lookup = results.find(request_key.MakeImageId());

  // Populate the result struct for this image and copy it into the cache if
  // necessary.
  if (result_lookup != results.end()) {
    cached_results_.insert(
        std::make_pair(request_key, result_lookup->second.Clone()));
  }

  // This should not happen, since only this method removes entries of
  // |request_infos_|, and this method should only execute once per request
  // key.
  const auto request_info_it = request_infos_.find(request_key);
  if (request_info_it == request_infos_.end()) {
    LOG(ERROR) << "Could not find request key in request_infos_: "
               << request_key.source_id << "," << request_key.desc_lang_tag;
    return;
  }

  const auto image_result = result_lookup != results.end()
                                ? result_lookup->second.Clone()
                                : mojom::AnnotateImageResult::NewErrorCode(
                                      mojom::AnnotateImageError::kFailure);
  const auto client_result = result_lookup != results.end()
                                 ? ClientResult::kSucceeded
                                 : ClientResult::kFailed;
  const std::optional<MantaImageResult> manta_result =
      result_lookup != results.end()
          ? (manta_failure_result.has_value()
                 ? std::optional(MantaImageResult::kSucceeded)
                 : std::nullopt)
          : manta_failure_result;

  // Notify clients of success or failure.
  for (auto& info : request_info_it->second) {
    std::move(info.callback).Run(image_result.Clone());
    ReportClientResult(client_result);
    if (manta_result.has_value()) {
      ReportMantaImageResult(*manta_result);
    }
  }
  request_infos_.erase(request_info_it);
}

void Annotator::ProcessResults(
    const std::set<RequestKey>& request_keys,
    const std::map<std::string, mojom::AnnotateImageResultPtr>& results,
    const std::optional<MantaImageResult> manta_failure_result) {
  // Process each request key for which we expect to have results.
  for (const RequestKey& request_key : request_keys) {
    ProcessResult(request_key, results, manta_failure_result);
  }
}

void Annotator::RemoveRequestInfo(
    const RequestKey& request_key,
    const std::list<ClientRequestInfo>::iterator request_info_it,
    const bool canceled) {
  // Check whether we are deleting the ImageProcessor responsible for current
  // local processing.
  auto local_processor_lookup = local_processors_.find(request_key);
  const bool should_reassign =
      local_processor_lookup != local_processors_.end() &&
      local_processor_lookup->second == &request_info_it->image_processor;

  // Notify client of cancellation / failure.
  ReportClientResult(canceled ? ClientResult::kCanceled
                              : ClientResult::kFailed);
  if (features::IsImageDescriptionsAlternateRoutingEnabled()) {
    ReportMantaImageResult(canceled ? MantaImageResult::kCanceled
                                    : MantaImageResult::kLocalProcessingFailed);
  }
  std::move(request_info_it->callback)
      .Run(mojom::AnnotateImageResult::NewErrorCode(
          canceled ? mojom::AnnotateImageError::kCanceled
                   : mojom::AnnotateImageError::kFailure));

  // Delete the specified ImageProcessor.
  std::list<ClientRequestInfo>& request_info_list = request_infos_[request_key];
  request_info_list.erase(request_info_it);

  // If necessary, reassign local processing.
  if (should_reassign) {
    if (request_info_list.empty()) {
      local_processors_.erase(local_processor_lookup);
    } else {
      local_processor_lookup->second =
          &request_info_list.front().image_processor;

      request_info_list.front().image_processor->GetJpgImageData(base::BindOnce(
          &Annotator::OnJpgImageDataReceived, weak_factory_.GetWeakPtr(),
          request_key, request_info_list.begin()));
    }
  }
}

std::string Annotator::ComputePreferredLanguage(
    const std::string& in_page_language) const {
  DCHECK(!server_languages_.empty());
  if (in_page_language.empty()) {
    return "";
  }

  std::string page_language = NormalizeLanguageCode(in_page_language);
  std::vector<std::string> accept_languages = client_->GetAcceptLanguages();
  std::ranges::transform(accept_languages, accept_languages.begin(),
                         NormalizeLanguageCode);
  std::vector<std::string> top_languages = client_->GetTopLanguages();
  std::ranges::transform(top_languages, top_languages.begin(),
                         NormalizeLanguageCode);

  // If the page language is a server language and it's in the list of accept
  // languages or top languages for this user, return that.
  if (std::ranges::contains(server_languages_, page_language) &&
      (std::ranges::contains(accept_languages, page_language) ||
       std::ranges::contains(top_languages, page_language))) {
    return page_language;
  }

  // Otherwise, ignore the page language and compute the best language
  // for this user. The accept languages are the ones the user can
  // explicitly choose, so pick the first accept language that's a
  // top language and a server language.
  if (!top_languages.empty()) {
    for (const std::string& accept_language : accept_languages) {
      if (std::ranges::contains(server_languages_, accept_language) &&
          std::ranges::contains(top_languages, accept_language)) {
        return accept_language;
      }
    }
  }

  // Sometimes the top languages are empty. Try any accept language that's
  // a server language.
  for (const std::string& accept_language : accept_languages) {
    if (std::ranges::contains(server_languages_, accept_language)) {
      return accept_language;
    }
  }

  // If that still fails, try any top language that's a server language.
  for (const std::string& top_language : top_languages) {
    if (std::ranges::contains(server_languages_, top_language)) {
      return top_language;
    }
  }

  // If all else fails, return the first accept language. The server can
  // still do OCR and it can log this language request.
  if (!accept_languages.empty()) {
    return accept_languages[0];
  }

  // If that fails, return the page language. The server can
  // still do OCR and it can log this language request.
  return page_language;
}

void Annotator::FetchServerLanguages() {
  if (langs_server_url_.is_empty()) {
    return;
  }

  langs_url_loader_ = MakeRequestLoader(langs_server_url_, api_key_);
  langs_url_loader_->AttachStringForUpload("", "application/json");
  langs_url_loader_->DownloadToString(
      url_loader_factory_.get(),
      base::BindOnce(&Annotator::OnServerLangsResponseReceived,
                     weak_factory_.GetWeakPtr()),
      kServerLangsMaxResponseSize);
}

void Annotator::OnServerLangsResponseReceived(
    std::optional<std::string> json_response) {
  if (!json_response.has_value()) {
    DVLOG(1) << "Failed to get languages from the server.";
    return;
  }

  base::JSONReader::Result result =
      base::JSONReader::ReadAndReturnValueWithError(*json_response,
                                                    base::JSON_PARSE_RFC);

  if (!result.has_value()) {
    DVLOG(1) << "Parsing server langs response JSON failed with error: "
             << result.error().message;
    return;
  }

  if (!result->is_dict()) {
    DVLOG(1) << "Server langs response JSON is not a dictionary.";
    return;
  }

  const base::ListValue* const langs = result->GetDict().FindList("langs");
  if (!langs) {
    DVLOG(1) << "No langs in response JSON";
    return;
  }

  std::vector<std::string> new_server_languages;
  for (const base::Value& lang : *langs) {
    if (!lang.is_string()) {
      DVLOG(1) << "Lang in response JSON is not a string";
      return;
    }
    new_server_languages.push_back(lang.GetString());
  }

  if (!std::ranges::contains(new_server_languages, "en")) {
    DVLOG(1) << "Server langs don't even include 'en', rejecting";
    return;
  }

  // Only swap in the new languages at the end, if all of the other
  // checks passed.
  server_languages_.swap(new_server_languages);
}

}  // namespace image_annotation
