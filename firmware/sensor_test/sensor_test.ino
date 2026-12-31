/*
 * 8-Channel IR Sensor Array Diagnostic Tool for ESP32 (38-Pin)
 * 
 * Features:
 *  - Real-time ASCII status visualizer
 *  - Individual channel toggle test (verifies both HIGH & LOW states)
 *  - Weighted line position tracking
 */

// Define Pin Connections
const int PIN_IR_EN = 23;  // Set to -1 if IR pin is connected directly to 3V3
const int SENSOR_PINS[8] = {13, 14, 27, 26, 25, 33, 32, 4}; // D1 to D8

// Diagnostic tracking: checks if each sensor has seen both 0 and 1
bool sawLow[8]  = {false};
bool sawHigh[8] = {false};
bool allTested  = false;

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("\n==============================================");
  Serial.println("   8-CHANNEL IR SENSOR ARRAY DIAGNOSTIC TOOL   ");
  Serial.println("==============================================");

  // Enable IR emitters
  if (PIN_IR_EN >= 0) {
    pinMode(PIN_IR_EN, OUTPUT);
    digitalWrite(PIN_IR_EN, HIGH);
    Serial.println("[INFO] IR Emitters enabled via GPIO 23.");
  }

  // Initialize sensor input pins
  for (int i = 0; i < 8; i++) {
    pinMode(SENSOR_PINS[i], INPUT);
  }

  Serial.println("\nInstructions:");
  Serial.println("1. Wave your hand or white paper ~1 cm above each sensor.");
  Serial.println("2. The diagnostic will verify that all 8 channels switch states.");
  Serial.println("-----------------------------------------------------------\n");
  delay(1500);
}

void loop() {
  uint8_t rawValues[8];
  int activeCount = 0;
  float weightedSum = 0;

  // Read all 8 channels
  for (int i = 0; i < 8; i++) {
    rawValues[i] = digitalRead(SENSOR_PINS[i]);

    // Record state transitions for diagnostics
    if (rawValues[i] == LOW)  sawLow[i] = true;
    if (rawValues[i] == HIGH) sawHigh[i] = true;

    // Typically, HIGH (or LOW depending on surface/module) indicates reflection
    if (rawValues[i] == HIGH) {
      activeCount++;
      weightedSum += (i - 3.5); // Center is 0 (-3.5 to +3.5)
    }
  }

  // --- Display Real-time Visualizer ---
  Serial.print("Sensors: [ ");
  for (int i = 0; i < 8; i++) {
    if (rawValues[i] == HIGH) {
      Serial.print("■ "); // Active / High
    } else {
      Serial.print(". "); // Inactive / Low
    }
  }
  Serial.print("]  |  Raw: ");
  for (int i = 0; i < 8; i++) {
    Serial.print(rawValues[i]);
  }

  // Calculated line position if any sensor detects the line
  if (activeCount > 0) {
    float position = weightedSum / activeCount;
    Serial.printf("  |  Pos: %+.2f", position);
  } else {
    Serial.print("  |  Pos:  LOST ");
  }

  // --- Diagnostic Verification Progress ---
  int verifiedCount = 0;
  for (int i = 0; i < 8; i++) {
    if (sawLow[i] && sawHigh[i]) {
      verifiedCount++;
    }
  }

  Serial.printf("  |  Health: %d/8 OK", verifiedCount);

  // Trigger celebration once when all 8 sensors pass
  if (!allTested && verifiedCount == 8) {
    allTested = true;
    Serial.println("\n\n>>> SUCCESS: ALL 8 SENSORS VERIFIED AND WORKING 100%! <<<\n");
  } else {
    Serial.println();
  }

  delay(150); // Refresh interval (~6.6 Hz)
}