#pragma once

// Minimal WASAPI audio I/O for the companion app: shared mode, float at
// 48 kHz with the device's own channel count (Windows converts the sample
// rate and format), event driven.
// Inputs include loopback of playback devices, so any vMix bus sent to an
// output device can be picked up without a cable.

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>

namespace wasapi {

constexpr int kRate = 48000;

struct Device {
  juce::String id;     // endpoint id
  juce::String name;   // friendly name, as Windows shows it
  bool loopback = false; // record what this playback device plays
  juce::String key() const { return (loopback ? "loopback:" : "") + id; }
  juce::String label() const { return loopback ? "Playback: " + name : name; }
};

juce::Array<Device> listInputs();  // recording devices, then loopback of playback devices
juce::Array<Device> listOutputs(); // playback devices

// Channel count Windows mixes this device at (0 if it can't be opened).
int channelCount(const Device& d);

// Records a device and hands each packet, one buffer per channel, to a
// callback on its own thread.
class Capture : private juce::Thread {
public:
  using Callback = std::function<void(const float* const* channels, int numChannels, int frames)>;
  Capture();
  ~Capture() override;

  void start(const Device& d, Callback cb);
  void stop();

  int channels() const { return numChannels; }
  juce::String status() const;

private:
  void run() override;
  bool runOnce();
  void push(const float* interleaved, int frames, bool silent);

  static constexpr int kChunk = 4800;
  Device device;
  int numChannels = 0;
  Callback callback;
  juce::AudioBuffer<float> chunk{2, kChunk};
  mutable juce::CriticalSection statusLock;
  juce::String statusText;
  void setStatus(const juce::String& s);
};

// Plays to a device; pulls audio from a callback on its own thread.
class Render : private juce::Thread {
public:
  using Callback = std::function<void(float* interleaved, int channels, int frames)>;
  Render();
  ~Render() override;

  void start(const Device& d, Callback cb);
  void stop();
  bool running() const { return isThreadRunning(); }
  int channels() const { return numChannels; }
  juce::String status() const;

private:
  void run() override;
  bool runOnce();

  Device device;
  std::atomic<int> numChannels{0};
  Callback callback;
  mutable juce::CriticalSection statusLock;
  juce::String statusText;
  void setStatus(const juce::String& s);
};

} // namespace wasapi
