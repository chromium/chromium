// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/shell_integration_linux.h"

#include <fcntl.h>
#include <fnmatch.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/flat_set.h"
#include "base/environment.h"
#include "base/feature_list.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/safe_base_name.h"
#include "base/i18n/file_util_icu.h"
#include "base/i18n/unicode_string_util.h"
#include "base/logging.h"
#include "base/nix/mime_util_xdg.h"
#include "base/nix/xdg_util.h"
#include "base/no_destructor.h"
#include "base/notimplemented.h"
#include "base/path_service.h"
#include "base/process/launch.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/threading/thread_restrictions.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/external_protocol/features.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/grit/branded_strings.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/browser_thread.h"
#include "net/base/mime_util.h"
#include "third_party/blink/public/common/manifest/manifest_util.h"
#include "third_party/blink/public/common/mime_util/mime_util.h"
#include "third_party/libxml/chromium/xml_writer.h"
#include "third_party/re2/src/re2/re2.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/image/image_family.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/ozone/public/platform_utils.h"
#include "url/gurl.h"

#if defined(USE_GLIB)
#include <glib.h>
#endif

namespace shell_integration_linux {

namespace {

const char kXdgMime[] = "xdg-mime";
const char kXdgSettings[] = "xdg-settings";
const char kXdgSettingsDefaultBrowser[] = "default-web-browser";
const char kXdgSettingsDefaultSchemeHandler[] = "default-url-scheme-handler";
// Exit code used by xdg-settings and xdg-mime when a required desktop tool is
// missing or the desktop environment is unsupported.
constexpr int kXdgExitOperationImpossible = 3;
// Exit codes of a child that could not exec its program (see
// `base::LaunchProcess()`'s `_exit(127)` and POSIX shells' 126).
constexpr int kExitCommandNotExecutable = 126;
constexpr int kExitCommandNotFound = 127;
const char kWebAppDesktopIdPrefixEnvVar[] = "CHROME_WEB_APP_DESKTOP_ID_PREFIX";

// Paths of profiles for which a desktop entry with the profile's per-profile
// desktop entry ID is known to be installed. Only accessed on the UI thread.
base::flat_set<base::FilePath>& ProfilesWithInstalledDesktopEntry() {
  static base::NoDestructor<base::flat_set<base::FilePath>> profiles;
  return *profiles;
}

base::RepeatingCallbackList<void(const base::FilePath&)>&
PerProfileDesktopEntryChangedCallbacks() {
  static base::NoDestructor<
      base::RepeatingCallbackList<void(const base::FilePath&)>>
      callbacks;
  return *callbacks;
}

#if defined(USE_GLIB)
// xdg-desktop-menu (xdg-utils, at least up to 1.2.1) does not parse desktop
// files as key files when it collects the MIME types to register as default
// associations: it treats the text after the substring "MimeType=" on any line
// as a MIME type list. Desktop files therefore must not contain that substring
// anywhere other than at the start of the actual MimeType key, since other
// values may contain text from web content (page titles, app names, URLs).
constexpr std::string_view kMimeTypeKey = "MimeType=";

// Breaks up every occurrence of `kMimeTypeKey` in `contents` that is not the
// key at the start of a line. The inserted U+200B ZERO WIDTH SPACE leaves
// names visually unchanged. Exec arguments are handled earlier by
// QuoteArgForDesktopFileExec(), which preserves their meaning.
std::string NeutralizeMimeTypeKeyInValues(std::string_view contents) {
  std::vector<std::string> lines = base::SplitString(
      contents, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  for (std::string& line : lines) {
    size_t offset = line.starts_with(kMimeTypeKey) ? kMimeTypeKey.size() : 0;
    base::ReplaceSubstringsAfterOffset(&line, offset, kMimeTypeKey,
                                       "MimeType\xE2\x80\x8B=");
  }
  return base::JoinString(lines, "\n");
}

struct GKeyFileDataDeleter {
  void operator()(gchar* data) { g_free(data); }
};

// Returns the contents of `key_file`. Assumes `key_file` is non-null.
std::string GetFileContents(GKeyFile* key_file) {
  gsize length = 0;
  std::unique_ptr<gchar, GKeyFileDataDeleter> data_dump(
      g_key_file_to_data(key_file, &length, nullptr));
  if (!data_dump) {
    return "";
  }

  std::string_view data_view(data_dump.get(), length);
  if (data_view.starts_with('\n')) {
    // Older versions of glib produce a leading newline. If this is the case,
    // remove it to avoid double-newline after the shebang.
    data_view.remove_prefix(1);
  }
  return NeutralizeMimeTypeKeyInValues(data_view);
}
#endif

// Delegates setting and querying the default browser and default url scheme
// handler in Linux desktop environments to an xdg utility, xdg-settings.
//
// Runs `xdg-settings` with `args`, with `BROWSER` removed from its
// environment via `env -u`. In xdg-settings's generic backend, a non-empty
// `BROWSER` overrides `mimeapps.list` on `get`/`check` and makes `set` fail,
// even though graphical URL openers (`xdg-open` when `$DISPLAY` or
// `$WAYLAND_DISPLAY` is set, GIO, Qt, and `xdg-desktop-portal`) resolve
// `x-scheme-handler/http(s)` from `mimeapps.list` before falling back to
// `BROWSER`.
//
// Returns true if xdg-settings launched and exited with `EXIT_SUCCESS`. If
// `output` is non-null, stdout is captured into `*output` (even on failure).
bool RunXdgSettings(std::vector<std::string> args,
                    std::string* output = nullptr) {
  args.insert(args.begin(), {"env", "-u", "BROWSER", kXdgSettings});
  if (output) {
    return base::GetAppOutput(args, output);
  }
  int exit_code;
  return LaunchXdgUtility(args, &exit_code) && exit_code == EXIT_SUCCESS;
}

// If |scheme| is empty this function sets Chrome as the default browser,
// otherwise it sets Chrome as the default handler application for |scheme|.
bool SetDefaultWebClient(const std::string& scheme) {
#if BUILDFLAG(IS_CHROMEOS)
  return true;
#else
  std::unique_ptr<base::Environment> env(base::Environment::Create());

  std::vector<std::string> argv;
  argv.push_back("set");
  if (scheme.empty()) {
    argv.push_back(kXdgSettingsDefaultBrowser);
  } else {
    argv.push_back(kXdgSettingsDefaultSchemeHandler);
    argv.push_back(scheme);
  }
  argv.push_back(chrome::GetDesktopName(env.get()));

  return RunXdgSettings(argv);
#endif
}

// If |scheme| is empty this function checks if Chrome is the default browser,
// otherwise it checks if Chrome is the default handler application for
// |scheme|.
shell_integration::DefaultWebClientState GetIsDefaultWebClient(
    const std::string& scheme) {
#if BUILDFLAG(IS_CHROMEOS)
  return shell_integration::UNKNOWN_DEFAULT;
#else
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  std::unique_ptr<base::Environment> env(base::Environment::Create());

  std::vector<std::string> argv;
  argv.push_back("check");
  if (scheme.empty()) {
    argv.push_back(kXdgSettingsDefaultBrowser);
  } else {
    argv.push_back(kXdgSettingsDefaultSchemeHandler);
    argv.push_back(scheme);
  }
  argv.push_back(chrome::GetDesktopName(env.get()));

  std::string reply;
  if (!RunXdgSettings(argv, &reply)) {
    // xdg-settings failed: can't determine or set the default browser.
    return shell_integration::UNKNOWN_DEFAULT;
  }

  // Allow any reply that starts with "yes".
  return base::StartsWith(reply, "yes", base::CompareCase::SENSITIVE)
             ? shell_integration::IS_DEFAULT
             : shell_integration::NOT_DEFAULT;
#endif
}

// https://wiki.gnome.org/Projects/GnomeShell/ApplicationBased
// The WM_CLASS property should be set to the same as the *.desktop file without
// the .desktop extension.  We cannot simply use argv[0] in this case, because
// on the stable channel, the executable name is google-chrome-stable, but the
// desktop file is google-chrome.desktop.
std::string GetDesktopBaseName(const std::string& desktop_file_name) {
  static const char kDesktopExtension[] = ".desktop";
  auto remainder = base::RemoveSuffix(desktop_file_name, kDesktopExtension);
  return remainder ? std::string(*remainder) : desktop_file_name;
}

// Returns `url` with every backslash percent-encoded. URLs can contain
// web-controlled backslashes (e.g. in the query), and some desktop file
// launchers (such as xdg-open's generic backend) unescape the Exec key more
// than once, so backslashes must not reach it from URL arguments.
GURL EscapeBackslashesForDesktopFileExec(const GURL& url) {
  if (!url.is_valid()) {
    return url;
  }
  std::string spec;
  if (!base::ReplaceChars(url.spec(), "\\", "%5C", &spec)) {
    return url;
  }
  return GURL(spec);
}

#if defined(USE_GLIB)
// Set up command line arguments for launching chrome at the given url using the
// given profile. All arguments must be non-empty and valid.
base::CommandLine CommandLineArgsForUrlShortcut(
    const base::FilePath& chrome_exe_program,
    const base::FilePath& profile_path,
    const GURL& url) {
  CHECK(!chrome_exe_program.empty());
  CHECK(!profile_path.empty());
  CHECK(url.is_valid());
  base::CommandLine new_cmd_line(chrome_exe_program);
  shell_integration::AppendProfileArgs(profile_path, &new_cmd_line);
  new_cmd_line.AppendSwitch(switches::kIgnoreProfileDirectoryIfNotExists);
  // Ensure the URL is never interpreted as a switch.
  new_cmd_line.AppendArg("--");
  new_cmd_line.AppendArg(url.spec());

  return new_cmd_line;
}

// Quote a string such that it appears as one verbatim argument for the Exec
// key in a desktop file.
std::string QuoteArgForDesktopFileExec(const std::string& arg) {
  // http://standards.freedesktop.org/desktop-entry-spec/latest/ar01s06.html

  // The only arguments that can contain web-controlled text are URLs. Percent-
  // encode the "M" of any "MimeType=" in them, which keeps the URL equivalent,
  // so that xdg-desktop-menu doesn't read the Exec line as a MIME type list
  // (see kMimeTypeKey).
  std::string arg_copy = arg;
  base::ReplaceSubstringsAfterOffset(&arg_copy, 0, kMimeTypeKey, "%4DimeType=");

  // Literal % characters must be escaped as %%.
  RE2::GlobalReplace(&arg_copy, "%", "%%");

  // Quoting is only necessary if the argument has a reserved character.
  if (arg_copy.find_first_of(" \t\n\"'\\><~|&;$*?#()`") == std::string::npos) {
    return arg_copy;  // No quoting necessary.
  }

  std::string quoted = "\"";
  for (size_t i = 0; i < arg_copy.size(); ++i) {
    // Note that the set of backslashed characters is smaller than the
    // set of reserved characters.
    switch (arg_copy[i]) {
      case '"':
      case '`':
      case '$':
      case '\\':
        quoted += '\\';
        break;
    }
    quoted += arg_copy[i];
  }
  quoted += '"';

  return quoted;
}

// Quote a command line so it is suitable for use as the Exec key in a desktop
// file. Note: This should be used instead of GetCommandLineString, which does
// not properly quote the string; this function is designed for the Exec key.
std::string QuoteCommandLineForDesktopFileExec(
    const base::CommandLine& command_line) {
  // http://standards.freedesktop.org/desktop-entry-spec/latest/ar01s06.html

  std::string quoted_path;
  const base::CommandLine::StringVector& argv = command_line.argv();
  for (auto i = argv.begin(); i != argv.end(); ++i) {
    if (i != argv.begin())
      quoted_path += " ";
    quoted_path += QuoteArgForDesktopFileExec(*i);
  }

  return quoted_path;
}
#endif

#if defined(USE_GLIB)
const char kDesktopEntry[] = "Desktop Entry";

void SetActionsForDesktopApplication(
    const base::CommandLine& command_line,
    GKeyFile* key_file,
    std::set<web_app::DesktopActionInfo> action_info) {
  if (action_info.empty())
    return;

  std::vector<std::string> action_ids;
  for (const auto& info : action_info) {
    action_ids.push_back(info.id);
  }

  std::string joined_action_ids = base::JoinString(action_ids, ";");
  g_key_file_set_string(key_file, kDesktopEntry, "Actions",
                        joined_action_ids.c_str());

  for (const auto& info : action_info) {
    std::string section_title = "Desktop Action " + info.id;
    g_key_file_set_string(key_file, section_title.c_str(), "Name",
                          info.name.c_str());

    std::string launch_url_str =
        EscapeBackslashesForDesktopFileExec(info.exec_launch_url).spec();
    base::CommandLine current_cmd(command_line);
    current_cmd.AppendSwitchASCII(switches::kAppLaunchUrlForShortcutsMenuItem,
                                  launch_url_str);

    g_key_file_set_string(
        key_file, section_title.c_str(), "Exec",
        QuoteCommandLineForDesktopFileExec(current_cmd).c_str());
  }
}
#endif

enum class SchemeHandlerLookupStatus {
  kFound,
  kNotFound,
  kLookupFailed,
};

struct SchemeHandlerLookupResult {
  SchemeHandlerLookupStatus status = SchemeHandlerLookupStatus::kNotFound;
  base::FilePath desktop_file;
};

// Parses the output of `xdg-settings get default-url-scheme-handler` or
// `xdg-mime query default`: the last line naming a `.desktop` file wins.
SchemeHandlerLookupResult ParseXdgSchemeHandlerOutput(std::string_view output) {
  std::vector<std::string_view> lines = base::SplitStringPiece(
      output, "\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
    if (!it->ends_with(".desktop") ||
        it->find('\0') != std::string_view::npos) {
      continue;
    }
    base::FilePath path(*it);
    if (path.IsAbsolute()) {
      path = path.BaseName();
    }
    if (!path.empty() && !path.ReferencesParent()) {
      return {SchemeHandlerLookupStatus::kFound, std::move(path)};
    }
  }
  return {SchemeHandlerLookupStatus::kNotFound, {}};
}

SchemeHandlerLookupResult LookupDefaultSchemeHandler(base::Environment* env,
                                                     const GURL& url) {
  if (!url.has_scheme()) {
    return {SchemeHandlerLookupStatus::kNotFound, {}};
  }

  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  const std::string scheme = url.GetScheme();
  std::string output;
  if (RunXdgSettings({"get", kXdgSettingsDefaultSchemeHandler, scheme,
                      chrome::GetDesktopName(env)},
                     &output)) {
    return ParseXdgSchemeHandlerOutput(output);
  }

  // Some desktop backends in xdg-settings (e.g. XFCE and Deepin) do not
  // implement `default-url-scheme-handler` even though `xdg-mime` can still
  // resolve `x-scheme-handler/<scheme>` associations.
  std::vector<std::string> mime_argv = {
      kXdgMime, "query", "default",
      base::StrCat({"x-scheme-handler/", scheme})};
  output.clear();
  int mime_exit_code = EXIT_FAILURE;
  bool mime_ran = base::GetAppOutputWithExitCode(base::CommandLine(mime_argv),
                                                 &output, &mime_exit_code);
  if (mime_ran && mime_exit_code == EXIT_SUCCESS) {
    return ParseXdgSchemeHandlerOutput(output);
  }

  if (!mime_ran || mime_exit_code == kXdgExitOperationImpossible ||
      mime_exit_code == kExitCommandNotExecutable ||
      mime_exit_code == kExitCommandNotFound) {
    return {SchemeHandlerLookupStatus::kLookupFailed, {}};
  }
  return {SchemeHandlerLookupStatus::kNotFound, {}};
}

std::string GetDesktopEntryStringValueFromFromDesktopFile(
    const std::string& key,
    const std::string& shortcut_contents) {
  std::string key_value;
#if defined(USE_GLIB)
  // An empty file causes a crash with glib <= 2.32, so special case here.
  if (shortcut_contents.empty())
    return key_value;

  GKeyFile* key_file = g_key_file_new();
  GError* err = nullptr;
  if (!g_key_file_load_from_data(key_file, shortcut_contents.c_str(),
                                 shortcut_contents.size(), G_KEY_FILE_NONE,
                                 &err)) {
    LOG(WARNING) << "Unable to read desktop file template: " << err->message;
    g_error_free(err);
    g_key_file_free(key_file);
    return key_value;
  }

  char* key_c_string =
      g_key_file_get_string(key_file, kDesktopEntry, key.c_str(), &err);
  if (key_c_string) {
    key_value = key_c_string;
    g_free(key_c_string);
  } else {
    g_error_free(err);
  }

  g_key_file_free(key_file);
#else
  NOTIMPLEMENTED();
#endif

  return key_value;
}
}  // namespace

std::string GetDirectLaunchMimeTypeHandler() {
  std::string scheme = shell_integration::GetDirectLaunchUrlScheme();
  if (scheme.empty()) {
    return "";
  }
  return base::StrCat({"x-scheme-handler/", scheme, ";"});
}


// Allows LaunchXdgUtility to join a process.
// thread_restrictions.h assumes it to be in shell_integration_linux namespace.
class [[maybe_unused, nodiscard]] LaunchXdgUtilityScopedAllowBaseSyncPrimitives
    : public base::ScopedAllowBaseSyncPrimitives{};

bool LaunchXdgUtility(const std::vector<std::string>& argv, int* exit_code) {
  // xdg-settings internally runs xdg-mime, which uses mv to move newly-created
  // files on top of originals after making changes to them. In the event that
  // the original files are owned by another user (e.g. root, which can happen
  // if they are updated within sudo), mv will prompt the user to confirm if
  // standard input is a terminal (otherwise it just does it). So make sure it's
  // not, to avoid locking everything up waiting for mv. `base::LaunchProcess()`
  // redirects stdin to /dev/null.
  *exit_code = EXIT_FAILURE;
  base::Process process = base::LaunchProcess(argv, base::LaunchOptions());
  if (!process.IsValid()) {
    return false;
  }
  LaunchXdgUtilityScopedAllowBaseSyncPrimitives allow_base_sync_primitives;
  return process.WaitForExit(exit_code);
}

std::string GetWMClassFromAppName(std::string app_name) {
  base::i18n::ReplaceIllegalCharactersInPath(&app_name, '_');
  base::TrimString(app_name, "_", &app_name);
  return app_name;
}

std::string GetXdgAppIdForWebApp(std::string app_name,
                                 const base::FilePath& profile_path) {
  CHECK(!app_name.empty());
  CHECK(!profile_path.empty());
  auto remainder = base::RemovePrefix(app_name, web_app::kCrxAppPrefix);
  if (remainder) {
    app_name = std::string(*remainder);
  }
  std::string app_id = GetDesktopBaseName(
      web_app::GetAppDesktopShortcutFilename(profile_path, app_name)
          .AsUTF8Unsafe());

  std::unique_ptr<base::Environment> env = base::Environment::Create();
  std::optional<std::string> desktop_id_prefix =
      env->GetVar(kWebAppDesktopIdPrefixEnvVar);
  if (desktop_id_prefix.has_value()) {
    app_id.insert(0, desktop_id_prefix.value());
  }

  return app_id;
}

std::string GetPerProfileDesktopId(const base::FilePath& profile_path) {
  base::FilePath default_user_data_dir;
  if (!chrome::GetDefaultUserDataDirectory(&default_user_data_dir)) {
    return std::string();
  }
  base::Environment env;
  return internal::GetPerProfileDesktopId(profile_path, default_user_data_dir,
                                          chrome::GetDesktopName(&env));
}

std::string GetInstalledPerProfileDesktopId(
    const base::FilePath& profile_path) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (!base::FeatureList::IsEnabled(features::kLinuxPerProfileAppId) ||
      !ProfilesWithInstalledDesktopEntry().contains(profile_path)) {
    return std::string();
  }
  return GetPerProfileDesktopId(profile_path);
}

void SetPerProfileDesktopEntryInstalled(const base::FilePath& profile_path,
                                        bool installed) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  const bool changed =
      installed
          ? ProfilesWithInstalledDesktopEntry().insert(profile_path).second
          : ProfilesWithInstalledDesktopEntry().erase(profile_path) > 0;
  if (changed) {
    PerProfileDesktopEntryChangedCallbacks().Notify(profile_path);
  }
}

base::CallbackListSubscription RegisterPerProfileDesktopEntryChangedCallback(
    base::RepeatingCallback<void(const base::FilePath&)> callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  return PerProfileDesktopEntryChangedCallbacks().Add(std::move(callback));
}

void DetectInstalledPerProfileDesktopEntries(
    const std::vector<base::FilePath>& profile_paths) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  if (!base::FeatureList::IsEnabled(features::kLinuxPerProfileAppId)) {
    return;
  }
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  base::Environment env;
  const std::vector<base::FilePath> search_paths =
      base::nix::GetXDGDataSearchLocations(&env);
  for (const base::FilePath& profile_path : profile_paths) {
    const std::string desktop_id = GetPerProfileDesktopId(profile_path);
    if (desktop_id.empty()) {
      continue;
    }
    const base::FilePath desktop_file(desktop_id + ".desktop");
    const bool installed =
        std::ranges::any_of(search_paths, [&](const base::FilePath& dir) {
          return base::PathExists(
              dir.Append("applications").Append(desktop_file));
        });
    SetPerProfileDesktopEntryInstalled(profile_path, installed);
  }
}

namespace internal {

std::string GetDesktopEntryStringValueFromFromDesktopFileForTest(
    const std::string& key,
    const std::string& shortcut_contents) {
  return shell_integration_linux::GetDesktopEntryStringValueFromFromDesktopFile(
      key, shortcut_contents);
}

// Get the value of NoDisplay from the [Desktop Entry] section of a .desktop
// file, given in |shortcut_contents|. If the key is not found, returns false.
bool GetNoDisplayFromDesktopFile(const std::string& shortcut_contents) {
  std::string nodisplay_value =
      shell_integration_linux::GetDesktopEntryStringValueFromFromDesktopFile(
          "NoDisplay", shortcut_contents);
  return nodisplay_value == "true";
}

// Gets the path to the Chrome executable or wrapper script.
// Returns an empty path if the executable path could not be found, which should
// never happen.
base::FilePath GetChromeExePath() {
  // Try to get the name of the wrapper script that launched Chrome.
  std::unique_ptr<base::Environment> environment(base::Environment::Create());
  std::optional<std::string> wrapper_script =
      environment->GetVar("CHROME_WRAPPER");
  if (wrapper_script.has_value()) {
    return base::FilePath(wrapper_script.value());
  }

  // Just return the name of the executable path for Chrome.
  base::FilePath chrome_exe_path;
  base::PathService::Get(base::FILE_EXE, &chrome_exe_path);
  return chrome_exe_path;
}

std::string GetProgramClassName(const base::CommandLine& command_line,
                                const std::string& desktop_file_name) {
  std::string class_name = GetDesktopBaseName(desktop_file_name);
  std::string user_data_dir =
      command_line.GetSwitchValueNative(switches::kUserDataDir);
  // If the user launches with e.g. --user-data-dir=/tmp/my-user-data, set the
  // class name to "Chrome (/tmp/my-user-data)".  The class name will show up in
  // the alt-tab list in gnome-shell if you're running a binary that doesn't
  // have a matching .desktop file.
  return user_data_dir.empty()
             ? class_name
             : class_name + " (" + user_data_dir + ")";
}

std::string GetProgramClassClass(const base::CommandLine& command_line,
                                 const std::string& desktop_file_name) {
  if (command_line.HasSwitch(switches::kWmClass))
    return command_line.GetSwitchValueASCII(switches::kWmClass);
  std::string desktop_base_name = GetDesktopBaseName(desktop_file_name);
  if (auto* platform_utils =
          ui::OzonePlatform::GetInstance()->GetPlatformUtils()) {
    return platform_utils->GetWmWindowClass(desktop_base_name);
  }
  if (!desktop_base_name.empty()) {
    // Capitalize the first character like gtk does.
    desktop_base_name[0] = base::ToUpperASCII(desktop_base_name[0]);
  }
  return desktop_base_name;
}

std::string GetProgramClassClassForDesktopId(
    const base::CommandLine& command_line,
    const std::string& desktop_id) {
  if (command_line.HasSwitch(switches::kWmClass)) {
    return command_line.GetSwitchValueASCII(switches::kWmClass);
  }
  return desktop_id;
}

std::string GetPerProfileDesktopId(const base::FilePath& profile_path,
                                   const base::FilePath& default_user_data_dir,
                                   const std::string& desktop_file_name) {
  // Like the AppUserModelID on Windows, the default profile in the default
  // user data directory keeps the browser's main identity. This keeps pinned
  // launchers and user-defined window manager rules working for the common
  // single-profile case.
  if (profile_path.empty() || profile_path.DirName() != default_user_data_dir ||
      profile_path.BaseName().value() == chrome::kInitialProfile) {
    return std::string();
  }
  // The ID is used as a .desktop file name, X11 WM_CLASS res_name (a Latin-1
  // string) and Wayland app_id. None of these limit the length, but profile
  // directory names are arbitrary with --profile-directory, so restrict them
  // to the characters that are valid in D-Bus names, which the desktop entry
  // spec recommends for desktop entry IDs. Spaces in particular break
  // xdg-desktop-menu (see https://bugs.freedesktop.org/show_bug.cgi?id=66605).
  std::string profile_id = profile_path.BaseName().value();
  std::ranges::replace_if(
      profile_id,
      [](char c) { return !base::IsAsciiAlphaNumeric(c) && c != '-'; }, '_');
  return base::StrCat({GetDesktopBaseName(desktop_file_name), "-", profile_id});
}

}  // namespace internal

std::string GetProgramClassName() {
  std::unique_ptr<base::Environment> env(base::Environment::Create());
  return internal::GetProgramClassName(*base::CommandLine::ForCurrentProcess(),
                                       chrome::GetDesktopName(env.get()));
}

std::string GetProgramClassClass() {
  std::unique_ptr<base::Environment> env(base::Environment::Create());
  return internal::GetProgramClassClass(*base::CommandLine::ForCurrentProcess(),
                                        chrome::GetDesktopName(env.get()));
}

std::string GetProgramClassClassForDesktopId(const std::string& desktop_id) {
  return internal::GetProgramClassClassForDesktopId(
      *base::CommandLine::ForCurrentProcess(), desktop_id);
}

std::string GetIconName() {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  return "google-chrome";
#else  // BUILDFLAG(CHROMIUM_BRANDING)
  return "chromium-browser";
#endif
}

base::FilePath GetSnapRealHome(base::Environment* env) {
  CHECK(env);
  if (base::nix::GetAppSandbox() != base::nix::AppSandbox::kSnap) {
    return base::FilePath();
  }
  base::FilePath real_home(env->GetVar("SNAP_REAL_HOME").value_or(""));
  if (real_home.empty() || !real_home.IsAbsolute()) {
    return base::FilePath();
  }
  return real_home;
}

base::FilePath GetHostXDGDataWriteLocation(base::Environment* env) {
  base::FilePath real_home = GetSnapRealHome(env);
  if (!real_home.empty()) {
    return real_home.Append(".local").Append("share");
  }
  return base::nix::GetXDGDataWriteLocation(env);
}

base::FilePath GetHostDesktopDirectory(base::Environment* env) {
  base::FilePath real_home = GetSnapRealHome(env);
  if (real_home.empty()) {
    base::FilePath desktop_path;
    base::PathService::Get(base::DIR_USER_DESKTOP, &desktop_path);
    return desktop_path;
  }

  // Parse XDG_DESKTOP_DIR like xdg_user_dir_lookup() does, but relative to the
  // real home. Lines look like XDG_DESKTOP_DIR="$HOME/Desktop" or
  // XDG_DESKTOP_DIR="/absolute/path".
  std::string contents;
  if (base::ReadFileToString(
          real_home.Append(".config").Append("user-dirs.dirs"), &contents)) {
    for (std::string_view line :
         base::SplitStringPiece(contents, "\n", base::TRIM_WHITESPACE,
                                base::SPLIT_WANT_NONEMPTY)) {
      std::optional<std::string_view> value =
          base::RemovePrefix(line, "XDG_DESKTOP_DIR=\"");
      if (!value) {
        continue;
      }
      size_t end = value->find('"');
      if (end == std::string_view::npos) {
        continue;
      }
      std::string_view path = value->substr(0, end);
      if (path.starts_with("$HOME")) {
        std::string_view relative = path.substr(5);
        if (!relative.empty() && relative[0] != '/') {
          continue;
        }
        relative = base::TrimString(relative, "/", base::TRIM_LEADING);
        return relative.empty() ? real_home : real_home.Append(relative);
      }
      if (path.starts_with('/')) {
        return base::FilePath(path);
      }
    }
  }
  return real_home.Append("Desktop");
}

bool GetExistingShortcutContents(base::Environment* env,
                                 const base::FilePath& desktop_filename,
                                 std::string* output) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  std::vector<base::FilePath> search_paths =
      base::nix::GetXDGDataSearchLocations(env);
  // In a snap, launchers are installed into the real home, which isn't one of
  // the XDG data directories. Outside of a snap, this is XDG_DATA_HOME, which
  // already is the first search path.
  base::FilePath host_data_dir = GetHostXDGDataWriteLocation(env);
  if (!std::ranges::contains(search_paths, host_data_dir)) {
    search_paths.insert(search_paths.begin(), host_data_dir);
  }

  for (std::vector<base::FilePath>::const_iterator i = search_paths.begin();
       i != search_paths.end(); ++i) {
    base::FilePath path = i->Append("applications").Append(desktop_filename);
    VLOG(1) << "Looking for desktop file in " << path.value();
    if (base::PathExists(path)) {
      VLOG(1) << "Found desktop file at " << path.value();
      return base::ReadFileToString(path, output);
    }
  }

  return false;
}

std::optional<base::SafeBaseName> GetUniqueWebShortcutFilename(
    const std::string& name,
    const base::FilePath& desktop_path) {
  // Use a prefix, because xdg-desktop-menu requires it.
  std::string filename =
      base::StrCat({chrome::kBrowserProcessExecutableName, "-", name});
  base::i18n::ReplaceIllegalCharactersInPath(&filename, '_');
  base::ReplaceChars(filename, " \n\r", "_", &filename);
  std::optional<base::SafeBaseName> opt_base_name_no_extension =
      base::SafeBaseName::Create(filename);
  // There should never be any path separators, as
  // `ReplaceIllegalCharactersInPath` removes them.
  CHECK(opt_base_name_no_extension);
  base::FilePath base_name_no_extension = opt_base_name_no_extension->path();

  if (desktop_path.empty()) {
    return std::nullopt;
  }

  // Using DCHECK because this is a slightly expensive check. This should be
  // guaranteed by `ReplaceIllegalCharactersInPath`.
  CHECK(base::i18n::IsFilenameLegal(base_name_no_extension.AsUTF16Unsafe()),
        base::NotFatalUntil::M162);

  base::FilePath filepath =
      desktop_path.Append(base_name_no_extension.AddExtension(".desktop"));
  return base::SafeBaseName::Create(
      base::GetUniquePathWithSuffixFormat(filepath, "_%d"));
}

std::vector<base::FilePath> GetExistingProfileShortcutFilenames(
    const base::FilePath& profile_path,
    const base::FilePath& directory) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  // Use a prefix, because xdg-desktop-menu requires it.
  std::string prefix(chrome::kBrowserProcessExecutableName);
  prefix.append("-");
  std::string suffix("-");
  suffix.append(profile_path.BaseName().value());
  base::i18n::ReplaceIllegalCharactersInPath(&suffix, '_');
  // Spaces in filenames break xdg-desktop-menu
  // (see https://bugs.freedesktop.org/show_bug.cgi?id=66605).
  base::ReplaceChars(suffix, " ", "_", &suffix);
  std::string glob = prefix + "*" + suffix + ".desktop";

  base::FileEnumerator files(directory, false, base::FileEnumerator::FILES,
                             glob);
  base::FilePath shortcut_file = files.Next();
  std::vector<base::FilePath> shortcut_paths;
  while (!shortcut_file.empty()) {
    shortcut_paths.push_back(shortcut_file.BaseName());
    shortcut_file = files.Next();
  }
  return shortcut_paths;
}

std::string GetDesktopFileContents(
    const base::FilePath& chrome_exe_path,
    const std::string& app_name,
    const GURL& url,
    const std::string& extension_id,
    const std::u16string& title,
    const std::string& icon_name,
    const base::FilePath& profile_path,
    const std::string& categories,
    const std::string& mime_type,
    bool no_display,
    const std::string& run_on_os_login_mode,
    std::set<web_app::DesktopActionInfo> action_info) {
  base::CommandLine cmd_line = shell_integration::CommandLineArgsForLauncher(
      EscapeBackslashesForDesktopFileExec(url), extension_id, profile_path,
      run_on_os_login_mode);
  cmd_line.SetProgram(chrome_exe_path);
  const std::string wmclass =
      extension_id.empty() ? GetWMClassFromAppName(app_name)
                           : GetXdgAppIdForWebApp(app_name, profile_path);
  return GetDesktopFileContentsForCommand(
      cmd_line, app_name, url, title, icon_name, wmclass, categories, mime_type,
      no_display, GetDirectLaunchMimeTypeHandler(), std::move(action_info));
}

namespace {

// Implements GetDesktopFileContentsForCommand(). If `accepts_uris` is true,
// the Exec key gets a %U placeholder even if there are no MIME types, so that
// URLs and files dropped onto the launcher are passed to the browser.
std::string GetDesktopFileContentsForCommandImpl(
    const base::CommandLine& command_line,
    const std::string& app_name,
    const GURL& url,
    const std::u16string& title,
    const std::string& icon_name,
    const std::string& wmclass,
    const std::string& categories,
    const std::string& mime_type,
    bool no_display,
    std::string_view extra_mime_types,
    std::set<web_app::DesktopActionInfo> action_info,
    bool accepts_uris) {
#if defined(USE_GLIB)
  // See http://standards.freedesktop.org/desktop-entry-spec/latest/
  GKeyFile* key_file = g_key_file_new();

  // Set keys with fixed values.
  g_key_file_set_string(key_file, kDesktopEntry, "Version", "1.0");
  g_key_file_set_string(key_file, kDesktopEntry, "Terminal", "false");
  g_key_file_set_string(key_file, kDesktopEntry, "Type", "Application");

  // Set the "Name" key.
  std::string final_title = base::UTF16ToUTF8(title);
  // Make sure no endline characters can slip in and possibly introduce
  // additional lines (like Exec, which makes it a security risk). Also
  // use the URL as a default when the title is empty.
  if (final_title.empty() ||
      final_title.find("\n") != std::string::npos ||
      final_title.find("\r") != std::string::npos) {
    final_title = url.spec();
  }
  g_key_file_set_string(key_file, kDesktopEntry, "Name", final_title.c_str());

  base::CommandLine modified_command_line(command_line);

  // Set the "MimeType" key.
  bool include_U = accepts_uris;
  if (!mime_type.empty() && mime_type.find("\n") == std::string::npos &&
      mime_type.find("\r") == std::string::npos) {
    std::string full_mime_type = mime_type;
    if (!extra_mime_types.empty()) {
      if (!full_mime_type.empty() && full_mime_type.back() != ';') {
        full_mime_type += ';';
      }
      base::StrAppend(&full_mime_type, {extra_mime_types});
    }
    g_key_file_set_string(key_file, kDesktopEntry, "MimeType",
                          full_mime_type.c_str());

    // Some Linux Desktop Environments don't show file handlers unless they
    // specify where to place file arguments.
    // Note: We only include this parameter if the application is actually able
    // to handle files, to prevent it showing up in the list of all applications
    // which can handle files.
    include_U = true;
  }

  // Set the "Exec" key.
  std::string final_path =
      QuoteCommandLineForDesktopFileExec(modified_command_line);
  if (include_U) {
    final_path += " %U";
  }
  g_key_file_set_string(key_file, kDesktopEntry, "Exec", final_path.c_str());

  // Set the "Icon" key.
  if (!icon_name.empty()) {
    g_key_file_set_string(key_file, kDesktopEntry, "Icon", icon_name.c_str());
  } else {
    g_key_file_set_string(key_file, kDesktopEntry, "Icon",
                          GetIconName().c_str());
  }

  // Set the "Categories" key.
  if (!categories.empty()) {
    g_key_file_set_string(
        key_file, kDesktopEntry, "Categories", categories.c_str());
  }

  // Set the "NoDisplay" key.
  if (no_display)
    g_key_file_set_string(key_file, kDesktopEntry, "NoDisplay", "true");

  g_key_file_set_string(key_file, kDesktopEntry, "StartupWMClass",
                        wmclass.c_str());

  SetActionsForDesktopApplication(command_line, key_file,
                                  std::move(action_info));

  std::string output_buffer = GetFileContents(key_file);

  g_key_file_free(key_file);
  return output_buffer;
#else
  NOTIMPLEMENTED();
  return std::string();
#endif
}

}  // namespace

std::string GetDesktopFileContentsForCommand(
    const base::CommandLine& command_line,
    const std::string& app_name,
    const GURL& url,
    const std::u16string& title,
    const std::string& icon_name,
    const std::string& wmclass,
    const std::string& categories,
    const std::string& mime_type,
    bool no_display,
    std::string_view extra_mime_types,
    std::set<web_app::DesktopActionInfo> action_info) {
  return GetDesktopFileContentsForCommandImpl(
      command_line, app_name, url, title, icon_name, wmclass, categories,
      mime_type, no_display, extra_mime_types, std::move(action_info),
      /*accepts_uris=*/false);
}

std::string GetDesktopFileContentsForProfile(const base::FilePath& chrome_exe,
                                             const base::FilePath& profile_path,
                                             const std::string& desktop_id,
                                             const std::u16string& title,
                                             const base::FilePath& icon_path) {
  base::CommandLine command_line(chrome_exe);
  command_line.AppendSwitchPath(switches::kProfileDirectory,
                                profile_path.BaseName());
  // StartupWMClass is derived from the app name, which matches the X11
  // res_name and Wayland app_id of the profile's browser windows. No MIME types
  // are registered, so the entry doesn't compete with the main browser entry as
  // a handler, but URLs dropped onto the launcher still open in the profile.
  return GetDesktopFileContentsForCommandImpl(
      command_line, /*app_name=*/desktop_id, /*url=*/GURL(), title,
      icon_path.value(), GetWMClassFromAppName(desktop_id),
      /*categories=*/"Network;WebBrowser;",
      /*mime_type=*/"", /*no_display=*/false, /*extra_mime_types=*/"",
      /*action_info=*/{}, /*accepts_uris=*/true);
}

std::string GetDesktopFileContentsForUrlShortcut(
    const std::string& title,
    const GURL& url,
    const base::FilePath& icon_path,
    const base::FilePath& profile_path) {
  CHECK(url.is_valid());
  CHECK(!profile_path.empty());
  CHECK(!icon_path.empty());
#if defined(USE_GLIB)
  base::FilePath chrome_exe_path =
      shell_integration_linux::internal::GetChromeExePath();
  base::CommandLine command_line = CommandLineArgsForUrlShortcut(
      chrome_exe_path, profile_path, EscapeBackslashesForDesktopFileExec(url));

  // See http://standards.freedesktop.org/desktop-entry-spec/latest/
  GKeyFile* key_file = g_key_file_new();

  // Set keys with fixed values.
  g_key_file_set_string(key_file, kDesktopEntry, "Version", "1.0");
  g_key_file_set_string(key_file, kDesktopEntry, "Type", "Application");

  std::string final_title;
  // Make sure no endline characters can slip in and possibly introduce
  // additional lines (like Exec, which makes it a security risk).
  base::ReplaceChars(title, "\n\r", "", &final_title);
  if (final_title.empty()) {
    final_title = url.spec();
  }
  g_key_file_set_string(key_file, kDesktopEntry, "Name", final_title.c_str());

  std::string final_path = QuoteCommandLineForDesktopFileExec(command_line);
  g_key_file_set_string(key_file, kDesktopEntry, "Exec", final_path.c_str());

  // Set the "Icon" key.
  g_key_file_set_string(key_file, kDesktopEntry, "Icon",
                        icon_path.value().c_str());

  g_key_file_set_string(key_file, kDesktopEntry, "URL", url.spec().c_str());

  std::string comment = l10n_util::GetStringFUTF8(
      IDS_DESKTOP_SHORTCUT_COMMENT, base::UTF8ToUTF16(url.spec()));
  g_key_file_set_string(key_file, kDesktopEntry, "Comment", comment.c_str());

  std::string output_buffer = GetFileContents(key_file);

  g_key_file_free(key_file);
  return output_buffer;
#else
  NOTREACHED();
#endif
}

std::string GetDirectoryFileContents(const std::u16string& title,
                                     const std::string& icon_name) {
#if defined(USE_GLIB)
  // See http://standards.freedesktop.org/desktop-entry-spec/latest/
  GKeyFile* key_file = g_key_file_new();

  g_key_file_set_string(key_file, kDesktopEntry, "Version", "1.0");
  g_key_file_set_string(key_file, kDesktopEntry, "Type", "Directory");
  std::string final_title = base::UTF16ToUTF8(title);
  g_key_file_set_string(key_file, kDesktopEntry, "Name", final_title.c_str());
  if (!icon_name.empty()) {
    g_key_file_set_string(key_file, kDesktopEntry, "Icon", icon_name.c_str());
  } else {
    g_key_file_set_string(key_file, kDesktopEntry, "Icon",
                          GetIconName().c_str());
  }

  std::string output_buffer = GetFileContents(key_file);

  g_key_file_free(key_file);
  return output_buffer;
#else
  NOTIMPLEMENTED();
  return std::string();
#endif
}

base::FilePath GetMimeTypesRegistrationFilename(
    const base::FilePath& profile_path,
    const webapps::AppId& app_id) {
  CHECK(!profile_path.empty() && !app_id.empty(), base::NotFatalUntil::M162);

  // Use a prefix to clearly group files created by Chrome.
  std::string filename = base::StringPrintf(
      "%s-%s-%s%s", chrome::kBrowserProcessExecutableName, app_id.c_str(),
      profile_path.BaseName().value().c_str(), ".xml");

  // Replace illegal characters and spaces in |filename|.
  base::i18n::ReplaceIllegalCharactersInPath(&filename, '_');
  base::ReplaceChars(filename, " ", "_", &filename);

  return base::FilePath(filename);
}

namespace {

// Max file extension length matching base/nix/mime_util_xdg.cc.
constexpr size_t kMaxMimeFileExtensionLength = 100;

// Low glob weight emitted for web app custom MIME types so standard weight-50
// system and user MIME definitions take precedence.
constexpr char kWebAppGlobWeight[] = "1";

bool IsValidFileExtensionForMimeRegistration(std::string_view file_extension) {
  if (file_extension.size() < 2 ||
      file_extension.size() > kMaxMimeFileExtensionLength ||
      file_extension[0] != '.' || !base::IsStringUTF8(file_extension)) {
    return false;
  }

  for (char c : file_extension.substr(1)) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if (uc < 0x20 || uc == 0x7f || base::IsAsciiWhitespace(c)) {
      return false;
    }
    // Disallow additional dots (avoiding compound-suffix overrides and empty
    // segments), glob metacharacters, path separators, and the shared-mime-info
    // globs2 field delimiter.
    if (c == '.' || c == '*' || c == '?' || c == '[' || c == ']' || c == '/' ||
        c == '\\' || c == ':') {
      return false;
    }
  }

  if (base::i18n::ContainsUnicodeControlOrFormat(
          base::UTF8ToUTF16(file_extension))) {
    return false;
  }

  return true;
}

bool IsSafeGenericMimeType(std::string_view mime_lower) {
  return mime_lower == "application/octet-stream" ||
         mime_lower == "application/json" || mime_lower == "text/plain" ||
         mime_lower == "text/csv" || mime_lower == "text/markdown";
}

bool IsRestrictedBrowserMimeType(std::string_view mime_lower) {
  if (IsSafeGenericMimeType(mime_lower)) {
    return false;
  }
  // Exclude standard web, document, script, and browser-internal MIME types
  // even when absent from the local XDG mime.cache or net's built-in table.
  if (mime_lower == "text/html" || mime_lower == "text/xml" ||
      mime_lower == "text/xsl" || mime_lower == "text/pdf" ||
      mime_lower == "application/pdf" ||
      mime_lower == "application/x-google-chrome-pdf" ||
      mime_lower == "application/webbundle" ||
      mime_lower == "application/signed-exchange" ||
      mime_lower.ends_with("+xml")) {
    return true;
  }
  if (blink::IsSupportedImageMimeType(mime_lower) ||
      blink::IsSupportedJavascriptMimeType(mime_lower) ||
      blink::IsWasmMIMEType(mime_lower) || blink::IsXMLMimeType(mime_lower) ||
      blink::IsUnsupportedTextMimeType(mime_lower)) {
    return true;
  }
  // Exclude remaining browser-handled non-image MIME types (e.g. MHTML and
  // media types), while keeping custom plain-text (`text/*`) and custom
  // `+json` (`application/*+json`) types that are not otherwise known.
  if (blink::IsSupportedNonImageMimeType(mime_lower)) {
    const bool is_custom_plain_text = mime_lower.starts_with("text/");
    const bool is_custom_json = mime_lower.starts_with("application/") &&
                                blink::IsJSONMimeType(mime_lower);
    if (!is_custom_plain_text && !is_custom_json) {
      return true;
    }
  }
  return false;
}

bool MatchesExtensionGlob(std::string_view glob_pattern,
                          std::string_view ext_lower) {
  if (!glob_pattern.starts_with("*.")) {
    return false;
  }
  std::string pattern_lower = base::ToLowerASCII(glob_pattern);
  std::string candidate = base::StrCat({"x.", ext_lower});
  return fnmatch(pattern_lower.c_str(), candidate.c_str(), 0) == 0;
}

base::FilePath CanonicalizePath(const base::FilePath& path) {
  if (path.empty()) {
    return path;
  }
  base::FilePath resolved = base::MakeAbsoluteFilePath(path);
  return resolved.empty() ? path.StripTrailingSeparators() : resolved;
}

void LoadSystemXdgMimeCache(base::Environment* env,
                            base::nix::MimeCacheInfo& system_cache) {
  base::flat_set<base::FilePath> visited_dirs;
  if (base::FilePath user_dir =
          CanonicalizePath(base::nix::GetXDGDataWriteLocation(env));
      !user_dir.empty()) {
    visited_dirs.insert(std::move(user_dir));
  }

  for (const base::FilePath& dir : base::nix::GetXDGDataSearchLocations(env)) {
    if (dir.empty()) {
      continue;
    }
    const base::FilePath mime_cache = dir.Append("mime/mime.cache");
    if (!base::PathExists(mime_cache)) {
      continue;
    }
    if (!visited_dirs.insert(CanonicalizePath(dir)).second) {
      continue;
    }
    std::optional<base::nix::MimeCacheInfo> info =
        base::nix::ParseMimeCache(mime_cache);
    if (!info) {
      continue;
    }
    for (auto& [ext, mimes] : info->extension_mime_types) {
      system_cache.extension_mime_types[ext].merge(mimes);
    }
    system_cache.known_mime_types.merge(info->known_mime_types);
    std::ranges::move(info->globs, std::back_inserter(system_cache.globs));
  }
}

}  // namespace

std::string GetMimeTypesRegistrationFileContents(
    base::Environment* env,
    const apps::FileHandlers& file_handlers) {
  CHECK(env);

  base::nix::MimeCacheInfo system_cache;
  LoadSystemXdgMimeCache(env, system_cache);

  std::map<std::string, std::string> emitted_extensions;
  XmlWriter writer;
  bool has_entries = false;

  writer.StartWriting();
  writer.StartElement("mime-info");
  writer.AddAttribute("xmlns",
                      "http://www.freedesktop.org/standards/shared-mime-info");

  for (const auto& file_handler : file_handlers) {
    for (const auto& accept_entry : file_handler.accept) {
      // Only register valid standard IANA top-level MIME types. FreeDesktop
      // pseudo-MIME types (such as "x-scheme-handler/*", "x-content/*",
      // "x-directory/*", and "x-special/*") and other "x-*" top-level types
      // are skipped here so they are filtered out from shared MIME-info
      // registration XML files.
      if (!blink::IsValidFileHandlerMimeType(accept_entry.mime_type)) {
        continue;
      }

      const std::string mime_lower = base::ToLowerASCII(accept_entry.mime_type);
      if (IsRestrictedBrowserMimeType(mime_lower)) {
        continue;
      }

      const bool is_safe_generic = IsSafeGenericMimeType(mime_lower);
      base::FilePath::StringType unused_ext;
      const bool is_known_mime =
          is_safe_generic ||
          system_cache.known_mime_types.contains(mime_lower) ||
          net::GetPreferredExtensionForMimeType(mime_lower, &unused_ext);

      std::vector<std::string> valid_extensions;
      for (const auto& file_extension : accept_entry.file_extensions) {
        if (!IsValidFileExtensionForMimeRegistration(file_extension)) {
          continue;
        }
        const std::string ext_lower =
            base::ToLowerASCII(std::string_view(file_extension).substr(1));

        // Skip extensions already defined in net's built-in mappings.
        std::string unused_mime;
        if (net::GetWellKnownMimeTypeFromExtension(ext_lower, &unused_mime)) {
          continue;
        }

        // Check whether a system/XDG_DATA_DIRS cache already defines this
        // extension via suffix tree or glob. Matching (mime_type, ext) pairs
        // are re-emitted at low weight (without <comment>) so uninstalling an
        // XDG_DATA_DIRS package (e.g., Flatpak/Snap) leaves the PWA's fallback
        // definition intact, while conflicting MIME types are skipped.
        bool system_knows_ext = false;
        bool system_matches_mime = false;
        if (auto it = system_cache.extension_mime_types.find(ext_lower);
            it != system_cache.extension_mime_types.end()) {
          system_knows_ext = true;
          system_matches_mime = it->second.contains(mime_lower);
        }
        for (const base::nix::MimeGlob& glob : system_cache.globs) {
          if (MatchesExtensionGlob(glob.pattern, ext_lower)) {
            system_knows_ext = true;
            if (glob.mime_type == mime_lower) {
              system_matches_mime = true;
            }
          }
        }

        if (system_knows_ext) {
          if (!system_matches_mime) {
            continue;
          }
        } else if (is_known_mime && !is_safe_generic) {
          // Do not bind brand-new extensions to known non-generic system or
          // net MIME types (e.g., application/x-desktop,
          // application/x-executable).
          continue;
        }

        // Avoid emitting conflicting MIME types for the same extension within
        // one XML registration file.
        if (auto it = emitted_extensions.find(ext_lower);
            it != emitted_extensions.end() && it->second != mime_lower) {
          continue;
        }

        emitted_extensions.emplace(ext_lower, mime_lower);
        valid_extensions.push_back(file_extension);
      }

      if (valid_extensions.empty()) {
        continue;
      }

      has_entries = true;
      writer.StartElement("mime-type");
      writer.AddAttribute("type", accept_entry.mime_type);

      // Omit <comment> for already-known and generic MIME types so web apps
      // cannot overwrite existing OS descriptions.
      if (!is_known_mime && !file_handler.display_name.empty()) {
        writer.WriteElement("comment",
                            base::UTF16ToUTF8(file_handler.display_name));
      }
      for (const auto& file_extension : valid_extensions) {
        writer.StartElement("glob");
        writer.AddAttribute("pattern", "*" + file_extension);
        writer.AddAttribute("weight", kWebAppGlobWeight);
        writer.EndElement();  // "glob"
      }
      writer.EndElement();  // "mime-type"
    }
  }

  if (!has_entries) {
    return std::string();
  }

  writer.EndElement();  // "mime-info"
  writer.StopWriting();
  return writer.GetWrittenString();
}

}  // namespace shell_integration_linux

namespace shell_integration {

bool SetAsDefaultBrowser() {
  return shell_integration_linux::SetDefaultWebClient(std::string());
}

bool SetAsDefaultClientForScheme(const std::string& scheme) {
  return shell_integration_linux::SetDefaultWebClient(scheme);
}

std::u16string GetApplicationNameForScheme(const GURL& url) {
  if (!url.has_scheme()) {
    return std::u16string();
  }

  std::unique_ptr<base::Environment> env(base::Environment::Create());
  shell_integration_linux::SchemeHandlerLookupResult lookup =
      shell_integration_linux::LookupDefaultSchemeHandler(env.get(), url);

  if (lookup.status ==
      shell_integration_linux::SchemeHandlerLookupStatus::kFound) {
    std::string desktop_file_contents;
    if (shell_integration_linux::GetExistingShortcutContents(
            env.get(), lookup.desktop_file, &desktop_file_contents)) {
      std::string application_name = shell_integration_linux::
          GetDesktopEntryStringValueFromFromDesktopFile("Name",
                                                        desktop_file_contents);
      if (!application_name.empty()) {
        return base::UTF8ToUTF16(application_name);
      }
    }
    return u"xdg-open";
  }

  // Inside Flatpak or Snap sandboxes, host scheme handlers are opened through
  // the OpenURI portal and are not visible to xdg-settings/xdg-mime inside the
  // container. Return the xdg-open fallback here; DefaultSchemeClientWorker
  // refines it asynchronously via OpenURI.SchemeSupported (v5+) on the UI
  // thread. Also keep the xdg-open fallback when the lookup tools themselves
  // could not run.
  if (base::nix::GetAppSandbox() != base::nix::AppSandbox::kNone ||
      lookup.status ==
          shell_integration_linux::SchemeHandlerLookupStatus::kLookupFailed ||
      !base::FeatureList::IsEnabled(features::kXdgRequireSchemeHandler)) {
    return u"xdg-open";
  }

  return std::u16string();
}

DefaultWebClientState GetDefaultBrowser() {
  return shell_integration_linux::GetIsDefaultWebClient(std::string());
}

bool IsFirefoxDefaultBrowser() {
  std::string browser;
  // Return value is ignored here.
  shell_integration_linux::RunXdgSettings(
      {"get", shell_integration_linux::kXdgSettingsDefaultBrowser}, &browser);
  return browser.find("irefox") != std::string::npos;
}

DefaultWebClientState IsDefaultClientForScheme(const std::string& scheme) {
  return shell_integration_linux::GetIsDefaultWebClient(scheme);
}

std::string GetDirectLaunchUrlScheme() {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // On Linux, channel determination is static and tied to the installed
  // package, unlike macOS and Windows which support "floating" channels.
  // For security reasons, the custom URI scheme handler is only registered
  // for Google Chrome in stable and extended stable channels. For other
  // channels (beta, dev, canary), an empty string is returned to omit the
  // handler from the .desktop file.
  switch (chrome::GetChannel()) {
    case version_info::Channel::CANARY:
    case version_info::Channel::DEV:
    case version_info::Channel::BETA:
      return "";
    case version_info::Channel::STABLE:
    case version_info::Channel::UNKNOWN:
      return "google-chrome";
  }
#else
  return "chromium";
#endif
}

namespace internal {

DefaultWebClientSetPermission GetPlatformSpecificDefaultWebClientSetPermission(
    WebClientSetMethod method) {
  return SET_DEFAULT_UNATTENDED;
}

}  // namespace internal

}  // namespace shell_integration
