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
| Home Assistant | container à parte, ligado só ao broker: [home-assistant.md](home-assistant.md) |
| Placa → broker | Windows:1883 → WSL, pela tarefa `lan-forward-1883` ([homelab-ponte, docs/desktop.md](https://github.com/SamuelDenani/homelab-ponte/blob/main/docs/desktop.md)) |

Nenhum passo usa o roteador e nada depende de IP fixo (decidido em 29/12):

- **A placa procura o desktop pelo nome** (`<nome>.local`) a cada tentativa. Se o roteador trocar os endereços, ela
  acha de novo sozinha. Precisa do firmware com o "Finding the server by name" de [decisions.md](decisions.md).
- **A porta 1883 aceita a rede de casa**, não um IP. Quem protege é a senha do broker, como já é hoje no Mac. Nunca
  abra essa porta para a internet.

"Você" é o Samuel; "sessão" é um agente no Mac com SSH (`ssh samuel@windowsmuel-1`). `<NOME>` é o nome do Windows.

## A. Os seus passos

São cinco. Até o 3, o ventilador segue no servidor do Mac e nada muda para ele.

1. **PowerShell como administrador, no desktop** (deixa a placa entrar na 1883 com qualquer IP da rede de casa):

   ```powershell
   Set-NetFirewallRule -Name lan-forward-1883 -RemoteAddress LocalSubnet -PassThru | Get-NetFirewallAddressFilter
   ```

   Deve aparecer `RemoteAddress : LocalSubnet`. Volta atrás: `Disable-NetFirewallRule -Name lan-forward-1883`.
2. **Bitwarden, no site** (o desktop lê os segredos): *Machine accounts* → a conta do desktop → *Projects* → *Can
   read* no `googly-fan`. O projeto aparece na lista da conta. Volta atrás: tire o projeto da lista.
3. **Terminal do Mac** (sobe o servidor no desktop; pede a senha do `sudo` do WSL):

   ```bash
   ssh -t samuel@windowsmuel-1 '~/code/googly-fan/deploy/up.sh --hold-tunnel'
   ```

   Ele mostra um link do Tailscale: abra e toque em *Connect*. Deve terminar com `ok: fan is in the tailnet`. Depois,
   em *Machines* → `fan` → `...`, toque em *Disable key expiry*. Volta atrás, no desktop:
   `docker compose -f ~/code/googly-fan/deploy/compose.yaml --profile tunnel down`.

   **Daqui a sessão faz a parte B** e avisa quando a placa estiver no desktop.
4. **Celular** (o endereço mudou): abra `https://fan.<tailnet>.ts.net`, instale o app de novo, troque a velocidade e
   peça o estado pelo chat. O painel diz "Ao vivo" e os três concordam. Se o Brave só criar atalho, use o Chrome.
   Volta atrás: parte C.
5. **Tomada** (queda de luz, [#11](https://github.com/SamuelDenani/googly-fan/issues/11)): com o ventilador na velocidade
   1 por mais de 1 min, tire da tomada ele e o desktop, religue os dois e **não** entre no Windows. O ventilador volta
   na 1 em segundos, e o painel diz "Ao vivo" em até 10 min. Se der, desligue e ligue o roteador junto: é o que prova
   que a troca de IP não atrapalha mais.

## B. O que a sessão faz

Com o ok do Samuel para começar ([#9](https://github.com/SamuelDenani/googly-fan/issues/9)). O túnel do Mac só sai
quando o servidor novo já responde com a placa nele.

**Antes do passo 1 dele:**

1. O nome do Windows, e se ele responde na rede (o `ping` mostra o IP mesmo que o Windows não responda ao ping):

   ```bash
   ssh samuel@windowsmuel-1 /mnt/c/Windows/System32/HOSTNAME.EXE
   ping -c1 -t2 <NOME>.local
   ```

2. O firmware novo, por Wi-Fi. **O ventilador para durante a gravação** e volta sozinho na última velocidade: combine a
   hora. O token do Bitwarden vem do Chaveiro do Mac e nenhum valor aparece na tela:

   ```bash
   cd ~/Code/googly-fan && git pull && git submodule update --init
   export BWS_ACCESS_TOKEN=$(security find-generic-password -s googly-fan-bws -a "$USER" -w)
   bws run -- 'OTA_PASSWORD="$FAN_OTA_PASSWORD" pio run -e nodemcuv2_ota -t upload'
   ```

   O firmware novo aceita o IP que já está salvo: a placa volta para o Mac e o painel de hoje segue "Ao vivo".

3. O desktop: tira o broker de teste, atualiza o clone e deixa o túnel no perfil (o `.env` não tem segredo):

   ```bash
   ssh samuel@windowsmuel-1 'docker rm -f lan-probe; cd ~/code/googly-fan && git pull && sed -i "s/=tailnet\$/=tailnet,tunnel/" deploy/.env && grep PROFILES deploy/.env'
   ```

**Depois do passo 3 dele:**

4. A placa passa a procurar o desktop. A resposta deve começar com `Salvo.`:

   ```bash
   bws run -- 'printf "user = \"admin:%s\"\n" "$FAN_OTA_PASSWORD" | curl -fsS --digest -K - -d port=1883 -d user=fan -d pass= --data-urlencode "host=<NOME>.local" http://fan.local/' | grep -o 'Salvo[^<]*'
   ```

   O painel novo diz "Ao vivo" em até 2 min. Se não disser, a página da placa (`http://fan.local/`) dá o motivo:
   - *ninguém na rede respondeu pelo nome*: repita com o IP atual do desktop no lugar de `<NOME>.local`. Funciona, mas
     cai se o roteador trocar esse IP; registre na #9 e não passe para a queda de luz.
   - *não respondeu*: a porta. Confira o passo 1 e `netsh interface portproxy show v4tov4` no Windows.
   - *recusou*: a senha MQTT. Veja `docker compose logs mosquitto`.
5. O túnel, que o passo 3 deixou criado e parado. Se algo falhar, o do Mac volta:

   ```bash
   docker stop googly-fan-tunnel-1 && ssh samuel@windowsmuel-1 docker start googly-fan-tunnel-1 || docker start googly-fan-tunnel-1
   ```

   Deve responder `401` e `404`:

   ```bash
   curl -s -o /dev/null -w '%{http_code}\n' -X POST https://fan.samueldenani.com/mcp; curl -s -o /dev/null -w '%{http_code}\n' https://fan.samueldenani.com/
   ```

6. O Mac para, sem apagar nada, só depois do passo 4 dele:

   ```bash
   docker compose -f ~/Code/googly-fan/deploy/compose.yaml --profile tunnel stop && tailscale serve --https=8790 off
   ```

7. Depois da queda de luz: `docker compose -f ~/code/googly-fan/deploy/compose.yaml logs mosquitto tailscale` no desktop
   mostra que ninguém comandou a velocidade. O clone, os contêineres parados e o token do Chaveiro ficam no Mac até a
   #11 passar.

## C. Volta atrás

1. **No Mac:**

   ```bash
   ssh samuel@windowsmuel-1 'docker compose -f ~/code/googly-fan/deploy/compose.yaml --profile tunnel stop tunnel'; docker start googly-fan-mosquitto-1 googly-fan-app-1 googly-fan-tunnel-1
   ```

2. Em `http://fan.local/` (usuário `admin`, senha `FAN_OTA_PASSWORD`), volte o *Endereço* para o IP atual do Mac
   (`ipconfig getifaddr en0`).

3. Se o problema for o firmware novo, regrave o de antes, também por Wi-Fi: `git checkout 99f642b`, o `pio run` do B2 e
   `git checkout main`.

Não há dado para migrar.

## D. Queda de luz: o que esperar

O ventilador volta em segundos, na última velocidade, pela própria placa; depois Windows, WSL e Docker; a porta é
encaminhada (até 5 min); a placa acha o desktop pelo nome e reconecta sozinha. Até lá o painel diz "offline". O servidor
nunca comanda a velocidade ao subir, e o broker não guarda nada em disco.

O boot sem login já passou em 29/12 ([#5](https://github.com/SamuelDenani/googly-fan/issues/5)). Se um dia falhar, o broker
vai para o Pi 3 (RFC, seção 1).

## E. O que não foi testado

| O quê | O teste curto que prova |
|---|---|
| O Windows do desktop responder pelo nome na rede de casa | B1: o `ping` mostra o IP do desktop |
| A placa ouvir essa resposta | B4: a página da placa diz "conectada ao servidor em" com o IP do desktop |
| A regra da 1883 deixar a placa entrar | o mesmo B4 |
| Voltar sozinha quando os IPs mudam | passo 5 com o roteador junto |

Testado fora de casa em 29/12: o jeito como o Windows responde (Windows Server 2022 e 2025), o comando do passo 1 e o link
de login do Tailscale. O Windows do desktop é outra edição.

## Preparar outro desktop

O deste já está pronto: Docker nativo no WSL, tarefa `ponte-wsl-keepalive` e tarefa `lan-forward-1883`. Os passos estão em
[homelab-ponte, docs/desktop.md](https://github.com/SamuelDenani/homelab-ponte/blob/main/docs/desktop.md). Se rodar de novo o
`install-lan-forward.ps1`, ele refaz a regra só com os IPs de `-AllowFrom`: repita o passo 1.
