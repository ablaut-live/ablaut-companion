#include "Video.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dshow.h>

#pragma comment(lib, "strmiids.lib")

// The Sample Grabber still ships with Windows (qedit.dll), but its header left
// the SDK long ago: these are its published declarations.
static const CLSID kSampleGrabber = {0xC1F400A0, 0x3F08, 0x11d3, {0x9F, 0x0B, 0x00, 0x60, 0x08, 0x03, 0x9E, 0x37}};
static const CLSID kNullRenderer = {0xC1F400A4, 0x3F08, 0x11d3, {0x9F, 0x0B, 0x00, 0x60, 0x08, 0x03, 0x9E, 0x37}};

MIDL_INTERFACE("0579154A-2B53-4994-B0D0-E773148EFF85")
ISampleGrabberCB : public IUnknown {
  virtual HRESULT STDMETHODCALLTYPE SampleCB(double time, IMediaSample* sample) = 0;
  virtual HRESULT STDMETHODCALLTYPE BufferCB(double time, BYTE* buffer, long length) = 0;
};

MIDL_INTERFACE("6B652FFF-11FE-4fce-92AD-0266B5D7C78F")
ISampleGrabber : public IUnknown {
  virtual HRESULT STDMETHODCALLTYPE SetOneShot(BOOL oneShot) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetMediaType(const AM_MEDIA_TYPE* type) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetConnectedMediaType(AM_MEDIA_TYPE* type) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetBufferSamples(BOOL buffer) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetCurrentBuffer(long* size, long* buffer) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetCurrentSample(IMediaSample** sample) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetCallback(ISampleGrabberCB* callback, long whichMethod) = 0;
};

namespace video {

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
  operator T*() const { return p; }
};

struct ComInit {
  HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ~ComInit() {
    if (SUCCEEDED(hr))
      CoUninitialize();
  }
};

void freeMediaType(AM_MEDIA_TYPE& mt) {
  if (mt.cbFormat != 0)
    CoTaskMemFree(mt.pbFormat);
  if (mt.pUnk != nullptr)
    mt.pUnk->Release();
  mt = {};
}

// Calls f(moniker, name, id) for every video capture device.
template <typename F> void forEachDevice(F f) {
  Com<ICreateDevEnum> devEnum;
  Com<IEnumMoniker> en;
  if (FAILED(CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER, IID_ICreateDevEnum,
                              (void**)&devEnum)) ||
      devEnum->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &en, 0) != S_OK)
    return;
  for (;;) {
    Com<IMoniker> m;
    if (en->Next(1, &m, nullptr) != S_OK)
      break;
    juce::String name, id;
    Com<IPropertyBag> bag;
    if (SUCCEEDED(m->BindToStorage(nullptr, nullptr, IID_IPropertyBag, (void**)&bag))) {
      VARIANT v;
      VariantInit(&v);
      if (SUCCEEDED(bag->Read(L"FriendlyName", &v, nullptr)) && v.vt == VT_BSTR)
        name = juce::String(v.bstrVal);
      VariantClear(&v);
    }
    LPOLESTR display = nullptr;
    if (SUCCEEDED(m->GetDisplayName(nullptr, nullptr, &display))) {
      id = juce::String(display);
      CoTaskMemFree(display);
    }
    if (name.isNotEmpty() && id.isNotEmpty() && f(m.p, name, id))
      return;
  }
}

// Forwards the grabber's buffers to the capture.
class GrabberCallback : public ISampleGrabberCB {
public:
  explicit GrabberCallback(Capture& c) : capture(c) {}
  ULONG STDMETHODCALLTYPE AddRef() override { return 2; } // lives on the capture thread's stack
  ULONG STDMETHODCALLTYPE Release() override { return 1; }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (iid == __uuidof(ISampleGrabberCB) || iid == IID_IUnknown) {
      *out = static_cast<ISampleGrabberCB*>(this);
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  HRESULT STDMETHODCALLTYPE SampleCB(double, IMediaSample*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE BufferCB(double time, BYTE* buffer, long length) override {
    capture.onSample(time, buffer, (int)length);
    return S_OK;
  }

private:
  Capture& capture;
};

} // namespace

juce::Array<Device> listDevices() {
  ComInit com;
  juce::Array<Device> list;
  forEachDevice([&list](IMoniker*, const juce::String& name, const juce::String& id) {
    list.add({name, id});
    return false;
  });
  return list;
}

Capture::Capture() : juce::Thread("Ablaut video") {}
Capture::~Capture() { stop(); }

void Capture::start(const Device& d, Callback cb) {
  stop();
  device = d;
  callback = std::move(cb);
  setStatus("Starting");
  startThread(juce::Thread::Priority::high);
}

void Capture::stop() {
  signalThreadShouldExit();
  stopThread(4000);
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
    wait(3000); // the device is busy or gone: try again
  }
}

bool Capture::runOnce() {
  Com<IBaseFilter> source;
  forEachDevice([this, &source](IMoniker* m, const juce::String&, const juce::String& id) {
    if (id != device.id)
      return false;
    m->BindToObject(nullptr, nullptr, IID_IBaseFilter, (void**)&source);
    return true;
  });
  if (source.p == nullptr) {
    setStatus(device.name + " not found");
    return false;
  }

  Com<IGraphBuilder> graph;
  Com<ICaptureGraphBuilder2> builder;
  Com<IBaseFilter> grabberFilter, nullRenderer;
  Com<ISampleGrabber> grabber;
  Com<IMediaControl> control;
  Com<IMediaEvent> events;
  bool ok = SUCCEEDED(CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER, IID_IGraphBuilder,
                                       (void**)&graph)) &&
            SUCCEEDED(CoCreateInstance(CLSID_CaptureGraphBuilder2, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_ICaptureGraphBuilder2, (void**)&builder)) &&
            SUCCEEDED(builder->SetFiltergraph(graph)) &&
            SUCCEEDED(CoCreateInstance(kSampleGrabber, nullptr, CLSCTX_INPROC_SERVER, IID_IBaseFilter,
                                       (void**)&grabberFilter)) &&
            SUCCEEDED(grabberFilter->QueryInterface(__uuidof(ISampleGrabber), (void**)&grabber)) &&
            SUCCEEDED(CoCreateInstance(kNullRenderer, nullptr, CLSCTX_INPROC_SERVER, IID_IBaseFilter,
                                       (void**)&nullRenderer)) &&
            SUCCEEDED(graph->AddFilter(source, L"Source")) &&
            SUCCEEDED(graph->AddFilter(grabberFilter, L"Grabber")) &&
            SUCCEEDED(graph->AddFilter(nullRenderer, L"Null"));
  if (!ok) {
    setStatus("Cannot set up video capture");
    return false;
  }

  // 32-bit BGRX: DirectShow inserts a colour converter when the device sends
  // something else.
  AM_MEDIA_TYPE want = {};
  want.majortype = MEDIATYPE_Video;
  want.subtype = MEDIASUBTYPE_RGB32;
  want.formattype = FORMAT_VideoInfo;
  grabber->SetMediaType(&want);
  grabber->SetBufferSamples(FALSE);
  grabber->SetOneShot(FALSE);
  GrabberCallback cb(*this);
  grabber->SetCallback(&cb, 1);

  HRESULT hr = builder->RenderStream(&PIN_CATEGORY_CAPTURE, &MEDIATYPE_Video, source, grabberFilter, nullRenderer);
  if (FAILED(hr))
    hr = builder->RenderStream(&PIN_CATEGORY_PREVIEW, &MEDIATYPE_Video, source, grabberFilter, nullRenderer);
  if (FAILED(hr))
    hr = builder->RenderStream(nullptr, &MEDIATYPE_Video, source, grabberFilter, nullRenderer);
  AM_MEDIA_TYPE mt = {};
  if (FAILED(hr) || FAILED(grabber->GetConnectedMediaType(&mt)) || mt.formattype != FORMAT_VideoInfo ||
      mt.pbFormat == nullptr) {
    freeMediaType(mt);
    grabber->SetCallback(nullptr, 1);
    setStatus("Cannot read " + device.name + " (in use, or no signal?)");
    return false;
  }
  const auto* vih = reinterpret_cast<const VIDEOINFOHEADER*>(mt.pbFormat);
  width = vih->bmiHeader.biWidth;
  height = std::abs(vih->bmiHeader.biHeight);
  bottomUp = vih->bmiHeader.biHeight > 0;
  stride = width * 4;
  const double fps = vih->AvgTimePerFrame > 0 ? 1e7 / (double)vih->AvgTimePerFrame : 0.0;
  freeMediaType(mt);

  if (FAILED(graph->QueryInterface(IID_IMediaControl, (void**)&control)) ||
      FAILED(graph->QueryInterface(IID_IMediaEvent, (void**)&events)) || FAILED(control->Run())) {
    grabber->SetCallback(nullptr, 1);
    setStatus("Cannot start " + device.name);
    return false;
  }
  lastTime = -1.0;
  frames = 0;
  setStatus("Starting");
  const juce::String format = juce::String(width) + "x" + juce::String(height) +
                              (fps > 0.0 ? ", " + juce::String(juce::jmin(fps, kMaxFps), 0) + " fps" : juce::String());

  bool failed = false;
  auto lastCheck = juce::Time::getMillisecondCounter();
  int lastFrames = 0;
  while (!threadShouldExit() && !failed) {
    long code = 0;
    LONG_PTR p1 = 0, p2 = 0;
    if (events->GetEvent(&code, &p1, &p2, 200) == S_OK) {
      events->FreeEventParams(code, p1, p2);
      if (code == EC_DEVICE_LOST || code == EC_ERRORABORT || code == EC_COMPLETE)
        failed = true;
    }
    const auto now = juce::Time::getMillisecondCounter();
    if (now - lastCheck >= 1000) {
      const int n = frames.load();
      setStatus(n == lastFrames ? "No frames from " + device.name : "Running, " + format);
      lastFrames = n;
      lastCheck = now;
    }
  }
  control->Stop();
  grabber->SetCallback(nullptr, 1);
  if (failed)
    setStatus("Lost " + device.name + ", retrying");
  return !failed;
}

void Capture::onSample(double time, const uint8_t* bgrx, int length) {
  if (length < stride * height || width < 2 || height < 2)
    return;
  // At most kMaxFps: a 50 or 60 fps source sends every other frame.
  if (lastTime >= 0.0 && time - lastTime < 1.0 / kMaxFps - 0.004)
    return;
  lastTime = time;
  frames.fetch_add(1);

  int f = 1;
  while (width / f > kMaxWidth || height / f > kMaxHeight)
    f *= 2;
  const int w = (width / f) & ~1, h = (height / f) & ~1;
  i420.resize((size_t)w * h * 3 / 2);
  uint8_t* yPlane = i420.data();
  uint8_t* uPlane = yPlane + (size_t)w * h;
  uint8_t* vPlane = uPlane + (size_t)(w / 2) * (h / 2);

  // Average f x f source pixels for each output pixel (BT.601, studio range).
  auto pixel = [&](int x, int y, int& r, int& g, int& b) {
    r = g = b = 0;
    for (int dy = 0; dy < f; ++dy) {
      const int sy = y * f + dy;
      const uint8_t* row = bgrx + (size_t)(bottomUp ? height - 1 - sy : sy) * stride;
      for (int dx = 0; dx < f; ++dx) {
        const uint8_t* px = row + (size_t)(x * f + dx) * 4;
        b += px[0];
        g += px[1];
        r += px[2];
      }
    }
    const int n = f * f;
    r /= n;
    g /= n;
    b /= n;
  };
  for (int y = 0; y < h; y += 2)
    for (int x = 0; x < w; x += 2) {
      int sr = 0, sg = 0, sb = 0;
      for (int k = 0; k < 4; ++k) {
        const int px = x + (k & 1), py = y + (k >> 1);
        int r, g, b;
        pixel(px, py, r, g, b);
        yPlane[(size_t)py * w + px] = (uint8_t)(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
        sr += r;
        sg += g;
        sb += b;
      }
      sr /= 4;
      sg /= 4;
      sb /= 4;
      const size_t c = (size_t)(y / 2) * (w / 2) + x / 2;
      uPlane[c] = (uint8_t)(((-38 * sr - 74 * sg + 112 * sb + 128) >> 8) + 128);
      vPlane[c] = (uint8_t)(((112 * sr - 94 * sg - 18 * sb + 128) >> 8) + 128);
    }
  callback(i420.data(), w, h, 0); // 0: LiveKit stamps it on arrival
}

} // namespace video
