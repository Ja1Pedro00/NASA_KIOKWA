// Heltec WiFi LoRa 32 V3.2 (ESP32-S3) + u-blox M10 + BMP180
// Start/Stop por botao: inicia somente ao pressionar; pausa ao pressionar novamente.

#include <Arduino.h>
#include <TinyGPSPlus.h>
#include <Wire.h>
#include <Adafruit_BMP085.h>

// ====== PINOS ======
#define GNSS_RX   40     // ESP32-S3 RX (recebe do TX do GNSS)
#define GNSS_TX   39     // ESP32-S3 TX (envia ao RX do GNSS)
#define I2C_SDA   41
#define I2C_SCL   42
#define BUTTON_PIN 4     // Botao para GND (INPUT_PULLUP). J3: GPIO4 (rosa), par ao GND

// ====== OBJETOS ======
HardwareSerial GNSS(1);
TinyGPSPlus gps;
Adafruit_BMP085 bmp;

// ====== ESTADO ======
volatile uint8_t svGPS=0, svGLONASS=0, svBDS=0, svGAL=0;
String nmeaLine;
bool sawGGA=false, sawRMC=false;
uint32_t lastGGAms=0, lastRMCms=0;
char rmcStatus='?';
int  ggaFix=-1;

uint32_t tPrint=0;

// controle de medicao via botao
bool measuring=false;              // começa parado
int  btnStable=HIGH, lastRaw=HIGH; // INPUT_PULLUP: repouso = HIGH
uint32_t lastEdgeMs=0;
const uint16_t DEBOUNCE_MS=40;

// ====== FUNCOES ======
void parseGSV(const String& l){
  String talker = l.substring(1,3); // GP/GL/GA/GB/BD
  int c1=l.indexOf(','), c2=l.indexOf(',',c1+1),
      c3=l.indexOf(',',c2+1), c4=l.indexOf(',',c3+1);
  if (c3<0||c4<0) return;
  int nsat = l.substring(c3+1,c4).toInt();
  if (nsat<=0) return;
  if (talker=="GP") svGPS = nsat;
  else if (talker=="GL") svGLONASS = nsat;
  else if (talker=="GA") svGAL = nsat;
  else if (talker=="GB" || talker=="BD") svBDS = nsat;
}

void parseRMC(const String& l){
  int c1=l.indexOf(','); if (c1<0) return;
  int c2=l.indexOf(',', c1+1); if (c2<0) return;
  if (c2+1 < (int)l.length()) rmcStatus = l.charAt(c2+1); // 'A'/'V'
  sawRMC = true; lastRMCms = millis();
}

void parseGGA(const String& l){
  int start=0, end=0;
  for (int field=0; field<=6; field++){
    end = l.indexOf(',', start);
    if (end<0) end = l.length();
    if (field==6) { ggaFix = l.substring(start, end).toInt(); break; }
    start = end + 1;
  }
  sawGGA = true; lastGGAms = millis();
}

void parseNMEAline(const String& l){
  if (l.indexOf("GSV")>0) parseGSV(l);
  if (l.indexOf("RMC")>0) parseRMC(l);
  if (l.indexOf("GGA")>0) parseGGA(l);
}

void pumpGNSS(){
  while (GNSS.available()){
    char c = GNSS.read();
    gps.encode(c);
    if (c=='\n' || c=='\r'){
      if (nmeaLine.startsWith("$")) parseNMEAline(nmeaLine);
      nmeaLine="";
    } else {
      if (nmeaLine.length()<120) nmeaLine += c;
    }
  }
}

void startGNSS(){
  const long speeds[] = {115200, 57600, 38400, 9600};
  for (int i=0;i<4;i++){
    GNSS.begin(speeds[i], SERIAL_8N1, GNSS_RX, GNSS_TX);
    uint32_t t0=millis(), cnt=0;
    while (millis()-t0<2500){
      while (GNSS.available()){ gps.encode(GNSS.read()); cnt++; }
      delay(1);
    }
    if (cnt>200){ Serial.printf("GNSS baud=%ld\n", speeds[i]); return; }
    GNSS.end(); delay(50);
  }
  GNSS.begin(115200, SERIAL_8N1, GNSS_RX, GNSS_TX);
  Serial.println("GNSS baud nao detectado, usando 115200.");
}

inline void updateButton(){
  int raw = digitalRead(BUTTON_PIN);
  uint32_t now = millis();
  if (raw != lastRaw){ lastEdgeMs = now; lastRaw = raw; }
  if ((now - lastEdgeMs) >= DEBOUNCE_MS){
    if (raw != btnStable){
      btnStable = raw;
      if (btnStable == LOW){            // clique
        measuring = !measuring;         // alterna
        Serial.printf("MEDICOES: %s\n", measuring ? "INICIADAS" : "ENCERRADAS");
      }
    }
  }
}

// ====== SETUP/LOOP ======
void setup(){
  Serial.begin(115200);
  delay(200);

  pinMode(BUTTON_PIN, INPUT_PULLUP);

  startGNSS();

  Wire.begin(I2C_SDA, I2C_SCL);
  if (bmp.begin()) Serial.println("BMP180: OK.");
  else             Serial.println("BMP180: nao encontrado.");

  Serial.println("Aguardando botao para iniciar as medicoes...");
}

void loop(){
  pumpGNSS();
  updateButton();

  if (!measuring){ delay(5); return; }  // nada de aquisicao/impressao

  if (millis()-tPrint >= 1000){
    tPrint = millis();

    if (gps.location.isValid()){
      Serial.printf("GNSS FIX: lat=%.6f lon=%.6f sats=%u HDOP=%.1f alt=%.1f m age=%lums\n",
        gps.location.lat(), gps.location.lng(),
        gps.satellites.value(), gps.hdop.hdop(), gps.altitude.meters(),
        gps.location.age());
    } else {
      bool recentGGA = (millis()-lastGGAms) < 5000;
      bool recentRMC = (millis()-lastRMCms) < 5000;
      if (!recentGGA && !recentRMC)        Serial.println("GNSS: sem GGA/RMC recentes.");
      else if (recentRMC && rmcStatus=='V') Serial.println("GNSS: RMC status=V (sem fix).");
      else if (recentGGA && ggaFix==0)      Serial.println("GNSS: GGA fix=0 (sem fix).");
      else                                  Serial.println("GNSS: aguardando fix...");
    }

    Serial.printf("SV visiveis -> GPS=%u GLONASS=%u BDS=%u GALILEO=%u\n",
      svGPS, svGLONASS, svBDS, svGAL);

    float tC = bmp.readTemperature();
    float p_hPa = bmp.readPressure() / 100.0f;
    Serial.printf("BMP180 Temp: %.2f C\n", tC);
    Serial.printf("BMP180: %.2f hPa\n", p_hPa);
  }
}
