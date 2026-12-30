---
name: novo-dispositivo-esp-homelab
description: Cria um novo dispositivo ESP8266/ESP32 no homelab - contrato MQTT, firmware com portal e OTA, servidor com PWA e MCP, publicação opcional do MCP como conector do claude.ai, placa simulada, testes e segurança de rede elétrica. Use quando o usuário quiser controlar ou medir algo com um ESP pelo celular, pelo chat ou por um agente.
---

# Novo dispositivo ESP no homelab

O repositório `~/Code/googly-fan` (ventilador com 2 relés) é o exemplo que funciona. Copie a forma e
troque o domínio. Se o dispositivo não tiver atuador ou rede elétrica, pule o que não se aplica.

## Arquivos de referência (em `googly-fan`)

Esta skill não os carrega. Leia-os antes de escrever o dispositivo novo; sem acesso a eles, diga isso.

- Contrato e porquês: `docs/mqtt-contract.md`, `docs/decisions.md`, `docs/server.md`, `docs/deploy.md`.
- Firmware: `platformio.ini`, `src/`, `lib/fan/`, `test/test_fan/`.
- Servidor: `server/` (`src/`, `public/`, `sim/`, `test/`, `e2e/`, `Dockerfile`).
- Deploy: `deploy/` (`compose.yaml`, `up.sh`, `mosquitto/`).

## Ordem

1. **Levante o hardware** com o usuário: placa, pinos, nível ativo, o que cada estado faz no mundo
   físico, e o que já foi testado na bancada. Não invente pino nem fiação.
2. **Feche o contrato** em `docs/mqtt-contract.md` antes de escrever código. É o que permite fazer
   firmware e servidor em paralelo (um subagente para servidor, interface e MCP).
3. Firmware e servidor.
4. Placa simulada e teste ponta a ponta.
5. `docs/deploy.md` com os passos do usuário: comandos curtos e arquivos abertos no `nvim`, sem heredoc.
6. Revise tudo você mesmo, inclusive o que o subagente entregou.

Não grave a placa nem abra a serial sem o usuário pedir.

O destino é o homelab (desktop, Docker Engine no WSL), nunca o Mac: painel num nó próprio da tailnet (perfil
`tailnet`, sem porta), MQTT pela porta encaminhada com `install-lan-forward.ps1` do `homelab-ponte` (liberada
só para a rede de casa) e a placa acha o desktop por `<nome>.local`, sem IP fixo. Veja [docs/homelab.md](../../../docs/homelab.md).

## Contrato MQTT

- Três tópicos por dispositivo: `home/<id>/<coisa>/set`, `.../state`, `home/<id>/availability`.
- Payload texto puro, lista fechada de valores. Inválido é ignorado.
- `set` sem retain, e a placa ignora comando retido. Sessão limpa: comando enviado offline se perde.
- `state` e `availability` com retain. Publique `state` antes de `online`. Last will `offline`.
- Comando igual ao estado atual republica `state` (é a confirmação).
- Broker sem persistência, para não sobrar `online` velho.
- Um usuário por dispositivo, igual ao id, com ACL `pattern` por `%u`.
- `state` diz o que a placa comandou. Só chame de medido se houver sensor de retorno.

## Firmware (`platformio.ini`, `src/`, `lib/`)

- Estado seguro no boot, escrito antes do `pinMode`. Não restaure atuador depois de queda de luz
  sem o usuário pedir. Se pedir, veja `fan::Memory` (fora da EEPROM, atômico, trava contra loop).
- Lógica sem hardware em `lib/`, no formato `Device` do Electrowright (`lib/fan/fan_device.h`), com `[env:native]`
  e Unity. `main.cpp` só liga pinos, flash e rede, e a placa simulada roda a mesma lógica em `.wasm`.
- Nada bloqueia o `loop`: `AsyncMqttClient`, `WiFi.begin()` sem esperar, portal não bloqueante.
- O controle físico funciona sem Wi-Fi e sem servidor.
- Chave que trava (aqui no `D5` para o `G`, `INPUT_PULLUP`, `fan::Switch`): convive com o app só se
  a **mudança** de posição mandar, não o nível. Posição no boot não aciona nada. Confirme com o
  usuário o que cada posição faz.
- Portal (`src/portal.cpp`): Wi-Fi, broker, usuário, senha e senha OTA, guardados na flash. Senha
  nunca vem preenchida (vazio mantém). `setDebugOutput(false)`. Bloqueie `/update`, `/u` e `/erase`.
- Página de configuração na rede local (`src/web.cpp`), com a senha OTA: trocar o broker sem voltar
  ao AP. Nunca devolve senha salva, confere `Origin` e reconecta sem reiniciar.
- Serial diz o que aconteceu (boot, IP do Wi-Fi, estado do MQTT), sem senhas. Sem isso, placa
  offline não se diagnostica; o motivo da recusa está no log do Mosquitto.
- Campos de senha com `autocomplete=new-password`, senão o celular preenche outra senha.
- OTA só com senha de 8+ caracteres; a mesma senha protege o AP do portal. No `onStart`, atuadores
  no estado seguro.
- Sem segredo no código nem no repositório.

## Servidor, interface e MCP (`server/`, `deploy/`, `docs/server.md`)

- Um serviço TypeScript, um núcleo usado pela interface e pelo MCP. WebSocket, sem polling.
- A interface mostra o estado confirmado pela placa; pedido pendente e offline são visivelmente outra coisa.
- MCP com ferramentas pequenas: ler estado e definir. Definir espera a confirmação.
- Comando sem confirmação é descartado. O `mqtt.js` reenvia QoS 1 pendente ao reconectar e ligaria o
  aparelho minutos depois: use `removeOutgoingMessage` e tenha teste para isso.
- Só LAN e tailnet. Valide `Origin` e `Host` (um navegador na rede pode ser usado contra o serviço).
- O painel nunca vai para a internet. No celular, fora da LAN, é pela tailnet.
- Segredos pelo Bitwarden Secrets Manager na subida (`deploy/up.sh`), nunca em `.env`. Você não gera
  nem grava segredo: o usuário cria.
- Celular: HTTPS para instalar o PWA vem de `tailscale serve --bg --https=<porta livre> <URL local>`
  (nunca `funnel`). Antes de escolher a porta, veja `tailscale serve status`.
- Outro dispositivo já ocupa portas no mesmo host: confira as da web e do MQTT antes de subir.

Pergunte onde fica o botão físico: com a placa fechada no aparelho, o FLASH não se alcança.

## MCP como conector do claude.ai (só se o usuário pedir)

Confirmado de ponta a ponta no ventilador: publicar, cadastrar e comandar pelo chat.

No código:

- Porta separada que só responde `/mcp` (o resto 404), sem publicar no host. `/mcp` exige token
  Bearer de 32+ caracteres, comparado em tempo constante e nunca escrito em log. Sem token, a porta
  pública nem abre.
- `cloudflared` em profile do compose, numa rede em que ele só alcança o app, não o broker.
- Teste: sem token 401, token errado 401, token certo lista as ferramentas, painel pela porta pública 404.

Passos do usuário (a conta e os segredos são dele):

1. No Bitwarden, `<ID>_MCP_TOKEN` (32+) e `<ID>_TUNNEL_TOKEN` (aqui o prefixo é `FAN`).
2. Na Cloudflare, um túnel **próprio** por serviço (dois lugares com o mesmo token dividem o tráfego),
   com endereço `<nome>.<domínio>`, tipo HTTP, apontando para `app:<porta só MCP>`. Nunca a do painel.
3. Em `deploy/`: `env COMPOSE_PROFILES=tunnel ./up.sh`.
4. `curl -s -o /dev/null -w '%{http_code}' -X POST https://<nome>.<domínio>/mcp` deve dar 401, e a
   raiz do endereço, 404.
5. Em claude.ai, "Add custom connector": a URL com `/mcp`, "API key" como "Authorization: Bearer".
6. Confira o nome do conector: o daqui apareceu igual ao de outro conector do mesmo domínio.
7. Abra uma **conversa nova**: as abertas antes do cadastro não enxergam as ferramentas.

Primeiro comando no aparelho real, só quando o usuário pedir e com alguém perto: ler o estado,
desligar, ligar, conferindo a confirmação da placa a cada passo.

## Testes

- `pio run` e `pio test -e native`.
- No `server/`: `npm test` (sem Docker) e `npm run e2e` (compose real, placa simulada, portas livres,
  derruba tudo no fim). O e2e passa pela interface e pelo MCP e confere o que a ACL nega.
- Diga o que só o hardware prova: relés, botão, portal, OTA, reconexão de Wi-Fi.

## Problemas que já apareceram

- Placa offline: veja o log do Mosquitto. `not authorised` = usuário ou senha MQTT errados na placa.
- O portal não aparece: grave pelo USB (com as precauções abaixo).
- Não ligue a placa com o botão do `D3` apertado: ela entra em modo de gravação.
- Publicar na internet um atuador com defeito (relé colado) é pior: o software não desliga. Resolva
  o hardware antes.

## Segurança na rede elétrica

Mostre esta lista ao usuário antes de ele ligar qualquer coisa na tomada. Você não vê a montagem:
não afirme que ela está segura.

- [ ] Tudo desligado da tomada antes de tocar. Em motor, o capacitor pode segurar carga.
- [ ] Fase (não neutro) passa pelo contato do relé. Fusível na fase, perto da entrada.
- [ ] Intertravamento **na fiação**, não só no software: estados que não podem coexistir ficam em
      cascata (NC de um alimenta o COM do outro).
- [ ] Placa sempre ligada: carregador 5 V (1 A ou mais) inteiro, depois do fusível e antes dos
      relés, no USB da placa. Nunca fio da rede em pino.
- [ ] Relé com folga para carga indutiva. Fio com bitola e isolação para a rede.
- [ ] Baixa tensão separada da rede, sem fio solto cruzando os bornes. Fonte 5 V isolada e certificada.
- [ ] Caixa isolante fechada, sem parte viva exposta, com alívio de tração nos cabos. Longe de
      partes móveis e de calor. Carcaça metálica aterrada.
- [ ] Módulo de relé testado: desligado de verdade com nível alto de 3,3 V, e quieto no boot (D1 e D2
      no NodeMCU não pulsam).
- [ ] USB do computador só com a rede desconectada e o carregador fora da placa. Depois de fechado, atualize por OTA.
- [ ] Conferir com multímetro (continuidade e curto) antes de energizar. Primeira energização sem a mão no circuito.
- [ ] Na dúvida, um eletricista.
