#include "ui/components/network_settings_component.h"

#include "net/network_config.h"
#include "net/network_interface.h"
#ifndef ENABLE_NETWORK_APPS
#define ENABLE_NETWORK_APPS 1
#endif
#if ENABLE_NETWORK_APPS
#include "net/network_services.h"
#endif
#include "sys/global.h"
#include "sys/psram_allocator.h"
#include "sys/system_config.h"
#include "ui/components/list_component.h"
#include "ui/remote_text_input.h"

#include <Arduino.h>
#include <cstdlib>
#include <cstdio>
#include <cstring>

namespace {

constexpr int16_t kHeaderY = 5;
constexpr int16_t kHeaderLineY = 18;
constexpr int16_t kListY = 24;
constexpr int16_t kRowHeight = 22;
constexpr int16_t kListBottom = 199;
constexpr int16_t kSplitX = 148;
constexpr uint8_t kVisibleRows = 8;
constexpr unsigned long kPopupMs = 1200;

enum class Kind : uint8_t { Options, Text, Numeric, ReadOnly };

struct Option {
  const char *label;
  const char *value;
};

struct Setting {
  const char *label;
  const char *key;
  const char *fallback;
  Kind kind;
  const Option *options;
  uint8_t optionCount;
  uint8_t capacity;
  bool secret;
};

struct Group {
  const char *label;
  const Setting *settings;
  uint8_t count;
};

const Option kRouteOptions[] = {
    {"Direct NAPT", "direct"},
    {"SOCKS5 IPv4", "socks5"},
    {"HTTP proxy", "http-connect"},
    {"HTTPS proxy", "https-connect"},
};
const Option kDnsOptions[] = {
    {"Network default", "default"},
    {"Cloudflare", "cloudflare"},
    {"DNS over HTTPS", "doh"},
};
const Option kBooleanOptions[] = {
    {"No", "false"},
    {"Yes", "true"},
};
const Option kVpnOptions[] = {{"None (providers dropped)", "none"}};

const Setting kTetherSettings[] = {
    {"Route", "network.tether.route", "direct", Kind::Options,
     kRouteOptions, static_cast<uint8_t>(sizeof(kRouteOptions) /
                                         sizeof(kRouteOptions[0])),
     0, false},
};

const Setting kProxySettings[] = {
    {"Host", "network.proxy.host", "", Kind::Text, nullptr, 0,
     CONFIG_VALUE_MAX, false},
    {"Port", "network.proxy.port", "1080", Kind::Numeric, nullptr, 0, 8,
     false},
    {"Username", "network.proxy.username", "", Kind::Text, nullptr, 0, 64,
     false},
    {"Password", "network.proxy.password", "", Kind::Text, nullptr, 0,
     CONFIG_VALUE_MAX, true},
    {"Allow untrusted TLS", "network.proxy.allowUntrusted", "false",
     Kind::Options, kBooleanOptions,
     static_cast<uint8_t>(sizeof(kBooleanOptions) /
                          sizeof(kBooleanOptions[0])),
     0, false},
};

const Setting kDnsSettings[] = {
    {"Mode", "network.dns.mode", "default", Kind::Options, kDnsOptions,
     static_cast<uint8_t>(sizeof(kDnsOptions) / sizeof(kDnsOptions[0])), 0,
     false},
    {"DoH endpoint", "network.dns.dohUrl",
     "https://cloudflare-dns.com/dns-query", Kind::Text, nullptr, 0,
     CONFIG_VALUE_MAX, false},
};

const Setting kServerSettings[] = {
    {"Username", "network.server.username", "pocketink", Kind::Text, nullptr,
     0, 33, false},
    {"Password", "network.server.password", "", Kind::Text, nullptr, 0,
     65, true},
    {"HTTP port", "network.http.port", "80", Kind::Numeric, nullptr, 0, 8,
     false},
    {"FTP port", "network.ftp.port", "21", Kind::Numeric, nullptr, 0, 8,
     false},
    {"FTP data port", "network.ftp.dataPort", "2122", Kind::Numeric,
     nullptr, 0, 8, false},
};

const Setting kVpnSettings[] = {
    {"Provider", "network.vpn.provider", "none", Kind::Options, kVpnOptions,
     1, 0, false},
    {"AmneziaWG", nullptr, "not built", Kind::ReadOnly, nullptr, 0, 0,
     false},
    {"Tailscale", nullptr, "not built", Kind::ReadOnly, nullptr, 0, 0,
     false},
    {"Config path", "network.vpn.configPath", "", Kind::Text, nullptr, 0,
     CONFIG_VALUE_MAX, false},
    {"Public key", "network.vpn.publicKey", "", Kind::Text, nullptr, 0,
     CONFIG_VALUE_MAX, false},
    {"Private key", "network.vpn.privateKey", "", Kind::Text, nullptr, 0,
     CONFIG_VALUE_MAX, true},
};

const Group kGroups[] = {
    {"Tethering", kTetherSettings,
     static_cast<uint8_t>(sizeof(kTetherSettings) / sizeof(kTetherSettings[0]))},
    {"Proxy", kProxySettings,
     static_cast<uint8_t>(sizeof(kProxySettings) / sizeof(kProxySettings[0]))},
    {"DNS", kDnsSettings,
     static_cast<uint8_t>(sizeof(kDnsSettings) / sizeof(kDnsSettings[0]))},
    {"Servers", kServerSettings,
     static_cast<uint8_t>(sizeof(kServerSettings) / sizeof(kServerSettings[0]))},
    {"VPN", kVpnSettings,
     static_cast<uint8_t>(sizeof(kVpnSettings) / sizeof(kVpnSettings[0]))},
};

const Setting *currentSetting(uint8_t group, uint8_t setting) {
  if (group >= sizeof(kGroups) / sizeof(kGroups[0]) ||
      setting >= kGroups[group].count) {
    return nullptr;
  }
  return &kGroups[group].settings[setting];
}

void copyCompact(char *out, size_t outSize, const char *text) {
  if (out == nullptr || outSize == 0) {
    return;
  }
  const char *value = text != nullptr ? text : "";
  const size_t length = strlen(value);
  if (length < outSize) {
    memcpy(out, value, length + 1U);
    return;
  }
  if (outSize < 4) {
    out[0] = '\0';
    return;
  }
  memcpy(out, value, outSize - 4U);
  memcpy(out + outSize - 4U, "...", 4U);
}

void drawRight(Adafruit_GFX &gfx, const char *text, int16_t y) {
  int16_t x = 0;
  int16_t boundsY = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  gfx.getTextBounds(text, 0, y, &x, &boundsY, &width, &height);
  gfx.setCursor(EPD_WIDTH - 4 - static_cast<int16_t>(width) - x, y);
  gfx.print(text);
}

const char *optionLabel(const Setting &setting, const char *value) {
  for (uint8_t i = 0; i < setting.optionCount; i++) {
    if (strcmp(setting.options[i].value, value) == 0) {
      return setting.options[i].label;
    }
  }
  return value;
}

bool validPort(const char *value) {
  if (value == nullptr || value[0] == '\0') {
    return false;
  }
  char *end = nullptr;
  const unsigned long port = strtoul(value, &end, 10);
  return end != value && end != nullptr && *end == '\0' && port > 0 &&
         port <= 65535UL;
}

} // namespace

void NetworkSettingsComponent::reset() {
  closeInput();
  page = Page::Root;
  group = 0;
  setting = 0xff;
  popup[0] = '\0';
  popupUntil = 0;
  keyboard.setLayout(T9KeyboardComponent::Layout::Text);
  resetList();
}

void NetworkSettingsComponent::release() { closeInput(); }

void NetworkSettingsComponent::resetList() {
  offset = 0;
  selected = -1;
}

void NetworkSettingsComponent::openGroup(uint8_t index) {
  if (index >= sizeof(kGroups) / sizeof(kGroups[0])) {
    return;
  }
  group = index;
  page = Page::Group;
  resetList();
}

void NetworkSettingsComponent::openSetting(uint8_t index) {
  const Setting *target = currentSetting(group, index);
  if (target == nullptr) {
    return;
  }
  setting = index;
  if (target->kind == Kind::ReadOnly) {
    showPopup("NOT IN BUILD");
    return;
  }
  if (target->kind == Kind::Options) {
    page = Page::Options;
    resetList();
    return;
  }
  openInput();
}

bool NetworkSettingsComponent::openInput() {
  const Setting *target = currentSetting(group, setting);
  if (target == nullptr || target->key == nullptr || target->capacity < 2) {
    return false;
  }
  closeInput();
  input = static_cast<char *>(psram::allocateOrDefault(target->capacity));
  if (input == nullptr) {
    showPopup("NO MEMORY");
    return false;
  }
  inputCapacity = target->capacity;
  net::configValue(target->key, target->fallback, input, inputCapacity);
  remoteTextInputRegister(this, input, inputCapacity);
  keyboard.setLayout(target->kind == Kind::Numeric
                         ? T9KeyboardComponent::Layout::Numbers
                         : T9KeyboardComponent::Layout::Text);
  page = Page::Input;
  return true;
}

void NetworkSettingsComponent::closeInput() {
  remoteTextInputUnregister(this);
  psram::release(input);
  input = nullptr;
  inputCapacity = 0;
}

void NetworkSettingsComponent::draw(Adafruit_GFX &gfx) {
  if (page == Page::Input) {
    keyboard.draw(gfx, input != nullptr ? input : "",
                  inputCapacity > 0 ? inputCapacity - 1U : 0);
    return;
  }

  const Setting *target = currentSetting(group, setting);
  const char *title = "NETWORK";
  if (page == Page::Group) {
    title = kGroups[group].label;
  } else if (page == Page::Options && target != nullptr) {
    title = target->label;
  }
  gfx.setTextColor(1);
  gfx.setTextSize(1);
  gfx.setCursor(4, kHeaderY);
  gfx.print(title);
  drawRight(gfx, "SPLIT", kHeaderY);
  gfx.drawLine(0, kHeaderLineY, EPD_WIDTH - 1, kHeaderLineY, 1);

  uint16_t count = sizeof(kGroups) / sizeof(kGroups[0]);
  if (page == Page::Group) {
    count = kGroups[group].count;
  } else if (page == Page::Options) {
    count = target != nullptr ? target->optionCount : 0;
  }
  uiListClampOffset(offset, count, kVisibleRows);
  const uint8_t visible = count - offset < kVisibleRows
                              ? static_cast<uint8_t>(count - offset)
                              : kVisibleRows;

  for (uint8_t row = 0; row < visible; row++) {
    const uint16_t index = offset + row;
    const int16_t y = kListY + row * kRowHeight;
    const bool active = selected == static_cast<int16_t>(index);
    if (active) {
      gfx.fillRect(2, y - 3, EPD_WIDTH - 4, kRowHeight - 1, 1);
      gfx.setTextColor(0);
    }

    const char *label = "";
    const char *value = "";
    char raw[CONFIG_VALUE_MAX] = {};
    if (page == Page::Root) {
      label = kGroups[index].label;
      value = ">";
    } else if (page == Page::Group) {
      const Setting &rowSetting = kGroups[group].settings[index];
      label = rowSetting.label;
      if (rowSetting.key == nullptr) {
        value = rowSetting.fallback;
      } else {
        net::configValue(rowSetting.key, rowSetting.fallback, raw, sizeof(raw));
        value = rowSetting.secret && raw[0] != '\0'
                    ? "hidden"
                    : (rowSetting.kind == Kind::Options
                           ? optionLabel(rowSetting, raw)
                           : raw);
      }
    } else if (page == Page::Options && target != nullptr) {
      label = target->options[index].label;
      net::configValue(target->key, target->fallback, raw, sizeof(raw));
      value = strcmp(raw, target->options[index].value) == 0 ? "*" : "";
    }

    char compactLabel[25] = {};
    char compactValue[18] = {};
    copyCompact(compactLabel, sizeof(compactLabel), label);
    copyCompact(compactValue, sizeof(compactValue), value);
    gfx.setCursor(8, y + 4);
    gfx.print(compactLabel);
    if (compactValue[0] != '\0') {
      drawRight(gfx, compactValue, y + 4);
    }
    if (active) {
      gfx.setTextColor(1);
    }
  }

  if (offset > 0) {
    gfx.setCursor(194, kListY + 4);
    gfx.print("^");
  }
  if (offset < uiListMaxOffset(count, kVisibleRows)) {
    gfx.setCursor(194, kListBottom - 8);
    gfx.print("v");
  }

  if (popup[0] != '\0' && popupUntil != 0 &&
      static_cast<long>(millis() - popupUntil) < 0) {
    gfx.fillRect(42, 84, 116, 30, 0);
    gfx.drawRect(42, 84, 116, 30, 1);
    gfx.setCursor(50, 95);
    gfx.print(popup);
  }
}

bool NetworkSettingsComponent::handleTouch(const TouchPoint &point) {
  if (popup[0] != '\0') {
    popup[0] = '\0';
    popupUntil = 0;
    return true;
  }
  if (page == Page::Input) {
    if (input == nullptr || inputCapacity < 2) {
      return false;
    }
    const bool empty = input[0] == '\0';
    const KeyboardEvent event = keyboard.hitTest(point, input, inputCapacity);
    if (event.action == KEY_OK) {
      save(input);
    } else if (event.action == KEY_BACKSPACE && empty) {
      closeInput();
      page = Page::Group;
      resetList();
    }
    return event.action != KEY_NONE;
  }

  uint16_t count = sizeof(kGroups) / sizeof(kGroups[0]);
  const Setting *target = currentSetting(group, setting);
  if (page == Page::Group) {
    count = kGroups[group].count;
  } else if (page == Page::Options) {
    count = target != nullptr ? target->optionCount : 0;
  }
  uint16_t nextOffset = offset;
  const UiListTouchResult result = uiListHandleTouch(
      point, count, kVisibleRows, kListY, kRowHeight, kListBottom - kListY,
      kSplitX, nextOffset);
  if (result.action == UiListTouchAction::Scroll) {
    offset = nextOffset;
    selected = -1;
    return true;
  }
  if (result.action != UiListTouchAction::Select) {
    return false;
  }
  if (selected != static_cast<int16_t>(result.index)) {
    selected = static_cast<int16_t>(result.index);
    return true;
  }
  activate(result.index);
  return true;
}

void NetworkSettingsComponent::activate(uint16_t index) {
  if (page == Page::Root) {
    openGroup(static_cast<uint8_t>(index));
    return;
  }
  if (page == Page::Group) {
    openSetting(static_cast<uint8_t>(index));
    return;
  }
  const Setting *target = currentSetting(group, setting);
  if (page == Page::Options && target != nullptr &&
      index < target->optionCount) {
    save(target->options[index].value);
  }
}

bool NetworkSettingsComponent::save(const char *value) {
  const Setting *target = currentSetting(group, setting);
  if (target == nullptr || target->key == nullptr || value == nullptr) {
    return false;
  }
  if (target->kind == Kind::Numeric && !validPort(value)) {
    showPopup("INVALID PORT");
    return false;
  }
  const bool saved = configSet(target->key, value);
  if (saved && strncmp(target->key, "network.", 8) == 0) {
#if ENABLE_NETWORK_APPS
    net::networkServicesConfigChanged();
#else
    net::applyTetherRouting();
#endif
  }
  closeInput();
  page = Page::Group;
  resetList();
  showPopup(saved ? "SAVED" : "SAVE FAILED");
  return saved;
}

bool NetworkSettingsComponent::handleMenuButton() {
  if (popup[0] != '\0') {
    popup[0] = '\0';
    popupUntil = 0;
    return true;
  }
  if (page == Page::Input) {
    closeInput();
    page = Page::Group;
    resetList();
    return true;
  }
  if (page == Page::Options) {
    page = Page::Group;
    resetList();
    return true;
  }
  if (page == Page::Group) {
    page = Page::Root;
    resetList();
    return true;
  }
  return false;
}

bool NetworkSettingsComponent::handlePowerButton() {
  if (page == Page::Input) {
    keyboard.toggleCaps();
    return true;
  }
  if (selected < 0) {
    return false;
  }
  activate(static_cast<uint16_t>(selected));
  return true;
}

bool NetworkSettingsComponent::update() {
  bool dirty = page == Page::Input &&
               (keyboard.update() || remoteTextInputTakeChanged(this));
  if (popupUntil != 0 && static_cast<long>(millis() - popupUntil) >= 0) {
    popup[0] = '\0';
    popupUntil = 0;
    dirty = true;
  }
  return dirty;
}

bool NetworkSettingsComponent::editing() const { return page == Page::Input; }

void NetworkSettingsComponent::showPopup(const char *text) {
  strncpy(popup, text != nullptr ? text : "", sizeof(popup) - 1U);
  popup[sizeof(popup) - 1U] = '\0';
  popupUntil = millis() + kPopupMs;
}
