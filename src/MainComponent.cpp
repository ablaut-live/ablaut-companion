#include "MainComponent.h"

#include <BinaryData.h>

using namespace theme;

namespace {

constexpr int kRowH = 26;
constexpr int kGap = 6;
constexpr int kWidth = 1400;
const juce::String kRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run\\Ablaut Companion";

bool startsWithWindows() { return juce::WindowsRegistry::valueExists(kRunKey); }

void setStartWithWindows(bool on) {
  if (on)
    juce::WindowsRegistry::setValue(
        kRunKey, "\"" + juce::File::getSpecialLocation(juce::File::currentExecutableFile).getFullPathName() +
                     "\" --minimized");
  else
    juce::WindowsRegistry::deleteValue(kRunKey);
}

// Row columns, shared by the column headings and the rows.
struct Columns {
  static constexpr int number = 36, label = 62, device = 240, route = 130, channel = 160, password = 110,
                       meter = 60, status = 170, remove = 76;
};

} // namespace

// --- One language ------------------------------------------------------------------

LanguageRow::LanguageRow(Engine& e, std::shared_ptr<Language> lang, std::function<void()> onRemove)
    : language(std::move(lang)), engine(e) {
  number.setFont(juce::FontOptions(16.0f, juce::Font::bold));
  number.setJustificationType(juce::Justification::centred);
  addAndMakeVisible(number);
  sendSide.label.setText("Send", juce::dontSendNotification);
  returnSide.label.setText("Receive", juce::dontSendNotification);
  setUp(sendSide);
  setUp(returnSide);
  videoLabel.setFont(juce::FontOptions(13.0f));
  videoStatus.setFont(juce::FontOptions(12.0f));
  videoHint.setFont(juce::FontOptions(12.0f));
  videoHint.setColour(juce::Label::textColourId, kHint);
  videoHint.setText("Sent to the Send line's ablaut channel.", juce::dontSendNotification);
  syncLabel.setFont(juce::FontOptions(13.0f));
  syncLabel.setJustificationType(juce::Justification::centredRight);
  sync.setRange(-Language::kMaxVideoDelayMs, Language::kMaxAudioDelayMs, 10);
  sync.setValue(language->syncMs.load(), juce::dontSendNotification);
  sync.setSliderStyle(juce::Slider::LinearHorizontal);
  sync.setTextBoxStyle(juce::Slider::TextBoxRight, false, 70, 20);
  sync.setTextValueSuffix(" ms");
  sync.setDoubleClickReturnValue(true, 0.0);
  sync.setTooltip("Lines the sound up with the picture. Above 0 the sound waits, below 0 the video waits. "
                  "Watch the listener page and move it until lips and voice match. Double-click for 0.");
  sync.onValueChange = [this] { language->syncMs = (int)sync.getValue(); };
  videoBox.onChange = [this] {
    const int i = videoBox.getSelectedId() - 2;
    engine.setVideo(*language, juce::isPositiveAndBelow(i, videoDevices.size()) ? videoDevices.getReference(i).key
                                                                                 : juce::String());
  };
  fillVideo();
  for (auto* c : std::initializer_list<juce::Component*>{&videoLabel, &videoHint, &videoStatus, &videoBox, &syncLabel, &sync})
    addAndMakeVisible(c);
  removeButton.onClick = std::move(onRemove);
  addAndMakeVisible(removeButton);
}

void LanguageRow::fillVideo() {
  videoDevices = engine.videoDevices();
  videoBox.clear(juce::dontSendNotification);
  videoBox.addItem("None", 1);
  for (int i = 0; i < videoDevices.size(); ++i) {
    videoBox.addItem(videoDevices.getReference(i).name, i + 2);
    if (videoDevices.getReference(i).key == language->videoKey)
      videoBox.setSelectedId(i + 2, juce::dontSendNotification);
  }
  if (language->videoKey.isEmpty())
    videoBox.setSelectedId(1, juce::dontSendNotification);
  else if (videoBox.getSelectedId() == 0)
    videoBox.setTextWhenNothingSelected("Device not found");
}

void LanguageRow::setUp(Side& side) {
  const auto s = language->lane.getSettings();
  side.label.setFont(juce::FontOptions(13.0f));
  side.status.setFont(juce::FontOptions(12.0f));
  styleEditor(side.link, side.send ? "https://your-ablaut/speak/<event>/<channel>"
                                   : "https://your-ablaut/listen/<event>/<channel>", false);
  styleEditor(side.password, "password (if any)", true);
  side.link.setText(side.send ? s.sendLink : s.returnLink, false);
  side.password.setText(side.send ? s.speakerPassword : s.listenerPassword, false);
  for (auto* t : {&side.link, &side.password}) {
    t->onReturnKey = [this] { applySettings(); };
    t->onFocusLost = [this] { applySettings(); };
  }
  side.device.onChange = [this, &side] { deviceChosen(side); };
  side.route.onChange = [this, &side] { routeChosen(side); };
  side.channel.setTextWhenNothingSelected("Channel");
  side.channel.setTextWhenNoChoicesAvailable("Load channels first");
  side.channel.onChange = [this, &side] {
    const int i = side.channel.getSelectedId() - 1;
    if (!event.isValid() || !juce::isPositiveAndBelow(i, eventChannels.size()))
      return;
    const auto& ch = eventChannels.getReference(i);
    side.link.setText(side.send ? event.speakLink(ch.slug) : event.listenLink(ch.slug), false);
    applySettings();
  };
  for (juce::Component* c : std::initializer_list<juce::Component*>{&side.label, &side.status, &side.device, &side.route,
                                                                    &side.channel, &side.link, &side.password, &side.meter})
    addAndMakeVisible(c);
  fillDevices(side);
  fillRoutes(side);
}

void LanguageRow::setNumber(int n) { number.setText(juce::String(n), juce::dontSendNotification); }

void LanguageRow::applySettings() {
  AblautLane::Settings s;
  s.sendLink = sendSide.link.getText().trim();
  s.speakerPassword = sendSide.password.getText();
  s.returnLink = returnSide.link.getText().trim();
  s.listenerPassword = returnSide.password.getText();
  const auto old = language->lane.getSettings();
  const bool changed = old.sendLink != s.sendLink || old.speakerPassword != s.speakerPassword ||
                       old.returnLink != s.returnLink || old.listenerPassword != s.listenerPassword;
  language->lane.setSettings(s);
  language->updateRoles();
  if (changed)
    language->lane.reconnect();
}

// Device ids: 1 = none, else index in side.devices + 2.
void LanguageRow::fillDevices(Side& side) {
  side.devices = side.send ? engine.sendDevices() : engine.returnDevices();
  auto& box = side.device;
  box.clear(juce::dontSendNotification);
  box.addItem("None", 1);
  int lastKind = -1;
  for (int i = 0; i < side.devices.size(); ++i) {
    const auto& d = side.devices.getReference(i);
    if (d.kind != lastKind) {
      box.addSectionHeading(d.kind == Engine::DeviceInfo::windowsIn    ? "Recording devices"
                            : d.kind == Engine::DeviceInfo::loopback   ? "What a playback device plays"
                            : d.kind == Engine::DeviceInfo::windowsOut ? "Playback devices"
                                                                       : "ASIO (one driver at a time)");
      lastKind = d.kind;
    }
    box.addItem(d.kind == Engine::DeviceInfo::loopback ? "Playback: " + d.name : d.name, i + 2);
    if (d.key == key(side))
      box.setSelectedId(i + 2, juce::dontSendNotification);
  }
  if (key(side).isEmpty())
    box.setSelectedId(1, juce::dontSendNotification);
  else if (box.getSelectedId() == 0)
    box.setTextWhenNothingSelected("Device not found");
}

// Route ids: 1 = none, else route + 2 (see Route).
void LanguageRow::fillRoutes(Side& side) {
  const auto names = engine.channelNames(key(side), side.send);
  side.shownNames = names;
  auto& box = side.route;
  const int wanted = route(side);
  box.clear(juce::dontSendNotification);
  box.addItem("None", 1);
  const juce::String prefix = side.send ? "In " : "Out ";
  for (int ch = 0; ch < names.size(); ++ch)
    box.addItem(names[ch] == juce::String(ch + 1) ? prefix + names[ch]
                                                   : prefix + juce::String(ch + 1) + "  " + names[ch],
                ch + 2);
  if (names.size() >= 2) {
    box.addSectionHeading(side.send ? "Two channels, mixed" : "Two channels, stereo");
    for (int ch = 0; ch + 1 < names.size(); ch += 2)
      box.addItem(prefix + juce::String(ch + 1) + "+" + juce::String(ch + 2), Route::kPair + ch + 2);
  }
  box.setSelectedId(wanted + 2, juce::dontSendNotification);
  if (box.getSelectedId() == 0 && wanted != Route::kNone && names.size() > 0) // the device has fewer channels
    box.setTextWhenNothingSelected(prefix + juce::String(Route::first(wanted) + 1) + " (not available)");
  else
    box.setTextWhenNothingSelected({});
  box.setEnabled(key(side).isNotEmpty());
}

void LanguageRow::deviceChosen(Side& side) {
  const int i = side.device.getSelectedId() - 2;
  const auto newKey = juce::isPositiveAndBelow(i, side.devices.size()) ? side.devices.getReference(i).key : juce::String();
  // Keep the channel when switching devices; a first device starts on channel 1.
  const int r = route(side) != Route::kNone ? route(side) : 0;
  if (side.send)
    engine.setSend(*language, newKey, r);
  else
    engine.setReturn(*language, newKey, r);
  fillRoutes(side);
}

void LanguageRow::routeChosen(Side& side) {
  const int r = side.route.getSelectedId() - 2;
  if (side.send)
    engine.setSend(*language, language->sendKey, r);
  else
    engine.setReturn(*language, language->returnKey, r);
}

void LanguageRow::refreshDevices() {
  fillVideo();
  fillDevices(sendSide);
  fillDevices(returnSide);
  fillRoutes(sendSide);
  fillRoutes(returnSide);
}

void LanguageRow::fillChannels(Side& side) {
  auto& box = side.channel;
  box.clear(juce::dontSendNotification);
  const auto current = ablaut::parseChannelLink(side.link.getText());
  for (int k = 0; k < eventChannels.size(); ++k) {
    const auto& ch = eventChannels.getReference(k);
    if (side.send ? ch.speakerPage : ch.listenerPage)
      box.addItem(ch.displayName(), k + 1);
    if (current.isValid() && current.eventSlug == event.eventSlug && current.channelSlug == ch.slug)
      box.setSelectedId(k + 1, juce::dontSendNotification);
  }
}

void LanguageRow::setEventChannels(const ablaut::EventLink& e, const juce::Array<ablaut::EventChannel>& list) {
  event = e;
  eventChannels = list;
  fillChannels(sendSide);
  fillChannels(returnSide);
}

void LanguageRow::refreshStatus() {
  auto& lane = language->lane;
  const auto st = lane.getStatus();
  const auto links = lane.getSettings();
  for (auto* side : {&sendSide, &returnSide}) {
    // A device that just opened (or changed) brings its channel names.
    if (engine.channelNames(key(*side), side->send) != side->shownNames)
      fillRoutes(*side);
    const auto deviceStatus = engine.deviceStatus(key(*side));
    const bool on = key(*side).isNotEmpty() && route(*side) != Route::kNone &&
                    (side->send ? links.sendLink : links.returnLink).isNotEmpty();
    juce::String text;
    juce::Colour colour = kText;
    if (key(*side).isNotEmpty() && !deviceStatus.startsWith("Running")) {
      text = deviceStatus;
      colour = statusColour(deviceStatus);
    } else if (!on) {
      text = "Off";
    } else {
      text = side->send ? st.send : st.ret;
      colour = stateColour(side->send ? st.sendState : st.returnState);
    }
    side->status.setText(text, juce::dontSendNotification);
    side->status.setColour(juce::Label::textColourId, colour);
    side->status.setTooltip(side->send ? text
                                       : text + ", buffer " + juce::String(lane.returnBufferedMs.load()) + " ms, " +
                                             juce::String(lane.returnUnderruns.load()) + " dropouts");
    side->meter.setLevel(side->send ? lane.sendLevel.load() : lane.returnLevel.load());
  }
  const auto videoText = language->videoKey.isEmpty() ? juce::String("Off") : engine.deviceStatus(language->videoKey);
  videoStatus.setText(videoText, juce::dontSendNotification);
  videoStatus.setColour(juce::Label::textColourId, statusColour(videoText));
  videoStatus.setTooltip(videoText);
}

void LanguageRow::paint(juce::Graphics& g) {
  g.setColour(kRow);
  g.fillRoundedRectangle(getLocalBounds().toFloat(), 6.0f);
}

void LanguageRow::resized() {
  auto r = getLocalBounds().reduced(0, kGap);
  number.setBounds(r.removeFromLeft(Columns::number));
  removeButton.setBounds(r.removeFromRight(Columns::remove).withSizeKeepingCentre(Columns::remove - 10, kRowH));
  r.removeFromRight(kGap);
  for (auto* side : {&sendSide, &returnSide}) {
    auto l = r.removeFromTop(kRowH);
    side->label.setBounds(l.removeFromLeft(Columns::label));
    side->device.setBounds(l.removeFromLeft(Columns::device).reduced(0, 1));
    l.removeFromLeft(kGap);
    side->route.setBounds(l.removeFromLeft(Columns::route).reduced(0, 1));
    l.removeFromLeft(kGap);
    side->channel.setBounds(l.removeFromLeft(Columns::channel).reduced(0, 1));
    l.removeFromLeft(kGap);
    side->status.setBounds(l.removeFromRight(Columns::status));
    l.removeFromRight(kGap);
    side->meter.setBounds(l.removeFromRight(Columns::meter).reduced(0, 8));
    l.removeFromRight(kGap);
    side->password.setBounds(l.removeFromRight(Columns::password));
    l.removeFromRight(kGap);
    side->link.setBounds(l);
    r.removeFromTop(kGap);
  }
  auto l = r.removeFromTop(kRowH);
  videoLabel.setBounds(l.removeFromLeft(Columns::label));
  videoBox.setBounds(l.removeFromLeft(Columns::device).reduced(0, 1));
  l.removeFromLeft(kGap);
  videoStatus.setBounds(l.removeFromRight(Columns::status));
  l.removeFromRight(kGap + Columns::meter + kGap);
  sync.setBounds(l.removeFromRight(Columns::password + kGap + 200));
  syncLabel.setBounds(l.removeFromRight(50));
  l.removeFromRight(kGap);
  videoHint.setBounds(l);
}

// --- Window ------------------------------------------------------------------------

MainComponent::MainComponent(Engine& e, Updater* u) : engine(e), updater(u) {
  setLookAndFeel(&lookAndFeel);
  logo = juce::ImageCache::getFromMemory(BinaryData::ablautmark_png, BinaryData::ablautmark_pngSize);

  title.setFont(juce::FontOptions(20.0f, juce::Font::bold));
  addAndMakeVisible(title);
  versionLabel.setFont(juce::FontOptions(12.0f));
  addAndMakeVisible(versionLabel);
  updateButton.setColour(juce::TextButton::buttonColourId, kSend);
  updateButton.onClick = [this] { askToUpdate(); };
  addChildComponent(updateButton);
  refreshUpdate();
  connectButton.onClick = [this] {
    if (engine.wantsConnection()) {
      engine.disconnect();
    } else {
      for (auto& row : rows)
        row->applySettings();
      engine.connect();
    }
  };
  addAndMakeVisible(connectButton);
  addAndMakeVisible(autoConnectBox);
  startWithWindows.setToggleState(startsWithWindows(), juce::dontSendNotification);
  startWithWindows.onClick = [this] { setStartWithWindows(startWithWindows.getToggleState()); };
  addAndMakeVisible(startWithWindows);

  for (auto* l : {&eventLabel, &gainLabel, &bufferLabel}) {
    l->setFont(juce::FontOptions(13.0f));
    addAndMakeVisible(l);
  }
  for (auto* l : {&eventStatus, &asioInfo}) {
    l->setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(l);
  }
  asioInfo.setColour(juce::Label::textColourId, kHint);
  asioInfo.setJustificationType(juce::Justification::centredRight);

  styleEditor(eventLink, "https://your-ablaut/listen/<event>", false);
  eventLink.onReturnKey = [this] { loadChannels(); };
  addAndMakeVisible(eventLink);
  loadButton.onClick = [this] { loadChannels(); };
  addAndMakeVisible(loadButton);

  languagesTitle.setFont(juce::FontOptions(12.0f, juce::Font::bold));
  addAndMakeVisible(languagesTitle);
  for (auto* l : {&headDevice, &headRoute, &headChannel, &headLink, &headPassword, &headLevel}) {
    l->setFont(juce::FontOptions(12.0f));
    l->setColour(juce::Label::textColourId, kHint);
    addAndMakeVisible(l);
  }
  refreshButton.onClick = [this] { refreshDevices(); };
  addAndMakeVisible(refreshButton);
  addButton.onClick = [this] { addLanguage(nullptr); };
  addAndMakeVisible(addButton);
  viewport.setViewedComponent(&rowHolder, false);
  viewport.setScrollBarsShown(true, false);
  addAndMakeVisible(viewport);

  gain.setRange(-24.0, 12.0, 0.1);
  gain.setValue(0.0, juce::dontSendNotification);
  gain.setTextValueSuffix(" dB");
  gain.onValueChange = [this] { engine.returnGain = juce::Decibels::decibelsToGain((float)gain.getValue()); };
  buffer.setRange(20.0, 500.0, 1.0);
  buffer.setValue(80.0, juce::dontSendNotification);
  buffer.setTextValueSuffix(" ms");
  buffer.onValueChange = [this] { engine.bufferMs = (float)buffer.getValue(); };
  for (auto* sl : {&gain, &buffer}) {
    sl->setSliderStyle(juce::Slider::LinearHorizontal);
    sl->setTextBoxStyle(juce::Slider::TextBoxRight, false, 80, 20);
    addAndMakeVisible(sl);
  }

  halfRate.setTooltip("Sends every other frame: 25 fps from a 50 fps source. Less CPU and data per language.");
  halfRate.onClick = [this] { video::Capture::halfRate = halfRate.getToggleState(); };
  addAndMakeVisible(halfRate);

  setSize(kWidth, 720);
  startTimerHz(15);
}

MainComponent::~MainComponent() {
  stopTimer();
  rows.clear();
  setLookAndFeel(nullptr);
}

// --- Settings ----------------------------------------------------------------------

void MainComponent::restore(const juce::XmlElement* xml) {
  if (xml != nullptr) {
    eventLink.setText(xml->getStringAttribute("event"), false);
    autoConnectBox.setToggleState(xml->getBoolAttribute("autoConnect"), juce::dontSendNotification);
    gain.setValue(xml->getDoubleAttribute("gainDb", 0.0), juce::sendNotificationSync);
    buffer.setValue(xml->getDoubleAttribute("bufferMs", 80.0), juce::sendNotificationSync);
    halfRate.setToggleState(xml->getBoolAttribute("videoHalfRate"), juce::sendNotificationSync);

    // 0.2.0 had one device pair for every language.
    juce::String oldSend, oldReturn;
    if (xml->getStringAttribute("driver") == "asio") {
      if (xml->getStringAttribute("asioDriver").isNotEmpty())
        oldSend = oldReturn = "asio:" + xml->getStringAttribute("asioDriver");
    } else {
      if (xml->getStringAttribute("input").isNotEmpty())
        oldSend = "in:" + xml->getStringAttribute("input");
      if (xml->getStringAttribute("output").isNotEmpty())
        oldReturn = "out:" + xml->getStringAttribute("output");
    }
    for (auto* l : xml->getChildWithTagNameIterator("Language")) {
      juce::XmlElement copy(*l);
      if (!copy.hasAttribute("sendDevice"))
        copy.setAttribute("sendDevice", oldSend);
      if (!copy.hasAttribute("returnDevice"))
        copy.setAttribute("returnDevice", oldReturn);
      addLanguage(&copy);
    }
  }
  if (rows.empty())
    addLanguage(nullptr);
  if (eventLink.getText().isNotEmpty())
    loadChannels();
  if (autoConnect())
    engine.connect();
}

std::unique_ptr<juce::XmlElement> MainComponent::store() const {
  auto xml = std::make_unique<juce::XmlElement>("AblautCompanion");
  xml->setAttribute("event", eventLink.getText().trim());
  xml->setAttribute("autoConnect", autoConnect());
  xml->setAttribute("gainDb", gain.getValue());
  xml->setAttribute("bufferMs", buffer.getValue());
  xml->setAttribute("videoHalfRate", halfRate.getToggleState());
  for (auto& row : rows) {
    auto& lang = *row->language;
    const auto s = lang.lane.getSettings();
    auto* l = xml->createNewChildElement("Language");
    l->setAttribute("sendDevice", lang.sendKey);
    l->setAttribute("sendRoute", lang.sendRoute.load());
    l->setAttribute("returnDevice", lang.returnKey);
    l->setAttribute("returnRoute", lang.returnRoute.load());
    l->setAttribute("videoDevice", lang.videoKey);
    l->setAttribute("syncMs", lang.syncMs.load());
    l->setAttribute("sendLink", s.sendLink);
    l->setAttribute("speakerPassword", s.speakerPassword);
    l->setAttribute("returnLink", s.returnLink);
    l->setAttribute("listenerPassword", s.listenerPassword);
  }
  return xml;
}

// --- Languages ---------------------------------------------------------------------

void MainComponent::addLanguage(const juce::XmlElement* saved) {
  auto lang = engine.addLanguage();
  juce::String sendKey, returnKey;
  int sendRoute = Route::kNone, returnRoute = Route::kNone;
  if (saved != nullptr) {
    sendKey = saved->getStringAttribute("sendDevice");
    returnKey = saved->getStringAttribute("returnDevice");
    sendRoute = saved->getIntAttribute("sendRoute", Route::kNone);
    returnRoute = saved->getIntAttribute("returnRoute", Route::kNone);
    AblautLane::Settings s;
    s.sendLink = saved->getStringAttribute("sendLink");
    s.speakerPassword = saved->getStringAttribute("speakerPassword");
    s.returnLink = saved->getStringAttribute("returnLink");
    s.listenerPassword = saved->getStringAttribute("listenerPassword");
    lang->lane.setSettings(s);
  } else if (!rows.empty()) {
    // A new language starts on the previous one's devices, one channel on.
    auto& prev = *rows.back()->language;
    sendKey = prev.sendKey;
    returnKey = prev.returnKey;
    const int s = prev.sendRoute.load();
    if (sendKey.isNotEmpty() && s != Route::kNone) {
      const int next = Route::isPair(s) ? s + 2 : s + 1;
      const int count = engine.channelNames(sendKey, true).size();
      sendRoute = Route::first(next) + (Route::isPair(next) ? 1 : 0) < count ? next : Route::kNone;
    }
  }
  if (sendKey.isEmpty() && returnKey.isEmpty())
    lang->updateRoles();
  if (sendKey.isNotEmpty())
    engine.setSend(*lang, sendKey, sendRoute);
  if (returnKey.isNotEmpty())
    engine.setReturn(*lang, returnKey, returnRoute);
  if (saved != nullptr)
    lang->syncMs = juce::jlimit(-Language::kMaxVideoDelayMs, Language::kMaxAudioDelayMs, saved->getIntAttribute("syncMs"));
  if (saved != nullptr && saved->getStringAttribute("videoDevice").isNotEmpty())
    engine.setVideo(*lang, saved->getStringAttribute("videoDevice"));

  auto row = std::make_unique<LanguageRow>(engine, lang, [this, lang] {
    // After the click: the button belongs to the row that goes away.
    juce::MessageManager::callAsync([safe = juce::Component::SafePointer<MainComponent>(this), lang] {
      if (safe != nullptr)
        safe->removeLanguage(lang);
    });
  });
  row->setEventChannels(loadedEvent, channels);
  rowHolder.addAndMakeVisible(*row);
  rows.push_back(std::move(row));
  layoutRows();
}

void MainComponent::removeLanguage(const std::shared_ptr<Language>& lang) {
  for (auto it = rows.begin(); it != rows.end(); ++it)
    if ((*it)->language == lang) {
      rows.erase(it);
      engine.removeLanguage(lang);
      layoutRows();
      return;
    }
}

void MainComponent::layoutRows() {
  int y = 0, n = 1;
  const int w = viewport.getMaximumVisibleWidth();
  for (auto& row : rows) {
    row->setNumber(n++);
    row->setBounds(0, y, w, LanguageRow::kHeight);
    y += LanguageRow::kHeight + kGap;
  }
  rowHolder.setSize(w, juce::jmax(0, y - kGap));
}

void MainComponent::refreshDevices() {
  engine.scanDevices();
  for (auto& row : rows) {
    // Devices that were missing may be back.
    engine.setSend(*row->language, row->language->sendKey, row->language->sendRoute.load());
    row->refreshDevices();
  }
}

// --- Event -------------------------------------------------------------------------

void MainComponent::loadChannels() {
  const auto event = ablaut::parseEventLink(eventLink.getText());
  if (!event.isValid()) {
    eventStatus.setText("Not an event link", juce::dontSendNotification);
    eventStatus.setColour(juce::Label::textColourId, kBad);
    return;
  }
  eventStatus.setText("Loading...", juce::dontSendNotification);
  eventStatus.setColour(juce::Label::textColourId, kWarn);
  loadButton.setEnabled(false);
  juce::Component::SafePointer<MainComponent> safe(this);
  juce::Thread::launch([safe, event] {
    auto list = ablaut::fetchChannels(event);
    juce::MessageManager::callAsync([safe, event, list] {
      if (safe == nullptr)
        return;
      safe->loadButton.setEnabled(true);
      if (!list.ok) {
        safe->eventStatus.setText(list.error, juce::dontSendNotification);
        safe->eventStatus.setColour(juce::Label::textColourId, kBad);
        return;
      }
      safe->loadedEvent = event;
      safe->channels = list.channels;
      safe->eventStatus.setText(juce::String(list.channels.size()) +
                                    (list.channels.size() == 1 ? " channel" : " channels"),
                                juce::dontSendNotification);
      safe->eventStatus.setColour(juce::Label::textColourId, kOk);
      for (auto& row : safe->rows)
        row->setEventChannels(event, list.channels);
    });
  });
}

// --- Status ------------------------------------------------------------------------

void MainComponent::refreshUpdate() {
  juce::String text = "Version " + juce::String(COMPANION_VERSION);
  juce::Colour colour = kHint;
  if (updater != nullptr) {
    using State = Updater::State;
    const auto st = updater->status();
    const bool busy = st.state == State::downloading || st.state == State::installing;
    if (st.state == State::upToDate)
      text << ", up to date";
    if (st.error.isNotEmpty()) {
      text = st.error;
      colour = kWarn;
    }
    updateButton.setButtonText(st.state == State::downloading  ? "Downloading " + juce::String(st.percent) + "%"
                               : st.state == State::installing ? juce::String("Installing...")
                                                               : "Update to " + st.version);
    updateButton.setEnabled(!busy);
    updateButton.setVisible(busy || st.state == State::available);
  }
  versionLabel.setText(text, juce::dontSendNotification);
  versionLabel.setColour(juce::Label::textColourId, colour);
}

void MainComponent::askToUpdate() {
  if (updater == nullptr || updater->status().state != Updater::State::available)
    return;
  if (!Updater::isInstalled()) {
    Updater::openDownloadPage();
    return;
  }
  const auto message = juce::String("The app closes, updates and opens again by itself. Windows asks for permission first.") +
                       (engine.wantsConnection() ? "\n\nYou are connected: sending and receiving stop while it updates, "
                                                   "then connect again. Don't do this during a live event."
                                                 : "");
  juce::AlertWindow::showOkCancelBox(
      juce::MessageBoxIconType::QuestionIcon, "Update to " + updater->status().version + "?", message, "Update now",
      "Later", this,
      juce::ModalCallbackFunction::create([safe = juce::Component::SafePointer<MainComponent>(this)](int result) {
        if (result != 0 && safe != nullptr)
          safe->updater->install(safe->engine.wantsConnection());
      }));
}

void MainComponent::timerCallback() {
  refreshUpdate();
  for (auto& row : rows)
    row->refreshStatus();
  connectButton.setButtonText(engine.wantsConnection() ? "Disconnect" : "Connect");
  asioInfo.setText(engine.asioDetails(), juce::dontSendNotification);
}

// --- Layout ------------------------------------------------------------------------

void MainComponent::paint(juce::Graphics& g) {
  const auto bounds = getLocalBounds().toFloat();
  g.setGradientFill(juce::ColourGradient(kBg, 0.0f, 0.0f, kBgBlue, bounds.getRight(), bounds.getBottom(), false));
  g.fillAll();

  const juce::Rectangle<float> tile(16.0f, 14.0f, 44.0f, 44.0f);
  g.setColour(juce::Colours::black.withAlpha(0.18f));
  g.fillRoundedRectangle(tile.translated(0.0f, 2.0f), 10.0f);
  g.setColour(juce::Colours::white);
  g.fillRoundedRectangle(tile, 10.0f);
  if (logo.isValid())
    g.drawImage(logo, tile.reduced(5.0f), juce::RectanglePlacement::centred);

  g.setColour(kRule);
  g.fillRect(16, languagesTitle.getY() - 8, getWidth() - 32, 1);
}

void MainComponent::resized() {
  auto r = getLocalBounds().reduced(16);

  auto top = r.removeFromTop(44);
  top.removeFromLeft(56);
  connectButton.setBounds(top.removeFromRight(130).reduced(0, 6));
  top.removeFromRight(12);
  startWithWindows.setBounds(top.removeFromRight(170));
  autoConnectBox.setBounds(top.removeFromRight(230));
  title.setBounds(top.removeFromLeft(190));
  updateButton.setBounds(top.removeFromRight(170).reduced(0, 6));
  top.removeFromRight(12);
  versionLabel.setBounds(top);
  r.removeFromTop(12);

  {
    auto l = r.removeFromTop(kRowH);
    eventLabel.setBounds(l.removeFromLeft(Columns::number + Columns::label));
    eventStatus.setBounds(l.removeFromRight(Columns::status + Columns::remove + kGap));
    l.removeFromRight(kGap);
    loadButton.setBounds(l.removeFromRight(150).reduced(0, 1));
    l.removeFromRight(kGap);
    eventLink.setBounds(l.reduced(0, 1));
  }
  r.removeFromTop(20);

  auto bottom = r.removeFromBottom(kRowH);
  halfRate.setBounds(bottom.removeFromRight(230));
  bottom.removeFromRight(40);
  gainLabel.setBounds(bottom.removeFromLeft(110));
  gain.setBounds(bottom.removeFromLeft(bottom.getWidth() / 2 - 20));
  bottom.removeFromLeft(40);
  bufferLabel.setBounds(bottom.removeFromLeft(70));
  buffer.setBounds(bottom);
  r.removeFromBottom(12);

  auto head = r.removeFromTop(kRowH);
  languagesTitle.setBounds(head.removeFromLeft(110));
  addButton.setBounds(head.removeFromRight(130).reduced(0, 1));
  head.removeFromRight(kGap);
  refreshButton.setBounds(head.removeFromRight(150).reduced(0, 1));
  head.removeFromRight(kGap);
  asioInfo.setBounds(head);

  auto cols = r.removeFromTop(20).withTrimmedLeft(Columns::number + Columns::label).withTrimmedRight(Columns::remove + kGap);
  headDevice.setBounds(cols.removeFromLeft(Columns::device));
  cols.removeFromLeft(kGap);
  headRoute.setBounds(cols.removeFromLeft(Columns::route));
  cols.removeFromLeft(kGap);
  headChannel.setBounds(cols.removeFromLeft(Columns::channel));
  cols.removeFromLeft(kGap);
  headLevel.setBounds(cols.removeFromRight(Columns::status + kGap + Columns::meter));
  cols.removeFromRight(kGap);
  headPassword.setBounds(cols.removeFromRight(Columns::password));
  cols.removeFromRight(kGap);
  headLink.setBounds(cols);
  r.removeFromTop(4);
  viewport.setBounds(r);
  layoutRows();
}
