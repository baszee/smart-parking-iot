#include <lorawan.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <ESP32Servo.h>

// ==========================================
// 1. PENGATURAN
// ==========================================
int waktuTunggu = 1500;  

// ==========================================
// 2. KONFIGURASI PIN
// ==========================================
#define TRIG_IN  12
#define ECHO_IN  34
#define TRIG_OUT 14   
#define ECHO_OUT 35   

#define IR_SLOT1 36
#define IR_SLOT2 39
#define IR_SLOT3 19  

#define SERVO_PIN 13

// ==========================================
// 3. KONFIGURASI LORA
// ==========================================
const char *devAddr = "YOUR_DEV_ADDR";
const char *nwkSKey = "YOUR_NWK_SKEY";
const char *appSKey = "YOUR_APP_SKEY"; 

const sRFM_pins RFM_pins = {
  .CS = 5, .RST = 0, .DIO0 = 27, .DIO1 = 2,
};

// ==========================================
// 4. OBJEK & VARIABEL
// ==========================================
LiquidCrystal_I2C lcd(0x27, 16, 2); 
Servo gateServo;

int totalSlots = 3;
int availableSlots = 3;
bool isFull = false;

// Data untuk dikirim
int s1, s2, s3;
long distIn, distOut;
int servoState = 0; // 0 = Tutup, 1 = Buka

// Variabel Buffer & Status
char myStr[100]; // Diperbesar muat data panjang
byte lastSentStatus[3] = {9, 9, 9}; 
unsigned long lastDebugTime = 0;

int posOpen = 90;
int posClose = 0;

// ==========================================
// 5. SETUP
// ==========================================
void setup() {
  Serial.begin(115200);
  Wire.begin(21, 22);
  
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("System Booting..");
  
  pinMode(TRIG_IN, OUTPUT); pinMode(ECHO_IN, INPUT);
  pinMode(TRIG_OUT, OUTPUT); pinMode(ECHO_OUT, INPUT);
  pinMode(IR_SLOT1, INPUT); pinMode(IR_SLOT2, INPUT); pinMode(IR_SLOT3, INPUT);

  gateServo.attach(SERVO_PIN);
  gateServo.write(posClose);
  servoState = 0; // Status awal tutup

  delay(1000); 
  
  if (!lora.init()) {
    Serial.println("LoRa Error");
    lcd.setCursor(0, 1); lcd.print("LoRa Failed!");
  } else {
    lora.setDeviceClass(CLASS_C);
    lora.setDataRate(SF10BW125); 
    lora.setChannel(MULTI); 
    lora.setTxPower(15);
    lora.setNwkSKey(nwkSKey);
    lora.setAppSKey(appSKey);
    lora.setDevAddr(devAddr);
    Serial.println("LoRa Init OK");
    lcd.clear();
    lcd.setCursor(0, 0); lcd.print("Siap Parkir");
  }
}

// ==========================================
// 6. LOOP UTAMA
// ==========================================
void loop() {
  lora.update();

  // --- BACA DATA SENSOR ---
  s1 = digitalRead(IR_SLOT1) == LOW ? 1 : 0;
  s2 = digitalRead(IR_SLOT2) == LOW ? 1 : 0;
  s3 = digitalRead(IR_SLOT3) == LOW ? 1 : 0;
  
  distIn = getDistance(TRIG_IN, ECHO_IN);
  distOut = getDistance(TRIG_OUT, ECHO_OUT);
  
  availableSlots = totalSlots - (s1 + s2 + s3);
  isFull = (availableSlots <= 0);

  // --- TAMPILAN LCD ---
  lcd.setCursor(0, 0);
  lcd.print("Slot: "); lcd.print(availableSlots); lcd.print("/3   ");

  // --- DEBUG SERIAL (1 Detik Sekali) ---
  if (millis() - lastDebugTime > 1000) {
    Serial.printf("S1:%d S2:%d S3:%d | In:%ldcm Out:%ldcm | Servo:%d\n", s1, s2, s3, distIn, distOut, servoState);
    lastDebugTime = millis();
  }

  // --- LOGIKA GERBANG ---
  if (distIn < 10 && distIn > 0) {
    if (isFull) {
      lcd.setCursor(0, 1); lcd.print("PENUH! DILARANG");
    } else {
      lcd.setCursor(0, 1); lcd.print("SILAHKAN MASUK ");
      openGateWithSafety(TRIG_IN, ECHO_IN, "MASUK");
    }
  } 
  else if (distOut < 10 && distOut > 0) {
    lcd.setCursor(0, 1); lcd.print("SAMPAI JUMPA   ");
    openGateWithSafety(TRIG_OUT, ECHO_OUT, "KELUAR");
  } 
  else {
    lcd.setCursor(0, 1);
    if(isFull) lcd.print("STATUS: PENUH  ");
    else lcd.print("STATUS: AMAN   ");
  }

  // --- LOGIKA KIRIM LORA (JIKA SLOT BERUBAH) ---
  // Kita kirim data jika ada perubahan status slot
  if (s1 != lastSentStatus[0] || s2 != lastSentStatus[1] || s3 != lastSentStatus[2]) {
    sendLoRaPacket(); // Panggil fungsi kirim
    
    // Update status terakhir
    lastSentStatus[0] = s1; 
    lastSentStatus[1] = s2; 
    lastSentStatus[2] = s3;
    
    smartDelay(2000); 
  }
}

// ==========================================
// 7. FUNGSI LOGIKA & KIRIM DATA
// ==========================================

// Fungsi khusus mengirim semua data ke Antares
void sendLoRaPacket() {
  // Format CSV: s1,s2,s3,distIn,distOut,servoState
  // Contoh output string: "1,0,1,150,200,1"
  sprintf(myStr, "%d,%d,%d,%ld,%ld,%d", s1, s2, s3, distIn, distOut, servoState);
  
  Serial.print(">>> MENGIRIM DATA: ");
  Serial.println(myStr);
  
  lora.sendUplink(myStr, strlen(myStr), 0);
}

void openGateWithSafety(int trigPin, int echoPin, String label) {
  // 1. Buka Gerbang
  gateServo.write(posOpen);
  servoState = 1; // Status BUKA
  
  // Kirim data ke Antares bahwa gerbang TERBUKA
  sendLoRaPacket(); 
  
  Serial.println("Gerbang Buka: " + label);
  
  unsigned long startTime = millis();
  
  // 2. Loop Safety (Tunggu mobil lewat)
  while (true) {
    lora.update(); 
    long jarak = getDistance(trigPin, echoPin);
    
    // Update nilai jarak global agar kalau dikirim datanya real-time
    if(label == "MASUK") distIn = jarak;
    else distOut = jarak;

    if (jarak > 10) { 
      Serial.println("Mobil lewat...");
      break; 
    }
    
    if (millis() - startTime > 15000) {
      Serial.println("TIMEOUT!");
      break; 
    }
    delay(100);
  }

  smartDelay(waktuTunggu); 
  
  // 3. Tutup Gerbang
  gateServo.write(posClose);
  servoState = 0; // Status TUTUP
  
  // Kirim data ke Antares bahwa gerbang TERTUTUP
  sendLoRaPacket(); 
  
  Serial.println("Gerbang Tutup");
  lcd.setCursor(0, 1);
  lcd.print("                "); 
}

void smartDelay(unsigned long ms) {
  unsigned long start = millis();
  while (millis() - start < ms) {
    lora.update(); 
  }
}

long getDistance(int trigPin, int echoPin) {
  digitalWrite(trigPin, LOW); delayMicroseconds(2);
  digitalWrite(trigPin, HIGH); delayMicroseconds(10);
  digitalWrite(trigPin, LOW);
  long duration = pulseIn(echoPin, HIGH, 30000); 
  if (duration == 0) return 999; 
  return duration * 0.034 / 2;
}