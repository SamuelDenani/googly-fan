// googly-fan: two relays, a button, a latching switch, MQTT. Behaviour: docs/mqtt-contract.md.
// No credentials here: Wi-Fi, broker and OTA password come from the config portal.
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <AsyncMqttClient.h>
#include <ESP8266WiFi.h>
#include <LittleFS.h>

#include "fan.h"
#include "portal.h"
#include "settings.h"
#include "web.h"

namespace {

constexpr uint8_t SPEED_1_RELAY = D1;
constexpr uint8_t SPEED_2_RELAY = D2;
constexpr uint8_t BUTTON = D3;  // FLASH button on the board
constexpr uint8_t SWITCH = D5;  // latching switch to GND: closed = LOW

constexpr char kDeviceId[] = "fan";
constexpr char kTopicSet[] = "home/fan/speed/set";
constexpr char kTopicState[] = "home/fan/speed/state";
constexpr char kTopicAvailability[] = "home/fan/availability";
constexpr uint32_t kMqttRetryMs = 5000;
constexpr uint32_t kWifiLogMs = 30000;
// Saved speed and boot count. In the filesystem, not in EEPROM: that rewrites the whole
// sector that holds the broker settings.
constexpr char kResumeFile[] = "/resume";
constexpr char kResumeTemp[] = "/resume.tmp";

Settings settings;
fan::Controller controller;
fan::Button button;
fan::Switch latch;
fan::Memory memory;
AsyncMqttClient mqtt;

// Written by the MQTT callbacks, consumed by loop().
int pendingSpeed = -1;
bool justConnected = false;

bool announceOnline = false;
bool stateDirty = false;
bool otaStarted = false;
uint32_t lastMqttAttemptMs = 0;
bool wifiWasUp = false;
uint32_t lastWifiLogMs = 0;

// Relay module is active LOW. Releases before engaging, so both are never on.
void writeRelays(int speed) {
  if (speed != 1) digitalWrite(SPEED_1_RELAY, HIGH);
  if (speed != 2) digitalWrite(SPEED_2_RELAY, HIGH);
  if (speed == 1) digitalWrite(SPEED_1_RELAY, LOW);
  if (speed == 2) digitalWrite(SPEED_2_RELAY, LOW);
}

int loadMemory() {
  uint8_t record[fan::kRecordSize];
  size_t len = 0;
  if (!LittleFS.begin()) {
    Serial.println("estado: flash indisponível, começa desligado");
  } else if (File file = LittleFS.open(kResumeFile, "r")) {
    if (file.size() == sizeof(record)) len = file.read(record, sizeof(record));
  }
  return memory.boot(record, len);
}

// Writes a copy and renames it over the old one: a power cut leaves one of the two, whole.
// Opening the file itself with "w" would commit it empty first.
void saveMemory() {
  uint8_t record[fan::kRecordSize];
  if (!memory.take(record)) return;
  File file = LittleFS.open(kResumeTemp, "w");
  const bool written = file && file.write(record, sizeof(record)) == sizeof(record);
  file.close();
  if (!written || !LittleFS.rename(kResumeTemp, kResumeFile)) {
    Serial.println("estado: falha ao salvar na flash");
  }
}

// Every user command (app, MCP, button, switch) goes through here, so it gets saved.
void command(int speed, uint32_t now) {
  controller.request(speed, now);
  memory.command(speed);
}

void onMessage(char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t len,
               size_t index, size_t total) {
  if (index != 0 || len != total || strcmp(topic, kTopicSet) != 0) return;
  const int speed = fan::parseCommand(properties.retain, payload, len);
  if (speed >= 0) pendingSpeed = speed;
}

void applyBroker() {
  mqtt.setServer(settings.host, settings.port);
  mqtt.setCredentials(settings.user, settings.pass);
}

// Saved on the web page: reconnect in place, so the fan keeps running.
void onBrokerChanged() {
  mqtt.disconnect(true);
  applyBroker();
  lastMqttAttemptMs = millis();
  Serial.printf("config: servidor agora é %s:%u, usuário %s\n", settings.host, settings.port,
                settings.user);
}

void setupMqtt() {
  applyBroker();
  mqtt.setClientId(kDeviceId);
  mqtt.setKeepAlive(15);
  mqtt.setCleanSession(true);
  mqtt.setWill(kTopicAvailability, 1, true, "offline");
  mqtt.onConnect([](bool) {
    justConnected = true;
    Serial.println("mqtt: conectado");
  });
  // The library gives no reason: a refused login and an unreachable host look the same.
  mqtt.onDisconnect([](AsyncMqttClientDisconnectReason) {
    Serial.printf("mqtt: sem sessão com %s:%u (servidor inalcançável, ou usuário/senha recusados)\n",
                  settings.host, settings.port);
  });
  mqtt.onMessage(onMessage);
}

void mqttLoop(uint32_t now) {
  if (!mqtt.connected()) {
    if (WiFi.status() == WL_CONNECTED && settings.host[0] != '\0' &&
        now - lastMqttAttemptMs >= kMqttRetryMs) {
      lastMqttAttemptMs = now;
      mqtt.connect();  // asynchronous: never blocks the button
    }
    return;
  }
  // Waits out the dead time, so "online" never goes out before the restored speed.
  if (justConnected && !controller.settling()) {
    justConnected = false;
    mqtt.subscribe(kTopicSet, 1);
    stateDirty = announceOnline = true;
  }
  // State goes out before "online", so nobody sees a stale state as current.
  if (stateDirty) {
    const char payload[] = {static_cast<char>('0' + controller.engaged()), '\0'};
    stateDirty = mqtt.publish(kTopicState, 1, true, payload) == 0;
  }
  if (announceOnline && !stateDirty) {
    announceOnline = mqtt.publish(kTopicAvailability, 1, true, "online") == 0;
  }
}

void wifiLoop(uint32_t now) {
  const bool up = WiFi.status() == WL_CONNECTED;
  if (up != wifiWasUp) {
    wifiWasUp = up;
    if (!up) {
      Serial.println("wifi: caiu");
    } else {
      const String ip = WiFi.localIP().toString();
      Serial.printf("wifi: conectado, IP %s\n", ip.c_str());
      if (strlen(settings.otaPass) < kMinOtaPassword) {
        Serial.println("web: desligada, falta salvar uma senha OTA no portal");
      } else {
        Serial.printf("web: http://%s/ (usuário admin, senha OTA)\n", ip.c_str());
      }
    }
  } else if (!up && now - lastWifiLogMs >= kWifiLogMs) {
    lastWifiLogMs = now;
    Serial.println("wifi: sem conexão");
  }
  if (up) webStart(settings, onBrokerChanged);
  webLoop(mqtt.connected());
}

void otaLoop() {
  if (strlen(settings.otaPass) < kMinOtaPassword) return;  // no password, no OTA
  if (!otaStarted) {
    if (WiFi.status() != WL_CONNECTED) return;
    ArduinoOTA.setHostname(kDeviceId);
    ArduinoOTA.setPassword(settings.otaPass);
    ArduinoOTA.onStart([]() { writeRelays(0); });  // the upload blocks loop()
    ArduinoOTA.begin();
    otaStarted = true;
  }
  ArduinoOTA.handle();
}

}  // namespace

void setup() {
  // Relays off before anything else; the saved speed comes back further down.
  digitalWrite(SPEED_1_RELAY, HIGH);
  digitalWrite(SPEED_2_RELAY, HIGH);
  pinMode(SPEED_1_RELAY, OUTPUT);
  pinMode(SPEED_2_RELAY, OUTPUT);
  pinMode(BUTTON, INPUT_PULLUP);
  pinMode(SWITCH, INPUT_PULLUP);
  digitalWrite(LED_BUILTIN, HIGH);  // onboard LED is active LOW
  pinMode(LED_BUILTIN, OUTPUT);
  Serial.begin(115200);

  loadSettings(settings);
  Serial.printf("\nboot: servidor %s:%u, usuário %s, senha MQTT %s\n",
                settings.host[0] ? settings.host : "(nenhum)", settings.port, settings.user,
                settings.pass[0] ? "salva" : "vazia");
  // Restored before any network setup. loop() engages the relay after the dead time.
  const int restored = loadMemory();
  saveMemory();  // this boot is on record before the motor can pull the supply down
  if (memory.held()) {
    Serial.printf("boot: %u reinícios seguidos sem %u s estáveis; desligado até um novo comando\n",
                  fan::kMaxUnstableBoots, fan::kStableMs / 1000);
  } else {
    Serial.printf("boot: velocidade salva %d\n", restored);
  }
  controller.request(restored, millis());
  WiFi.mode(WIFI_STA);
  WiFi.hostname(kDeviceId);
  WiFi.setAutoReconnect(true);
  WiFi.begin();  // stored credentials; does not wait
  setupMqtt();

  if (settings.host[0] == '\0') openPortal(settings);  // first boot
}

void loop() {
  const uint32_t now = millis();

  const fan::Press press = button.update(digitalRead(BUTTON) == LOW, now);
  if (press == fan::Press::kShort) command((controller.target() + 1) % 3, now);
  const int switched = latch.update(digitalRead(SWITCH) == LOW, now);
  if (switched >= 0) command(switched, now);
  if (pendingSpeed >= 0) {
    command(pendingSpeed, now);
    pendingSpeed = -1;
  }
  if (controller.update(now)) {
    stateDirty = true;
    Serial.printf("velocidade: %d\n", controller.engaged());
  }
  writeRelays(controller.engaged());
  memory.update(now);
  saveMemory();

  if (press == fan::Press::kHold && !portalActive()) {
    mqtt.disconnect(true);
    webStop();  // the portal needs port 80
    openPortal(settings);
  }
  // Blinks while the portal is open: otherwise nothing shows the hold worked.
  digitalWrite(LED_BUILTIN, portalActive() && now / 250 % 2 ? LOW : HIGH);
  if (portalActive()) {
    portalLoop();
  } else {
    wifiLoop(now);
    mqttLoop(now);
    otaLoop();
  }
}
