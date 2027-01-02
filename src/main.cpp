// googly-fan: two relays, a button, a latching switch, a servo, MQTT. Behaviour: docs/mqtt-contract.md.
// What the fan does is in lib/fan. This is the shell: pins, flash and network.
// No credentials here: Wi-Fi, broker and OTA password come from the config portal.
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <AsyncMqttClient.h>
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include <Servo.h>
#include <lwip/dns.h>
#include <lwip/priv/tcp_priv.h>
#include <lwip/udp.h>

#include "arm.h"
#include "broker_link.h"
#include "fan_device.h"
#include "mdns.h"
#include "portal.h"
#include "settings.h"
#include "web.h"

namespace {

constexpr uint8_t SPEED_1_RELAY = D1;
constexpr uint8_t SPEED_2_RELAY = D2;
constexpr uint8_t BUTTON = D3;  // FLASH button on the board
constexpr uint8_t SWITCH = D5;  // latching switch to GND: closed = LOW
constexpr uint8_t SERVO = D6;   // signal only: the servo has its own 5 V, with the same GND

constexpr char kDeviceId[] = "fan";
constexpr char kTopicSet[] = "home/fan/speed/set";
constexpr char kTopicState[] = "home/fan/speed/state";
constexpr char kTopicArmSet[] = "home/fan/arm/set";
constexpr char kTopicArmState[] = "home/fan/arm/state";
constexpr char kTopicCalibrationSet[] = "home/fan/arm/calibration/set";
constexpr char kTopicCalibrationState[] = "home/fan/arm/calibration/state";
constexpr char kTopicAvailability[] = "home/fan/availability";
// The rest of Electrowright's topics, ew/fan/..., come from the device itself.
constexpr char kTopicWatch[] = "ew/fan/watch";
// What the mirror may have on its way to the broker at once, and the memory it leaves alone:
// the topics above come first. The rest waits in the device's queue.
constexpr size_t kMaxInFlight = 4;
constexpr uint32_t kMirrorMinHeap = 10240;
constexpr uint32_t kWifiLogMs = 30000;
constexpr uint8_t kMdnsAsks = 3;  // waits 1, 2 and 4 s for the answer
// In the filesystem, not in EEPROM: that rewrites the whole sector that holds the broker settings.
constexpr char kResumeFile[] = "/resume";  // saved speed and unstable boots
constexpr char kBootsFile[] = "/boots";    // how many times it booted, ever
constexpr char kArmFile[] = "/arm";        // calibration and last position of the servo arm
constexpr char kTempFile[] = "/resume.tmp";

Settings settings;
fan::FanDevice device;
fan::Arm arm;
Servo servo;
ew::SavedState flash{};  // what the two files hold
fan::BrokerLink broker;
AsyncMqttClient mqtt;

// Written by the network callbacks, consumed by loop().
int pendingSpeed = -1;
fan::Position pendingPosition;
bool positionPending = false;
fan::Calibration pendingCalibration;
bool calibrationPending = false;
bool mqttClosed = false;
bool lookupDone = false;
uint32_t lookupAddress = 0;  // 0: not found
char watchText[128];
size_t watchLength = 0;  // 0: none
uint16_t inFlight[kMaxInFlight] = {};  // packet ids still not acknowledged; 0: free

uintptr_t lookupId = 0;  // an answer to an older lookup is ignored
uint8_t mdnsAsks = 0;       // questions sent in this lookup; 0: none waiting
uint32_t mdnsAskedMs = 0;
udp_recv_fn mdnsResponder = nullptr;  // who the port 5353 packets belong to
void* mdnsResponderArg = nullptr;
uint16_t connectPort = 0;
bool subscribePending = false;
bool announceOnline = false;
bool stateDirty = false;
bool armDirty = false;
bool calibrationDirty = false;
bool otaStarted = false;
bool wifiWasUp = false;
uint32_t lastWifiLogMs = 0;

// Relay module is active LOW. Releases before engaging, so both are never on.
void writeRelays(int speed) {
  if (speed != 1) digitalWrite(SPEED_1_RELAY, HIGH);
  if (speed != 2) digitalWrite(SPEED_2_RELAY, HIGH);
  if (speed == 1) digitalWrite(SPEED_1_RELAY, LOW);
  if (speed == 2) digitalWrite(SPEED_2_RELAY, LOW);
}

// No signal unless the arm was told to move, or to hold. detach() waits 20 ms, once per move.
void writeServo(int pulse) {
  if (pulse == 0) {
    if (servo.attached()) servo.detach();
  } else if (!servo.attached()) {
    servo.attach(SERVO, fan::kMinPulseUs, fan::kMaxPulseUs, pulse);
  } else if (servo.readMicroseconds() != pulse) {
    servo.writeMicroseconds(pulse);
  }
}

// How many bytes were read; 0 unless the file has at most `size`.
size_t readFile(const char* path, void* data, size_t size) {
  File file = LittleFS.open(path, "r");
  if (!file || file.size() > size) return 0;
  return file.read(static_cast<uint8_t*>(data), file.size());
}

void loadFlash() {
  if (!LittleFS.begin()) {
    Serial.println("estado: flash indisponível, começa desligado");
    return;
  }
  flash.length = readFile(kResumeFile, flash.data, sizeof(flash.data));
  if (readFile(kBootsFile, &flash.boot, sizeof(flash.boot)) != sizeof(flash.boot)) flash.boot = 0;
}

// Writes a copy and renames it over the old one: a power cut leaves one of the two, whole.
// Opening the file itself with "w" would commit it empty first.
void writeFile(const char* path, const void* data, size_t size) {
  File file = LittleFS.open(kTempFile, "w");
  const bool written = file && file.write(static_cast<const uint8_t*>(data), size) == size;
  file.close();
  if (!written || !LittleFS.rename(kTempFile, path)) {
    Serial.println("estado: falha ao salvar na flash");
  }
}

// Only what changed is written. The speed goes first: it is the one that matters.
void saveFlash(const ew::SavedState& saved) {
  const bool sameState = saved.length == flash.length && memcmp(saved.data, flash.data, saved.length) == 0;
  const bool sameBoot = saved.boot == flash.boot;
  flash = saved;
  if (!sameState) writeFile(kResumeFile, flash.data, flash.length);
  if (!sameBoot) writeFile(kBootsFile, &flash.boot, sizeof(flash.boot));
}

uint16_t* freeSlot() {
  for (uint16_t& id : inFlight) {
    if (id == 0) return &id;
  }
  return nullptr;
}

bool mirrorHasRoom() {
  return mqtt.connected() && freeSlot() != nullptr && ESP.getFreeHeap() >= kMirrorMinHeap;
}

// Does what the device asked for. The pins are not taken from here: loop() writes the relays every
// time, which also brings them back after an update that failed halfway.
void carryOut() {
  ew::Effect effect;
  while (device.next(effect, mirrorHasRoom())) {
    if (effect.type == ew::Effect::Type::Save) saveFlash(*effect.saved);
    if (effect.type != ew::Effect::Type::Publish) continue;
    // Refused by the library, it is lost and shows as a gap: nothing here waits for the mirror.
    const uint16_t id =
        mqtt.publish(effect.topic, effect.qos, effect.retain, effect.payload, effect.length);
    if (effect.qos > 0) *freeSlot() = id;
  }
}

void onMessage(char* topic, char* payload, AsyncMqttClientMessageProperties properties, size_t len,
               size_t index, size_t total) {
  if (index != 0 || len != total) return;
  if (strcmp(topic, kTopicWatch) == 0) {
    if (properties.retain || len > sizeof(watchText)) return;
    memcpy(watchText, payload, len);
    watchLength = len;
    return;
  }
  if (strcmp(topic, kTopicArmSet) == 0) {
    if (fan::parsePosition(properties.retain, payload, len, pendingPosition)) positionPending = true;
    return;
  }
  if (strcmp(topic, kTopicCalibrationSet) == 0) {
    if (fan::parseCalibration(properties.retain, payload, len, pendingCalibration)) calibrationPending = true;
    return;
  }
  if (strcmp(topic, kTopicSet) != 0) return;
  const int speed = fan::parseCommand(properties.retain, payload, len);
  if (speed >= 0) pendingSpeed = speed;
}

void onLookup(const char*, const ip_addr_t* address, void* id) {
  if (reinterpret_cast<uintptr_t>(id) != lookupId) return;
  lookupAddress = address ? static_cast<uint32_t>(IPAddress(address)) : 0;
  lookupDone = true;
}

// Reads the packet, then hands it on untouched to the responder that keeps fan.local working.
void onMdnsPacket(void*, udp_pcb* pcb, pbuf* packet, const ip_addr_t* from, u16_t port) {
  if (mdnsAsks > 0) {
    static uint8_t data[512];
    const size_t len = pbuf_copy_partial(packet, data, sizeof(data), 0);
    const uint32_t address = fan::mdnsAddress(data, len, settings.host, WiFi.localIP().v4(),
                                              WiFi.subnetMask().v4());
    if (address != 0) {
      mdnsAsks = 0;
      lookupAddress = address;
      lookupDone = true;
    }
  }
  mdnsResponder(mdnsResponderArg, pcb, packet, from, port);
}

// Asks for the broker's .local name from port 5353, the only one Windows answers to
// (docs/decisions.md). ArduinoOTA's responder owns that port, so its socket is shared.
// False if the name is not a .local one or the responder is not running (no OTA password).
bool askMdns() {
  uint8_t question[96];
  const size_t size = fan::mdnsQuestion(settings.host, question, sizeof(question));
  udp_pcb* pcb = udp_pcbs;
  while (pcb != nullptr && pcb->local_port != fan::kMdnsPort) pcb = pcb->next;
  if (size == 0 || pcb == nullptr || pcb->recv == nullptr) return false;
  if (pcb->recv != onMdnsPacket) {  // first time, or the responder opened a new socket
    mdnsResponder = pcb->recv;
    mdnsResponderArg = pcb->recv_arg;
    udp_recv(pcb, onMdnsPacket, nullptr);
  }
  pbuf* packet = pbuf_alloc(PBUF_TRANSPORT, size, PBUF_RAM);
  if (packet == nullptr) return false;
  pbuf_take(packet, question, size);
  const IPAddress group(224, 0, 0, 251);
  udp_sendto(pcb, packet, group, fan::kMdnsPort);
  pbuf_free(packet);
  return true;
}

// Does not wait: the result arrives in lookupDone. Names ending in .local are asked over
// multicast, any other name to the router's DNS.
void lookUpBroker(uint32_t now) {
  ++lookupId;
  lookupDone = true;
  lookupAddress = 0;
  IPAddress literal;
  if (literal.fromString(settings.host)) {
    lookupAddress = static_cast<uint32_t>(literal);
    return;
  }
  if (askMdns()) {
    lookupDone = false;
    mdnsAsks = 1;
    mdnsAskedMs = now;
    return;
  }
  ip_addr_t address;
  const err_t err =
      dns_gethostbyname(settings.host, &address, onLookup, reinterpret_cast<void*>(lookupId));
  if (err == ERR_OK) lookupAddress = static_cast<uint32_t>(IPAddress(address));
  if (err == ERR_INPROGRESS) lookupDone = false;
}

// Asks again, then gives up.
void mdnsLoop(uint32_t now) {
  if (mdnsAsks == 0 || now - mdnsAskedMs < 1000u << (mdnsAsks - 1)) return;
  if (mdnsAsks < kMdnsAsks && askMdns()) {
    ++mdnsAsks;
    mdnsAskedMs = now;
    return;
  }
  mdnsAsks = 0;
  lookupAddress = 0;
  lookupDone = true;
}

void connectBroker() {
  connectPort = settings.port;
  mqtt.setServer(IPAddress(broker.address()), connectPort);
  mqtt.connect();
}

// Leaves nothing open towards the broker. The library cannot cancel an attempt: its
// disconnect() only works once a session exists, so the socket is aborted underneath it.
// Two attempts open at once would corrupt each other (docs/decisions.md).
void dropConnection() {
  ++lookupId;
  lookupDone = false;
  mdnsAsks = 0;
  mqtt.disconnect(true);
  for (tcp_pcb* pcb = tcp_active_pcbs; pcb != nullptr;) {
    if (pcb->remote_port == connectPort &&
        static_cast<uint32_t>(IPAddress(pcb->remote_ip)) == broker.address()) {
      tcp_abort(pcb);
      pcb = tcp_active_pcbs;  // the list changed
    } else {
      pcb = pcb->next;
    }
  }
  mqttClosed = false;  // the callback ran because of us
}

// Shown on the web page.
String linkStatus() {
  using Failure = fan::BrokerLink::Failure;
  const String ip =
      broker.address() ? IPAddress(broker.address()).toString() : String(settings.host);
  if (broker.inSession()) return "conectada ao servidor em " + ip + ".";
  switch (broker.failure()) {
    case Failure::kNameNotFound:
      return String("sem conexão, ninguém na rede respondeu pelo nome ") + settings.host + ".";
    case Failure::kNoAnswer:
      return "sem conexão, " + ip + " não respondeu.";
    case Failure::kRefused:
      return "sem conexão, " + ip + " recusou ou encerrou a conexão.";
    case Failure::kNone:
      break;
  }
  return "tentando conectar.";
}

// Saved on the web page: reconnect in place, so the fan keeps running.
void onBrokerChanged() {
  dropConnection();
  broker.restart();
  mqtt.setCredentials(settings.user, settings.pass);
  Serial.printf("config: servidor agora é %s:%u, usuário %s\n", settings.host, settings.port,
                settings.user);
}

void setupMqtt() {
  mqtt.setCredentials(settings.user, settings.pass);
  mqtt.setClientId(kDeviceId);
  mqtt.setKeepAlive(15);
  mqtt.setCleanSession(true);
  mqtt.setWill(kTopicAvailability, 1, true, "offline");
  mqtt.onDisconnect([](AsyncMqttClientDisconnectReason) { mqttClosed = true; });
  mqtt.onMessage(onMessage);
  mqtt.onPublish([](uint16_t acknowledged) {
    for (uint16_t& id : inFlight) {
      if (id == acknowledged) id = 0;
    }
  });
}

void mqttLoop(uint32_t now) {
  // The second half covers a session dropped on purpose, before the portal opened.
  if (mqttClosed || (broker.inSession() && !mqtt.connected())) {
    mqttClosed = false;
    broker.closed(now);
    // The library gives no reason: a refused login and an unreachable host look the same.
    Serial.printf("mqtt: %s (se for recusa, confira usuário e senha)\n", linkStatus().c_str());
  } else if (mqtt.connected() && !broker.inSession()) {
    broker.accepted(now);
    subscribePending = true;
    memset(inFlight, 0, sizeof(inFlight));  // a clean session acknowledges nothing from before
    Serial.printf("mqtt: %s\n", linkStatus().c_str());
  }
  mdnsLoop(now);
  if (lookupDone) {
    lookupDone = false;
    broker.lookedUp(lookupAddress, now);
    if (lookupAddress == 0 && broker.failure() == fan::BrokerLink::Failure::kNameNotFound) {
      Serial.printf("mqtt: %s\n", linkStatus().c_str());
    }
  }

  // Nothing below waits for the network, so the button, the switch and the page keep working.
  switch (broker.update(WiFi.status() == WL_CONNECTED, settings.host[0] != '\0', now)) {
    case fan::BrokerLink::Action::kLookUp:
      lookUpBroker(now);
      break;
    case fan::BrokerLink::Action::kConnect:
      connectBroker();
      break;
    case fan::BrokerLink::Action::kAbort:
      dropConnection();
      Serial.printf("mqtt: %s\n", linkStatus().c_str());
      break;
    case fan::BrokerLink::Action::kResetWifi:
      Serial.println("wifi: sem resposta há muito tempo, reconectando");
      WiFi.disconnect(false, false);  // the second false keeps the saved network
      WiFi.begin();
      break;
    case fan::BrokerLink::Action::kNone:
      break;
  }
  if (!broker.inSession()) return;

  // Waits out the dead time, so "online" never goes out before the restored speed.
  if (subscribePending && !device.settling()) {
    subscribePending = false;
    mqtt.subscribe(kTopicSet, 1);
    mqtt.subscribe(kTopicArmSet, 1);
    mqtt.subscribe(kTopicCalibrationSet, 1);
    mqtt.subscribe(kTopicWatch, 0);
    stateDirty = armDirty = calibrationDirty = announceOnline = true;
  }
  // State goes out before "online", so nobody sees a stale state as current.
  if (stateDirty) {
    const char payload[] = {static_cast<char>('0' + device.engaged()), '\0'};
    stateDirty = mqtt.publish(kTopicState, 1, true, payload) == 0;
  }
  if (armDirty) {
    armDirty = mqtt.publish(kTopicArmState, 1, true, fan::positionName(arm.position())) == 0;
  }
  if (calibrationDirty) {
    const fan::Calibration& c = arm.calibration();
    char payload[24];
    snprintf(payload, sizeof(payload), "%d,%d,%d,%d,%d", c.center, c.up, c.down, c.reverse, c.hold);
    calibrationDirty = mqtt.publish(kTopicCalibrationState, 1, true, payload) == 0;
  }
  if (announceOnline && !stateDirty && !armDirty && !calibrationDirty) {
    announceOnline = mqtt.publish(kTopicAvailability, 1, true, "online") == 0;
  }
}

// The mirror starts only after "online": the topics of the contract go out first.
bool mirrorLinked() {
  return broker.inSession() && mqtt.connected() && !subscribePending && !announceOnline;
}

// Apart from the fan: it only reads its own commands and only drives its own pin.
void armLoop(uint32_t now) {
  if (calibrationPending) {
    calibrationPending = false;
    if (arm.calibrate(pendingCalibration)) calibrationDirty = true;
  }
  if (positionPending) {
    positionPending = false;
    arm.command(pendingPosition, now);
  }
  if (arm.update(now)) {
    armDirty = true;
    Serial.printf("servo: %s\n", fan::positionName(arm.position()));
  }
  uint8_t record[fan::kArmRecordSize];
  if (arm.take(record)) writeFile(kArmFile, record, sizeof(record));
  writeServo(arm.pulse());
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
  if (up) webStart(settings, onBrokerChanged, linkStatus);
  webLoop();
}

void otaLoop() {
  if (strlen(settings.otaPass) < kMinOtaPassword) return;  // no password, no OTA
  if (!otaStarted) {
    if (WiFi.status() != WL_CONNECTED) return;
    ArduinoOTA.setHostname(kDeviceId);
    ArduinoOTA.setPassword(settings.otaPass);
    ArduinoOTA.onStart([]() {  // the upload blocks loop()
      writeRelays(0);
      writeServo(0);
    });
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
  digitalWrite(SERVO, LOW);  // no signal: the arm stays where it is
  pinMode(SERVO, OUTPUT);
  digitalWrite(LED_BUILTIN, HIGH);  // onboard LED is active LOW
  pinMode(LED_BUILTIN, OUTPUT);
  Serial.begin(115200);

  loadSettings(settings);
  Serial.printf("\nboot: servidor %s:%u, usuário %s, senha MQTT %s\n",
                settings.host[0] ? settings.host : "(nenhum)", settings.port, settings.user,
                settings.pass[0] ? "salva" : "vazia");
  // Restored before any network setup. loop() engages the relay after the dead time.
  loadFlash();
  device.boot(flash, millis());
  carryOut();  // this boot is on record before the motor can pull the supply down
  if (device.held()) {
    Serial.printf("boot: %u reinícios seguidos sem %u s estáveis; desligado até um novo comando\n",
                  fan::kMaxUnstableBoots, fan::kStableMs / 1000);
  } else {
    Serial.printf("boot: velocidade salva %d\n", device.savedSpeed());
  }
  uint8_t armRecord[fan::kArmRecordSize];
  arm.boot(armRecord, readFile(kArmFile, armRecord, sizeof(armRecord)));
  WiFi.mode(WIFI_STA);
  WiFi.hostname(kDeviceId);
  WiFi.setAutoReconnect(true);
  WiFi.begin();  // stored credentials; does not wait
  setupMqtt();

  if (settings.host[0] == '\0') openPortal(settings);  // first boot
}

void loop() {
  const uint32_t now = millis();

  device.input(ew::Event::reading(fan::FanDevice::kButton, digitalRead(BUTTON)), now);
  device.input(ew::Event::reading(fan::FanDevice::kSwitch, digitalRead(SWITCH)), now);
  if (pendingSpeed >= 0) {
    const char value[] = {static_cast<char>('0' + pendingSpeed), '\0'};
    pendingSpeed = -1;
    device.input(ew::Event::command(fan::FanDevice::kSpeedCommand, value), now);
  }
  device.input(ew::Event::link(mirrorLinked()), now);
  if (watchLength > 0) {
    device.input(ew::Event::message(kTopicWatch, watchText, watchLength, false), now);
    watchLength = 0;
  }
  device.tick(now);
  writeRelays(device.engaged());
  carryOut();
  if (device.takeReport()) {
    stateDirty = true;
    Serial.printf("velocidade: %d\n", device.engaged());
  }

  armLoop(now);

  if (device.takeHold() && !portalActive()) {
    dropConnection();
    webStop();  // the portal needs port 80
    openPortal(settings);
  }
  // Blinks while the portal is open: otherwise nothing shows the hold worked.
  digitalWrite(LED_BUILTIN, portalActive() && now / 250 % 2 ? LOW : HIGH);
  if (portalActive()) {
    broker.hold(now);
    portalLoop();
  } else {
    wifiLoop(now);
    otaLoop();  // first: its responder also carries the broker's .local lookup
    mqttLoop(now);
  }
}
