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

Nada usa o roteador nem depende de IP fixo:

- **A placa procura o desktop pelo nome** (`<nome>.local`) a cada tentativa. O porquê está em
  [decisions.md](decisions.md), "Finding the server by name".
- **A porta 1883 aceita a rede de casa**, não um IP. Quem protege é a senha do broker. Nunca abra essa porta para a
  internet.

## Estado

**A mudança do Mac para o desktop foi feita em 30/12.** Falta só a queda de luz (A5, abaixo).

| O quê | Como foi provado em 30/12 |
|---|---|
| Firmware novo, por Wi-Fi | gravação com sucesso, e a placa voltou |
| A placa achar o desktop pelo nome, e a 1883 deixar ela entrar | a página da placa, com o nome salvo, diz "conectada ao servidor em" com o IP do desktop |
| Chat pelo túnel do desktop | leu o ventilador online com o Docker do Mac fechado |
| Painel no celular | "Ao vivo", e trocou a velocidade |
| Mac fora | pilha parada, e o ventilador seguiu online |

| O que não foi visto | O teste curto que prova |
|---|---|
| Voltar sozinho depois de uma queda de luz | A5 |
| A placa achar o desktop depois que os IPs mudam | A5 com o roteador junto |
| O endereço público recusar quem não tem token | os dois `curl` do passo 7, no fim |
| O app instalado abrir sem rede, com a última leitura | modo avião no celular e abrir o app |
| O painel no iPad e no Mac | abrir e trocar a velocidade |

No Mac ficam o clone, os contêineres parados e o token do Chaveiro, até a
[#11](https://github.com/SamuelDenani/googly-fan/issues/11) passar.

## A5. Queda de luz

Na tomada, quando quiser. A ponte e o Home Assistant caem junto por uns minutos.

1. Deixe o ventilador na velocidade 1 por mais de 1 min.
2. Tire da tomada o ventilador e o desktop. Se der, o roteador também: é o que prova que a troca de IP não atrapalha.
3. Religue tudo e **não** entre no Windows.
4. Olhe o painel no celular por até 10 min.

O ventilador volta na 1 em segundos, pela própria placa. Depois sobem Windows, WSL e Docker, a porta é encaminhada (até
5 min) e a placa acha o desktop pelo nome. Até lá o painel diz "offline", e então "Ao vivo" na 1.

O servidor nunca comanda a velocidade ao subir, e o broker não guarda nada em disco. Para conferir, no desktop:

```sh
docker compose -f ~/code/googly-fan/deploy/compose.yaml --profile tailnet logs mosquitto tailscale
```

O boot sem login já passou em 29/12 ([#5](https://github.com/SamuelDenani/googly-fan/issues/5)). Se um dia falhar, o broker
vai para o Pi 3 (RFC, seção 1).

## Volta atrás, para o Mac

Não há dado para migrar. O Home Assistant perde o ventilador enquanto a placa estiver no Mac.

1. No Mac, com o Docker aberto. O túnel do desktop para antes, senão os dois dividem os pedidos:

   ```sh
   ssh samuel@windowsmuel-1 docker stop googly-fan-tunnel-1; docker start googly-fan-mosquitto-1 googly-fan-app-1 googly-fan-tunnel-1
   ```

2. Em `http://fan.local/` (usuário `admin`, senha OTA), troque o *Endereço* para o IP do Mac (`ipconfig getifaddr en0`) e
   deixe a senha MQTT vazia.
3. O painel do Mac abre em `http://<IP do Mac>:8790`.

Se o problema for o firmware, regrave o anterior, também por Wi-Fi: `git checkout 99f642b`, a gravação do passo 4 abaixo e
`git checkout main`. Com ele, use o IP do servidor no lugar do nome.

## Preparar outro desktop

Foi assim que este ficou pronto. Os comandos são do terminal do Mac (fish), menos o 2. `<NOME>` é o nome do Windows.

1. **O desktop em si:** Docker nativo na WSL, tarefa `ponte-wsl-keepalive` e encaminhamento da 1883, em
   [homelab-ponte, docs/desktop.md](https://github.com/SamuelDenani/homelab-ponte/blob/main/docs/desktop.md). Depois, o clone
   em `~/code/googly-fan` e o `deploy/.env` (veja o `.env.example`) com `BWS_PROJECT_ID`,
   `COMPOSE_PROFILES=tailnet,tunnel` e `WEB_BIND=127.0.0.1`.
2. **PowerShell como administrador, no desktop** (a placa entra na 1883 com qualquer IP da rede de casa):

   ```powershell
   Set-NetFirewallRule -Name lan-forward-1883 -RemoteAddress LocalSubnet -PassThru | Get-NetFirewallAddressFilter
   ```

   Deve aparecer `RemoteAddress : LocalSubnet`. O `install-lan-forward.ps1` refaz a regra só com os IPs de `-AllowFrom`: se
   rodar ele de novo, repita este passo. Volta atrás: `Disable-NetFirewallRule -Name lan-forward-1883`.
3. **Bitwarden, no site:** em *Machine accounts*, abra a conta **que o desktop usa** (a que já tem o projeto da ponte, não a
   do Mac) e, em *Projects*, dê *Can read* no `googly-fan`. Sem isso, o passo 5 para com `404 Resource not found`.
4. **O nome e o firmware.** O `ping` deve mostrar o IP do desktop, mesmo sem resposta. **O ventilador para durante a
   gravação** e volta sozinho. Deve terminar com `SUCCESS`:

   ```fish
   ping -c1 -t2 <NOME>.local
   cd ~/Code/googly-fan && git pull --ff-only && git submodule update --init
   set -x BWS_ACCESS_TOKEN (security find-generic-password -s googly-fan-bws -a $USER -w)
   bws run -- 'OTA_PASSWORD="$FAN_OTA_PASSWORD" pio run -e nodemcuv2_ota -t upload'
   ```

5. **Subir, com o túnel parado.** O `git pull` vem antes, porque um clone antigo não conhece o `--hold-tunnel`. Pede a senha
   do `sudo` da WSL e mostra um link do Tailscale: abra e toque em *Connect*.

   ```sh
   ssh -t samuel@windowsmuel-1 'cd ~/code/googly-fan && git pull --ff-only && ./deploy/up.sh --hold-tunnel'
   ```

   Deve terminar com `ok: fan is in the tailnet`. Depois, em *Machines* → `fan` → `...`, *Disable key expiry*. Volta atrás,
   no desktop: `docker compose -f ~/code/googly-fan/deploy/compose.yaml --profile tunnel --profile tailnet down`.
6. **Apontar a placa,** no mesmo terminal do passo 4. O ventilador não para:

   ```fish
   bws run -- 'auth() { printf "user = \"admin:%s\"\n" "$FAN_OTA_PASSWORD"; }; auth | curl -fsS --digest -K - -d port=1883 -d user=fan -d pass= --data-urlencode "host=<NOME>.local" http://fan.local/ | grep -o "Salvo[^<]*"; sleep 60; auth | curl -fsS --digest -K - http://fan.local/ | grep -o "Situação: [^<]*"'
   ```

   Deve dizer `Salvo` e, um minuto depois, `conectada ao servidor em` com o IP do desktop. Se não:
   - *ninguém na rede respondeu pelo nome*: repita com o IP do desktop. Funciona até o roteador trocar esse IP.
   - *não respondeu*: a porta. Confira o passo 2 e `netsh interface portproxy show v4tov4` no Windows.
   - *recusou*: a senha MQTT. Veja o log do `mosquitto`.
7. **Passar o túnel.** Pare antes o do host antigo (`docker stop googly-fan-tunnel-1` nele). Se o Docker dele já está
   fechado, não há o que parar. Depois:

   ```sh
   ssh samuel@windowsmuel-1 docker start googly-fan-tunnel-1
   ```

   Deve responder `401` e `404`:

   ```sh
   curl -s -o /dev/null -w '%{http_code}\n' -X POST https://fan.samueldenani.com/mcp; curl -s -o /dev/null -w '%{http_code}\n' https://fan.samueldenani.com/
   ```

8. **Celular:** abra `https://fan.<tailnet>.ts.net`, instale o app de novo e troque a velocidade. Se o Brave só criar
   atalho, use o Chrome.
9. **Parar o host antigo**, com o Docker dele aberto, sem apagar nada. Só fechar o Docker não basta: os contêineres voltam
   quando ele abre e disputam o túnel.

   ```sh
   docker compose -f ~/Code/googly-fan/deploy/compose.yaml --profile tunnel stop
   ```
