// Improlex — firmware LilyGO T-Watch S3
// Reçoit des messages du serveur (WebSocket), vibre, affiche le texte en très gros, confirme la réception.
// Émoticônes : images 240 x 240 gardées dans la montre (voir « Émoticônes » plus bas), affichées en plein écran.
//
// Écran : s'éteint après 2 min sans message ni appui ; se rallume à l'arrivée d'un message ou avec la couronne.
// Couronne (bouton latéral) :
//   - appui court  : écran éteint → le rallume ; sinon écran d'info (ID, Wi-Fi, serveur, batterie) 5 s
//   - appui long   : (1,5 s environ, géré par l'AXP2101) entre dans le menu ID ; chaque appui court
//                    fait défiler 1..MAX_WATCHES, un nouvel appui long valide et enregistre.
//   - appui 6 s     : extinction (matériel, valeur LilyGO)
#include <Arduino.h>
#include <vector>
#include <Wire.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <HTTPUpdate.h>
#include <Preferences.h>
#include <esp_partition.h>
#include <TFT_eSPI.h>
#include <U8g2_for_TFT_eSPI.h>
#include <XPowersLib.h>
#include <SensorDRV2605.hpp>
#include <WebSocketsClient.h>
#include <ArduinoJson.h>
#include <mbedtls/sha256.h>
#include "config.h"
#include "battery_cal.h"
#include "logo.h"
#define LOGO_BOTTOM 10

#ifdef SW_DEBUG
#define LOG(...) Serial.printf(__VA_ARGS__)
#else
#define LOG(...)
#endif

TFT_eSPI tft;
TFT_eSprite frame(&tft);  // rendu hors écran (pas de scintillement)
U8g2_for_TFT_eSPI u8f;
XPowersAXP2101 pmu;
SensorDRV2605 drv;
WebSocketsClient ws;
WiFiUDP udp;
Preferences prefs;

// ---------- État ----------
int watchId = 1;
String serverHost = "";
uint16_t serverPort = SERVER_PORT;
bool wsStarted = false, wsConnected = false;
String curText = "";
uint32_t msgAt = 0, lastBeat = 0, lastDraw = 0, infoUntil = 0;
uint32_t lastActivity = 0;  // dernier message ou appui couronne
bool screenOff = false;
bool batCalOk = false;
bool menuMode = false;
int menuId = 1;
uint32_t menuAt = 0;        // dernier appui dans le menu (sortie auto sans enregistrer)
#define MENU_TIMEOUT_MS 8000
volatile bool pmuIrq = false;
bool hasDrv = false;
uint8_t curBright = 0;
int lumPct = 100;            // luminosité réglée depuis l'admin (10..100 %), appliquée à tous les niveaux
bool idTaken = false;        // le serveur refuse ce numéro : une autre montre l'utilise déjà
long long lastMsgId = 0;     // dernier message affiché : renvoyé après un accusé perdu, il n'est pas revibré

// Wi-Fi : 3 réseaux mémorisés (préférences), écrits par l'installation USB ou depuis l'admin.
String wifiSsid[3], wifiPass[3];
bool hasWifi() { return !(wifiSsid[0].isEmpty() && wifiSsid[1].isEmpty() && wifiSsid[2].isEmpty()); }
int wifiSlot = -1;           // réseau en cours d'essai / utilisé
uint32_t wifiTryAt = 0;
#define WIFI_TRY_MS 15000    // temps laissé à un réseau avant de passer au suivant
#define SRV_WAIT_MS 60000    // Wi-Fi connecté mais Improlex introuvable : essai du réseau suivant (s'il y en a un autre)
uint32_t srvWaitAt = 0;      // début de l'attente d'Improlex sur le réseau actuel
int savedNet = 0;            // dernier réseau où Improlex a été trouvé : essayé en premier au démarrage
uint16_t lastDiscReason = 0; // raison de la dernière déconnexion Wi-Fi (introuvable, mot de passe refusé…)
// Test d'un réseau demandé par la Régie : aller-retour, la montre revient seule sur son réseau
#define TEST_TRY_MS    15000 // temps pour se connecter au réseau testé
#define TEST_LISTEN_MS 3000  // puis temps pour entendre l'annonce d'Improlex sur ce réseau
enum NetTest { NT_IDLE, NT_TRY, NT_LISTEN };
NetTest netTest = NT_IDLE;
int testSlot = -1, testFrom = -1, testRssi = 0;
uint32_t testAt = 0;
bool testHeard = false;      // annonce d'Improlex entendue pendant le test
volatile uint32_t gotIp = 0; // adresses IP obtenues (événement) : distingue la nouvelle connexion de l'ancienne
uint32_t testIp0 = 0;
struct { bool pending; int slot; bool ok; const char* why; int rssi; bool srv; } testRes = {};
int netReqTest = -1, netReqUse = -1;  // demandes de la Régie, exécutées par loop()

// Grille de texte FIXE : 12 colonnes x 8 lignes = 96 caractères (identique au simulateur et à la page public).
// Police à chasse fixe (accents OK). Coupure entre les mots ; un mot de plus de 12 lettres est coupé.
#define MSG_FONT  u8g2_font_inb21_mf
const int COLS = 12, ROWS = 8, CELL_W = 19, CELL_H = 27, GRID_X = 6, GRID_Y = 22;

const uint16_t C_BG = TFT_BLACK, C_TXT = TFT_WHITE, C_MUT = 0x7BEF, C_OK = 0x3E6F, C_BAD = 0xF2AA, C_ACC = 0xFE87;
const int W = 240, H = 240, MARGIN = 6;

// ---------- Matériel ----------
void IRAM_ATTR onPmu() { pmuIrq = true; }

void setBrightness(uint8_t v) {
  if (v == curBright) return;
  curBright = v;
  ledcWrite(0, (uint32_t)v * lumPct / 100);
}
void applyLum() { ledcWrite(0, (uint32_t)curBright * lumPct / 100); }

// Écran : extinction complète (rétroéclairage coupé + écran en veille) et réveil
void screenSleep() {
  if (screenOff) return;
  screenOff = true;
  setBrightness(0);
  tft.writecommand(0x10);  // ST7789 : sleep in
  pmu.disableALDO2();      // alimentation du rétroéclairage
}
void screenWake() {
  lastActivity = millis();
  if (!screenOff) return;
  screenOff = false;
  pmu.enableALDO2();
  tft.writecommand(0x11);  // sleep out
  delay(120);              // délai requis par le ST7789 après sleep out
}

void initPower() {
  // Séquence reprise de LilyGoLib::beginPower() (dépôt officiel)
  if (!pmu.init(Wire, PIN_I2C_SDA, PIN_I2C_SCL)) { LOG("PMU absent\n"); return; }
  pmu.setVbusVoltageLimit(XPOWERS_AXP2101_VBUS_VOL_LIM_4V36);
  pmu.setVbusCurrentLimit(XPOWERS_AXP2101_VBUS_CUR_LIM_900MA);
  pmu.setSysPowerDownVoltage(2600);
  pmu.setALDO1Voltage(3300);  // RTC
  pmu.setALDO2Voltage(3300);  // rétroéclairage
  pmu.setALDO3Voltage(3300);  // écran + tactile
  pmu.setALDO4Voltage(3300);  // radio LoRa (inutilisée)
  pmu.setBLDO2Voltage(3300);  // DRV2605 (vibration)
  pmu.disableDC2(); pmu.disableDC3(); pmu.disableDC4(); pmu.disableDC5();
  pmu.disableBLDO1(); pmu.disableCPUSLDO(); pmu.disableDLDO1(); pmu.disableDLDO2();
  pmu.enableALDO1(); pmu.enableALDO2(); pmu.enableALDO3();
  pmu.disableALDO4();         // LoRa coupée : économie de batterie
  pmu.enableBLDO2();
  pmu.setPowerKeyPressOffTime(XPOWERS_POWEROFF_6S);
  pmu.setPowerKeyPressOnTime(XPOWERS_POWERON_1S);   // 1 s pour allumer : pas d'allumage accidentel dans un sac
  pmu.disableTSPinMeasure();
  pmu.enableBattDetection(); pmu.enableVbusVoltageMeasure(); pmu.enableBattVoltageMeasure(); pmu.enableSystemVoltageMeasure();
  pmu.setChargingLedMode(XPOWERS_CHG_LED_OFF);
  pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
  pmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ | XPOWERS_AXP2101_PKEY_LONG_IRQ);
  pmu.clearIrqStatus();
  pmu.setPrechargeCurr(XPOWERS_AXP2101_PRECHARGE_50MA);
  pmu.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_125MA);  // ne pas augmenter (recommandation LilyGO)
  pmu.setChargerTerminationCurr(XPOWERS_AXP2101_CHG_ITERM_25MA);
  pmu.setChargeTargetVoltage(XPOWERS_AXP2101_CHG_VOL_4V35);
  pinMode(PIN_PMU_INT, INPUT_PULLUP);
  attachInterrupt(PIN_PMU_INT, onPmu, FALLING);
}

void initHaptic() {
  delay(10);
  hasDrv = drv.init(Wire, PIN_I2C_SDA, PIN_I2C_SCL);
  if (!hasDrv) { LOG("DRV2605 absent\n"); return; }
  drv.selectLibrary(1);
  drv.setMode(DRV2605_MODE_INTTRIG);
  drv.useERM();
}

// Vibration "message" : impulsions longues à pleine puissance (mode temps réel du DRV2605),
// pilotées sans bloquer par hapticTick() dans loop().
// Garde-fous : réglages bornés à la compilation + coupure forcée du moteur après MOTOR_MAX_MS
static_assert(BUZZ_ON_MS <= 1000, "BUZZ_ON_MS trop long (max 1000 ms) : risque d'échauffement du moteur");
static_assert(BUZZ_POWER >= 10 && BUZZ_POWER <= 100, "BUZZ_POWER doit être entre 10 et 100");
static_assert(BUZZ_COUNT >= 1 && BUZZ_COUNT <= 5, "BUZZ_COUNT doit être entre 1 et 5");
#define MOTOR_MAX_MS 3000
bool motorOn = false;
uint32_t motorSince = 0;
int buzzStep = -1;          // -1 = inactif ; pair = moteur ON, impair = pause
uint32_t buzzStepAt = 0;
void motor(bool on) {
  motorOn = on; motorSince = millis();
  if (on) { drv.setMode(DRV2605_MODE_REALTIME); drv.setRealtimeValue((uint8_t)(0x7F * BUZZ_POWER / 100)); }  // 0x7F = pleine échelle
  else    { drv.setRealtimeValue(0x00); drv.setMode(DRV2605_MODE_INTTRIG); }
}
void buzzMessage() {
  if (!hasDrv) return;
  buzzStep = 0; buzzStepAt = millis(); motor(true);
}
void hapticTick() {
  // Sécurité : quoi qu'il arrive, le moteur ne reste jamais allumé plus de MOTOR_MAX_MS
  if (motorOn && millis() - motorSince > MOTOR_MAX_MS) { motor(false); buzzStep = -1; return; }
  if (buzzStep < 0) return;
  uint32_t dur = (buzzStep % 2 == 0) ? BUZZ_ON_MS : BUZZ_OFF_MS;
  if (millis() - buzzStepAt < dur) return;
  buzzStep++; buzzStepAt = millis();
  if (buzzStep >= BUZZ_COUNT * 2 - 1) { motor(false); buzzStep = -1; return; }
  motor(buzzStep % 2 == 0);
}
void buzzShort() {
  if (!hasDrv || buzzStep >= 0) return;
  drv.setWaveform(0, 1); drv.setWaveform(1, 0); drv.run();
}

int batteryPercent() {
  if (!pmu.isBatteryConnect()) return -1;
  int p = pmu.getBatteryPercent();
  return (p < 0 || p > 100) ? -1 : p;
}

// ---------- Émoticônes : stockage ----------
// Zone « ffat » de la mémoire flash (9,9 Mo, inutilisée par ailleurs ; séparée du firmware et des réglages) :
//   - 64 Ko réservés au début : bloc Wi-Fi écrit par l'installation USB (voir applyInstallConfig) ;
//   - puis 86 emplacements de 29 secteurs : 36 pour les émoticônes de base (emplacement i = image de base i,
//     jamais effacés), 50 pour les images importées (cache : la plus ancienne hors banque active est remplacée).
// Emplacement = en-tête de 64 octets + image 240 x 240 en RGB565 (octet fort en premier, format du sprite).
// L'en-tête est écrit EN DERNIER, après vérification de l'empreinte : une image incomplète n'est jamais affichée.
#define EMO_OFF      0x10000
#define EMO_SECTOR   4096
#define EMO_SLOT     (29 * EMO_SECTOR)
#define EMO_HDR      64
#define EMO_PIX      (240 * 240 * 2)
#define EMO_BASE     36
#define EMO_IMP      50
#define EMO_SLOTS    (EMO_BASE + EMO_IMP)
#define EMO_KEYLEN   16
static_assert(EMO_HDR + EMO_PIX <= EMO_SLOT, "emplacement trop petit");
struct EmoHdr { char magic[4]; uint8_t ver, pad[3]; char key[EMO_KEYLEN]; uint32_t seq; uint8_t rsv[36]; };
static_assert(sizeof(EmoHdr) == EMO_HDR, "en-tête de 64 octets");

const esp_partition_t* emoPart = nullptr;
char emoKey[EMO_SLOTS][EMO_KEYLEN + 1];  // clé de l'image de chaque emplacement ("" = vide)
uint32_t emoSeq[EMO_SLOTS], emoSeqMax = 0;
int curEmo = -1;                         // emplacement affiché (-1 : texte)
static uint8_t emoBuf[EMO_SECTOR];       // tampon en RAM interne (lecture / écriture flash)

size_t emoAddr(int slot) { return EMO_OFF + (size_t)slot * EMO_SLOT; }
bool isKey(const char* k) {
  if (strlen(k) != EMO_KEYLEN) return false;
  for (int i = 0; i < EMO_KEYLEN; i++) if (!isxdigit((uint8_t)k[i]) || isupper((uint8_t)k[i])) return false;
  return true;
}
void emoInit() {
  const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, NULL);
  if (!p || p->size < EMO_OFF + (size_t)EMO_SLOTS * EMO_SLOT) { LOG("Émoticônes : zone absente ou trop petite\n"); return; }
  emoPart = p;
  for (int i = 0; i < EMO_SLOTS; i++) {
    EmoHdr h; emoKey[i][0] = 0; emoSeq[i] = 0;
    if (esp_partition_read(p, emoAddr(i), &h, sizeof h) != ESP_OK) continue;
    if (memcmp(h.magic, "SWEM", 4) || h.ver != 1) continue;
    memcpy(emoKey[i], h.key, EMO_KEYLEN); emoKey[i][EMO_KEYLEN] = 0;
    if (!isKey(emoKey[i])) { emoKey[i][0] = 0; continue; }
    emoSeq[i] = h.seq; emoSeqMax = max(emoSeqMax, h.seq);
  }
}
int emoFind(const char* key) {
  if (!emoPart || !isKey(key)) return -1;
  for (int i = 0; i < EMO_SLOTS; i++) if (!strcmp(emoKey[i], key)) return i;
  return -1;
}
// Copie l'image de l'emplacement dans le sprite (plein écran)
bool drawEmo(int slot) {
  uint8_t* px = (uint8_t*)frame.getPointer();
  if (!emoPart || !px || !emoKey[slot][0]) return false;
  for (size_t off = 0; off < EMO_PIX; off += EMO_SECTOR) {
    size_t n = min((size_t)EMO_SECTOR, (size_t)EMO_PIX - off);
    if (esp_partition_read(emoPart, emoAddr(slot) + EMO_HDR + off, emoBuf, n) != ESP_OK) return false;
    memcpy(px + off, emoBuf, n);
  }
  return true;
}

// ---------- Affichage ----------
// Découpe en lignes de COLS caractères max (UTF-8 : on compte les caractères, pas les octets).
std::vector<std::vector<String>> wrapGrid(const String& txt) {
  std::vector<std::vector<String>> lines;  // chaque ligne = liste de caractères UTF-8
  std::vector<String> line, word;
  auto flushWord = [&]() {
    if (word.empty()) return;
    if (!line.empty() && line.size() + 1 + word.size() <= (size_t)COLS) { line.push_back(" "); line.insert(line.end(), word.begin(), word.end()); }
    else {
      if (!line.empty()) { lines.push_back(line); line.clear(); }
      while (word.size() > (size_t)COLS) { lines.emplace_back(word.begin(), word.begin() + COLS); word.erase(word.begin(), word.begin() + COLS); }
      line = word;
    }
    word.clear();
  };
  for (size_t i = 0; i < txt.length();) {
    uint8_t c = txt[i];
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    String ch = txt.substring(i, i + n); i += n;
    if (ch == " " || ch == "\t") flushWord();
    else if (ch == "\n") { flushWord(); lines.push_back(line); line.clear(); }
    else word.push_back(ch);
  }
  flushWord();
  lines.push_back(line);
  while (!lines.empty() && lines.back().empty()) lines.pop_back();
  return lines;
}

void drawTopBar() {
  u8f.setFont(u8g2_font_helvB10_tf);
  u8f.setForegroundColor(C_ACC);
  u8f.setCursor(MARGIN, 14);
  u8f.print(String(watchId));
  frame.fillCircle(30, 9, 3, wsConnected && !idTaken ? C_OK : C_BAD);
  int b = batteryPercent();
  if (b >= 0) {
    String s = String(b) + "%";
    u8f.setForegroundColor(b < 20 ? C_BAD : C_MUT);
    u8f.setCursor(W - MARGIN - u8f.getUTF8Width(s.c_str()), 14);
    u8f.print(s);
  }
}

// Sans Improlex : sur quel réseau la montre est (ou essaie d'être)
void netLines(String& a, String& b) {
  int i = netTest != NT_IDLE ? testSlot : wifiSlot;
  b = i >= 0 ? "Wi-Fi " + String(i + 1) + " : " + wifiSsid[i] : String();
  if (!hasWifi()) { a = "Aucun Wi-Fi"; b = ""; }
  else if (netTest != NT_IDLE) a = "Test du reseau " + String(testSlot + 1);
  else if (!WiFi.isConnected()) a = "Connexion au Wi-Fi...";
  else a = "Recherche d'Improlex...";
}
void drawNetStatus() {
  String l[2]; netLines(l[0], l[1]);
  u8f.setFont(u8g2_font_helvR10_tf);
  u8f.setForegroundColor(C_MUT);
  for (int k = 0; k < 2; k++) {
    String& t = l[k];
    while (t.length() > 3 && u8f.getUTF8Width(t.c_str()) > W - 2 * MARGIN) t = t.substring(0, t.length() - 3) + "..";
    u8f.setCursor((W - u8f.getUTF8Width(t.c_str())) / 2, 200 + k * 20); u8f.print(t);
  }
}

void drawMessage() {
  if (curText.isEmpty()) {
    u8f.setFont(u8g2_font_fub42_tf);
    u8f.setForegroundColor(0x2104);
    String s = String(watchId);
    u8f.setCursor((W - u8f.getUTF8Width(s.c_str())) / 2, H / 2 + 20);
    u8f.print(s);
    if (!wsConnected) drawNetStatus();
    return;
  }
  auto lines = wrapGrid(curText);
  if ((int)lines.size() > ROWS) lines.resize(ROWS);
  int r0 = (ROWS - (int)lines.size()) / 2;
  u8f.setFont(MSG_FONT);
  u8f.setForegroundColor(C_TXT);
  int asc = u8f.getFontAscent(), desc = -u8f.getFontDescent();
  int baseOff = (CELL_H - (asc + desc)) / 2 + asc;  // texte centré verticalement dans la case
  for (int r = 0; r < (int)lines.size(); r++) {
    auto& l = lines[r];
    int c0 = (COLS - (int)l.size()) / 2;
    for (int c = 0; c < (int)l.size(); c++) {
      int cw = u8f.getUTF8Width(l[c].c_str());
      u8f.setCursor(GRID_X + (c0 + c) * CELL_W + (CELL_W - cw) / 2, GRID_Y + (r0 + r) * CELL_H + baseOff);
      u8f.print(l[c]);
    }
  }
}

String emoInfo();
void drawInfo() {
  u8f.setFont(u8g2_font_helvB14_tf);
  int y = 40;
  auto row = [&](const String& k, const String& v, uint16_t col) {
    u8f.setForegroundColor(C_MUT); u8f.setCursor(MARGIN + 4, y); u8f.print(k);
    u8f.setForegroundColor(col); u8f.setCursor(100, y); u8f.print(v); y += 26;
  };
  row("Montre", String(watchId), C_ACC);
  row("Wi-Fi", WiFi.isConnected() ? WiFi.localIP().toString() : String(hasWifi() ? "..." : "aucun"), WiFi.isConnected() ? C_OK : C_BAD);
  row("Serveur", wsConnected ? serverHost + ":" + String(serverPort) : (serverHost.isEmpty() ? String("recherche") : serverHost + " ..."), wsConnected ? C_OK : C_BAD);
  int b = batteryPercent();
  // pourcentage (jauge) + tension mesurée directement (fiable même si la jauge se trompe)
  String bat = b >= 0 ? String(b) + "% " : String("? ");
  bat += String(pmu.getBattVoltage() / 1000.0f, 2) + "V";
  if (pmu.isCharging()) bat += " +";
  if (!batCalOk) bat += " !";
  row("Batterie", bat, C_TXT);
  // Émoticônes : banque active et images présentes (nom raccourci pour tenir dans la largeur)
  String bank = emoInfo();
  while (bank.length() > 3 && u8f.getUTF8Width(bank.c_str()) > W - 100 - MARGIN) bank = bank.substring(0, bank.length() - 3) + "..";
  row("Banque", bank, C_TXT);
  row("Version", FW_VERSION, C_MUT);
  // Logo centré sous la version, décollé du bas de l'écran (LOGO_BOTTOM px de marge ; les lignes de texte finissent vers y=174)
  frame.setSwapBytes(true);   // LOGO est en RGB565 standard
  frame.pushImage((W - LOGO_W) / 2, H - LOGO_H - LOGO_BOTTOM, LOGO_W, LOGO_H, LOGO);
  frame.setSwapBytes(false);
}

void drawMenu() {
  u8f.setFont(u8g2_font_helvB14_tf);
  u8f.setForegroundColor(C_MUT);
  const char* t = "Numero de montre";
  u8f.setCursor((W - u8f.getUTF8Width(t)) / 2, 40); u8f.print(t);
  u8f.setFont(u8g2_font_fub42_tf);
  u8f.setForegroundColor(C_ACC);
  String s = String(menuId);
  u8f.setCursor((W - u8f.getUTF8Width(s.c_str())) / 2, 150); u8f.print(s);
  u8f.setFont(u8g2_font_helvR10_tf);
  u8f.setForegroundColor(C_MUT);
  const char* a = "appui court: suivant";
  const char* b = "appui long: valider";
  u8f.setCursor((W - u8f.getUTF8Width(a)) / 2, 200); u8f.print(a);
  u8f.setCursor((W - u8f.getUTF8Width(b)) / 2, 220); u8f.print(b);
}

// Numéro refusé par le serveur (une autre montre l'a déjà) : à changer avec la couronne
void drawTaken() {
  drawTopBar();
  u8f.setFont(u8g2_font_helvB14_tf);
  u8f.setForegroundColor(C_BAD);
  const char* t = "Numero deja pris";
  u8f.setCursor((W - u8f.getUTF8Width(t)) / 2, 70); u8f.print(t);
  u8f.setFont(u8g2_font_fub42_tf);
  u8f.setForegroundColor(C_ACC);
  String s = String(watchId);
  u8f.setCursor((W - u8f.getUTF8Width(s.c_str())) / 2, 150); u8f.print(s);
  u8f.setFont(u8g2_font_helvR10_tf);
  u8f.setForegroundColor(C_MUT);
  const char* a = "appui long : changer";
  u8f.setCursor((W - u8f.getUTF8Width(a)) / 2, 210); u8f.print(a);
}

void render() {
  frame.fillSprite(C_BG);
  u8f.begin(frame);
  u8f.setFontMode(1);
  if (menuMode) drawMenu();
  else if (millis() < infoUntil) drawInfo();
  else if (idTaken) drawTaken();
  else if (curEmo >= 0 && drawEmo(curEmo)) {}  // émoticône : plein écran, sans barre du haut
  else { drawTopBar(); drawMessage(); }
  frame.pushSprite(0, 0);
  lastDraw = millis();
}

// ---------- Réseau ----------
void wsSend(JsonDocument& d) {
  String s; serializeJson(d, s); ws.sendTXT(s);
}
void sendHello() {
  JsonDocument d; d["type"] = "hello"; d["id"] = watchId; d["battery"] = batteryPercent(); d["fw"] = FW_VERSION;
  d["mv"] = pmu.getBattVoltage(); d["chg"] = pmu.isCharging(); d["usb"] = pmu.isVbusIn();
  JsonArray nets = d["wifi"].to<JsonArray>();
  for (int i = 0; i < 3; i++) nets.add(wifiSsid[i]);   // noms seulement, jamais les mots de passe
  d["slot"] = WiFi.isConnected() ? wifiSlot : -1;
  d["rssi"] = WiFi.RSSI();
  d["lum"] = lumPct;
  d["emoCap"] = emoPart != nullptr;  // le serveur répond par la liste des émoticônes à avoir (emo-sync)
  d["mac"] = WiFi.macAddress();      // distingue une montre qui revient d'une autre montre avec le même numéro
  d["netCap"] = true;                // sait tester un réseau et passer sur un autre (wifi-test, wifi-use)
  wsSend(d);
}
void sendTestResult() {
  if (!testRes.pending) return;
  JsonDocument d; d["type"] = "wifi-result"; d["slot"] = testRes.slot; d["ok"] = testRes.ok;
  d["why"] = testRes.why; d["rssi"] = testRes.rssi; d["srv"] = testRes.srv;
  wsSend(d);
  testRes.pending = false;
}
bool otaRequested = false, otaRunning = false;
int otaLastPct = -1;
uint32_t serverSeenAt = 0;   // dernière annonce reçue du serveur actuel
void sendOta(const char* state, int pct = -1, const String& err = "") {
  JsonDocument d; d["type"] = "ota"; d["state"] = state;
  if (pct >= 0) d["pct"] = pct;
  if (err.length()) d["err"] = err;
  wsSend(d);
}

// ---------- Wi-Fi ----------
void loadWifi() {
  for (int i = 0; i < 3; i++) {
    wifiSsid[i] = prefs.getString(("s" + String(i)).c_str(), "");
    wifiPass[i] = prefs.getString(("p" + String(i)).c_str(), "");
  }
}
// Réseaux écrits par l'installation USB d'Improlex : bloc "SWCF" au début de la partition ffat (inutilisée).
// Appliqué une seule fois au démarrage (enregistré dans les préférences), puis effacé.
// Format, identique à wifiBlock() dans install.go :
//   "SWCF" | version 1 | nombre | 3 x (nom 33 octets + mot de passe 65 octets, terminés par 0) | CRC32 (IEEE)
#define CFG_NET_SZ (33 + 65)
#define CFG_SIZE   (6 + 3 * CFG_NET_SZ + 4)
static uint32_t crc32ieee(const uint8_t* p, size_t n) {
  uint32_t c = 0xFFFFFFFF;
  while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & (0 - (c & 1))); }
  return ~c;
}
void applyInstallConfig() {
  const esp_partition_t* part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, NULL);
  if (!part) return;
  static uint8_t b[CFG_SIZE];
  if (esp_partition_read(part, 0, b, CFG_SIZE) != ESP_OK) return;
  if (memcmp(b, "SWCF", 4) || b[4] != 1) return;
  uint32_t crc; memcpy(&crc, b + CFG_SIZE - 4, 4);
  if (crc != crc32ieee(b, CFG_SIZE - 4)) return;
  for (int i = 0; i < 3; i++) {
    uint8_t* n = b + 6 + i * CFG_NET_SZ;
    n[32] = 0; n[33 + 64] = 0;   // champs toujours terminés
    prefs.putString(("s" + String(i)).c_str(), String((const char*)n));
    prefs.putString(("p" + String(i)).c_str(), String((const char*)n + 33));
  }
  esp_partition_erase_range(part, 0, 4096);
  LOG("Wi-Fi reçus de l'installation USB : %d\n", b[5]);
}

void wifiJoin(int i) {
  wifiSlot = i;
  WiFi.disconnect();
  WiFi.begin(wifiSsid[i].c_str(), wifiPass[i].c_str());
  wifiTryAt = srvWaitAt = millis();
  lastDiscReason = 0;
  LOG("Wi-Fi : essai réseau %d (%s)\n", i + 1, wifiSsid[i].c_str());
}
void wifiTryNext() {
  for (int k = 1; k <= 3; k++) {
    int i = (wifiSlot + k + 3) % 3;
    if (!wifiSsid[i].isEmpty()) { wifiJoin(i); return; }
  }
}
bool otherNet() {
  for (int i = 0; i < 3; i++) if (i != wifiSlot && !wifiSsid[i].isEmpty()) return true;
  return false;
}
void wifiTick() {
  if (netTest != NT_IDLE) return;   // le test d'un réseau gère le Wi-Fi lui-même
  uint32_t now = millis();
  if (!WiFi.isConnected()) { if (now - wifiTryAt > WIFI_TRY_MS) wifiTryNext(); return; }
  wifiTryAt = now;
  // Connectée au Wi-Fi mais Improlex n'est pas sur ce réseau : on essaie les autres (une montre ne reste jamais perdue)
  if (wsConnected) srvWaitAt = now;
  else if (now - srvWaitAt > SRV_WAIT_MS && otherNet()) {
    LOG("Improlex introuvable sur le réseau %d : réseau suivant\n", wifiSlot + 1);
    wifiTryNext();
  }
}

// Test d'un réseau (Régie) : la montre quitte Improlex, essaie le réseau, écoute l'annonce d'Improlex, puis revient.
// Le résultat est envoyé à la reconnexion (wifi-result).
void netTestEnd(bool ok, const char* why) {
  testRes = { true, testSlot, ok, why, ok ? testRssi : 0, testHeard };
  LOG("Test réseau %d : %s %s\n", testSlot + 1, ok ? "OK" : "échec", why);
  netTest = NT_IDLE;
  wifiJoin(testFrom);
  render();
}
void netTick() {
  if (netReqUse >= 0) {   // passer sur un autre réseau : si Improlex n'y est pas, wifiTick() reprend les autres
    int i = netReqUse; netReqUse = -1;
    if (wsStarted) ws.disconnect();
    wifiJoin(i);
    render();
  }
  if (netReqTest >= 0) {
    testSlot = netReqTest; netReqTest = -1;
    testFrom = wifiSlot; testHeard = false;
    if (wsStarted) ws.disconnect();
    wifiJoin(testSlot);
    netTest = NT_TRY; testAt = millis(); testIp0 = gotIp;
    render();
  }
  if (netTest == NT_TRY) {
    // connectée au réseau testé (et pas encore à l'ancien, dont la déconnexion arrive un peu après)
    if (gotIp != testIp0 && WiFi.isConnected()) { testRssi = WiFi.RSSI(); testHeard = false; netTest = NT_LISTEN; testAt = millis(); }
    else if (millis() - testAt > TEST_TRY_MS) {
      uint16_t r = lastDiscReason;
      netTestEnd(false, r == WIFI_REASON_NO_AP_FOUND ? "absent"
        : (r == WIFI_REASON_AUTH_FAIL || r == WIFI_REASON_HANDSHAKE_TIMEOUT || r == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || r == WIFI_REASON_AUTH_EXPIRE) ? "refused" : "fail");
    }
  } else if (netTest == NT_LISTEN && (testHeard || millis() - testAt > TEST_LISTEN_MS)) {
    netTestEnd(true, "");
  }
}

// ---------- Émoticônes : téléchargement ----------
// Le serveur envoie {type:"emo-sync", bank, base:[36 clés], keys:[clés de la banque active]} à la connexion et à
// chaque changement. La montre télécharge ce qui lui manque (GET /emo/<clé>.bin), une image après l'autre, par petits
// morceaux dans loop() : les messages restent prioritaires (au pire quelques dizaines de ms de retard ; jusqu'à 1 s
// si le serveur ne répond pas à l'ouverture d'un téléchargement).
// Elle renvoie {type:"emo-state", base, imp, done, total, err} après chaque image.
String emoBank = "";                 // banque active (écran d'info)
String wantBase[EMO_BASE];           // clés attendues dans les emplacements de base
std::vector<String> wantKeys;        // clés de la banque active
struct EmoJob { int slot; String key; uint8_t tries; };
std::vector<EmoJob> emoJobs;
size_t emoJobIdx = 0;
int emoDone = 0, emoTotal = 0;
String emoErr = "";
enum { DL_IDLE, DL_HEAD, DL_BODY } dlState = DL_IDLE;
WiFiClient dlCli;
uint32_t dlPos = 0, dlErased = 0, dlAt = 0, dlRetryAt = 0;
String dlHead;
mbedtls_sha256_context dlSha;

int emoHave() { int n = 0; for (auto& k : wantKeys) if (emoFind(k.c_str()) >= 0) n++; return n; }
String emoInfo() {
  if (!emoPart) return "-";
  if (emoBank.isEmpty()) return "?";
  String s = emoBank + " " + String(emoHave()) + "/" + String(wantKeys.size());
  if (emoJobIdx < emoJobs.size()) s += " ...";
  return s;
}
void emoSendState() {
  if (!emoPart || !wsConnected) return;
  JsonDocument d; d["type"] = "emo-state";
  JsonArray b = d["base"].to<JsonArray>(), im = d["imp"].to<JsonArray>();
  for (int i = 0; i < EMO_BASE; i++) b.add(emoKey[i]);
  for (int i = EMO_BASE; i < EMO_SLOTS; i++) im.add(emoKey[i]);
  d["done"] = emoDone; d["total"] = emoTotal;
  if (emoErr.length()) d["err"] = emoErr;
  wsSend(d);
}
void dlStop() { if (dlState != DL_IDLE) { dlCli.stop(); mbedtls_sha256_free(&dlSha); } dlState = DL_IDLE; }
// Efface le début d'un emplacement : son en-tête disparaît, l'image n'existe plus
void emoForget(int slot) {
  if (slot == curEmo) { curEmo = -1; if (!screenOff) render(); }
  esp_partition_erase_range(emoPart, emoAddr(slot), EMO_SECTOR);
  emoKey[slot][0] = 0; emoSeq[slot] = 0;
}
// Liste des téléchargements : images de base qui diffèrent, images de la banque active absentes
void emoPlan() {
  dlStop();
  emoJobs.clear(); emoJobIdx = 0; emoDone = 0; emoErr = "";
  if (!emoPart) return;
  for (int i = 0; i < EMO_BASE; i++)
    if (isKey(wantBase[i].c_str()) && strcmp(emoKey[i], wantBase[i].c_str())) emoJobs.push_back({i, wantBase[i], 0});
  bool keep[EMO_SLOTS] = {false};
  for (auto& k : wantKeys) { int s = emoFind(k.c_str()); if (s >= EMO_BASE) keep[s] = true; }
  if (curEmo >= EMO_BASE) keep[curEmo] = true;   // jamais l'image affichée en ce moment
  for (auto& k : wantKeys) {
    if (!isKey(k.c_str()) || emoFind(k.c_str()) >= 0) continue;
    bool dup = false;
    for (auto& j : emoJobs) if (j.key == k) dup = true;
    if (dup) continue;
    int v = -1;   // emplacement libre, sinon le plus ancien hors banque active
    for (int s = EMO_BASE; s < EMO_SLOTS; s++) {
      if (keep[s]) continue;
      if (!emoKey[s][0]) { v = s; break; }
      if (v < 0 || emoSeq[s] < emoSeq[v]) v = s;
    }
    if (v < 0) break;
    keep[v] = true;
    emoJobs.push_back({v, k, 0});
  }
  emoTotal = emoJobs.size();
  LOG("Émoticônes : %d à télécharger\n", emoTotal);
}
void dlFail(const char* why) {
  LOG("Émoticônes : échec %s\n", why);
  dlStop();
  EmoJob& j = emoJobs[emoJobIdx];
  if (++j.tries >= 3) { emoErr = why; emoJobIdx++; emoSendState(); }   // abandonnée jusqu'au prochain emo-sync
  dlRetryAt = millis() + 2000;
}
void emoTick() {
  if (!emoPart || emoJobIdx >= emoJobs.size()) return;
  EmoJob& j = emoJobs[emoJobIdx];
  if (dlState == DL_IDLE) {
    if ((int32_t)(millis() - dlRetryAt) < 0) return;
    emoForget(j.slot);
    dlErased = EMO_SECTOR; dlPos = 0; dlHead = "";
    if (!dlCli.connect(serverHost.c_str(), serverPort, 1000)) { dlFail("serveur injoignable"); return; }
    dlCli.printf("GET /emo/%s.bin HTTP/1.0\r\nHost: %s\r\n\r\n", j.key.c_str(), serverHost.c_str());
    mbedtls_sha256_init(&dlSha); mbedtls_sha256_starts_ret(&dlSha, 0);
    dlState = DL_HEAD; dlAt = millis();
    return;
  }
  if (millis() - dlAt > 10000) { dlFail("delai depasse"); return; }
  if (dlState == DL_HEAD) {
    while (dlCli.available()) {
      dlHead += (char)dlCli.read(); dlAt = millis();
      if (dlHead.endsWith("\r\n\r\n")) {
        int sp = dlHead.indexOf(' ');
        if (sp < 0 || dlHead.substring(sp + 1, sp + 4) != "200") { dlFail("image refusee par le serveur"); return; }
        dlState = DL_BODY; return;
      }
      if (dlHead.length() > 1024) { dlFail("reponse invalide"); return; }
    }
    if (!dlCli.connected()) dlFail("connexion coupee");
    return;
  }
  // Corps : un morceau (4 Ko max) par passage dans loop(), secteurs effacés au fur et à mesure
  int n = dlCli.available();
  if (n <= 0) { if (!dlCli.connected()) dlFail("connexion coupee"); return; }
  n = dlCli.read(emoBuf, min((size_t)n, min((size_t)EMO_SECTOR, (size_t)(EMO_PIX - dlPos))));
  if (n <= 0) return;
  dlAt = millis();
  size_t base = emoAddr(j.slot), end = EMO_HDR + dlPos + n;
  while (dlErased < end) { esp_partition_erase_range(emoPart, base + dlErased, EMO_SECTOR); dlErased += EMO_SECTOR; }
  if (esp_partition_write(emoPart, base + EMO_HDR + dlPos, emoBuf, n) != ESP_OK) { dlFail("ecriture flash"); return; }
  mbedtls_sha256_update_ret(&dlSha, emoBuf, n);
  dlPos += n;
  if (dlPos < EMO_PIX) return;
  // Image complète : l'empreinte doit correspondre à la clé, puis l'en-tête est écrit (l'image devient visible)
  uint8_t sum[32]; mbedtls_sha256_finish_ret(&dlSha, sum);
  char hex[EMO_KEYLEN + 1];
  for (int i = 0; i < EMO_KEYLEN / 2; i++) sprintf(hex + 2 * i, "%02x", sum[i]);
  if (strcmp(hex, j.key.c_str())) { dlFail("image abimee"); return; }
  dlStop();
  EmoHdr h = {}; memcpy(h.magic, "SWEM", 4); h.ver = 1; memcpy(h.key, hex, EMO_KEYLEN); h.seq = ++emoSeqMax;
  if (esp_partition_write(emoPart, base, &h, sizeof h) != ESP_OK) { dlFail("ecriture flash"); return; }
  strcpy(emoKey[j.slot], hex); emoSeq[j.slot] = h.seq;
  emoDone++; emoJobIdx++;
  emoSendState();
  if (millis() < infoUntil) render();   // écran d'info : compteur à jour
}
// Régie › Réglages › Vider les imports : efface les images importées, puis retélécharge celles de la banque active
void emoWipe() {
  dlStop();
  for (int s = EMO_BASE; s < EMO_SLOTS; s++) if (emoKey[s][0]) emoForget(s);
  emoPlan();
  emoSendState();
}

// ---------- Mise à jour sans fil ----------
void drawCentered(const char* l1, const String& l2, uint16_t col) {
  frame.fillSprite(C_BG);
  u8f.begin(frame); u8f.setFontMode(1);
  u8f.setFont(u8g2_font_helvB14_tf); u8f.setForegroundColor(C_MUT);
  u8f.setCursor((W - u8f.getUTF8Width(l1)) / 2, 100); u8f.print(l1);
  u8f.setFont(u8g2_font_fub25_tf); u8f.setForegroundColor(col);
  u8f.setCursor((W - u8f.getUTF8Width(l2.c_str())) / 2, 150); u8f.print(l2);
  frame.pushSprite(0, 0);
}
void doOta() {
  int b = batteryPercent();
  if (!pmu.isVbusIn() && b < 50) { sendOta("refused", -1, "batterie " + String(b) + "% (50% minimum ou câble USB)"); return; }
  // Lancée depuis loop() (jamais depuis le callback WebSocket) ; moteur coupé avant de bloquer
  otaRunning = true;
  dlStop();
  motor(false); buzzStep = -1;
  sendOta("start");
  screenWake(); setBrightness(BRIGHT_FULL);
  drawCentered("Mise a jour", "0%", C_ACC);
  otaLastPct = -1;
  httpUpdate.rebootOnUpdate(false);
  httpUpdate.onProgress([](int cur, int total) {
    int pct = total > 0 ? (int)((int64_t)cur * 100 / total) : 0;
    if (pct == otaLastPct) return;
    otaLastPct = pct;
    drawCentered("Mise a jour", String(pct) + "%", C_ACC);
    if (pct % 10 == 0) sendOta("progress", pct);  // envoi seul, sans ws.loop() (pas de réentrance)
  });
  WiFiClient client;
  HTTPUpdateResult res = httpUpdate.update(client, serverHost, serverPort, "/firmware.bin");
  if (res == HTTP_UPDATE_OK) {
    sendOta("ok"); ws.loop();
    drawCentered("Mise a jour", "OK", C_OK);
    delay(800);
    ESP.restart();
  }
  String err = httpUpdate.getLastErrorString();
  sendOta("error", -1, err);
  drawCentered("Mise a jour", "ECHEC", C_BAD);
  delay(2000);
  otaRunning = false;
  render();
}

void onWs(WStype_t type, uint8_t* payload, size_t len) {
  switch (type) {
    case WStype_CONNECTED:
      wsConnected = true; idTaken = false; LOG("WS connecté\n"); sendHello(); emoSendState(); sendTestResult(); render();
      if (wifiSlot >= 0 && wifiSlot != savedNet) { savedNet = wifiSlot; prefs.putInt("net", savedNet); }
      break;
    case WStype_DISCONNECTED:
      dlStop();   // reprise à la reconnexion (le serveur renvoie emo-sync)
      if (wsConnected) { wsConnected = false; LOG("WS déconnecté\n"); render(); } break;
    case WStype_TEXT: {
      JsonDocument d;
      if (deserializeJson(d, payload, len)) return;
      const char* t = d["type"] | "";
      if (otaRunning) return;  // mise à jour en cours : on ignore tout
      if (!strcmp(t, "msg")) {
        long long id = d["msgId"] | 0LL;
        JsonDocument a; a["type"] = "ack"; a["msgId"] = id;
        if (id && id == lastMsgId) { wsSend(a); return; }   // déjà affiché (accusé perdu) : on confirme sans revibrer
        lastMsgId = id;
        buzzMessage();
        curText = String(d["text"] | "");
        curText.trim();
        curEmo = -1;
        msgAt = millis(); infoUntil = 0;
        screenWake();
        setBrightness(BRIGHT_FULL);
        render();
        wsSend(a);
      } else if (!strcmp(t, "img")) {
        // Émoticône : affichée seulement si elle est dans la montre ; sinon rien (ni vibration ni affichage)
        long long id = d["msgId"] | 0LL;
        int slot = emoFind(d["key"] | "");
        JsonDocument a; a["msgId"] = id;
        if (slot < 0) { a["type"] = "nack"; wsSend(a); return; }
        a["type"] = "ack";
        if (id && id == lastMsgId) { wsSend(a); return; }   // déjà affichée (accusé perdu) : on confirme sans revibrer
        lastMsgId = id;
        buzzMessage();
        curEmo = slot; curText = "";
        msgAt = millis(); infoUntil = 0;
        screenWake();
        setBrightness(BRIGHT_FULL);
        render();
        wsSend(a);
      } else if (!strcmp(t, "emo-sync")) {
        emoBank = String(d["bank"] | "");
        JsonArray b = d["base"], k = d["keys"];
        for (int i = 0; i < EMO_BASE; i++) wantBase[i] = i < (int)b.size() ? String(b[i] | "") : String();
        wantKeys.clear();
        for (JsonVariant v : k) if (wantKeys.size() < 36) wantKeys.push_back(String(v | ""));
        emoPlan();
        emoSendState();
      } else if (!strcmp(t, "emo-wipe")) {
        emoWipe();
      } else if (!strcmp(t, "wifi")) {
        // {slot 0..2, ssid, pass} ; ssid vide = effacer. Jamais le réseau utilisé en ce moment.
        int i = d["slot"] | -1;
        if (i < 0 || i > 2) return;
        if (WiFi.isConnected() && i == wifiSlot) { JsonDocument x; x["type"] = "wifi-refused"; wsSend(x); return; }
        wifiSsid[i] = String(d["ssid"] | ""); wifiPass[i] = String(d["pass"] | "");
        prefs.putString(("s" + String(i)).c_str(), wifiSsid[i]);
        prefs.putString(("p" + String(i)).c_str(), wifiPass[i]);
        buzzShort();
        sendHello();
      } else if (!strcmp(t, "wifi-test") || !strcmp(t, "wifi-use")) {
        // Régie : tester un réseau (aller-retour) ou passer dessus ; exécuté par loop() (netTick)
        int i = d["slot"] | -1;
        if (i < 0 || i > 2 || wifiSsid[i].isEmpty() || i == wifiSlot || netTest != NT_IDLE) return;
        if (!strcmp(t, "wifi-test")) netReqTest = i; else netReqUse = i;
      } else if (!strcmp(t, "lum")) {
        lumPct = constrain((int)(d["value"] | 100), 10, 100);
        prefs.putInt("lum", lumPct);
        if (!screenOff) applyLum();
        sendHello();
      } else if (!strcmp(t, "ota")) {
        otaRequested = true;   // exécutée par loop()
      } else if (!strcmp(t, "taken")) {
        // Une autre montre a déjà ce numéro : le serveur garde la première, celle-ci l'affiche
        idTaken = true; buzzShort(); render();
      } else if (!strcmp(t, "clear")) {
        curText = ""; curEmo = -1; lastMsgId = 0; if (!screenOff) setBrightness(BRIGHT_IDLE); render();
      }
      break;
    }
    default: break;
  }
}

void startWs() {
  ws.begin(serverHost.c_str(), serverPort, "/ws?role=watch");
  ws.onEvent(onWs);
  ws.setReconnectInterval(1500);
  ws.enableHeartbeat(10000, 4000, 2);  // détecte un lien mort en ~20 s
  wsStarted = true;
}

// Le serveur annonce "STAGEWATCH <port>" en UDP broadcast toutes les secondes.
void discover() {
  int n = udp.parsePacket();
  if (n <= 0) return;
  char buf[64]; int r = udp.read(buf, sizeof(buf) - 1); buf[r < 0 ? 0 : r] = 0;
  if (strncmp(buf, "STAGEWATCH", 10)) return;
  String ip = udp.remoteIP().toString();
  int p = atoi(buf + 10);  // "STAGEWATCH <port>"
  uint16_t port = (p > 0 && p < 65536) ? p : SERVER_PORT;
  if (netTest != NT_IDLE) { testHeard |= netTest == NT_LISTEN; return; }   // test d'un réseau : Improlex est là aussi, on ne s'y connecte pas
  bool same = ip == serverHost && port == serverPort;
  if (same) { serverSeenAt = millis(); return; }
  // Connecté : on ne change de serveur que si l'actuel ne s'annonce plus depuis 5 s
  // (évite d'osciller quand le Mac s'annonce par deux interfaces, ex. câble + Wi-Fi)
  if (wsConnected && millis() - serverSeenAt < 5000) return;
  {
    serverSeenAt = millis();
    LOG("Serveur trouvé : %s:%u\n", ip.c_str(), port);
    serverHost = ip;
    serverPort = port;
    if (wsStarted) ws.disconnect();
    startWs();
    render();
  }
}

// ---------- Couronne ----------
void handleButton() {
  if (!pmuIrq) return;
  pmuIrq = false;
  pmu.getIrqStatus();
  bool shortP = pmu.isPekeyShortPressIrq(), longP = pmu.isPekeyLongPressIrq();
  pmu.clearIrqStatus();
  if (!shortP && !longP) return;
  if (screenOff) {
    // écran éteint : l'appui court sert seulement à le rallumer (dernier message affiché)
    screenWake(); render(); setBrightness(BRIGHT_FULL); msgAt = millis();
    if (shortP) return;
  }
  screenWake();
  setBrightness(BRIGHT_FULL); msgAt = millis();
  if (menuMode) {
    menuAt = millis();
    if (shortP) { menuId = menuId % MAX_WATCHES + 1; buzzShort(); }
    if (longP) {
      menuMode = false;
      if (menuId != watchId) {
        watchId = menuId;
        idTaken = false;
        prefs.putInt("id", watchId);
        if (wsConnected) sendHello();  // le serveur rattache la montre au nouvel ID
      }
      buzzMessage();
    }
  } else {
    if (longP) { menuMode = true; menuId = watchId; menuAt = millis(); infoUntil = 0; buzzShort(); }
    else if (shortP) { infoUntil = (infoUntil && millis() < infoUntil) ? 0 : millis() + 5000; }  // 2e appui = retour accueil
  }
  render();
}

// Marqueur lu par le serveur pour afficher la version d'un firmware.bin déposé
extern "C" { __attribute__((used)) const char SWFW_TAG[] = "SWFW:" FW_VERSION; }

// ---------- Setup / loop ----------
void setup() {
#ifdef SW_DEBUG
  Serial.begin(115200);
#endif
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  initPower();
  initHaptic();

  ledcSetup(0, 1000, 8);
  ledcAttachPin(PIN_TFT_BL, 0);
  ledcWrite(0, 0);
  tft.init();
  tft.setRotation(2);  // orientation utilisée par LilyGO
  tft.fillScreen(C_BG);
  frame.setColorDepth(16);
  frame.createSprite(W, H);
  setBrightness(BRIGHT_IDLE);
  lastActivity = millis();

  (void)*(volatile const char*)SWFW_TAG;
  prefs.begin("stagewatch", false);
  batCalOk = calibrateBatteryOnce(pmu, prefs);
  watchId = constrain(prefs.getInt("id", 1), 1, MAX_WATCHES);
  lumPct = constrain(prefs.getInt("lum", 100), 10, 100);
  applyInstallConfig();
  emoInit();
  loadWifi();
  render();

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);          // latence minimale (au prix de la batterie)
  WiFi.setAutoReconnect(true);
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) { lastDiscReason = info.wifi_sta_disconnected.reason; },
               ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t) { gotIp = gotIp + 1; }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
  savedNet = constrain(prefs.getInt("net", 0), 0, 2);
  wifiSlot = savedNet - 1;   // wifiTryNext() commence par le dernier réseau où Improlex a été trouvé
  wifiTryNext();
  udp.begin(DISCOVERY_PORT);
  if (strlen(SERVER_FALLBACK_HOST)) { serverHost = SERVER_FALLBACK_HOST; startWs(); }
}

void loop() {
  hapticTick();
  handleButton();
  wifiTick();
  netTick();
  if (otaRequested) { otaRequested = false; doOta(); }
  discover();
  if (wsStarted && netTest == NT_IDLE) ws.loop();   // pendant un test, pas de tentative vers Improlex
  if (wsConnected && !otaRunning) emoTick();   // téléchargement des émoticônes, par petits morceaux

  uint32_t now = millis();
  if (wsConnected && now - lastBeat > HEARTBEAT_MS) {
    lastBeat = now;
    JsonDocument d; d["type"] = "hb"; d["battery"] = batteryPercent();
    d["mv"] = pmu.getBattVoltage(); d["chg"] = pmu.isCharging(); d["usb"] = pmu.isVbusIn();
    d["rssi"] = WiFi.RSSI();
    wsSend(d);
  }
  // Luminosité : pleine après un message, puis réduite (le texte reste visible), puis écran éteint
  if (!screenOff && !menuMode && now - lastActivity > SCREEN_OFF_MS) screenSleep();
  if (!screenOff && !menuMode && msgAt && now - msgAt > FULL_MS) setBrightness(curText.isEmpty() && curEmo < 0 ? BRIGHT_IDLE : BRIGHT_DIM);
  // Accueil sans Improlex : redessine quand l'état du réseau change
  static uint32_t netChk = 0; static String netSig;
  if (now - netChk > 500) {
    netChk = now;
    String a, b; if (!wsConnected) netLines(a, b);
    if (a + "|" + b != netSig) { netSig = a + "|" + b; if (!screenOff) render(); }
  }
  // Rafraîchit la barre (batterie, état) et la sortie de l'écran info
  if (!screenOff && now - lastDraw > 15000) render();
  // Menu numéro : sans appui pendant MENU_TIMEOUT_MS, on quitte sans rien changer
  if (menuMode && now - menuAt > MENU_TIMEOUT_MS) { menuMode = false; render(); }
  if (infoUntil && now > infoUntil) { infoUntil = 0; if (!screenOff) render(); }
  delay(5);
}
