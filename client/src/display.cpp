#include "display.h"
#include "main.h"

#define SECONDS_TO_MILLIS 1000
#define MILLIS 1

// landscape, USB on the right
// #define ROTATE_TFT 1
// #define ROTATE_TOUCH ROTATION_RIGHT

// portrait, USB at the bottom
#define ROTATE_TFT 0
#define ROTATE_TOUCH ROTATION_INVERTED  // NORMAL, LEFT, INVERTED, RIGHT

// static methods
void Display::_disp_flush_callback(lv_disp_drv_t* disp_drv, const lv_area_t* area, lv_color_t* color_p) {
  auto* instance = static_cast<Display*>(disp_drv->user_data);
  if (instance) {
    instance->my_disp_flush(disp_drv, area, color_p);
  }
}
void Display::_touchpad_read_callback(lv_indev_drv_t* indev_driver, lv_indev_data_t* data) {
  auto* instance = static_cast<Display*>(indev_driver->user_data);
  if (instance) {
    instance->my_touchpad_read(indev_driver, data);
  }
}

/* Serial debugging */
void Display::my_print(const char* buf) {
  // LV_UNUSED(level);
  logger.debug(buf);
}

/* Display flushing */
void Display::my_disp_flush(lv_disp_drv_t* disp_drv, const lv_area_t* area, lv_color_t* color_p) {
  uint32_t w = (area->x2 - area->x1 + 1);
  uint32_t h = (area->y2 - area->y1 + 1);

  // logger.debug("Flushing area: x1=%d, y1=%d, x2=%d, y2=%d, w=%d, h=%d", area->x1, area->y1, area->x2, area->y2, w, h);
  tft.startWrite();
  tft.setAddrWindow(area->x1, area->y1, w, h);
  tft.pushColors((uint16_t*)&color_p->full, w * h, true);
  tft.endWrite();

  lv_disp_flush_ready(disp_drv);
}

void Display::my_touchpad_read(lv_indev_drv_t* indev_driver, lv_indev_data_t* data) {
  tp.read();
  bool touched = tp.isTouched && tp.touches == 1;  // allowing only single touch here
  if (!touched) {
    data->state = LV_INDEV_STATE_REL;
  } else {
    data->state = LV_INDEV_STATE_PR;

    data->point.x = tp.points[0].x;
    data->point.y = tp.points[0].y;
  }
}

void Display::init() {
  leds.turnOffAll();
  backlight.setBacklight(1);

  tp.begin();
  tp.setRotation(ROTATE_TOUCH);

  initLVGL();
}

void Display::initLVGL() {
  lv_init();

#if LV_USE_LOG != 0
  lv_log_register_print_cb([this](const char* buf) { my_print(buf); }); /* register print function for debugging */
#endif

  tft.begin(); /* TFT init */
  tft.setRotation(ROTATE_TFT);

  /* Buffer to draw to */
  lv_disp_draw_buf_init(&draw_buf, buf, NULL, drawBufferSize);

  /* Driver definition */
  static lv_disp_drv_t disp_drv;
  lv_disp_drv_init(&disp_drv);
  /*Change the following line to your display resolution*/
  disp_drv.hor_res = screenWidth;
  disp_drv.ver_res = screenHeight;
  disp_drv.flush_cb = Display::_disp_flush_callback;  // static method
  disp_drv.draw_buf = &draw_buf;
  disp_drv.user_data = this;  // attach the instance pointer for use in callbacks
  lv_disp_drv_register(&disp_drv);

  /*Initialize the (dummy) input device driver*/
  static lv_indev_drv_t indev_drv;
  lv_indev_drv_init(&indev_drv);
  indev_drv.type = LV_INDEV_TYPE_POINTER;
  indev_drv.read_cb = Display::_touchpad_read_callback;  // static method
  indev_drv.user_data = this;                            // attach the instance pointer for use in callbacks
  lv_indev_drv_register(&indev_drv);
}

void Display::refresh_lv_tick_value() {
  // LV_TICK_CUSTOM in lvgl.h doesn't work for some reason, neither as Arduino nor as ESP-IDF.
  // Therefore this hack:
  // lv_tick_inc(max(LV_DISP_DEF_REFR_PERIOD, LV_INDEV_DEF_READ_PERIOD));
  unsigned long now = millis();
  if (now < last_millis) {  // overflow
    last_millis = now;
    lv_tick_inc(1 * SECONDS_TO_MILLIS);
  } else {  // increment
    lv_tick_inc(now - last_millis);
    last_millis = now;
  }
}

void Display::loop() {
  refresh_lv_tick_value();
  lv_timer_handler();
  systemLayer.wdtRefresh();
}

void Display::setLoadingScreenText(const char* text) {
  Serial.println(text);
  lv_label_set_text(ui_LoadingLabel, text);
  loop();
}

void Display::setWorstCaseEnabled(bool enabled) {
  worstCaseEnabled = enabled;

  if (enabled) {
    lv_obj_clear_flag(ui_ArcWorstCaseWattsOK, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_ArcWorstCaseWattsWarning, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(ui_ArcWorstCaseWattsOK, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ui_ArcWorstCaseWattsWarning, LV_OBJ_FLAG_HIDDEN);
  }
}

// returns true if this appliance contributes to the warning state
bool Display::showApplianceLabel(lv_obj_t* ui_element, ApplianceList& appliances, int number, float remainingWatts, bool warningActive) {
  // logger.debug("in showApplianceLabel(%d, %d)", number, remainingWatts);

  if (number > appliances.size()) {
    // logger.debug("Appliance #%d not found in config, skipping this label", number);
    lv_obj_add_flag(ui_element, LV_OBJ_FLAG_HIDDEN);
    return false;
  }

  Appliance& appliance = appliances[number - 1];
  bool overloadCandidate = remainingWatts <= appliance.maxPower;
  bool applianceOn = appliance.isOn();
  if (!overloadCandidate && (!warningActive || !applianceOn)) {
    // logger.debug("Appliance %d compliant, remainingWatts %.2f > %.2f, skipping this label", number, remainingWatts, appliance.maxPower);
    lv_obj_add_flag(ui_element, LV_OBJ_FLAG_HIDDEN);
    return false;
  };

  if (applianceOn) {
    // display it too, but in a dimmed color
    lv_obj_set_style_text_color(ui_element, lv_color_hex(uiColors.warningState.labelsApplianceDimmed.text), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ui_element, lv_color_hex(uiColors.warningState.labelsApplianceDimmed.bg), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_color(ui_element, lv_color_hex(uiColors.warningState.labelsApplianceDimmed.border), LV_PART_MAIN | LV_STATE_DEFAULT);
  } else {
    // normal bright warning color
    lv_obj_set_style_text_color(ui_element, lv_color_hex(uiColors.warningState.labelsApplianceNormal.text), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ui_element, lv_color_hex(uiColors.warningState.labelsApplianceNormal.bg), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_color(ui_element, lv_color_hex(uiColors.warningState.labelsApplianceNormal.border), LV_PART_MAIN | LV_STATE_DEFAULT);
  }

  String name = appliance.nameAccusative;
  // logger.debug("Appliance %d displayed, remainingWatts %d <= %d, name: %s", number, remainingWatts, (int)appliance["power"], name.c_str());
  lv_label_set_text(ui_element, name.c_str());
  lv_obj_clear_flag(ui_element, LV_OBJ_FLAG_HIDDEN);

  return overloadCandidate;
}

void Display::handleElectricityMeterConfigChange(float maxPowerWatts) {
  lv_arc_set_range(ui_ArcCurrentWattsOK, 0, maxPowerWatts);
  lv_arc_set_range(ui_ArcCurrentWattsWarning, 0, maxPowerWatts);
  lv_arc_set_range(ui_ArcWorstCaseWattsOK, 0, maxPowerWatts);
  lv_arc_set_range(ui_ArcWorstCaseWattsWarning, 0, maxPowerWatts);
}

// returns true if no warnings are displayed
bool Display::updateFromPowerReading(ApplianceList& appliances, ElectricityMeter& meter) {
  float currentWatts = meter.powerReading.getMovingMax(3);
  float maxUsedWatts = meter.powerReading.getMovingMax(5);

  float currentWorstCaseWatts = currentWatts;
  if (worstCaseEnabled) {
    // Calculate worst-case power consumption based on the individual appliances
    for (auto& appliance : appliances) {
      if (appliance.hasIndividualPowerMeter && appliance.isOn()) {
        // subtract the actual measured power and add the appliance's maximum power instead
        currentWorstCaseWatts -= appliance.powerReading.getMovingMax(3);
        currentWorstCaseWatts += appliance.maxPower;
      }
    }
  }

  float usedWattsForDisplay = currentWatts;
  float maxUsedWattsForDisplay = maxUsedWatts;
  if (worstCaseEnabled) {
    usedWattsForDisplay = max(currentWatts, currentWorstCaseWatts);
    maxUsedWattsForDisplay = max(maxUsedWatts, currentWorstCaseWatts);
  }

  float remainingWatts =
      meter.getMaxAllowedWatts() - maxUsedWattsForDisplay;         // time filtered and rounded down value for the warning message, to prevent flickering
  float displayedRemainingWatts = ceil(remainingWatts / 50) * 50;  // round down to multiples of 50

  // non-filtered and more precise value for the gauge
  lv_arc_set_value(ui_ArcCurrentWattsOK, currentWatts);
  lv_arc_set_value(ui_ArcCurrentWattsWarning, currentWatts);

  if (worstCaseEnabled) {
    lv_arc_set_value(ui_ArcWorstCaseWattsOK, currentWorstCaseWatts);
    lv_arc_set_value(ui_ArcWorstCaseWattsWarning, currentWorstCaseWatts);
  }

  String label;

  label = "";
  label += String(displayedRemainingWatts, 0) + " W";
  lv_label_set_text(ui_LabelRemainingWattsOK, label.c_str());
  lv_label_set_text(ui_LabelRemainingWattsWarning, label.c_str());

  label = "";
  label += String(usedWattsForDisplay, 0) + " W";
  lv_label_set_text(ui_LabelWattsUsedOK, label.c_str());
  lv_label_set_text(ui_LabelWattsUsedWarning, label.c_str());

  bool warningActive = false;
  for (int i = 0; i < appliances.size() && i < MAX_APPLIANCES; i++) {
    warningActive |= displayedRemainingWatts <= appliances[i].maxPower;
  }

  bool warningDisplayed = false;
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance1, appliances, 1, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance2, appliances, 2, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance3, appliances, 3, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance4, appliances, 4, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance5, appliances, 5, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance6, appliances, 6, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance7, appliances, 7, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance8, appliances, 8, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance9, appliances, 9, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance10, appliances, 10, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance11, appliances, 11, displayedRemainingWatts, warningActive);
  warningDisplayed |= showApplianceLabel(ui_LabelAppliance12, appliances, 12, displayedRemainingWatts, warningActive);

  if (warningDisplayed) {
    lv_disp_load_scr(ui_WarningScreen);
    backlight.setBacklight(1);
    backlight.startTimeout();
    return 0;
  };

  lv_disp_load_scr(ui_OKScreen);
  return 1;
}

void Display::applyUIColors() {
  lv_style_selector_t selector = LV_PART_MAIN | LV_STATE_DEFAULT;

  lv_obj_set_style_bg_color(ui_PanelTopOK, lv_color_hex(uiColors.okState.panelTop.bg), selector);
  lv_obj_set_style_border_color(ui_PanelTopOK, lv_color_hex(uiColors.okState.panelTop.border), selector);

  lv_obj_set_style_text_color(ui_Label3, lv_color_hex(uiColors.okState.labels.text), selector);
  lv_obj_set_style_text_color(ui_Label5, lv_color_hex(uiColors.okState.labels.text), selector);
  lv_obj_set_style_text_color(ui_LabelWattsUsedOK, lv_color_hex(uiColors.okState.labels.text), selector);
  lv_obj_set_style_text_color(ui_LabelRemainingWattsOK, lv_color_hex(uiColors.okState.labels.text), selector);

  lv_obj_set_style_arc_color(ui_ArcWorstCaseWattsOK, lv_color_hex(uiColors.okState.arcWatts.main), selector);
  lv_obj_set_style_arc_color(ui_ArcWorstCaseWattsOK, lv_color_hex(uiColors.okState.arcWatts.worstCaseIndicator), LV_PART_INDICATOR | LV_STATE_DEFAULT);
  lv_obj_set_style_arc_color(ui_ArcCurrentWattsOK, lv_color_hex(uiColors.okState.arcWatts.normalIndicator), LV_PART_INDICATOR | LV_STATE_DEFAULT);

  lv_obj_set_style_bg_color(ui_PanelTopWarning, lv_color_hex(uiColors.warningState.panelTop.bg), selector);
  lv_obj_set_style_border_color(ui_PanelTopWarning, lv_color_hex(uiColors.warningState.panelTop.border), selector);

  lv_obj_set_style_text_color(ui_Label1, lv_color_hex(uiColors.warningState.labels.text), selector);
  lv_obj_set_style_text_color(ui_Label2, lv_color_hex(uiColors.warningState.labels.text), selector);
  lv_obj_set_style_text_color(ui_Label4, lv_color_hex(uiColors.warningState.labels.text), selector);
  lv_obj_set_style_text_color(ui_LabelWattsUsedWarning, lv_color_hex(uiColors.warningState.labels.text), selector);
  lv_obj_set_style_text_color(ui_LabelRemainingWattsWarning, lv_color_hex(uiColors.warningState.labels.text), selector);

  // appliances 1-12
  for (lv_obj_t* ui_object : {ui_LabelAppliance1, ui_LabelAppliance2, ui_LabelAppliance3, ui_LabelAppliance4, ui_LabelAppliance5, ui_LabelAppliance6,
                              ui_LabelAppliance7, ui_LabelAppliance8, ui_LabelAppliance9, ui_LabelAppliance10, ui_LabelAppliance11, ui_LabelAppliance12}) {
    lv_obj_set_style_text_color(ui_object, lv_color_hex(uiColors.warningState.labelsApplianceNormal.text), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(ui_object, lv_color_hex(uiColors.warningState.labelsApplianceNormal.bg), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_color(ui_object, lv_color_hex(uiColors.warningState.labelsApplianceNormal.border), LV_PART_MAIN | LV_STATE_DEFAULT);
  }

  lv_obj_set_style_arc_color(ui_ArcWorstCaseWattsWarning, lv_color_hex(uiColors.warningState.arcWatts.main), selector);
  lv_obj_set_style_arc_color(ui_ArcWorstCaseWattsWarning, lv_color_hex(uiColors.warningState.arcWatts.worstCaseIndicator),
                             LV_PART_INDICATOR | LV_STATE_DEFAULT);
  lv_obj_set_style_arc_color(ui_ArcCurrentWattsWarning, lv_color_hex(uiColors.warningState.arcWatts.normalIndicator), LV_PART_INDICATOR | LV_STATE_DEFAULT);

  /*
  lv_obj_set_style_bg_color(ui_TextAreaAppliancesWarning, lv_color_hex(0xA80000), LV_PART_MAIN | LV_STATE_DEFAULT );
   */
}
