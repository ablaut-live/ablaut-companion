#pragma once

// Audio for the companion: one input device and one output device, each with
// as many channels as it has, and any number of languages. Each language
// sends from an input channel (or a mixed pair) and/or plays to an output
// channel (or a stereo pair).
//
// Two ways in and out:
//  - Windows audio: WASAPI, separate devices for in and out (loopback too).
//    The output device clocks everything, or a 10 ms timer when there is none.
//  - ASIO: one driver with all its channels, on the driver's own clock.

#include "AblautLane.h"
#include "Wasapi.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <memory>
#include <vector>

// Where a language's audio comes from or goes to.
//   -1: nowhere;  0..999: one channel;  1000 + k: channels k and k + 1.
struct Route {
  static constexpr int kNone = -1, kPair = 1000;
  static bool isPair(int r) { return r >= kPair; }
  static int first(int r) { return isPair(r) ? r - kPair : r; }
};

struct Language {
  explicit Language(int laneIndex) : lane(laneIndex) {}
  AblautLane lane;
  std::atomic<int> sendRoute{Route::kNone}, returnRoute{Route::kNone};

  // Send and receive only what has a route and a link.
  void updateRoles() {
    const auto s = lane.getSettings();
    lane.setRoles(sendRoute.load() != Route::kNone && s.sendLink.isNotEmpty(),
                  returnRoute.load() != Route::kNone && s.returnLink.isNotEmpty());
  }
};

class Engine : private juce::Thread, private juce::AudioIODeviceCallback {
public:
  Engine();
  ~Engine() override;

  // --- Devices (message thread) ------------------------------------------------
  void startWindows(const wasapi::Device* input, const wasapi::Device* output);
  juce::String startAsio(const juce::String& driver); // returns an error, or empty
  void stop();

  juce::StringArray asioDrivers();
  bool asioMode() const { return asioRunning; }
  juce::String asioStatus();

  // Channel names of the current input and output (empty when closed).
  juce::StringArray inputChannels();
  juce::StringArray outputChannels();

  wasapi::Capture capture;
  wasapi::Render render;

  // --- Languages (message thread) ----------------------------------------------
  std::shared_ptr<Language> addLanguage();
  void removeLanguage(const std::shared_ptr<Language>& l);
  std::vector<std::shared_ptr<Language>> languages() const;

  void connect();
  void disconnect();
  bool wantsConnection() const { return connected.load(); }

  std::atomic<float> returnGain{1.0f}, bufferMs{80.0f};

private:
  static constexpr int kMaxFrames = 4800;
  static constexpr int kTick = 480; // 10 ms at 48 kHz

  void prepare(double rate);
  void run() override; // clock when there is no output device
  void renderCallback(float* interleaved, int channels, int frames);
  void process(const float* const* in, int numIn, float* const* out, int numOut, int n);

  void audioDeviceAboutToStart(juce::AudioIODevice* d) override;
  void audioDeviceStopped() override {}
  void audioDeviceIOCallbackWithContext(const float* const* in, int numIn, float* const* out, int numOut, int n,
                                        const juce::AudioIODeviceCallbackContext&) override;

  juce::AudioDeviceManager asio;
  bool asioRunning = false;
  std::atomic<int> windowsInputs{0}; // capture channels, 0 without an input
  double rate = wasapi::kRate;

  juce::CriticalSection languagesLock; // the audio thread only try-locks it
  std::vector<std::shared_ptr<Language>> list;
  int nextLaneIndex = 0;
  std::atomic<bool> connected{false};

  juce::AudioBuffer<float> inBuf{2, kMaxFrames}, outBuf{2, kMaxFrames};
};
