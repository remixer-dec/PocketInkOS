/// Reusable split-list editor for tether, proxy, DNS, VPN, and server cfg.
#ifndef POCKETINK_UI_NETWORK_SETTINGS_COMPONENT_H
#define POCKETINK_UI_NETWORK_SETTINGS_COMPONENT_H

#include "sys/services/touch_input.h"
#include "ui/components/t9_keyboard_component.h"

#include <Adafruit_GFX.h>
#include <stdint.h>

class NetworkSettingsComponent {
public:
  void reset();
  void release();
  void draw(Adafruit_GFX &gfx);
  bool handleTouch(const TouchPoint &point);
  /// Returns false only when MENU is pressed on the component root.
  bool handleMenuButton();
  bool handlePowerButton();
  bool update();
  bool editing() const;

private:
  enum class Page : uint8_t { Root, Group, Options, Input };

  Page page = Page::Root;
  uint8_t group = 0;
  uint8_t setting = 0xff;
  uint16_t offset = 0;
  int16_t selected = -1;
  char *input = nullptr;
  uint8_t inputCapacity = 0;
  T9KeyboardComponent keyboard;
  char popup[20] = {};
  unsigned long popupUntil = 0;

  void resetList();
  void openGroup(uint8_t index);
  void openSetting(uint8_t index);
  bool openInput();
  void closeInput();
  void activate(uint16_t index);
  bool save(const char *value);
  void showPopup(const char *text);
};

#endif
