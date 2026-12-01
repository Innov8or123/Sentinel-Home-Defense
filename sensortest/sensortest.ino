/*
  Sentinel sensor test: PIR, sound and rain. No Wi-Fi, no server.
  Prints raw readings so you can verify wiring and calibrate.
*/

#define PIR_PIN    D0
#define SOUND_PIN  D4
#define RAIN_PIN   A0

int lastPir = -1;
int lastSound = -1;
unsigned long lastRainPrint = 0;
int rainMin = 1023, rainMax = 0;
unsigned long soundCount = 0, motionCount = 0;

void setup() {
  Serial.begin(115200);
  delay(500);
  pinMode(PIR_PIN, INPUT);
  pinMode(SOUND_PIN, INPUT);
  Serial.println();
  Serial.println("=== Sensor test ===");
  Serial.println("PIR needs ~30s to settle after power-up. Ignore early motion.");
  Serial.println("Try: wave a hand (PIR), clap (sound), drop water on the rain pad.");
}

void loop() {
  //--- PIR ---
  // int pir = digitalRead(PIR_PIN);
  // if (pir != lastPir) {
  //   lastPir = pir;
  //   if (pir == HIGH) {
  //     motionCount++;
  //     Serial.printf("[PIR]   MOTION  (count %lu)\n", motionCount);
  //   } else {
  //     Serial.println("[PIR]   clear");
  //   }
  // }

  //--- Sound (digital out) ---
  int snd = digitalRead(SOUND_PIN);
  if (snd != lastSound) {
    lastSound = snd;
    if (snd == LOW) soundCount++;
    Serial.printf("[SOUND] pin went %s  (LOW count %lu)\n", snd ? "HIGH" : "LOW", soundCount);
  }

  //--- Rain (analog out) ---
  // int rain = analogRead(RAIN_PIN);
  // if (rain < rainMin) rainMin = rain;
  // if (rain > rainMax) rainMax = rain;
  // if (millis() - lastRainPrint > 500) {
  //   lastRainPrint = millis();
  //   Serial.printf("[RAIN]  analog=%d  (min %d, max %d)\n", rain, rainMin, rainMax);
  //  }

  delay(10);
}
