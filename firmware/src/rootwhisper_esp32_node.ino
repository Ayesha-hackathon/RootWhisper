// ============================================================================
// ROOTWHISPER — ESP32 PORTABLE BOTANICAL SENSOR NODE
// ============================================================================
// Single Portable Physical Node: ESP32_PORTABLE_01
// Sequentially moved between plant specimens:
//   - TULSI_01       (Ocimum tenuiflorum)
//   - HIBISCUS_01    (Hibiscus rosa-sinensis)
//   - MONEYPLANT_01  (Epipremnum aureum)
//
// Sensors & Pinout:
//   - Capacitive Soil Moisture Sensor: GPIO 34 (ADC1_CH6, 12-bit attenuation)
//   - Leaf Thermal NTC Thermistor:     GPIO 35 (ADC1_CH7, 50-sample average)
//   - Ambient Temp & Humidity:         GPIO 4  (DHT11)
//   - Light Sensor:                    GPIO 21 (SDA), GPIO 22 (SCL) (BH1750)
//
// Telemetry:
//   - Transmits HTTP POST JSON to RootWhisper FastAPI Backend
//   - Preserves relative ADC thermal response without fabricating °C
//   - Credentials loaded securely from local secrets.h
// ============================================================================

#include <WiFi.h>
#include <HTTPClient.h>
#include <time.h>
#include <Wire.h>
#include <BH1750.h>
#include <DHT.h>

// Local secure Wi-Fi and API credentials (excluded from Git)
#include "secrets.h"

// ============================================================================
// DEVICE & PLANT IDENTIFICATION (Single Portable Node)
// ============================================================================
// Exactly ONE portable physical ESP32 node.
const char* DEVICE_ID = "ESP32_PORTABLE_01";

// Target plant specimen currently hosting the portable node.
// Options: "TULSI_01" | "HIBISCUS_01" | "MONEYPLANT_01"
const char* CURRENT_PLANT_ID = "TULSI_01";

// ============================================================================
// SENSOR PINS & SPECIFICATIONS
// ============================================================================
#define SOIL_PIN 34
#define NTC_PIN 35
#define DHT_PIN 4
#define DHT_TYPE DHT11

// Soil probe calibration parameters
// IMPORTANT: Placeholder values. Must be empirically verified with real dry and wet soil.
const int SOIL_DRY_VALUE = 3000;  // Raw ADC in dry air / completely dry soil
const int SOIL_WET_VALUE = 1200;  // Raw ADC in saturated wet soil

// NTC Thermistor sampling parameters
const int NTC_SAMPLES = 50;
const float NTC_CHANGE_THRESHOLD = 15.0;     // ADC counts delta to trigger trend
const int WARMER_CONFIRMATION_COUNT = 5;      // Consecutive samples to confirm consistent warming

// Sensor objects
DHT dht(DHT_PIN, DHT_TYPE);
BH1750 lightMeter;

// Operational variables
float ntcBaseline = 0;
int warmerCount = 0;

// HTTP transmission settings
const unsigned long HTTP_TIMEOUT_MS = 10000; // 10-second request timeout

// ============================================================================
// TIME / NTP SYNCHRONIZATION
// ============================================================================
void initNTP() {
  // Sync UTC time via public NTP pool
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");
  Serial.print("Synchronizing NTP time");
  time_t now = time(nullptr);
  int retry = 0;
  while (now < 8 * 3600 * 2 && retry < 10) {
    delay(500);
    Serial.print(".");
    now = time(nullptr);
    retry++;
  }
  Serial.println();
  if (now > 8 * 3600 * 2) {
    Serial.println("NTP time synchronized successfully.");
  } else {
    Serial.println("NTP sync timed out; server arrival timestamp will be assigned.");
  }
}

String getIsoTimestamp() {
  time_t now = time(nullptr);
  if (now < 8 * 3600 * 2) {
    return ""; // Server will assign UTC reception timestamp
  }
  struct tm timeinfo;
  gmtime_r(&now, &timeinfo);
  char buf[30];
  strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &timeinfo);
  return String(buf);
}

// ============================================================================
// WIFI CONNECTION & RESILIENCE
// ============================================================================
void connectWiFi() {
  Serial.println();
  Serial.print("Connecting to WiFi: ");
  Serial.println(WIFI_SSID);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WiFi connected successfully!");
    Serial.print("IP Address: ");
    Serial.println(WiFi.localIP());
    Serial.print("Signal Strength (RSSI): ");
    Serial.print(WiFi.RSSI());
    Serial.println(" dBm");
    initNTP();
  } else {
    Serial.println("WiFi connection failed. Will retry in loop.");
  }
}

// ============================================================================
// SENSOR READING FUNCTIONS (Preserving Original Working Logic)
// ============================================================================

int readSoilMoisture() {
  const int samples = 20;
  unsigned long total = 0;

  for (int i = 0; i < samples; i++) {
    total += analogRead(SOIL_PIN);
    delay(5);
  }

  int soilADC = total / samples;

  int moisture = map(
    soilADC,
    SOIL_DRY_VALUE,
    SOIL_WET_VALUE,
    0,
    100
  );

  return constrain(moisture, 0, 100);
}

float readNTC() {
  unsigned long total = 0;

  for (int i = 0; i < NTC_SAMPLES; i++) {
    total += analogRead(NTC_PIN);
    delay(5);
  }

  return total / (float)NTC_SAMPLES;
}

// ============================================================================
// HTTP TELEMETRY TRANSMISSION (Phase 5 & 6)
// ============================================================================
void sendTelemetry(
  int soilMoisture,
  float ntcADC,
  float ntcBase,
  float ntcDelta,
  const String& thermalTrend,
  float ambientTemp,
  float humidity,
  float lightLevel
) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[HTTP] Wi-Fi not connected. Skipping cloud transmission.");
    return;
  }

  // Validate critical measurements before transmitting
  if (isnan(ambientTemp) || isnan(humidity)) {
    Serial.println("[HTTP] DHT11 returned invalid reading (NaN). Skipping transmission.");
    return;
  }

  if (lightLevel < 0) {
    Serial.println("[HTTP] BH1750 returned negative lux reading. Skipping transmission.");
    return;
  }

  // Build JSON payload adhering strictly to Phase 6 contract
  String timestampStr = getIsoTimestamp();
  String payload = "{";
  payload += "\"device_id\":\"" + String(DEVICE_ID) + "\",";
  payload += "\"plant_id\":\"" + String(CURRENT_PLANT_ID) + "\",";
  if (timestampStr.length() > 0) {
    payload += "\"timestamp\":\"" + timestampStr + "\",";
  }
  payload += "\"soil_moisture\":" + String(soilMoisture) + ",";
  payload += "\"ntc_adc\":" + String(ntcADC, 1) + ",";
  payload += "\"ntc_baseline_adc\":" + String(ntcBase, 1) + ",";
  payload += "\"ntc_delta_adc\":" + String(ntcDelta, 1) + ",";
  payload += "\"thermal_trend\":\"" + thermalTrend + "\",";
  payload += "\"ambient_temperature\":" + String(ambientTemp, 1) + ",";
  payload += "\"humidity\":" + String(humidity, 1) + ",";
  payload += "\"light_intensity\":" + String(lightLevel, 1);
  payload += "}";

  HTTPClient http;
  http.begin(BACKEND_API_URL);
  http.addHeader("Content-Type", "application/json");
  http.setTimeout(HTTP_TIMEOUT_MS);

  Serial.println("[HTTP] Transmitting telemetry to: " + String(BACKEND_API_URL));
  Serial.println("[HTTP] Payload: " + payload);

  int httpCode = http.POST(payload);

  if (httpCode > 0) {
    Serial.print("[HTTP] Response Status Code: ");
    Serial.println(httpCode);
    String responseBody = http.getString();
    Serial.print("[HTTP] Server Response: ");
    Serial.println(responseBody);
  } else {
    Serial.print("[HTTP] POST failed, error: ");
    Serial.println(http.errorToString(httpCode));
    Serial.println("[HTTP] Continuing local sampling cycle.");
  }

  http.end();
}

// ============================================================================
// SYSTEM SETUP
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println();
  Serial.println("==================================================");
  Serial.println("        ROOTWHISPER PORTABLE ESP32 NODE           ");
  Serial.println("==================================================");
  Serial.print("Assigned Node ID:  ");
  Serial.println(DEVICE_ID);
  Serial.print("Target Plant ID:   ");
  Serial.println(CURRENT_PLANT_ID);
  Serial.println("==================================================");

  // ADC configuration (ESP32 DevKit V1)
  analogReadResolution(12);
  analogSetPinAttenuation(SOIL_PIN, ADC_11db);
  analogSetPinAttenuation(NTC_PIN, ADC_11db);

  // Initialize DHT11
  dht.begin();
  Serial.println("[Sensors] DHT11 initialized on GPIO 4");

  // Initialize BH1750 (I2C SDA=21, SCL=22)
  Wire.begin(21, 22);
  if (lightMeter.begin(BH1750::CONTINUOUS_HIGH_RES_MODE)) {
    Serial.println("[Sensors] BH1750 light sensor initialized (I2C 21/22)");
  } else {
    Serial.println("[Sensors] BH1750 initialization failed! Check wiring.");
  }

  // NTC baseline calibration
  Serial.println();
  Serial.println("[NTC] Calibrating baseline thermal reading...");
  Serial.println("[NTC] Ensure leaf probe is at ambient temperature.");
  delay(2000);

  float total = 0;
  for (int i = 0; i < 5; i++) {
    total += readNTC();
    delay(500);
  }
  ntcBaseline = total / 5.0;

  Serial.print("[NTC] Calibrated Baseline ADC: ");
  Serial.println(ntcBaseline, 1);

  // Connect to Wi-Fi
  connectWiFi();

  Serial.println();
  Serial.println(">>> ROOTWHISPER PORTABLE SENSOR SYSTEM READY <<<");
  Serial.println("==================================================");
}

// ============================================================================
// MAIN LOOP
// ============================================================================
void loop() {
  // Reconnect Wi-Fi automatically if connection dropped
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[WiFi] Connection dropped. Reconnecting...");
    connectWiFi();
  }

  // 1. Read Soil Moisture (0-100% relative)
  int soilMoisture = readSoilMoisture();

  // 2. Read NTC Thermistor (ADC counts)
  float ntcADC = readNTC();
  float ntcChange = ntcADC - ntcBaseline;

  // 3. Read DHT11 Ambient Temperature & Humidity
  float ambientTemp = dht.readTemperature();
  float humidity = dht.readHumidity();

  // 4. Read BH1750 Light Intensity (Lux)
  float lightLevel = lightMeter.readLightLevel();

  // ========================================================================
  // TEMPERATURE TREND CLASSIFICATION (Hardware Circuit Verification)
  // ========================================================================
  // Circuit verification: NTC in pull-down configuration.
  // As temperature rises, NTC resistance decreases, pulling ADC voltage lower.
  // Therefore, negative delta (ntcChange < -THRESHOLD) indicates WARMER.
  // Positive delta (ntcChange > THRESHOLD) indicates COOLER.
  // ========================================================================
  String temperatureTrend;

  if (ntcChange < -NTC_CHANGE_THRESHOLD) {
    warmerCount++;
    if (warmerCount >= WARMER_CONFIRMATION_COUNT) {
      temperatureTrend = "CONSISTENTLY WARMER";
    } else {
      temperatureTrend = "SLIGHTLY WARMER";
    }
  } else if (ntcChange > NTC_CHANGE_THRESHOLD) {
    warmerCount = 0;
    temperatureTrend = "COOLER";
  } else {
    warmerCount = 0;
    temperatureTrend = "STABLE";
  }

  // ========================================================================
  // SERIAL MONITOR OUTPUT (Preserving Full Diagnostic Display)
  // ========================================================================
  Serial.println();
  Serial.println("========== ROOTWHISPER SENSOR DATA ==========");
  Serial.print("Node ID:                ");
  Serial.println(DEVICE_ID);
  Serial.print("Monitored Plant:        ");
  Serial.println(CURRENT_PLANT_ID);

  Serial.print("Soil Moisture:          ");
  Serial.print(soilMoisture);
  Serial.println("%");

  Serial.print("NTC Current ADC:        ");
  Serial.println(ntcADC, 1);

  Serial.print("NTC Baseline ADC:       ");
  Serial.println(ntcBaseline, 1);

  Serial.print("NTC Delta from Baseline:");
  Serial.print(ntcChange, 1);
  Serial.println(" counts");

  Serial.print("Leaf Thermal Trend:     ");
  Serial.println(temperatureTrend);

  if (!isnan(ambientTemp)) {
    Serial.print("Ambient Temperature:    ");
    Serial.print(ambientTemp, 1);
    Serial.println(" °C");
  } else {
    Serial.println("Ambient Temperature:    DHT ERROR (NaN)");
  }

  if (!isnan(humidity)) {
    Serial.print("Ambient Humidity:       ");
    Serial.print(humidity, 1);
    Serial.println(" %");
  } else {
    Serial.println("Ambient Humidity:       DHT ERROR (NaN)");
  }

  if (lightLevel >= 0) {
    Serial.print("Light Intensity:        ");
    Serial.print(lightLevel, 1);
    Serial.println(" lux");
  } else {
    Serial.println("Light Sensor:           BH1750 ERROR");
  }
  Serial.println("=============================================");

  // ========================================================================
  // TRANSMIT HTTP POST TELEMETRY TO CLOUD BACKEND
  // ========================================================================
  sendTelemetry(
    soilMoisture,
    ntcADC,
    ntcBaseline,
    ntcChange,
    temperatureTrend,
    ambientTemp,
    humidity,
    lightLevel
  );

  // Sampling cadence (5 seconds)
  delay(5000);
}
