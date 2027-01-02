#pragma once

#include <juce_events/juce_events.h>

#include <atomic>
#include <mutex>

// Looks for a newer release on GitHub when the app starts and twice a day, and
// installs it when asked. Never installs by itself: the app may be on air.
// Everything slow runs on its own thread; the window polls status().
class Updater : private juce::Thread {
public:
  enum class State { idle, upToDate, available, downloading, installing };
  struct Status {
    State state = State::idle;
    juce::String version; // the newer one, without the "v"
    int percent = 0;      // while downloading
    juce::String error;   // why the last install didn't happen
  };

  explicit Updater(const juce::String& currentVersion);
  ~Updater() override;

  Status status() const;
  const juce::String& currentVersion() const { return current; }

  // Downloads the installer, checks it against GitHub's SHA-256, and runs it.
  // The installer closes this app and starts the new one, which connects again
  // if reconnect is set.
  void install(bool reconnect);

  // The zip has no installer to update: its user gets the download page.
  static bool isInstalled();
  static void openDownloadPage();

  // "0.5.0" is newer than "0.4.2", and than its own test build "0.5.0-dev".
  static bool isNewer(const juce::String& candidate, const juce::String& current);

private:
  void run() override;
  bool check();
  juce::String downloadAndRun(); // returns an error, or nothing
  void setState(State state, const juce::String& error = {});

  const juce::String current;
  mutable std::mutex mutex;
  Status shared;
  // Only the updater's thread touches these.
  juce::String installerUrl, installerSha256;
  juce::int64 installerSize = 0;

  std::atomic<bool> installRequested{false}, reconnectAfter{false};
};
