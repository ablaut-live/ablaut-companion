#include "Engine.h"

Engine::Engine() : juce::Thread("Ablaut clock") { asio.initialise(0, 0, nullptr, false); }

Engine::~Engine() {
  stop();
  disconnect();
}

// --- Devices ---------------------------------------------------------------------

void Engine::prepare(double newRate) {
  rate = newRate;
  const juce::ScopedLock l(languagesLock);
  for (auto& lang : list)
    lang->lane.prepare(rate);
}

void Engine::startWindows(const wasapi::Device* input, const wasapi::Device* output) {
  stop();
  prepare(wasapi::kRate);
  if (input != nullptr) {
    capture.start(*input);
    inBuf.setSize(capture.channels(), kMaxFrames);
    windowsInputs = capture.channels();
  }
  if (output != nullptr)
    render.start(*output, [this](float* out, int channels, int n) { renderCallback(out, channels, n); });
  else
    startThread(juce::Thread::Priority::highest); // nothing to play to: keep time ourselves
}

juce::String Engine::startAsio(const juce::String& driver) {
  stop();
  asio.setCurrentAudioDeviceType("ASIO", true);
  auto setup = asio.getAudioDeviceSetup();
  setup.inputDeviceName = setup.outputDeviceName = driver;
  setup.useDefaultInputChannels = setup.useDefaultOutputChannels = false;
  // Every channel the driver has.
  setup.inputChannels.setRange(0, 512, true);
  setup.outputChannels.setRange(0, 512, true);
  const auto error = asio.setAudioDeviceSetup(setup, true);
  if (error.isNotEmpty())
    return error;
  asio.addAudioCallback(this);
  asioRunning = true;
  return {};
}

void Engine::stop() {
  if (asioRunning) {
    asio.removeAudioCallback(this);
    asio.closeAudioDevice();
    asioRunning = false;
  }
  stopThread(2000);
  render.stop();
  capture.stop();
  windowsInputs = 0;
}

juce::StringArray Engine::asioDrivers() {
  for (auto* type : asio.getAvailableDeviceTypes())
    if (type->getTypeName() == "ASIO") {
      type->scanForDevices();
      return type->getDeviceNames();
    }
  return {};
}

juce::String Engine::asioStatus() {
  if (auto* d = asio.getCurrentAudioDevice(); d != nullptr && asioRunning)
    return juce::String(d->getCurrentSampleRate() / 1000.0, 1) + " kHz, " +
           juce::String(d->getCurrentBufferSizeSamples()) + " samples";
  return {};
}

namespace {
juce::StringArray numbered(int n) {
  juce::StringArray names;
  if (n == 2)
    return {"Left", "Right"};
  for (int i = 0; i < n; ++i)
    names.add(juce::String(i + 1));
  return names;
}
} // namespace

juce::StringArray Engine::inputChannels() {
  if (asioRunning) {
    if (auto* d = asio.getCurrentAudioDevice())
      return d->getInputChannelNames();
    return {};
  }
  return numbered(windowsInputs.load());
}

juce::StringArray Engine::outputChannels() {
  if (asioRunning) {
    if (auto* d = asio.getCurrentAudioDevice())
      return d->getOutputChannelNames();
    return {};
  }
  return numbered(render.channels());
}

// --- Languages -------------------------------------------------------------------

std::shared_ptr<Language> Engine::addLanguage() {
  auto lang = std::make_shared<Language>(nextLaneIndex++);
  lang->lane.prepare(rate);
  if (connected)
    lang->lane.connect();
  const juce::ScopedLock l(languagesLock);
  list.push_back(lang);
  return lang;
}

void Engine::removeLanguage(const std::shared_ptr<Language>& lang) {
  {
    const juce::ScopedLock l(languagesLock);
    list.erase(std::remove(list.begin(), list.end(), lang), list.end());
  }
  lang->lane.disconnect();
}

std::vector<std::shared_ptr<Language>> Engine::languages() const {
  const juce::ScopedLock l(languagesLock);
  return list;
}

void Engine::connect() {
  connected = true;
  for (auto& lang : languages()) {
    lang->updateRoles();
    lang->lane.connect();
  }
}

void Engine::disconnect() {
  connected = false;
  for (auto& lang : languages())
    lang->lane.disconnect();
}

// --- Audio -----------------------------------------------------------------------

void Engine::run() {
  auto next = juce::Time::getMillisecondCounterHiRes();
  while (!threadShouldExit()) {
    const int n = kTick;
    const int got = capture.read(inBuf.getArrayOfWritePointers(), n);
    for (int ch = 0; ch < inBuf.getNumChannels(); ++ch)
      inBuf.clear(ch, got, n - got);
    process(inBuf.getArrayOfReadPointers(), windowsInputs.load(), nullptr, 0, n);
    next += 1000.0 * kTick / wasapi::kRate;
    const auto wait = next - juce::Time::getMillisecondCounterHiRes();
    if (wait > 0)
      juce::Thread::sleep((int)wait);
    else if (wait < -200.0)
      next = juce::Time::getMillisecondCounterHiRes(); // fell far behind: start over
  }
}

void Engine::renderCallback(float* out, int channels, int frames) {
  if (outBuf.getNumChannels() != channels)
    outBuf.setSize(channels, kMaxFrames); // once, when the device opens
  const int numIn = windowsInputs.load();
  for (int done = 0; done < frames;) {
    const int n = juce::jmin(frames - done, kMaxFrames);
    // Keep the input latency low: drop what piled up beyond 100 ms.
    if (capture.available() > wasapi::kRate / 10)
      capture.skip(capture.available() - wasapi::kRate / 50);
    const int got = numIn > 0 ? capture.read(inBuf.getArrayOfWritePointers(), n) : 0;
    for (int ch = 0; ch < numIn; ++ch)
      inBuf.clear(ch, got, n - got);
    process(inBuf.getArrayOfReadPointers(), numIn, outBuf.getArrayOfWritePointers(), channels, n);
    for (int i = 0; i < n; ++i)
      for (int ch = 0; ch < channels; ++ch)
        out[(done + i) * channels + ch] = outBuf.getSample(ch, i);
    done += n;
  }
}

void Engine::audioDeviceAboutToStart(juce::AudioIODevice* d) { prepare(d->getCurrentSampleRate()); }

void Engine::audioDeviceIOCallbackWithContext(const float* const* in, int numIn, float* const* out, int numOut,
                                              int n, const juce::AudioIODeviceCallbackContext&) {
  process(in, numIn, out, numOut, n);
}

void Engine::process(const float* const* in, int numIn, float* const* out, int numOut, int n) {
  for (int ch = 0; ch < numOut; ++ch)
    juce::FloatVectorOperations::clear(out[ch], n);

  const juce::ScopedTryLock l(languagesLock);
  if (!l.isLocked())
    return; // the list is being changed: skip one block

  const float gain = returnGain.load(), buffer = bufferMs.load();
  for (auto& lang : list) {
    const int s = lang->sendRoute.load();
    const int sc = Route::first(s);
    if (s != Route::kNone && sc < numIn) {
      if (Route::isPair(s) && sc + 1 < numIn) {
        const float* a = in[sc];
        const float* b = in[sc + 1];
        lang->lane.writeSend(n, [a, b](int i) { return 0.5f * (a[i] + b[i]); });
      } else {
        const float* a = in[sc];
        lang->lane.writeSend(n, [a](int i) { return a[i]; });
      }
    } else {
      lang->lane.sendLevel = 0.0f;
    }

    const int r = lang->returnRoute.load();
    const int rc = Route::first(r);
    if (r != Route::kNone && lang->lane.wantsReceive()) {
      float* a = rc < numOut ? out[rc] : nullptr;
      float* b = Route::isPair(r) && rc + 1 < numOut ? out[rc + 1] : nullptr;
      lang->lane.readReturn(n, gain, buffer, [a, b](int i, float left, float right) {
        if (b != nullptr) {
          a[i] += left;
          b[i] += right;
        } else if (a != nullptr) {
          a[i] += 0.5f * (left + right); // one channel: mono
        }
      });
    } else {
      lang->lane.dropReturn();
    }
  }
}
