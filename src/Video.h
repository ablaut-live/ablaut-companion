#pragma once

// Video capture through DirectShow: webcams, capture cards (Blackmagic
// DeckLink) and virtual cameras such as vMix Video, which Windows' newer
// camera API does not list. Each device runs its own graph on its own
// thread and hands frames over as I420, ready for LiveKit.

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <vector>

namespace video {

struct Device {
  juce::String name; // as the device calls itself
  juce::String id;   // the DirectShow moniker's display name: stable while it is installed
};

juce::Array<Device> listDevices();

class Capture : private juce::Thread {
public:
  // An I420 frame: Y, then U, then V, width and height even.
  using Callback = std::function<void(const uint8_t* i420, int width, int height, int64_t timestampUs)>;

  Capture();
  ~Capture() override;

  void start(const Device& d, Callback cb);
  void stop();
  juce::String status() const;

  // Larger frames are halved until they fit in this (keeps the encoder light).
  static constexpr int kMaxWidth = 1280, kMaxHeight = 720;
  // Every frame of the source (50 fps for a 50 fps vMix output), or every
  // other one, for every capture (lighter on the encoder and the network).
  static inline std::atomic<bool> halfRate{false};

  // From the DirectShow streaming thread.
  void onSample(double time, const uint8_t* bgrx, int length);

private:
  void run() override;
  bool runOnce();
  void setStatus(const juce::String& s);

  Device device;
  Callback callback;
  int width = 0, height = 0, stride = 0;
  bool bottomUp = true;
  int sampleCount = 0;
  std::atomic<int> frames{0};
  std::vector<uint8_t> i420;
  mutable juce::CriticalSection statusLock;
  juce::String statusText;
};

} // namespace video
