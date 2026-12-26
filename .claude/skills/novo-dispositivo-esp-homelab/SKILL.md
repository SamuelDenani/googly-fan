---
name: novo-dispositivo-esp-homelab
description: Cria um novo dispositivo ESP8266/ESP32 no homelab - contrato MQTT, firmware com portal e OTA, servidor com PWA e MCP, placa simulada, testes e segurança de rede elétrica. Use quando o usuário quiser controlar ou medir algo com um ESP pelo celular ou por um agente.
---

# Novo dispositivo ESP no homelab

Este repositório (ventilador de 2 relés) é o exemplo que funciona. Copie a forma e troque o domínio.
Se o dispositivo não tiver atuador ou rede elétrica, pule o que não se aplica.

## Ordem

1. **Levante o hardware** com o usuário: placa, pinos, nível ativo, o que cada estado faz no mundo
   físico, e o que já foi testado na bancada. Não invente pino nem fiação.
2. **Feche o contrato** em `docs/mqtt-contract.md` antes de escrever código. É o que permite fazer
   firmware e servidor em paralelo (um subagente para servidor, interface e MCP).
3. Firmware e servidor.
4. Placa simulada e teste ponta a ponta.
5. `docs/deploy.md` com os passos do usuário: comandos curtos e arquivos abertos no `nvim`, sem heredoc.
6. Revise tudo você mesmo, inclusive o que o subagente entregou.

Não grave a placa, não abra a serial e não suba nada no homelab sem o usuário pedir.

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
  sem o usuário pedir.
- Lógica sem hardware em `lib/`, com `[env:native]` e Unity. `main.cpp` só liga pinos e rede.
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
- MCP pelo claude.ai, só se o usuário pedir: porta separada só com `/mcp` (o resto 404), token Bearer
  de 32+ comparado em tempo constante, túnel Cloudflare próprio em profile do compose, sem publicar a porta.
- Segredos pelo Bitwarden Secrets Manager na subida (`deploy/up.sh`), nunca em `.env`. Você não gera
  nem grava segredo: o usuário cria.
- Celular: HTTPS para instalar o PWA vem do `tailscale serve` (nunca `funnel`).

Pergunte onde fica o botão físico: com a placa fechada no aparelho, o FLASH não se alcança.
Antes de sugerir porta no `tailscale serve`, veja `tailscale serve status`.

## Testes

- `pio run` e `pio test -e native`.
- No `server/`: `npm test` (sem Docker) e `npm run e2e` (compose real, placa simulada, portas livres,
  derruba tudo no fim). O e2e passa pela interface e pelo MCP e confere o que a ACL nega.
- Diga o que só o hardware prova: relés, botão, portal, OTA, reconexão de Wi-Fi.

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
