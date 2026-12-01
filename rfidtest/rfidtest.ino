/*
  RC522 self-test: checks the wiring first, then prints any card it sees.
*/

#include <SPI.h>
#include <MFRC522.h>

#define RFID_SS_PIN   D8
#define RFID_RST_PIN  D2

MFRC522 rfid(RFID_SS_PIN, RFID_RST_PIN);
unsigned long lastBeat = 0;

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("=== RC522 self-test ===");

  SPI.begin();
  rfid.PCD_Init();
  delay(100);

  byte v = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  Serial.print("RC522 version register: 0x");
  Serial.println(v, HEX);

  if (v == 0x91 || v == 0x92) {
    Serial.println("OK: reader found. Wiring is good.");
  } else if (v == 0x00 || v == 0xFF) {
    Serial.println("FAIL: no reply from the reader. Check wiring and 3.3V power.");
  } else {
    Serial.println("Unusual version value. Probably a clone, may still work.");
  }
  Serial.println("Now tap a card...");
}

void loop() {
  if (millis() - lastBeat > 3000) {
    lastBeat = millis();
    Serial.println("...waiting for card");
  }

  if (!rfid.PICC_IsNewCardPresent()) return;
  if (!rfid.PICC_ReadCardSerial()) {
    Serial.println("Card seen but could not read its serial.");
    return;
  }

  Serial.print("Card UID:");
  for (byte i = 0; i < rfid.uid.size; i++) {
    Serial.print(rfid.uid.uidByte[i] < 0x10 ? " 0" : " ");
    Serial.print(rfid.uid.uidByte[i], HEX);
  }
  Serial.println();
  Serial.print("Card type: ");
  Serial.println(rfid.PICC_GetTypeName(rfid.PICC_GetType(rfid.uid.sak)));

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  delay(1000);
}
