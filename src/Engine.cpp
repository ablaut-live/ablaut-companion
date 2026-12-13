#include "Engine.h"

#include <set>

Engine::Engine() {
  asio.initialise(0, 0, nullptr, false);
  scanDevices();
}

Engine::~Engine() {
  disconnect();
  closeAll();
}

// --- Devices ---------------------------------------------------------------------

void Engine::scanDevices() {
  sendList.clear();
  returnList.clear();
  videoList.clear();
  for (const auto& d : video::listDevices())
    videoList.add({"video:" + d.id, d.name, DeviceInfo::camera});
  for (const auto& d : wasapi::listInputs())
    sendList.add({"in:" + d.key(), d.name, d.loopback ? DeviceInfo::loopback : DeviceInfo::windowsIn});
  for (const auto& d : wasapi::listOutputs())
    returnList.add({"out:" + d.id, d.name, DeviceInfo::windowsOut});
  for (auto* type : asio.getAvailableDeviceTypes())
    if (type->getTypeName() == "ASIO") {
      type->scanForDevices();
      for (const auto& name : type->getDeviceNames()) {
        sendList.add({"asio:" + name, name, DeviceInfo::asio});
        returnList.add({"asio:" + name, name, DeviceInfo::asio});
      }
    }
}

const Engine::DeviceInfo* Engine::find(const juce::String& key) const {
  for (auto* l : {&sendList, &returnList, &videoList})
    for (const auto& d : *l)
      if (d.key == key)
        return &d;
  return nullptr;
}

namespace {
wasapi::Device windowsDevice(const juce::String& key, const juce::String& name) {
  wasapi::Device d;
  d.name = name;
  if (key.startsWith("in:loopback:")) {
    d.id = key.substring(12);
    d.loopback = true;
  } else {
    d.id = key.fromFirstOccurrenceOf(":", false, false);
  }
  return d;
}

juce::StringArray numbered(int n) {
  if (n == 2)
    return {"Left", "Right"};
  juce::StringArray names;
  for (int i = 0; i < n; ++i)
    names.add(juce::String(i + 1));
  return names;
}
} // namespace

bool Engine::openDevice(const juce::String& key, Open& o) {
  const auto* info = find(key);
  if (info == nullptr) {
    errors[key] = "Device not found: plugged in? Press Refresh devices";
    return false;
  }
  o.id = nextDeviceId++;
  const int id = o.id;
  if (info->kind == DeviceInfo::asio) {
    if (asioKey.isNotEmpty()) {
      errors[key] = "Only one ASIO driver at a time (" + asioKey.substring(5) + " is in use)";
      return false;
    }
    asio.setCurrentAudioDeviceType("ASIO", true);
    auto setup = asio.getAudioDeviceSetup();
    setup.inputDeviceName = setup.outputDeviceName = info->name;
    setup.useDefaultInputChannels = setup.useDefaultOutputChannels = false;
    setup.inputChannels.setRange(0, 512, true); // every channel the driver has
    setup.outputChannels.setRange(0, 512, true);
    setup.sampleRate = kRate;
    auto error = asio.setAudioDeviceSetup(setup, true);
    auto* dev = asio.getCurrentAudioDevice();
    if (error.isEmpty() && (dev == nullptr || dev->getCurrentSampleRate() != kRate))
      error = info->name + " must run at 48 kHz: set it in the driver's control panel";
    if (error.isNotEmpty()) {
      asio.closeAudioDevice();
      errors[key] = error;
      return false;
    }
    asioKey = key;
    asioId = id;
    asio.addAudioCallback(this);
  } else if (info->kind == DeviceInfo::camera) {
    o.video = std::make_unique<video::Capture>();
    o.video->start({info->name, key.substring(6)}, [this, id](const uint8_t* f, int w, int h, int64_t ts) {
      videoFrame(id, f, w, h, ts);
    });
  } else if (info->kind == DeviceInfo::windowsOut) {
    const auto d = windowsDevice(key, info->name);
    o.windowsChannels = wasapi::channelCount(d);
    o.render = std::make_unique<wasapi::Render>();
    o.render->start(d, [this, id](float* out, int channels, int n) { rendered(id, out, channels, n); });
  } else {
    const auto d = windowsDevice(key, info->name);
    o.windowsChannels = wasapi::channelCount(d);
    o.capture = std::make_unique<wasapi::Capture>();
    o.capture->start(d, [this, id](const float* const* in, int numIn, int n) { captured(id, in, numIn, n); });
  }
  errors.erase(key);
  return true;
}

void Engine::closeDevice(const juce::String& key, Open& o) {
  if (key == asioKey) {
    asio.removeAudioCallback(this);
    asio.closeAudioDevice();
    asioKey.clear();
    asioId = -1;
  }
  if (o.capture != nullptr)
    o.capture->stop();
  if (o.render != nullptr)
    o.render->stop();
  if (o.video != nullptr)
    o.video->stop();
}

void Engine::reconcile() {
  std::set<juce::String> used;
  for (auto& l : languages()) {
    if (l->sendKey.isNotEmpty())
      used.insert(l->sendKey);
    if (l->returnKey.isNotEmpty())
      used.insert(l->returnKey);
    if (l->videoKey.isNotEmpty())
      used.insert(l->videoKey);
  }
  // Stop the languages reading devices that are about to change.
  for (auto it = open.begin(); it != open.end();)
    if (used.count(it->first) == 0) {
      closeDevice(it->first, it->second);
      it = open.erase(it);
    } else {
      ++it;
    }
  errors.clear();
  for (const auto& key : used)
    if (open.count(key) == 0) {
      Open o;
      if (openDevice(key, o))
        open.emplace(key, std::move(o));
    }
  // Point every language at its devices' ids.
  for (auto& l : languages()) {
    auto idOf = [this](const juce::String& key) {
      const auto it = open.find(key);
      return it == open.end() ? -1 : it->second.id;
    };
    l->sendDevice = idOf(l->sendKey);
    l->returnDevice = idOf(l->returnKey);
    l->videoDevice = idOf(l->videoKey);
    if (l->sendDevice.load() < 0)
      l->lane.sendLevel = 0.0f;
  }
}

void Engine::setSend(Language& l, const juce::String& key, int route) {
  if (key != l.sendKey) {
    // The old device's thread may be in the middle of a block for this
    // language: let it finish before another device writes to it.
    l.sendDevice = -1;
    juce::Thread::sleep(30);
  }
  l.sendKey = key;
  l.sendRoute = key.isEmpty() ? Route::kNone : route;
  reconcile();
  l.updateRoles();
}

void Engine::setReturn(Language& l, const juce::String& key, int route) {
  if (key != l.returnKey) {
    l.returnDevice = -1;
    juce::Thread::sleep(30);
  }
  l.returnKey = key;
  l.returnRoute = key.isEmpty() ? Route::kNone : route;
  reconcile();
  l.updateRoles();
}

void Engine::setVideo(Language& l, const juce::String& key) {
  if (key == l.videoKey)
    return;
  l.videoDevice = -1;
  juce::Thread::sleep(50); // let a frame on its way finish
  l.videoKey = key;
  reconcile();
  if (key.isEmpty())
    l.lane.stopVideo();
  l.updateRoles();
}

void Engine::closeAll() {
  for (auto& l : languages())
    l->sendDevice = l->returnDevice = l->videoDevice = -1;
  for (auto& [key, o] : open)
    closeDevice(key, o);
  open.clear();
}

juce::StringArray Engine::channelNames(const juce::String& key, bool input) {
  const auto it = open.find(key);
  if (it == open.end())
    return {};
  if (key == asioKey) {
    auto* d = asio.getCurrentAudioDevice();
    if (d == nullptr)
      return {};
    return input ? d->getInputChannelNames() : d->getOutputChannelNames();
  }
  return numbered(it->second.windowsChannels);
}

juce::String Engine::deviceStatus(const juce::String& key) {
  if (key.isEmpty())
    return "Off";
  if (const auto e = errors.find(key); e != errors.end())
    return e->second;
  const auto it = open.find(key);
  if (it == open.end())
    return "Off";
  if (key == asioKey)
    return asio.getCurrentAudioDevice() != nullptr ? "Running" : "Stopped";
  if (it->second.capture != nullptr)
    return it->second.capture->status();
  if (it->second.video != nullptr)
    return it->second.video->status();
  return it->second.render->status();
}

juce::String Engine::asioDetails() {
  if (auto* d = asio.getCurrentAudioDevice(); d != nullptr && asioKey.isNotEmpty())
    return asioKey.substring(5) + ": " + juce::String(d->getCurrentSampleRate() / 1000.0, 1) + " kHz, " +
           juce::String(d->getCurrentBufferSizeSamples()) + " samples";
  return {};
}

// --- Languages -------------------------------------------------------------------

std::shared_ptr<Language> Engine::addLanguage() {
  auto lang = std::make_shared<Language>(nextLaneIndex++);
  lang->lane.prepare(kRate);
  auto next = std::make_shared<List>(*list.load());
  next->push_back(lang);
  list = next;
  if (connected)
    lang->lane.connect();
  return lang;
}

void Engine::removeLanguage(const std::shared_ptr<Language>& lang) {
  auto next = std::make_shared<List>(*list.load());
  next->erase(std::remove(next->begin(), next->end(), lang), next->end());
  list = next;
  lang->sendKey.clear();
  lang->returnKey.clear();
  lang->videoKey.clear();
  reconcile();
  lang->lane.disconnect();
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

// --- Audio (device threads) ------------------------------------------------------

void Engine::sendFrom(const List& l, int id, const float* const* in, int numIn, int n) {
  for (auto& lang : l) {
    if (lang->sendDevice.load() != id)
      continue;
    const int s = lang->sendRoute.load();
    const int c = Route::first(s);
    if (s == Route::kNone || c >= numIn) {
      lang->lane.sendLevel = 0.0f;
      continue;
    }
    const float* a = in[c];
    const float* b = Route::isPair(s) && c + 1 < numIn ? in[c + 1] : nullptr;
    const int delay = juce::jlimit(0, (int)lang->delayLine.size() - 1, lang->syncMs.load() * 48);
    auto& line = lang->delayLine;
    const int size = (int)line.size();
    auto& out = lang->sendScratch;
    for (int done = 0; done < n;) {
      const int m = juce::jmin(n - done, (int)out.size());
      for (int i = 0; i < m; ++i) {
        const float x = b != nullptr ? 0.5f * (a[done + i] + b[done + i]) : a[done + i];
        // Always through the line, so changing the delay never jumps in time
        // by more than the change itself.
        line[(size_t)lang->delayWrite] = x;
        out[(size_t)i] = line[(size_t)((lang->delayWrite - delay + size) % size)];
        lang->delayWrite = (lang->delayWrite + 1) % size;
      }
      const float* o = out.data();
      lang->lane.writeSend(m, [o](int i) { return o[i]; });
      done += m;
    }
  }
}

template <typename AddFn> void Engine::playTo(const List& l, int id, AddFn add, int numOut, int n) {
  const float gain = returnGain.load(), buffer = bufferMs.load();
  for (auto& lang : l) {
    if (lang->returnDevice.load() != id)
      continue;
    const int r = lang->returnRoute.load();
    const int c = Route::first(r);
    if (r == Route::kNone || c >= numOut || !lang->lane.wantsReceive()) {
      lang->lane.dropReturn();
      continue;
    }
    const bool stereo = Route::isPair(r) && c + 1 < numOut;
    lang->lane.readReturn(n, gain, buffer, [add, c, stereo](int i, float left, float right) {
      if (stereo) {
        add(c, i, left);
        add(c + 1, i, right);
      } else {
        add(c, i, 0.5f * (left + right)); // one channel: mono
      }
    });
  }
}

void Engine::captured(int id, const float* const* in, int numIn, int n) {
  const auto l = list.load();
  sendFrom(*l, id, in, numIn, n);
}

void Engine::rendered(int id, float* out, int channels, int frames) {
  std::fill(out, out + (size_t)channels * (size_t)frames, 0.0f);
  const auto l = list.load();
  playTo(*l, id, [out, channels](int ch, int i, float v) { out[i * channels + ch] += v; }, channels, frames);
}

void Engine::videoFrame(int id, const uint8_t* i420, int width, int height, int64_t timestampUs) {
  const auto l = list.load();
  const double now = juce::Time::getMillisecondCounterHiRes();
  for (auto& lang : *l) {
    if (lang->videoDevice.load() != id)
      continue;
    auto& queue = lang->pendingVideo;
    const int delay = juce::jlimit(0, Language::kMaxVideoDelayMs, -lang->syncMs.load());
    if (delay == 0 && queue.empty()) {
      lang->lane.sendVideo(i420, width, height, timestampUs);
      continue;
    }
    const size_t size = (size_t)width * height * 3 / 2;
    queue.push_back({now + delay, std::vector<uint8_t>(i420, i420 + size), width, height});
    while (!queue.empty() && (queue.front().readyMs <= now || queue.size() > 60)) {
      const auto& f = queue.front();
      lang->lane.sendVideo(f.i420.data(), f.width, f.height, 0);
      queue.pop_front();
    }
  }
}

void Engine::audioDeviceIOCallbackWithContext(const float* const* in, int numIn, float* const* out, int numOut,
                                              int n, const juce::AudioIODeviceCallbackContext&) {
  for (int ch = 0; ch < numOut; ++ch)
    juce::FloatVectorOperations::clear(out[ch], n);
  const int id = asioId.load();
  const auto l = list.load();
  sendFrom(*l, id, in, numIn, n);
  playTo(*l, id, [out](int ch, int i, float v) { out[ch][i] += v; }, numOut, n);
}
