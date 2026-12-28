#include "portal.h"

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <WiFiManager.h>

#include <memory>

#include "fan.h"

namespace {

constexpr uint16_t kPortalTimeoutS = 300;
constexpr uint16_t kSaveConnectTimeoutS = 15;

struct Portal {
  WiFiManager wm;
  char portText[6];
  WiFiManagerParameter host, port, user, pass, ota;

  explicit Portal(const Settings& s)
      : host("host", "Servidor MQTT (IP ou nome .local)", s.host, sizeof(s.host) - 1),
        port("port", "Porta MQTT", (snprintf(portText, sizeof(portText), "%u", s.port), portText), 5),
        user("user", "Usuário MQTT", s.user, sizeof(s.user) - 1),
        // Passwords are never prefilled: empty keeps the stored one.
        // autocomplete=new-password keeps the phone from filling in some other saved password.
        pass("pass", "Senha MQTT (vazio = manter)", "", sizeof(s.pass) - 1,
             " type='password' autocomplete='new-password'"),
        ota("ota", "Senha OTA, 8+ caracteres (vazio = manter)", "", sizeof(s.otaPass) - 1,
            " type='password' autocomplete='new-password'") {}
};

std::unique_ptr<Portal> portal;
Settings* target = nullptr;
bool saved = false;

void copy(char* to, size_t size, const char* from) {
  String value(from);
  value.trim();
  strlcpy(to, value.c_str(), size);
}

void save() {
  Settings& s = *target;
  copy(s.host, sizeof(s.host), portal->host.getValue());
  copy(s.user, sizeof(s.user), portal->user.getValue());
  const int port = fan::parsePort(portal->port.getValue());
  s.port = port ? port : 1883;
  if (strlen(portal->pass.getValue()) > 0) copy(s.pass, sizeof(s.pass), portal->pass.getValue());
  if (strlen(portal->ota.getValue()) >= kMinOtaPassword) {
    strlcpy(s.otaPass, portal->ota.getValue(), sizeof(s.otaPass));
  }
  saveSettings(s);
  saved = true;
}

// WiFiManager always serves firmware upload and Wi-Fi erase. Handlers registered
// first win, so these shadow them.
void blockRoutes() {
  for (const char* path : {"/update", "/u", "/erase"}) {
    portal->wm.server->on(path, []() { portal->wm.server->send(404, "text/plain", ""); });
  }
}

}  // namespace

void openPortal(Settings& settings) {
  if (portal) return;
  target = &settings;
  saved = false;
  portal.reset(new Portal(settings));

  WiFiManager& wm = portal->wm;
  wm.setDebugOutput(false);  // its log includes credentials
  wm.setTitle("googly-fan");
  wm.setConfigPortalBlocking(false);
  wm.setConfigPortalTimeout(kPortalTimeoutS);
  wm.setSaveConnectTimeout(kSaveConnectTimeoutS);
  wm.setBreakAfterConfig(true);
  std::vector<const char*> menu = {"wifi", "exit"};
  wm.setMenu(menu);
  for (WiFiManagerParameter* p :
       {&portal->host, &portal->port, &portal->user, &portal->pass, &portal->ota}) {
    wm.addParameter(p);
  }
  wm.setSaveParamsCallback(save);
  wm.setWebServerCallback(blockRoutes);

  // Open network only until an OTA password exists; afterwards it protects the AP too.
  const bool locked = strlen(settings.otaPass) >= kMinOtaPassword;
  wm.startConfigPortal("googly-fan", locked ? settings.otaPass : nullptr);
  Serial.println("portal: aberto (rede googly-fan, http://192.168.4.1)");
}

bool portalActive() { return static_cast<bool>(portal); }

void portalLoop() {
  if (!portal) return;
  portal->wm.process();
  if (portal->wm.getConfigPortalActive()) return;

  if (saved) {
    Serial.println("portal: salvo, reiniciando");
    delay(100);
    ESP.restart();
  }
  portal.reset();
  WiFi.mode(WIFI_STA);
  WiFi.begin();
  Serial.println("portal: fechado");
}
