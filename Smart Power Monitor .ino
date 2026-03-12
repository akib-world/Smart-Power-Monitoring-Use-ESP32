#include <WiFi.h>
#include <WebServer.h>
#include <SPIFFS.h>
#include <ArduinoJson.h>

// Pin Definitions
#define RELAY_PIN 14
#define ACS712_PIN 34

// ACS712 Calibration
const float VREF = 3.3;
const float SENSITIVITY = 0.066;  // 66mV/A for ACS712 20A module
const float ADC_SCALE = 4095.0;
float zeroCurrentVoltage = 0.0;
const float voltage = 220.0;

// Web Server
WebServer server(80);

// Variables
float current = 0.0;
float power = 0.0;
bool relayState = false;
unsigned long startMillis = 0;
String selectedAppliance = "Unknown";

// Appliance Management
const int MAX_CUSTOM_APPLIANCES = 20;
String customAppliances[MAX_CUSTOM_APPLIANCES];
int customApplianceCount = 0;
int applianceIndex = 0;

// Default appliances
String defaultAppliances[10] = {
  "LED Light",
  "Fan",
  "TV",
  "Refrigerator",
  "Air Conditioner",
  "Washing Machine",
  "Computer",
  "Charger",
  "Iron",
  "Microwave"
};

// Calibration
bool isCalibrated = false;
float calibrationOffset = 0.0;

// Logging
unsigned long lastLogTime = 0;
const long logInterval = 60000;
int logCounter = 0;

void setup() {
  Serial.begin(115200);
  delay(1000);
  
  Serial.println("\n\n=== ESP32 Power Monitor ===\n");
  
  // Initialize pins
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH); // Relay OFF initially
  pinMode(ACS712_PIN, INPUT);
  
  Serial.println("Pins initialized");
  
  // Initialize SPIFFS
  if (!SPIFFS.begin(true)) {
    Serial.println("ERROR: SPIFFS initialization failed!");
  } else {
    Serial.println("SPIFFS initialized successfully");
  }
  
  // Load custom appliances from file
  loadCustomAppliances();
  
  // Create log file with header
  if (!SPIFFS.exists("/datalog.csv")) {
    File file = SPIFFS.open("/datalog.csv", FILE_WRITE);
    if (file) {
      file.println("ReadingNo,DateTime,Current(A),Voltage(V),Power(W),RelayState,Appliance");
      file.close();
      Serial.println("Created new log file");
    }
  } else {
    Serial.println("Log file exists");
  }
  
  // Calibrate ACS712
  calibrateACS712();
  
  // Start time
  startMillis = millis();
  
  // Create Access Point
  WiFi.softAP("ESP32_Power_Monitor", "12345678");
  Serial.println("\nAccess Point started");
  Serial.print("SSID: ESP32_Power_Monitor");
  Serial.print(" | Password: 12345678");
  Serial.print("\nIP Address: ");
  Serial.println(WiFi.softAPIP());
  
  // Setup server routes
  setupServerRoutes();
  
  Serial.println("\nHTTP server started");
  Serial.println("Open browser and go to: 192.168.4.1");
  Serial.println("=====================================\n");
  
  lastLogTime = millis();
}

void loop() {
  server.handleClient();
  
  // Read current every 500ms
  static unsigned long lastRead = 0;
  if (millis() - lastRead >= 500) {
    current = readCurrent();
    power = current * voltage;
    lastRead = millis();
  }
  
  // Debug print every 5 seconds
  static unsigned long lastPrint = 0;
  if (millis() - lastPrint >= 5000) {
    Serial.print("Current: ");
    Serial.print(current, 3);
    Serial.print(" A | Power: ");
    Serial.print(power, 2);
    Serial.print(" W | Relay: ");
    Serial.print(relayState ? "ON" : "OFF");
    Serial.print(" | Appliance: ");
    Serial.println(selectedAppliance);
    lastPrint = millis();
  }
  
  // Auto-log data every minute
  if (millis() - lastLogTime >= logInterval) {
    logData();
    lastLogTime = millis();
  }
}

void calibrateACS712() {
  Serial.println("\n=== Advanced Calibration ===");
  Serial.println("Step 1: Disconnect ALL loads from ACS712...");
  Serial.println("Waiting 5 seconds for stabilization...");
  delay(5000);
  
  // Advanced calibration with multiple stages
  float sumVoltage = 0;
  int samples = 2000;
  
  Serial.println("Calibrating zero point...");
  for (int i = 0; i < samples; i++) {
    int adc = analogRead(ACS712_PIN);
    sumVoltage += (adc / ADC_SCALE) * VREF;
    delay(1);
    
    // Progress indicator
    if (i % 200 == 0) {
      Serial.print(".");
    }
  }
  
  zeroCurrentVoltage = sumVoltage / samples;
  
  // Additional precision calibration
  float minVoltage = 3.3;
  float maxVoltage = 0;
  for (int i = 0; i < 100; i++) {
    int adc = analogRead(ACS712_PIN);
    float voltage = (adc / ADC_SCALE) * VREF;
    if (voltage < minVoltage) minVoltage = voltage;
    if (voltage > maxVoltage) maxVoltage = voltage;
    delay(2);
  }
  
  Serial.println("\nCalibration Results:");
  Serial.print("Zero Voltage: ");
  Serial.print(zeroCurrentVoltage, 4);
  Serial.println(" V");
  Serial.print("Voltage Range: ");
  Serial.print(minVoltage, 4);
  Serial.print(" - ");
  Serial.print(maxVoltage, 4);
  Serial.println(" V");
  Serial.print("Noise Level: ");
  Serial.print(maxVoltage - minVoltage, 4);
  Serial.println(" V");
  
  // Calculate calibration offset
  calibrationOffset = zeroCurrentVoltage - (VREF / 2);
  Serial.print("Calibration Offset: ");
  Serial.print(calibrationOffset, 4);
  Serial.println(" V");
  
  isCalibrated = true;
  Serial.println("Calibration complete!");
  Serial.println("=========================\n");
  
  // Test calibration
  Serial.println("Testing calibration (10 samples):");
  for (int i = 0; i < 10; i++) {
    float testCurrent = readCurrent();
    Serial.print("Sample ");
    Serial.print(i + 1);
    Serial.print(": ");
    Serial.print(testCurrent, 3);
    Serial.println(" A");
    delay(200);
  }
}

float readCurrent() {
  // Read multiple samples with oversampling
  const int sampleCount = 200;
  float samples[sampleCount];
  
  // Collect samples
  for (int i = 0; i < sampleCount; i++) {
    int adc = analogRead(ACS712_PIN);
    float adcVoltage = (adc / ADC_SCALE) * VREF;
    
    // Apply calibration
    adcVoltage -= calibrationOffset;
    
    // Convert to current
    float currentValue = (adcVoltage - zeroCurrentVoltage) / SENSITIVITY;
    samples[i] = currentValue;
    delayMicroseconds(100);
  }
  
  // Calculate mean
  float sum = 0;
  for (int i = 0; i < sampleCount; i++) {
    sum += samples[i];
  }
  float mean = sum / sampleCount;
  
  // Calculate standard deviation for noise filtering
  float variance = 0;
  for (int i = 0; i < sampleCount; i++) {
    variance += sq(samples[i] - mean);
  }
  float stdDev = sqrt(variance / sampleCount);
  
  // Remove outliers (beyond 3 standard deviations)
  sum = 0;
  int validCount = 0;
  for (int i = 0; i < sampleCount; i++) {
    if (abs(samples[i] - mean) <= (3 * stdDev)) {
      sum += samples[i];
      validCount++;
    }
  }
  
  if (validCount > 0) {
    mean = sum / validCount;
  }
  
  // Advanced filtering
  static float filteredCurrent = 0;
  float alpha = 0.1;  // Strong filtering for stability
  
  filteredCurrent = (alpha * abs(mean)) + ((1 - alpha) * filteredCurrent);
  
  // Dead zone to eliminate noise
  if (filteredCurrent < 0.03) {  // 30mA threshold
    filteredCurrent = 0.0;
  }
  
  // Apply moving average for final smoothing
  static float history[5] = {0, 0, 0, 0, 0};
  static int historyIndex = 0;
  
  history[historyIndex] = filteredCurrent;
  historyIndex = (historyIndex + 1) % 5;
  
  float smoothedCurrent = 0;
  for (int i = 0; i < 5; i++) {
    smoothedCurrent += history[i];
  }
  smoothedCurrent /= 5;
  
  return smoothedCurrent;
}

void loadCustomAppliances() {
  File file = SPIFFS.open("/appliances.txt", FILE_READ);
  if (file) {
    Serial.println("Loading custom appliances...");
    customApplianceCount = 0;
    while (file.available() && customApplianceCount < MAX_CUSTOM_APPLIANCES) {
      String appliance = file.readStringUntil('\n');
      appliance.trim();
      if (appliance.length() > 0) {
        customAppliances[customApplianceCount++] = appliance;
        Serial.print("Loaded: ");
        Serial.println(appliance);
      }
    }
    file.close();
    Serial.print("Total custom appliances: ");
    Serial.println(customApplianceCount);
  } else {
    Serial.println("No custom appliances file found");
  }
}

void saveCustomAppliances() {
  File file = SPIFFS.open("/appliances.txt", FILE_WRITE);
  if (file) {
    for (int i = 0; i < customApplianceCount; i++) {
      file.println(customAppliances[i]);
    }
    file.close();
    Serial.println("Custom appliances saved");
  }
}

void addCustomAppliance(String name) {
  if (customApplianceCount < MAX_CUSTOM_APPLIANCES) {
    // Check if already exists
    for (int i = 0; i < customApplianceCount; i++) {
      if (customAppliances[i] == name) {
        return; // Already exists
      }
    }
    
    customAppliances[customApplianceCount++] = name;
    saveCustomAppliances();
    Serial.print("Added custom appliance: ");
    Serial.println(name);
  }
}

void removeCustomAppliance(String name) {
  int foundIndex = -1;
  for (int i = 0; i < customApplianceCount; i++) {
    if (customAppliances[i] == name) {
      foundIndex = i;
      break;
    }
  }
  
  if (foundIndex != -1) {
    // Shift array
    for (int i = foundIndex; i < customApplianceCount - 1; i++) {
      customAppliances[i] = customAppliances[i + 1];
    }
    customApplianceCount--;
    saveCustomAppliances();
    Serial.print("Removed custom appliance: ");
    Serial.println(name);
  }
}

void logData() {
  File file = SPIFFS.open("/datalog.csv", FILE_APPEND);
  if (!file) {
    Serial.println("Failed to open log file for writing");
    return;
  }
  
  String timeStr = "Pending";
  
  String dataLine = String(logCounter + 1) + "," +
                   timeStr + "," +
                   String(current, 3) + "," +
                   String(voltage, 1) + "," +
                   String(power, 2) + "," +
                   (relayState ? "ON" : "OFF") + "," +
                   selectedAppliance;
  
  if (file.println(dataLine)) {
    logCounter++;
    Serial.print("Data logged #");
    Serial.print(logCounter);
    Serial.print(" | Current: ");
    Serial.print(current, 3);
    Serial.print("A | Appliance: ");
    Serial.println(selectedAppliance);
  } else {
    Serial.println("Failed to write to log file");
  }
  
  file.close();
}

void setupServerRoutes() {
  // Main webpage
  server.on("/", HTTP_GET, []() {
    String html = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0">
    <title>Power Monitor | ESP32</title>
    <link rel="stylesheet" href="https://cdnjs.cloudflare.com/ajax/libs/font-awesome/6.4.0/css/all.min.css">
    <style>
        * {
            margin: 0;
            padding: 0;
            box-sizing: border-box;
            font-family: 'Segoe UI', Tahoma, Geneva, Verdana, sans-serif;
        }

        :root {
            --primary: #4361ee;
            --primary-light: #4895ef;
            --secondary: #3a0ca3;
            --success: #4cc9f0;
            --danger: #f72585;
            --dark: #1a1a2e;
            --darker: #16213e;
            --light: #f8f9fa;
            --gray: #6c757d;
            --border: #2d3748;
            --card-bg: rgba(255, 255, 255, 0.05);
        }

        body {
            background: linear-gradient(135deg, var(--darker), var(--dark));
            color: var(--light);
            min-height: 100vh;
            padding: 0;
            overflow-x: hidden;
        }

        .container {
            max-width: 1400px;
            margin: 0 auto;
            padding: 20px;
        }

        /* Header Styles */
        .header {
            background: rgba(26, 26, 46, 0.8);
            backdrop-filter: blur(10px);
            border-bottom: 1px solid var(--border);
            padding: 20px 0;
            margin-bottom: 30px;
            border-radius: 0 0 20px 20px;
            box-shadow: 0 4px 20px rgba(0, 0, 0, 0.3);
        }

        .header-content {
            max-width: 1400px;
            margin: 0 auto;
            padding: 0 20px;
            display: flex;
            justify-content: space-between;
            align-items: center;
        }

        .logo {
            display: flex;
            align-items: center;
            gap: 15px;
        }

        .logo-icon {
            background: linear-gradient(135deg, var(--primary), var(--secondary));
            width: 50px;
            height: 50px;
            border-radius: 12px;
            display: flex;
            align-items: center;
            justify-content: center;
            font-size: 24px;
            box-shadow: 0 4px 15px rgba(67, 97, 238, 0.4);
        }

        .logo-text h1 {
            font-size: 28px;
            font-weight: 700;
            background: linear-gradient(135deg, var(--primary-light), var(--success));
            -webkit-background-clip: text;
            -webkit-text-fill-color: transparent;
            margin-bottom: 5px;
        }

        .logo-text p {
            font-size: 14px;
            color: var(--gray);
        }

        .connection-status {
            display: flex;
            align-items: center;
            gap: 10px;
            background: rgba(67, 97, 238, 0.1);
            padding: 10px 20px;
            border-radius: 10px;
            border: 1px solid rgba(67, 97, 238, 0.3);
        }

        .status-dot {
            width: 10px;
            height: 10px;
            background: #4ade80;
            border-radius: 50%;
            animation: pulse 2s infinite;
        }

        @keyframes pulse {
            0%, 100% { opacity: 1; }
            50% { opacity: 0.5; }
        }

        /* Main Dashboard */
        .dashboard {
            display: grid;
            grid-template-columns: repeat(4, 1fr);
            gap: 25px;
            margin-bottom: 40px;
        }

        .card {
            background: var(--card-bg);
            backdrop-filter: blur(10px);
            border: 1px solid var(--border);
            border-radius: 20px;
            padding: 25px;
            transition: all 0.3s ease;
            position: relative;
            overflow: hidden;
        }

        .card:hover {
            transform: translateY(-5px);
            box-shadow: 0 10px 30px rgba(0, 0, 0, 0.4);
            border-color: var(--primary);
        }

        .card::before {
            content: '';
            position: absolute;
            top: 0;
            left: 0;
            right: 0;
            height: 4px;
            background: linear-gradient(90deg, var(--primary), var(--success));
            border-radius: 20px 20px 0 0;
        }

        .card-header {
            display: flex;
            justify-content: space-between;
            align-items: center;
            margin-bottom: 20px;
        }

        .card-title {
            font-size: 16px;
            color: var(--gray);
            font-weight: 600;
            text-transform: uppercase;
            letter-spacing: 1px;
        }

        .card-icon {
            width: 45px;
            height: 45px;
            background: rgba(67, 97, 238, 0.1);
            border-radius: 12px;
            display: flex;
            align-items: center;
            justify-content: center;
            font-size: 20px;
            color: var(--primary-light);
        }

        .reading {
            font-size: 42px;
            font-weight: 800;
            background: linear-gradient(135deg, var(--light), var(--primary-light));
            -webkit-background-clip: text;
            -webkit-text-fill-color: transparent;
            line-height: 1;
            margin-bottom: 10px;
        }

        .unit {
            font-size: 18px;
            color: var(--gray);
            font-weight: 500;
            margin-left: 5px;
        }

        .card-info {
            font-size: 14px;
            color: var(--gray);
            margin-top: 10px;
        }

        /* Voltage Card Specific */
        .voltage-card .reading {
            color: #ff6b6b;
            -webkit-text-fill-color: #ff6b6b;
        }

        /* Relay Control Card */
        .relay-card {
            grid-column: span 2;
            text-align: center;
            background: rgba(26, 26, 46, 0.6);
        }

        .relay-status {
            display: inline-flex;
            align-items: center;
            gap: 15px;
            padding: 15px 40px;
            border-radius: 50px;
            font-size: 20px;
            font-weight: 700;
            margin: 25px 0;
            transition: all 0.3s ease;
            background: rgba(244, 67, 54, 0.1);
            border: 3px solid var(--danger);
        }

        .relay-status.on {
            background: rgba(76, 201, 240, 0.1);
            border-color: var(--success);
            color: var(--success);
        }

        .relay-status.off {
            background: rgba(247, 37, 133, 0.1);
            border-color: var(--danger);
            color: var(--danger);
        }

        .status-indicator {
            width: 12px;
            height: 12px;
            border-radius: 50%;
            background: currentColor;
            box-shadow: 0 0 15px currentColor;
        }

        .btn-group {
            display: flex;
            gap: 20px;
            justify-content: center;
            margin-top: 20px;
        }

        .btn {
            padding: 16px 35px;
            border: none;
            border-radius: 12px;
            font-weight: 600;
            font-size: 16px;
            cursor: pointer;
            transition: all 0.3s ease;
            display: flex;
            align-items: center;
            gap: 10px;
            min-width: 180px;
            justify-content: center;
        }

        .btn:hover {
            transform: translateY(-3px);
            box-shadow: 0 8px 25px rgba(0, 0, 0, 0.3);
        }

        .btn:active {
            transform: translateY(-1px);
        }

        .btn-on {
            background: linear-gradient(135deg, var(--success), #00b4d8);
            color: white;
        }

        .btn-off {
            background: linear-gradient(135deg, var(--danger), #d9048c);
            color: white;
        }

        .btn-calibrate {
            background: linear-gradient(135deg, #ff6b6b, #ee5a52);
            color: white;
            margin-top: 15px;
        }

        /* Appliance Management Card */
        .appliance-card {
            grid-column: span 2;
            background: rgba(26, 26, 46, 0.6);
        }

        .appliance-management {
            margin: 20px 0;
        }

        .appliance-select-group {
            display: flex;
            gap: 10px;
            margin-bottom: 15px;
        }

        .appliance-select {
            flex: 1;
            padding: 15px;
            border-radius: 12px;
            background: rgba(26, 26, 46, 0.8);
            border: 2px solid var(--border);
            color: var(--light);
            font-size: 16px;
            font-weight: 600;
            cursor: pointer;
        }

        .btn-refresh-appliance {
            padding: 15px 20px;
            background: rgba(67, 97, 238, 0.2);
            border: 2px solid var(--border);
            color: var(--primary-light);
            border-radius: 12px;
            cursor: pointer;
            font-size: 18px;
        }

        .appliance-status {
            display: flex;
            align-items: center;
            justify-content: center;
            gap: 10px;
            padding: 12px;
            border-radius: 10px;
            background: rgba(67, 97, 238, 0.1);
            border: 1px solid rgba(67, 97, 238, 0.3);
            margin-bottom: 15px;
        }

        .appliance-name {
            font-weight: 700;
            color: var(--primary-light);
        }

        .custom-appliance-form {
            display: flex;
            gap: 10px;
            margin-top: 20px;
        }

        .appliance-input {
            flex: 1;
            padding: 15px;
            border-radius: 10px;
            background: rgba(26, 26, 46, 0.8);
            border: 2px solid var(--border);
            color: var(--light);
            font-size: 16px;
        }

        .btn-add-appliance {
            padding: 15px 25px;
            background: linear-gradient(135deg, var(--success), #00b4d8);
            color: white;
            border: none;
            border-radius: 10px;
            font-weight: 600;
            cursor: pointer;
        }

        .custom-appliances-list {
            margin-top: 15px;
            max-height: 150px;
            overflow-y: auto;
        }

        .custom-appliance-item {
            display: flex;
            justify-content: space-between;
            align-items: center;
            padding: 10px 15px;
            background: rgba(255, 255, 255, 0.05);
            border-radius: 8px;
            margin-bottom: 8px;
        }

        .btn-remove-appliance {
            background: rgba(247, 37, 133, 0.2);
            color: var(--danger);
            border: 1px solid rgba(247, 37, 133, 0.3);
            border-radius: 6px;
            padding: 5px 10px;
            cursor: pointer;
            font-size: 12px;
        }

        /* Data Log Section */
        .log-section {
            background: var(--card-bg);
            backdrop-filter: blur(10px);
            border: 1px solid var(--border);
            border-radius: 20px;
            padding: 30px;
            margin-bottom: 40px;
        }

        .section-header {
            display: flex;
            justify-content: space-between;
            align-items: center;
            margin-bottom: 25px;
        }

        .section-title {
            font-size: 22px;
            font-weight: 700;
            color: var(--light);
        }

        .log-controls {
            display: flex;
            gap: 15px;
            flex-wrap: wrap;
        }

        .btn-control {
            padding: 12px 25px;
            border-radius: 10px;
            font-weight: 600;
            cursor: pointer;
            transition: all 0.3s ease;
            border: none;
            display: flex;
            align-items: center;
            gap: 8px;
            white-space: nowrap;
        }

        .btn-download {
            background: linear-gradient(135deg, var(--primary), var(--secondary));
            color: white;
        }

        .btn-refresh {
            background: rgba(67, 97, 238, 0.1);
            color: var(--primary-light);
            border: 1px solid rgba(67, 97, 238, 0.3);
        }

        .btn-clear {
            background: rgba(247, 37, 133, 0.1);
            color: var(--danger);
            border: 1px solid rgba(247, 37, 133, 0.3);
        }

        .btn-manual {
            background: rgba(76, 201, 240, 0.1);
            color: var(--success);
            border: 1px solid rgba(76, 201, 240, 0.3);
        }

        .log-container {
            background: rgba(26, 26, 46, 0.6);
            border-radius: 15px;
            overflow: hidden;
            border: 1px solid var(--border);
        }

        .log-header {
            display: grid;
            grid-template-columns: 70px 160px 120px 120px 120px 90px 140px;
            gap: 15px;
            padding: 20px;
            background: rgba(26, 26, 46, 0.8);
            font-weight: 600;
            color: var(--primary-light);
            border-bottom: 1px solid var(--border);
        }

        .log-body {
            max-height: 350px;
            overflow-y: auto;
        }

        .log-body::-webkit-scrollbar {
            width: 8px;
        }

        .log-body::-webkit-scrollbar-track {
            background: rgba(26, 26, 46, 0.6);
            border-radius: 4px;
        }

        .log-body::-webkit-scrollbar-thumb {
            background: var(--primary);
            border-radius: 4px;
        }

        .log-entry {
            display: grid;
            grid-template-columns: 70px 160px 120px 120px 120px 90px 140px;
            gap: 15px;
            padding: 18px 20px;
            border-bottom: 1px solid var(--border);
            transition: background 0.3s;
            align-items: center;
        }

        .log-entry:hover {
            background: rgba(67, 97, 238, 0.05);
        }

        .log-entry:last-child {
            border-bottom: none;
        }

        .log-reading {
            font-weight: 600;
            font-size: 16px;
        }

        .log-current {
            color: var(--success);
        }

        .log-power {
            color: #ff6b6b;
        }

        .log-appliance {
            color: #ffd166;
            font-weight: 600;
        }

        .log-status {
            padding: 8px 15px;
            border-radius: 8px;
            font-weight: 700;
            text-align: center;
            font-size: 14px;
        }

        .status-on {
            background: rgba(76, 201, 240, 0.1);
            color: var(--success);
            border: 1px solid rgba(76, 201, 240, 0.3);
        }

        .status-off {
            background: rgba(247, 37, 133, 0.1);
            color: var(--danger);
            border: 1px solid rgba(247, 37, 133, 0.3);
        }

        /* Stats Section */
        .stats-section {
            display: grid;
            grid-template-columns: repeat(4, 1fr);
            gap: 25px;
            margin-bottom: 40px;
        }

        .stat-card {
            background: var(--card-bg);
            backdrop-filter: blur(10px);
            border: 1px solid var(--border);
            border-radius: 15px;
            padding: 20px;
            display: flex;
            align-items: center;
            gap: 15px;
            transition: all 0.3s ease;
        }

        .stat-card:hover {
            transform: translateY(-3px);
            border-color: var(--primary);
        }

        .stat-icon {
            width: 50px;
            height: 50px;
            background: rgba(67, 97, 238, 0.1);
            border-radius: 12px;
            display: flex;
            align-items: center;
            justify-content: center;
            font-size: 22px;
            color: var(--primary-light);
        }

        .stat-info h3 {
            font-size: 14px;
            color: var(--gray);
            margin-bottom: 5px;
        }

        .stat-value {
            font-size: 24px;
            font-weight: 700;
            color: var(--light);
        }

        /* Notification */
        .notification {
            position: fixed;
            top: 30px;
            right: 30px;
            padding: 18px 25px;
            border-radius: 12px;
            font-weight: 600;
            z-index: 1000;
            animation: slideIn 0.3s ease;
            backdrop-filter: blur(10px);
            border: 1px solid rgba(255, 255, 255, 0.1);
            box-shadow: 0 10px 30px rgba(0, 0, 0, 0.3);
            display: flex;
            align-items: center;
            gap: 12px;
            max-width: 400px;
        }

        .notification.success {
            background: rgba(76, 201, 240, 0.15);
            color: var(--success);
            border-color: rgba(76, 201, 240, 0.3);
        }

        .notification.error {
            background: rgba(247, 37, 133, 0.15);
            color: var(--danger);
            border-color: rgba(247, 37, 133, 0.3);
        }

        @keyframes slideIn {
            from {
                transform: translateX(100%);
                opacity: 0;
            }
            to {
                transform: translateX(0);
                opacity: 1;
            }
        }

        @keyframes slideOut {
            from {
                transform: translateX(0);
                opacity: 1;
            }
            to {
                transform: translateX(100%);
                opacity: 0;
            }
        }

        /* Footer */
        .footer {
            text-align: center;
            padding: 25px;
            color: var(--gray);
            font-size: 14px;
            border-top: 1px solid var(--border);
            margin-top: 40px;
        }

        /* Responsive Design */
        @media (max-width: 1200px) {
            .dashboard {
                grid-template-columns: repeat(2, 1fr);
            }
            
            .relay-card, .appliance-card {
                grid-column: span 2;
            }
            
            .stats-section {
                grid-template-columns: repeat(2, 1fr);
            }
            
            .log-header, .log-entry {
                grid-template-columns: 60px 140px 100px 100px 100px 80px 120px;
                font-size: 14px;
            }
        }

        @media (max-width: 768px) {
            .container {
                padding: 15px;
            }
            
            .header-content {
                flex-direction: column;
                gap: 20px;
                text-align: center;
            }
            
            .dashboard {
                grid-template-columns: 1fr;
            }
            
            .relay-card, .appliance-card {
                grid-column: span 1;
            }
            
            .btn-group {
                flex-direction: column;
                align-items: center;
            }
            
            .btn {
                width: 100%;
                max-width: 300px;
            }
            
            .log-header, .log-entry {
                grid-template-columns: 50px 120px 80px 80px 80px 70px 100px;
                gap: 10px;
                padding: 15px;
                font-size: 12px;
            }
            
            .stats-section {
                grid-template-columns: 1fr;
            }
            
            .section-header {
                flex-direction: column;
                gap: 15px;
                align-items: flex-start;
            }
            
            .log-controls {
                width: 100%;
                justify-content: space-between;
            }
            
            .btn-control {
                padding: 10px 15px;
                font-size: 14px;
            }
        }
    </style>
</head>
<body>
    <div class="header">
        <div class="header-content">
            <div class="logo">
                <div class="logo-icon">
                    <i class="fas fa-bolt"></i>
                </div>
                <div class="logo-text">
                    <h1>Power Monitor</h1>
                    <p>Precision Current Measurement System</p>
                </div>
            </div>
            <div class="connection-status">
                <div class="status-dot"></div>
                <span>Connected: 192.168.4.1</span>
            </div>
        </div>
    </div>

    <div class="container">
        <!-- Dashboard Cards -->
        <div class="dashboard">
            <!-- Current Card -->
            <div class="card">
                <div class="card-header">
                    <div class="card-title">Current</div>
                    <div class="card-icon">
                        <i class="fas fa-bolt"></i>
                    </div>
                </div>
                <div class="reading" id="current">0.000<span class="unit">A</span></div>
                <div class="card-info">Appliance current measurement</div>
            </div>

            <!-- Voltage Card -->
            <div class="card voltage-card">
                <div class="card-header">
                    <div class="card-title">Voltage</div>
                    <div class="card-icon">
                        <i class="fas fa-charging-station"></i>
                    </div>
                </div>
                <div class="reading" id="voltage">220.0<span class="unit">V</span></div>
                <div class="card-info">AC voltage (Fixed)</div>
            </div>

            <!-- Power Card -->
            <div class="card">
                <div class="card-header">
                    <div class="card-title">Power</div>
                    <div class="card-icon">
                        <i class="fas fa-tachometer-alt"></i>
                    </div>
                </div>
                <div class="reading" id="power">0.00<span class="unit">W</span></div>
                <div class="card-info">Appliance power consumption</div>
            </div>

            <!-- Relay Control Card -->
            <div class="card relay-card">
                <div class="card-header">
                    <div class="card-title">Load Control</div>
                    <div class="card-icon">
                        <i class="fas fa-power-off"></i>
                    </div>
                </div>
                
                <div id="relayStatus" class="relay-status off">
                    <div class="status-indicator"></div>
                    <span>LOAD: OFF</span>
                </div>
                
                <div class="btn-group">
                    <button class="btn btn-on" onclick="controlRelay(true)">
                        <i class="fas fa-play"></i>
                        TURN ON
                    </button>
                    <button class="btn btn-off" onclick="controlRelay(false)">
                        <i class="fas fa-stop"></i>
                        TURN OFF
                    </button>
                </div>
                
                <button class="btn btn-calibrate" onclick="recalibrate()">
                    <i class="fas fa-sync-alt"></i>
                    RECALIBRATE SENSOR
                </button>
            </div>

            <!-- Appliance Management Card -->
            <div class="card appliance-card">
                <div class="card-header">
                    <div class="card-title">Appliance Management</div>
                    <div class="card-icon">
                        <i class="fas fa-plug"></i>
                    </div>
                </div>
                
                <div class="appliance-management">
                    <div class="appliance-select-group">
                        <select id="applianceSelect" class="appliance-select" onchange="changeAppliance()">
                            <!-- Options will be loaded dynamically -->
                        </select>
                        <button class="btn-refresh-appliance" onclick="refreshAppliances()" title="Refresh List">
                            <i class="fas fa-sync-alt"></i>
                        </button>
                    </div>
                    
                    <div class="appliance-status">
                        <i class="fas fa-plug"></i>
                        <span>Selected Appliance:</span>
                        <span class="appliance-name" id="currentAppliance">Unknown</span>
                    </div>
                    
                    <div class="custom-appliance-form">
                        <input type="text" id="newAppliance" class="appliance-input" 
                               placeholder="Enter new appliance name" maxlength="30">
                        <button class="btn-add-appliance" onclick="addCustomAppliance()">
                            <i class="fas fa-plus"></i> Add
                        </button>
                    </div>
                    
                    <div class="custom-appliances-list" id="customAppliancesList">
                        <!-- Custom appliances will be listed here -->
                    </div>
                </div>
            </div>
        </div>

        <!-- Statistics Section -->
        <div class="stats-section">
            <div class="stat-card">
                <div class="stat-icon">
                    <i class="fas fa-database"></i>
                </div>
                <div class="stat-info">
                    <h3>Total Readings</h3>
                    <div class="stat-value" id="totalReadings">0</div>
                </div>
            </div>
            
            <div class="stat-card">
                <div class="stat-icon">
                    <i class="fas fa-clock"></i>
                </div>
                <div class="stat-info">
                    <h3>System Uptime</h3>
                    <div class="stat-value" id="uptime">00:00:00</div>
                </div>
            </div>
            
            <div class="stat-card">
                <div class="stat-icon">
                    <i class="fas fa-sync-alt"></i>
                </div>
                <div class="stat-info">
                    <h3>Update Rate</h3>
                    <div class="stat-value">2 sec</div>
                </div>
            </div>
            
            <div class="stat-card">
                <div class="stat-icon">
                    <i class="fas fa-save"></i>
                </div>
                <div class="stat-info">
                    <h3>Auto Save</h3>
                    <div class="stat-value">1 min</div>
                </div>
            </div>
        </div>

        <!-- Data Log Section -->
        <div class="log-section">
            <div class="section-header">
                <div class="section-title">
                    <i class="fas fa-history"></i> Data Log Records
                </div>
                <div class="log-controls">
                    <button class="btn-control btn-download" onclick="downloadData()">
                        <i class="fas fa-download"></i>
                        Download CSV
                    </button>
                    <button class="btn-control btn-refresh" onclick="updateLogDisplay()">
                        <i class="fas fa-sync-alt"></i>
                        Refresh
                    </button>
                    <button class="btn-control btn-manual" onclick="manualLogData()">
                        <i class="fas fa-plus"></i>
                        Manual Log
                    </button>
                    <button class="btn-control btn-clear" onclick="clearLog()">
                        <i class="fas fa-trash-alt"></i>
                        Clear All
                    </button>
                </div>
            </div>
            
            <div class="log-container">
                <div class="log-header">
                    <div>#</div>
                    <div>Date & Time</div>
                    <div>Current (A)</div>
                    <div>Voltage (V)</div>
                    <div>Power (W)</div>
                    <div>Status</div>
                    <div>Appliance</div>
                </div>
                
                <div class="log-body" id="logBody">
                    <div class="loading">
                        <div class="loading-spinner"></div>
                        <p>Loading data...</p>
                    </div>
                </div>
            </div>
        </div>

        <div class="footer">
            <p>ESP32 Precision Power Monitoring System | Accurate Current Measurement</p>
            <p>WiFi: ESP32_Power_Monitor | Password: 12345678</p>
        </div>
    </div>

    <script>
        let currentAppliance = "Unknown";
        let customAppliances = [];
        let allAppliances = [];
        
        // Initialize appliances
        function initAppliances() {
            fetch('/getappliances')
                .then(response => response.json())
                .then(data => {
                    allAppliances = data.appliances;
                    customAppliances = data.customAppliances || [];
                    
                    // Update select dropdown
                    const select = document.getElementById('applianceSelect');
                    select.innerHTML = '';
                    
                    allAppliances.forEach(appliance => {
                        const option = document.createElement('option');
                        option.value = appliance;
                        option.textContent = appliance;
                        select.appendChild(option);
                    });
                    
                    // Update custom appliances list
                    updateCustomAppliancesList();
                    
                    // Set current appliance if available
                    if (data.currentAppliance) {
                        currentAppliance = data.currentAppliance;
                        select.value = currentAppliance;
                        document.getElementById('currentAppliance').textContent = currentAppliance;
                    }
                })
                .catch(error => {
                    console.error('Error loading appliances:', error);
                });
        }
        
        function updateCustomAppliancesList() {
            const listDiv = document.getElementById('customAppliancesList');
            listDiv.innerHTML = '';
            
            if (customAppliances.length === 0) {
                listDiv.innerHTML = '<p style="color: var(--gray); text-align: center; padding: 10px;">No custom appliances yet</p>';
                return;
            }
            
            customAppliances.forEach(appliance => {
                const div = document.createElement('div');
                div.className = 'custom-appliance-item';
                div.innerHTML = `
                    <span>${appliance}</span>
                    <button class="btn-remove-appliance" onclick="removeCustomAppliance('${appliance}')">
                        <i class="fas fa-trash"></i> Remove
                    </button>
                `;
                listDiv.appendChild(div);
            });
        }
        
        function refreshAppliances() {
            initAppliances();
            showNotification('Appliance list refreshed', 'success');
        }
        
        function changeAppliance() {
            const select = document.getElementById('applianceSelect');
            const applianceName = select.value;
            selectAppliance(applianceName);
        }
        
        function selectAppliance(applianceName) {
            currentAppliance = applianceName;
            document.getElementById('currentAppliance').textContent = applianceName;
            document.getElementById('applianceSelect').value = applianceName;
            
            fetch('/setappliance?name=' + encodeURIComponent(applianceName))
                .then(response => response.text())
                .then(data => {
                    console.log('Appliance set:', data);
                })
                .catch(error => {
                    console.error('Error setting appliance:', error);
                });
        }
        
        function addCustomAppliance() {
            const input = document.getElementById('newAppliance');
            const applianceName = input.value.trim();
            
            if (!applianceName) {
                showNotification('Please enter appliance name', 'error');
                return;
            }
            
            if (applianceName.length > 30) {
                showNotification('Name too long (max 30 chars)', 'error');
                return;
            }
            
            fetch('/addappliance?name=' + encodeURIComponent(applianceName))
                .then(response => response.text())
                .then(data => {
                    showNotification(data, 'success');
                    input.value = '';
                    initAppliances();
                })
                .catch(error => {
                    showNotification('Error adding appliance', 'error');
                });
        }
        
        function removeCustomAppliance(applianceName) {
            if (confirm(`Remove "${applianceName}" from custom appliances?`)) {
                fetch('/removeappliance?name=' + encodeURIComponent(applianceName))
                    .then(response => response.text())
                    .then(data => {
                        showNotification(data, 'success');
                        initAppliances();
                    })
                    .catch(error => {
                        showNotification('Error removing appliance', 'error');
                    });
            }
        }
        
        // Recalibrate sensor
        function recalibrate() {
            if (confirm('Recalibrate sensor? Make sure NO load is connected.')) {
                fetch('/recalibrate')
                    .then(response => response.text())
                    .then(data => {
                        showNotification(data, 'success');
                        setTimeout(updateReadings, 3000); // Wait for calibration
                    })
                    .catch(error => {
                        showNotification('Error recalibrating', 'error');
                    });
            }
        }

        // Update readings display
        function updateReadings() {
            fetch('/readings')
                .then(response => response.json())
                .then(data => {
                    document.getElementById('current').innerHTML = 
                        data.current.toFixed(3) + '<span class="unit">A</span>';
                    document.getElementById('voltage').innerHTML = 
                        data.voltage.toFixed(1) + '<span class="unit">V</span>';
                    document.getElementById('power').innerHTML = 
                        data.power.toFixed(2) + '<span class="unit">W</span>';
                    
                    const relayDisplay = document.getElementById('relayStatus');
                    if (data.relayState) {
                        relayDisplay.className = 'relay-status on';
                        relayDisplay.innerHTML = '<div class="status-indicator"></div><span>LOAD: ON</span>';
                    } else {
                        relayDisplay.className = 'relay-status off';
                        relayDisplay.innerHTML = '<div class="status-indicator"></div><span>LOAD: OFF</span>';
                    }
                    
                    if (data.appliance && data.appliance !== currentAppliance) {
                        selectAppliance(data.appliance);
                    }
                    
                    window.currentData = data;
                })
                .catch(error => {
                    console.error('Error updating readings:', error);
                });
        }

        // Control relay
        function controlRelay(state) {
            fetch('/control?state=' + (state ? '1' : '0'))
                .then(response => response.text())
                .then(data => {
                    showNotification(data, state ? 'success' : 'error');
                    setTimeout(updateReadings, 1000);
                })
                .catch(error => {
                    showNotification('Error controlling relay', 'error');
                });
        }

        // Manual log data
        function manualLogData() {
            if (!window.currentData) {
                showNotification('Please wait for data to load', 'error');
                return;
            }
            
            const now = new Date();
            const dateStr = now.toLocaleDateString('en-CA');
            const timeStr = now.toTimeString().slice(0,8);
            const dateTimeStr = `${dateStr} ${timeStr}`;
            
            const params = new URLSearchParams({
                datetime: dateTimeStr,
                appliance: currentAppliance
            });
            
            fetch('/logdata?' + params.toString())
                .then(response => response.text())
                .then(data => {
                    showNotification(`Data logged: ${currentAppliance}`, 'success');
                    updateLogDisplay();
                })
                .catch(error => {
                    showNotification('Error saving data', 'error');
                });
        }

        // Download data
        function downloadData() {
            fetch('/getlog')
                .then(response => response.text())
                .then(data => {
                    if (data.startsWith("Error")) {
                        showNotification(data, 'error');
                        return;
                    }
                    
                    const now = new Date();
                    const timestamp = now.toISOString().slice(0,19).replace(/:/g, '-');
                    const blob = new Blob([data], { type: 'text/csv' });
                    const url = window.URL.createObjectURL(blob);
                    const a = document.createElement('a');
                    a.href = url;
                    a.download = `power_data_${timestamp}.csv`;
                    document.body.appendChild(a);
                    a.click();
                    document.body.removeChild(a);
                    window.URL.revokeObjectURL(url);
                    
                    showNotification('CSV downloaded successfully!', 'success');
                })
                .catch(error => {
                    showNotification('Error downloading data', 'error');
                });
        }

        // Clear log
        function clearLog() {
            if (confirm('⚠️ Delete ALL logged data? This cannot be undone!')) {
                fetch('/clearlog')
                    .then(response => response.text())
                    .then(data => {
                        showNotification(data, 'success');
                        updateLogDisplay();
                    })
                    .catch(error => {
                        showNotification('Error clearing log', 'error');
                    });
            }
        }

        // Update log display
        function updateLogDisplay() {
            fetch('/getlog')
                .then(response => response.text())
                .then(data => {
                    const lines = data.trim().split('\n');
                    let logHTML = '';
                    
                    const totalEntries = lines.length - 1;
                    document.getElementById('totalReadings').textContent = totalEntries;
                    
                    const now = new Date();
                    const currentDateTime = `${now.toLocaleDateString('en-CA')} ${now.toTimeString().slice(0,8)}`;
                    
                    for (let i = Math.min(lines.length - 1, 15); i >= 1; i--) {
                        const line = lines[i];
                        if (!line || line.trim() === '') continue;
                        
                        const parts = line.split(',');
                        if (parts.length >= 7) {
                            let datetime = parts[1];
                            if (datetime === 'Pending') {
                                datetime = currentDateTime;
                            }
                            
                            const statusClass = parts[5].trim() === 'ON' ? 'status-on' : 'status-off';
                            logHTML += `
                                <div class="log-entry">
                                    <div class="log-reading">${parts[0]}</div>
                                    <div class="log-reading">${datetime}</div>
                                    <div class="log-reading log-current">${parts[2]}A</div>
                                    <div class="log-reading">${parts[3]}V</div>
                                    <div class="log-reading log-power">${parts[4]}W</div>
                                    <div class="log-status ${statusClass}">${parts[5]}</div>
                                    <div class="log-reading log-appliance">${parts[6]}</div>
                                </div>
                            `;
                        }
                    }
                    
                    if (totalEntries === 0) {
                        logHTML = `
                            <div class="loading">
                                <div style="font-size: 48px; margin-bottom: 20px; color: #4361ee;">
                                    <i class="fas fa-database"></i>
                                </div>
                                <p style="color: #6c757d;">No data logged yet</p>
                                <p style="color: #6c757d; font-size: 14px; margin-top: 10px;">
                                    Select an appliance and click "Manual Log" to save data
                                </p>
                            </div>
                        `;
                    }
                    
                    document.getElementById('logBody').innerHTML = logHTML;
                })
                .catch(error => {
                    console.error('Error loading log:', error);
                    document.getElementById('logBody').innerHTML = 
                        `<div class="loading">
                            <div style="color: #f72585;">
                                <i class="fas fa-exclamation-triangle"></i>
                            </div>
                            <p style="color: #f72585;">Error loading log data</p>
                        </div>`;
                });
        }

        // Update uptime
        let uptimeSeconds = 0;
        function updateUptime() {
            uptimeSeconds++;
            const hours = Math.floor(uptimeSeconds / 3600);
            const minutes = Math.floor((uptimeSeconds % 3600) / 60);
            const seconds = uptimeSeconds % 60;
            document.getElementById('uptime').textContent = 
                `${hours.toString().padStart(2, '0')}:${minutes.toString().padStart(2, '0')}:${seconds.toString().padStart(2, '0')}`;
        }

        // Show notification
        function showNotification(message, type) {
            const existingNotifications = document.querySelectorAll('.notification');
            existingNotifications.forEach(n => n.remove());
            
            const notification = document.createElement('div');
            notification.className = `notification ${type === 'success' ? 'success' : 'error'}`;
            notification.innerHTML = `
                <i class="fas ${type === 'success' ? 'fa-check-circle' : 'fa-exclamation-circle'}"></i>
                <span>${message}</span>
            `;
            document.body.appendChild(notification);
            
            setTimeout(() => {
                notification.style.animation = 'slideOut 0.3s ease';
                setTimeout(() => {
                    if (notification.parentNode) {
                        notification.parentNode.removeChild(notification);
                    }
                }, 300);
            }, 3000);
        }

        // Initialize everything
        document.addEventListener('DOMContentLoaded', function() {
            initAppliances();
            updateReadings();
            updateLogDisplay();
            
            setInterval(updateReadings, 2000);
            setInterval(updateUptime, 1000);
            setInterval(updateLogDisplay, 10000);
        });
    </script>
</body>
</html>
    )rawliteral";
    
    server.send(200, "text/html", html);
  });

  // Get readings API
  server.on("/readings", HTTP_GET, []() {
    StaticJsonDocument<256> doc;
    doc["current"] = current;
    doc["voltage"] = voltage;
    doc["power"] = power;
    doc["relayState"] = relayState;
    doc["appliance"] = selectedAppliance;
    doc["isCalibrated"] = isCalibrated;
    doc["calibrationOffset"] = calibrationOffset;
    
    String jsonResponse;
    serializeJson(doc, jsonResponse);
    
    server.send(200, "application/json", jsonResponse);
  });

  // Control relay API
  server.on("/control", HTTP_GET, []() {
    if (server.hasArg("state")) {
      relayState = server.arg("state").toInt();
      digitalWrite(RELAY_PIN, relayState ? LOW : HIGH);
      
      String response = relayState ? "Load turned ON" : "Load turned OFF";
      Serial.println(response);
      server.send(200, "text/plain", response);
    } else {
      server.send(400, "text/plain", "Missing state parameter");
    }
  });

  // Set appliance API
  server.on("/setappliance", HTTP_GET, []() {
    if (server.hasArg("name")) {
      selectedAppliance = server.arg("name");
      Serial.print("Appliance set to: ");
      Serial.println(selectedAppliance);
      server.send(200, "text/plain", "Appliance set to: " + selectedAppliance);
    } else {
      server.send(400, "text/plain", "Missing name parameter");
    }
  });

  // Get appliances API
  server.on("/getappliances", HTTP_GET, []() {
    StaticJsonDocument<1024> doc;
    
    // Create combined appliances array
    JsonArray appliances = doc.createNestedArray("appliances");
    
    // Add default appliances
    for (int i = 0; i < 10; i++) {
      appliances.add(defaultAppliances[i]);
    }
    
    // Add custom appliances
    JsonArray customApps = doc.createNestedArray("customAppliances");
    for (int i = 0; i < customApplianceCount; i++) {
      appliances.add(customAppliances[i]); // Add to main list
      customApps.add(customAppliances[i]); // Also keep separate list
    }
    
    doc["currentAppliance"] = selectedAppliance;
    doc["customCount"] = customApplianceCount;
    
    String jsonResponse;
    serializeJson(doc, jsonResponse);
    
    server.send(200, "application/json", jsonResponse);
  });

  // Add custom appliance API
  server.on("/addappliance", HTTP_GET, []() {
    if (server.hasArg("name")) {
      String applianceName = server.arg("name");
      applianceName.trim();
      
      if (applianceName.length() == 0) {
        server.send(400, "text/plain", "Appliance name cannot be empty");
        return;
      }
      
      if (applianceName.length() > 30) {
        server.send(400, "text/plain", "Appliance name too long (max 30 chars)");
        return;
      }
      
      // Check if already exists
      bool exists = false;
      for (int i = 0; i < customApplianceCount; i++) {
        if (customAppliances[i] == applianceName) {
          exists = true;
          break;
        }
      }
      
      if (exists) {
        server.send(400, "text/plain", "Appliance already exists");
      } else {
        addCustomAppliance(applianceName);
        server.send(200, "text/plain", "Custom appliance added: " + applianceName);
      }
    } else {
      server.send(400, "text/plain", "Missing name parameter");
    }
  });

  // Remove custom appliance API
  server.on("/removeappliance", HTTP_GET, []() {
    if (server.hasArg("name")) {
      String applianceName = server.arg("name");
      
      // Check if it's the currently selected appliance
      if (selectedAppliance == applianceName) {
        selectedAppliance = "Unknown";
      }
      
      removeCustomAppliance(applianceName);
      server.send(200, "text/plain", "Custom appliance removed: " + applianceName);
    } else {
      server.send(400, "text/plain", "Missing name parameter");
    }
  });

  // Recalibrate API
  server.on("/recalibrate", HTTP_GET, []() {
    calibrateACS712();
    server.send(200, "text/plain", "Sensor recalibrated successfully");
  });

  // Get log data API
  server.on("/getlog", HTTP_GET, []() {
    File file = SPIFFS.open("/datalog.csv", FILE_READ);
    if (!file) {
      server.send(200, "text/plain", "Error: Log file not found");
      return;
    }
    
    String logData = "";
    while (file.available()) {
      logData += (char)file.read();
    }
    file.close();
    
    server.send(200, "text/plain", logData);
  });

  // Clear log API
  server.on("/clearlog", HTTP_GET, []() {
    SPIFFS.remove("/datalog.csv");
    
    File file = SPIFFS.open("/datalog.csv", FILE_WRITE);
    if (file) {
      file.println("ReadingNo,DateTime,Current(A),Voltage(V),Power(W),RelayState,Appliance");
      file.close();
      logCounter = 0;
      server.send(200, "text/plain", "All log data cleared successfully!");
    } else {
      server.send(500, "text/plain", "Error creating new log file");
    }
  });

  // Manual log data API
  server.on("/logdata", HTTP_GET, []() {
    if (server.hasArg("datetime") && server.hasArg("appliance")) {
      String pcDateTime = server.arg("datetime");
      String applianceName = server.arg("appliance");
      
      selectedAppliance = applianceName;
      
      File file = SPIFFS.open("/datalog.csv", FILE_APPEND);
      if (!file) {
        server.send(500, "text/plain", "Error: Could not open log file");
        return;
      }
      
      String dataLine = String(logCounter + 1) + "," +
                       pcDateTime + "," +
                       String(current, 3) + "," +
                       String(voltage, 1) + "," +
                       String(power, 2) + "," +
                       (relayState ? "ON" : "OFF") + "," +
                       applianceName;
      
      if (file.println(dataLine)) {
        logCounter++;
        Serial.print("Data logged #");
        Serial.print(logCounter);
        Serial.print(" | Current: ");
        Serial.print(current, 3);
        Serial.print("A | Power: ");
        Serial.print(power, 2);
        Serial.print("W | Appliance: ");
        Serial.println(applianceName);
        server.send(200, "text/plain", "Data logged for appliance: " + applianceName);
      } else {
        server.send(500, "text/plain", "Error writing to log file");
      }
      
      file.close();
    } else {
      server.send(400, "text/plain", "Missing parameters");
    }
  });

  // Start server
  server.begin();
}