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
   rede *Ethernet* do Windows) e o da placa. Em 28/12 eram `192.168.15.5` e `192.168.15.13`.
6. **Você, no PowerShell como administrador** (abre a 1883 só para a placa; no teste B, também para o Mac):
   `powershell -ExecutionPolicy Bypass -File \\wsl$\Ubuntu-24.04\home\samuel\code\homelab-ponte\scripts\desktop\install-lan-forward.ps1 -Port 1883 -AllowFrom "<IP da placa>,<IP do Mac>"`.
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

O ventilador não para. O MCP fica fora do passo 5 ao 7.

1. **Você, Bitwarden** (o desktop lê os segredos): em *Machine accounts* → a conta do desktop → *Projects*,
   dê *Can read* no projeto do ventilador. Deve aparecer o projeto na lista da conta.
2. **Você, Tailscale** (o nó `fan` entra com ela): *Settings* → *Keys* → *Generate auth key*, sem *Reusable* e
   sem *Ephemeral*. Guarde no projeto do ventilador como `FAN_TS_AUTHKEY`.
3. **Sessão:** no WSL, `gh repo clone SamuelDenani/googly-fan ~/code/googly-fan`, criar `deploy/.env` com
   `BWS_PROJECT_ID=<id do projeto>`, `COMPOSE_PROFILES=tailnet`, `WEB_BIND=127.0.0.1` (nada disso é segredo).
   **Você**, para digitar a senha do `sudo`: `ssh -t samuel@windowsmuel-1 'cd ~/code/googly-fan/deploy && ./up.sh'`.
   Deve abrir `https://fan.<tailnet>.ts.net` dizendo que a placa está offline.
4. **Você, Tailscale** (senão o nó cai em meses): *Machines* → `fan` → `...` → *Disable key expiry*.
5. **Sessão:** no Mac, `docker compose -f ~/Code/googly-fan/deploy/compose.yaml --profile tunnel stop tunnel`.
   O `POST` em `/mcp` público deixa de dar 401.
6. **Sessão, com o seu ok na hora:** troca o broker na placa. A senha vem do Bitwarden e não passa por
   linha de comando nem log:

   ```bash
   BWS_ACCESS_TOKEN=$(security find-generic-password -s googly-fan-bws -w) bws run --project-id <id> -- 'printf "user = \"admin:%s\"\n" "$FAN_OTA_PASSWORD" | curl -s -K - --digest -d host=<IP do desktop> -d port=1883 -d user=fan -d pass= http://fan.local/'
   ```

   De reserva, **você**: `http://fan.local/`, usuário `admin`, senha OTA; troque só o *Endereço* e salve.
   O painel novo mostra "Ao vivo" em até 2 min.
7. **Sessão:** no `.env` do desktop, `COMPOSE_PROFILES=tailnet,tunnel`; **você**, o mesmo `ssh -t` do passo 3.
   `/mcp` sem token dá 401 e a raiz dá 404.
8. **Você:** troque a velocidade no painel novo e peça o estado pelo chat. Os dois batem com o ventilador.
9. **Sessão:** no Mac, `docker compose -f ~/Code/googly-fan/deploy/compose.yaml --profile tunnel down` e
   `tailscale serve --https=8790 off`. O clone e o token do Chaveiro ficam até a #11 passar.
10. **Você:** instale o PWA de novo (o endereço mudou). Se o Brave só criar atalho, use o Chrome.

### Volta atrás

1. **Sessão:** no desktop, `docker compose -f ~/code/googly-fan/deploy/compose.yaml --profile tunnel stop tunnel`.
2. **Sessão:** no Mac, `env COMPOSE_PROFILES=tunnel ~/Code/googly-fan/deploy/up.sh`.
3. **Você:** em `http://fan.local/`, volte o *Endereço* para o IP atual do Mac (`ipconfig getifaddr en0`).

Não há dado para migrar.

## D. Queda de luz ([#11](https://github.com/SamuelDenani/googly-fan/issues/11))

Ordem esperada: o ventilador volta em segundos, na última velocidade, pela própria placa; depois Windows, WSL e
Docker; a porta é encaminhada (até 5 min); a placa reconecta sozinha. Até lá o painel diz "offline". O servidor
nunca comanda a velocidade ao subir, e o broker não guarda nada em disco.

1. **Você:** ventilador na velocidade 1 por mais de 1 min; tire da tomada o ventilador e o desktop; religue os
   dois e **não** entre no Windows.
2. **Você:** olhe o painel no celular por até 10 min. Deve mostrar "Ao vivo" na velocidade 1.
3. **Sessão:** no desktop, `docker compose -f ~/code/googly-fan/deploy/compose.yaml logs mosquitto tailscale` e o chat
   lendo o mesmo estado.
