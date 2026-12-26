#include "web.h"

#include <Arduino.h>
#include <ESP8266WebServer.h>

#include "fan.h"

namespace {

ESP8266WebServer server(80);
Settings* config = nullptr;
void (*changed)() = nullptr;
bool routed = false;
bool running = false;
bool connected = false;

String escape(const char* text) {
  String out(text);
  out.replace("&", "&amp;");
  out.replace("<", "&lt;");
  out.replace(">", "&gt;");
  out.replace("\"", "&quot;");
  return out;
}

bool authorised() {
  if (server.authenticate("admin", config->otaPass)) return true;
  server.requestAuthentication(DIGEST_AUTH, "googly-fan");
  return false;
}

void sendPage(int code, const char* message) {
  String page = F(
      "<!doctype html><html lang=pt-BR><meta charset=utf-8>"
      "<meta name=viewport content='width=device-width,initial-scale=1'><title>googly-fan</title>"
      "<style>body{font:18px system-ui;max-width:22em;margin:2em auto;padding:0 1em}"
      "input,button{display:block;box-sizing:border-box;width:100%;font:inherit;padding:.6em;margin:.3em 0 1em}"
      "</style><h1>Servidor MQTT</h1><p><b>");
  page += message;
  page += F("</b></p><p>Situação: ");
  page += connected ? F("conectada ao servidor.") : F("sem conexão com o servidor.");
  page += F(" <a href=/>Atualizar</a></p><form method=post action=/>"
            "<label>Endereço (IP)<input name=host required maxlength=64 value=\"");
  page += escape(config->host);
  page += F("\"></label><label>Porta<input name=port type=number min=1 max=65535 required value=");
  page += config->port;
  page += F("></label><label>Usuário<input name=user maxlength=32 autocapitalize=off value=\"");
  page += escape(config->user);
  page += F("\"></label><label>Senha MQTT (vazio = manter a atual)"
            "<input name=pass type=password maxlength=64 autocomplete=new-password></label>"
            "<button>Salvar</button></form>");
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.sendHeader(F("X-Frame-Options"), F("DENY"));
  server.send(code, F("text/html; charset=utf-8"), page);
}

void handlePage() {
  if (authorised()) sendPage(200, "");
}

void handleSave() {
  if (!authorised()) return;
  // The browser resends the login by itself, so refuse forms posted by other sites.
  if (!fan::sameOrigin(server.header("Origin").c_str(), server.hostHeader().c_str())) {
    server.send(403, F("text/plain; charset=utf-8"), F("Origem recusada."));
    return;
  }
  String host = server.arg("host");
  String user = server.arg("user");
  String pass = server.arg("pass");
  host.trim();
  user.trim();
  pass.trim();
  const int port = fan::parsePort(server.arg("port").c_str());
  if (host.isEmpty() || host.length() >= sizeof(config->host) || port == 0 ||
      user.length() >= sizeof(config->user) || pass.length() >= sizeof(config->pass)) {
    sendPage(400, "Nada foi salvo: confira o endereço, a porta e o tamanho dos campos.");
    return;
  }
  strlcpy(config->host, host.c_str(), sizeof(config->host));
  strlcpy(config->user, user.c_str(), sizeof(config->user));
  if (!pass.isEmpty()) strlcpy(config->pass, pass.c_str(), sizeof(config->pass));
  config->port = port;
  saveSettings(*config);
  changed();
  connected = false;
  sendPage(200, "Salvo. Reconectando; atualize em alguns segundos.");
}

}  // namespace

void webStart(Settings& settings, void (*onSave)()) {
  if (running || strlen(settings.otaPass) < kMinOtaPassword) return;
  config = &settings;
  changed = onSave;
  if (!routed) {
    server.on("/", HTTP_GET, handlePage);
    server.on("/", HTTP_POST, handleSave);
    server.collectHeaders("Origin");
    routed = true;
  }
  server.begin();
  running = true;
}

void webStop() {
  if (!running) return;
  server.stop();
  running = false;
}

void webLoop(bool mqttConnected) {
  if (!running) return;
  connected = mqttConnected;
  server.handleClient();
}
