#include "Wasapi.h"

#define NOMINMAX
#include <windows.h>

#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>

#include <vector>

namespace wasapi {
namespace {

template <typename T> struct Com {
  T* p = nullptr;
  ~Com() { reset(); }
  void reset() {
    if (p != nullptr)
      p->Release();
    p = nullptr;
  }
  T** operator&() {
    reset();
    return &p;
  }
  T* operator->() const { return p; }
  explicit operator bool() const { return p != nullptr; }
};

// Balanced COM init: a thread already in another apartment (the message
// thread, for ASIO) keeps it and is left alone.
struct ComInit {
  HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ~ComInit() {
    if (SUCCEEDED(hr))
      CoUninitialize();
  }
};

juce::Array<Device> list(EDataFlow flow, bool loopback) {
  juce::Array<Device> out;
  ComInit com;
  Com<IMMDeviceEnumerator> en;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                              (void**)&en)))
    return out;
  Com<IMMDeviceCollection> col;
  if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col)))
    return out;
  UINT count = 0;
  col->GetCount(&count);
  for (UINT i = 0; i < count; ++i) {
    Com<IMMDevice> dev;
    if (FAILED(col->Item(i, &dev)))
      continue;
    Device d;
    d.loopback = loopback;
    LPWSTR id = nullptr;
    if (SUCCEEDED(dev->GetId(&id))) {
      d.id = juce::String(id);
      CoTaskMemFree(id);
    }
    Com<IPropertyStore> props;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props))) {
      PROPVARIANT v;
      PropVariantInit(&v);
      if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR)
        d.name = juce::String(v.pwszVal);
      PropVariantClear(&v);
    }
    if (d.id.isNotEmpty())
      out.add(d);
  }
  return out;
}

WAVEFORMATEXTENSIBLE floatFormat(int channels, DWORD mask) {
  WAVEFORMATEXTENSIBLE f{};
  f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
  f.Format.nChannels = (WORD)channels;
  f.Format.nSamplesPerSec = kRate;
  f.Format.wBitsPerSample = 32;
  f.Format.nBlockAlign = (WORD)(4 * channels);
  f.Format.nAvgBytesPerSec = kRate * 4 * (DWORD)channels;
  f.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
  f.Samples.wValidBitsPerSample = 32;
  f.dwChannelMask = mask;
  f.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
  return f;
}

// The device's mix format: channel count and speaker mask.
bool mixLayout(IAudioClient* client, int& channels, DWORD& mask) {
  WAVEFORMATEX* mix = nullptr;
  if (FAILED(client->GetMixFormat(&mix)) || mix == nullptr)
    return false;
  channels = mix->nChannels;
  mask = 0;
  if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22)
    mask = ((WAVEFORMATEXTENSIBLE*)mix)->dwChannelMask;
  CoTaskMemFree(mix);
  return channels > 0;
}

// Opens the endpoint and initialises a shared-mode client in float 48 kHz
// with the device's channel count, returned in channels.
bool openClient(const Device& d, bool loopback, Com<IMMDevice>& dev, Com<IAudioClient>& client, HANDLE event,
                int& channels, juce::String& error) {
  Com<IMMDeviceEnumerator> en;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                              (void**)&en))) {
    error = "Windows audio is not available";
    return false;
  }
  if (FAILED(en->GetDevice(d.id.toWideCharPointer(), &dev))) {
    error = "Device not found: " + d.name;
    return false;
  }
  if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&client))) {
    error = "Cannot open " + d.name;
    return false;
  }
  DWORD mask = 0;
  if (!mixLayout(client.p, channels, mask)) {
    error = "Cannot read the format of " + d.name;
    return false;
  }
  auto fmt = floatFormat(channels, mask);
  DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
  if (loopback)
    flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
  const REFERENCE_TIME duration = 200000; // 20 ms
  const HRESULT hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, duration, 0, (WAVEFORMATEX*)&fmt, nullptr);
  if (FAILED(hr)) {
    error = "Cannot start " + d.name + " (0x" + juce::String::toHexString((int)hr) + ")";
    return false;
  }
  if (FAILED(client->SetEventHandle(event))) {
    error = "Cannot start " + d.name;
    return false;
  }
  return true;
}

} // namespace

juce::Array<Device> listInputs() {
  auto out = list(eCapture, false);
  out.addArray(list(eRender, true));
  return out;
}

juce::Array<Device> listOutputs() { return list(eRender, false); }

int channelCount(const Device& d) {
  ComInit com;
  Com<IMMDeviceEnumerator> en;
  Com<IMMDevice> dev;
  Com<IAudioClient> client;
  int channels = 0;
  DWORD mask = 0;
  if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                 (void**)&en)) &&
      SUCCEEDED(en->GetDevice(d.id.toWideCharPointer(), &dev)) &&
      SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&client)))
    mixLayout(client.p, channels, mask);
  return channels;
}

// --- Capture -------------------------------------------------------------------

Capture::Capture() : juce::Thread("Ablaut capture") {}
Capture::~Capture() { stop(); }

void Capture::start(const Device& d) {
  stop();
  device = d;
  numChannels = juce::jmax(1, channelCount(d));
  store.setSize(numChannels, kRate);
  fifo.reset();
  setStatus("Starting");
  startThread(juce::Thread::Priority::highest);
}

void Capture::stop() {
  stopThread(2000);
  setStatus({});
}

void Capture::setStatus(const juce::String& s) {
  const juce::ScopedLock l(statusLock);
  statusText = s;
}

juce::String Capture::status() const {
  const juce::ScopedLock l(statusLock);
  return statusText;
}

void Capture::run() {
  ComInit com;
  while (!threadShouldExit()) {
    if (runOnce())
      return;
    // Lost the device (unplugged, format change): try again shortly.
    wait(2000);
  }
}

bool Capture::runOnce() {
  HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  Com<IMMDevice> dev;
  Com<IAudioClient> client;
  Com<IAudioCaptureClient> cap;
  juce::String error;
  int channels = 0;
  bool ok = openClient(device, device.loopback, dev, client, event, channels, error) && channels == numChannels &&
            SUCCEEDED(client->GetService(__uuidof(IAudioCaptureClient), (void**)&cap)) && SUCCEEDED(client->Start());
  if (channels != 0 && channels != numChannels)
    error = device.name + " changed its channel count: choose it again";
  if (!ok) {
    setStatus(error.isNotEmpty() ? error : "Cannot start " + device.name);
    CloseHandle(event);
    return false;
  }
  setStatus("Running");

  bool failed = false;
  while (!threadShouldExit() && !failed) {
    WaitForSingleObject(event, 100);
    for (;;) {
      UINT32 packet = 0;
      if (FAILED(cap->GetNextPacketSize(&packet))) {
        failed = true;
        break;
      }
      if (packet == 0)
        break;
      BYTE* data = nullptr;
      UINT32 frames = 0;
      DWORD flags = 0;
      if (FAILED(cap->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) {
        failed = true;
        break;
      }
      push((const float*)data, (int)frames, (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0);
      cap->ReleaseBuffer(frames);
    }
  }
  client->Stop();
  CloseHandle(event);
  if (failed)
    setStatus("Lost " + device.name + ", retrying");
  return !failed;
}

void Capture::push(const float* in, int frames, bool silent) {
  const int c = numChannels;
  int s1, n1, s2, n2;
  fifo.prepareToWrite(frames, s1, n1, s2, n2);
  int k = 0;
  for (auto [start, count] : {std::pair{s1, n1}, std::pair{s2, n2}})
    for (int i = 0; i < count; ++i, ++k)
      for (int ch = 0; ch < c; ++ch)
        store.setSample(ch, start + i, silent ? 0.0f : in[c * k + ch]);
  fifo.finishedWrite(n1 + n2);
}

int Capture::read(float* const* dst, int n) {
  int s1, n1, s2, n2;
  fifo.prepareToRead(n, s1, n1, s2, n2);
  int k = 0;
  for (auto [start, count] : {std::pair{s1, n1}, std::pair{s2, n2}}) {
    for (int ch = 0; ch < numChannels; ++ch)
      juce::FloatVectorOperations::copy(dst[ch] + k, store.getReadPointer(ch, start), count);
    k += count;
  }
  fifo.finishedRead(n1 + n2);
  return n1 + n2;
}

void Capture::skip(int n) {
  int s1, n1, s2, n2;
  fifo.prepareToRead(n, s1, n1, s2, n2);
  fifo.finishedRead(n1 + n2);
}

// --- Render --------------------------------------------------------------------

Render::Render() : juce::Thread("Ablaut render") {}
Render::~Render() { stop(); }

void Render::start(const Device& d, Callback cb) {
  stop();
  device = d;
  callback = std::move(cb);
  setStatus("Starting");
  startThread(juce::Thread::Priority::highest);
}

void Render::stop() {
  stopThread(2000);
  setStatus({});
}

void Render::setStatus(const juce::String& s) {
  const juce::ScopedLock l(statusLock);
  statusText = s;
}

juce::String Render::status() const {
  const juce::ScopedLock l(statusLock);
  return statusText;
}

void Render::run() {
  ComInit com;
  while (!threadShouldExit()) {
    if (runOnce())
      return;
    wait(2000);
  }
}

bool Render::runOnce() {
  HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  Com<IMMDevice> dev;
  Com<IAudioClient> client;
  Com<IAudioRenderClient> ren;
  juce::String error;
  UINT32 total = 0;
  int channels = 0;
  bool ok = openClient(device, false, dev, client, event, channels, error) &&
            SUCCEEDED(client->GetService(__uuidof(IAudioRenderClient), (void**)&ren)) &&
            SUCCEEDED(client->GetBufferSize(&total));
  if (ok) {
    // Start on silence.
    BYTE* data = nullptr;
    if (SUCCEEDED(ren->GetBuffer(total, &data)))
      ren->ReleaseBuffer(total, AUDCLNT_BUFFERFLAGS_SILENT);
    ok = SUCCEEDED(client->Start());
  }
  if (!ok) {
    setStatus(error.isNotEmpty() ? error : "Cannot start " + device.name);
    CloseHandle(event);
    return false;
  }
  numChannels = channels;
  setStatus("Running");

  bool failed = false;
  while (!threadShouldExit() && !failed) {
    WaitForSingleObject(event, 100);
    UINT32 padding = 0;
    if (FAILED(client->GetCurrentPadding(&padding))) {
      failed = true;
      break;
    }
    const UINT32 frames = total - padding;
    if (frames == 0)
      continue;
    BYTE* data = nullptr;
    if (FAILED(ren->GetBuffer(frames, &data))) {
      failed = true;
      break;
    }
    callback((float*)data, channels, (int)frames);
    ren->ReleaseBuffer(frames, 0);
  }
  client->Stop();
  CloseHandle(event);
  if (failed)
    setStatus("Lost " + device.name + ", retrying");
  return !failed;
}

} // namespace wasapi
