/*
  Sentinel-Home-Defense: ESP8266 sensor node
  Reads RFID (RC522), PIR, sound and rain sensors and posts events
  to the Flask server (POST /api/events).
*/

#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClient.h>
#include <SPI.h>
#include <MFRC522.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ---------------- CONFIG: EDIT THESE ----------------
const char* WIFI_SSID   = "ID";
const char* WIFI_PASS   = "PASS";
const char* SERVER_URL  = "http://192.168.0.0:5001/api/events";  // ipconfig getifaddr en0 --check using this 
const char* API_KEY     = "mysecret123";      // must match SENTINEL_API_KEY used to start the server
const char* DEVICE_NAME = "esp8266-main";

// Pins (RC522 uses D5, D6, D7 for SCK/MISO/MOSI automatically)
#define RFID_SS_PIN   D8
#define RFID_RST_PIN  D3   // moved from D2, because D2 is now the LCD SDA line
#define PIR_PIN       D0
#define SOUND_PIN     D4
#define RAIN_PIN      A0   // analog output (AO) of the rain module
#define LCD_SDA_PIN   D2   // 16x2 I2C LCD
#define LCD_SCL_PIN   D1

#define LCD_HOLD_MS   3000UL   // how long an alert stays on the LCD

// Sensor behaviour
#define SOUND_ACTIVE_LEVEL  LOW    // most sound modules pull DO LOW on noise; change to HIGH if yours is opposite
#define RAIN_WET_BELOW      500    // analog value below this = wet (0..1023); calibrate with Serial output
#define RAIN_DRY_ABOVE      600    // hysteresis so it doesn't flicker

#define PIR_WARMUP_MS       30000UL
#define MOTION_COOLDOWN_MS  10000UL
#define SOUND_COOLDOWN_MS   5000UL
#define RAIN_SAMPLE_MS      500UL

// Authorized RFID UIDs (uppercase, colon separated). Tap your key, read the UID in the
// Serial Monitor, then put it here.
const char* AUTHORIZED_UIDS[] = {
  "34:6F:F5:06","61:99:B8:AD",
};
const int AUTHORIZED_COUNT = sizeof(AUTHORIZED_UIDS) / sizeof(AUTHORIZED_UIDS[0]);
// ----------------------------------------------------

MFRC522 rfid(RFID_SS_PIN, RFID_RST_PIN);

// ---- Card authentication (key and secret MUST match provision.ino) ----
#define AUTH_BLOCK     4
#define TRAILER_BLOCK  7
MFRC522::MIFARE_Key cardKey = {{0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0xF6}};
const byte CARD_SECRET[16] = {0x53, 0x45, 0x4E, 0x54, 0x49, 0x4E, 0x45, 0x4C,
                              0x2D, 0x39, 0x31, 0x7F, 0x2A, 0xC4, 0x18, 0xE0};

// True only if the card accepts our secret key AND holds our secret.
bool cardIsAuthentic() {
  MFRC522::StatusCode st = rfid.PCD_Authenticate(
      MFRC522::PICC_CMD_MF_AUTH_KEY_A, TRAILER_BLOCK, &cardKey, &(rfid.uid));
  if (st != MFRC522::STATUS_OK) return false;

  byte buf[18];
  byte size = sizeof(buf);
  st = rfid.MIFARE_Read(AUTH_BLOCK, buf, &size);
  if (st != MFRC522::STATUS_OK) return false;

  return memcmp(buf, CARD_SECRET, 16) == 0;
}

unsigned long lastMotion = 0, lastSound = 0, lastRainSample = 0;
bool raining = false;
bool lastPirState = false;

// ---------------- LCD (16x2 I2C) ----------------
LiquidCrystal_I2C* lcd = nullptr;
unsigned long lcdClearAt = 0;
bool lcdShowingAlert = false;

String pad16(String s) {
  while (s.length() < 16) s += ' ';
  return s.substring(0, 16);
}

void lcdWrite(const String& line1, const String& line2) {
  if (!lcd) return;
  lcd->setCursor(0, 0);
  lcd->print(pad16(line1));
  lcd->setCursor(0, 1);
  lcd->print(pad16(line2));
}

void lcdIdle() {
  lcdShowingAlert = false;
  lcdWrite("Sentinel Ready", raining ? "Raining" : "Monitoring...");
}

// Show a message for LCD_HOLD_MS, then go back to the idle screen.
void lcdAlert(const String& line1, const String& line2 = "") {
  lcdWrite(line1, line2);
  lcdShowingAlert = true;
  lcdClearAt = millis() + LCD_HOLD_MS;
}

void handleLcd() {
  if (lcdShowingAlert && millis() >= lcdClearAt) lcdIdle();
}

void initLcd() {
  Wire.begin(LCD_SDA_PIN, LCD_SCL_PIN);

  // Most I2C backpacks answer at 0x27 or 0x3F. Use whichever responds.
  uint8_t addr = 0;
  const uint8_t candidates[] = {0x27, 0x3F};
  for (uint8_t i = 0; i < 2; i++) {
    Wire.beginTransmission(candidates[i]);
    if (Wire.endTransmission() == 0) { addr = candidates[i]; break; }
  }

  if (addr == 0) {
    Serial.println("LCD not found on I2C (tried 0x27 and 0x3F). Check SDA=D2, SCL=D1, power.");
    return;
  }

  Serial.printf("LCD found at 0x%02X\n", addr);
  lcd = new LiquidCrystal_I2C(addr, 16, 2);
  lcd->init();
  lcd->backlight();
  lcd->clear();
}

void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  Serial.print("Connecting to WiFi");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(500);
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("\nConnected. IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nWiFi failed, will retry.");
  }
}

// Returns the event id from the server, or -1 on failure.
int sendEvent(const char* eventType, const char* severity, const String& uid,
              const String& message, bool motion, bool sound, bool rain) {
  connectWiFi();
  if (WiFi.status() != WL_CONNECTED) return -1;

  String body = "{";
  body += "\"device\":\"" + String(DEVICE_NAME) + "\",";
  body += "\"event_type\":\"" + String(eventType) + "\",";
  body += "\"severity\":\"" + String(severity) + "\",";
  body += "\"rfid_uid\":\"" + uid + "\",";
  body += "\"message\":\"" + message + "\",";
  body += "\"motion\":" + String(motion ? "true" : "false") + ",";
  body += "\"sound\":" + String(sound ? "true" : "false") + ",";
  body += "\"rain\":" + String(rain ? "true" : "false");
  body += "}";

  WiFiClient client;
  HTTPClient http;
  http.setTimeout(5000);
  http.begin(client, SERVER_URL);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-API-Key", API_KEY);

  int code = http.POST(body);
  int eventId = -1;
  if (code == 200) {
    String resp = http.getString();
    int idx = resp.indexOf("\"event_id\":");
    if (idx >= 0) eventId = resp.substring(idx + 11).toInt();
    Serial.printf("Sent %s -> OK (id %d)\n", eventType, eventId);
  } else {
    Serial.printf("Sent %s -> FAILED (HTTP %d)\n", eventType, code);
  }
  http.end();
  return eventId;
}

String uidToString() {
  String s = "";
  for (byte i = 0; i < rfid.uid.size; i++) {
    if (i) s += ":";
    if (rfid.uid.uidByte[i] < 0x10) s += "0";
    s += String(rfid.uid.uidByte[i], HEX);
  }
  s.toUpperCase();
  return s;
}

bool isAuthorized(const String& uid) {
  for (int i = 0; i < AUTHORIZED_COUNT; i++) {
    if (uid.equals(AUTHORIZED_UIDS[i])) return true;
  }
  return false;
}

void checkRFID() {
  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) return;

  String uid = uidToString();
  Serial.println("RFID UID: " + uid);

  // Two independent checks: is the UID on the list, and does the card hold our secret?
  bool knownUid  = isAuthorized(uid);
  bool authentic = cardIsAuthentic();

  // The LCD is updated before sendEvent() so it shows instantly, even if the network is slow.
  if (authentic && knownUid) {
    Serial.println("-> ACCESS GRANTED");
    lcdAlert("Access Granted", uid);
    sendEvent("rfid_authorized", "info", uid, "Authenticated card scanned", false, false, false);
  } else if (!authentic && knownUid) {
    Serial.println("-> DENIED: known UID but failed authentication (possible clone)");
    lcdAlert("Access Denied", uid);
    sendEvent("rfid_denied", "danger", uid, "Known UID failed authentication (possible clone)", false, false, false);
  } else if (authentic && !knownUid) {
    Serial.println("-> DENIED: genuine card but not on the allowed list");
    lcdAlert("Access Denied", uid);
    sendEvent("rfid_denied", "danger", uid, "Genuine card but not on allowed list", false, false, false);
  } else {
    Serial.println("-> DENIED: unknown card");
    lcdAlert("Access Denied", uid);
    sendEvent("rfid_denied", "danger", uid, "Unknown card failed authentication", false, false, false);
  }

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  delay(1000);  // avoid double reads
}

void checkMotion() {
  if (millis() < PIR_WARMUP_MS) return;  // PIR needs ~30s to settle after power-up

  bool pir = digitalRead(PIR_PIN) == HIGH;
  if (pir && !lastPirState && millis() - lastMotion > MOTION_COOLDOWN_MS) {
    lastMotion = millis();
    Serial.println("Motion detected");
    lcdAlert("Motion Detected");
    sendEvent("motion", "warning", "", "Motion detected", true, false, false);
    // TODO: trigger ESP32-CAM photo here
  }
  lastPirState = pir;
}

void checkSound() {
  if (digitalRead(SOUND_PIN) == SOUND_ACTIVE_LEVEL && millis() - lastSound > SOUND_COOLDOWN_MS) {
    lastSound = millis();
    Serial.println("Sound detected");
    lcdAlert("Sound Detected");
    sendEvent("sound", "warning", "", "Loud sound detected", false, true, false);
  }
}

void checkRain() {
  if (millis() - lastRainSample < RAIN_SAMPLE_MS) return;
  lastRainSample = millis();

  int value = analogRead(RAIN_PIN);
  // Uncomment to calibrate thresholds:
  // Serial.println("Rain analog: " + String(value));

  if (!raining && value < RAIN_WET_BELOW) {
    raining = true;
    Serial.println("Rain started");
    lcdAlert("Rain Detected");
    sendEvent("rain_start", "info", "", "Rain detected", false, false, true);
  } else if (raining && value > RAIN_DRY_ABOVE) {
    raining = false;
    Serial.println("Rain stopped");
    if (!lcdShowingAlert) lcdIdle();  // idle screen stops saying "Raining"
    sendEvent("rain_stop", "info", "", "Rain stopped", false, false, false);
  }
}

void setup() {
  Serial.begin(115200);
  delay(100);
  pinMode(PIR_PIN, INPUT);
  pinMode(SOUND_PIN, INPUT);

  initLcd();
  lcdWrite("Sentinel Home", "Starting...");

  SPI.begin();
  rfid.PCD_Init();

  connectWiFi();
  lcdWrite("Sentinel Home", WiFi.status() == WL_CONNECTED ? "WiFi connected" : "WiFi failed");
  Serial.println("Sentinel ready. PIR warming up for 30s...");
  delay(1500);
  lcdIdle();
}

void loop() {
  checkRFID();
  checkMotion();
  checkSound();
  checkRain();
  handleLcd();
  delay(20);
}
