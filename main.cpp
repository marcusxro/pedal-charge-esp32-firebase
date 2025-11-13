#include <Wire.h>
#include <Adafruit_INA219.h>
#include <WiFi.h>
#include <FirebaseESP32.h>

#define WIFI_SSID "----"
#define WIFI_PASSWORD "----"

#define FIREBASE_HOST "----"
#define FIREBASE_AUTH "----"

FirebaseData firebaseData;
FirebaseConfig config;
FirebaseAuth auth;

Adafruit_INA219 ina219;

const int hallPin = 34;
int sensorValue = 0;
float voltage = 0;
float neutralVoltage = 1.65;
int count = 0;
bool magnetDetected = false;

unsigned long startTime = 0;
unsigned long currentTime = 0;
unsigned long lastActivityTime = 0;
unsigned long lastRevolutionTime = 0;
unsigned long revolutionInterval = 0;

float activeDuration = 0;
float caloriesBurned = 0;
float rpm = 0;

const float MET_VALUE = 8.0;
const float USER_WEIGHT_KG = 70.0;
const unsigned long RESET_TIMEOUT = 10000; 
const unsigned long MIN_REVOLUTION_TIME = 200;

bool isActive = false;

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println("Initializing Sensors...");
  
  if (!ina219.begin()) {
    Serial.println("Failed to find INA219 chip");
    while (1) { delay(10); }
  }
  
  ina219.setCalibration_32V_2A();
  Serial.println("INA219 Current Sensor + Hall Sensor Ready");
  
  connectWiFi();
  
  config.host = FIREBASE_HOST;
  config.signer.tokens.legacy_token = FIREBASE_AUTH;
  
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);
  
  Serial.println("Firebase Connected!");
  
  lastActivityTime = millis();
  lastRevolutionTime = millis();
}

void connectWiFi() {
  Serial.print("Connecting to WiFi");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  
  Serial.println();
  Serial.println("WiFi Connected!");
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());
}

void resetWorkout() {
  Serial.println("\n╔════════════════════════════════╗");
  Serial.println("║   WORKOUT RESET - 10s TIMEOUT  ║");
  Serial.println("╚════════════════════════════════╝");
  Serial.print("Final Stats - Revolutions: ");
  Serial.print(count);
  Serial.print(" | Duration: ");
  Serial.print(activeDuration);
  Serial.print(" min | Calories: ");
  Serial.print(caloriesBurned);
  Serial.print(" kcal | RPM: ");
  Serial.println(rpm);
  
  count = 0;
  startTime = 0;
  activeDuration = 0;
  caloriesBurned = 0;
  rpm = 0;
  isActive = false;
  revolutionInterval = 0;
  
  Firebase.setInt(firebaseData, "/latest/revolutions", 0);
  Firebase.setFloat(firebaseData, "/latest/duration", 0);
  Firebase.setFloat(firebaseData, "/latest/caloriesBurned", 0);
  Firebase.setFloat(firebaseData, "/latest/rpm", 0);
  Firebase.setFloat(firebaseData, "/latest/voltage", 0);
  Firebase.setBool(firebaseData, "/latest/isActive", false);
  
  FirebaseJson json;
  json.set("voltage", 0);
  json.set("busVoltage", 0);
  json.set("current_mA", 0);
  json.set("power_mW", 0);
  json.set("revolutions", 0);
  json.set("duration", 0);
  json.set("caloriesBurned", 0);
  json.set("rpm", 0);
  json.set("timestamp", 0);
  json.set("isActive", false);
  Firebase.setJSON(firebaseData, "/sensorData", json);
  
  Serial.println("\n✓ All counters reset. Ready for next workout!\n");
}

void calculateMetrics() {
  currentTime = millis();

  if (isActive && count > 0) {
    activeDuration = (currentTime - startTime) / 60000.0;
    float durationHours = activeDuration / 60.0;
    caloriesBurned = MET_VALUE * USER_WEIGHT_KG * durationHours;
    
    if (revolutionInterval > 0 && revolutionInterval < 60000) {
      rpm = 60000.0 / revolutionInterval;
    } else if (activeDuration > 0) {
      rpm = count / activeDuration;
    }
  }
}

void sendToFirebase() {
  if (count == 0 && !isActive) {
    return;
  }
  
  float shuntVoltage = ina219.getShuntVoltage_mV();
  float busVoltage = ina219.getBusVoltage_V();
  float current_mA = ina219.getCurrent_mA();
  float power_mW = ina219.getPower_mW();
  float loadVoltage = busVoltage + (shuntVoltage / 1000);
  
  calculateMetrics();
  
  FirebaseJson json;
  json.set("voltage", loadVoltage);
  json.set("busVoltage", busVoltage);
  json.set("current_mA", current_mA);
  json.set("power_mW", power_mW);
  json.set("revolutions", count);
  json.set("duration", activeDuration);
  json.set("caloriesBurned", caloriesBurned);
  json.set("rpm", rpm);
  json.set("timestamp", currentTime);
  json.set("isActive", isActive);
  
  String path = "/sensorData";
  
  if (Firebase.setJSON(firebaseData, path, json)) {
    Serial.println("✓ Data sent to Firebase");
  } else {
    Serial.println("✗ Failed to send data");
    Serial.println("Reason: " + firebaseData.errorReason());
  }
  
  Firebase.setFloat(firebaseData, "/latest/voltage", loadVoltage);
  Firebase.setFloat(firebaseData, "/latest/caloriesBurned", caloriesBurned);
  Firebase.setFloat(firebaseData, "/latest/duration", activeDuration);
  Firebase.setInt(firebaseData, "/latest/revolutions", count);
  Firebase.setFloat(firebaseData, "/latest/rpm", rpm);
  Firebase.setBool(firebaseData, "/latest/isActive", isActive);
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi disconnected. Reconnecting...");
    connectWiFi();
  }
  
  currentTime = millis();
    if (count > 0 && isActive && (currentTime - lastActivityTime > RESET_TIMEOUT)) {
    resetWorkout();
    delay(2000);
    return;
  }
  
  sensorValue = analogRead(hallPin);
  voltage = (sensorValue / 4095.0) * 3.3;
  
  if (voltage > neutralVoltage + 0.1 || voltage < neutralVoltage - 0.1) {
    if (!magnetDetected) {
      unsigned long timeSinceLastRev = currentTime - lastRevolutionTime;
      
      if (timeSinceLastRev > MIN_REVOLUTION_TIME || count == 0) {
        magnetDetected = true;
        count++;
        lastActivityTime = currentTime;
        
        if (count > 1) {
          revolutionInterval = timeSinceLastRev;
        }
        
        lastRevolutionTime = currentTime;
        
        if (count == 1) {
          startTime = currentTime;
          isActive = true;
        }
        
        Serial.print(count);
        if (count > 1) {
          Serial.print(" (Interval: ");
          Serial.print(revolutionInterval);
          Serial.print(" ms)");
        }
        Serial.println();
        
        float shuntVoltage = ina219.getShuntVoltage_mV();
        float busVoltage = ina219.getBusVoltage_V();
        float current_mA = ina219.getCurrent_mA();
        float power_mW = ina219.getPower_mW();
        float loadVoltage = busVoltage + (shuntVoltage / 1000);
        
        calculateMetrics();

        
        Serial.print("  Bus Voltage:   "); Serial.print(busVoltage, 3); Serial.println(" V");
        Serial.print("  Current:       "); Serial.print(current_mA, 1); Serial.println(" mA");
        Serial.print("  Power:         "); Serial.print(power_mW, 1); Serial.println(" mW");
        Serial.println("\n━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
        Serial.print("  Status:        "); Serial.println("ACTIVE ✓");
        Serial.print("  Revolutions:   "); Serial.println(count);
        Serial.print("  Duration:      "); Serial.print(activeDuration, 2); Serial.println(" min");
        Serial.print("  Calories:      "); Serial.print(caloriesBurned, 2); Serial.println(" kcal");
        Serial.print("  RPM:           "); Serial.println(rpm, 1);
        Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n");
        
        sendToFirebase();
      }
    }
  } else {
    magnetDetected = false;
  }
    if (count > 0 && isActive) {
    unsigned long timeSinceActivity = currentTime - lastActivityTime;
    unsigned long timeUntilReset = RESET_TIMEOUT - timeSinceActivity;
    Serial.print("Auto-reset in: "); Serial.print(timeUntilReset / 1000); Serial.println(" seconds\n");
  } else if (count == 0) {
    Serial.println("Waiting for first pedal rotation...");
  }
  
  delay(100); 
}
