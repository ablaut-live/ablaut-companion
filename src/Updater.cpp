#include "Updater.h"

#define NOMINMAX
#include <windows.h>

#include <bcrypt.h>
#include <objbase.h>
#include <shellapi.h>

#include <vector>

namespace {

const juce::String kLatestApi = "https://api.github.com/repos/ablaut-live/ablaut-companion/releases/latest";
const juce::String kDownloads = "https://github.com/ablaut-live/ablaut-companion/releases/download/";
const juce::String kInstaller = "Ablaut-Companion-Setup.exe";
constexpr juce::int64 kMaxInstallerSize = 300 * 1024 * 1024;
constexpr int kCheckEveryMs = 12 * 60 * 60 * 1000;
constexpr int kRetryMs = 10 * 60 * 1000; // no network yet, for example right after Windows started

juce::File downloadFolder() {
  return juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Ablaut-Companion-update");
}

struct Handle {
  HANDLE h = nullptr;
  ~Handle() {
    if (h != nullptr && h != INVALID_HANDLE_VALUE)
      CloseHandle(h);
  }
};

// Lower-case hex SHA-256 of an open file, or nothing when it can't be read.
juce::String sha256(HANDLE file) {
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  UCHAR digest[32] = {};
  bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
            BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0;
  std::vector<UCHAR> block(1 << 16);
  DWORD got = 0;
  while (ok) {
    ok = ReadFile(file, block.data(), (DWORD)block.size(), &got, nullptr) != 0;
    if (!ok || got == 0)
      break;
    ok = BCryptHashData(hash, block.data(), got, 0) == 0;
  }
  ok = ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0;
  if (hash != nullptr)
    BCryptDestroyHash(hash);
  if (alg != nullptr)
    BCryptCloseAlgorithmProvider(alg, 0);
  return ok ? juce::String::toHexString(digest, sizeof(digest), 0) : juce::String();
}

} // namespace

Updater::Updater(const juce::String& version) : juce::Thread("Updater"), current(version) { startThread(); }

Updater::~Updater() { stopThread(12000); }

Updater::Status Updater::status() const {
  const std::lock_guard lock(mutex);
  return shared;
}

void Updater::setState(State state, const juce::String& error) {
  const std::lock_guard lock(mutex);
  shared.state = state;
  shared.error = error;
  shared.percent = 0;
}

void Updater::install(bool reconnect) {
  if (status().state != State::available)
    return;
  setState(State::downloading);
  reconnectAfter = reconnect;
  installRequested = true;
  notify();
}

bool Updater::isInstalled() {
  return juce::File::getSpecialLocation(juce::File::currentExecutableFile).getSiblingFile("unins000.exe").existsAsFile();
}

void Updater::openDownloadPage() {
  juce::URL("https://github.com/ablaut-live/ablaut-companion/releases/latest").launchInDefaultBrowser();
}

bool Updater::isNewer(const juce::String& candidate, const juce::String& current) {
  const auto numbers = [](const juce::String& v) {
    return juce::StringArray::fromTokens(v.upToFirstOccurrenceOf("-", false, false), ".", {});
  };
  const auto a = numbers(candidate), b = numbers(current);
  for (int i = 0; i < juce::jmax(a.size(), b.size()); ++i)
    if (a[i].getIntValue() != b[i].getIntValue())
      return a[i].getIntValue() > b[i].getIntValue();
  return current.containsChar('-') && !candidate.containsChar('-');
}

void Updater::run() {
  const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
  downloadFolder().deleteRecursively(); // the installer that brought this version
  int waitMs = 0;
  while (!threadShouldExit()) {
    if (installRequested.exchange(false)) {
      const auto error = downloadAndRun();
      // Still here: a finished update would have closed the app.
      if (!threadShouldExit())
        setState(State::available, error);
    } else {
      waitMs = check() ? kCheckEveryMs : kRetryMs;
    }
    wait(waitMs);
  }
  if (com)
    CoUninitialize();
}

bool Updater::check() {
  int httpStatus = 0;
  auto stream = juce::URL(kLatestApi).createInputStream(
      juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
          .withConnectionTimeoutMs(10000)
          .withExtraHeaders("Accept: application/vnd.github+json")
          .withStatusCode(&httpStatus));
  if (stream == nullptr || httpStatus != 200)
    return false;
  const auto release = juce::JSON::parse(stream->readEntireStreamAsString());
  const auto version = release["tag_name"].toString().trimCharactersAtStart("v");
  if (version.isEmpty())
    return false;

  juce::String url, digest;
  juce::int64 size = 0;
  if (const auto* assets = release["assets"].getArray())
    for (const auto& a : *assets)
      if (a["name"].toString() == kInstaller && a["state"].toString() == "uploaded") {
        url = a["browser_download_url"].toString();
        digest = a["digest"].toString();
        size = (juce::int64)a["size"];
      }
  const bool newer = isNewer(version, current);
  // A release is published minutes before its installer is built: look again soon.
  const bool usable = url.startsWith(kDownloads) && digest.startsWith("sha256:") && size > 0 && size <= kMaxInstallerSize;
  if (newer && !usable)
    return false;

  const std::lock_guard lock(mutex);
  // A click that came in during this check goes on with the release it was for.
  if (shared.state == State::downloading)
    return true;
  installerUrl = url;
  installerSha256 = digest.fromFirstOccurrenceOf("sha256:", false, false).toLowerCase();
  installerSize = size;
  shared.state = newer ? State::available : State::upToDate;
  shared.version = newer ? version : juce::String();
  return true;
}

juce::String Updater::downloadAndRun() {
  const auto folder = downloadFolder();
  folder.deleteRecursively();
  const auto file = folder.getChildFile(kInstaller);
  if (!folder.createDirectory())
    return "The download could not be saved";

  {
    int httpStatus = 0;
    auto in = juce::URL(installerUrl).createInputStream(
        juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
            .withConnectionTimeoutMs(10000)
            .withStatusCode(&httpStatus));
    if (in == nullptr || httpStatus != 200)
      return "The download failed";
    juce::FileOutputStream out(file);
    if (!out.openedOk())
      return "The download could not be saved";
    std::vector<char> block(1 << 16);
    juce::int64 total = 0;
    while (total < installerSize) {
      if (threadShouldExit())
        return {};
      const int got = in->read(block.data(), (int)block.size());
      if (got <= 0)
        break;
      if (!out.write(block.data(), (size_t)got))
        return "The download could not be saved";
      total += got;
      const std::lock_guard lock(mutex);
      shared.percent = (int)(100 * total / installerSize);
    }
    out.flush();
    if (out.getStatus().failed())
      return "The download could not be saved";
    if (total != installerSize)
      return "The download failed";
  }

  // Held open without write sharing until it runs, so that the file that was
  // checked is the file that gets admin rights.
  Handle checked{CreateFileW(file.getFullPathName().toWideCharPointer(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
  if (checked.h == INVALID_HANDLE_VALUE || sha256(checked.h) != installerSha256)
    return "The download was damaged";

  setState(State::installing);
  // "Start with Windows" may have changed in the app since Setup's own box was
  // set: leave it as it is now.
  juce::String params = "/SILENT /SP- /NORESTART /CLOSEAPPLICATIONS /MERGETASKS=\"!autostart\" /UPDATE=1";
  if (reconnectAfter)
    params << " /RECONNECT=1";
  const auto path = file.getFullPathName();
  SHELLEXECUTEINFOW info = {};
  info.cbSize = sizeof(info);
  info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
  info.lpFile = path.toWideCharPointer();
  info.lpParameters = params.toWideCharPointer();
  info.nShow = SW_SHOWNORMAL;
  if (!ShellExecuteExW(&info))
    return GetLastError() == ERROR_CANCELLED ? "The update was cancelled" : "Windows did not start the installer";
  Handle setup{info.hProcess};
  if (setup.h == nullptr)
    return "Windows did not start the installer";
  AllowSetForegroundWindow(GetProcessId(setup.h)); // so the admin prompt comes to the front

  // Setup closes this app when it is ready to replace it. If it ends first,
  // nothing was installed (for example "No" at the admin prompt).
  while (!threadShouldExit())
    if (WaitForSingleObject(setup.h, 100) != WAIT_TIMEOUT)
      return "The update was cancelled";
  return {};
}
