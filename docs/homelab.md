# O ventilador no homelab

Roteiro da [RFC #3](https://github.com/SamuelDenani/googly-fan/issues/3). Para reabrir:

```sh
nvim ~/Code/googly-fan/docs/homelab.md
```

## Como roda

| Peça | Onde |
|---|---|
| Painel e MCP (`app`) | Docker Engine no WSL do desktop |
| Painel no celular | `https://fan.<tailnet>.ts.net`, só tailnet, sem porta |
| MCP de fora | `https://fan.samueldenani.com/mcp`, com token, pelo túnel próprio |
| Broker MQTT | mesmo compose, porta 1883 |
| Placa → broker | Windows:1883 → WSL, pela tarefa `lan-forward-1883` ([homelab-ponte, docs/desktop.md](https://github.com/SamuelDenani/homelab-ponte/blob/main/docs/desktop.md)) |

A placa guarda o IP do broker, por isso o desktop e a placa têm IP reservado no roteador.

## A. Preparar o desktop (uma vez)

"Você" é o Samuel; "sessão" é um agente no Mac com SSH (`ssh samuel@windowsmuel-1`).

1. **Você, Docker Desktop** (senão nada sobe sem login no Windows): engrenagem → *Resources* → *WSL
   integration*, desligue *Enable integration with my default WSL distro* e a distro, *Apply & restart*. Em
   *General*, desmarque *Start Docker Desktop when you sign in*. Deve ficar: a distro sem integração.
2. **Você, no WSL** (o socket do Docker nativo precisa ser recriado; **a ponte cai por alguns segundos**):
   `sudo systemctl restart docker.socket docker`
3. **Sessão ou você, no WSL**, e a sessão confere o `/health` da ponte:
   `~/code/homelab-ponte/scripts/desktop/check-host.sh`. Deve responder `ok: ...`.
4. **Você, no PowerShell como administrador**, se a tarefa `ponte-wsl-keepalive` ainda não existe (ela mantém
   o WSL de pé): `powershell -ExecutionPolicy Bypass -File \\wsl$\Ubuntu-24.04\home\samuel\code\homelab-ponte\scripts\desktop\install-boot-task.ps1 -PowerSettings`.
   Não pede senha. Deve dizer `ok: ponte-wsl-keepalive is registered, runs with nobody logged on and is holding
   Ubuntu-24.04 now.` Só o teste B prova que o WSL sobe num boot sem login.
5. **Você, no roteador** (a placa e o firewall dependem de IP fixo): reserve o IP atual do desktop (a placa de
   rede *Ethernet* do Windows) e o da placa. Em 29/12 eram `192.168.15.5` e `192.168.15.3`; o da placa já mudou
   três vezes, confira antes no Mac: `ping -c1 fan.local`.
6. **Você, no PowerShell como administrador** (abre a 1883 só para a placa; no teste B, também para o Mac):
   `powershell -ExecutionPolicy Bypass -File \\wsl$\Ubuntu-24.04\home\samuel\code\homelab-ponte\scripts\desktop\install-lan-forward.ps1 -Port 1883 -AllowFrom "192.168.15.3"`.
   Deve dizer `Task lan-forward-1883 registered and started`.

## B. Teste do boot sem login ([#5](https://github.com/SamuelDenani/googly-fan/issues/5))

Um Mosquitto sem nenhum usuário responde "not authorised": prova o caminho inteiro sem criar senha.

1. **Sessão:** no WSL, `docker run -d --name lan-probe --restart unless-stopped -p 1883:1883 eclipse-mosquitto:2.0.22 sh -c 'touch /tmp/p; printf "listener 1883\nallow_anonymous false\npassword_file /tmp/p\n" > /tmp/c; exec mosquitto -c /tmp/c'`
2. **Você:** reinicie o Windows e **não** entre na conta.
3. **Sessão:** do Mac, `docker run --rm eclipse-mosquitto:2.0.22 mosquitto_sub -h <IP do desktop> -t probe -W 3` até responder `not authorised` (até 5 min).
4. **Sessão:** `wsl --shutdown` e iniciar a tarefa `ponte-wsl-keepalive`; o Mac volta a responder em até 6 min.
5. **Você:** rode de novo o passo A6, só com o IP da placa. **Sessão:** do Mac, agora não deve conectar;
   depois `docker rm -f lan-probe`.

**Falhou no boot sem login: pare.** O broker vai para o Pi 3 (RFC, seção 1).

## C. Virada ([#9](https://github.com/SamuelDenani/googly-fan/issues/9))

O ventilador não para. O túnel do Mac só sai quando o servidor novo já responde com a placa nele.

Já feito em 29/12: clone em `~/code/googly-fan` no WSL, `deploy/.env` sem segredo (projeto, perfil `tailnet`,
`WEB_BIND=127.0.0.1`) e imagens baixadas e construídas.

1. **Você, Bitwarden** (o desktop lê os segredos): em *Machine accounts* → a conta do desktop → *Projects*,
   dê *Can read* no projeto `googly-fan`. Deve aparecer o projeto na lista da conta.
2. **Você, Tailscale** (o nó `fan` entra com ela): *Settings* → *Keys* → *Generate auth key*, sem *Reusable* e
   sem *Ephemeral*. Guarde no projeto `googly-fan` do Bitwarden como `FAN_TS_AUTHKEY`.
3. **Você, no Mac** (tira o Mosquitto de teste e sobe o broker de verdade; pede a senha do `sudo`):

   ```bash
   ssh -t samuel@windowsmuel-1 'docker rm -f lan-probe; cd ~/code/googly-fan/deploy && ./up.sh'
   ```

   Sem aviso de `FAN_TS_AUTHKEY`, e `https://fan.<tailnet>.ts.net` abre dizendo que a placa está offline.
4. **Você, Tailscale** (senão o nó cai em meses): *Machines* → `fan` → `...` → *Disable key expiry*.
5. **Você**, em `http://fan.local/` (usuário `admin`, senha `FAN_OTA_PASSWORD`): troque só o *Endereço* para
   `192.168.15.5`, deixe a senha MQTT vazia e salve. O painel novo mostra "Ao vivo" em até 2 min.
6. **Você, no Mac, só com o painel novo "Ao vivo"** (passa o túnel; se algo falhar, religa o do Mac):

   ```bash
   ssh samuel@windowsmuel-1 'curl -fsS http://127.0.0.1:8790/healthz' && docker stop googly-fan-tunnel-1 && ssh -t samuel@windowsmuel-1 'cd ~/code/googly-fan/deploy && sed -i "s/=tailnet\$/=tailnet,tunnel/" .env && ./up.sh' || docker start googly-fan-tunnel-1
   ```

   Depois, deve responder `401` e `404`:

   ```bash
   curl -s -o /dev/null -w '%{http_code}\n' -X POST https://fan.samueldenani.com/mcp; curl -s -o /dev/null -w '%{http_code}\n' https://fan.samueldenani.com/
   ```

7. **Você:** troque a velocidade no painel novo e peça o estado pelo chat. Os dois batem com o ventilador.
8. **Você, no Mac** (para sem apagar, para a volta ser um `docker start`):

   ```bash
   docker compose -f ~/Code/googly-fan/deploy/compose.yaml --profile tunnel stop && tailscale serve --https=8790 off
   ```

9. **Você:** instale o PWA de novo (o endereço mudou). Se o Brave só criar atalho, use o Chrome.

### Volta atrás

1. **No Mac:**

   ```bash
   ssh samuel@windowsmuel-1 'docker compose -f ~/code/googly-fan/deploy/compose.yaml --profile tunnel stop tunnel' && docker start googly-fan-mosquitto-1 googly-fan-app-1 googly-fan-tunnel-1
   ```

2. Em `http://fan.local/`, volte o *Endereço* para o IP atual do Mac (`ipconfig getifaddr en0`, em 29/12
   `192.168.15.10`).

Não há dado para migrar. O clone, os contêineres parados e o token do Chaveiro ficam no Mac até a #11 passar.

## D. Queda de luz ([#11](https://github.com/SamuelDenani/googly-fan/issues/11))

Ordem esperada: o ventilador volta em segundos, na última velocidade, pela própria placa; depois Windows, WSL e
Docker; a porta é encaminhada (até 5 min); a placa reconecta sozinha. Até lá o painel diz "offline". O servidor
nunca comanda a velocidade ao subir, e o broker não guarda nada em disco.

1. **Você:** ventilador na velocidade 1 por mais de 1 min; tire da tomada o ventilador e o desktop; religue os
   dois e **não** entre no Windows.
2. **Você:** olhe o painel no celular por até 10 min. Deve mostrar "Ao vivo" na velocidade 1.
3. **Sessão:** no desktop, `docker compose -f ~/code/googly-fan/deploy/compose.yaml logs mosquitto tailscale` e o chat
   lendo o mesmo estado.
