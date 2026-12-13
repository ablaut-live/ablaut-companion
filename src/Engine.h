#pragma once

// Audio for the companion: any number of languages, each sending from a
// channel of its own device and playing to a channel of its own device.
// Devices are opened when a language uses them and shared between languages
// that pick the same one, so a USB interface, a virtual cable, a playback
// device and an ASIO driver can all be in use at once.
//
// Device keys, as saved in the settings:
//   in:<endpoint id>            a Windows recording device
//   in:loopback:<endpoint id>   what a Windows playback device plays
//   out:<endpoint id>           a Windows playback device
//   asio:<driver name>          an ASIO driver, for sending and receiving
//   video:<moniker>             a camera, capture card or vMix Video output
// ASIO allows one driver per program, so only one ASIO driver can be in use.
//
// Everything runs at 48 kHz: Windows converts, and ASIO is asked for 48 kHz.
// Each device runs on its own clock; the lanes' buffers absorb the drift.

#include "AblautLane.h"
#include "Video.h"
#include "Wasapi.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <deque>
#include <map>
#include <mutex>
#include <memory>
#include <vector>

// Which channels of a device: -1 none;  0..999 one;  1000 + k: k and k + 1.
struct Route {
  static constexpr int kNone = -1, kPair = 1000;
  static bool isPair(int r) { return r >= kPair; }
  static int first(int r) { return isPair(r) ? r - kPair : r; }
};

struct Language {
  explicit Language(int laneIndex) : lane(laneIndex) {}
  AblautLane lane;

  // Message thread.
  juce::String sendKey, returnKey, videoKey;

  // Read by the audio threads: the open device's id, and the channels.
  std::atomic<int> sendDevice{-1}, returnDevice{-1}, videoDevice{-1};
  std::atomic<int> sendRoute{Route::kNone}, returnRoute{Route::kNone};

  // Lines the sound up with the video: above 0 the sent audio waits this many
  // ms, below 0 the video does.
  static constexpr int kMaxAudioDelayMs = 1000, kMaxVideoDelayMs = 500;
  std::atomic<int> syncMs{0};

  // Audio thread of the send device.
  std::vector<float> delayLine = std::vector<float>(48000), sendScratch = std::vector<float>(8192);
  int delayWrite = 0;

  // Video delay (video thread).
  struct PendingFrame {
    double readyMs;
    std::vector<uint8_t> i420;
    int width, height;
  };
  std::deque<PendingFrame> pendingVideo;

  // Send and receive only what has a device, a channel and a link.
  void updateRoles() {
    const auto s = lane.getSettings();
    const bool sendsAudio = sendKey.isNotEmpty() && sendRoute.load() != Route::kNone;
    lane.setRoles((sendsAudio || videoKey.isNotEmpty()) && s.sendLink.isNotEmpty(),
                  returnKey.isNotEmpty() && returnRoute.load() != Route::kNone && s.returnLink.isNotEmpty());
  }
};

class Engine : private juce::AudioIODeviceCallback {
public:
  static constexpr double kRate = 48000.0;

  Engine();
  ~Engine() override;

  // --- Devices (message thread) ------------------------------------------------
  struct DeviceInfo {
    juce::String key, name;
    enum Kind { windowsIn, loopback, windowsOut, asio, camera } kind;
  };
  void scanDevices();
  const juce::Array<DeviceInfo>& sendDevices() const { return sendList; }
  const juce::Array<DeviceInfo>& returnDevices() const { return returnList; }
  const juce::Array<DeviceInfo>& videoDevices() const { return videoList; }

  // Channel names of a device (numbers, or the ASIO driver's names).
  juce::StringArray channelNames(const juce::String& key, bool input);
  // "Running", "Off", or what went wrong.
  juce::String deviceStatus(const juce::String& key);
  juce::String asioDetails();

  // Where a language sends from and plays to. Opens and closes devices.
  void setSend(Language& l, const juce::String& key, int route);
  void setReturn(Language& l, const juce::String& key, int route);
  void setVideo(Language& l, const juce::String& key);

  // --- Languages (message thread) ----------------------------------------------
  std::shared_ptr<Language> addLanguage();
  void removeLanguage(const std::shared_ptr<Language>& l);
  std::vector<std::shared_ptr<Language>> languages() const { return *list.load(); }

  void connect();
  void disconnect();
  bool wantsConnection() const { return connected.load(); }
  void closeAll();

  std::atomic<float> returnGain{1.0f}, bufferMs{80.0f};

private:
  using List = std::vector<std::shared_ptr<Language>>;

  struct Open {
    int id = 0;
    std::unique_ptr<wasapi::Capture> capture;
    std::unique_ptr<wasapi::Render> render;
    std::unique_ptr<video::Capture> video;
    int windowsChannels = 0;
  };

  void reconcile(); // opens what languages use, closes the rest
  bool openDevice(const juce::String& key, Open& o);
  void closeDevice(const juce::String& key, Open& o);
  const DeviceInfo* find(const juce::String& key) const;

  void captured(int id, const float* const* in, int numIn, int n);
  void rendered(int id, float* interleaved, int channels, int frames);
  void videoFrame(int id, const uint8_t* i420, int width, int height, int64_t timestampUs);
  void sendFrom(const List& l, int id, const float* const* in, int numIn, int n);
  template <typename AddFn> void playTo(const List& l, int id, AddFn add, int numOut, int n);

  void audioDeviceAboutToStart(juce::AudioIODevice*) override {}
  void audioDeviceStopped() override {}
  void audioDeviceIOCallbackWithContext(const float* const* in, int numIn, float* const* out, int numOut, int n,
                                        const juce::AudioIODeviceCallbackContext&) override;

  juce::Array<DeviceInfo> sendList, returnList, videoList;
  std::map<juce::String, Open> open;
  std::map<juce::String, juce::String> errors; // key -> why it could not open
  int nextDeviceId = 1;

  juce::AudioDeviceManager asio;
  juce::String asioKey; // the open ASIO driver's key, or empty
  std::atomic<int> asioId{-1};

  std::atomic<std::shared_ptr<const List>> list{std::make_shared<const List>()};
  int nextLaneIndex = 0;
  std::atomic<bool> connected{false};
};
