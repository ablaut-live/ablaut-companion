#include "MainComponent.h"

#include <BinaryData.h>

using namespace theme;

namespace {

constexpr int kRowH = 26;
constexpr int kGap = 6;
constexpr int kWidth = 1200;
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

void showStatus(juce::Label& l, const juce::String& s) {
  l.setText(s, juce::dontSendNotification);
  l.setColour(juce::Label::textColourId, statusColour(s));
  l.setTooltip(s);
}

// Row columns, shared by the column headings and the rows.
struct Columns {
  static constexpr int label = 70, route = 150, channel = 170, password = 110, meter = 70, status = 150, remove = 70;
};

} // namespace

// --- One language ------------------------------------------------------------------

LanguageRow::LanguageRow(std::shared_ptr<Language> lang, std::function<void()> onChange,
                         std::function<void()> onRemove)
    : language(std::move(lang)), changed(std::move(onChange)) {
  number.setFont(juce::FontOptions(16.0f, juce::Font::bold));
  number.setJustificationType(juce::Justification::centred);
  addAndMakeVisible(number);
  for (auto* l : {&sendLabel, &returnLabel}) {
    l->setFont(juce::FontOptions(13.0f));
    addAndMakeVisible(l);
  }
  for (auto* l : {&sendStatus, &returnStatus}) {
    l->setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(l);
  }

  const auto s = language->lane.getSettings();
  styleEditor(sendLink, "https://your-ablaut/speak/<event>/<channel>", false);
  styleEditor(sendPassword, "password (if any)", true);
  styleEditor(returnLink, "https://your-ablaut/listen/<event>/<channel>", false);
  styleEditor(returnPassword, "password (if any)", true);
  sendLink.setText(s.sendLink, false);
  sendPassword.setText(s.speakerPassword, false);
  returnLink.setText(s.returnLink, false);
  returnPassword.setText(s.listenerPassword, false);
  for (auto* t : {&sendLink, &sendPassword, &returnLink, &returnPassword}) {
    t->onReturnKey = [this] { applySettings(); };
    t->onFocusLost = [this] { applySettings(); };
    addAndMakeVisible(t);
  }

  sendRoute.onChange = [this] {
    language->sendRoute = sendRoute.getSelectedId() - 2; // ids: 1 = none, route + 2
    applySettings();
  };
  returnRoute.onChange = [this] {
    language->returnRoute = returnRoute.getSelectedId() - 2;
    applySettings();
  };
  for (auto [box, link, speak] : {std::tuple{&sendChannel, &sendLink, true}, std::tuple{&returnChannel, &returnLink, false}}) {
    box->setTextWhenNothingSelected("Channel");
    box->setTextWhenNoChoicesAvailable("Load channels first");
    box->onChange = [this, box = box, link = link, speak = speak] {
      const int i = box->getSelectedId() - 1;
      if (!event.isValid() || !juce::isPositiveAndBelow(i, eventChannels.size()))
        return;
      const auto& ch = eventChannels.getReference(i);
      link->setText(speak ? event.speakLink(ch.slug) : event.listenLink(ch.slug), false);
      applySettings();
    };
  }
  for (auto* c : {&sendRoute, &returnRoute, &sendChannel, &returnChannel})
    addAndMakeVisible(c);
  addAndMakeVisible(sendMeter);
  addAndMakeVisible(returnMeter);
  removeButton.onClick = std::move(onRemove);
  addAndMakeVisible(removeButton);
}

void LanguageRow::setNumber(int n) { number.setText(juce::String(n), juce::dontSendNotification); }

void LanguageRow::applySettings() {
  AblautLane::Settings s;
  s.sendLink = sendLink.getText().trim();
  s.speakerPassword = sendPassword.getText();
  s.returnLink = returnLink.getText().trim();
  s.listenerPassword = returnPassword.getText();
  const auto old = language->lane.getSettings();
  const bool linksChanged = old.sendLink != s.sendLink || old.speakerPassword != s.speakerPassword ||
                            old.returnLink != s.returnLink || old.listenerPassword != s.listenerPassword;
  language->lane.setSettings(s);
  language->updateRoles();
  if (linksChanged)
    language->lane.reconnect();
  if (changed)
    changed();
}

// Route ids: 1 = none, else route + 2 (see Route).
void LanguageRow::fillRoutes(juce::ComboBox& box, const juce::StringArray& names, bool input, int wanted) {
  box.clear(juce::dontSendNotification);
  box.addItem("None", 1);
  const juce::String prefix = input ? "In " : "Out ";
  for (int ch = 0; ch < names.size(); ++ch) {
    const auto label = names[ch] == juce::String(ch + 1) ? prefix + names[ch] : prefix + juce::String(ch + 1) + "  " + names[ch];
    box.addItem(label, ch + 2);
  }
  if (names.size() >= 2) {
    box.addSectionHeading(input ? "Two channels, mixed" : "Two channels, stereo");
    for (int ch = 0; ch + 1 < names.size(); ch += 2)
      box.addItem(prefix + juce::String(ch + 1) + "+" + juce::String(ch + 2), Route::kPair + ch + 2);
  }
  box.setSelectedId(wanted + 2, juce::dontSendNotification);
  if (box.getSelectedId() == 0) // the device has fewer channels now
    box.setTextWhenNothingSelected(Route::isPair(wanted) ? prefix + juce::String(Route::first(wanted) + 1) + "+" +
                                                               juce::String(Route::first(wanted) + 2) + " (not available)"
                                                         : prefix + juce::String(wanted + 1) + " (not available)");
}

void LanguageRow::setDeviceChannels(const juce::StringArray& ins, const juce::StringArray& outs) {
  fillRoutes(sendRoute, ins, true, language->sendRoute.load());
  fillRoutes(returnRoute, outs, false, language->returnRoute.load());
}

void LanguageRow::fillChannels(juce::ComboBox& box, const juce::TextEditor& link, bool speak) {
  box.clear(juce::dontSendNotification);
  const auto current = ablaut::parseChannelLink(link.getText());
  for (int k = 0; k < eventChannels.size(); ++k) {
    const auto& ch = eventChannels.getReference(k);
    if (speak ? ch.speakerPage : ch.listenerPage)
      box.addItem(ch.displayName(), k + 1);
    if (current.isValid() && current.eventSlug == event.eventSlug && current.channelSlug == ch.slug)
      box.setSelectedId(k + 1, juce::dontSendNotification);
  }
}

void LanguageRow::setEventChannels(const ablaut::EventLink& e, const juce::Array<ablaut::EventChannel>& list) {
  event = e;
  eventChannels = list;
  fillChannels(sendChannel, sendLink, true);
  fillChannels(returnChannel, returnLink, false);
}

void LanguageRow::refreshStatus() {
  auto& lane = language->lane;
  const auto st = lane.getStatus();
  const auto links = lane.getSettings();
  const bool sends = language->sendRoute.load() != Route::kNone && links.sendLink.isNotEmpty();
  const bool receives = language->returnRoute.load() != Route::kNone && links.returnLink.isNotEmpty();
  sendStatus.setText(sends ? st.send : "Off", juce::dontSendNotification);
  sendStatus.setColour(juce::Label::textColourId, sends ? stateColour(st.sendState) : kText);
  returnStatus.setText(receives ? st.ret : "Off", juce::dontSendNotification);
  returnStatus.setColour(juce::Label::textColourId, receives ? stateColour(st.returnState) : kText);
  sendStatus.setTooltip(st.send);
  returnStatus.setTooltip(st.ret + ", buffer " + juce::String(lane.returnBufferedMs.load()) + " ms, " +
                          juce::String(lane.returnUnderruns.load()) + " dropouts");
  sendMeter.setLevel(lane.sendLevel.load());
  returnMeter.setLevel(lane.returnLevel.load());
}

void LanguageRow::paint(juce::Graphics& g) {
  g.setColour(kRow);
  g.fillRoundedRectangle(getLocalBounds().toFloat(), 6.0f);
}

void LanguageRow::resized() {
  auto r = getLocalBounds().reduced(0, kGap);
  number.setBounds(r.removeFromLeft(40));
  removeButton.setBounds(r.removeFromRight(Columns::remove).withSizeKeepingCentre(Columns::remove - 8, kRowH));
  r.removeFromRight(kGap);
  auto line = [&r](juce::Label& label, juce::ComboBox& route, juce::ComboBox& channel, juce::TextEditor& link,
                   juce::TextEditor& pw, Meter& meter, juce::Label& status) {
    auto l = r.removeFromTop(kRowH);
    label.setBounds(l.removeFromLeft(Columns::label));
    route.setBounds(l.removeFromLeft(Columns::route).reduced(0, 1));
    l.removeFromLeft(kGap);
    channel.setBounds(l.removeFromLeft(Columns::channel).reduced(0, 1));
    l.removeFromLeft(kGap);
    status.setBounds(l.removeFromRight(Columns::status));
    l.removeFromRight(kGap);
    meter.setBounds(l.removeFromRight(Columns::meter).reduced(0, 8));
    l.removeFromRight(kGap);
    pw.setBounds(l.removeFromRight(Columns::password));
    l.removeFromRight(kGap);
    link.setBounds(l);
    r.removeFromTop(kGap);
  };
  line(sendLabel, sendRoute, sendChannel, sendLink, sendPassword, sendMeter, sendStatus);
  line(returnLabel, returnRoute, returnChannel, returnLink, returnPassword, returnMeter, returnStatus);
}

// --- Window ------------------------------------------------------------------------

MainComponent::MainComponent(Engine& e) : engine(e) {
  setLookAndFeel(&lookAndFeel);
  logo = juce::ImageCache::getFromMemory(BinaryData::ablautmark_png, BinaryData::ablautmark_pngSize);

  title.setFont(juce::FontOptions(20.0f, juce::Font::bold));
  addAndMakeVisible(title);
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

  for (auto* l : {&driverLabel, &inputLabel, &outputLabel, &eventLabel, &gainLabel, &bufferLabel})
    l->setFont(juce::FontOptions(13.0f)), addAndMakeVisible(l);
  for (auto* l : {&inputStatus, &outputStatus, &eventStatus})
    l->setFont(juce::FontOptions(12.0f)), addAndMakeVisible(l);
  driverBox.addItem("Windows audio", kWindows);
  driverBox.addItem("ASIO", kAsio);
  driverBox.setSelectedId(kWindows, juce::dontSendNotification);
  driverBox.onChange = [this] { refreshDevices(); };
  inputBox.onChange = [this] { applyDevices(); };
  outputBox.onChange = [this] { applyDevices(); };
  for (auto* c : {&driverBox, &inputBox, &outputBox})
    addAndMakeVisible(c);
  refreshButton.onClick = [this] { refreshDevices(); };
  addAndMakeVisible(refreshButton);

  styleEditor(eventLink, "https://your-ablaut/listen/<event>", false);
  eventLink.onReturnKey = [this] { loadChannels(); };
  addAndMakeVisible(eventLink);
  loadButton.onClick = [this] { loadChannels(); };
  addAndMakeVisible(loadButton);

  languagesTitle.setFont(juce::FontOptions(12.0f, juce::Font::bold));
  addAndMakeVisible(languagesTitle);
  for (auto* l : {&headRoute, &headChannel, &headLink, &headPassword, &headLevel}) {
    l->setFont(juce::FontOptions(12.0f));
    l->setColour(juce::Label::textColourId, kHint);
    addAndMakeVisible(l);
  }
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

  setSize(kWidth, 720);
  startTimerHz(15);
}

MainComponent::~MainComponent() {
  stopTimer();
  setLookAndFeel(nullptr);
}

// --- Settings ----------------------------------------------------------------------

void MainComponent::restore(const juce::XmlElement* xml) {
  if (xml != nullptr) {
    wantedInput = xml->getStringAttribute("input");
    wantedOutput = xml->getStringAttribute("output");
    wantedAsio = xml->getStringAttribute("asioDriver");
    driverBox.setSelectedId(xml->getStringAttribute("driver") == "asio" ? kAsio : kWindows,
                            juce::dontSendNotification);
    eventLink.setText(xml->getStringAttribute("event"), false);
    autoConnectBox.setToggleState(xml->getBoolAttribute("autoConnect"), juce::dontSendNotification);
    gain.setValue(xml->getDoubleAttribute("gainDb", 0.0), juce::sendNotificationSync);
    buffer.setValue(xml->getDoubleAttribute("bufferMs", 80.0), juce::sendNotificationSync);
    for (auto* l : xml->getChildWithTagNameIterator("Language"))
      addLanguage(l);
  }
  if (rows.empty())
    addLanguage(nullptr);
  refreshDevices();
  if (eventLink.getText().isNotEmpty())
    loadChannels();
  if (autoConnect())
    engine.connect();
}

std::unique_ptr<juce::XmlElement> MainComponent::store() const {
  auto xml = std::make_unique<juce::XmlElement>("AblautCompanion");
  xml->setAttribute("driver", asioMode() ? "asio" : "windows");
  xml->setAttribute("input", wantedInput);
  xml->setAttribute("output", wantedOutput);
  xml->setAttribute("asioDriver", wantedAsio);
  xml->setAttribute("event", eventLink.getText().trim());
  xml->setAttribute("autoConnect", autoConnect());
  xml->setAttribute("gainDb", gain.getValue());
  xml->setAttribute("bufferMs", buffer.getValue());
  for (auto& row : rows) {
    auto& lang = *row->language;
    const auto s = lang.lane.getSettings();
    auto* l = xml->createNewChildElement("Language");
    l->setAttribute("sendRoute", lang.sendRoute.load());
    l->setAttribute("returnRoute", lang.returnRoute.load());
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
  if (saved != nullptr) {
    lang->sendRoute = saved->getIntAttribute("sendRoute", Route::kNone);
    lang->returnRoute = saved->getIntAttribute("returnRoute", Route::kNone);
    AblautLane::Settings s;
    s.sendLink = saved->getStringAttribute("sendLink");
    s.speakerPassword = saved->getStringAttribute("speakerPassword");
    s.returnLink = saved->getStringAttribute("returnLink");
    s.listenerPassword = saved->getStringAttribute("listenerPassword");
    lang->lane.setSettings(s);
  } else {
    // A new language sends from the next free input channel.
    const int next = (int)rows.size();
    lang->sendRoute = next < shownInputs.size() ? next : Route::kNone;
  }
  lang->updateRoles();

  auto real = std::make_unique<LanguageRow>(lang, [] {}, [this, lang] {
    for (auto& r : rows)
      if (r->language == lang) {
        removeLanguage(r.get());
        return;
      }
  });
  real->setDeviceChannels(shownInputs, shownOutputs);
  real->setEventChannels(loadedEvent, channels);
  rowHolder.addAndMakeVisible(*real);
  rows.push_back(std::move(real));
  layoutRows();
}

void MainComponent::removeLanguage(LanguageRow* row) {
  for (auto it = rows.begin(); it != rows.end(); ++it)
    if (it->get() == row) {
      auto lang = row->language;
      // Let the button's click finish before the row goes away.
      auto owned = std::shared_ptr<LanguageRow>(it->release());
      rows.erase(it);
      rowHolder.removeChildComponent(owned.get());
      engine.removeLanguage(lang);
      juce::MessageManager::callAsync([owned] {});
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

// --- Devices -----------------------------------------------------------------------

void MainComponent::refreshDevices() {
  const bool a = asioMode();
  outputBox.setEnabled(!a);
  inputBox.clear(juce::dontSendNotification);
  outputBox.clear(juce::dontSendNotification);
  if (a) {
    asioDrivers = engine.asioDrivers();
    inputBox.setTextWhenNoChoicesAvailable("No ASIO drivers found");
    inputBox.setTextWhenNothingSelected("Choose an ASIO driver");
    for (int i = 0; i < asioDrivers.size(); ++i) {
      inputBox.addItem(asioDrivers[i], i + 1);
      if (asioDrivers[i] == wantedAsio)
        inputBox.setSelectedId(i + 1, juce::dontSendNotification);
    }
    outputBox.setTextWhenNothingSelected("Same ASIO driver");
  } else {
    inputs = wasapi::listInputs();
    outputs = wasapi::listOutputs();
    inputBox.setTextWhenNothingSelected("Choose a microphone, cable or playback device");
    bool loopbackHeader = false;
    for (int i = 0; i < inputs.size(); ++i) {
      if (inputs[i].loopback && !loopbackHeader) {
        inputBox.addSectionHeading("What a playback device plays");
        loopbackHeader = true;
      }
      inputBox.addItem(inputs[i].label(), i + 1);
      if (inputs[i].key() == wantedInput)
        inputBox.setSelectedId(i + 1, juce::dontSendNotification);
    }
    outputBox.addItem("None (send only)", 1);
    outputBox.setSelectedId(1, juce::dontSendNotification);
    for (int i = 0; i < outputs.size(); ++i) {
      outputBox.addItem(outputs[i].name, i + 2);
      if (outputs[i].key() == wantedOutput)
        outputBox.setSelectedId(i + 2, juce::dontSendNotification);
    }
  }
  applyDevices();
}

void MainComponent::applyDevices() {
  asioError.clear();
  if (asioMode()) {
    const int d = inputBox.getSelectedId() - 1;
    if (juce::isPositiveAndBelow(d, asioDrivers.size())) {
      wantedAsio = asioDrivers[d];
      outputBox.setTextWhenNothingSelected(wantedAsio);
      asioError = engine.startAsio(wantedAsio);
    } else {
      engine.stop();
    }
  } else {
    const int i = inputBox.getSelectedId() - 1, o = outputBox.getSelectedId() - 2;
    const auto in = juce::isPositiveAndBelow(i, inputs.size()) ? inputs[i] : wasapi::Device{};
    const auto out = juce::isPositiveAndBelow(o, outputs.size()) ? outputs[o] : wasapi::Device{};
    if (inputBox.getSelectedId() > 0)
      wantedInput = in.key();
    wantedOutput = out.key();
    engine.startWindows(in.id.isNotEmpty() ? &in : nullptr, out.id.isNotEmpty() ? &out : nullptr);
  }
  updateDeviceChannels();
}

// The channel lists follow the open devices (the output opens on its thread).
void MainComponent::updateDeviceChannels() {
  const auto ins = engine.inputChannels(), outs = engine.outputChannels();
  if (ins == shownInputs && outs == shownOutputs)
    return;
  shownInputs = ins;
  shownOutputs = outs;
  for (auto& row : rows)
    row->setDeviceChannels(ins, outs);
}

void MainComponent::selectFirstLoopback() {
  driverBox.setSelectedId(kWindows, juce::sendNotificationSync);
  for (int i = 0; i < inputs.size(); ++i)
    if (inputs[i].loopback) {
      inputBox.setSelectedId(i + 1, juce::sendNotificationSync);
      return;
    }
}

void MainComponent::selectAsio(const juce::String& driver) {
  driverBox.setSelectedId(kAsio, juce::sendNotificationSync);
  const int i = asioDrivers.indexOf(driver);
  if (i >= 0)
    inputBox.setSelectedId(i + 1, juce::sendNotificationSync);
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
      safe->eventStatus.setText(juce::String(list.channels.size()) + (list.channels.size() == 1 ? " channel" : " channels"),
                                juce::dontSendNotification);
      safe->eventStatus.setColour(juce::Label::textColourId, kOk);
      for (auto& row : safe->rows)
        row->setEventChannels(event, list.channels);
    });
  });
}

// --- Status ------------------------------------------------------------------------

void MainComponent::timerCallback() {
  updateDeviceChannels();
  if (asioMode()) {
    const bool open = inputBox.getSelectedId() > 0 && asioError.isEmpty() && engine.asioMode();
    showStatus(inputStatus, asioError.isNotEmpty() ? asioError : open ? "Running" : "Off");
    inputStatus.setTooltip(open ? engine.asioStatus() : asioError);
    showStatus(outputStatus, open ? "Running" : "Off");
  } else {
    showStatus(inputStatus, inputBox.getSelectedId() > 0 ? engine.capture.status() : "Off");
    showStatus(outputStatus, outputBox.getSelectedId() > 1 ? engine.render.status() : "Off");
  }
  for (auto& row : rows)
    row->refreshStatus();
  connectButton.setButtonText(engine.wantsConnection() ? "Disconnect" : "Connect");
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
  title.setBounds(top);
  r.removeFromTop(12);

  constexpr int labelW = 110, sideW = 150, statusW = 160;
  auto deviceRow = [&r](juce::Label& label, juce::Component& box, juce::Component* side, juce::Label* status) {
    auto l = r.removeFromTop(kRowH);
    label.setBounds(l.removeFromLeft(labelW));
    if (status != nullptr)
      status->setBounds(l.removeFromRight(statusW));
    l.removeFromRight(kGap);
    if (side != nullptr)
      side->setBounds(l.removeFromRight(sideW).reduced(0, 1));
    l.removeFromRight(kGap);
    box.setBounds(l.reduced(0, 1));
    r.removeFromTop(kGap);
  };
  {
    auto l = r.removeFromTop(kRowH);
    driverLabel.setBounds(l.removeFromLeft(labelW));
    driverBox.setBounds(l.removeFromLeft(200).reduced(0, 1));
    r.removeFromTop(kGap);
  }
  deviceRow(inputLabel, inputBox, &refreshButton, &inputStatus);
  deviceRow(outputLabel, outputBox, nullptr, &outputStatus);
  deviceRow(eventLabel, eventLink, &loadButton, &eventStatus);
  r.removeFromTop(16);

  // Bottom: receive controls.
  auto bottom = r.removeFromBottom(kRowH);
  gainLabel.setBounds(bottom.removeFromLeft(labelW));
  gain.setBounds(bottom.removeFromLeft(bottom.getWidth() / 2 - 20));
  bottom.removeFromLeft(40);
  bufferLabel.setBounds(bottom.removeFromLeft(70));
  buffer.setBounds(bottom);
  r.removeFromBottom(12);

  auto head = r.removeFromTop(kRowH);
  languagesTitle.setBounds(head.removeFromLeft(110));
  addButton.setBounds(head.removeFromRight(130).reduced(0, 1));
  auto cols = r.removeFromTop(20).withTrimmedLeft(40 + Columns::label).withTrimmedRight(Columns::remove + kGap);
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
