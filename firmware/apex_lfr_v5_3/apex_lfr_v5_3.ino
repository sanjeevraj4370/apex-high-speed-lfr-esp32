/*
 * ======================================================================================
 * APEX PRO COMPETITION LINE FOLLOWER FIRMWARE (v5.3 - ANTI-WOBBLE SPEC)
 * Features        : Fixed 1000Hz Anti-Wobble PID + Center Soft-Zone,
 *                   1-Second Continuous Black Auto-Stop + 6-Pin Manual Stop,
 *                   Post-Calibration Stationary Line-Hold & Disturbance Recovery,
 *                   Active/Passive Buzzer Support (GPIO 23), Battery Icon + %
 * Microcontroller : ESP32 38-Pin (WiFi/BT Disabled)
 * Sensor Array    : ARC8 Curved 8-Channel (Pin 7 Left -> Pin 0 Right)
 * Motor Driver    : TB6612FNG on 6V 1000 RPM N20s + 2S 7.4V LiPo
 * ======================================================================================
 */

#include <WiFi.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>

// Set to 'true' if your buzzer only clicks (Passive Buzzer) instead of beeping
#define PASSIVE_BUZZER false

// ================= OLED CONFIGURATION =================
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// ================= PIN ASSIGNMENTS (UNCHANGED) ========
// ARC8 Sensor: Pin 7 (Far Left) to Pin 0 (Far Right)
const int SENSOR_PINS[8] = {36, 39, 34, 35, 32, 33, 25, 26};

// TB6612FNG Motor Driver Pins
#define PWMA_PIN 18
#define AIN1_PIN 5
#define AIN2_PIN 17
#define PWMB_PIN 19
#define BIN1_PIN 16
#define BIN2_PIN 4

// UI Controls & Indicators
#define BTN_UP      27
#define BTN_SELECT  14
#define BTN_DOWN    13
#define RUN_SWITCH  15
#define ONBOARD_LED 2
#define BUZZER_PIN  23   // Connect Buzzer (+) to GPIO 23, (-) to GND
#define BAT_PIN     0    // 3x 330 Ohm Voltage Divider (3:1 ratio)

// ================= PWM COMPATIBILITY ==================
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  #define INIT_PWM() { ledcAttach(PWMA_PIN, 5000, 8); ledcAttach(PWMB_PIN, 5000, 8); }
  #define SET_PWM_A(v) ledcWrite(PWMA_PIN, v)
  #define SET_PWM_B(v) ledcWrite(PWMB_PIN, v)
#else
  #define INIT_PWM() { ledcSetup(0, 5000, 8); ledcAttachPin(PWMA_PIN, 0); \
                       ledcSetup(1, 5000, 8); ledcAttachPin(PWMB_PIN, 1); }
  #define SET_PWM_A(v) ledcWrite(0, v)
  #define SET_PWM_B(v) ledcWrite(1, v)
#endif

// ================= PROFILES & STRUCTS =================
struct Profile {
  char shortName[8];
  int baseSpeed;
  int maxSpeed;
  int minSpeed;
  int accelStep;
  int gapTime;
  int motorTrim;
  float kp;
  float kd;
  float ki;
};

// Re-balanced Anti-Wobble Defaults for all 3 modes
Profile profiles[3] = {
  {"P1:HYP", 175, 240, -140, 10,  80, 0, 8.5, 38.0, 0.0},
  {"P2:MED", 145, 195, -110,  8,  90, 0, 7.0, 28.0, 0.0},
  {"P3:SLW", 110, 145,  -80,  6, 100, 0, 5.5, 20.0, 0.0}
};

int activeProfile = 0;

// Sensor Calibration Data
int sensorMin[8] = {4095, 4095, 4095, 4095, 4095, 4095, 4095, 4095};
int sensorMax[8] = {0, 0, 0, 0, 0, 0, 0, 0};
const int WEIGHTS[8] = {-3500, -2500, -1500, -500, 500, 1500, 2500, 3500};

// Telemetry & Timing
unsigned long raceStartTime = 0;
unsigned long lastLapTime = 0;
unsigned long bestLapTime = 9999999;
unsigned long lastPidMicros = 0;
unsigned long lastRampTime = 0;
unsigned long blackStopStart = 0;
bool isRacing = false;
bool autoStopped = false;
int currentCruiseSpeed = 0;
int lastError = 0;
float integral = 0;
unsigned long gapStartTime = 0;

// Battery Monitoring
float filteredBatVolt = 7.8;
int batteryPercent = 100;
unsigned long lastBatRead = 0;

// Menu State Machine (5-Item Menu)
enum ScreenState { 
  STATE_HOME, 
  STATE_MENU, 
  STATE_SPEED_SETTINGS, 
  STATE_PID_TUNER, 
  STATE_PROFILE_SELECT
};

ScreenState currentState = STATE_HOME;
int menuCursor = 0;
int subMenuCursor = 0;
bool isEditingParam = false;

const char* mainMenuItems[5] = {
  "1.SPEED SETTINGS",
  "2.PID TUNER",
  "3.CALIBRATION",
  "4.PROFILE SELECT",
  "5.HOME (EXIT)"
};

Preferences prefs;

// ================= FORWARD DECLARATIONS ===============
void beep(int durationMs);
void updateBattery();
void drawBatteryIcon(int x, int y, int pct);
void formatTime(unsigned long ms, char* buffer);
void readSensors(int* normValues, int &linePos, int &activeCount);
void setMotors(int leftSpeed, int rightSpeed);
void brakeMotors();
void saveSettings();
void loadSettings();
void drawHomeScreen(int linePos);
void drawStaticRaceScreen();
void drawAutoStopScreen();
void drawMainMenu();
void drawSpeedSettingsScreen();
void drawPidTunerScreen();
void drawProfileSelectScreen();
void runSmartCalibration();
void autoCenterOnLine();

// ================= BUZZER HELPER ======================
void beep(int durationMs) {
  int safeMs = max(durationMs, 40);
  if (PASSIVE_BUZZER) {
    tone(BUZZER_PIN, 2500, safeMs);
    delay(safeMs);
  } else {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(safeMs);
    digitalWrite(BUZZER_PIN, LOW);
  }
}

// ================= BATTERY % & ICON ===================
void updateBattery() {
  if (millis() - lastBatRead < 300) return;
  lastBatRead = millis();

  float rawVolt = (analogReadMilliVolts(BAT_PIN) / 1000.0) * 3.0;
  filteredBatVolt = (0.85 * filteredBatVolt) + (0.15 * rawVolt);

  int pct = (int)(((filteredBatVolt - 6.60) / (8.40 - 6.60)) * 100.0);
  batteryPercent = constrain(pct, 0, 100);
}

void drawBatteryIcon(int x, int y, int pct) {
  display.drawRect(x, y, 14, 7, SSD1306_WHITE);
  display.fillRect(x + 14, y + 2, 2, 3, SSD1306_WHITE);
  int fillW = map(pct, 0, 100, 0, 10);
  fillW = constrain(fillW, 0, 10);
  if (fillW > 0) {
    display.fillRect(x + 2, y + 2, fillW, 3, SSD1306_WHITE);
  }
}

// ================= SETUP ==============================
void setup() {
  WiFi.mode(WIFI_OFF);
  btStop();

  Serial.begin(115200);
  pinMode(ONBOARD_LED, OUTPUT);
  digitalWrite(ONBOARD_LED, LOW);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  pinMode(BTN_UP, INPUT_PULLUP);
  pinMode(BTN_SELECT, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);
  pinMode(RUN_SWITCH, INPUT_PULLUP);
  pinMode(BAT_PIN, INPUT);

  pinMode(AIN1_PIN, OUTPUT);
  pinMode(AIN2_PIN, OUTPUT);
  pinMode(BIN1_PIN, OUTPUT);
  pinMode(BIN2_PIN, OUTPUT);
  INIT_PWM();
  brakeMotors();

  analogReadResolution(12);
  for (int i = 0; i < 8; i++) pinMode(SENSOR_PINS[i], INPUT);

  filteredBatVolt = (analogReadMilliVolts(BAT_PIN) / 1000.0) * 3.0;
  updateBattery();

  Wire.begin(21, 22);
  Wire.setClock(400000);

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("SSD1306 Failed");
    for (;;);
  }

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
  display.setTextSize(1);
  display.setCursor(22, 25);
  display.println("APEX PRO v5.3");
  display.display();

  beep(90); delay(60); beep(90);
  loadSettings();
  delay(600);
}

// ================= HELPER: FORMAT MIN + SEC ==================
void formatTime(unsigned long ms, char* buffer) {
  if (ms == 9999999 || ms == 0) {
    sprintf(buffer, "00:00.000");
    return;
  }
  unsigned long totalSec = ms / 1000;
  unsigned long minutes = totalSec / 60;
  unsigned long seconds = totalSec % 60;
  unsigned long millisec = ms % 1000;
  sprintf(buffer, "%02lu:%02lu.%03lu", minutes, seconds, millisec);
}

// ================= MAIN LOOP ==========================
void loop() {
  bool armSwitchPressed = (digitalRead(RUN_SWITCH) == LOW);

  // 1. RACE ARM & 3-2-1 "GO!" COUNTDOWN TRIGGER
  if (armSwitchPressed && !isRacing && !autoStopped && currentState == STATE_HOME) {
    const char* countStrings[4] = {"3", "2", "1", "GO!"};
    for (int count = 0; count < 4; count++) {
      display.clearDisplay();
      display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
      display.setTextSize(1);
      display.setCursor(26, 8);
      display.print("RACE STARTING");

      display.setTextSize(3);
      if (count == 3) display.setCursor(40, 28);
      else display.setCursor(55, 28);
      display.print(countStrings[count]);
      display.display();

      digitalWrite(ONBOARD_LED, HIGH);
      beep(count == 3 ? 300 : 140);
      digitalWrite(ONBOARD_LED, LOW);
      delay(count == 3 ? 150 : 750);
    }

    drawStaticRaceScreen();

    isRacing = true;
    autoStopped = false;
    raceStartTime = millis();
    lastPidMicros = micros();
    lastRampTime = millis();
    blackStopStart = 0;
    gapStartTime = 0;
    currentCruiseSpeed = profiles[activeProfile].baseSpeed / 2;
    integral = 0;
    lastError = 0;
    digitalWrite(ONBOARD_LED, HIGH);
  } 

  // 2. MANUAL STOP VIA SELF-LOCKING 6-PIN SWITCH (Saves Lap Time!)
  if (!armSwitchPressed && (isRacing || autoStopped)) {
    if (isRacing) {
      lastLapTime = millis() - raceStartTime;
      if (lastLapTime > 1000 && lastLapTime < bestLapTime) {
        bestLapTime = lastLapTime;
      }
      saveSettings();
      beep(140);
    }
    isRacing = false;
    autoStopped = false;
    brakeMotors();
    digitalWrite(ONBOARD_LED, LOW);
    currentState = STATE_HOME;
    delay(200);
  }

  // 3. AUTO-STOPPED SCREEN (Waiting for user to release 6-pin switch)
  if (autoStopped) {
    drawAutoStopScreen();
    return;
  }

  // 4. FIXED 1,000 Hz ANTI-WOBBLE PID RACE LOOP
  if (isRacing) {
    // Run PID at exact 1000 us (1ms) intervals for clean, wobble-free derivative
    if (micros() - lastPidMicros < 1000) return;
    lastPidMicros = micros();

    int normValues[8];
    int linePos = 0;
    int activeCount = 0;
    readSensors(normValues, linePos, activeCount);

    // 1-SECOND CONTINUOUS BLACK AUTO-STOP
    if (activeCount >= 6) {
      if (blackStopStart == 0) blackStopStart = millis();
      if (millis() - blackStopStart >= 1000) {
        brakeMotors();
        isRacing = false;
        autoStopped = true;
        lastLapTime = millis() - raceStartTime;
        if (lastLapTime > 1000 && lastLapTime < bestLapTime) {
          bestLapTime = lastLapTime;
        }
        saveSettings();
        for (int i = 0; i < 3; i++) {
          digitalWrite(ONBOARD_LED, HIGH);
          beep(100);
          digitalWrite(ONBOARD_LED, LOW);
          delay(70);
        }
        return;
      }
    } else {
      blackStopStart = 0;
    }

    // SMART LINE-LOSS / L-BEND RECOVERY
    if (activeCount == 0) {
      if (abs(lastError) > 1400) {
        int pivotFwd = profiles[activeProfile].baseSpeed;
        int pivotRev = profiles[activeProfile].minSpeed;
        if (lastError < 0) setMotors(pivotRev, pivotFwd);
        else setMotors(pivotFwd, pivotRev);
        return;
      } else {
        if (gapStartTime == 0) gapStartTime = millis();
        if (millis() - gapStartTime < (unsigned long)profiles[activeProfile].gapTime) {
          setMotors(profiles[activeProfile].baseSpeed, profiles[activeProfile].baseSpeed);
          return;
        }
      }
    } else {
      gapStartTime = 0;
    }

    // ANTI-WOBBLE PROPORTIONAL PID STEERING
    int error = linePos;
    integral += error;
    integral = constrain(integral, -10000, 10000);
    float derivative = error - lastError;
    lastError = error;

    // Soft-zone near dead-center prevents straight-line wobble
    float effectiveKp = profiles[activeProfile].kp;
    if (abs(error) < 150) effectiveKp *= 0.4;

    float correction = ((effectiveKp * error) + 
                        (profiles[activeProfile].kd * derivative) + 
                        (profiles[activeProfile].ki * integral)) / 100.0;

    // Smooth Acceleration Ramp
    int targetCruise = (abs(error) < 300) ? profiles[activeProfile].maxSpeed : profiles[activeProfile].baseSpeed;
    if (millis() - lastRampTime >= 3) {
      lastRampTime = millis();
      int step = profiles[activeProfile].accelStep;
      if (currentCruiseSpeed < targetCruise) {
        currentCruiseSpeed = min(targetCruise, currentCruiseSpeed + step);
      } else if (currentCruiseSpeed > targetCruise) {
        currentCruiseSpeed = max(targetCruise, currentCruiseSpeed - (step * 2));
      }
    }

    int minSpd = profiles[activeProfile].minSpeed;
    int leftMotorSpeed  = constrain(currentCruiseSpeed + (int)correction + profiles[activeProfile].motorTrim, minSpd, 255);
    int rightMotorSpeed = constrain(currentCruiseSpeed - (int)correction - profiles[activeProfile].motorTrim, minSpd, 255);
    setMotors(leftMotorSpeed, rightMotorSpeed);
    return;
  }

  // 5. PIT / MENU INTERFACE (WHEN STOPPED)
  updateBattery();

  int normValues[8];
  int linePos = 0;
  int activeCount = 0;
  readSensors(normValues, linePos, activeCount);

  switch (currentState) {
    case STATE_HOME:
      drawHomeScreen(linePos);
      if (digitalRead(BTN_UP) == LOW && digitalRead(BTN_DOWN) == LOW) {
        delay(1500);
        if (digitalRead(BTN_UP) == LOW && digitalRead(BTN_DOWN) == LOW) {
          bestLapTime = 9999999;
          lastLapTime = 0;
          saveSettings();
          beep(150);
        }
      }
      if (digitalRead(BTN_SELECT) == LOW) {
        beep(40);
        delay(180);
        currentState = STATE_MENU;
        menuCursor = 0;
      }
      break;

    case STATE_MENU:
      drawMainMenu();
      if (digitalRead(BTN_UP) == LOW) {
        beep(40); delay(150);
        menuCursor = (menuCursor > 0) ? menuCursor - 1 : 4;
      }
      if (digitalRead(BTN_DOWN) == LOW) {
        beep(40); delay(150);
        menuCursor = (menuCursor < 4) ? menuCursor + 1 : 0;
      }
      if (digitalRead(BTN_SELECT) == LOW) {
        beep(50); delay(180);
        if (menuCursor == 0)      { currentState = STATE_SPEED_SETTINGS; subMenuCursor = 0; isEditingParam = false; }
        else if (menuCursor == 1) { currentState = STATE_PID_TUNER;      subMenuCursor = 0; isEditingParam = false; }
        else if (menuCursor == 2) { runSmartCalibration(); }
        else if (menuCursor == 3) { currentState = STATE_PROFILE_SELECT; subMenuCursor = activeProfile; }
        else if (menuCursor == 4) { currentState = STATE_HOME; }
      }
      break;

    case STATE_SPEED_SETTINGS:
      drawSpeedSettingsScreen();
      break;

    case STATE_PID_TUNER:
      drawPidTunerScreen();
      break;

    case STATE_PROFILE_SELECT:
      drawProfileSelectScreen();
      break;

    default:
      currentState = STATE_HOME;
      break;
  }
}

// ================= MOTOR DRIVE ROUTINE ================
void setMotors(int leftSpeed, int rightSpeed) {
  leftSpeed = constrain(leftSpeed, -255, 255);
  rightSpeed = constrain(rightSpeed, -255, 255);

  if (leftSpeed >= 0) {
    digitalWrite(AIN1_PIN, HIGH);
    digitalWrite(AIN2_PIN, LOW);
    SET_PWM_A(leftSpeed);
  } else {
    digitalWrite(AIN1_PIN, LOW);
    digitalWrite(AIN2_PIN, HIGH);
    SET_PWM_A(-leftSpeed);
  }

  if (rightSpeed >= 0) {
    digitalWrite(BIN1_PIN, HIGH);
    digitalWrite(BIN2_PIN, LOW);
    SET_PWM_B(rightSpeed);
  } else {
    digitalWrite(BIN1_PIN, LOW);
    digitalWrite(BIN2_PIN, HIGH);
    SET_PWM_B(-rightSpeed);
  }
}

void brakeMotors() {
  digitalWrite(AIN1_PIN, HIGH);
  digitalWrite(AIN2_PIN, HIGH);
  digitalWrite(BIN1_PIN, HIGH);
  digitalWrite(BIN2_PIN, HIGH);
  SET_PWM_A(0);
  SET_PWM_B(0);
}

// ================= SENSOR NORMALIZATION ================
void readSensors(int* normValues, int &linePos, int &activeCount) {
  long weightedSum = 0;
  long totalValue = 0;
  activeCount = 0;

  for (int i = 0; i < 8; i++) {
    int raw = analogRead(SENSOR_PINS[i]);
    int norm = map(raw, sensorMin[i], sensorMax[i], 0, 1000);
    norm = constrain(norm, 0, 1000);
    normValues[i] = norm;

    if (norm > 450) {
      activeCount++;
      weightedSum += (long)norm * WEIGHTS[i];
      totalValue += norm;
    }
  }

  if (totalValue > 0) linePos = weightedSum / totalValue;
  else linePos = lastError;
}

// ================= SCREEN 1: HOME SCREEN (BATTERY ICON + 100%) ====================
void drawHomeScreen(int linePos) {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);

  display.setTextSize(1);
  display.setCursor(0, 1);
  display.print(profiles[activeProfile].shortName);

  display.drawRect(40, 0, 38, 8, SSD1306_WHITE);
  display.drawLine(59, 0, 59, 8, SSD1306_WHITE);
  int cursorX = map(linePos, -3500, 3500, 42, 76);
  cursorX = constrain(cursorX, 42, 76);
  display.fillCircle(cursorX, 4, 2, SSD1306_WHITE);

  if (filteredBatVolt < 3.0) {
    drawBatteryIcon(83, 1, 100);
    display.setCursor(104, 1);
    display.print("USB");
  } else {
    drawBatteryIcon(83, 1, batteryPercent);
    display.setCursor(102, 1);
    display.printf("%3d%%", batteryPercent);
  }

  display.drawLine(0, 11, 128, 11, SSD1306_WHITE);

  display.setCursor(15, 15);
  display.print("LAST LAP TIME:");
  display.setTextSize(2);
  display.setCursor(10, 26);
  char timeBuf[16];
  formatTime(lastLapTime, timeBuf);
  display.print(timeBuf);

  display.drawLine(0, 46, 128, 46, SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 52);
  char bestBuf[16];
  formatTime(bestLapTime, bestBuf);
  display.printf("BEST:%s", bestBuf);

  display.setCursor(92, 52);
  display.print("[MENU]");

  display.display();
}

// ================= SCREEN 2: ZERO-DELAY STATIC RACE COCKPIT ====================
void drawStaticRaceScreen() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);

  display.setTextSize(1);
  display.setCursor(0, 2);
  display.print(profiles[activeProfile].shortName);
  display.setCursor(74, 2);
  display.print("1000Hz PID");
  display.drawLine(0, 13, 128, 13, SSD1306_WHITE);

  display.setTextSize(2);
  display.setCursor(18, 24);
  display.print("RACING!");

  display.setTextSize(1);
  display.setCursor(10, 50);
  display.print("RELEASE SW TO STOP");
  display.display();
}

// ================= SCREEN 3: 1-SEC BLACK AUTO-STOP SCREEN ====================
void drawAutoStopScreen() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);

  display.setTextSize(1);
  display.setCursor(10, 2);
  display.print("AUTO STOPPED (1s BLK)");
  display.drawLine(0, 13, 128, 13, SSD1306_WHITE);

  display.setCursor(22, 18);
  display.print("LAP TIME:");
  display.setTextSize(2);
  display.setCursor(10, 29);
  char timeBuf[16];
  formatTime(lastLapTime, timeBuf);
  display.print(timeBuf);

  display.drawLine(0, 48, 128, 48, SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(4, 53);
  display.print("RELEASE SWITCH TO EXIT");
  display.display();
}

// ================= SMART CALIBRATION + STATIONARY LINE-HOLD RECOVERY TEST ====================
void runSmartCalibration() {
  for (int i = 0; i < 8; i++) {
    sensorMin[i] = 4095;
    sensorMax[i] = 0;
  }

  unsigned long calibStart = millis();
  const unsigned long CALIB_DURATION = 10000;

  while (millis() - calibStart < CALIB_DURATION) {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
    display.setTextSize(1);
    display.setCursor(2, 0);
    display.print("SLOW SWEEP L <--> R");

    digitalWrite(ONBOARD_LED, (millis() % 200 < 100));
    int sensorsReady = 0;

    for (int i = 0; i < 8; i++) {
      int raw = analogRead(SENSOR_PINS[i]);
      if (raw < sensorMin[i]) sensorMin[i] = raw;
      if (raw > sensorMax[i]) sensorMax[i] = raw;

      bool isQualified = ((sensorMax[i] - sensorMin[i]) > 1000);
      if (isQualified) sensorsReady++;

      display.setCursor(12 + (i * 13), 10);
      display.print(isQualified ? "+" : "-");

      int barH = map(raw, 0, 4095, 0, 22);
      display.fillRect(10 + (i * 13), 42 - barH, 8, barH, SSD1306_WHITE);
      display.drawRect(10 + (i * 13), 20, 8, 22, SSD1306_WHITE);
    }

    int progressW = map(millis() - calibStart, 0, CALIB_DURATION, 0, 120);
    display.drawRect(4, 46, 120, 6, SSD1306_WHITE);
    display.fillRect(4, 46, progressW, 6, SSD1306_WHITE);

    display.setCursor(2, 55);
    display.printf("READY:[%d/8] [SEL:LOCK]", sensorsReady);
    display.display();

    if (sensorsReady == 8) {
      delay(300);
      break;
    }
    if (digitalRead(BTN_SELECT) == LOW) {
      beep(40); delay(200);
      break;
    }
    delay(20);
  }

  saveSettings();
  digitalWrite(ONBOARD_LED, HIGH); beep(100); digitalWrite(ONBOARD_LED, LOW); delay(80);
  digitalWrite(ONBOARD_LED, HIGH); beep(100); digitalWrite(ONBOARD_LED, LOW);

  // STATIONARY LINE-HOLD & DISTURBANCE RECOVERY MODE (Does NOT drive forward!)
  unsigned long lastHoldOled = 0;
  int holdLastErr = 0;

  while (true) {
    int normValues[8];
    int linePos = 0;
    int activeCount = 0;
    readSensors(normValues, linePos, activeCount);

    bool swPressed = (digitalRead(RUN_SWITCH) == LOW);

    if (swPressed) {
      // Active Stationary Line-Hold (baseSpeed = 0):
      // Catches the line and snaps back straight if disturbed by hand!
      digitalWrite(ONBOARD_LED, HIGH);
      if (activeCount == 0) {
        int recSpd = 95;
        if (holdLastErr < 0) setMotors(-recSpd, recSpd);
        else setMotors(recSpd, -recSpd);
      } else {
        int err = linePos;
        int deriv = err - holdLastErr;
        holdLastErr = err;
        if (abs(err) < 80) {
          brakeMotors(); // Locked dead-straight!
        } else {
          float corr = ((6.0 * err) + (18.0 * deriv)) / 100.0;
          int turn = constrain((int)corr, -135, 135);
          setMotors(turn, -turn);
        }
      }
    } else {
      brakeMotors();
      digitalWrite(ONBOARD_LED, LOW);
    }

    // Update OLED every 80ms so hold-recovery stays super responsive
    if (millis() - lastHoldOled >= 80) {
      lastHoldOled = millis();
      display.clearDisplay();
      display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
      display.setTextSize(1);
      display.setCursor(4, 0);
      display.print(swPressed ? "LINE HOLD ACTIVE!" : "CALIBRATED & SAVED!");

      for (int i = 0; i < 8; i++) {
        int barH = map(normValues[i], 0, 1000, 0, 24);
        barH = constrain(barH, 0, 24);
        display.fillRect(10 + (i * 13), 36 - barH, 8, barH, SSD1306_WHITE);
        display.drawRect(10 + (i * 13), 12, 8, 24, SSD1306_WHITE);
      }

      display.setCursor(4, 41);
      display.printf("ERR:%+5d | SW:%s", linePos, swPressed ? "HOLD" : "OFF");
      display.setCursor(2, 53);
      display.print("SW:HOLD | SEL:GO HOME");
      display.display();
    }

    if (digitalRead(BTN_SELECT) == LOW) {
      brakeMotors();
      digitalWrite(ONBOARD_LED, LOW);
      beep(45); delay(200);
      break;
    }
    delay(2);
  }

  currentState = STATE_HOME;
}

// ================= MAIN MENU (5 ITEMS) ====================
void drawMainMenu() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
  display.setTextSize(1);
  display.setCursor(24, 0);
  display.print("== MAIN MENU ==");

  for (int i = 0; i < 5; i++) {
    int y = 13 + (i * 10);
    if (i == menuCursor) {
      display.fillRect(0, y - 1, 128, 10, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    } else {
      display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
    }
    display.setCursor(4, y);
    display.print(mainMenuItems[i]);
  }
  display.display();
}

// ================= SPEED SETTINGS (6 TUNABLE PARAMS + SCROLLING) ====================
void drawSpeedSettingsScreen() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
  display.setTextSize(1);
  display.setCursor(2, 0);
  display.printf("SPEED [%s]", profiles[activeProfile].shortName);

  const char* labels[8] = {
    "BaseSpeed", "MaxSpeed", "MinSpeed", "AccelStep", "GapTime", "MotorTrim",
    "< BACK TO MENU", "<< HOME SCREEN"
  };

  int vals[6] = {
    profiles[activeProfile].baseSpeed,
    profiles[activeProfile].maxSpeed,
    profiles[activeProfile].minSpeed,
    profiles[activeProfile].accelStep,
    profiles[activeProfile].gapTime,
    profiles[activeProfile].motorTrim
  };

  int startIdx = 0;
  if (subMenuCursor >= 5) startIdx = subMenuCursor - 4;

  for (int row = 0; row < 5; row++) {
    int idx = startIdx + row;
    int y = 12 + (row * 10);
    bool isSelected = (idx == subMenuCursor);

    if (isSelected) {
      display.fillRect(0, y - 1, 128, 10, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    } else {
      display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
    }

    display.setCursor(4, y);
    if (idx < 6) {
      if (isSelected && isEditingParam) display.printf("> %-9s:[<%3d>]", labels[idx], vals[idx]);
      else display.printf("  %-9s: %4d", labels[idx], vals[idx]);
    } else {
      display.printf("  %s", labels[idx]);
    }
  }
  display.display();

  if (!isEditingParam) {
    if (digitalRead(BTN_UP) == LOW)   { beep(40); delay(140); subMenuCursor = (subMenuCursor > 0) ? subMenuCursor - 1 : 7; }
    if (digitalRead(BTN_DOWN) == LOW) { beep(40); delay(140); subMenuCursor = (subMenuCursor < 7) ? subMenuCursor + 1 : 0; }
    if (digitalRead(BTN_SELECT) == LOW) {
      beep(50); delay(180);
      if (subMenuCursor < 6) isEditingParam = true;
      else if (subMenuCursor == 6) currentState = STATE_MENU;
      else if (subMenuCursor == 7) currentState = STATE_HOME;
    }
  } else {
    int step = 5;
    if (subMenuCursor == 3 || subMenuCursor == 5) step = 1;
    if (subMenuCursor == 4) step = 10;

    if (digitalRead(BTN_UP) == LOW) {
      beep(40); delay(110);
      if (subMenuCursor == 0) profiles[activeProfile].baseSpeed = constrain(profiles[activeProfile].baseSpeed + step, 50, 255);
      else if (subMenuCursor == 1) profiles[activeProfile].maxSpeed = constrain(profiles[activeProfile].maxSpeed + step, 50, 255);
      else if (subMenuCursor == 2) profiles[activeProfile].minSpeed = constrain(profiles[activeProfile].minSpeed + step, -200, 100);
      else if (subMenuCursor == 3) profiles[activeProfile].accelStep = constrain(profiles[activeProfile].accelStep + step, 1, 25);
      else if (subMenuCursor == 4) profiles[activeProfile].gapTime = constrain(profiles[activeProfile].gapTime + step, 20, 250);
      else if (subMenuCursor == 5) profiles[activeProfile].motorTrim = constrain(profiles[activeProfile].motorTrim + step, -20, 20);
    }
    if (digitalRead(BTN_DOWN) == LOW) {
      beep(40); delay(110);
      if (subMenuCursor == 0) profiles[activeProfile].baseSpeed = constrain(profiles[activeProfile].baseSpeed - step, 50, 255);
      else if (subMenuCursor == 1) profiles[activeProfile].maxSpeed = constrain(profiles[activeProfile].maxSpeed - step, 50, 255);
      else if (subMenuCursor == 2) profiles[activeProfile].minSpeed = constrain(profiles[activeProfile].minSpeed - step, -200, 100);
      else if (subMenuCursor == 3) profiles[activeProfile].accelStep = constrain(profiles[activeProfile].accelStep - step, 1, 25);
      else if (subMenuCursor == 4) profiles[activeProfile].gapTime = constrain(profiles[activeProfile].gapTime - step, 20, 250);
      else if (subMenuCursor == 5) profiles[activeProfile].motorTrim = constrain(profiles[activeProfile].motorTrim - step, -20, 20);
    }
    if (digitalRead(BTN_SELECT) == LOW) {
      beep(55); delay(180);
      isEditingParam = false;
      saveSettings();
    }
  }
}

// ================= PID TUNER ====================
void drawPidTunerScreen() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
  display.setTextSize(1);
  display.setCursor(2, 0);
  display.printf("PID [%s]", profiles[activeProfile].shortName);

  const char* labels[5] = {"Kp", "Kd", "Ki", "< BACK TO MENU", "<< HOME SCREEN"};
  float vals[3] = {profiles[activeProfile].kp, profiles[activeProfile].kd, profiles[activeProfile].ki};

  for (int i = 0; i < 5; i++) {
    int y = 13 + (i * 10);
    bool isSelected = (i == subMenuCursor);

    if (isSelected) {
      display.fillRect(0, y - 1, 128, 10, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    } else {
      display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
    }

    display.setCursor(4, y);
    if (i < 3) {
      if (isSelected && isEditingParam) display.printf("> %-4s:[<%0.2f>]", labels[i], vals[i]);
      else display.printf("  %-4s:  %0.2f", labels[i], vals[i]);
    } else {
      display.printf("  %s", labels[i]);
    }
  }
  display.display();

  if (!isEditingParam) {
    if (digitalRead(BTN_UP) == LOW)   { beep(40); delay(140); subMenuCursor = (subMenuCursor > 0) ? subMenuCursor - 1 : 4; }
    if (digitalRead(BTN_DOWN) == LOW) { beep(40); delay(140); subMenuCursor = (subMenuCursor < 4) ? subMenuCursor + 1 : 0; }
    if (digitalRead(BTN_SELECT) == LOW) {
      beep(50); delay(180);
      if (subMenuCursor < 3) isEditingParam = true;
      else if (subMenuCursor == 3) currentState = STATE_MENU;
      else if (subMenuCursor == 4) currentState = STATE_HOME;
    }
  } else {
    float step = (subMenuCursor == 2) ? 0.05 : 0.5;
    if (digitalRead(BTN_UP) == LOW) {
      beep(40); delay(110);
      if (subMenuCursor == 0) profiles[activeProfile].kp += step;
      else if (subMenuCursor == 1) profiles[activeProfile].kd += step;
      else if (subMenuCursor == 2) profiles[activeProfile].ki += step;
    }
    if (digitalRead(BTN_DOWN) == LOW) {
      beep(40); delay(110);
      if (subMenuCursor == 0) profiles[activeProfile].kp = max(0.0f, profiles[activeProfile].kp - step);
      else if (subMenuCursor == 1) profiles[activeProfile].kd = max(0.0f, profiles[activeProfile].kd - step);
      else if (subMenuCursor == 2) profiles[activeProfile].ki = max(0.0f, profiles[activeProfile].ki - step);
    }
    if (digitalRead(BTN_SELECT) == LOW) {
      beep(55); delay(180);
      isEditingParam = false;
      saveSettings();
    }
  }
}

// ================= PROFILE SELECT ====================
void drawProfileSelectScreen() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
  display.setTextSize(1);
  display.setCursor(18, 0);
  display.print("== SELECT PROFILE ==");

  const char* pNames[5] = {
    "P1: HYPER (RACE)", 
    "P2: MEDIUM (SAFE)", 
    "P3: SLOW (TEST)", 
    "< BACK TO MENU", 
    "<< HOME SCREEN"
  };

  for (int i = 0; i < 5; i++) {
    int y = 13 + (i * 10);
    bool isSelected = (i == subMenuCursor);

    if (isSelected) {
      display.fillRect(0, y - 1, 128, 10, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    } else {
      display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
    }

    display.setCursor(4, y);
    if (i < 3) {
      char mark = (activeProfile == i) ? '*' : ' ';
      display.printf("[%c] %s", mark, pNames[i]);
    } else {
      display.printf("    %s", pNames[i]);
    }
  }
  display.display();

  if (digitalRead(BTN_UP) == LOW)   { beep(40); delay(140); subMenuCursor = (subMenuCursor > 0) ? subMenuCursor - 1 : 4; }
  if (digitalRead(BTN_DOWN) == LOW) { beep(40); delay(140); subMenuCursor = (subMenuCursor < 4) ? subMenuCursor + 1 : 0; }
  if (digitalRead(BTN_SELECT) == LOW) {
    beep(50); delay(180);
    if (subMenuCursor < 3) {
      activeProfile = subMenuCursor;
      saveSettings();
    } else if (subMenuCursor == 3) {
      currentState = STATE_MENU;
    } else if (subMenuCursor == 4) {
      currentState = STATE_HOME;
    }
  }
}

// ================= PERMANENT STORAGE ==================
void saveSettings() {
  prefs.begin("apex_lfr53", false);
  prefs.putInt("profile", activeProfile);
  prefs.putULong("bestLap", bestLapTime);
  
  for (int p = 0; p < 3; p++) {
    char key[16];
    sprintf(key, "p%d_base", p); prefs.putInt(key, profiles[p].baseSpeed);
    sprintf(key, "p%d_max", p);  prefs.putInt(key, profiles[p].maxSpeed);
    sprintf(key, "p%d_min", p);  prefs.putInt(key, profiles[p].minSpeed);
    sprintf(key, "p%d_acc", p);  prefs.putInt(key, profiles[p].accelStep);
    sprintf(key, "p%d_gap", p);  prefs.putInt(key, profiles[p].gapTime);
    sprintf(key, "p%d_trm", p);  prefs.putInt(key, profiles[p].motorTrim);
    sprintf(key, "p%d_kp", p);   prefs.putFloat(key, profiles[p].kp);
    sprintf(key, "p%d_kd", p);   prefs.putFloat(key, profiles[p].kd);
    sprintf(key, "p%d_ki", p);   prefs.putFloat(key, profiles[p].ki);
  }

  for (int s = 0; s < 8; s++) {
    char kMin[16], kMax[16];
    sprintf(kMin, "s%d_min", s); prefs.putInt(kMin, sensorMin[s]);
    sprintf(kMax, "s%d_max", s); prefs.putInt(kMax, sensorMax[s]);
  }
  prefs.end();
}

void loadSettings() {
  prefs.begin("apex_lfr53", true);
  activeProfile = prefs.getInt("profile", 0);
  bestLapTime = prefs.getULong("bestLap", 9999999);

  for (int p = 0; p < 3; p++) {
    char key[16];
    sprintf(key, "p%d_base", p); profiles[p].baseSpeed = prefs.getInt(key, profiles[p].baseSpeed);
    sprintf(key, "p%d_max", p);  profiles[p].maxSpeed  = prefs.getInt(key, profiles[p].maxSpeed);
    sprintf(key, "p%d_min", p);  profiles[p].minSpeed  = prefs.getInt(key, profiles[p].minSpeed);
    sprintf(key, "p%d_acc", p);  profiles[p].accelStep = prefs.getInt(key, profiles[p].accelStep);
    sprintf(key, "p%d_gap", p);  profiles[p].gapTime   = prefs.getInt(key, profiles[p].gapTime);
    sprintf(key, "p%d_trm", p);  profiles[p].motorTrim = prefs.getInt(key, profiles[p].motorTrim);
    sprintf(key, "p%d_kp", p);   profiles[p].kp        = prefs.getFloat(key, profiles[p].kp);
    sprintf(key, "p%d_kd", p);   profiles[p].kd        = prefs.getFloat(key, profiles[p].kd);
    sprintf(key, "p%d_ki", p);   profiles[p].ki        = prefs.getFloat(key, profiles[p].ki);
  }

  for (int s = 0; s < 8; s++) {
    char kMin[16], kMax[16];
    sprintf(kMin, "s%d_min", s); sensorMin[s] = prefs.getInt(kMin, 500);
    sprintf(kMax, "s%d_max", s); sensorMax[s] = prefs.getInt(kMax, 3500);
  }
  prefs.end();
}