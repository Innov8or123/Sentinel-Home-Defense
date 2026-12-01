/*
  Sentinel card provisioning sketch (run ONCE per card).

  What it does, for a MIFARE Classic 1K card/fob:
    1. Writes a 16-byte SECRET into block 4.
    2. Changes the sector's Key A (block 7, sector trailer) from the factory
       default to YOUR key, so nobody can read the secret without it.

  The KEY and SECRET below MUST be identical to the ones in firmware.ino.
  WARNING: writing a wrong sector trailer can permanently lock that sector.
  Test on one spare card first. Do not edit the trailer-writing code.
*/

#include <SPI.h>
#include <MFRC522.h>

#define RFID_SS_PIN   D8
#define RFID_RST_PIN  D2

#define AUTH_BLOCK     4
#define TRAILER_BLOCK  7

// ---- CHANGE THESE (and copy the same values into firmware.ino) ----
byte NEW_KEY_A[6] = {0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0xF6};
byte SECRET[16]   = {0x53, 0x45, 0x4E, 0x54, 0x49, 0x4E, 0x45, 0x4C,
                     0x2D, 0x39, 0x31, 0x7F, 0x2A, 0xC4, 0x18, 0xE0};
// -------------------------------------------------------------------

MFRC522 rfid(RFID_SS_PIN, RFID_RST_PIN);
MFRC522::MIFARE_Key defaultKey;
MFRC522::MIFARE_Key newKey;

bool authWith(MFRC522::MIFARE_Key* key) {
  MFRC522::StatusCode st = rfid.PCD_Authenticate(
      MFRC522::PICC_CMD_MF_AUTH_KEY_A, TRAILER_BLOCK, key, &(rfid.uid));
  return st == MFRC522::STATUS_OK;
}

void finish() {
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  delay(3000);
}

void setup() {
  Serial.begin(115200);
  SPI.begin();
  rfid.PCD_Init();
  for (byte i = 0; i < 6; i++) {
    defaultKey.keyByte[i] = 0xFF;
    newKey.keyByte[i] = NEW_KEY_A[i];
  }
  Serial.println("Provisioning: tap ONE card on the reader...");
}

void loop() {
  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) return;

  MFRC522::PICC_Type type = rfid.PICC_GetType(rfid.uid.sak);
  Serial.print("Card type: ");
  Serial.println(rfid.PICC_GetTypeName(type));
  if (type != MFRC522::PICC_TYPE_MIFARE_1K) {
    Serial.println("Not a MIFARE Classic 1K card. Aborting.");
    finish();
    return;
  }

  // Already provisioned? (our key works)
  if (authWith(&newKey)) {
    Serial.println("This card already uses your key. Nothing to do.");
    finish();
    return;
  }

  // Need the factory default key to begin
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) {
    Serial.println("Re-tap the card and keep it on the reader.");
    return;
  }
  if (!authWith(&defaultKey)) {
    Serial.println("Default key rejected. Card uses an unknown key. Aborting.");
    finish();
    return;
  }

  // 1) write the secret into block 4
  MFRC522::StatusCode st = rfid.MIFARE_Write(AUTH_BLOCK, SECRET, 16);
  if (st != MFRC522::STATUS_OK) {
    Serial.print("Writing secret failed: ");
    Serial.println(rfid.GetStatusCodeName(st));
    finish();
    return;
  }

  // 2) write the sector trailer: Key A | access bits (transport default) | Key B
  byte trailer[16];
  for (byte i = 0; i < 6; i++) trailer[i] = NEW_KEY_A[i];
  trailer[6] = 0xFF; trailer[7] = 0x07; trailer[8] = 0x80; trailer[9] = 0x69;
  for (byte i = 10; i < 16; i++) trailer[i] = 0xFF;  // Key B left at default

  st = rfid.MIFARE_Write(TRAILER_BLOCK, trailer, 16);
  if (st != MFRC522::STATUS_OK) {
    Serial.print("Writing key failed: ");
    Serial.println(rfid.GetStatusCodeName(st));
    finish();
    return;
  }

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  delay(300);

  // 3) verify with the new key
  if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial() && authWith(&newKey)) {
    byte buf[18];
    byte size = sizeof(buf);
    st = rfid.MIFARE_Read(AUTH_BLOCK, buf, &size);
    if (st == MFRC522::STATUS_OK && memcmp(buf, SECRET, 16) == 0) {
      Serial.println("SUCCESS: card provisioned and verified.");
    } else {
      Serial.println("Verify failed: secret mismatch.");
    }
  } else {
    Serial.println("Verify failed: re-tap the card to test it.");
  }
  finish();
}
